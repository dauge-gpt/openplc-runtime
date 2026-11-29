// SPDX-License-Identifier: GPL-3.0-only

#include "journal_buffer.h"

#include <cassert>
#include <cstring>

extern "C" void log_error(const char *, ...) {}
extern "C" void log_info(const char *, ...) {}
extern "C" void log_warn(const char *, ...) {}

int main()
{
    IEC_BOOL switch_value = 0;
    IEC_BOOL *inputs[1][8] = {{nullptr, &switch_value}};
    IEC_UDINT temperature = 0;
    IEC_UDINT *analog[1] = {&temperature};
    IEC_ULINT generation = 0;
    IEC_ULINT *mailbox[3] = {nullptr, nullptr, &generation};
    pthread_mutex_t image = PTHREAD_MUTEX_INITIALIZER;
    journal_buffer_ptrs_t pointers{};
    pointers.bool_input = inputs;
    pointers.dint_input = analog;
    pointers.lint_memory = mailbox;
    pointers.table_sizes[JOURNAL_BOOL_INPUT] = 1;
    pointers.table_sizes[JOURNAL_DINT_INPUT] = 1;
    pointers.table_sizes[JOURNAL_LINT_MEMORY] = 3;
    pointers.image_mutex = &image;
    assert(journal_init(&pointers) == 0);
    assert(pthread_mutex_lock(&image) == 0);

    float negative = -12.5F;
    uint32_t temperature_bits;
    std::memcpy(&temperature_bits, &negative, sizeof(temperature_bits));
    plugin_input_batch_entry_t valid[] = {
        {1, 0, 1, IMAGE_TABLE_BOOL_INPUT},
        {temperature_bits, 0, 0, IMAGE_TABLE_DINT_INPUT},
        {UINT64_MAX, 2, 0, IMAGE_TABLE_LINT_MEMORY},
    };
    assert(journal_commit_input_batch(valid, 3) == 0);
    assert(switch_value == 1 && temperature == temperature_bits && generation == UINT64_MAX);

    const plugin_input_batch_entry_t rejected[] = {
        {0, 0, 0, IMAGE_TABLE_BOOL_OUTPUT},              // Output access
        {0, 2, 8, IMAGE_TABLE_BOOL_INPUT},               // Invalid bit / index
        {0, 1, 0, IMAGE_TABLE_LINT_MEMORY},              // Unbound slot
        {0, 3, 0, IMAGE_TABLE_LINT_MEMORY},              // Outside this table
        {0, 0, 1, IMAGE_TABLE_DINT_INPUT},               // Nonzero scalar bit
        {UINT64_C(0x100000000), 0, 0, IMAGE_TABLE_DINT_INPUT}, // Width overflow
        {0, 0, 0, UINT8_MAX},
    };
    for (const auto &bad : rejected)
    {
        const plugin_input_batch_entry_t partial[] = {
            {0, 0, 1, IMAGE_TABLE_BOOL_INPUT},
            {0, 0, 0, IMAGE_TABLE_DINT_INPUT},
            bad,
        };
        assert(journal_commit_input_batch(partial, 3) != 0);
        assert(switch_value == 1 && temperature == temperature_bits && generation == UINT64_MAX);
    }
    assert(journal_commit_input_batch(valid, 0) != 0);
    assert(journal_commit_input_batch(valid, PLUGIN_INPUT_BATCH_MAX_WRITES + 1) != 0);

    /* Forced input keeps its debugger value while the other entries commit. */
    assert(journal_force_set(JOURNAL_BOOL_INPUT, 0, 1, 0) == 0);
    valid[1].bits = 0;
    valid[2].bits = 42;
    assert(journal_commit_input_batch(valid, 3) == 0);
    assert(switch_value == 0 && temperature == 0 && generation == 42);
    assert(journal_force_clear(JOURNAL_BOOL_INPUT, 0, 1) == 0);
    assert(journal_commit_input_batch(valid, 3) == 0);
    assert(switch_value == 1);

    journal_cleanup();
    assert(journal_commit_input_batch(valid, 3) != 0);
    assert(pthread_mutex_unlock(&image) == 0);
    assert(pthread_mutex_destroy(&image) == 0);
}
