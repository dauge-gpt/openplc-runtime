// SPDX-License-Identifier: GPL-3.0-only

#ifndef SCAN_INPUT_BATCH_H
#define SCAN_INPUT_BATCH_H

#include <stddef.h>
#include <stdint.h>

#define PLUGIN_VX_FEATURE_INPUT_BATCH UINT64_C(1)
#define PLUGIN_VX_FEATURE_COMPLETED_OUTPUT_SCAN UINT64_C(2)
#define PLUGIN_VX_FEATURE_PROGRAM_LOCATIONS UINT64_C(4)
#define PLUGIN_INPUT_BATCH_MAX_WRITES 1024u

typedef struct {
    uint64_t bits;
    uint16_t index;
    uint8_t bit;   /* 0 for a scalar, 0..7 for BOOL. */
    uint8_t table; /* image_table_id_t, never a journal_buffer_type_t. */
} plugin_input_batch_entry_t;

/* Call reserve exactly once with a complete input and host-owned mailbox
 * batch during prepare_vx_input_scan. Runtime copies the entries into fixed
 * storage. A successful reserve is published only after the hook returns 0.
 * The sink and context are valid only for the duration of that hook. */
typedef int (*plugin_input_batch_sink_t)(void *context,
                                        const plugin_input_batch_entry_t *writes,
                                        size_t count);

/* Optional C exports resolved by the VX runtime in native plugins. Implement
 * both as a pair. A plugin that requires these hooks shall reject init until
 * set_vx_runtime_features has received PLUGIN_VX_FEATURE_INPUT_BATCH. */
typedef int (*plugin_set_vx_runtime_features_func_t)(uint64_t features);
typedef int (*plugin_prepare_vx_input_scan_func_t)(plugin_input_batch_sink_t reserve,
                                                  void *context);

/* Optional export of the batch owner. Called after a successful single-task
 * IEC scan has completed and its outputs and mailbox have been committed.
 * Copy or enqueue a snapshot without blocking. A nonzero return stops the
 * PLC before another IEC task is released. Shutdown frames are excluded. */
typedef int (*plugin_complete_vx_output_scan_func_t)(void);

typedef struct {
    uint16_t index;
    uint8_t bit; /* 0 for a scalar; 0..7 for BOOL. */
    uint8_t table; /* image_table_id_t. */
    uint8_t configuration_global; /* Listed by STruC++ in locatedGlobals[]. */
} plugin_program_location_t;

/* Optional batch-owner export. Runtime calls this after init for the loaded
 * program and before the first task is released. The view belongs to Runtime
 * and is valid only during this call. Nonzero rejects the program. */
typedef int (*plugin_validate_vx_program_locations_func_t)(
    const plugin_program_location_t *locations, size_t count);

#endif
