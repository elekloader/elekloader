/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's SRC page knob order (mods/core-ar2/knoborder.c), run on the
 * computer: tests/test_core_ar2_knoborder.py builds this with knoborder.c
 * and checks that it prints "ok". The records are a buffer laid out as
 * stock's (0x34 bytes, owner at +0x00, sound index at +0x04); the ids are
 * made up, the orders are the ones seen on the unit's SRC pages. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RECORD_SIZE 0x34
#define RECORD_COUNT 469

int core_knob_order(int32_t *ids, const uint8_t *records, int32_t s);

static uint8_t records[RECORD_SIZE * RECORD_COUNT];
static int fails;
#define CHECK(c, why) do { if (!(c)) { fails++; printf("FAIL %s (line %d)\n", why, __LINE__); } } while (0)

static void record(int32_t id, int32_t owner, int32_t index)
{
    memcpy(records + RECORD_SIZE * id, &owner, 4);
    memcpy(records + RECORD_SIZE * id + 4, &index, 4);
}

/* slot s's records: id base + k holds index 9 + k */
static void slot(int32_t s, int32_t base, int n)
{
    for (int k = 0; k < n; k++)
        record(base + k, s, 9 + k);
}

/* the entry for indices idx[] on A..H (-1: the empty value e) */
static void entry(int32_t *ids, int32_t base, const int *idx, int32_t e)
{
    for (int k = 0; k < 8; k++)
        ids[k] = idx[k] < 0 ? e : base + idx[k] - 9;
}

/* A..G show 10..16 and H shows 9 */
static int public(const int32_t *ids, int32_t base)
{
    for (int k = 0; k < 7; k++)
        if (ids[k] != base + 1 + k)
            return 0;
    return ids[7] == base;
}

int main(void)
{
    int32_t ids[8], was[8];
    /* hidden slots 40, 41, 42 as the unit shows them: LEV on H, A..G shuffled
       (6-OP FM on 40, JUNO on 41, MD on 42 read A..H as these indices) */
    static const int fm[8] = { 10, 13, 12, 11, 14, 16, 15, 9 };
    static const int juno[8] = { 10, 13, 15, 11, 16, 14, 12, 9 };
    static const int md[8] = { 10, 12, 13, 11, 16, 14, 15, 9 };
    /* a TEST slot (44): LEV on A, 15 and 16 on E and F */
    static const int test44[8] = { 9, 10, 11, 12, 15, 16, 13, 14 };
    /* a five-record hidden slot (34): LEV and 10..13, the rest empty */
    static const int five[8] = { 10, 11, -1, 12, 13, -1, -1, 9 };

    slot(40, 300, 8);
    slot(41, 310, 8);
    slot(42, 320, 8);
    slot(44, 330, 8);
    slot(34, 340, 5);
    record(468, 0, 0);                          /* the empty value: a record of another machine */

    entry(ids, 300, fm, 0);
    CHECK(core_knob_order(ids, records, 40) == 1 && public(ids, 300), "6-OP FM's slot 40 in the public order");
    entry(ids, 310, juno, 0);
    CHECK(core_knob_order(ids, records, 41) == 1 && public(ids, 310), "JUNO's slot 41 in the public order");
    entry(ids, 320, md, 0);
    CHECK(core_knob_order(ids, records, 42) == 1 && public(ids, 320), "MD's slot 42 in the public order");
    entry(ids, 330, test44, 0);
    CHECK(core_knob_order(ids, records, 44) == 1 && public(ids, 330), "a TEST slot as in 0.15");

    /* already public: unchanged */
    entry(ids, 300, (const int[8]){ 10, 11, 12, 13, 14, 15, 16, 9 }, 0);
    memcpy(was, ids, sizeof ids);
    CHECK(core_knob_order(ids, records, 40) == 1 && !memcmp(ids, was, sizeof ids), "a public entry stays");

    /* five records: their indices placed, the empty value where none */
    entry(ids, 340, five, 468);
    CHECK(core_knob_order(ids, records, 34) == 1, "a five-record slot is written");
    CHECK(ids[0] == 341 && ids[1] == 342 && ids[2] == 343 && ids[3] == 344 && ids[7] == 340,
          "LEV on H, 10..13 on A..D");
    CHECK(ids[4] == 468 && ids[5] == 468 && ids[6] == 468, "E..G empty");

    /* an index twice: the second counts as the empty value, the missing index gets it */
    entry(ids, 300, (const int[8]){ 10, 10, 12, 13, 14, 15, 16, 9 }, 0);
    CHECK(core_knob_order(ids, records, 40) == 1, "an entry with a repeat is written");
    CHECK(ids[0] == 301 && ids[1] == 301 && ids[2] == 303 && ids[7] == 300, "the repeat fills the missing knob");

    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
