/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* voices-ar2's machine list sections (mods/voices-ar2/sections.c) on the computer: stock's
 * section table is a stand-in here, the mods' entries a table of the test's own. Prints one
 * line per check and exits 1 on any failure. Built and run by tests/test_voices_ar2_host.py. */
#include <stdint.h>
#include <stdio.h>

static uint8_t host_sections[34];
#define MACHINE_SECTION_AT host_sections
#include "../mods/voices-ar2/sections.c"

/* slot 36 a BD machine (1), 39 and 40 SY (11), 41 a section stock does not offer (3), 42 named twice
 * (the first wins: 7), then the end */
const struct mw_machine_section mw_machine_sections[] = {
    {36, 1, {0, 0}}, {39, 11, {0, 0}}, {40, 11, {0, 0}}, {41, 3, {0, 0}}, {42, 7, {0, 0}}, {42, 9, {0, 0}},
    {0, 0, {0, 0}},
};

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
        host_sections[i] = (uint8_t)(i % 12);
    host_sections[28] = host_sections[29] = host_sections[32] = SECTION_SY;
    host_sections[0] = 1;
    check("a stock machine's section is stock's", mw_section_of(5), host_sections[5]);
    check("slot 36's entry", mw_section_of(36), 1);
    check("an SY slot", mw_section_of(39), SECTION_SY);
    check("a section stock does not offer is 0", mw_section_of(41), 0);
    check("the first entry for a slot is the one", mw_section_of(42), 7);
    check("a slot with no entry is 0", mw_section_of(43), 0);
    check("past the hidden slots is 0", mw_section_of(44), 0);
    check("an id from a long, unsigned", mw_section_of(0xffffffffu), 0);
    check("SY DUAL VCO before SY CHIP", mw_section_before(28, 29), 1);
    check("SY CHIP not before SY DUAL VCO", mw_section_before(29, 28), 0);
    check("SY RAW before a mod's SY machine", mw_section_before(32, 39), 1);
    check("a mod's SY machine not before SY RAW", mw_section_before(39, 32), 0);
    check("two mods' SY machines: neither first", mw_section_before(39, 40) | mw_section_before(40, 39), 0);
    check("a BD machine before an SY one", mw_section_before(36, 39), 1);
    check("by section otherwise", mw_section_before(39, 36), 0);
    return fails != 0;
}
