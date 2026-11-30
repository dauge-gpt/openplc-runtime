// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include "g1_session.h"
#include "cJSON.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef VX_G1_RUNTIME_SHA
#error Runtime source identity must be supplied by CMake
#endif
#ifndef VX_G1_MAP_SHA256
#error Map source identity must be supplied by CMake
#endif

_Static_assert(ATOMIC_INT_LOCK_FREE == 2 && ATOMIC_BOOL_LOCK_FREE == 2,
               "G1 queues require lock-free integer and boolean atomics");

static uint64_t mono_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return UINT64_MAX;
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static bool decimal(const char *text, uint64_t *value)
{
    if (!text || !*text || (text[0] == '0' && text[1])) return false;
    uint64_t result = 0;
    for (const char *p = text; *p; ++p) {
        if (*p < '0' || *p > '9' || result > (UINT64_MAX - (unsigned)(*p - '0')) / 10u)
            return false;
        result = result * 10u + (unsigned)(*p - '0');
    }
    *value = result;
    return true;
}

static bool uuid(const char *text)
{
    if (!text || strlen(text) != 36) return false;
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (text[i] != '-') return false;
        } else if (!((text[i] >= '0' && text[i] <= '9') || (text[i] >= 'a' && text[i] <= 'f')))
            return false;
    }
    return true;
}

static bool md5(const char *text)
{
    if (strnlen(text, PLUGIN_PROGRAM_MD5_SIZE) != 32) return false;
    for (size_t i = 0; i < 32; ++i)
        if (!((text[i] >= '0' && text[i] <= '9') || (text[i] >= 'a' && text[i] <= 'f')))
            return false;
    return true;
}

static const cJSON *item(const cJSON *root, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(root, key);
}

static bool text_equals(const cJSON *root, const char *key, const char *expected)
{
    const cJSON *value = item(root, key);
    return cJSON_IsString(value) && strcmp(value->valuestring, expected) == 0;
}

static bool number(const cJSON *value, uint32_t max, uint32_t *out)
{
    if (!cJSON_IsNumber(value) || !(value->valuedouble >= 0 && value->valuedouble <= max)) return false;
    *out = (uint32_t)value->valuedouble;
    return value->valuedouble == *out;
}

static bool string_u64(const cJSON *value, uint64_t *out)
{
    return cJSON_IsString(value) && decimal(value->valuestring, out);
}

/* Exact object keys also reject duplicate keys before interpreting values. */
static bool keys(const cJSON *root, const char *const *expected, size_t count)
{
    if (!cJSON_IsObject(root) || (size_t)cJSON_GetArraySize(root) != count) return false;
    for (size_t i = 0; i < count; ++i) {
        size_t seen = 0;
        for (const cJSON *p = root->child; p; p = p->next)
            if (p->string && strcmp(p->string, expected[i]) == 0) ++seen;
        if (seen != 1) return false;
    }
    return true;
}

static void add_u64(cJSON *object, const char *key, uint64_t value)
{
    char buffer[32];
    snprintf(buffer, sizeof buffer, "%" PRIu64, value);
    cJSON_AddStringToObject(object, key, buffer);
}

static cJSON *envelope(vx_g1_session_t *s, const char *type)
{
    cJSON *message = cJSON_CreateObject();
    cJSON_AddNumberToObject(message, "protocol", 1);
    cJSON_AddStringToObject(message, "type", type);
    cJSON_AddStringToObject(message, "boot_id", s->boot);
    cJSON_AddStringToObject(message, "session_id", s->session);
    cJSON_AddNumberToObject(message, "epoch", s->epoch);
    add_u64(message, "seq", s->next_tx_seq++);
    cJSON_AddObjectToObject(message, "payload");
    return message;
}

static int send_json(int fd, cJSON *object)
{
    char *bytes = cJSON_PrintUnformatted(object);
    cJSON_Delete(object);
    if (!bytes) return -1;
    const size_t size = strlen(bytes);
    const ssize_t sent = size <= VX_G1_PACKET_MAX ? send(fd, bytes, size, MSG_DONTWAIT | MSG_NOSIGNAL) : -1;
    cJSON_free(bytes);
    return sent == (ssize_t)size ? 0 : -1;
}

static int send_hello(vx_g1_session_t *s, int fd)
{
    cJSON *message = envelope(s, "HELLO");
    cJSON *p = cJSON_GetObjectItemCaseSensitive(message, "payload");
    cJSON_AddStringToObject(p, "runtime_sha", VX_G1_RUNTIME_SHA);
    cJSON_AddStringToObject(p, "plugin_abi", "vx.wb.g1/1");
    cJSON_AddNumberToObject(p, "features", 7);
    cJSON_AddStringToObject(p, "map_sha256", VX_G1_MAP_SHA256);
    cJSON_AddStringToObject(p, "app_abi_sha256", VX_AHU_ABI_SHA256);
    cJSON_AddStringToObject(p, "program_md5", s->args.program_md5);
    cJSON_AddFalseToObject(p, "physical_output_permit");
    return send_json(fd, message);
}

static bool accept_identity(vx_g1_session_t *s, const cJSON *p)
{
    static const char *const expected[] = {"runtime_sha", "plugin_abi", "features", "map_sha256",
        "app_abi_sha256", "program_md5", "physical_output_permit", "run_permit"};
    uint32_t features;
    return keys(p, expected, sizeof expected / sizeof expected[0]) &&
        text_equals(p, "runtime_sha", VX_G1_RUNTIME_SHA) && text_equals(p, "plugin_abi", "vx.wb.g1/1") &&
        number(item(p, "features"), 7, &features) && features == 7 &&
        text_equals(p, "map_sha256", VX_G1_MAP_SHA256) && text_equals(p, "app_abi_sha256", VX_AHU_ABI_SHA256) &&
        text_equals(p, "program_md5", s->args.program_md5) &&
        cJSON_IsFalse(item(p, "physical_output_permit")) && cJSON_IsTrue(item(p, "run_permit"));
}

static bool input(vx_g1_session_t *s, const cJSON *p)
{
    static const char *const expected[] = {"produced_mono_ms", "ttl_ms", "frame_id", "values"};
    uint64_t produced, frame;
    uint32_t ttl;
    const uint64_t now = mono_ms();
    const cJSON *values = item(p, "values");
    if (!keys(p, expected, 4) || !string_u64(item(p, "produced_mono_ms"), &produced) ||
        !string_u64(item(p, "frame_id"), &frame) || frame <= s->last_frame ||
        !number(item(p, "ttl_ms"), 100, &ttl) || ttl != 100 || now < produced || now - produced >= ttl ||
        !cJSON_IsArray(values) || cJSON_GetArraySize(values) > VX_AHU_FIELD_COUNT) return false;
    vx_ahu_input_value_t prepared[VX_AHU_FIELD_COUNT];
    size_t count = 0;
    uint64_t frame_field = 0, epoch_field = UINT64_MAX, flags = 0;
    for (const cJSON *entry = values->child; entry; entry = entry->next) {
        uint32_t field, type;
        uint64_t bits;
        if (!cJSON_IsArray(entry) || cJSON_GetArraySize(entry) != 3 ||
            !number(cJSON_GetArrayItem(entry, 0), VX_AHU_FIELD_COUNT - 1, &field) ||
            !number(cJSON_GetArrayItem(entry, 1), VX_AHU_LREAL, &type) ||
            !string_u64(cJSON_GetArrayItem(entry, 2), &bits)) return false;
        prepared[count++] = (vx_ahu_input_value_t){(vx_ahu_field_t)field, (vx_ahu_type_t)type, bits};
        /* G1 may coalesce complete value snapshots. Queued edges and commands
         * need a separate delivery/ACK contract and must never be superseded. */
        if ((field == VX_AHU_FIELD_HOST_EDGE_COUNT || field == VX_AHU_FIELD_HOST_COMMAND_OP ||
             field == VX_AHU_FIELD_HOST_COMMAND_SEQ) && bits != 0) return false;
        if (field == VX_AHU_FIELD_HOST_INPUT_FRAME_SEQ) frame_field = bits;
        if (field == VX_AHU_FIELD_HOST_IO_EPOCH) epoch_field = bits;
        if (field == VX_AHU_FIELD_HOST_HOST_FLAGS) flags = bits;
    }
    if (frame_field != frame || epoch_field != s->epoch || !(flags & VX_AHU_HOST_FLAG_SIMULATION)) return false;
    const unsigned write = atomic_load_explicit(&s->input_write, memory_order_relaxed);
    const unsigned read = atomic_load_explicit(&s->input_read, memory_order_acquire);
    if (write - read >= VX_G1_QUEUE_SIZE) return false;
    vx_g1_input_t *destination = &s->inputs[write % VX_G1_QUEUE_SIZE];
    if (vx_wb_input_prepare(&destination->image, prepared, count, NULL) != VX_AHU_INPUT_OK) return false;
    destination->produced_ms = produced;
    destination->frame = frame;
    atomic_store_explicit(&s->input_write, write + 1, memory_order_release);
    s->last_frame = frame;
    s->last_input_ms = produced;
    s->args.set_switch_position(1);
    return true;
}

/* cJSON uses NUL-terminated strings and does not itself validate UTF-8.
 * Reject embedded NUL (including its JSON escape) before any strcmp lookup. */
static bool valid_json_bytes(const unsigned char *bytes, size_t size)
{
    bool escaped = false;
    for (size_t i = 0; i < size;) {
        const unsigned char first = bytes[i];
        if (first < 0x80) {
            if (!first) return false;
            if (escaped && first == 'u' && size - i >= 5 && !memcmp(bytes + i, "u0000", 5)) return false;
            escaped = first == '\\' && !escaped;
            ++i;
            continue;
        }
        escaped = false;
        unsigned needed, point;
        if (first >= 0xc2 && first <= 0xdf) { needed = 1; point = first & 0x1f; }
        else if (first >= 0xe0 && first <= 0xef) { needed = 2; point = first & 0x0f; }
        else if (first >= 0xf0 && first <= 0xf4) { needed = 3; point = first & 0x07; }
        else return false;
        if (size - i <= needed) return false;
        for (unsigned j = 1; j <= needed; ++j) {
            if ((bytes[i + j] & 0xc0) != 0x80) return false;
            point = (point << 6) | (bytes[i + j] & 0x3f);
        }
        if ((needed == 2 && point < 0x800) || (needed == 3 && point < 0x10000) ||
            (point >= 0xd800 && point <= 0xdfff) || point > 0x10ffff) return false;
        i += needed + 1;
    }
    return true;
}

static bool receive_message(vx_g1_session_t *s, const char *bytes, size_t size)
{
    if (!valid_json_bytes((const unsigned char *)bytes, size)) return false;
    static const char *const expected[] = {"protocol", "type", "boot_id", "session_id", "epoch", "seq", "payload"};
    const char *end = NULL;
    cJSON *message = cJSON_ParseWithLengthOpts(bytes, size + 1, &end, 1);
    uint32_t protocol, epoch;
    uint64_t seq;
    bool ok = message && end == bytes + size && keys(message, expected, 7) &&
        number(item(message, "protocol"), 1, &protocol) && protocol == 1 &&
        text_equals(message, "boot_id", s->boot) && text_equals(message, "session_id", s->session) &&
        number(item(message, "epoch"), UINT32_MAX, &epoch) && epoch == s->epoch &&
        string_u64(item(message, "seq"), &seq) && seq != 0 && seq == s->last_rx_seq + 1;
    if (ok && s->last_rx_seq == 0) {
        ok = text_equals(message, "type", "ACCEPT") && accept_identity(s, item(message, "payload"));
        if (ok) atomic_store_explicit(&s->accepted, true, memory_order_release);
    } else if (ok) {
        ok = text_equals(message, "type", "INPUT_FRAME") && input(s, item(message, "payload"));
    }
    if (ok) s->last_rx_seq = seq;
    cJSON_Delete(message);
    return ok;
}

static int send_output(vx_g1_session_t *s, int fd, const vx_g1_output_t *output)
{
    cJSON *message = envelope(s, "OUTPUT_FRAME");
    cJSON *p = cJSON_GetObjectItemCaseSensitive(message, "payload");
    add_u64(p, "scan_seq", output->image.bits[VX_AHU_FIELD_IEC_SCAN_SEQ]);
    add_u64(p, "consumed_frame_id", output->image.bits[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ]);
    add_u64(p, "produced_mono_ms", output->produced_ms);
    cJSON_AddFalseToObject(p, "physical_output_permit");
    cJSON *values = cJSON_AddArrayToObject(p, "values");
    for (size_t field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        if (vx_ahu_cells[field].host_writer) continue;
        cJSON *entry = cJSON_CreateArray();
        cJSON_AddItemToArray(entry, cJSON_CreateNumber((double)field));
        cJSON_AddItemToArray(entry, cJSON_CreateNumber(vx_ahu_cells[field].type));
        char buffer[32];
        snprintf(buffer, sizeof buffer, "%" PRIu64, output->image.bits[field]);
        cJSON_AddItemToArray(entry, cJSON_CreateString(buffer));
        cJSON_AddItemToArray(values, entry);
    }
    return send_json(fd, message);
}

static int read_cgroup(pid_t pid, char *out, size_t capacity)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%ld/cgroup", (long)pid);
    FILE *file = fopen(path, "re");
    if (!file) return -1;
    const size_t size = fread(out, 1, capacity - 1, file);
    const int result = !ferror(file) && feof(file) && size > 0 ? 0 : -1;
    fclose(file);
    out[size] = 0;
    return result;
}

static int connect_supervisor(vx_g1_session_t *s)
{
    struct stat metadata;
    if (lstat(s->path, &metadata) || !S_ISSOCK(metadata.st_mode) ||
        (metadata.st_mode & 0777) != 0600 || metadata.st_uid != geteuid()) return -1;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    memcpy(address.sun_path, s->path, strlen(s->path) + 1);
    struct ucred peer;
    socklen_t size = sizeof peer;
    char own[4096], remote[4096];
    if (connect(fd, (struct sockaddr *)&address, sizeof address) ||
        getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) || size != sizeof peer ||
        peer.pid != s->supervisor_pid || peer.uid != geteuid() || peer.gid != getegid() ||
        read_cgroup(getpid(), own, sizeof own) || read_cgroup(peer.pid, remote, sizeof remote) ||
        strcmp(own, remote)) {
        close(fd);
        return -1;
    }
    return fd;
}

void vx_g1_session_fault(vx_g1_session_t *s)
{
    atomic_store_explicit(&s->fault, true, memory_order_release);
    atomic_store_explicit(&s->accepted, false, memory_order_release);
    s->args.set_switch_position(0);
    if (s->args.request_plc_stop) s->args.request_plc_stop("G1 IPC/freshness/queue fault");
}

static void *worker(void *context)
{
    vx_g1_session_t *s = context;
    const int fd = connect_supervisor(s);
    if (fd < 0) { vx_g1_session_fault(s); return NULL; }
    bool ok = send_hello(s, fd) == 0;
    const uint64_t started = mono_ms();
    char packet[VX_G1_PACKET_MAX + 1];
    while (ok && !atomic_load_explicit(&s->stopping, memory_order_acquire) &&
           !atomic_load_explicit(&s->fault, memory_order_acquire)) {
        const uint64_t now = mono_ms();
        if ((s->last_input_ms && (now < s->last_input_ms || now - s->last_input_ms >= 100)) ||
            (!s->last_input_ms && now - started >= 500)) { ok = false; break; }
        struct pollfd watched = {.fd = fd, .events = POLLIN};
        const int result = poll(&watched, 1, 2);
        if (result < 0 && errno == EINTR) continue;
        if (result < 0 || watched.revents & (POLLERR | POLLHUP | POLLNVAL)) { ok = false; break; }
        if (watched.revents & POLLIN) {
            struct iovec vector = {.iov_base = packet, .iov_len = VX_G1_PACKET_MAX};
            struct msghdr message = {.msg_iov = &vector, .msg_iovlen = 1};
            ssize_t count = recvmsg(fd, &message, MSG_DONTWAIT | MSG_TRUNC);
            if (count <= 0 || count > VX_G1_PACKET_MAX || message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) {
                ok = false; break;
            }
            packet[count] = 0;
            if (memchr(packet, 0, (size_t)count) || !receive_message(s, packet, (size_t)count)) { ok = false; break; }
        }
        unsigned read = atomic_load_explicit(&s->output_read, memory_order_relaxed);
        const unsigned write = atomic_load_explicit(&s->output_write, memory_order_acquire);
        while (ok && read != write) {
            ok = send_output(s, fd, &s->outputs[read % VX_G1_QUEUE_SIZE]) == 0;
            if (ok) atomic_store_explicit(&s->output_read, ++read, memory_order_release);
        }
    }
    if (!atomic_load_explicit(&s->stopping, memory_order_acquire)) vx_g1_session_fault(s);
    close(fd);
    return NULL;
}

int vx_g1_session_init(vx_g1_session_t *s, const plugin_runtime_args_t *args)
{
    memset(s, 0, sizeof *s);
    s->args = *args;
    atomic_init(&s->stopping, false);
    atomic_init(&s->accepted, false);
    atomic_init(&s->fault, false);
    atomic_init(&s->input_write, 0); atomic_init(&s->input_read, 0);
    atomic_init(&s->output_write, 0); atomic_init(&s->output_read, 0);
    const char *path = getenv("VX_G1_IPC_PATH");
    if (!path) return 0;
    uint64_t pid, epoch;
    const char *boot = getenv("VX_G1_BOOT_ID"), *session = getenv("VX_G1_SESSION_ID");
    if (path[0] != '/' || strlen(path) >= sizeof s->path || !uuid(boot) || !uuid(session) ||
        !decimal(getenv("VX_G1_SUPERVISOR_PID"), &pid) || !pid || pid > INT_MAX ||
        !decimal(getenv("VX_G1_EPOCH"), &epoch) || !epoch || epoch > UINT32_MAX || !md5(args->program_md5)) return -1;
    strcpy(s->path, path); strcpy(s->boot, boot); strcpy(s->session, session);
    s->supervisor_pid = (pid_t)pid; s->epoch = (uint32_t)epoch;
    s->next_tx_seq = 1;
    if (pthread_create(&s->thread, NULL, worker, s)) return -1;
    s->thread_started = true;
    return 0;
}

void vx_g1_session_cleanup(vx_g1_session_t *s)
{
    atomic_store_explicit(&s->stopping, true, memory_order_release);
    if (s->thread_started) pthread_join(s->thread, NULL);
    s->thread_started = false;
    atomic_store_explicit(&s->accepted, false, memory_order_release);
}

bool vx_g1_session_ready(vx_g1_session_t *s)
{
    return atomic_load_explicit(&s->accepted, memory_order_acquire) &&
        !atomic_load_explicit(&s->fault, memory_order_acquire) &&
        atomic_load_explicit(&s->input_write, memory_order_acquire) != 0;
}

int vx_g1_session_input(vx_g1_session_t *s, plugin_input_batch_sink_t reserve, void *context)
{
    if (!vx_g1_session_ready(s)) return -1;
    const unsigned read = atomic_load_explicit(&s->input_read, memory_order_relaxed);
    const unsigned write = atomic_load_explicit(&s->input_write, memory_order_acquire);
    if (read != write) {
        /* G1 inputs are complete value snapshots, without queued edges. Use
         * the newest published image so a startup backlog cannot consume its
         * freshness budget on every later scan. Keep all captured slots owned
         * by this consumer until the copy completes; the worker may publish
         * subsequent slots, but cannot reuse this one before the release. */
        s->active = s->inputs[(write - 1) % VX_G1_QUEUE_SIZE];
        s->have_active = true;
        atomic_store_explicit(&s->input_read, write, memory_order_release);
    }
    const uint64_t now = mono_ms();
    if (!s->have_active || now < s->active.produced_ms || now - s->active.produced_ms >= 100 ||
        vx_wb_input_reserve(&s->active.image, now, reserve, context)) {
        atomic_store_explicit(&s->fault, true, memory_order_release);
        return -1;
    }
    return 0;
}

int vx_g1_session_output(vx_g1_session_t *s, vx_wb_output_image_t *image)
{
    if (!vx_g1_session_ready(s)) return -1;
    const unsigned write = atomic_load_explicit(&s->output_write, memory_order_relaxed);
    const unsigned read = atomic_load_explicit(&s->output_read, memory_order_acquire);
    vx_g1_output_t *out = &s->outputs[write % VX_G1_QUEUE_SIZE];
    if (write - read >= VX_G1_QUEUE_SIZE || vx_wb_output_capture(image, &out->image) != VX_WB_OUTPUT_OK ||
        out->image.bits[VX_AHU_FIELD_IEC_CONSUMED_INPUT_FRAME_SEQ] != s->active.frame) {
        atomic_store_explicit(&s->fault, true, memory_order_release);
        return -1;
    }
    out->produced_ms = mono_ms();
    atomic_store_explicit(&s->output_write, write + 1, memory_order_release);
    return 0;
}
