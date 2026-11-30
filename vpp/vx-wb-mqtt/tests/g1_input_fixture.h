// SPDX-License-Identifier: GPL-3.0-only
#ifndef VX_G1_INPUT_FIXTURE_H
#define VX_G1_INPUT_FIXTURE_H

/* Shared by codec and endpoint tests: a complete frame with REAL -40 and
 * matching GOOD quality. Scenario 9 reproduces a nonzero MISSING sample. */
static cJSON *g1_test_input_payload(int scenario, uint64_t produced_ms)
{
    cJSON *payload = cJSON_CreateObject();
    char produced[32];
    snprintf(produced, sizeof produced, "%llu", (unsigned long long)produced_ms);
    cJSON_AddStringToObject(payload, "produced_mono_ms", produced);
    cJSON_AddNumberToObject(payload, "ttl_ms", 100);
    cJSON_AddStringToObject(payload, "frame_id", "1");
    cJSON *values = cJSON_AddArrayToObject(payload, "values");
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        if (!vx_ahu_cells[field].host_writer || field == VX_AHU_FIELD_HOST_MONOTONIC_MS ||
            (scenario == 5 && field == VX_AHU_FIELD_HOST_PROFILE_ID)) continue;
        uint64_t bits = 0;
        if (field == VX_AHU_FIELD_HOST_ABI_VERSION || field == VX_AHU_FIELD_HOST_INPUT_FRAME_SEQ ||
            field == VX_AHU_FIELD_HOST_IO_EPOCH) bits = 1;
        if (field == VX_AHU_FIELD_HOST_PROFILE_ID) bits = 58;
        if (field == VX_AHU_FIELD_HOST_HOST_FLAGS) bits = VX_AHU_HOST_FLAG_SIMULATION;
        if (field == VX_AHU_FIELD_IO_INPUTS_TS)
            bits = scenario == 6 ? UINT32_C(0x7fc00000) : UINT32_C(0xc2200000);
        if (field == VX_AHU_FIELD_HOST_INPUT_QUALITY_TS)
            bits = scenario == 9 ? VX_AHU_QUALITY_MISSING : VX_AHU_QUALITY_GOOD;
        if (scenario == 10) {
            if (field == VX_AHU_FIELD_HOST_EDGE_COUNT || field == VX_AHU_FIELD_HOST_EDGE_00_SEQ ||
                field == VX_AHU_FIELD_HOST_EDGE_00_VALUE) bits = 1;
            if (field == VX_AHU_FIELD_HOST_EDGE_00_CHANNEL_KIND_CODE)
                bits = VX_AHU_FIELD_IO_INPUTS_TZ_ALARM; /* Valid digital edge. */
        }
        if (scenario == 11 && field == VX_AHU_FIELD_HOST_COMMAND_OP) bits = VX_AHU_COMMAND_AUTO;
        if (scenario == 12 && field == VX_AHU_FIELD_HOST_COMMAND_SEQ) bits = 1;
        cJSON *entry = cJSON_CreateArray();
        cJSON_AddItemToArray(entry, cJSON_CreateNumber(field));
        cJSON_AddItemToArray(entry, cJSON_CreateNumber(vx_ahu_cells[field].type));
        char text[32]; snprintf(text, sizeof text, "%llu", (unsigned long long)bits);
        cJSON_AddItemToArray(entry, cJSON_CreateString(text));
        cJSON_AddItemToArray(values, entry);
    }
    return payload;
}

#endif
