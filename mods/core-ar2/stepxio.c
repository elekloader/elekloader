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
 *     set adds its snapshot to the lock list, 2 bytes an item, codes
 *     STEPX_CODE + 0.. (as a step tag carries its handle); the paste's lock
 *     set (core_rows_paste) writes each item's bytes into the target step.
 *
 * A copy that carries a pattern object's handle (its range covers the
 * object's spare bytes, PATTERN_HOME) carries its records whole, so that
 * object's steps are left to the handle, and the handle is marked shared at
 * once (extio.c), so the next write to either copy makes a record of its
 * own before a scan would see the copy. Stock's memcpy calls with a size of
 * 0x14f00, a whole object, are in 0x40011d38, 0x400abe4c, 0x400abf2c,
 * 0x400ac062, 0x400ac188, 0x400ae538, 0x400ae5f4, 0x400af5b0, 0x400af64c,
 * 0x4018bb1e, 0x4018c828 and 0x4018c918 (which of them is the pattern
 * switch, RELOAD PATTERN or a copy, paste or undo is not traced, nor copies
 * of a computed size). A step-level move into a target whose handle comes
 * later is still right, only slower. Pattern init zeroes the handle before
 * its steps are cleared (store.c), so it writes nothing. Track copy and paste carry the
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
#define STEPX_CODE 136                          /* rows.c's: after the 8 owners' tags */
#define STEPX_ITEMS ((STEPX_MAX + 1) / 2)

extern const unsigned core_ext_fields[];        /* extio.c's table (12 bytes an entry, ended by 0): a step-scope
                                                 * field's word 0 has STEP_FLAG and its width in bits 0..5 */
#define STEP_FLAG (1u << 20)
#define SC_XTRACK 10
#define KIND_ARRAY 1
#define STEPX_FIELDS 160                        /* at most one a bit of STEPX_MAX */
unsigned char *core_ext_track_rec(unsigned char *item, int t, int make);   /* extio.c */
void core_ext_track_touch(const unsigned char *rec, unsigned len);
int core_ext_track_ready(void);
int core_ext_pattern_none(unsigned char *item);
void core_ext_pattern_named(unsigned char *item);
int core_steps_live(unsigned addr);             /* steps.c */
int core_steps_span(unsigned a, unsigned b, int *g0, int *g1);
unsigned core_steps_addr(int g);

static struct stepx X;
static int state = -1;                          /* -1 not set up, 0 no per-step field, 1 set up */
static unsigned steps[2 * STEPX_FIELDS + 1];    /* stepx's table: {bits, offset}, ended by 0 */
unsigned core_stepx_dropped;                    /* entries a full side store or scope lost (stats) */

static unsigned mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

static void unmask(unsigned was)
{
    unsigned short sr = (unsigned short)was;
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

/* a core_ext_fields entry that is a per-step field: the linker gives only
 * xtrack arrays of 64 the mark */
static int step_field(const unsigned *e)
{
    return (e[0] & STEP_FLAG) && e[0] >> 28 == SC_XTRACK && (e[0] >> 24 & 15) == KIND_ARRAY && e[2] == STEPX_STEPS
           && (e[0] & 63);
}

/* the per-step fields from core_ext_fields, once the first project's
 * extension is in (the Drive Loader fills the spare entries at boot) */
static int setup(void)
{
    const unsigned *e;
    unsigned n = 0;
    for (e = core_ext_fields; e[0] && n < STEPX_FIELDS; e += 3)
        if (step_field(e)) {
            steps[2 * n] = e[0] & 63;
            steps[2 * n + 1] = e[1];
            n++;
        }
    steps[2 * n] = 0;
    return stepx_setup(&X, steps);
}

/* nonzero while this build may have per-step fields: rows.s's memcpy,
 * memset and operator new then call rows.c even with no mod locks to
 * follow; cleared once setup finds none, and (0.33) at boot when
 * core_ext_fields has none (core_stepx_boot). Byte 1 of rows.s's
 * core_follow_flags, which starts at 1. */
extern volatile unsigned core_follow_flags;
#define core_stepx_follow (((volatile unsigned char *)&core_follow_flags)[1])

/* rows.s's test before it calls rows.c for per-step fields alone: the
 * live patterns' range, and the span of the side store's keys (empty: 0, 0),
 * kept after each change by side_span() */
const unsigned core_stepx_lo = LIVE_PATTERNS, core_stepx_hi = LIVE_END;
unsigned core_stepx_side, core_stepx_slo, core_stepx_shi;

static unsigned side_key(unsigned i)
{
    const unsigned char *e = X.pool + i * X.size;
    return (unsigned)e[0] << 24 | (unsigned)e[1] << 16 | (unsigned)e[2] << 8 | e[3];
}

static void side_span(void)
{
    core_stepx_side = X.n;
    core_stepx_slo = X.n ? side_key(0) : 0;
    core_stepx_shi = X.n ? side_key(X.n - 1) + 1 : 0;
}

/* (0.33) core_boot_drive, after ev_boot_drive: core_ext_fields is then
 * final until the next boot (the Drive Loader writes its entries only
 * there; a change of +Drive mods restarts), so with no per-step field in it
 * the wrappers stop looking for them at once, not at the first copy that
 * reaches rows.c with the project's records in (on(), which at idle may
 * never come) */
void core_stepx_boot(void)
{
    const unsigned *e;
    for (e = core_ext_fields; e[0]; e += 3)
        if (step_field(e))
            return;
    state = 0;
    core_stepx_follow = 0;
}

/* per-step fields in this build; the side store runs whenever there are,
 * the track records only while the live project's are in (ready) */
static int on(void)
{
    if (state < 0) {
        if (!core_ext_track_ready())
            return 0;
        state = setup();
        if (!state)
            core_stepx_follow = 0;
    }
    return state;
}

/* step g's object has no records: asked once an object in each copy or
 * clear (none_obj is reset at each), and a give that makes one clears it */
static int none_obj = -1, none_was;

static unsigned char *item_of(int g)
{
    return (unsigned char *)(LIVE_PATTERNS + PATTERN_SIZE * (unsigned)(g / STEPS));
}

/* does [a, a + n) hold the handle of step g's object? */
static int carries(int g, unsigned a, unsigned n)
{
    unsigned home = LIVE_PATTERNS + PATTERN_SIZE * (unsigned)(g / STEPS) + PATTERN_HOME;
    return home >= a && home - a < n;
}

/* a live step's snapshot; nonzero when any entry is set */
static int take(int g, unsigned char *snap)
{
    if (!core_ext_track_ready())
        return stepx_take(&X, 0, 0, snap);
    return stepx_take(&X, core_ext_track_rec(item_of(g), g % STEPS / 64, 0), g % 64, snap);
}

/* a live step's entries set to snap, its record made its own when they
 * change; 0 when no record was left for it */
static int give(int g, const unsigned char *snap)
{
    unsigned char cur[STEPX_MAX], *rec;
    if (!core_ext_track_ready())
        return 1;                               /* a load's or no extension: nothing to keep */
    take(g, cur);
    if (stepx_same(&X, cur, snap))
        return 1;
    rec = core_ext_track_rec(item_of(g), g % STEPS / 64, 1);
    if (!rec)
        return 0;
    if (g / STEPS == none_obj)
        none_was = 0;
    stepx_give(&X, rec, g % 64, snap);
    stepx_touch(&X, rec, g % 64, core_ext_track_touch);
    return 1;
}

static void named(int g)
{
    core_ext_pattern_named(item_of(g));
}

static int none(int g)
{
    int o = g / STEPS;
    if (o != none_obj) {
        none_obj = o;
        none_was = core_ext_pattern_none(item_of(g));
    }
    return none_was;
}

static const struct stepx_env ENV = {
    core_steps_span, core_steps_live, core_steps_addr, carries, take, give, named, none, mask, unmask,
    STEP_LOCKS, STEPS, LIVE_PATTERNS, LIVE_END,
};

/* step operations followed (stats); its export is also the mark the
 * linker asks of a core for step-scope fields ("scope": "step") */
unsigned core_step_moved;

/* memcpy (dst, src, n), after the copy (rows.c, before its own work) */
void core_stepx_copy(unsigned dst, unsigned src, unsigned n)
{
    if (!on())
        return;
    core_step_moved++;
    none_obj = -1;
    stepx_copy(&X, &ENV, dst, src, n);
    core_stepx_dropped = X.dropped;
    side_span();
}

/* above 0 while the trig page clears held trigs' locks (rows.s): live
 * steps keep their per-step fields there, as NOTE and VELOCITY do */
unsigned core_stepx_keep;

/* memset, operator new, track and step clear, pattern init (rows.c's
 * core_rows_drop): the entries of [a, a + n) go */
void core_stepx_drop(unsigned a, unsigned n)
{
    unsigned was;
    if (!on())
        return;
    if (core_stepx_keep) {              /* a lock clear: only the side store's keys go */
        was = mask();
        stepx_side_drop(&X, a, a + n);
        side_span();
        unmask(was);
        return;
    }
    core_step_moved++;
    none_obj = -1;
    stepx_drop(&X, &ENV, a, n);
    core_stepx_dropped = X.dropped;
    side_span();
}

/* trig copy and Euclid's convert (rows.c's core_rows_list): a live step's
 * snapshot as list items, push(entry, code, 2 bytes) each; their count */
int core_stepx_list(unsigned addr, int (*push)(void *, int, int), void *entry)
{
    unsigned char snap[STEPX_MAX + 1];
    unsigned was, i;
    int g = core_steps_live(addr), any;
    if (g < 0 || !on() || !core_ext_track_ready())
        return 0;
    was = mask();
    any = take(g, snap);
    unmask(was);
    if (!any)
        return 0;
    snap[X.bytes] = 0;
    for (i = 0; 2 * i < X.bytes; i++)
        push(entry, STEPX_CODE + (int)i, snap[2 * i] << 8 | snap[2 * i + 1]);
    return (int)i;
}

/* the paste's lock set (rows.c's core_rows_paste), code STEPX_CODE + item:
 * the item's 2 bytes into the live step at addr; 1 when set */
int core_stepx_paste(unsigned addr, int item, int value)
{
    unsigned char snap[STEPX_MAX + 1];
    unsigned was;
    int g = core_steps_live(addr), ok;
    if (g < 0 || !on() || !core_ext_track_ready() || (unsigned)item >= STEPX_ITEMS || 2 * (unsigned)item >= X.bytes)
        return 0;
    was = mask();
    take(g, snap);
    snap[2 * item] = (unsigned char)(value >> 8);
    if (2 * (unsigned)item + 1 < X.bytes)
        snap[2 * item + 1] = (unsigned char)value;
    ok = give(g, snap);
    if (!ok)
        X.dropped++;
    core_stepx_dropped = X.dropped;
    unmask(was);
    return ok;
}
