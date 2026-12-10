/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's step-scope fields (mods/core-a4mk2/stepkeep.c, 0.14) on a
 * computer: stock's step routines played by stand-ins that move a model of
 * each track's steps as stock moves them (KB storage-scope-trace, "Build
 * inputs" 4 and 10), over two patterns of 6 tracks and a clipboard; after
 * each, every step field's elements must equal the model's. Run by
 * tests/test_core_a4mk2_keep.py: "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <string.h>

#define STOCK
static unsigned char clip[0x18];
static unsigned char *clip_p = clip;
#define CLIPBOARD clip_p
static int cur_page;
#define CURRENT_PAGE() cur_page
struct tobj;
static int len_of(void *t);
#define TRACK_LENGTH(t) len_of(t)
#define TRIGS_BEGIN 8                           /* the host's pointers are 8 bytes */
#define TRIGS_END 16
int core_clip_trigs_copy(void *t, void *steps, int a3, int a4);
int core_clip_page_copy(void *t, int a2, int a3, int a4);

#include "../mods/core-a4mk2/stepkeep.c"

/* two step fields and a plain track array between them */
const unsigned core_ext_fields[] = {
    10u << 28 | 1u << 24 | SK_STEP | 7, 0, 64,
    10u << 28 | 1u << 24 | 5, 1000, 64,
    10u << 28 | 1u << 24 | SK_STEP | 32, 2000, 64,
    0, 0, 0,
};
#define NF 3

#define PATS 2
static unsigned char pats[PATS][6 * TRACK_SIZE];
static unsigned vals[PATS][6][NF][STEPS];
static unsigned model[PATS][6][STEPS];          /* what stock's steps are: field k's value is model + k */
static int bad;

static int pat_no(void *p)
{
    int k;
    for (k = 0; k < PATS; k++)
        if (p == pats[k])
            return k;
    printf("FAIL pattern pointer is no pattern\n");
    bad++;
    return 0;
}

unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem)
{
    return elem < STEPS && (unsigned)index < 6 ? vals[pat_no(item)][index][field & 0xffff][elem] : 0;
}

void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    if (elem < STEPS && (unsigned)index < 6)
        vals[pat_no(item)][index][field & 0xffff][elem] = value;
}

/* a track object: vtable at +0, index at +0x48; its virtual +0x28 gives the
 * track's live record */
struct tobj { void **vt; unsigned char pad[TRACK_INDEX - sizeof(void **)]; int t; int p; int len; };
static struct tobj objs[PATS][6];
static void *rec_of(void *o) { struct tobj *x = o; return pats[x->p] + TRACK_SIZE * x->t; }
static void *vt[16];
static int len_of(void *t) { return ((struct tobj *)t)->len; }

/* the clipboard: a record is 32 bytes, its vtable (big-endian) at +0, the
 * TrigsCopy's entries' pointers at +8 and +16, a page record's page at +0x3d28 */
static unsigned char recs[64][0x3d30];
static int nrec;
static unsigned char trig_entries[64][TRIG_ENTRY];
static void wr(unsigned char *p, unsigned v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }
static unsigned char *mkrec(unsigned v) { unsigned char *r = recs[nrec++ % 64]; memset(r, 0, 32); wr(r, v); return r; }
static void put_slot(unsigned at, void *r) { memcpy(clip + at, &r, sizeof r); }
static unsigned char *slot_rec(unsigned at) { unsigned char *r; memcpy(&r, clip + at, sizeof r); return r; }

/* stock's side: model moves */
static unsigned saved[STEPS], undo_saved[STEPS], undo_lo_m, undo_n_m;

int core_st_track_copy_body(void *t)
{
    memcpy(saved, model[((struct tobj *)t)->p][((struct tobj *)t)->t], sizeof saved);
    put_slot(CLIP_COPY, mkrec(VT_TRACK_COPY));
    return 1;
}

static void undo_keep(struct tobj *o, unsigned lo, unsigned n, int undo)
{
    if (undo & 255) {
        memcpy(undo_saved + lo, model[o->p][o->t] + lo, n * sizeof(unsigned));
        undo_lo_m = lo, undo_n_m = n;
        put_slot(CLIP_UNDO, mkrec(0x55555555));
    }
}

int core_st_track_paste_body(void *t, int undo)
{
    struct tobj *o = t;
    unsigned char *r = slot_rec(CLIP_COPY);
    if (!r || rd32(r) != VT_TRACK_COPY)
        return 0;
    undo_keep(o, 0, STEPS, undo);
    memcpy(model[o->p][o->t], saved, sizeof saved);
    return 1;
}

int core_st_track_clear_body(void *t, int undo)
{
    struct tobj *o = t;
    undo_keep(o, 0, STEPS, undo);
    memset(model[o->p][o->t], 0, sizeof model[0][0]);
    return 1;
}

static int undo_body(void *t)
{
    struct tobj *o = t;
    if (!slot_rec(CLIP_UNDO))
        return 0;
    memcpy(model[o->p][o->t] + undo_lo_m, undo_saved + undo_lo_m, undo_n_m * sizeof(unsigned));
    put_slot(CLIP_UNDO, 0);
    return 1;
}
int core_st_track_undo_body(void *t, int key) { (void)key; return undo_body(t); }
int core_st_page_undo_body(void *t, int key) { (void)key; return undo_body(t); }

int core_st_shift_body(void *t, int dir, int len)
{
    struct tobj *o = t;
    unsigned *m = model[o->p][o->t], f, l;
    int s;
    if (len < 0)
        len = o->len;
    if (len < 2)
        return 1;
    f = m[0], l = m[len - 1];
    if (dir < 0) {
        for (s = 0; s + 1 < len; s++)
            m[s] = m[s + 1];
        m[len - 1] = f;
    } else {
        for (s = len - 1; s > 0; s--)
            m[s] = m[s - 1];
        m[0] = l;
    }
    return 1;
}

/* trig copy: the steps listed (longs) that "have a trig" (here: all), as
 * entries with the step a long at +0 */
static int trig_n;
int core_clip_trigs_copy(void *t, void *steps, int a3, int a4)
{
    struct tobj *o = t;
    long *b = ((long **)steps)[0], *e = ((long **)steps)[1];
    unsigned char *r = mkrec(VT_TRIGS_COPY), *p0 = trig_entries[0], *p1;
    (void)a3, (void)a4;
    trig_n = 0;
    for (; b < e; b++, trig_n++)
        wr(trig_entries[trig_n], (unsigned)*b);
    p1 = trig_entries[trig_n];
    memcpy(r + TRIGS_BEGIN, &p0, sizeof p0);
    memcpy(r + TRIGS_END, &p1, sizeof p1);
    memcpy(saved, model[o->p][o->t], sizeof saved);
    put_slot(CLIP_COPY, r);
    return trig_n;
}

int core_st_trig_paste_body(void *t, int dst)
{
    struct tobj *o = t;
    unsigned char *r = slot_rec(CLIP_COPY), *p, *b, *e;
    int anchor, to;
    memcpy(&b, r + TRIGS_BEGIN, sizeof b);
    memcpy(&e, r + TRIGS_END, sizeof e);
    anchor = (int)rd32(b);
    for (p = b; p < e; p += TRIG_ENTRY) {
        int s = (int)rd32(p);
        to = ((s + dst - anchor) % o->len + o->len) % o->len;
        model[o->p][o->t][to] = saved[s];
        wr(p, (unsigned)to);                     /* stock rewrites the entry's step */
    }
    return 1;
}

static int page_saved;
int core_clip_page_copy(void *t, int a2, int a3, int a4)
{
    struct tobj *o = t;
    unsigned char *r = mkrec(VT_PAGE_COPY);
    (void)a2, (void)a3, (void)a4;
    wr(r + PAGE_OF_RECORD, (unsigned)cur_page);
    page_saved = cur_page;
    memcpy(saved, model[o->p][o->t], sizeof saved);
    put_slot(CLIP_COPY, r);
    return 1;
}

int core_st_page_paste_body(void *t, int undo)
{
    struct tobj *o = t;
    unsigned char *r = slot_rec(CLIP_COPY);
    if (!r || rd32(r) != VT_PAGE_COPY)
        return 0;
    undo_keep(o, PAGE * cur_page, PAGE, undo);
    memcpy(model[o->p][o->t] + PAGE * cur_page, saved + PAGE * page_saved, PAGE * sizeof(unsigned));
    return 1;
}

int core_st_page_clear_body(void *t, int undo)
{
    struct tobj *o = t;
    undo_keep(o, PAGE * cur_page, PAGE, undo);
    memset(model[o->p][o->t] + PAGE * cur_page, 0, PAGE * sizeof(unsigned));
    return 1;
}

int core_st_page_move_body(void *t, int src, int dst)
{
    struct tobj *o = t;
    memmove(model[o->p][o->t] + PAGE * dst, model[o->p][o->t] + PAGE * src, PAGE * sizeof(unsigned));
    return 1;
}

int core_st_freeze_body(void *t)
{
    struct tobj *o = t;
    unsigned char *map = pats[o->p] + TRACK_SIZE * o->t + EUCLID_MAP;
    int d;
    for (d = o->len - 1; d >= 0; d--)
        model[o->p][o->t][d] = (signed char)map[d] < 0 ? 0 : model[o->p][o->t][(signed char)map[d]];
    return 1;
}

/* a trig's clear: lock 0 empties the step (stock resets it), lock 1 makes
 * a note trig a lock trig and moves nothing; past the length stock returns */
int core_st_trig_clear_body(void *t, int step, int lock)
{
    struct tobj *o = t;
    if (step < o->len && !(lock & 255))
        model[o->p][o->t][step] = 0;
    return 1;
}

/* ---- checks ---- */

static void fill(void)
{
    int p, t, s, k;
    for (p = 0; p < PATS; p++)
        for (t = 0; t < 6; t++)
            for (s = 0; s < STEPS; s++) {
                model[p][t][s] = 1000 * p + 100 * t + s + 1;
                for (k = 0; k < NF; k++)
                    vals[p][t][k][s] = k == 1 ? 7 : model[p][t][s] + k;
            }
}

static void check(const char *name)
{
    int p, t, s, k, ok = 1;
    for (p = 0; p < PATS; p++)
        for (t = 0; t < 6; t++)
            for (s = 0; s < STEPS; s++)
                for (k = 0; k < NF; k++) {
                    unsigned want = k == 1 ? 7 : model[p][t][s] ? model[p][t][s] + k : 0;
                    if (vals[p][t][k][s] != want && ok) {
                        printf("FAIL %s: pattern %d track %d step %d field %d is %u, not %u\n", name, p, t, s, k,
                               vals[p][t][k][s], want);
                        ok = 0, bad++;
                    }
                }
    if (ok)
        printf("ok %s\n", name);
}

int main(void)
{
    int p, t;
    struct tobj *a, *b;
    vt[TRACK_RECORD_VT / 4] = (void *)rec_of;
    for (p = 0; p < PATS; p++)
        for (t = 0; t < 6; t++)
            objs[p][t] = (struct tobj){vt, {0}, t, p, 64};
    a = &objs[0][1], b = &objs[1][4];

    fill();
    core_st_track_copy(a);
    core_st_track_paste(b, 1);
    check("track copy in one pattern, paste in another");
    core_st_track_undo(b, 0);
    check("track paste undone");
    core_st_track_clear(a, 1);
    check("track clear");
    core_st_track_undo(a, 0);
    check("track clear undone");

    fill();
    core_st_track_copy(a);
    put_slot(CLIP_COPY, mkrec(0x12345678));     /* another copy since */
    core_st_track_paste(b, 0);                  /* stock refuses: not a TrackCopy */
    check("a stale copy is not pasted");

    fill();
    core_st_shift(a, -1, -1);
    check("shift left, the track's length");
    b->len = 13;
    core_st_shift(b, 1, -1);
    check("shift right, length 13");
    core_st_shift(b, 1, 5);
    check("shift right, 5 steps");

    fill();
    {
        long steps[] = {3, 7, 8, 20};
        long *v[2] = {steps, steps + 4};
        a->len = 64, b->len = 13;
        core_st_trig_copy(a, v);
        core_st_trig_paste(b, 10);
        check("trigs copied and pasted, wrapping at the length");
    }

    fill();
    cur_page = 2;
    core_st_page_copy(a);
    cur_page = 0;
    core_st_page_paste(b, 1);
    check("page 3 copied, pasted on page 1");
    core_st_page_undo(b, 0);
    check("page paste undone");
    cur_page = 3;
    core_st_page_clear(a, 1);
    check("page clear");
    core_st_page_move(a, 1, 3);
    check("page to page");

    fill();
    a->len = 16;
    for (t = 0; t < STEPS; t++)
        pats[0][TRACK_SIZE * 1 + EUCLID_MAP + t] = (unsigned char)(t % 3 == 2 ? -1 : (t * 5) % 16);
    core_st_freeze(a);
    check("FREEZE TRACK through the euclid map");

    fill();
    a->len = 16;
    core_st_trig_clear(a, 5, 0);
    check("a trig cleared: its step fields go");
    core_st_trig_clear(a, 6, 0x100);            /* only the low byte is the flag */
    check("a trig cleared, the flag's upper bytes set");
    core_st_trig_clear(a, 7, 1);
    check("a note trig made a lock trig keeps them");
    core_st_trig_clear(a, 20, 0);
    check("past the track's length nothing moves");

    printf(bad ? "%d failed\n" : "", bad);
    return bad != 0;
}
