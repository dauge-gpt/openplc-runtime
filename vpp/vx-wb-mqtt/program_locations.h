// SPDX-License-Identifier: GPL-3.0-only

#ifndef VX_WB_PROGRAM_LOCATIONS_H
#define VX_WB_PROGRAM_LOCATIONS_H

#include "scan_input_batch.h"

typedef enum {
    VX_WB_LOCATIONS_OK,
    VX_WB_LOCATIONS_MISSING,
    VX_WB_LOCATIONS_DUPLICATE,
    VX_WB_LOCATIONS_NOT_CONFIG_GLOBAL
} vx_wb_location_status_t;

#ifdef __cplusplus
extern "C" {
#endif

/* For the native validate_vx_program_locations hook. Match the generated
 * address of each configuration global exactly once. */
int vx_wb_program_validate_locations(const plugin_program_location_t *locations, size_t count);

#ifdef __cplusplus
}
#endif

#endif
