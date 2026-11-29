// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Autonomy®

// Host test: image_tables_zero_outputs clears every output slot and nothing else.

#include "image_tables.h"
#include "journal_buffer.h"
#include "lib/strucpp_abi.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

static uint32_t input_storage;
static uint64_t memory_storage;
static strucpp::LocatedVar descriptors[] = {
    {strucpp::LocatedArea::Input, strucpp::LocatedSize::DWord, 17, 0, {}, &input_storage},
    {strucpp::LocatedArea::Memory, strucpp::LocatedSize::LWord, 121, 0, {}, &memory_storage}
};
static void *global_located_storage[] = {&memory_storage};
static const strucpp::LocatedVar *located_vars() { return descriptors; }
static uint32_t located_count() { return 2; }
static void *const *located_globals() { return global_located_storage; }
static uint32_t located_global_count() { return 1; }

extern "C" {
void log_info(const char *, ...) {}
void log_warn(const char *, ...) {}
void log_error(const char *, ...) {}
void log_debug(const char *, ...) {}
void *plugin_manager_get_symbol(PluginManager *, const char *name)
{
    if (std::strcmp(name, "strucpp_get_located_vars") == 0)
        return reinterpret_cast<void *>(located_vars);
    if (std::strcmp(name, "strucpp_get_located_var_count") == 0)
        return reinterpret_cast<void *>(located_count);
    if (std::strcmp(name, "strucpp_get_located_globals") == 0)
        return reinterpret_cast<void *>(located_globals);
    if (std::strcmp(name, "strucpp_get_located_global_count") == 0)
        return reinterpret_cast<void *>(located_global_count);
    return nullptr;
}
void *plugin_manager_try_get_symbol(PluginManager *, const char *) { return nullptr; }
void journal_apply_and_clear(void) {}
int  journal_write_bool(journal_buffer_type_t, uint16_t, uint8_t, bool) { return 0; }
int  journal_write_byte(journal_buffer_type_t, uint16_t, uint8_t) { return 0; }
int  journal_write_int(journal_buffer_type_t, uint16_t, uint16_t) { return 0; }
int  journal_write_dint(journal_buffer_type_t, uint16_t, uint32_t) { return 0; }
int  journal_write_lint(journal_buffer_type_t, uint16_t, uint64_t) { return 0; }
uint64_t base_tick_ns           = 0;
char    *ext_strucpp_program_md5 = nullptr;
}

static int g_failures = 0;

#define CHECK(cond, what)                                                                          \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            std::printf("  FAIL  %s\n", what);                                                     \
            g_failures++;                                                                          \
        }                                                                                          \
    } while (0)

static int validate_locations(const plugin_program_location_t *locations, size_t count)
{
    CHECK(count == 2, "locations come from the generated program list");
    if (count == 2) {
        const auto &input = locations[0];
        const auto &memory = locations[1];
        CHECK(input.table == IMAGE_TABLE_DINT_INPUT && input.index == 17 && input.bit == 0 &&
                  input.configuration_global == 0, "input location and program-local scope");
        CHECK(memory.table == IMAGE_TABLE_LINT_MEMORY && memory.index == 121 && memory.bit == 0 &&
                  memory.configuration_global == 1, "memory location and configuration scope");
    }
    return 73;
}

static void check_program_locations()
{
    int handle = 0;
    auto *const pm = reinterpret_cast<PluginManager *>(&handle);
    CHECK(image_tables_validate_program_locations(pm, validate_locations) == 73,
          "native program location hook status propagates");
    global_located_storage[0] = nullptr;
    CHECK(image_tables_validate_program_locations(pm, validate_locations) == -1,
          "unbound configuration storage rejected before native hook");
    global_located_storage[0] = &memory_storage;
    descriptors[0].pointer = nullptr;
    CHECK(image_tables_validate_program_locations(pm, validate_locations) == -1,
          "unbound STruC++ descriptor rejected");
    descriptors[0].pointer = &input_storage;
}

int main()
{
    std::printf("image_tables: outputs forced to 0 on stop\n");
    check_program_locations();

    // The tables are heap-allocated and each carries its own length, so the
    // image has to exist before anything can be bound into it. Deliberately
    // UNEQUAL lengths: a zeroing loop driven by one figure passes on a square
    // image and walks off the end of the shortest table on a real one.
    image_sizes_t sizes;
    for (int t = 0; t < IMAGE_TABLE_COUNT; ++t)
        sizes.elements[t] = (uint32_t)(4 + t);
    if (!image_tables_alloc(&sizes))
    {
        std::printf("  FAIL  image_tables_alloc\n");
        return 1;
    }

    image_tables_fill_null_pointers();
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_OUTPUT]; ++i)
        for (int b = 0; b < 8; ++b)
            *g_image.bool_output[i][b] = 1;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_INPUT]; ++i)
        for (int b = 0; b < 8; ++b)
            *g_image.bool_input[i][b] = 1;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_MEMORY]; ++i)
        for (int b = 0; b < 8; ++b)
            *g_image.bool_memory[i][b] = 1;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BYTE_OUTPUT]; ++i)
        *g_image.byte_output[i] = 0xAB;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_OUTPUT]; ++i)
        *g_image.int_output[i] = 0xABCD;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_DINT_OUTPUT]; ++i)
        *g_image.dint_output[i] = 0xABCDEF01u;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_LINT_OUTPUT]; ++i)
        *g_image.lint_output[i] = 0xABCDEF0123456789ull;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_INPUT]; ++i)
        *g_image.int_input[i] = 7;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_MEMORY]; ++i)
        *g_image.int_memory[i] = 9;

    image_tables_zero_outputs();

    bool outputs_zero = true, others_kept = true;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_OUTPUT]; ++i)
        for (int b = 0; b < 8; ++b)
            outputs_zero &= *g_image.bool_output[i][b] == 0;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_INPUT]; ++i)
        for (int b = 0; b < 8; ++b)
            others_kept &= *g_image.bool_input[i][b] == 1;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BOOL_MEMORY]; ++i)
        for (int b = 0; b < 8; ++b)
            others_kept &= *g_image.bool_memory[i][b] == 1;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_BYTE_OUTPUT]; ++i)
        outputs_zero &= *g_image.byte_output[i] == 0;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_OUTPUT]; ++i)
        outputs_zero &= *g_image.int_output[i] == 0;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_DINT_OUTPUT]; ++i)
        outputs_zero &= *g_image.dint_output[i] == 0;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_LINT_OUTPUT]; ++i)
        outputs_zero &= *g_image.lint_output[i] == 0;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_INPUT]; ++i)
        others_kept &= *g_image.int_input[i] == 7;
    for (uint32_t i = 0; i < sizes.elements[IMAGE_TABLE_INT_MEMORY]; ++i)
        others_kept &= *g_image.int_memory[i] == 9;
    CHECK(outputs_zero, "every %Q slot is 0");
    CHECK(others_kept, "inputs and memory are untouched");

    image_tables_clear_null_pointers();
    image_tables_zero_outputs();
    CHECK(true, "zeroing with unbound (NULL) slots does not crash");

    image_tables_free();
    image_tables_zero_outputs();
    CHECK(true, "zeroing with no image allocated does not crash");

    // image_tables_seed_image_from_members pre-load: strucpp accessors are
    // null, so the seed must be a safe no-op. The full seeding path is covered
    // end-to-end against a loaded program.
    if (!image_tables_alloc(&sizes))
    {
        std::printf("  FAIL  image_tables_alloc (seed case)\n");
        return 1;
    }
    image_tables_seed_image_from_members();
    CHECK(true, "seed with no strucpp binding does not crash");
    image_tables_free();

    if (g_failures == 0)
        std::printf("all cases passed\n");
    return g_failures == 0 ? 0 : 1;
}
