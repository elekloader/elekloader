/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.15 (from machines.c in 0.38): the public knob order on a
 * machine's SRC page. ids is the machine's entry in the SRC page table
 * (machines.c, place_knobs): the record ids on A..H. records is the
 * parameter records (0x34 bytes each, the owner machine at +0x00, the
 * sound index at +0x04). The ids of slot s's records are written in the
 * public order, index 10..16 on A..G and 9 (LEV) on H; a position whose
 * index has no record gets the entry's own empty value (an id that is not
 * one of s's records). Returns 1 when written, 0 when the entry is left as
 * it is: a full entry whose ids are not s's eight indices once each is not
 * a layout core knows. Plain C with no addresses, so the host test builds
 * it (tests/test_core_ar2_knoborder.py).
 *
 * core-ar2 0.38: core_knob_midi gives the records on an entry's A..H the
 * CC and NRPN of their knob position, as 0.5.3-era machines that kept LEV
 * on A had them: ref[p] is {+0x18, +0x1c} for position p (CC 16 + p, NRPN
 * 1:p, stock's own words from slot 35's records, which carry them for
 * sound index 9 + p). A record of s on A..H that has MIDI (+0x18 not -1)
 * takes its position's pair, once (the first position that shows it); a
 * record with none (a TEST record no mod knob uses) and ids that are not
 * s's records are left as they are. Returns how many records it wrote. */
#include <stdint.h>

#define RECORD_SIZE 0x34
#define RECORD_COUNT 469
#define L(p, o) (*(const volatile int32_t *)((p) + (o)))
#define W(p, o) (*(volatile int32_t *)((p) + (o)))

int core_knob_order(int32_t *ids, const uint8_t *records, int32_t s);
int core_knob_midi(const int32_t *ids, uint8_t *records, int32_t s, const int32_t ref[8][2]);

int core_knob_order(int32_t *ids, const uint8_t *records, int32_t s)
{
    int32_t at[8], none = 0;
    int have_none = 0, k;
    for (k = 0; k < 8; k++)
        at[k] = -1;
    for (k = 0; k < 8; k++) {
        int32_t id = ids[k], i;
        if ((uint32_t)id < RECORD_COUNT && L(records + RECORD_SIZE * id, 0x00) == s
                && (i = L(records + RECORD_SIZE * id, 0x04) - 9) >= 0 && i < 8 && at[i] < 0) {
            at[i] = id;
        } else {
            none = id;
            have_none = 1;
        }
    }
    for (k = 0; k < 8; k++)
        if (at[k] < 0) {
            if (!have_none)
                return 0;                   /* not a layout core knows: leave it */
            at[k] = none;
        }
    for (k = 0; k < 7; k++)
        ids[k] = at[k + 1];
    ids[7] = at[0];
    return 1;
}

int core_knob_midi(const int32_t *ids, uint8_t *records, int32_t s, const int32_t ref[8][2])
{
    int n = 0, p, q;
    for (p = 0; p < 8; p++) {
        int32_t id = ids[p], i;
        uint8_t *r;
        if ((uint32_t)id >= RECORD_COUNT)
            continue;
        r = records + RECORD_SIZE * id;
        i = L(r, 0x04) - 9;
        if (L(r, 0x00) != s || i < 0 || i > 7 || L(r, 0x18) == -1)
            continue;
        for (q = 0; q < p && ids[q] != id; q++)
            ;
        if (q < p)
            continue;                       /* shown twice: the first position's */
        W(r, 0x18) = ref[p][0];
        W(r, 0x1c) = ref[p][1];
        n++;
    }
    return n;
}
