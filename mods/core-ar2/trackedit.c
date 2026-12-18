/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: core_track_edit, a track of the current pattern
 * edited in one go (analog-rytm-mk2/track.h; docs/ADAPTING.md,
 * "Track edits (core-ar2 0.34, Analog Rytm MKII)"). Every
 * address is OS 1.74's (track-swap trace, 2026-12-08).
 *
 * Modelled on stock's CLEAR TRACK (0x400c49b6), not RELOAD TRACK: RELOAD
 * sends the pattern's notice (all 13 tracks, the tempo, every step map off
 * through 0x400ab524(pattern, 0)); CLEAR rewrites one track in place and
 * sends the track's notice (rec +0x10, event 0: a mirror job for all 64
 * steps, one re-prepare of the playing trigs) and the lock store's (LS
 * +0x10, event 0: a full lock-row rebuild, 0x40009216). Event 0 skips what
 * a step event does: the kit link, made here as 0x400c412c makes it.
 *
 * The copy goes out and back with stock's memcpy (0x40098bc0), so core's
 * ledger of mod locks and step tags follows the step records (rows.c); a
 * step cleared here drops them, as stock's step clear does, and what is
 * left in the scratch copy is dropped at the end.
 *
 * Layouts (print-steps and track-swap traces): rec = 0x400ab29e(pattern,
 * t), its data D through vtable +0x28, its lock store object at +0x2c (data
 * L through its vtable +0x28; the track's block at L + 0x162a * t), the
 * pattern object at +0x44. The pattern objects sit at odd addresses: bytes
 * only.
 */

#include <stdint.h>
#include "analog-rytm-mk2/track.h"

#define APP ((unsigned (*)(void))0x4017fa0a)
#define CURRENT_PATTERN ((unsigned (*)(unsigned))0x400af0ac)
#define TRACK_REC ((unsigned (*)(unsigned, int))0x400ab29e)
#define MEMCPY ((void *(*)(void *, const void *, unsigned))0x40098bc0)
#define PARAM_CODE ((int (*)(int))0x40006ea8)       /* a parameter record's store code */
#define PARAM_FINE ((int (*)(int))0x400071a6)       /* its fine flag */
#define COARSE_STA_END (*(volatile unsigned char *)0x405c8e83)  /* 0x400a9926 drops STA/END's
                                                                 * fine part while set */
#define ID_STA 0x2b
#define ID_END 0x2c
#define PATTERN_SETTINGS ((unsigned (*)(unsigned))0x400ab34a)
#define PATTERN_KIT ((int (*)(unsigned))0x400aaef8)          /* (settings): -1 none */
#define PATTERN_KIT_SET ((void (*)(unsigned, int))0x400aaf28)
#define APP_KITS ((unsigned (*)(unsigned))0x400ae4ca)
#define KIT_LINK_ON (*(volatile uint32_t *)0x419f28a8)
#define STEP_MAP ((void (*)(unsigned, int))0x400ab524)       /* (pattern, page mask) */
#define PAGE_MASK 0x594                                      /* pattern +: the mask byte */

#define STEPS 64
#define CODES 42
#define STEP_LOCKS 0x58
#define COUNT 0x54
#define FINE_BYTES 0x1600
#define LENGTH 0x2c5
#define DEFAULTS 0x2c3                  /* u16: 0x80 synth, 0x100 sample, 0x200, 0x400 */

void core_rows_drop(unsigned a, unsigned n);    /* rows.c */

static unsigned char scratch_data[CORE_TRACK_DATA];
static unsigned char scratch_locks[CORE_TRACK_LOCKS];
static int open_;

static unsigned data_of(unsigned obj)
{
    return obj ? (*(unsigned (**)(unsigned))(*(unsigned *)obj + 0x28))(obj) : 0;
}

static void notify(unsigned obj)
{
    (*(void (**)(unsigned, void *))(*(unsigned *)obj + 0x10))(obj, 0);
}

/* the live track: rec, D and the track's lock block; 0 none */
static unsigned live(int track, unsigned *pat, unsigned *D, unsigned *T)
{
    unsigned p = CURRENT_PATTERN(APP()), rec, L;
    if (!p || (unsigned)track > 12 || !(rec = TRACK_REC(p, track)))
        return 0;
    *D = data_of(rec);
    L = data_of(*(unsigned *)(rec + 0x2c));
    if (!*D || !L)
        return 0;
    *T = L + CORE_TRACK_LOCKS * (unsigned)track;
    *pat = p;
    return rec;
}

int core_track_edit(int track, struct core_track_edit *e)
{
    unsigned pat, D, T;
    if (open_ || !e || !live(track, &pat, &D, &T))
        return -1;
    MEMCPY(scratch_data, (const void *)D, CORE_TRACK_DATA);
    MEMCPY(scratch_locks, (const void *)T, CORE_TRACK_LOCKS);
    e->data = scratch_data;
    e->locks = scratch_locks;
    e->track = track;
    e->pattern = pat;
    open_ = 1;
    return 0;
}

static unsigned word(const unsigned char *d, int s)
{
    return (unsigned)d[2 * s] << 8 | d[2 * s + 1];
}

static void put_word(unsigned char *d, int s, unsigned w)
{
    d[2 * s] = (unsigned char)(w >> 8);
    d[2 * s + 1] = (unsigned char)w;
}

/* the step's per-step values as stock's clear and trig leave them */
static void step_defaults(unsigned char *d, int s)
{
    d[0x80 + s] = 0xff;                 /* note */
    d[0xc0 + s] = 0xff;                 /* velocity */
    d[0x100 + s] = 0xff;                /* length */
    d[0x140 + s] = 0;                   /* micro timing */
    d[0x180 + s] = 0x2e;                /* retrig length */
    d[0x1c0 + s] = 9;                   /* retrig rate */
    d[0x200 + s] = 0;                   /* retrig velocity */
    d[0x240 + s] = 0xff;                /* condition */
    d[0x280 + s] = 0xff;                /* sound lock */
}

/* the step's lock words off (0xffff: the one "none" every reader agrees
 * on), its count 0, and core's mod locks and step tags there gone */
static void step_locks_clear(struct core_track_edit *e, int s)
{
    unsigned char *r = e->locks + STEP_LOCKS * s;
    int c;
    for (c = 0; c < 2 * CODES; c++)
        r[c] = 0xff;
    r[COUNT] = r[COUNT + 1] = r[COUNT + 2] = r[COUNT + 3] = 0;
    core_rows_drop((unsigned)r, STEP_LOCKS);
}

void core_track_edit_clear_step(struct core_track_edit *e, int s)
{
    if (!open_ || (unsigned)s >= STEPS)
        return;
    put_word(e->data, s, s & 1 ? 0x0010 : 0);     /* as 0x4001197c */
    step_defaults(e->data, s);
    step_locks_clear(e, s);
}

void core_track_edit_trig(struct core_track_edit *e, int s, int micro)
{
    unsigned char *d;
    unsigned w, def;
    if (!open_ || (unsigned)s >= STEPS)
        return;
    d = e->data;
    w = word(d, s);
    def = (unsigned)d[DEFAULTS] << 8 | d[DEFAULTS + 1];
    if (!(w & 1)) {
        /* 0x400c2482 with bit 1 on an empty step: the bit, 0x200 when
         * neither 0x80 nor 0x100 is there, then 0x400c2358: per-step
         * values, the track's defaults, the mask; 0x400c0624, 0x400c0b18
         * and 0x400c070a reset its locks and values */
        w |= 1;
        if (!(w & 0x180))
            w |= 0x200;
        w |= def & 0x780;
        w &= 0xc3bd;
        step_defaults(d, s);
        step_locks_clear(e, s);
    }
    w &= ~(0x0800u | 0x1000u | 0x2000u | 0x0040u);  /* 0x400c2620's other four calls */
    put_word(d, s, w);
    if (micro < -23)
        micro = -23;
    else if (micro > 23)
        micro = 23;
    d[0x140 + s] = (unsigned char)(signed char)micro;
}

int core_track_edit_lock(struct core_track_edit *e, int s, int id, int value)
{
    int code, fine;
    unsigned char *r;
    if (!open_ || (unsigned)s >= STEPS || value < 0 || value > 0x7fff)
        return -1;
    code = PARAM_CODE(id);
    if (code < 0 || code >= CODES)
        return -1;
    fine = PARAM_FINE(id) != 0;
    if (COARSE_STA_END && (id == ID_STA || id == ID_END)) {
        value &= ~0xff;
        fine = 0;
    }
    r = e->locks + STEP_LOCKS * s;
    r[2 * code] = (unsigned char)(value >> 8);
    r[2 * code + 1] = (unsigned char)value;
    e->locks[FINE_BYTES + code] = (unsigned char)fine;      /* per track and code, as 0x400ac6dc */
    return 0;
}

/* a trig that plays a note (0x400bff7e) */
static int plays(const unsigned char *d, int s)
{
    unsigned w = word(d, s), def = (unsigned)d[DEFAULTS] << 8 | d[DEFAULTS + 1];
    if (!(w & 1))
        return 0;
    if (w & 0x0800 ? w & 0x80 : def & 0x80)
        return 1;
    return (w & 0x1000 ? w & 0x100 : def & 0x100) != 0;
}

int core_track_edit_done(struct core_track_edit *e, int commit)
{
    unsigned pat, D, T, rec, ps, kits;
    int s, c, n, any = 0, len;
    if (!open_)
        return -1;
    open_ = 0;
    rec = commit ? live(e->track, &pat, &D, &T) : 0;
    if (!rec || pat != e->pattern) {
        core_rows_drop((unsigned)scratch_locks, CORE_TRACK_LOCKS);
        return commit ? -1 : 0;
    }
    /* each step's count: its words >= 0 (0x400ac646); the full rebuild
     * skips a step whose count is 0 */
    for (s = 0; s < STEPS; s++) {
        unsigned char *r = scratch_locks + STEP_LOCKS * s;
        for (c = n = 0; c < CODES; c++)
            n += !(r[2 * c] & 0x80);
        r[COUNT] = r[COUNT + 1] = r[COUNT + 2] = 0;
        r[COUNT + 3] = (unsigned char)n;
        any |= plays(scratch_data, s);
    }
    len = ((const volatile unsigned char *)D)[LENGTH];
    MEMCPY((void *)D, scratch_data, CORE_TRACK_DATA);
    MEMCPY((void *)T, scratch_locks, CORE_TRACK_LOCKS);
    core_rows_drop((unsigned)scratch_locks, CORE_TRACK_LOCKS);
    notify(rec);
    notify(*(unsigned *)(rec + 0x2c));
    /* the kit link a step event makes (0x400c412c): a pattern with no kit
     * takes the current one once a trig plays */
    if (any && KIT_LINK_ON && *(unsigned *)(rec + 0x44)) {
        ps = PATTERN_SETTINGS(*(unsigned *)(rec + 0x44));
        if (PATTERN_KIT(ps) == -1 && (kits = APP_KITS(APP())) != 0)
            PATTERN_KIT_SET(ps, (*(int (**)(unsigned))(*(unsigned *)kits + 0x6c))(kits));
    }
    if (((const volatile unsigned char *)D)[LENGTH] != len)
        STEP_MAP(pat, ((const volatile unsigned char *)pat)[PAGE_MASK]);
    return 0;
}
