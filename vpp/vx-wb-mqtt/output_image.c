// SPDX-License-Identifier: GPL-3.0-only

#include "output_image.h"

#define CHECK_TABLE(name) _Static_assert((int)IMAGE_TABLE_##name == (int)VX_AHU_TABLE_##name, #name)

CHECK_TABLE(BOOL_INPUT);
CHECK_TABLE(BOOL_OUTPUT);
CHECK_TABLE(BYTE_INPUT);
CHECK_TABLE(BYTE_OUTPUT);
CHECK_TABLE(INT_INPUT);
CHECK_TABLE(INT_OUTPUT);
CHECK_TABLE(DINT_INPUT);
CHECK_TABLE(DINT_OUTPUT);
CHECK_TABLE(LINT_INPUT);
CHECK_TABLE(LINT_OUTPUT);
CHECK_TABLE(INT_MEMORY);
CHECK_TABLE(DINT_MEMORY);
CHECK_TABLE(LINT_MEMORY);
CHECK_TABLE(BOOL_MEMORY);
CHECK_TABLE(COUNT);

_Static_assert(sizeof(IEC_BOOL) == sizeof(uint8_t), "IEC_BOOL size");
_Static_assert(sizeof(IEC_UDINT) == sizeof(uint32_t), "IEC_UDINT size");
_Static_assert(sizeof(IEC_ULINT) == sizeof(uint64_t), "IEC_ULINT size");

enum {
    event_stride = VX_AHU_FIELD_IEC_EVENT_01_SEQ - VX_AHU_FIELD_IEC_EVENT_00_SEQ,
    event_end = VX_AHU_FIELD_IEC_EVENT_31_VALUE_BITS + 1,
    event_capacity = (event_end - VX_AHU_FIELD_IEC_EVENT_00_SEQ) / event_stride
};

void vx_wb_output_detach(vx_wb_output_image_t *image)
{
    if (image) {
        *image = (vx_wb_output_image_t){0};
    }
}

vx_wb_output_status_t vx_wb_output_bind(vx_wb_output_image_t *image,
                                       const plugin_runtime_args_t *args,
                                       const uint32_t *sizes,
                                       size_t size_count)
{
    vx_wb_output_detach(image);
    if (!image || !args || !sizes) {
        return VX_WB_OUTPUT_INVALID_ARGUMENT;
    }
    if (size_count != IMAGE_TABLE_COUNT || !args->image_lock || !args->image_unlock ||
        !args->bool_output || !args->dint_output || !args->dint_memory || !args->lint_memory) {
        return VX_WB_OUTPUT_INVALID_LAYOUT;
    }
    for (size_t table = 0; table < size_count; ++table) {
        if (sizes[table] < vx_ahu_image_elements[table]) {
            return VX_WB_OUTPUT_INVALID_LAYOUT;
        }
    }

    image->lock = args->image_lock;
    image->unlock = args->image_unlock;
    image->bool_output = args->bool_output;
    image->dint_output = args->dint_output;
    image->dint_memory = args->dint_memory;
    image->lint_memory = args->lint_memory;
    return VX_WB_OUTPUT_OK;
}

static vx_wb_output_status_t read_cell(const vx_wb_output_image_t *image,
                                       vx_ahu_cell_t cell, uint64_t *bits)
{
    switch (cell.table) {
    case IMAGE_TABLE_BOOL_OUTPUT: {
        const IEC_BOOL *value = image->bool_output[cell.index][cell.bit];
        if (!value) return VX_WB_OUTPUT_MISSING_CELL;
        *bits = *value;
        return VX_WB_OUTPUT_OK;
    }
    case IMAGE_TABLE_DINT_OUTPUT:
    case IMAGE_TABLE_DINT_MEMORY: {
        IEC_UDINT **table = cell.table == IMAGE_TABLE_DINT_OUTPUT ?
            image->dint_output : image->dint_memory;
        const IEC_UDINT *value = table[cell.index];
        if (!value) return VX_WB_OUTPUT_MISSING_CELL;
        uint32_t raw;
        memcpy(&raw, value, sizeof raw);
        *bits = raw;
        return VX_WB_OUTPUT_OK;
    }
    case IMAGE_TABLE_LINT_MEMORY: {
        const IEC_ULINT *value = image->lint_memory[cell.index];
        if (!value) return VX_WB_OUTPUT_MISSING_CELL;
        memcpy(bits, value, sizeof *bits);
        return VX_WB_OUTPUT_OK;
    }
    }
    return VX_WB_OUTPUT_INVALID_LAYOUT;
}

static bool valid_scalar(vx_ahu_type_t type, uint64_t bits)
{
    float real;
    double lreal;
    switch (type) {
    case VX_AHU_BOOL:
        return bits <= 1;
    case VX_AHU_REAL:
        return vx_ahu_real_decode((uint32_t)bits, &real) == 0;
    case VX_AHU_LREAL:
        return vx_ahu_lreal_decode(bits, &lreal) == 0;
    case VX_AHU_UDINT:
    case VX_AHU_ULINT:
        return true;
    }
    return false;
}

static bool valid_events(const uint64_t *bits, size_t event_count)
{
    uint64_t previous = 0;
    for (size_t event = 0; event < event_count; ++event) {
        const size_t offset = event * event_stride;
        const uint64_t seq = bits[VX_AHU_FIELD_IEC_EVENT_00_SEQ + offset];
        const uint64_t scan = bits[VX_AHU_FIELD_IEC_EVENT_00_SCAN_SEQ + offset];
        const uint64_t kind = bits[VX_AHU_FIELD_IEC_EVENT_00_KIND + offset];
        const uint64_t value = bits[VX_AHU_FIELD_IEC_EVENT_00_VALUE_BITS + offset];
        if (seq <= previous || seq > bits[VX_AHU_FIELD_IEC_HIGHEST_EVENT_SEQ] ||
            scan > bits[VX_AHU_FIELD_IEC_SCAN_SEQ] ||
            kind < VX_AHU_EVENT_KIND_ALARM_RISE || kind > VX_AHU_EVENT_KIND_WARNING_FALL) {
            return false;
        }
        if ((kind == VX_AHU_EVENT_KIND_ALARM_RISE || kind == VX_AHU_EVENT_KIND_ALARM_FALL ||
             kind == VX_AHU_EVENT_KIND_WARNING_RISE || kind == VX_AHU_EVENT_KIND_WARNING_FALL) &&
            value > 1) {
            return false;
        }
        previous = seq;
    }
    return true;
}

static bool valid_mailbox(const uint64_t *bits)
{
    const uint64_t app_flags = VX_AHU_APP_FLAG_PROGRAM_ENABLED | VX_AHU_APP_FLAG_AUTO_REQUESTED |
        VX_AHU_APP_FLAG_ACKNOWLEDGED | VX_AHU_APP_FLAG_RESET_ALLOWED | VX_AHU_APP_FLAG_PID_ENABLED |
        VX_AHU_APP_FLAG_PID_SATURATED;
    if (bits[VX_AHU_FIELD_IEC_AHU_STATE] > VX_AHU_AHU_STATE_ALARM ||
        bits[VX_AHU_FIELD_IEC_RESULT_STATUS] > VX_AHU_RESULT_STATUS_REJECTED ||
        bits[VX_AHU_FIELD_IEC_RESULT_CODE] > VX_AHU_RESULT_CODE_STORAGE_FAULT ||
        (bits[VX_AHU_FIELD_IEC_APP_FLAGS] & ~app_flags) != 0) {
        return false;
    }
    for (size_t field = VX_AHU_FIELD_IEC_FEEDBACK_STATUS_VALVE;
         field <= VX_AHU_FIELD_IEC_FEEDBACK_STATUS_VALVE_DOWN; ++field) {
        if (bits[field] > VX_AHU_FEEDBACK_STATUS_MATCHED) return false;
    }
    return true;
}

vx_wb_output_status_t vx_wb_output_capture(vx_wb_output_image_t *image,
                                          vx_wb_output_snapshot_t *snapshot)
{
    if (!image || !snapshot || !image->lock) {
        return VX_WB_OUTPUT_INVALID_ARGUMENT;
    }

    vx_wb_output_snapshot_t candidate = {0};
    vx_wb_output_status_t status = VX_WB_OUTPUT_OK;
    image->lock();
    for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (cell.host_writer) continue;
        status = read_cell(image, cell, &candidate.bits[field]);
        if (status != VX_WB_OUTPUT_OK) break;
    }
    image->unlock();
    if (status != VX_WB_OUTPUT_OK) {
        return status;
    }
    if (candidate.bits[VX_AHU_FIELD_IEC_ABI_VERSION] != VX_AHU_ABI_VERSION) {
        return VX_WB_OUTPUT_WRONG_ABI;
    }

    const uint64_t scan = candidate.bits[VX_AHU_FIELD_IEC_SCAN_SEQ];
    if (image->have_scan && scan <= image->last_scan) {
        return VX_WB_OUTPUT_STALE_SCAN;
    }
    for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (!cell.host_writer && !valid_scalar((vx_ahu_type_t)cell.type, candidate.bits[field])) {
            return VX_WB_OUTPUT_INVALID_VALUE;
        }
    }
    const uint64_t event_count = candidate.bits[VX_AHU_FIELD_IEC_EVENT_COUNT];
    if (event_count > event_capacity || !valid_events(candidate.bits, (size_t)event_count) ||
        !valid_mailbox(candidate.bits)) {
        return VX_WB_OUTPUT_INVALID_VALUE;
    }
    for (size_t field = VX_AHU_FIELD_IEC_EVENT_00_SEQ + (size_t)event_count * event_stride;
         field < event_end; ++field) {
        candidate.bits[field] = 0;
    }

    *snapshot = candidate;
    image->last_scan = scan;
    image->have_scan = true;
    return VX_WB_OUTPUT_OK;
}
