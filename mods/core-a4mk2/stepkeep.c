/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.14: step-scope storage fields (docs/ADAPTING.md, "Step
 * scope"). Every address is OS 1.56's (KB storage-scope-trace, "Build
 * inputs", section 4).
 *
 * A field declared "scope": "step" is a track array of 64 in the pattern's
 * track records of its extension (the linker lays it out so), element n for
 * step n; its core_ext_fields entry carries SK_STEP and the element's width.
 * Whole-pattern moves (pattern copy, paste and change, load, save, SysEx)
 * and the grid record's track copy and paste carry the track's record
 * (extio.c), so they need nothing here. Stock also moves steps inside and
 * between tracks through these routines of the track object, and core
 * follows each, as stock moves the step's own bytes:
 *
 *   track copy (t)             the track's 64 elements -> the copy shadow,
 *                              tagged with the clipboard's copy record
 *   track paste (t, undo)      on success the copy shadow -> the track's 64
 *                              if the copy slot still holds its record; the
 *                              track as it was -> the undo shadow
 *   track clear (t, undo)      the 64 -> defaults; as it was -> undo
 *   track undo (t, key)        on success the undo shadow -> its steps if the
 *                              undo slot still holds its record
 *   shift (t, dir, len)        steps 0..len-1 rotated as stock rotates them
 *   trig copy (t, steps)       the track's 64 -> the copy shadow, by step
 *   trig paste (t, dst)        each clipboard entry's step s -> step
 *                              (s + dst - first entry's s) % track length
 *   page copy (t)              the page's 16 -> the copy shadow
 *   page paste (t, undo)       the copy shadow -> the current page's 16
 *   page clear (t, undo)       the current page's 16 -> defaults
 *   page undo (t, key)         as track undo
 *   page to page (t, src, dst) page src's 16 -> page dst's (the length
 *                              change's page fill goes through it too)
 *   FREEZE TRACK (t)           step d takes step euclid map[d] (none: the
 *                              default) for d = length-1 down to 0
 *   trig clear (t, s, lock)    (0.14) lock 0: step s -> defaults, when
 *                              s is below the track's length, as stock
 *                              resets an emptied step (a trig released in
 *                              grid record, NO at the step cursor, a live
 *                              record erase, a lock trig's last lock gone);
 *                              lock 1 turns a note trig into a lock trig
 *                              and moves nothing. Held trigs + CLEAR
 *                              (0x400b6a66) is a lock clear and keeps them,
 *                              as it keeps the step's note
 *
 * Clipboard records hold no track or pattern, so a copy in one track pastes
 * into another, as stock's steps do. An element is moved raw (the value XOR
 * its init), so a default stays a default. The shadows keep 64 elements of
 * each field, at most SK_MAX step fields (store.py MAX_SCENE_FIELDS). All of
 * these run in the UI task; each element's read and write masks interrupts,
 * as every extension access does. Live record, the arpeggiator and MIDI in
 * write steps in place and move none (the trace's section 2).
 */

#define SK_MAX 32
#define SK_STEP (1u << 20)                      /* store.py STEP_FLAG */
#define STEPS 64
#define PAGE 16
#define SC_TABLE 13                             /* store.py SC_TABLE: bits 0..15 index core_ext_fields */
#define KIND_ARRAY 1

#define TRACK_SIZE 0x3b1                        /* a live track record; a pattern's 6 from its +0 */
#define TRACK_INDEX 0x48                        /* the track object's track, 0..5 */
#define TRACK_RECORD_VT 0x28                    /* its virtual: the track's live record */
#define EUCLID_MAP 0x331                        /* a live track's euclid map, 64 signed bytes */
#define PAGE_OF_RECORD 0x3d28                   /* a page copy record's page */

#ifndef STOCK                                   /* tests/core_a4mk2_stepkeep_host.c gives its own */
#define CLIPBOARD (*(unsigned char *volatile *)0x418717d8)
#define TRACK_LENGTH(t) ((int (*)(void *))0x400b518e)(t)
#define CURRENT_PAGE() ((int (*)(unsigned))0x400add9a)(((unsigned (*)(unsigned))0x400a51be)( \
        ((unsigned (*)(void))0x401494de)()))
#endif
#define CLIP_COPY 4                             /* the clipboard's copy record; its undo record at +0xc */
#define CLIP_UNDO 0xc
#define VT_TRACK_COPY 0x401a4f7cu               /* the copy records (KB storage-scope-trace, "Build inputs" 10) */
#define VT_PAGE_COPY 0x401a4f8cu
#define VT_TRIGS_COPY 0x401a4fbcu
#ifndef TRIGS_BEGIN
#define TRIGS_BEGIN 4                           /* a TrigsCopy's entries: begin and end pointers */
#define TRIGS_END 8
#endif
#define TRIG_ENTRY 0x3c                         /* an entry; its step a long at +0 */

extern const unsigned core_ext_fields[];
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem);
void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);

/* stock's routines past their first instructions (stepkeep.s) */
int core_st_track_copy_body(void *t);
int core_st_track_paste_body(void *t, int undo);
int core_st_track_clear_body(void *t, int undo);
int core_st_track_undo_body(void *t, int key);
int core_st_shift_body(void *t, int dir, int len);
int core_clip_trigs_copy(void *t, void *steps, int a3, int a4);   /* ui.s's ev_clip stubs at the same two */
int core_clip_page_copy(void *t, int a2, int a3, int a4);
int core_st_trig_paste_body(void *t, int dst);
int core_st_page_paste_body(void *t, int undo);
int core_st_page_clear_body(void *t, int undo);
int core_st_page_undo_body(void *t, int key);
int core_st_page_move_body(void *t, int src, int dst);
int core_st_freeze_body(void *t);
int core_st_trig_clear_body(void *t, int step, int lock);

unsigned core_step_moved;                       /* (stats) step operations followed; the linker's mark too */

enum { NONE, WHOLE, PAGES, TRIGS };

static unsigned copy_v[SK_MAX][STEPS], undo_v[SK_MAX][STEPS], pend[SK_MAX][STEPS];
static unsigned char copy_kind, undo_lo, undo_n;
static const void *copy_tag, *undo_tag;         /* the records the shadows go with: none (0) at boot */

#ifdef __m68k__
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
#else                                           /* the host test */
static unsigned short irq_mask(void)
{
    return 0;
}

static void irq_restore(unsigned short sr)
{
    (void)sr;
}
#endif

/* the n-th step field (0 first), as a descriptor core_ext_get_at takes, or 0
 * past the last */
static unsigned field(unsigned n)
{
    const unsigned *e;
    unsigned i;
    for (i = 0, e = core_ext_fields; e[0]; i++, e += 3)
        if ((e[0] >> 24 & 15) == KIND_ARRAY && e[0] & SK_STEP && !n--)
            return (unsigned)SC_TABLE << 28 | (e[0] & 63) << 22 | i;
    return 0;
}

static const void *slot(unsigned at)
{
    unsigned char *c = CLIPBOARD;
    return c ? *(const void **)(c + at) : 0;
}

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

/* the track object's live record, its pattern's bytes and its index */
struct at {
    unsigned char *pattern;
    int t;
};

static struct at at_of(void *obj)
{
    struct at a = {0, -1};
    unsigned char *rec;
    int t;
    if (!obj)
        return a;
    t = *(int *)((unsigned char *)obj + TRACK_INDEX);
    /* stock returns the record in %d0 only: an integer return, never a
     * pointer one, which GCC would take from %a0 (as moments.c) */
    rec = (unsigned char *)((unsigned long (*)(void *))(*(void ***)obj)[TRACK_RECORD_VT / 4])(obj);
    if (!rec || (unsigned)t >= 6)
        return a;
    a.pattern = rec - TRACK_SIZE * t;
    a.t = t;
    return a;
}

static unsigned get(unsigned f, struct at a, unsigned s)
{
    unsigned short sr = irq_mask();
    unsigned v = core_ext_get_at(f, a.pattern, a.t, s);
    irq_restore(sr);
    return v;
}

static void set(unsigned f, struct at a, unsigned s, unsigned v)
{
    unsigned short sr = irq_mask();
    core_ext_set_at(f, a.pattern, a.t, s, v);
    irq_restore(sr);
}

/* steps lo..lo+n-1 of every step field into to[][] (at the same steps) */
static unsigned read(struct at a, unsigned lo, unsigned n, unsigned to[][STEPS])
{
    unsigned k, f, s;
    for (k = 0; k < SK_MAX && (f = field(k)); k++)
        for (s = lo; s < lo + n && s < STEPS; s++)
            to[k][s] = get(f, a, s);
    return k;
}

/* steps lo..lo+n-1 from v[][] at steps from..; v 0: defaults */
static void write(struct at a, unsigned lo, unsigned n, unsigned v[][STEPS], unsigned from)
{
    unsigned k, f, s;
    for (k = 0; k < SK_MAX && (f = field(k)); k++)
        for (s = 0; s < n && lo + s < STEPS && from + s < STEPS; s++)
            set(f, a, lo + s, v ? v[k][from + s] : 0);
    if (k)
        core_step_moved++;
}

static int ok(struct at a)
{
    return a.pattern && field(0);
}

/* after a routine that left an undo record: what the steps held before */
static void kept_for_undo(int undo, int r, unsigned lo, unsigned n)
{
    unsigned k, s;
    if (!(r & 255) || !(undo & 255))
        return;
    for (k = 0; k < SK_MAX; k++)
        for (s = lo; s < lo + n; s++)
            undo_v[k][s] = pend[k][s];
    undo_lo = (unsigned char)lo, undo_n = (unsigned char)n;
    undo_tag = slot(CLIP_UNDO);
}

static const unsigned vt_of[] = {0, VT_TRACK_COPY, VT_PAGE_COPY, VT_TRIGS_COPY};

static void copied(int kind)
{
    copy_kind = (unsigned char)kind;
    copy_tag = slot(CLIP_COPY);
}

/* does the copy slot hold c, the record the shadow was taken with, of kind? */
static int still(const unsigned char *c, int kind)
{
    return c && c == copy_tag && copy_kind == kind && rd32(c) == vt_of[kind];
}

static int page_of(void)
{
    int p = CURRENT_PAGE();
    return p >= 0 && p < STEPS / PAGE ? p : -1;
}

/* ---- the sites (mod.json): each called as the stock routine it replaces ---- */

int core_st_track_copy(void *t)
{
    struct at a = at_of(t);
    int r = core_st_track_copy_body(t);
    if (ok(a) && (r & 255)) {
        read(a, 0, STEPS, copy_v);
        copied(WHOLE);
    }
    return r;
}

int core_st_track_paste(void *t, int undo)
{
    struct at a = at_of(t);
    const void *c = slot(CLIP_COPY);
    int r;
    if (!ok(a))
        return core_st_track_paste_body(t, undo);
    read(a, 0, STEPS, pend);
    r = core_st_track_paste_body(t, undo);
    if ((r & 255) && still(c, WHOLE))
        write(a, 0, STEPS, copy_v, 0);
    kept_for_undo(undo, r, 0, STEPS);
    return r;
}

int core_st_track_clear(void *t, int undo)
{
    struct at a = at_of(t);
    int r;
    if (!ok(a))
        return core_st_track_clear_body(t, undo);
    read(a, 0, STEPS, pend);
    r = core_st_track_clear_body(t, undo);
    if (r & 255)
        write(a, 0, STEPS, 0, 0);
    kept_for_undo(undo, r, 0, STEPS);
    return r;
}

static int undone(void *t, int r, const void *u)
{
    struct at a = at_of(t);
    if (ok(a) && (r & 255) && u && u == undo_tag && undo_n)
        write(a, undo_lo, undo_n, undo_v, undo_lo);
    return r;
}

int core_st_track_undo(void *t, int key)
{
    const void *u = slot(CLIP_UNDO);
    return undone(t, core_st_track_undo_body(t, key), u);
}

int core_st_page_undo(void *t, int key)
{
    const void *u = slot(CLIP_UNDO);
    return undone(t, core_st_page_undo_body(t, key), u);
}

int core_st_shift(void *t, int dir, int len)
{
    struct at a = at_of(t);
    unsigned k, s, n;
    int r;
    if (!ok(a))
        return core_st_shift_body(t, dir, len);
    if (len < 0)
        len = TRACK_LENGTH(t);
    n = len > STEPS ? STEPS : len > 0 ? (unsigned)len : 0;
    read(a, 0, n, pend);
    r = core_st_shift_body(t, dir, len);
    if (n < 2)
        return r;
    for (k = 0; k < SK_MAX && field(k); k++) {   /* rotated in place, as stock rotates the steps */
        unsigned first = pend[k][0], last = pend[k][n - 1];
        if (dir < 0) {                            /* step s takes s + 1 */
            for (s = 0; s + 1 < n; s++)
                pend[k][s] = pend[k][s + 1];
            pend[k][n - 1] = first;
        } else {                                  /* step s takes s - 1 */
            for (s = n - 1; s > 0; s--)
                pend[k][s] = pend[k][s - 1];
            pend[k][0] = last;
        }
    }
    write(a, 0, n, pend, 0);
    return r;
}

int core_st_trig_copy(void *t, void *steps)
{
    struct at a = at_of(t);
    int r = core_clip_trigs_copy(t, steps, 0, 0);     /* -> the entries it made */
    if (ok(a) && r > 0) {
        read(a, 0, STEPS, copy_v);              /* every step: the entries name which */
        copied(TRIGS);
    }
    return r;
}

int core_st_trig_paste(void *t, int dst)
{
    struct at a = at_of(t);
    const unsigned char *c = slot(CLIP_COPY), *b, *e, *p;
    unsigned char from[STEPS];
    unsigned n = 0, i, k, f, to;
    int r, len, anchor;
    if (!ok(a) || !still(c, TRIGS))
        return core_st_trig_paste_body(t, dst);
    b = *(const unsigned char **)(c + TRIGS_BEGIN);   /* the paste rewrites the entries' steps: read them first */
    e = *(const unsigned char **)(c + TRIGS_END);
    for (p = b; p && p < e && n < STEPS; p += TRIG_ENTRY)
        from[n++] = rd32(p) < STEPS ? (unsigned char)rd32(p) : STEPS;
    len = TRACK_LENGTH(t);
    r = core_st_trig_paste_body(t, dst);
    if (!(r & 255) || !n || len <= 0 || len > STEPS)
        return r;
    anchor = from[0];
    for (i = 0; i < n; i++) {
        if (from[i] >= STEPS)
            continue;
        to = (unsigned)(((int)from[i] + dst - anchor) % len + len) % (unsigned)len;
        for (k = 0; k < SK_MAX && (f = field(k)); k++)
            set(f, a, to, copy_v[k][from[i]]);
    }
    core_step_moved++;
    return r;
}

int core_st_page_copy(void *t)
{
    struct at a = at_of(t);
    const unsigned char *rec;
    int r = core_clip_page_copy(t, 0, 0, 0), p;
    if (!ok(a) || !(r & 255) || !(rec = slot(CLIP_COPY)) || rd32(rec) != VT_PAGE_COPY)
        return r;
    p = (int)rd32(rec + PAGE_OF_RECORD);
    if (p < 0 || p >= STEPS / PAGE)
        return r;
    read(a, PAGE * p, PAGE, copy_v);
    for (unsigned k = 0; k < SK_MAX; k++)       /* the page's 16 at 0..15 */
        for (unsigned s = 0; s < PAGE; s++)
            copy_v[k][s] = copy_v[k][PAGE * p + s];
    copied(PAGES);
    return r;
}

int core_st_page_paste(void *t, int undo)
{
    struct at a = at_of(t);
    const void *c = slot(CLIP_COPY);
    int r, p = page_of();
    if (!ok(a) || p < 0)
        return core_st_page_paste_body(t, undo);
    read(a, PAGE * p, PAGE, pend);
    r = core_st_page_paste_body(t, undo);
    if ((r & 255) && still(c, PAGES))
        write(a, PAGE * p, PAGE, copy_v, 0);
    kept_for_undo(undo, r, PAGE * p, PAGE);
    return r;
}

int core_st_page_clear(void *t, int undo)
{
    struct at a = at_of(t);
    int r, p = page_of();
    if (!ok(a) || p < 0)
        return core_st_page_clear_body(t, undo);
    read(a, PAGE * p, PAGE, pend);
    r = core_st_page_clear_body(t, undo);
    if (r & 255)
        write(a, PAGE * p, PAGE, 0, 0);
    kept_for_undo(undo, r, PAGE * p, PAGE);
    return r;
}

int core_st_page_move(void *t, int src, int dst)
{
    struct at a = at_of(t);
    int r;
    if (!ok(a) || src < 0 || src >= STEPS / PAGE || dst < 0 || dst >= STEPS / PAGE)
        return core_st_page_move_body(t, src, dst);
    read(a, PAGE * src, PAGE, pend);
    r = core_st_page_move_body(t, src, dst);
    write(a, PAGE * dst, PAGE, pend, PAGE * src);
    return r;
}

int core_st_freeze(void *t)
{
    struct at a = at_of(t);
    signed char map[STEPS];
    unsigned k;
    int r, len, d, s;
    if (!ok(a))
        return core_st_freeze_body(t);
    len = TRACK_LENGTH(t);
    if (len > STEPS)
        len = STEPS;
    for (d = 0; d < STEPS; d++)                 /* the map before stock switches euclid off */
        map[d] = (signed char)a.pattern[TRACK_SIZE * a.t + EUCLID_MAP + d];
    read(a, 0, STEPS, pend);
    r = core_st_freeze_body(t);
    for (k = 0; k < SK_MAX && field(k); k++)
        for (d = len - 1; d >= 0; d--) {        /* in place, in stock's order */
            s = map[d];
            pend[k][d] = s < 0 || s >= STEPS ? 0 : pend[k][s];
        }
    if (len > 0)
        write(a, 0, (unsigned)len, pend, 0);
    return r;
}

int core_st_trig_clear(void *t, int step, int lock)
{
    struct at a = at_of(t);
    int r, len;
    if (!ok(a) || (lock & 255) || step < 0 || step >= STEPS)
        return core_st_trig_clear_body(t, step, lock);
    len = TRACK_LENGTH(t);                      /* stock returns at once past it */
    r = core_st_trig_clear_body(t, step, lock);
    if (step < len)
        write(a, (unsigned)step, 1, 0, 0);
    return r;
}
