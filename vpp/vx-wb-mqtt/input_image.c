// SPDX-License-Identifier: GPL-3.0-only

#include "input_image.h"

#include "image_table_id.h"

_Static_assert((int)VX_AHU_TABLE_BOOL_INPUT == (int)IMAGE_TABLE_BOOL_INPUT, "BOOL input table");
_Static_assert((int)VX_AHU_TABLE_DINT_INPUT == (int)IMAGE_TABLE_DINT_INPUT, "DINT input table");
_Static_assert((int)VX_AHU_TABLE_DINT_MEMORY == (int)IMAGE_TABLE_DINT_MEMORY, "DINT memory table");
_Static_assert((int)VX_AHU_TABLE_LINT_MEMORY == (int)IMAGE_TABLE_LINT_MEMORY, "LINT memory table");
_Static_assert(VX_AHU_FIELD_COUNT <= PLUGIN_INPUT_BATCH_MAX_WRITES, "Runtime batch capacity");

vx_ahu_input_status_t vx_wb_input_prepare(vx_wb_input_image_t *image,
                                         const vx_ahu_input_value_t *values,
                                         size_t count,
                                         vx_ahu_field_t *problem_field)
{
    if (!image) {
        if (problem_field) *problem_field = VX_AHU_FIELD_COUNT;
        return VX_AHU_INPUT_INVALID_ARGUMENT;
    }

    vx_ahu_input_batch_t batch;
    const vx_ahu_input_status_t status = vx_ahu_input_batch_prepare(values, count, &batch,
                                                                    problem_field);
    if (status != VX_AHU_INPUT_OK) {
        return status;
    }

    for (size_t index = 0; index < batch.count; ++index) {
        const vx_ahu_input_write_t *write = &batch.writes[index];
        image->writes[index] = (plugin_input_batch_entry_t){
            .bits = write->bits,
            .index = write->index,
            .bit = write->bit,
            .table = write->table,
        };
    }
    image->count = batch.count;
    image->clock_index = batch.monotonic_index;
    return VX_AHU_INPUT_OK;
}

int vx_wb_input_reserve(vx_wb_input_image_t *image, uint64_t monotonic_ms,
                        plugin_input_batch_sink_t reserve, void *context)
{
    if (!image || !reserve || image->count > VX_AHU_FIELD_COUNT ||
        image->clock_index >= image->count) {
        return -1;
    }

    const vx_ahu_cell_t clock = vx_ahu_cells[VX_AHU_FIELD_HOST_MONOTONIC_MS];
    plugin_input_batch_entry_t *entry = &image->writes[image->clock_index];
    if (entry->table != clock.table || entry->index != clock.index || entry->bit != clock.bit) {
        return -1;
    }
    entry->bits = monotonic_ms;
    return reserve(context, image->writes, image->count);
}
