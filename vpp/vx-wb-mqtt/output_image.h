// SPDX-License-Identifier: GPL-3.0-only

#ifndef VX_WB_OUTPUT_IMAGE_H
#define VX_WB_OUTPUT_IMAGE_H

#include "plugin_types.h"
#include "vx_ahu_abi.h"

typedef struct {
    uint64_t bits[VX_AHU_FIELD_COUNT];
} vx_wb_output_snapshot_t;

typedef struct {
    void (*lock)(void);
    void (*unlock)(void);
    IEC_BOOL *(*bool_output)[8];
    IEC_UDINT **dint_output;
    IEC_UDINT **dint_memory;
    IEC_ULINT **lint_memory;
    bool have_scan;
    uint64_t last_scan;
} vx_wb_output_image_t;

typedef enum {
    VX_WB_OUTPUT_OK,
    VX_WB_OUTPUT_INVALID_ARGUMENT,
    VX_WB_OUTPUT_INVALID_LAYOUT,
    VX_WB_OUTPUT_MISSING_CELL,
    VX_WB_OUTPUT_INVALID_VALUE,
    VX_WB_OUTPUT_WRONG_ABI,
    VX_WB_OUTPUT_STALE_SCAN
} vx_wb_output_status_t;

/* Called at init with the SDK's set_image_sizes values. Retains needed SDK
 * fields by value. On failure the output image is detached. */
vx_wb_output_status_t vx_wb_output_bind(vx_wb_output_image_t *image,
                                       const plugin_runtime_args_t *args,
                                       const uint32_t *sizes,
                                       size_t size_count);

/* Called once the scan dispatcher has retired a completed IEC task frame.
 * Copies a coherent IEC-only snapshot under the SDK image lock. On failure
 * neither the destination nor the last observed scan changes. On success
 * host-owned slots and inactive event slots are zero. Subsequent calls must
 * see a strictly newer IEC scan sequence in this binding. */
vx_wb_output_status_t vx_wb_output_capture(vx_wb_output_image_t *image,
                                          vx_wb_output_snapshot_t *snapshot);

/* Run before Runtime clears the I/O image or detaches plugin buffers.
 * Bind/capture/detach are serialized by the caller. */
void vx_wb_output_detach(vx_wb_output_image_t *image);

#endif
