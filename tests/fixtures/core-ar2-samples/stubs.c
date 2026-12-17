/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34's sample services in unicorn (tests/test_core_ar2_samples.py): what
 * samples.c and samples.s call or read besides stock's RAM. Stock's slot load and
 * slot clear are stand-ins that write the project's pool table as stock does; the
 * project is a fake object whose vtable's data call gives the table. */
#include <stdint.h>

#define EMPTY_REF ((const uint8_t *)0x4027c548)
#define POOL 0x58

static uint32_t proj_data_fn(void *proj);
static uint8_t proj_data[POOL + 128 * 16];
static const void *proj_vtable[16] = {[0x28 / 4] = (const void *)proj_data_fn};
const void *fake_proj[1] = {proj_vtable};

static uint32_t proj_data_fn(void *proj)
{
    (void)proj;
    return (uint32_t)proj_data;
}

/* stock's app -> project call, reached through a jmp written at its address */
uint32_t app_project_stub(uint32_t app)
{
    (void)app;
    return (uint32_t)fake_proj;
}

static void copy16(uint8_t *to, const uint8_t *from)
{
    int i;
    for (i = 0; i < 16; i++)
        to[i] = from[i];
}

static int same(const uint8_t *a, const uint8_t *b)
{
    int i;
    for (i = 0; i < 16; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* the slot load: ref into slot, or with -1 into the first empty slot from 1 */
int32_t core_drive_load_stock(void *proj, uint32_t *ref, int32_t slot)
{
    uint8_t *t = proj_data + POOL;
    (void)proj;
    if (slot < 0)
        for (slot = 1; slot < 128 && !same(t + 16 * slot, EMPTY_REF); slot++)
            ;
    if (slot >= 128)
        return 0;
    copy16(t + 16 * slot, (const uint8_t *)ref);
    return 1;
}

/* the slot clear: the slot back at the empty reference */
void core_sample_clear_stock(void *proj, int slot)
{
    (void)proj;
    copy16(proj_data + POOL + 16 * slot, EMPTY_REF);
}

uint32_t ref_buf[4];                    /* a test's file reference */

/* ev_sample_slot's one handler: each call kept */
volatile int32_t seen_n, seen_slot[16], seen_how[16];

static void on_slot(int32_t slot, int32_t how)
{
    if (seen_n < 16) {
        seen_slot[seen_n] = slot;
        seen_how[seen_n] = how;
    }
    seen_n++;
}

/* the tables in .data, which the test's image loads (it leaves .rodata out) */
void (*ev_sample_slot[])(int32_t, int32_t) = {on_slot, 0};
const void *core_sample_marks[] = {0};
const void *core_sample_overdraw[] = {0};
const void *core_sound_rows[] = {0};

int32_t core_sample_wave_range(void *view, uint32_t *start, uint32_t *end)
{
    (void)view, (void)start, (void)end;
    return 0;
}

void core_wave_begin(void)
{
}

/* stock's span routine past core's two instructions: a fixed answer, so a test sees it ran */
__asm__(".globl stock_span_stub\n"
        "stock_span_stub:\n"
        "\tmove.l (%sp)+,%d3\n"
        "\tmove.l #0x57570000,%d0\n"
        "\tmove.l #0x57570001,%d1\n"
        "\trts\n"
        ".globl done\n"
        "done:\n"
        "\tbra.s done\n"
        ".globl _start\n"
        "_start:\n"
        "\tbra.s _start\n");
