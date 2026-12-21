/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2's machine list categories (mods/core-ar2/machcat.c) on the computer: stock's category
 * table and the machine table's home bytes are stand-ins here, the mods' entries two tables of the
 * test's own. Prints one line per check and exits 1 on any failure. Built and run by
 * tests/test_core_ar2_machcat_host.py. */
#include <stdint.h>
#include <stdio.h>

static uint8_t host_categories[34];
static uint8_t host_avail[2 * 53];
#define CATEGORIES host_categories
#define AVAIL host_avail
#include "../mods/core-ar2/machcat.c"

/* one mod's table: slot 36 a BD machine (1), 39 SY (11), 41 a section stock does not offer (3),
 * 42 named twice (the first wins: 7); a second mod's: 40 SY, 42 again (not the first), 46 CP */
static const struct core_machine_section t1[] = {
    {36, 1, {0, 0}}, {39, 11, {0, 0}}, {41, 3, {0, 0}}, {42, 7, {0, 0}}, {42, 9, {0, 0}}, {0, 0, {0, 0}},
};
static const struct core_machine_section t2[] = {
    {40, 11, {0, 0}}, {42, 2, {0, 0}}, {46, 4, {0, 0}}, {0, 0, {0, 0}},
};
const struct core_machine_section *const core_machine_sections[] = {t1, t2, 0, 0};

static int fails;

static void check(const char *what, uint32_t got, uint32_t want)
{
    int ok = got == want;
    printf("%s %s: %u (want %u)\n", ok ? "ok  " : "FAIL", what, (unsigned)got, (unsigned)want);
    fails += !ok;
}

int main(void)
{
    int i;
    for (i = 0; i < 34; i++)
        host_categories[i] = (uint8_t)(i % 12);
    host_categories[28] = host_categories[29] = host_categories[32] = CATEGORY_SY;
    host_categories[27] = 14;
    host_avail[2 * 41] = 0xff;          /* home -1, an unoffered entry */
    host_avail[2 * 45] = 0xff;          /* home -1, no entry (the MIDI machine's case) */
    host_avail[2 * 46] = 0xff;          /* home -1 with an entry */
    host_avail[2 * 47] = 1;             /* home SD, no entry */
    check("a stock machine's category is stock's", core_machine_category(5), host_categories[5]);
    check("DISABLE is stock's 14", core_machine_category(27), 14);
    check("slot 36's entry", core_machine_category(36), 1);
    check("an SY slot", core_machine_category(39), CATEGORY_SY);
    check("an SY slot from the second table", core_machine_category(40), CATEGORY_SY);
    check("an unoffered entry falls to the home rule", core_machine_category(41), CATEGORY_HOMELESS);
    check("the first entry for a slot is the one", core_machine_category(42), 7);
    check("no entry, home -1: a category of its own", core_machine_category(45), CATEGORY_HOMELESS);
    check("an entry beats home -1", core_machine_category(46), 4);
    check("no entry, a home: 0 as stock", core_machine_category(47), 0);
    check("a slot with nothing is 0", core_machine_category(43), 0);
    check("past the hidden slots is 0", core_machine_category(53), 0);
    check("a number from a long, unsigned", core_machine_category(0xffffffffu), 0);
    check("SY DUAL VCO before SY CHIP", core_machine_before(28, 29), 1);
    check("SY CHIP not before SY DUAL VCO", core_machine_before(29, 28), 0);
    check("SY RAW before a mod's SY machine", core_machine_before(32, 39), 1);
    check("a mod's SY machine not before SY RAW", core_machine_before(39, 32), 0);
    check("two mods' SY machines: neither first", core_machine_before(39, 40) | core_machine_before(40, 39), 0);
    check("a BD machine before an SY one", core_machine_before(36, 39), 1);
    check("by category otherwise", core_machine_before(39, 36), 0);
    for (i = 0; i < 34; i++)            /* stock's machines: stock's answer outside SY */
        if (host_categories[i] != CATEGORY_SY && core_machine_before((uint32_t)i, 5) != (host_categories[i] < host_categories[5]))
            break;
    check("stock's machines keep stock's order", (uint32_t)i, 34);
    return fails != 0;
}
