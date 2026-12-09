/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2: per-step fields on the Rytm (stepx.c; README, "Per-step
 * fields"). Every address is OS 1.74's.
 *
 * A per-step field is an xtrack field with "steps": true: 64 entries in a
 * pattern track's extension record, one a step. Stock keeps a step in an
 * 88-byte step lock record (rows.c) and moves it with memcpy; core's lock
 * ledger and step tags follow it by address at rows.c's sites, and so do
 * these entries, at the same sites (no site of their own):
 *
 *   - memcpy (rows.c's core_rows_memcpy): each live step a whole step record
 *     was copied onto takes that record's entries: from its track record when
 *     it came from a live pattern, from the side store when from elsewhere;
 *     a step record copied out of the live patterns (the clipboard, the undo
 *     buffers, a trig shift's temporaries) keeps its entries in the side
 *     store under its address, and one copied between such places moves
 *     there. Trig shift, page copy and paste, and their undo, all go so.
 *   - memset, operator new, track and step clear, pattern init (rows.c's
 *     core_rows_drop): the live steps' entries go to zero, the side store's
 *     in the range go.
 *   - trig copy and Euclid's convert (core_rows_list): a step with any entry
 *     set adds one item to the lock list, code STEPX_CODE, whose value names
 *     a snapshot in a ring of the side store; the paste's lock set
 *     (core_rows_paste) gives it to the target step.
 *
 * A copy that carries a pattern object's handle (its range covers the
 * object's spare bytes, PATTERN_HOME: a pattern switch, RELOAD PATTERN, a
 * pattern's copy, paste and undo) carries its records whole, so that
 * object's steps are left to the handle. Track copy and paste carry the
 * track's record (extio.c). A target record another item shares is made the
 * item's own first, as any field's set does.
 *
 * Live object 0 is the playing copy of the pattern, object k + 1 pattern k
 * (rows.c, steps.c). */
#include "stepx.h"

#define LIVE_PATTERNS 0x407c89e3u
#define PATTERN_SIZE 85760u
#define PATTERN_HOME 85696u                     /* store.c's: the pattern's spare bytes, the handle first */
#define OBJECTS 129
#define STEP_LOCKS 88
#define STEPS (13 * 64)
#define LIVE_END (LIVE_PATTERNS + PATTERN_SIZE * OBJECTS)
#define STEPX_CODE 136                          /* rows.c: TAG_CODE 128 + its 8 owners */
#define RING 0xffff0000u                        /* a trig copy's snapshots: keys no step record has */
#define RING_N 256

extern const unsigned core_ext_steps[];         /* the linker's: {bits, offset}, ended by 0 */
unsigned char *core_ext_track_rec(unsigned char *item, int t, int make);   /* extio.c */
void core_ext_track_touch(const unsigned char *rec, unsigned len);
int core_steps_live(unsigned addr);             /* steps.c: the live step at a record's address, -1 */

static struct stepx X;
static int state = -1;                          /* -1 not set up, 0 no per-step field, 1 set up */
static unsigned ring;
unsigned core_stepx_dropped;                    /* snapshots a full side store lost (stats) */

static unsigned short irq_mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

static void irq_restore(unsigned short sr)
{
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

static int on(void)
{
    if (state < 0)
        state = stepx_setup(&X, core_ext_steps);
    return state;
}

static unsigned addr_of(int g)
{
    return LIVE_PATTERNS + PATTERN_SIZE * (g / STEPS) + 0x2e91 + 5674 * (g % STEPS / 64) + STEP_LOCKS * (g % 64);
}

static unsigned char *item_of(int g)
{
    return (unsigned char *)(LIVE_PATTERNS + PATTERN_SIZE * (g / STEPS));
}

/* does [a, a + n) hold the handle of step g's object? */
static int carries(int g, unsigned a, unsigned n)
{
    unsigned home = LIVE_PATTERNS + PATTERN_SIZE * (g / STEPS) + PATTERN_HOME;
    return home >= a && home < a + n;
}

/* a live step's snapshot; nonzero when any entry is set */
static int take(int g, unsigned char *snap)
{
    return stepx_take(&X, core_ext_track_rec(item_of(g), g % STEPS / 64, 0), g % 64, snap);
}

/* a live step's entries set to snap: its record made its own when it changes */
static void give(int g, const unsigned char *snap)
{
    unsigned char cur[STEPX_MAX], *rec;
    take(g, cur);
    if (stepx_same(&X, cur, snap))
        return;
    rec = core_ext_track_rec(item_of(g), g % STEPS / 64, 1);
    if (!rec) {
        X.dropped++;                            /* no record left (extio.c counts it too) */
        return;
    }
    stepx_give(&X, rec, g % 64, snap);
    stepx_touch(&X, rec, g % 64, core_ext_track_touch);
}

/* the side store holds no live step: its keys in [a, b) of the live objects go */
static void side_unlive(unsigned a, unsigned b)
{
    if (a < LIVE_PATTERNS)
        a = LIVE_PATTERNS;
    if (b > LIVE_END)
        b = LIVE_END;
    if (a < b)
        stepx_side_drop(&X, a, b);
}

/* the live steps whose records start in [a, b): [*g0, *g1), 0 for none
 * (steps.c's) */
static int live_steps(unsigned a, unsigned b, int *g0, int *g1)
{
    unsigned base = LIVE_PATTERNS + 0x2e91, end = base + PATTERN_SIZE * (OBJECTS - 1) + 13 * 5674;
    unsigned o, r, k, x;
    int *g;
    if (b <= base || a >= end || b <= a)
        return 0;
    if (a < base)
        a = base;
    if (b > end)
        b = end;
    for (g = g0, x = a; g; g = g == g0 ? g1 : 0, x = b) {
        o = x - base;
        k = o / PATTERN_SIZE;
        r = o % PATTERN_SIZE;
        if (r >= 13 * 5674)
            *g = (k + 1) * STEPS;
        else if (r % 5674 >= 64 * STEP_LOCKS)
            *g = k * STEPS + (r / 5674 + 1) * 64;
        else
            *g = k * STEPS + r / 5674 * 64 + (r % 5674 + STEP_LOCKS - 1) / STEP_LOCKS;
    }
    if (*g1 > OBJECTS * STEPS)
        *g1 = OBJECTS * STEPS;
    return *g0 < *g1;
}

/* memcpy (dst, src, n), after the copy (rows.c, before its own work) */
void core_stepx_copy(unsigned dst, unsigned src, unsigned n)
{
    unsigned char snap[STEPX_MAX];
    unsigned short sr;
    unsigned at, from, delta = dst - src;
    int g, gs, g0, g1, step;
    if (dst == src || n < STEP_LOCKS || !on())
        return;
    sr = irq_mask();
    /* places outside the live patterns: the side store's own entries move */
    stepx_side_copy(&X, dst, src, n, STEP_LOCKS);
    side_unlive(dst, dst + n);
    /* live steps copied whole to places outside: their snapshots there */
    if (live_steps(src, src + n, &g0, &g1))
        for (g = g0; g < g1; g++) {
            if (carries(g, src, n)) {           /* the whole object: its handle takes its records */
                g = (g / STEPS + 1) * STEPS - 1;
                continue;
            }
            at = addr_of(g);
            if (at + STEP_LOCKS > src + n)
                break;
            if (core_steps_live(at + delta) < 0 && take(g, snap))
                stepx_side_put(&X, at + delta, snap);
        }
    /* live steps a whole record landed on, in the copy's direction, so an
     * overlapping copy reads each step before it is written */
    if (live_steps(dst, dst + n, &g0, &g1)) {
        step = dst > src ? -1 : 1;
        for (g = step > 0 ? g0 : g1 - 1; step > 0 ? g < g1 : g >= g0; g += step) {
            at = addr_of(g);
            if (at + STEP_LOCKS > dst + n || carries(g, dst, n))
                continue;
            from = at - delta;
            if ((gs = core_steps_live(from)) >= 0)
                take(gs, snap);
            else
                stepx_side_get(&X, from, snap);
            give(g, snap);
        }
    }
    core_stepx_dropped = X.dropped;
    irq_restore(sr);
}

/* memset, operator new, track and step clear, pattern init (rows.c's
 * core_rows_drop): the entries of [a, a + n) go */
void core_stepx_drop(unsigned a, unsigned n)
{
    unsigned char zero[STEPX_MAX];
    unsigned short sr;
    int g, g0, g1, i;
    if (!n || !on())
        return;
    for (i = 0; i < STEPX_MAX; i++)
        zero[i] = 0;
    sr = irq_mask();
    stepx_side_drop(&X, a, a + n);
    if (live_steps(a, a + n, &g0, &g1))
        for (g = g0; g < g1; g++) {
            if (carries(g, a, n)) {
                g = (g / STEPS + 1) * STEPS - 1;
                continue;
            }
            if (addr_of(g) + STEP_LOCKS > a + n)
                break;
            give(g, zero);
        }
    irq_restore(sr);
}

/* trig copy and Euclid's convert (rows.c's core_rows_list): a live step's
 * entries as one list item, push(entry, code, value) */
int core_stepx_list(unsigned addr, int (*push)(void *, int, int), void *entry)
{
    unsigned char snap[STEPX_MAX];
    unsigned short sr;
    int g = core_steps_live(addr), r = 0;
    if (g < 0 || !on())
        return 0;
    sr = irq_mask();
    if (take(g, snap)) {
        ring = (ring + 1) % RING_N;
        stepx_side_put(&X, RING + ring, snap);
        r = 1;
    }
    irq_restore(sr);
    if (r)
        push(entry, STEPX_CODE, (int)ring);
    return r;
}

/* the paste's lock set (rows.c's core_rows_paste) with STEPX_CODE: the
 * listed snapshot onto the live step at addr; 1 when it was set */
int core_stepx_paste(unsigned addr, int value)
{
    unsigned char snap[STEPX_MAX];
    unsigned short sr;
    int g = core_steps_live(addr);
    if (g < 0 || (unsigned)value >= RING_N || !on())
        return 0;
    sr = irq_mask();
    stepx_side_get(&X, RING + (unsigned)value, snap);
    give(g, snap);
    irq_restore(sr);
    return 1;
}
