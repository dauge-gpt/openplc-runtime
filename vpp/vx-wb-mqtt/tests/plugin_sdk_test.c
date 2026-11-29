// SPDX-License-Identifier: GPL-3.0-only

#include "plugin_types.h"
#include "vx_ahu_abi.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do {                                                 \
    if (!(condition)) {                                                        \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                  \
        exit(EXIT_FAILURE);                                                    \
    }                                                                          \
} while (0)

#define LOAD_SYMBOL(type, name)                                               \
    type name;                                                                 \
    do {                                                                       \
        void *address = dlsym(module, #name);                                   \
        CHECK(address);                                                        \
        _Static_assert(sizeof name == sizeof address, "dlsym pointer size");    \
        memcpy(&name, &address, sizeof name);                                  \
    } while (0)

typedef int (*plugin_init_func)(void *);
typedef int (*plugin_set_sizes_func)(const uint32_t *, uint32_t);
typedef int (*plugin_callback_func)(void);
typedef void (*plugin_cleanup_func)(void);

static unsigned stop_reports;

static void set_switch_position(int position)
{
    CHECK(position == 0);
    ++stop_reports;
}

static void unexpected_image_access(void)
{
    CHECK(false);
}

static int unexpected_reserve(void *context, const plugin_input_batch_entry_t *writes, size_t count)
{
    (void)context;
    (void)writes;
    (void)count;
    CHECK(false);
    return -1;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    void *module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    CHECK(module);

    LOAD_SYMBOL(plugin_set_vx_runtime_features_func_t, set_vx_runtime_features);
    LOAD_SYMBOL(plugin_set_sizes_func, set_image_sizes);
    LOAD_SYMBOL(plugin_init_func, init);
    LOAD_SYMBOL(plugin_callback_func, owns_mode_switch);
    LOAD_SYMBOL(plugin_validate_vx_program_locations_func_t, validate_vx_program_locations);
    LOAD_SYMBOL(plugin_callback_func, start_loop);
    LOAD_SYMBOL(plugin_prepare_vx_input_scan_func_t, prepare_vx_input_scan);
    LOAD_SYMBOL(plugin_complete_vx_output_scan_func_t, complete_vx_output_scan);
    LOAD_SYMBOL(plugin_cleanup_func, cleanup);

    plugin_runtime_args_t args = {
        .image_lock = unexpected_image_access,
        .image_unlock = unexpected_image_access,
        .set_switch_position = set_switch_position,
        .bool_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_BOOL_OUTPUT], sizeof args.bool_output[0]),
        .dint_output = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_OUTPUT], sizeof args.dint_output[0]),
        .dint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_DINT_MEMORY], sizeof args.dint_memory[0]),
        .lint_memory = calloc(vx_ahu_image_elements[IMAGE_TABLE_LINT_MEMORY], sizeof args.lint_memory[0]),
    };
    CHECK(args.bool_output && args.dint_output && args.dint_memory && args.lint_memory);

    plugin_program_location_t locations[VX_AHU_FIELD_COUNT];
    for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        locations[field] = (plugin_program_location_t){cell.index, cell.bit, cell.table, 1};
    }

    const uint64_t required = PLUGIN_VX_FEATURE_INPUT_BATCH |
                              PLUGIN_VX_FEATURE_COMPLETED_OUTPUT_SCAN |
                              PLUGIN_VX_FEATURE_PROGRAM_LOCATIONS;
    CHECK(owns_mode_switch() == 1);
    CHECK(set_image_sizes(vx_ahu_image_elements, IMAGE_TABLE_COUNT) == 0);
    CHECK(set_vx_runtime_features(PLUGIN_VX_FEATURE_INPUT_BATCH) < 0);
    CHECK(init(&args) < 0);
    CHECK(stop_reports == 0);

    const uint32_t boot_sizes[IMAGE_TABLE_COUNT] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
    CHECK(set_vx_runtime_features(required) == 0);
    CHECK(set_image_sizes(boot_sizes, IMAGE_TABLE_COUNT - 1) < 0);
    CHECK(init(&args) < 0);
    CHECK(set_image_sizes(boot_sizes, IMAGE_TABLE_COUNT) == 0);
    CHECK(init(&args) == 0);
    CHECK(stop_reports == 1);
    CHECK(validate_vx_program_locations(locations, VX_AHU_FIELD_COUNT) != 0);
    cleanup();

    CHECK(set_vx_runtime_features(required) == 0);
    CHECK(set_image_sizes(vx_ahu_image_elements, IMAGE_TABLE_COUNT) == 0);
    CHECK(init(&args) == 0);
    CHECK(stop_reports == 2);
    CHECK(validate_vx_program_locations(locations, VX_AHU_FIELD_COUNT - 1) != 0);
    CHECK(validate_vx_program_locations(locations, VX_AHU_FIELD_COUNT) == 0);
    CHECK(start_loop() < 0);
    CHECK(prepare_vx_input_scan(unexpected_reserve, NULL) < 0);
    CHECK(complete_vx_output_scan() < 0);
    cleanup();
    CHECK(validate_vx_program_locations(locations, VX_AHU_FIELD_COUNT) != 0);
    CHECK(init(&args) < 0);

    free(args.bool_output);
    free(args.dint_output);
    free(args.dint_memory);
    free(args.lint_memory);
    CHECK(dlclose(module) == 0);
    return EXIT_SUCCESS;
}
