// SPDX-License-Identifier: GPL-3.0-only

#include "output_image.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do {                                                 \
    if (!(condition)) {                                                        \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                  \
        exit(EXIT_FAILURE);                                                    \
    }                                                                          \
} while (0)

typedef struct {
    plugin_runtime_args_t args;
    IEC_BOOL (*bool_output)[8];
    IEC_UDINT *dint_output;
    IEC_UDINT *dint_memory;
    IEC_ULINT *lint_memory;
} sdk_image_t;

static struct {
    bool locked;
    unsigned lock_count;
    unsigned unlock_count;
    IEC_UDINT *change_after_read;
} locking;

static void lock_image(void)
{
    CHECK(!locking.locked);
    locking.locked = true;
    ++locking.lock_count;
}

static void unlock_image(void)
{
    CHECK(locking.locked);
    locking.locked = false;
    ++locking.unlock_count;
    if (locking.change_after_read) {
        *locking.change_after_read = 0;
        locking.change_after_read = NULL;
    }
}

static void allocate_image(sdk_image_t *fixture)
{
    const uint32_t bo = vx_ahu_image_elements[IMAGE_TABLE_BOOL_OUTPUT];
    const uint32_t dout = vx_ahu_image_elements[IMAGE_TABLE_DINT_OUTPUT];
    const uint32_t dm = vx_ahu_image_elements[IMAGE_TABLE_DINT_MEMORY];
    const uint32_t lm = vx_ahu_image_elements[IMAGE_TABLE_LINT_MEMORY];
    plugin_runtime_args_t *args = &fixture->args;

    fixture->bool_output = calloc(bo, sizeof fixture->bool_output[0]);
    fixture->dint_output = calloc(dout, sizeof fixture->dint_output[0]);
    fixture->dint_memory = calloc(dm, sizeof fixture->dint_memory[0]);
    fixture->lint_memory = calloc(lm, sizeof fixture->lint_memory[0]);
    CHECK(fixture->bool_output && fixture->dint_output && fixture->dint_memory && fixture->lint_memory);
    args->bool_output = calloc(bo, sizeof args->bool_output[0]);
    args->dint_output = calloc(dout, sizeof args->dint_output[0]);
    args->dint_memory = calloc(dm, sizeof args->dint_memory[0]);
    args->lint_memory = calloc(lm, sizeof args->lint_memory[0]);
    CHECK(args->bool_output && args->dint_output && args->dint_memory && args->lint_memory);

    for (size_t byte = 0; byte < bo; ++byte) {
        for (size_t bit = 0; bit < 8; ++bit) {
            args->bool_output[byte][bit] = &fixture->bool_output[byte][bit];
        }
    }
    for (size_t index = 0; index < dout; ++index) args->dint_output[index] = &fixture->dint_output[index];
    for (size_t index = 0; index < dm; ++index) args->dint_memory[index] = &fixture->dint_memory[index];
    for (size_t index = 0; index < lm; ++index) args->lint_memory[index] = &fixture->lint_memory[index];
    args->image_lock = lock_image;
    args->image_unlock = unlock_image;
}

static void release_image(sdk_image_t *fixture)
{
    free(fixture->args.bool_output);
    free(fixture->args.dint_output);
    free(fixture->args.dint_memory);
    free(fixture->args.lint_memory);
    free(fixture->bool_output);
    free(fixture->dint_output);
    free(fixture->dint_memory);
    free(fixture->lint_memory);
}

static void write_cell(sdk_image_t *fixture, vx_ahu_field_t field, uint64_t bits)
{
    const vx_ahu_cell_t cell = vx_ahu_cells[field];
    switch (cell.table) {
    case IMAGE_TABLE_BOOL_OUTPUT:
        fixture->bool_output[cell.index][cell.bit] = (IEC_BOOL)bits;
        return;
    case IMAGE_TABLE_DINT_OUTPUT:
        fixture->dint_output[cell.index] = (IEC_UDINT)bits;
        return;
    case IMAGE_TABLE_DINT_MEMORY:
        fixture->dint_memory[cell.index] = (IEC_UDINT)bits;
        return;
    case IMAGE_TABLE_LINT_MEMORY:
        fixture->lint_memory[cell.index] = bits;
        return;
    }
    CHECK(false);
}

static void expect_rejected(vx_wb_output_image_t *image, vx_wb_output_snapshot_t *snapshot,
                            vx_wb_output_status_t expected, bool should_lock)
{
    const unsigned old_locks = locking.lock_count;
    const uint64_t last_scan = image->last_scan;
    const vx_wb_output_snapshot_t old = *snapshot;
    CHECK(vx_wb_output_capture(image, snapshot) == expected);
    CHECK(memcmp(&old, snapshot, sizeof old) == 0);
    CHECK(!locking.locked && locking.lock_count == old_locks + should_lock);
    CHECK(locking.unlock_count == locking.lock_count);
    CHECK(image->last_scan == last_scan);
}

int main(void)
{
    sdk_image_t fixture = {0};
    vx_wb_output_image_t output;
    vx_wb_output_snapshot_t snapshot = {0};
    uint32_t sizes[VX_AHU_TABLE_COUNT];
    uint32_t real_bits;
    uint64_t lreal_bits;
    memcpy(sizes, vx_ahu_image_elements, sizeof sizes);
    allocate_image(&fixture);

    sizes[IMAGE_TABLE_BOOL_OUTPUT] = 0;
    CHECK(vx_wb_output_bind(&output, &fixture.args, sizes, VX_AHU_TABLE_COUNT) ==
          VX_WB_OUTPUT_INVALID_LAYOUT);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_ARGUMENT, false);
    memcpy(sizes, vx_ahu_image_elements, sizeof sizes);
    CHECK(vx_wb_output_bind(&output, &fixture.args, sizes, VX_AHU_TABLE_COUNT - 1) ==
          VX_WB_OUTPUT_INVALID_LAYOUT);
    CHECK(vx_wb_output_bind(&output, &fixture.args, sizes, VX_AHU_TABLE_COUNT) == VX_WB_OUTPUT_OK);
    fixture.args.image_lock = NULL; /* Caller does not keep the SDK arguments alive. */

    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_WRONG_ABI, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_ABI_VERSION, VX_AHU_ABI_VERSION);
    write_cell(&fixture, VX_AHU_FIELD_IEC_SCAN_SEQ, 43);
    write_cell(&fixture, VX_AHU_FIELD_IEC_AHU_STATE, VX_AHU_AHU_STATE_OFF);
    write_cell(&fixture, VX_AHU_FIELD_IEC_HIGHEST_EVENT_SEQ, 39);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_COUNT, 2);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_00_SEQ, 37);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_00_SCAN_SEQ, 40);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_00_KIND, VX_AHU_EVENT_KIND_ALARM_RISE);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_00_VALUE_BITS, 1);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_SEQ, 38);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_SCAN_SEQ, 43);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_KIND, VX_AHU_EVENT_KIND_COMMAND_RESULT);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_02_VALUE_BITS, UINT64_MAX);
    write_cell(&fixture, VX_AHU_FIELD_IO_OUTPUTS_HEALTHY, 1);
    CHECK(vx_ahu_real_encode(-40.0f, &real_bits) == 0);
    CHECK(vx_ahu_lreal_encode(-0.0, &lreal_bits) == 0);
    write_cell(&fixture, VX_AHU_FIELD_IO_OUTPUTS_VALVE, real_bits);
    write_cell(&fixture, VX_AHU_FIELD_IEC_PID_P, lreal_bits);
    locking.change_after_read = fixture.args.dint_output[vx_ahu_cells[VX_AHU_FIELD_IO_OUTPUTS_VALVE].index];
    CHECK(vx_wb_output_capture(&output, &snapshot) == VX_WB_OUTPUT_OK);
    CHECK(snapshot.bits[VX_AHU_FIELD_IO_OUTPUTS_VALVE] == real_bits);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_PID_P] == lreal_bits);
    CHECK(snapshot.bits[VX_AHU_FIELD_IO_OUTPUTS_HEALTHY] == 1);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_EVENT_00_SEQ] == 37);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_EVENT_01_SEQ] == 38);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_EVENT_02_VALUE_BITS] == 0);
    CHECK(snapshot.bits[VX_AHU_FIELD_HOST_ABI_VERSION] == 0 && output.last_scan == 43);

    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_STALE_SCAN, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_SCAN_SEQ, 42);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_STALE_SCAN, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_SCAN_SEQ, 44);
    const size_t pid_p = vx_ahu_cells[VX_AHU_FIELD_IEC_PID_P].index;
    fixture.args.lint_memory[pid_p] = NULL;
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_MISSING_CELL, true);
    fixture.args.lint_memory[pid_p] = &fixture.lint_memory[pid_p];

    write_cell(&fixture, VX_AHU_FIELD_IEC_PID_P, UINT64_C(0x7ff8000000000000));
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_PID_P, lreal_bits);
    write_cell(&fixture, VX_AHU_FIELD_IO_OUTPUTS_HEALTHY, 2);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IO_OUTPUTS_HEALTHY, 0);
    write_cell(&fixture, VX_AHU_FIELD_IEC_AHU_STATE, VX_AHU_AHU_STATE_RESERVED_MANUAL);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_AHU_STATE, VX_AHU_AHU_STATE_OFF);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_COUNT, 33);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_COUNT, 2);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_SEQ, 37);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_SEQ, 38);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_01_SCAN_SEQ, 100);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_VALUE, true);
    write_cell(&fixture, VX_AHU_FIELD_IEC_EVENT_COUNT, 0);
    CHECK(vx_wb_output_capture(&output, &snapshot) == VX_WB_OUTPUT_OK);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_SCAN_SEQ] == 44);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_EVENT_00_SEQ] == 0);

    vx_wb_output_detach(&output);
    expect_rejected(&output, &snapshot, VX_WB_OUTPUT_INVALID_ARGUMENT, false);
    fixture.args.image_lock = lock_image;
    CHECK(vx_wb_output_bind(&output, &fixture.args, sizes, VX_AHU_TABLE_COUNT) == VX_WB_OUTPUT_OK);
    write_cell(&fixture, VX_AHU_FIELD_IEC_SCAN_SEQ, 1);
    CHECK(vx_wb_output_capture(&output, &snapshot) == VX_WB_OUTPUT_OK);
    CHECK(snapshot.bits[VX_AHU_FIELD_IEC_SCAN_SEQ] == 1);
    release_image(&fixture);
    return EXIT_SUCCESS;
}
