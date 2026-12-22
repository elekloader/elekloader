/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's machine texts and faces (mods/core-ar2/machfns.c), run on the
 * computer: tests/test_core_ar2_machfns.py builds this with machfns.c and
 * checks that it prints "ok". The records are a buffer laid out as stock's
 * (0x34 bytes, owner at +0x00, sound index at +0x04); the ids are made up. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "analog-rytm-mk2/machines.h"
#include "analog-rytm-mk2/pages.h"

#define RECORD_SIZE 0x34
#define RECORD_COUNT 469

const struct core_machine *core_machine_knob_at(const uint8_t *records, int32_t id,
                                                const struct core_machine *const *slots, int32_t *k);
int core_machine_text_at(const struct core_machine *m, int32_t k, int32_t value, char *buf);
const struct core_knob_face *core_machine_face_at(const struct core_machine *m, int32_t k, void *sound);

static uint8_t records[RECORD_SIZE * RECORD_COUNT];
static int fails;
#define CHECK(c, why) do { if (!(c)) { fails++; printf("FAIL %s (line %d)\n", why, __LINE__); } } while (0)

static void record(int32_t id, int32_t owner, int32_t index)
{
    memcpy(records + RECORD_SIZE * id, &owner, 4);
    memcpy(records + RECORD_SIZE * id + 4, &index, 4);
}

static int asked_k = -1;
static int text(int32_t k, int32_t value, char *buf)
{
    asked_k = k;
    if (k != 1)
        return 0;
    strcpy(buf, (value >> 8) < 64 ? "LOW" : "A-VERY-LONG-NAME");
    return 1;
}

static const struct core_knob_face face_a = {"PTCH", "Pitch", 0, 0, 0, 0, 0};
static const struct core_knob_face face_b = {"GAP", "Gap", 0, 0, 0, 0, 0};
static const struct core_knob_face *face(int32_t k, void *sound)
{
    if (k != 2)
        return 0;
    return sound ? &face_b : &face_a;
}

static const struct core_machine_fns fns = {text, face};
#define KN(n) {n, n, 0, 127, 64, 0}
static const struct core_machine with = {42, 0, -1, 0xff, CORE_MACHINE_FNS, "M", "M",
    {KN("LEV"), KN("ENG"), KN("P2"), {0, 0, 0, 0, 0, 0}, KN("P4"), KN("P5"), KN("P6"), KN("P7")}, 0, &fns};
static const struct core_machine without = {44, 0, -1, 0xff, 0, "N", "N",
    {KN("LEV"), KN("ENG"), KN("P2"), KN("P3"), KN("P4"), KN("P5"), KN("P6"), KN("P7")}, 0, &fns};
static const struct core_machine nofns = {46, 0, -1, 0xff, CORE_MACHINE_FNS, "O", "O",
    {KN("LEV"), KN("ENG"), KN("P2"), KN("P3"), KN("P4"), KN("P5"), KN("P6"), KN("P7")}, 0, 0};

int32_t core_number_left(int32_t x, int32_t w);

int main(void)
{
    const struct core_machine *slots[19] = {0};
    const struct core_machine *m;
    char buf[16];
    int32_t k = -1, i;
    slots[42 - 34] = &with;
    slots[44 - 34] = &without;
    slots[46 - 34] = &nofns;
    for (i = 0; i < 8; i++) {
        record(390 + i, 42, 9 + i);
        record(408 + i, 44, 9 + i);
        record(422 + i, 46, 9 + i);
        record(374 + i, 40, 9 + i);     /* a slot no mod fills */
    }
    record(100, 1, 9);                  /* a stock machine's */
    record(200, 42, 20);                /* slot 42, not a knob index */

    m = core_machine_knob_at(records, 391, slots, &k);
    CHECK(m == &with && k == 1, "record 391 is slot 42's knobs[1]");
    CHECK(core_machine_knob_at(records, 390, slots, &k) == &with && k == 0, "record 390 is knobs[0] (LEV)");
    k = -1;
    CHECK(core_machine_knob_at(records, 393, slots, &k) == 0 && k == -1, "a knob whose name is 0 is the stock record's");
    CHECK(core_machine_knob_at(records, 374, slots, &k) == 0, "a slot no mod fills");
    CHECK(core_machine_knob_at(records, 100, slots, &k) == 0, "a stock machine's record");
    CHECK(core_machine_knob_at(records, 200, slots, &k) == 0, "an index past 16");
    CHECK(core_machine_knob_at(records, -1, slots, &k) == 0, "id -1");
    CHECK(core_machine_knob_at(records, RECORD_COUNT, slots, &k) == 0, "id past the records");

    strcpy(buf, "x");
    CHECK(core_machine_text_at(&with, 1, 10 << 8, buf) == 1 && !strcmp(buf, "LOW"), "ENG's text");
    CHECK(core_machine_text_at(&with, 1, 100 << 8, buf) == 1 && strlen(buf) == 11, "a text is cut at 11");
    CHECK(core_machine_text_at(&with, 2, 10 << 8, buf) == 0 && asked_k == 2, "the machine passes: the look's text");
    asked_k = -1;
    CHECK(core_machine_text_at(&without, 1, 10 << 8, buf) == 0 && asked_k == -1, "no CORE_MACHINE_FNS: not asked");
    CHECK(core_machine_text_at(&nofns, 1, 10 << 8, buf) == 0, "CORE_MACHINE_FNS with no fns");
    CHECK(core_machine_text_at(0, 1, 10 << 8, buf) == 0, "no machine");

    CHECK(core_machine_face_at(&with, 2, 0) == &face_a, "the current track's face");
    CHECK(core_machine_face_at(&with, 2, (void *)buf) == &face_b, "a sound's face");
    CHECK(core_machine_face_at(&with, 3, 0) == 0, "no face");
    CHECK(core_machine_face_at(&without, 2, 0) == 0, "no CORE_MACHINE_FNS: no face");
    CHECK(core_machine_face_at(&nofns, 2, 0) == 0, "CORE_MACHINE_FNS with no fns: no face");

    /* a number look's text stays on the 128-pixel screen */
    CHECK(core_number_left(64, 20) == 54, "centred in the middle");
    CHECK(core_number_left(8, 30) == 0, "a wide name on knob A starts at 0");
    CHECK(core_number_left(124, 30) == 98, "a wide name on the last knob ends at 127");
    CHECK(core_number_left(8, 200) == 0, "wider than the screen starts at 0");

    if (fails)
        printf("%d failed\n", fails);
    else
        printf("ok\n");
    return fails != 0;
}
