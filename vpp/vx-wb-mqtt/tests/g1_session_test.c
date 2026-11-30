// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include "g1_session.h"
#include "cJSON.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "%d: %s\n", __LINE__, #condition); exit(1); } } while (0)
static atomic_int switch_position, stop_count;
static void report_switch(int position) { atomic_store(&switch_position, position); }
static void stop(const char *reason) { CHECK(reason); atomic_fetch_add(&stop_count, 1); }
static void lock_image(void) {}
static unsigned reserves;
static int reserve(void *context, const plugin_input_batch_entry_t *entries, size_t count)
{
    CHECK(context && entries && count == 374);
    bool negative_real = false;
    const vx_ahu_cell_t cell = vx_ahu_cells[VX_AHU_FIELD_IO_INPUTS_TS];
    for (size_t i = 0; i < count; ++i)
        if (entries[i].table == cell.table && entries[i].index == cell.index && entries[i].bit == cell.bit)
            negative_real = entries[i].bits == UINT32_C(0xc2200000); /* REAL -40 */
    CHECK(negative_real);
    ++reserves;
    return 0;
}
static void pause_ms(void) { const struct timespec delay = {0, 1000000}; nanosleep(&delay, NULL); }
static bool wait_switch(int position)
{
    for (int i = 0; i < 600; ++i) { if (atomic_load(&switch_position) == position) return true; pause_ms(); }
    return false;
}
static bool wait_fault(vx_g1_session_t *s)
{
    for (int i = 0; i < 600; ++i) { if (atomic_load(&s->fault) && atomic_load(&switch_position) == 0) return true; pause_ms(); }
    return false;
}
static void add_u64(cJSON *p, const char *name, uint64_t value)
{
    char text[32]; snprintf(text, sizeof text, "%llu", (unsigned long long)value);
    cJSON_AddStringToObject(p, name, text);
}
static uint64_t now_ms(void)
{
    struct timespec now; CHECK(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}
static cJSON *receive_json(int fd)
{
    struct pollfd p = {.fd = fd, .events = POLLIN}; CHECK(poll(&p, 1, 1000) == 1);
    char packet[VX_G1_PACKET_MAX + 1]; ssize_t size = recv(fd, packet, VX_G1_PACKET_MAX, 0); CHECK(size > 0);
    packet[size] = 0; cJSON *result = cJSON_Parse(packet); CHECK(result); return result;
}
static void send_json(int fd, cJSON *object)
{
    char *text = cJSON_PrintUnformatted(object); CHECK(text);
    CHECK(send(fd, text, strlen(text), MSG_NOSIGNAL) == (ssize_t)strlen(text));
    cJSON_free(text); cJSON_Delete(object);
}
static cJSON *message(const char *type, const char *seq)
{
    cJSON *result = cJSON_CreateObject();
    cJSON_AddNumberToObject(result, "protocol", 1);
    cJSON_AddStringToObject(result, "type", type);
    cJSON_AddStringToObject(result, "boot_id", "11111111-1111-4111-8111-111111111111");
    cJSON_AddStringToObject(result, "session_id", "22222222-2222-4222-8222-222222222222");
    cJSON_AddNumberToObject(result, "epoch", 1);
    cJSON_AddStringToObject(result, "seq", seq);
    cJSON_AddObjectToObject(result, "payload"); return result;
}
static cJSON *input_frame(int scenario)
{
    cJSON *result = message("INPUT_FRAME", "2");
    cJSON *p = cJSON_GetObjectItemCaseSensitive(result, "payload");
    add_u64(p, "produced_mono_ms", now_ms() + (scenario == 4 ? 1000 : 0));
    cJSON_AddNumberToObject(p, "ttl_ms", 100);
    cJSON_AddStringToObject(p, "frame_id", "1");
    cJSON *values = cJSON_AddArrayToObject(p, "values");
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        if (!vx_ahu_cells[field].host_writer || field == VX_AHU_FIELD_HOST_MONOTONIC_MS ||
            (scenario == 5 && field == VX_AHU_FIELD_HOST_PROFILE_ID)) continue;
        uint64_t bits = 0;
        if (field == VX_AHU_FIELD_HOST_ABI_VERSION || field == VX_AHU_FIELD_HOST_INPUT_FRAME_SEQ ||
            field == VX_AHU_FIELD_HOST_IO_EPOCH) bits = 1;
        if (field == VX_AHU_FIELD_HOST_PROFILE_ID) bits = 58;
        if (field == VX_AHU_FIELD_HOST_HOST_FLAGS) bits = VX_AHU_HOST_FLAG_SIMULATION;
        if (field == VX_AHU_FIELD_IO_INPUTS_TS) bits = scenario == 6 ? UINT32_C(0x7fc00000) : UINT32_C(0xc2200000);
        cJSON *entry = cJSON_CreateArray();
        cJSON_AddItemToArray(entry, cJSON_CreateNumber(field));
        cJSON_AddItemToArray(entry, cJSON_CreateNumber(vx_ahu_cells[field].type));
        char text[32]; snprintf(text, sizeof text, "%llu", (unsigned long long)bits);
        cJSON_AddItemToArray(entry, cJSON_CreateString(text)); cJSON_AddItemToArray(values, entry);
    }
    return result;
}

static void run_scenario(int scenario)
{
    char directory[] = "/tmp/vx-g1-test.XXXXXX"; CHECK(mkdtemp(directory));
    char path[108]; snprintf(path, sizeof path, "%s/io.sock", directory);
    int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0); CHECK(listener >= 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX}; strcpy(address.sun_path, path);
    CHECK(bind(listener, (struct sockaddr *)&address, sizeof address) == 0); CHECK(chmod(path, 0600) == 0);
    CHECK(listen(listener, 1) == 0);
    char pid[32]; snprintf(pid, sizeof pid, "%ld", (long)getpid());
    CHECK(setenv("VX_G1_IPC_PATH", path, 1) == 0); CHECK(setenv("VX_G1_SUPERVISOR_PID", pid, 1) == 0);
    CHECK(setenv("VX_G1_BOOT_ID", "11111111-1111-4111-8111-111111111111", 1) == 0);
    CHECK(setenv("VX_G1_SESSION_ID", "22222222-2222-4222-8222-222222222222", 1) == 0);
    CHECK(setenv("VX_G1_EPOCH", "1", 1) == 0);
    plugin_runtime_args_t args = {.set_switch_position = report_switch, .request_plc_stop = stop,
        .image_lock = lock_image, .image_unlock = lock_image};
    strcpy(args.program_md5, "0123456789abcdef0123456789abcdef");
    vx_g1_session_t session;
    atomic_store(&switch_position, 0); atomic_store(&stop_count, 0); reserves = 0;
    CHECK(vx_g1_session_init(&session, &args) == 0);
    CHECK(vx_g1_session_input(&session, reserve, &session) == -1); CHECK(reserves == 0);
    struct pollfd pending = {.fd = listener, .events = POLLIN}; CHECK(poll(&pending, 1, 1000) == 1);
    int client = accept(listener, NULL, NULL); CHECK(client >= 0);
    cJSON *hello = receive_json(client);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(hello, "type")->valuestring, "HELLO") == 0);
    cJSON_ReplaceItemInObjectCaseSensitive(hello, "type", cJSON_CreateString("ACCEPT"));
    cJSON *payload = cJSON_GetObjectItemCaseSensitive(hello, "payload");
    cJSON_AddTrueToObject(payload, "run_permit");
    if (scenario == 1) cJSON_ReplaceItemInObjectCaseSensitive(payload, "app_abi_sha256", cJSON_CreateString("bad"));
    if (scenario == 2) cJSON_ReplaceItemInObjectCaseSensitive(payload, "physical_output_permit", cJSON_CreateTrue());
    if (scenario == 3) cJSON_AddNumberToObject(hello, "protocol", 1);
    send_json(client, hello);
    if (scenario >= 1 && scenario <= 3) { CHECK(wait_fault(&session)); goto done; }
    send_json(client, input_frame(scenario));
    if (scenario >= 4 && scenario <= 6) { CHECK(wait_fault(&session)); goto done; }
    CHECK(wait_switch(1)); CHECK(vx_g1_session_ready(&session));
    CHECK(vx_g1_session_input(&session, reserve, &session) == 0); CHECK(reserves == 1);
    /* Match a completed IEC mailbox with an exact consumed input-frame ACK. */
    args.bool_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_BOOL_OUTPUT], sizeof args.bool_output[0]);
    args.dint_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_OUTPUT], sizeof args.dint_output[0]);
    args.dint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_MEMORY], sizeof args.dint_memory[0]);
    args.lint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_LINT_MEMORY], sizeof args.lint_memory[0]);
    uint64_t backing[VX_AHU_FIELD_COUNT] = {0};
    for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field]; if (cell.host_writer) continue;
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
    backing[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ] = 1;
    vx_wb_output_image_t output;
    CHECK(vx_wb_output_bind(&output, &args, vx_ahu_image_elements, IMAGE_TABLE_COUNT) == VX_WB_OUTPUT_OK);
    CHECK(vx_g1_session_output(&session, &output) == 0);
    cJSON *received = receive_json(client);
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(received, "type")->valuestring, "OUTPUT_FRAME") == 0);
    payload = cJSON_GetObjectItemCaseSensitive(received, "payload");
    CHECK(strcmp(cJSON_GetObjectItemCaseSensitive(payload, "consumed_frame_id")->valuestring, "1") == 0);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(payload, "values")) == 318);
    cJSON_Delete(received);
    free(args.bool_output); free(args.dint_output); free(args.dint_memory); free(args.lint_memory);
    if (scenario == 7) send_json(client, input_frame(0)); /* replay seq=2 */
    if (scenario == 8) { close(client); client = -1; }
    CHECK(wait_fault(&session)); /* otherwise input TTL expires, no new heartbeat */
    CHECK(vx_g1_session_input(&session, reserve, &session) == -1);
done:
    vx_g1_session_cleanup(&session); CHECK(!vx_g1_session_ready(&session));
    if (client >= 0) close(client);
    close(listener); CHECK(unlink(path) == 0); CHECK(rmdir(directory) == 0);
}

int main(void)
{
    for (int scenario = 0; scenario <= 8; ++scenario) run_scenario(scenario);
    puts("G1 session: 9 scenarios passed");
    return 0;
}
