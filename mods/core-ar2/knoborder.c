/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.15 (from machines.c in 0.39): the public knob order on a
 * machine's SRC page. ids is the machine's entry in the SRC page table
 * (machines.c, place_knobs): the record ids on A..H. records is the
 * parameter records (0x34 bytes each, the owner machine at +0x00, the
 * sound index at +0x04). The ids of slot s's records are written in the
 * public order, index 10..16 on A..G and 9 (LEV) on H; a position whose
 * index has no record gets the entry's own empty value (an id that is not
 * one of s's records). Returns 1 when written, 0 when the entry is left as
 * it is: a full entry whose ids are not s's eight indices once each is not
 * a layout core knows. Plain C with no addresses, so the host test builds
 * it (tests/test_core_ar2_knoborder.py). */
#include <stdint.h>

#define RECORD_SIZE 0x34
#define RECORD_COUNT 469
#define L(p, o) (*(const volatile int32_t *)((p) + (o)))

int core_knob_order(int32_t *ids, const uint8_t *records, int32_t s);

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
