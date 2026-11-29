// SPDX-License-Identifier: GPL-3.0-only

#ifndef VX_WB_INPUT_IMAGE_H
#define VX_WB_INPUT_IMAGE_H

#include "input_batch.h"
#include "scan_input_batch.h"

typedef struct {
    plugin_input_batch_entry_t writes[VX_AHU_FIELD_COUNT];
    size_t count;
    size_t clock_index;
} vx_wb_input_image_t;

/* Prepare on the IPC worker after validating the complete authenticated
 * message. Preserve the previous snapshot if the AHU contract rejects it. */
vx_ahu_input_status_t vx_wb_input_prepare(vx_wb_input_image_t *image,
                                         const vx_ahu_input_value_t *values,
                                         size_t count,
                                         vx_ahu_field_t *problem_field);

/* Use the current local CLOCK_MONOTONIC sample in the scan thread. The
 * caller owns image exclusively for this call. Forward this status from
 * prepare_vx_input_scan so Runtime commits only after successful reserve. */
int vx_wb_input_reserve(vx_wb_input_image_t *image, uint64_t monotonic_ms,
                        plugin_input_batch_sink_t reserve, void *context);

#endif
