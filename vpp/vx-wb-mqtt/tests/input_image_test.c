// SPDX-License-Identifier: GPL-3.0-only

#include "input_image.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do {                                                 \
    if (!(condition)) {                                                        \
        fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                  \
        exit(EXIT_FAILURE);                                                    \
    }                                                                          \
} while (0)

typedef struct {
    plugin_input_batch_entry_t reserved[VX_AHU_FIELD_COUNT];
    unsigned calls;
    size_t count;
    bool reject;
} test_journal_t;

static int reserve_once(void *context, const plugin_input_batch_entry_t *writes, size_t count)
{
    test_journal_t *journal = context;
    ++journal->calls;
    if (journal->reject) return -7;
    CHECK(count <= VX_AHU_FIELD_COUNT);
    journal->count = count;
    memcpy(journal->reserved, writes, count * sizeof writes[0]);
    return 0;
}

static size_t make_values(vx_ahu_input_value_t *values)
{
    size_t count = 0;
    uint32_t real;
    CHECK(vx_ahu_real_encode(-40.0f, &real) == 0);
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (!cell.host_writer || field == VX_AHU_FIELD_HOST_MONOTONIC_MS) continue;
        uint64_t bits = 0;
        switch (field) {
        case VX_AHU_FIELD_HOST_ABI_VERSION:
            bits = VX_AHU_ABI_VERSION;
            break;
        case VX_AHU_FIELD_HOST_PROFILE_ID:
            bits = 58;
            break;
        case VX_AHU_FIELD_IO_INPUTS_TS:
            bits = real;
            break;
        case VX_AHU_FIELD_HOST_INPUT_QUALITY_TS:
            bits = VX_AHU_QUALITY_GOOD;
            break;
        }
        values[count++] = (vx_ahu_input_value_t){(vx_ahu_field_t)field, (vx_ahu_type_t)cell.type, bits};
    }
    return count;
}

int main(void)
{
    vx_ahu_input_value_t values[VX_AHU_FIELD_COUNT];
    vx_wb_input_image_t image = {0};
    test_journal_t journal = {0};
    vx_ahu_field_t problem_field;
    const size_t count = make_values(values);

    CHECK(vx_wb_input_reserve(&image, 250, reserve_once, &journal) != 0);
    CHECK(journal.calls == 0);
    CHECK(vx_wb_input_prepare(&image, values, count, &problem_field) == VX_AHU_INPUT_OK);
    CHECK(image.count == count + 1);
    CHECK(vx_wb_input_reserve(&image, 400, reserve_once, &journal) == 0);
    CHECK(journal.calls == 1 && journal.count == image.count);

    size_t supplied = 0;
    size_t reserved = 0;
    for (unsigned field = 0; field < VX_AHU_FIELD_COUNT; ++field) {
        const vx_ahu_cell_t cell = vx_ahu_cells[field];
        if (!cell.host_writer) continue;
        const plugin_input_batch_entry_t entry = journal.reserved[reserved++];
        CHECK(entry.table == cell.table && entry.index == cell.index && entry.bit == cell.bit);
        if (field == VX_AHU_FIELD_HOST_MONOTONIC_MS) {
            CHECK(entry.bits == 400);
        } else {
            CHECK(values[supplied].field == (vx_ahu_field_t)field);
            CHECK(entry.bits == values[supplied++].bits);
        }
    }
    CHECK(supplied == count && reserved == journal.count);

    unsigned char old_image[sizeof image];
    memcpy(old_image, &image, sizeof image);
    CHECK(vx_wb_input_prepare(&image, values, count - 1, &problem_field) ==
          VX_AHU_INPUT_MISSING_FIELD);
    CHECK(problem_field == values[count - 1].field);
    CHECK(memcmp(old_image, &image, sizeof image) == 0);

    journal.reject = true;
    CHECK(vx_wb_input_reserve(&image, 420, reserve_once, &journal) == -7);
    CHECK(journal.calls == 2 && journal.reserved[image.clock_index].bits == 400);
    journal.reject = false;
    CHECK(vx_wb_input_reserve(&image, UINT64_C(0x8000000000000000), reserve_once, &journal) == 0);
    CHECK(journal.calls == 3 && journal.reserved[image.clock_index].bits == UINT64_C(0x8000000000000000));

    image.clock_index = 0;
    CHECK(vx_wb_input_reserve(&image, 460, reserve_once, &journal) != 0);
    CHECK(journal.calls == 3);
    return EXIT_SUCCESS;
}
