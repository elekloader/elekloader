/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.39: the machine list's categories (OS 1.74), one place for every
 * mod (analog-rytm-mk2/machines.h, core_machine_sections). The rules for a
 * mod's entry are those of voices-ar2's sections.c (from Modwerk's Rytm base),
 * which held these three sites itself before 0.39.
 *
 * The list menu (0x400def76) and the row draw (0x400dec98) put a dotted line
 * where the category changes from a nonzero one, the icon (0x400de6d8, a
 * switch on 1..14) beside a category's first row. The category is
 * FUN_400df664's: a byte per machine 0..33 at 0x40257d70, 0 for every other
 * number, so a hidden-slot machine sorted above the BD machines and one with
 * home -1, just before DISABLE (14), shared DISABLE's category. Core takes the
 * routine:
 *
 *   m < 34                 stock's byte
 *   34..52, an entry       the first core_machine_sections entry naming the
 *                          slot, if its category is one stock files machines
 *                          under (BD 1, SD 2, CP 4, BT 5, RS 6, HH 7, CY 8,
 *                          CB 9, UT 10, SY 11)
 *   34..52, home -1        15, which no stock machine has: a line above it and
 *                          one between it and DISABLE, and no icon
 *   anything else          0, as stock
 *
 * The track groups' two sort comparators (0x400bdc5e, 0x400bde1c, the same
 * code) order by category, and two SY machines (11) by a map that knows SY
 * DUAL VCO (28), SY CHIP (29) and SY RAW (32) only and throws (map::at) for
 * any other number. Core takes both: stock's answer for stock's machines,
 * a mod's SY machine after stock's three. Run when a list is built or drawn,
 * never in audio. */
#include <stdint.h>
#include "analog-rytm-mk2/machines.h"

#ifndef CATEGORIES
#define CATEGORIES ((const uint8_t *)0x40257d70)
#endif
#ifndef AVAIL
#define AVAIL ((volatile uint8_t *)0x401bf42c)      /* + 2m: home (signed), voice mask */
#endif
#define STOCK_LAST 33
#define SLOT_FIRST 34
#define SLOT_LAST 52
#define CATEGORY_SY 11
#define CATEGORY_HOMELESS 15
#define OFFERED (1u << 1 | 1u << 2 | 1u << 4 | 1u << 5 | 1u << 6 | 1u << 7 | 1u << 8 | 1u << 9 | \
                 1u << 10 | 1u << 11)

extern const struct core_machine_section *const core_machine_sections[];

/* Replaces 0x400df664. The number comes as a long; stock tests it unsigned. */
uint32_t core_machine_category(uint32_t m)
{
    const struct core_machine_section *const *t;
    const struct core_machine_section *e;
    if (m <= STOCK_LAST)
        return CATEGORIES[m];
    if (m < SLOT_FIRST || m > SLOT_LAST)
        return 0;
    for (t = core_machine_sections; *t; t++)
        for (e = *t; e->slot; e++)
            if (e->slot == m) {
                if (e->section < 32 && (OFFERED >> e->section & 1))
                    return e->section;
                goto none;              /* the first entry for a slot decides */
            }
none:
    return (int8_t)AVAIL[2 * m] == -1 ? CATEGORY_HOMELESS : 0;
}

/* Stock's order of its SY machines (the comparators' map), then any mod's. */
static uint32_t sy_rank(uint32_t m)
{
    return m == 28 ? 0 : m == 29 ? 1 : m == 32 ? 2 : 3;
}

/* Replaces both comparators: 1 when machine a sorts before machine b. */
uint32_t core_machine_before(uint32_t a, uint32_t b)
{
    uint32_t ca = core_machine_category(a), cb = core_machine_category(b);
    if (ca == CATEGORY_SY && cb == CATEGORY_SY)
        return sy_rank(a) < sy_rank(b);
    return ca < cb;
}
