/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.40: a machine knob's own value text and face (machines.h,
 * CORE_MACHINE_FNS). A stock record id belongs to the machine filling its
 * slot when the record's owner (+0x00) is that slot and its sound index
 * (+0x04) is 9..16 with a named knob: core_machine_knob_at answers the
 * entry and the knob k (0..7, knobs[]' index), from the parameter records
 * and core's slot table (slots[0] is slot 34). machines.c calls it with the
 * OS's records for looks, texts and faces alike. Plain C with no
 * addresses, so the host test builds it (tests/test_core_ar2_machfns.py). */
#include <stdint.h>
#include "analog-rytm-mk2/machines.h"

#define RECORD_SIZE 0x34
#define RECORD_COUNT 469
#define SLOT_FIRST 34
#define SLOT_LAST 52
#define L(p, o) (*(const volatile int32_t *)((p) + (o)))

const struct core_machine *core_machine_knob_at(const uint8_t *records, int32_t id,
                                                const struct core_machine *const *slots, int32_t *k);
int core_machine_text_at(const struct core_machine *m, int32_t k, int32_t value, char *buf);
const struct core_knob_face *core_machine_face_at(const struct core_machine *m, int32_t k, void *sound);

const struct core_machine *core_machine_knob_at(const uint8_t *records, int32_t id,
                                                const struct core_machine *const *slots, int32_t *k)
{
    const uint8_t *r;
    const struct core_machine *m;
    int32_t s, i;
    if ((uint32_t)id >= RECORD_COUNT)
        return 0;
    r = records + RECORD_SIZE * id;
    s = L(r, 0x00);
    i = L(r, 0x04) - 9;
    if (s < SLOT_FIRST || s > SLOT_LAST || i < 0 || i > 7)
        return 0;
    m = slots[s - SLOT_FIRST];
    if (!m || !m->knobs[i].name)        /* a knob whose name is 0 keeps the stock record */
        return 0;
    *k = i;
    return m;
}

/* 1 when the machine's text wrote buf, 0 for the look's own */
int core_machine_text_at(const struct core_machine *m, int32_t k, int32_t value, char *buf)
{
    if (!m || !(m->flags & CORE_MACHINE_FNS) || !m->fns || !m->fns->text)
        return 0;
    buf[0] = 0;
    if (m->fns->text(k, value, buf) != 1)
        return 0;
    buf[11] = 0;                        /* up to 11 characters */
    return 1;
}

const struct core_knob_face *core_machine_face_at(const struct core_machine *m, int32_t k, void *sound)
{
    if (!m || !(m->flags & CORE_MACHINE_FNS) || !m->fns || !m->fns->face)
        return 0;
    return m->fns->face(k, sound);
}

/* where a number look's text of width w starts, centred on x but kept
 * on the 128-pixel screen: a wide name on knob A would start left of 0
 * and lose its first letter */
int32_t core_number_left(int32_t x, int32_t w)
{
    int32_t left = x - w / 2;
    if (left + w > 128)
        left = 128 - w;
    if (left < 0)
        left = 0;
    return left;
}
