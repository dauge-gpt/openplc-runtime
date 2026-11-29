// SPDX-License-Identifier: GPL-3.0-only

#include "program_locations.h"

#include "vx_ahu_abi.h"

int vx_wb_program_validate_locations(const plugin_program_location_t *locations, size_t count)
{
    if (!locations || count < VX_AHU_FIELD_COUNT) {
        return VX_WB_LOCATIONS_MISSING;
    }

    unsigned char seen[VX_AHU_FIELD_COUNT] = {0};
    size_t matched = 0;
    for (size_t i = 0; i < count; ++i) {
        const plugin_program_location_t location = locations[i];
        for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
            const vx_ahu_cell_t expected = vx_ahu_cells[field];
            if (location.table != expected.table ||
                location.index != expected.index ||
                location.bit != expected.bit) {
                continue;
            }
            if (seen[field]) {
                return VX_WB_LOCATIONS_DUPLICATE;
            }
            if (!location.configuration_global) {
                return VX_WB_LOCATIONS_NOT_CONFIG_GLOBAL;
            }
            seen[field] = 1;
            ++matched;
            break;
        }
    }
    return matched == VX_AHU_FIELD_COUNT ? VX_WB_LOCATIONS_OK : VX_WB_LOCATIONS_MISSING;
}
