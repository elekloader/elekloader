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
int core_knob_midi(const int32_t *ids, uint8_t *records, int32_t s, const int32_t ref[8][2]);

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

static int32_t word(int32_t id, int o)
{
    int32_t v;
    memcpy(&v, records + RECORD_SIZE * id + o, 4);
    return v;
}

static void set_word(int32_t id, int o, int32_t v)
{
    memcpy(records + RECORD_SIZE * id + o, &v, 4);
}

/* stock's MIDI words for index 9 + k: CC 16 + k in the high half (LSB 0xffff), NRPN 1:k */
static int32_t cc_word(int k) { return (int32_t)((uint32_t)(16 + k) << 16 | 0xffff); }
static int32_t nrpn_word(int k) { return 1 << 7 | k; }

/* slot s's records from base, each with stock's MIDI for its index */
static void midi_by_index(int32_t base, int n)
{
    for (int k = 0; k < n; k++) {
        set_word(base + k, 0x18, cc_word(k));
        set_word(base + k, 0x1c, nrpn_word(k));
    }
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

    /* 0.38: the CCs and NRPNs follow the knob */
    {
        int32_t ref[8][2];
        for (int p = 0; p < 8; p++) {
            ref[p][0] = cc_word(p);
            ref[p][1] = nrpn_word(p);
        }

        /* a hidden slot (40) put in the public order: A..G = 10..16 get CC 16..22, LEV on H CC 23 */
        midi_by_index(300, 8);
        entry(ids, 300, fm, 0);
        core_knob_order(ids, records, 40);
        CHECK(core_knob_midi(ids, records, 40, (const int32_t (*)[2])ref) == 8, "eight records written");
        for (int p = 0; p < 7; p++)
            CHECK(word(301 + p, 0x18) == cc_word(p) && word(301 + p, 0x1c) == nrpn_word(p),
                  "index 10 + p on knob p has CC 16 + p and NRPN 1:p");
        CHECK(word(300, 0x18) == cc_word(7) && word(300, 0x1c) == nrpn_word(7), "LEV on H has CC 23, NRPN 1:7");

        /* again: the same words (a +Drive pass over a written slot changes nothing) */
        core_knob_midi(ids, records, 40, (const int32_t (*)[2])ref);
        CHECK(word(300, 0x18) == cc_word(7) && word(301, 0x18) == cc_word(0), "a second pass is the same");

        /* a TEST slot (44): records with no MIDI (-1) keep none, the rest follow the knob */
        midi_by_index(330, 8);
        set_word(333, 0x18, -1);                /* index 12: no mod knob, no MIDI */
        set_word(333, 0x1c, -1);
        entry(ids, 330, test44, 0);
        core_knob_order(ids, records, 44);
        CHECK(core_knob_midi(ids, records, 44, (const int32_t (*)[2])ref) == 7, "seven records written");
        CHECK(word(333, 0x18) == -1 && word(333, 0x1c) == -1, "a record with no MIDI keeps none");
        CHECK(word(331, 0x18) == cc_word(0) && word(330, 0x18) == cc_word(7), "TEST: A has CC 16, LEV on H CC 23");

        /* five records with the empty value on E..G: the empty value's record is not touched */
        midi_by_index(340, 5);
        set_word(468, 0x18, 0x1234);
        entry(ids, 340, five, 468);
        core_knob_order(ids, records, 34);
        CHECK(core_knob_midi(ids, records, 34, (const int32_t (*)[2])ref) == 5, "five records written");
        CHECK(word(468, 0x18) == 0x1234, "another machine's record stays");
        CHECK(word(344, 0x18) == cc_word(3) && word(340, 0x18) == cc_word(7), "D has CC 19, H CC 23");

        /* a record on two knobs takes the first position's */
        midi_by_index(300, 8);
        entry(ids, 300, (const int[8]){ 10, 10, 12, 13, 14, 15, 16, 9 }, 0);
        core_knob_order(ids, records, 40);
        core_knob_midi(ids, records, 40, (const int32_t (*)[2])ref);
        CHECK(word(301, 0x18) == cc_word(0), "the repeated record keeps A's CC");
    }

    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
