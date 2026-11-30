// SPDX-License-Identifier: GPL-3.0-only

#include "output_image.h"
#include "program_locations.h"
#include "g1_session.h"

static struct wb_plugin {
    bool features_ready;
    bool sizes_ready;
    bool image_bound;
    bool locations_valid;
    uint32_t sizes[IMAGE_TABLE_COUNT];
    vx_wb_output_image_t output;
    vx_g1_session_t session;
} plugin;

int set_vx_runtime_features(uint64_t features)
{
    const uint64_t required = PLUGIN_VX_FEATURE_INPUT_BATCH |
                              PLUGIN_VX_FEATURE_COMPLETED_OUTPUT_SCAN |
                              PLUGIN_VX_FEATURE_PROGRAM_LOCATIONS;
    plugin.features_ready = (features & required) == required;
    return plugin.features_ready ? 0 : -1;
}

int set_image_sizes(const uint32_t *sizes, uint32_t count)
{
    plugin.sizes_ready = sizes && count == IMAGE_TABLE_COUNT;
    if (!plugin.sizes_ready) {
        return -1;
    }
    memcpy(plugin.sizes, sizes, sizeof plugin.sizes);
    return 0;
}

int owns_mode_switch(void)
{
    return 1;
}

int init(void *runtime_args)
{
    const plugin_runtime_args_t *args = runtime_args;
    vx_g1_session_cleanup(&plugin.session);
    plugin.image_bound = false;
    plugin.locations_valid = false;
    vx_wb_output_detach(&plugin.output);
    if (!plugin.features_ready || !plugin.sizes_ready || !args || !args->set_switch_position) {
        return -1;
    }

    /* Present the software STOP interlock before any program can start. */
    args->set_switch_position(0);
    /* Boot-time init receives a minimal image. Require the complete binding
     * only from the loaded-program hook, after Runtime allocates its image. */
    plugin.image_bound = vx_wb_output_bind(&plugin.output, args, plugin.sizes,
                                          IMAGE_TABLE_COUNT) == VX_WB_OUTPUT_OK;
    if (args->log_info) {
        args->log_info("Wirenboard VPP initialized with the scan interlock held in STOP");
    }
    /* No program at boot: remain STOP without a fabricated program identity. */
    if (!plugin.image_bound || !args->program_md5[0]) return 0;
    return vx_g1_session_init(&plugin.session, args);
}

int validate_vx_program_locations(const plugin_program_location_t *locations, size_t count)
{
    if (!plugin.features_ready || !plugin.sizes_ready || !plugin.image_bound) {
        return -1;
    }
    plugin.locations_valid = vx_wb_program_validate_locations(locations, count) == 0;
    return plugin.locations_valid ? 0 : -1;
}

int start_loop(void)
{
    return plugin.locations_valid && vx_g1_session_ready(&plugin.session) ? 0 : -1;
}

int prepare_vx_input_scan(plugin_input_batch_sink_t reserve, void *context)
{
    if (!plugin.locations_valid) return -1;
    return vx_g1_session_input(&plugin.session, reserve, context);
}

int complete_vx_output_scan(void)
{
    if (!plugin.locations_valid) return -1;
    return vx_g1_session_output(&plugin.session, &plugin.output);
}

int stop_loop(void)
{
    vx_g1_session_cleanup(&plugin.session);
    if (plugin.session.args.set_switch_position) plugin.session.args.set_switch_position(0);
    return 0;
}

void cleanup(void)
{
    stop_loop();
    plugin = (struct wb_plugin){0};
}
