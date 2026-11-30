// SPDX-License-Identifier: GPL-3.0-only
/* Compile the worker codec directly to exercise its private parser without
 * sockets. The IPC test separately exercises the built library and threads. */
#include "../g1_session.c"
#include "g1_input_fixture.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%d: %s\n", __LINE__, #c); exit(1); } } while (0)
static void report_switch(int position) { (void)position; }

static void fresh(vx_g1_session_t *s)
{
    memset(s, 0, sizeof *s);
    s->args.set_switch_position = report_switch;
    strcpy(s->args.program_md5, "0123456789abcdef0123456789abcdef");
    strcpy(s->boot, "11111111-1111-4111-8111-111111111111");
    strcpy(s->session, "22222222-2222-4222-8222-222222222222");
    s->epoch = 1;
    s->next_tx_seq = 1;
    atomic_init(&s->accepted, false); atomic_init(&s->fault, false);
    atomic_init(&s->input_write, 0); atomic_init(&s->input_read, 0);
}

static cJSON *accept_message(vx_g1_session_t *s)
{
    cJSON *root = envelope(s, "ACCEPT");
    cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "payload");
    cJSON_AddStringToObject(p, "runtime_sha", VX_G1_RUNTIME_SHA);
    cJSON_AddStringToObject(p, "plugin_abi", "vx.wb.g1/1");
    cJSON_AddNumberToObject(p, "features", 7);
    cJSON_AddStringToObject(p, "map_sha256", VX_G1_MAP_SHA256);
    cJSON_AddStringToObject(p, "app_abi_sha256", VX_AHU_ABI_SHA256);
    cJSON_AddStringToObject(p, "program_md5", s->args.program_md5);
    cJSON_AddFalseToObject(p, "physical_output_permit");
    cJSON_AddTrueToObject(p, "run_permit");
    return root;
}

int main(void)
{
    vx_g1_session_t session;
    for (int scenario = 0; scenario < 11; ++scenario) {
        fresh(&session);
        cJSON *root = accept_message(&session);
        cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "payload");
        switch (scenario) {
        case 1: cJSON_ReplaceItemInObjectCaseSensitive(p, "runtime_sha", cJSON_CreateString("wrong")); break;
        case 2: cJSON_ReplaceItemInObjectCaseSensitive(p, "physical_output_permit", cJSON_CreateTrue()); break;
        case 3: cJSON_AddNumberToObject(root, "protocol", 1); break;
        case 4: cJSON_ReplaceItemInObjectCaseSensitive(root, "seq", cJSON_CreateString("01")); break;
        case 5: cJSON_ReplaceItemInObjectCaseSensitive(root, "epoch", cJSON_CreateNumber(1.5)); break;
        case 6: cJSON_ReplaceItemInObjectCaseSensitive(root, "protocol", cJSON_CreateTrue()); break;
        case 7: cJSON_ReplaceItemInObjectCaseSensitive(p, "features", cJSON_CreateNumber(3)); break;
        case 8: cJSON_ReplaceItemInObjectCaseSensitive(p, "run_permit", cJSON_CreateFalse()); break;
        case 9: cJSON_AddNullToObject(p, "unknown"); break;
        case 10: cJSON_ReplaceItemInObjectCaseSensitive(root, "boot_id", cJSON_CreateString("wrong")); break;
        }
        char *bytes = cJSON_PrintUnformatted(root); CHECK(bytes);
        CHECK(receive_message(&session, bytes, strlen(bytes)) == (scenario == 0));
        CHECK(atomic_load(&session.accepted) == (scenario == 0));
        CHECK(!vx_g1_session_ready(&session)); /* ACCEPT never allows a scan on its own. */
        if (scenario == 0) CHECK(!receive_message(&session, bytes, strlen(bytes))); /* replay */
        cJSON_free(bytes); cJSON_Delete(root);
    }
    /* Exercise the same complete input used by the real endpoint test. This
     * runs even in environments that prohibit creating Unix socket endpoints. */
    static const int input_scenarios[] = {0, 4, 5, 6, 9, 10, 11, 12};
    for (size_t i = 0; i < sizeof input_scenarios / sizeof input_scenarios[0]; ++i) {
        const int scenario = input_scenarios[i];
        fresh(&session);
        cJSON *root = accept_message(&session);
        char *bytes = cJSON_PrintUnformatted(root); CHECK(bytes);
        CHECK(receive_message(&session, bytes, strlen(bytes)));
        cJSON_free(bytes); cJSON_Delete(root);
        root = envelope(&session, "INPUT_FRAME");
        cJSON_ReplaceItemInObjectCaseSensitive(root, "payload",
            g1_test_input_payload(scenario, mono_ms() + (scenario == 4 ? 1000 : 0)));
        if (scenario >= 10) {
            /* These are valid ABI commands/edges, rejected specifically by
             * G1's value-only transport rather than by an unrelated field. */
            const cJSON *values = item(item(root, "payload"), "values");
            vx_ahu_input_value_t prepared[VX_AHU_FIELD_COUNT];
            size_t count = 0;
            for (const cJSON *row = values->child; row; row = row->next) {
                uint64_t bits;
                CHECK(string_u64(cJSON_GetArrayItem(row, 2), &bits));
                prepared[count++] = (vx_ahu_input_value_t){
                    (vx_ahu_field_t)cJSON_GetArrayItem(row, 0)->valueint,
                    (vx_ahu_type_t)cJSON_GetArrayItem(row, 1)->valueint, bits};
            }
            vx_wb_input_image_t image;
            CHECK(vx_wb_input_prepare(&image, prepared, count, NULL) == VX_AHU_INPUT_OK);
        }
        bytes = cJSON_PrintUnformatted(root); CHECK(bytes);
        CHECK(receive_message(&session, bytes, strlen(bytes)) == (scenario == 0));
        CHECK(vx_g1_session_ready(&session) == (scenario == 0));
        CHECK(atomic_load(&session.input_write) == (scenario == 0 ? 1u : 0u));
        if (scenario == 0) {
            CHECK(session.inputs[0].image.count == 374);
            CHECK(session.inputs[0].frame == 1);
        }
        cJSON_free(bytes); cJSON_Delete(root);
    }
    static const char *bad[] = {
        "{\"runtime_sha\\u0000junk\":\"a\"}", "{\"runtime_sha\":\"a\\u0000junk\"}",
        "{\"x\":\"\xc0\xaf\"}", "{\"x\":\"\xed\xa0\x80\"}", "{\"x\":\"\xf4\x90\x80\x80\"}",
        "{\"x\":\"\xe2\x82\"}", "{\"x\":\"\x80\"}"
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
        CHECK(!valid_json_bytes((const unsigned char *)bad[i], strlen(bad[i])));
    const unsigned char valid[] = "{\"x\":\"\xd0\x90\xe2\x82\xac\xf0\x90\x80\x80\"}";
    CHECK(valid_json_bytes(valid, sizeof valid - 1));
    CHECK(valid_json_bytes((const unsigned char *)"\"\\\\u0000\"", 9));
    puts("G1 codec: identity, replay, complete input/quality, numeric types and UTF-8 passed");
    return 0;
}
