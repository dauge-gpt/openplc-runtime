// SPDX-License-Identifier: GPL-3.0-only

#include "program_locations.h"

#include "vx_ahu_abi.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do {                                                  \
    if (!(condition)) {                                                         \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                   \
        exit(EXIT_FAILURE);                                                     \
    }                                                                           \
} while (0)

int main(void)
{
    plugin_program_location_t locations[VX_AHU_FIELD_COUNT + 1];
    for (size_t i = 0; i < VX_AHU_FIELD_COUNT; ++i) {
        const vx_ahu_cell_t cell = vx_ahu_cells[VX_AHU_FIELD_COUNT - 1 - i];
        locations[i] = (plugin_program_location_t){cell.index, cell.bit, cell.table, 1};
    }
    locations[VX_AHU_FIELD_COUNT] = (plugin_program_location_t){
        0, 0, VX_AHU_TABLE_INT_MEMORY, 0
    };
    CHECK(vx_wb_program_validate_locations(locations, VX_AHU_FIELD_COUNT + 1) == VX_WB_LOCATIONS_OK);
    CHECK(vx_wb_program_validate_locations(locations, VX_AHU_FIELD_COUNT - 1) == VX_WB_LOCATIONS_MISSING);
    CHECK(vx_wb_program_validate_locations(NULL, VX_AHU_FIELD_COUNT) == VX_WB_LOCATIONS_MISSING);

    const plugin_program_location_t original = locations[0];
    locations[0].table = VX_AHU_TABLE_INT_MEMORY;
    CHECK(vx_wb_program_validate_locations(locations, VX_AHU_FIELD_COUNT) == VX_WB_LOCATIONS_MISSING);
    locations[0] = original;
    locations[0].configuration_global = 0;
    CHECK(vx_wb_program_validate_locations(locations, VX_AHU_FIELD_COUNT) ==
          VX_WB_LOCATIONS_NOT_CONFIG_GLOBAL);
    locations[0] = original;

    locations[VX_AHU_FIELD_COUNT] = original;
    CHECK(vx_wb_program_validate_locations(locations, VX_AHU_FIELD_COUNT + 1) == VX_WB_LOCATIONS_DUPLICATE);
    return EXIT_SUCCESS;
}
