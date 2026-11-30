// SPDX-License-Identifier: GPL-3.0-only
/* Compile the worker codec directly to exercise its private parser without
 * sockets. The IPC test separately exercises the built library and threads. */
#include "../g1_session.c"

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
    puts("G1 codec: identity, replay, duplicate keys, numeric types and UTF-8 passed");
    return 0;
}
