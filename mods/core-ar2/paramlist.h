/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.42: a kit's scene and performance lists (scenes.c), their mod
 * parameters' entries sorted by track, for smooth.c: one pass over a list a
 * block in place of one a read. No firmware address, so
 * tests/test_core_ar2_paramlist.py runs it on the computer.
 *
 * A track's entries are a chain of entry numbers from 1 (0 ends it), in the
 * list's order, so the first entry of a code is found first, as
 * core_scene_value_in finds it. */
#ifndef CORE_AR2_PARAMLIST_H
#define CORE_AR2_PARAMLIST_H

#include <stdint.h>

#define PL_TRACKS 13
#define PL_ENTRIES 48
#define PL_ENTRY 5                            /* value (8.8), track, code, scene or performance */
#define PL_FIRST_CODE 42                      /* as signed bytes: 42..127, an empty entry's 0xff is below */

struct param_list {
    unsigned char head[16];                   /* a track's first entry; 13..15 stay 0 */
    unsigned char next[PL_ENTRIES + 1];
    unsigned char code[PL_ENTRIES + 1];       /* the entry's, so that a search stays in here */
};

static inline void pl_empty(struct param_list *l)
{
    uint32_t *h = (uint32_t *)(void *)l->head;
    h[0] = h[1] = h[2] = h[3] = 0;
}

/* the entries of scene (0..127) */
static inline void pl_scene(struct param_list *l, const unsigned char *list, unsigned scene)
{
    const unsigned char *e = list + PL_ENTRIES * PL_ENTRY;
    unsigned i, t;
    pl_empty(l);
    for (i = PL_ENTRIES; i; i--) {
        e -= PL_ENTRY;
        if ((signed char)e[3] < PL_FIRST_CODE || e[4] != scene || (t = e[2]) >= PL_TRACKS)
            continue;
        l->next[i] = l->head[t];
        l->code[i] = e[3];
        l->head[t] = i;
    }
}

/* the entries of a performance whose pad is pressed: the others add 0 */
static inline void pl_perf(struct param_list *l, const unsigned char *list, const volatile int16_t *pressure)
{
    const unsigned char *e = list + PL_ENTRIES * PL_ENTRY;
    unsigned i, t;
    pl_empty(l);
    for (i = PL_ENTRIES; i; i--) {
        e -= PL_ENTRY;
        if ((signed char)e[3] < PL_FIRST_CODE || e[4] >= 12 || (t = e[2]) >= PL_TRACKS || !pressure[e[4]])
            continue;
        l->next[i] = l->head[t];
        l->code[i] = e[3];
        l->head[t] = i;
    }
}

/* the value of the first entry of code from entry i (not 0) on, or -1 */
static inline int pl_scene_value(const struct param_list *l, const unsigned char *list, unsigned i, int code)
{
    do {
        if (l->code[i] == code)
            return list[PL_ENTRY * (i - 1)];
    } while ((i = l->next[i]) != 0);
    return -1;
}

/* the sum of depth times pressure over code's entries from entry i (not 0) on */
static inline int pl_perf_sum(const struct param_list *l, const unsigned char *list, unsigned i, int code,
                              const volatile int16_t *pressure)
{
    const unsigned char *e;
    int sum = 0;
    do {
        if (l->code[i] == code && (e = list + PL_ENTRY * (i - 1))[4] < 12)
            sum += (int16_t)(e[0] << 8 | e[1]) * pressure[e[4]] >> 15;
    } while ((i = l->next[i]) != 0);
    return sum;
}

#endif
