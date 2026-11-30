// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the actual worker/input callback with a deterministic clock. No
 * sleeps or socket scheduling are needed to reproduce a persistent backlog. */
#define clock_gettime g1_queue_test_clock_gettime
#include "../g1_session.c"
#undef clock_gettime
#include "g1_input_fixture.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint64_t now_ms;
static uint64_t reserved_frame, reserved_clock;
static unsigned reservations;
static unsigned expected_frame;
static uint64_t expected_bits[16][VX_AHU_FIELD_COUNT];
static vx_g1_session_t *publish_during_reserve;
static bool deliver(vx_g1_session_t *s, unsigned frame, uint64_t produced);

int g1_queue_test_clock_gettime(clockid_t clock, struct timespec *time)
{
    CHECK(clock == CLOCK_MONOTONIC);
    time->tv_sec = (time_t)(now_ms / 1000);
    time->tv_nsec = (long)((now_ms % 1000) * 1000000);
    return 0;
}

static void report_switch(int position) { (void)position; }

static int reserve(void *context, const plugin_input_batch_entry_t *entries, size_t count)
{
    (void)context;
    CHECK(count == 374);
    CHECK(expected_frame < 16);
    size_t i = 0;
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (!cell.host_writer) continue;
        CHECK(i < count && entries[i].table == cell.table && entries[i].index == cell.index &&
              entries[i].bit == cell.bit);
        CHECK(entries[i].bits == (field == VX_AHU_FIELD_HOST_MONOTONIC_MS ?
              now_ms : expected_bits[expected_frame][field]));
        if (field == VX_AHU_FIELD_HOST_INPUT_FRAME_SEQ) reserved_frame = entries[i].bits;
        if (field == VX_AHU_FIELD_HOST_MONOTONIC_MS) reserved_clock = entries[i].bits;
        ++i;
    }
    CHECK(i == count);
    ++reservations;
    if (publish_during_reserve) {
        vx_g1_session_t *s = publish_during_reserve;
        publish_during_reserve = NULL;
        /* After copying/releasing the captured batch, the worker can reuse
         * every old slot. This must not mutate the active scan image or make
         * the consumer discard frames published after its captured write. */
        for (unsigned frame = 5; frame <= 8; ++frame) CHECK(deliver(s, frame, now_ms));
    }
    return 0;
}

static void fresh(vx_g1_session_t *s)
{
    memset(s, 0, sizeof *s);
    s->epoch = 1;
    s->args.set_switch_position = report_switch;
    atomic_init(&s->accepted, true);
    atomic_init(&s->fault, false);
    atomic_init(&s->input_read, 0);
    atomic_init(&s->input_write, 0);
    atomic_init(&s->output_read, 0);
    atomic_init(&s->output_write, 0);
    reserved_frame = reserved_clock = 0;
    reservations = 0;
    publish_during_reserve = NULL;
}

static bool deliver(vx_g1_session_t *s, unsigned frame, uint64_t produced)
{
    now_ms = produced;
    cJSON *payload = g1_test_input_payload(0, produced);
    char text[32];
    snprintf(text, sizeof text, "%u", frame);
    cJSON_ReplaceItemInObjectCaseSensitive(payload, "frame_id", cJSON_CreateString(text));
    cJSON *values = cJSON_GetObjectItemCaseSensitive(payload, "values");
    CHECK(frame < 16);
    for (cJSON *row = values->child; row; row = row->next) {
        const unsigned field = (unsigned)cJSON_GetArrayItem(row, 0)->valueint;
        uint64_t bits;
        CHECK(string_u64(cJSON_GetArrayItem(row, 2), &bits));
        if (field == VX_AHU_FIELD_HOST_INPUT_FRAME_SEQ) bits = frame;
        if (field <= VX_AHU_FIELD_IO_INPUTS_RB_VALVE_DOWN) {
            if (vx_ahu_cells[field].type == VX_AHU_REAL) {
                const float value = (float)(frame * 10 + field) + 0.5f;
                uint32_t encoded;
                memcpy(&encoded, &value, sizeof encoded);
                bits = encoded;
            } else bits = (frame + field) % 2;
        }
        if (field >= VX_AHU_FIELD_HOST_INPUT_QUALITY_TS &&
            field <= VX_AHU_FIELD_HOST_INPUT_QUALITY_RB_VALVE_DOWN) bits = VX_AHU_QUALITY_GOOD;
        if (vx_ahu_cells[field].type == VX_AHU_LREAL) {
            const double value = (field >= VX_AHU_FIELD_HOST_ACCEPTED_OUTPUT_VALUE_SUPPLY_FAN_RUN &&
                                  field <= VX_AHU_FIELD_HOST_ACCEPTED_OUTPUT_VALUE_VALVE_DOWN) ?
                                  (double)(frame % 2) : (double)(frame * 10 + field) + 0.25;
            memcpy(&bits, &value, sizeof bits);
        }
        expected_bits[frame][field] = bits;
        snprintf(text, sizeof text, "%llu", (unsigned long long)bits);
        cJSON_ReplaceItemInArray(row, 2, cJSON_CreateString(text));
    }
    const bool ok = input(s, payload);
    cJSON_Delete(payload);
    return ok;
}

static void startup_backlog(vx_g1_session_t *s)
{
    fresh(s);
    for (unsigned frame = 1; frame <= 4; ++frame)
        CHECK(deliver(s, frame, 1000 + 20 * (frame - 1)));
}

static void lock_image(void) {}

static void check_completed_ack(vx_g1_session_t *s)
{
    plugin_runtime_args_t args = {.image_lock = lock_image, .image_unlock = lock_image};
    args.bool_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_BOOL_OUTPUT], sizeof args.bool_output[0]);
    args.dint_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_OUTPUT], sizeof args.dint_output[0]);
    args.dint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_MEMORY], sizeof args.dint_memory[0]);
    args.lint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_LINT_MEMORY], sizeof args.lint_memory[0]);
    CHECK(args.bool_output && args.dint_output && args.dint_memory && args.lint_memory);
    uint64_t backing[VX_AHU_FIELD_COUNT] = {0};
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (cell.host_writer) continue;
        switch (cell.table) {
        case IMAGE_TABLE_BOOL_OUTPUT: args.bool_output[cell.index][cell.bit] = (IEC_BOOL *)&backing[field]; break;
        case IMAGE_TABLE_DINT_OUTPUT: args.dint_output[cell.index] = (IEC_UDINT *)&backing[field]; break;
        case IMAGE_TABLE_DINT_MEMORY: args.dint_memory[cell.index] = (IEC_UDINT *)&backing[field]; break;
        case IMAGE_TABLE_LINT_MEMORY: args.lint_memory[cell.index] = &backing[field]; break;
        default: CHECK(false);
        }
    }
    backing[VX_AHU_FIELD_IEC_ABI_VERSION] = 1;
    backing[VX_AHU_FIELD_IEC_SCAN_SEQ] = 1;
    backing[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ] = reserved_frame;
    vx_wb_output_image_t image;
    CHECK(vx_wb_output_bind(&image, &args, vx_ahu_image_elements, IMAGE_TABLE_COUNT) == VX_WB_OUTPUT_OK);
    CHECK(vx_g1_session_output(s, &image) == 0);
    CHECK(atomic_load(&s->output_write) == 1);
    CHECK(s->outputs[0].image.bits[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ] == expected_frame);
    /* The IEC mailbox cannot acknowledge an older superseded input. */
    backing[VX_AHU_FIELD_IEC_SCAN_SEQ] = 2;
    backing[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ] = expected_frame - 1;
    CHECK(vx_g1_session_output(s, &image) == -1 && atomic_load(&s->fault));
    CHECK(atomic_load(&s->output_write) == 1);
    free(args.bool_output); free(args.dint_output); free(args.dint_memory); free(args.lint_memory);
}

int main(void)
{
    vx_g1_session_t session;
    /* FIFO used frame 1 here (age 75 ms) and retained that same 75 ms lag on
     * every scan, even though each newly published frame was only 15 ms old. */
    startup_backlog(&session);
    for (unsigned scan = 1; scan <= 6; ++scan) {
        now_ms = 1075 + 20 * (scan - 1);
        expected_frame = scan + 3;
        CHECK(vx_g1_session_input(&session, reserve, NULL) == 0);
        CHECK(session.active.frame == scan + 3);
        CHECK(reserved_frame == session.active.frame);
        CHECK(reserved_clock == now_ms);
        CHECK(now_ms - session.active.produced_ms == 15);
        CHECK(atomic_load(&session.input_read) == atomic_load(&session.input_write));
        CHECK(reservations == scan);
        if (scan != 6) CHECK(deliver(&session, scan + 4, 1080 + 20 * (scan - 1)));
    }
    /* Without new input a scan may reuse the image, but never refreshes its
     * production stamp. Exactly 100 ms still faults before reserving writes. */
    const uint64_t produced = session.active.produced_ms;
    now_ms = produced + 99;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == 0);
    CHECK(session.active.produced_ms == produced && reservations == 7);
    now_ms = produced + 100;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == -1);
    CHECK(atomic_load(&session.fault) && reservations == 7);

    /* An expired superseded image cannot hide a valid complete newer image. */
    startup_backlog(&session);
    now_ms = 1100;
    expected_frame = 4;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == 0);
    CHECK(reserved_frame == 4 && now_ms - session.active.produced_ms == 40);
    CHECK(!atomic_load(&session.fault));
    startup_backlog(&session);
    now_ms = 1160;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == -1);
    CHECK(session.active.frame == 4 && atomic_load(&session.fault) && reservations == 0);

    /* A captured newest frame remains an atomic whole after all ring slots
     * are reused; frames published later remain pending for the next scan. */
    startup_backlog(&session);
    now_ms = 1075;
    expected_frame = 4;
    publish_during_reserve = &session;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == 0);
    CHECK(session.active.frame == 4 && atomic_load(&session.input_read) == 4 &&
          atomic_load(&session.input_write) == 8);
    CHECK(reserve(NULL, session.active.image.writes, session.active.image.count) == 0);
    now_ms = 1095;
    expected_frame = 8;
    CHECK(vx_g1_session_input(&session, reserve, NULL) == 0);
    CHECK(reserved_frame == 8 && session.active.produced_ms == 1075);
    check_completed_ack(&session);

    /* Coalescing happens only on the consumer side. Producer overrun remains
     * an error, which the worker converts to a session fault. */
    startup_backlog(&session);
    CHECK(!deliver(&session, 5, 1080));
    CHECK(atomic_load(&session.input_write) == 4 && atomic_load(&session.input_read) == 0);
    CHECK(session.last_frame == 4 && session.last_input_ms == 1060);
    puts("G1 input queue: latest complete snapshot, retained timestamps, expiry and overflow passed");
    return 0;
}
