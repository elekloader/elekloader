/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.28: scene- and perf-scope storage fields (docs/ADAPTING.md,
 * "Scene and perf scopes"). Every address is OS 1.74's.
 *
 * A field declared "scope": "scene" or "perf" is a kit array of 12 in the
 * kit's extension record (the linker lays it out so), element n for scene or
 * performance n; its core_ext_fields entry carries SK_SCENE or SK_PERF and
 * the element's width. Whole-kit moves (kit copy, paste, reload, load, save,
 * project load, SysEx) carry the kit's record, so they need nothing here.
 * Stock also moves one scene or one performance at a time, through six
 * methods of the working kit's list object (Scenes at KitActive +0x1364,
 * Performance at +0x1290), and a host writes a whole list (Overbridge items
 * 0x11 and 0x10). Core follows each (KB scene-perf-trace, sections 2 and 3):
 *
 *   copy (list, i)            element i -> the copy shadow, tagged with the
 *                             record stock leaves in the clipboard's copy slot
 *   clear with undo (list, i, undo)
 *                             element i -> the undo shadow when undo, tagged
 *                             with the undo slot's record; the clear is below
 *   paste (list, j, undo)     on success element j <- the copy shadow if the
 *                             copy slot still holds its record (else stays
 *                             cleared); element j as it was -> the undo shadow
 *   undo (list, j, kind)      on success element j <- the undo shadow if the
 *                             undo slot still holds its record
 *   clear one (list, i)       element i -> defaults (inside the three above too)
 *   clear all (list)          every element -> defaults
 *   host list write           before stock's clear all: each element whose
 *                             scene's or performance's stock entries differ
 *                             from the received ones -> defaults; then stock's
 *                             clear all, without the reset above
 *
 * Stock's record holds no kit, so a copy in one kit pastes into another, as
 * stock's own entries do. An element is moved raw (the value XOR its init),
 * so a default stays a default. The shadows keep one element of each field,
 * at most SK_MAX scene and SK_MAX perf fields (store.py MAX_SCENE_FIELDS).
 *
 * The host list write compares (track, code, value >> 8) per index, the
 * order of entries ignored: the list's transfer keeps a value's high byte
 * only, and with core-ar2 a mod lock's code (42..127) goes out and comes
 * back as itself (KB scene-perf-trace, "Overbridge sender and mod lock
 * codes"). It runs in an RPC task (0x40102fd0), not the UI task; each
 * element's read and write masks interrupts, as every extension access does.
 */

#define SK_MAX 32
#define SK_SCENE (1u << 22)                     /* store.py SCENE_FLAG */
#define SK_PERF (1u << 21)                      /* store.py PERF_FLAG */
#define SK_ELEMS 12
#define SC_TABLE 13                             /* store.py SC_TABLE: bits 0..15 index core_ext_fields */
#define KIND_ARRAY 1

#define LIST_DATA 0x10                          /* the list object's pointer to its 48 entries in the live kit */
#define SCENE_LIST 0x88e                        /* those entries' offset in the live kit */
#define PERF_LIST 0x79e
#define ENTRIES 48
#define ENTRY 5                                 /* s16 value (8.8), track, code, index; free: track 0xff */

/* the clipboard (KB item-buffer-lifetimes, scene-perf-trace "Hook site
 * facts"): +4 the copy slot's record, +0xc the undo slot's */
#ifndef CLIPBOARD                               /* tests/core_ar2_scenekeep_host.c gives its own */
#define CLIPBOARD (*(unsigned char *volatile *)0x419f28b8)
#endif
#define CLIP_COPY 4
#define CLIP_UNDO 0xc

extern const unsigned core_ext_fields[];        /* (wide fields) by index: scope, kind and flags; first bit; count */
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem);
void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);

/* stock's routines past their first instructions (scenekeep.s) */
int core_sk_scene_copy_body(void *list, int i);
int core_sk_scene_cut_body(void *list, int i, int undo);
int core_sk_scene_paste_body(void *list, int j, int undo);
int core_sk_scene_undo_body(void *list, int j, int kind);
void core_sk_scene_clear_body(void *list, int i);
void core_sk_scene_clear_all_body(void *list);
int core_sk_perf_copy_body(void *list, int i);
int core_sk_perf_cut_body(void *list, int i, int undo);
int core_sk_perf_paste_body(void *list, int j, int undo);
int core_sk_perf_undo_body(void *list, int j, int kind);
void core_sk_perf_clear_body(void *list, int i);
void core_sk_perf_clear_all_body(void *list);

unsigned core_scene_moved;                      /* (stats) elements moved, cleared or reset; the linker's mark too */

enum { SCENE, PERF };

struct kind {
    unsigned copy[SK_MAX], undo[SK_MAX], pend[SK_MAX];
    const void *copy_tag, *undo_tag;            /* the records the shadows go with: none (0) at boot */
};

static struct kind K[2];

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

/* the n-th field of kind k (0 first), as a descriptor core_ext_get_at takes,
 * or 0 past the last */
static unsigned field(int k, unsigned n)
{
    const unsigned *e;
    unsigned i, flag = k == SCENE ? SK_SCENE : SK_PERF;
    for (i = 0, e = core_ext_fields; e[0]; i++, e += 3)
        if ((e[0] >> 24 & 15) == KIND_ARRAY && e[0] & flag && !n--)
            return (unsigned)SC_TABLE << 28 | (e[0] & 63) << 22 | i;
    return 0;
}

/* the live kit's bytes the list object edits */
static void *kit_of(int k, void *list)
{
    return *(unsigned char **)((unsigned char *)list + LIST_DATA) - (k == SCENE ? SCENE_LIST : PERF_LIST);
}

static const void *slot(unsigned at)
{
    unsigned char *c = CLIPBOARD;
    return c ? *(const void **)(c + at) : 0;
}

static unsigned get(unsigned f, void *kit, unsigned e)
{
    unsigned short sr = irq_mask();
    unsigned v = core_ext_get_at(f, kit, 0, e);
    irq_restore(sr);
    return v;
}

static void set(unsigned f, void *kit, unsigned e, unsigned v)
{
    unsigned short sr = irq_mask();
    core_ext_set_at(f, kit, 0, e, v);
    irq_restore(sr);
}

/* element e of every field of kind k into to[] */
static void read_all(int k, void *kit, unsigned e, unsigned *to)
{
    unsigned n, f;
    for (n = 0; n < SK_MAX && (f = field(k, n)); n++)
        to[n] = get(f, kit, e);
}

/* element e of every field of kind k from v[] (0: its default) */
static void write_all(int k, void *kit, unsigned e, const unsigned *v)
{
    unsigned n, f;
    for (n = 0; n < SK_MAX && (f = field(k, n)); n++)
        set(f, kit, e, v ? v[n] : 0);
    if (n)
        core_scene_moved++;
}

static int copy(int k, void *list, int i, int r)
{
    if ((r & 255) && (unsigned)i < SK_ELEMS) {
        read_all(k, kit_of(k, list), (unsigned)i, K[k].copy);
        K[k].copy_tag = slot(CLIP_COPY);
    }
    return r;
}

/* before a clear with undo or a paste: element i as it is now, for the undo
 * shadow (stock's routine clears it through clear one) */
static void before(int k, void *list, int i)
{
    if ((unsigned)i < SK_ELEMS)
        read_all(k, kit_of(k, list), (unsigned)i, K[k].pend);
}

static void kept_for_undo(int k, int i, int undo, int r)
{
    unsigned n;
    if (!(r & 255) || !(undo & 255) || (unsigned)i >= SK_ELEMS)
        return;
    for (n = 0; n < SK_MAX; n++)
        K[k].undo[n] = K[k].pend[n];
    K[k].undo_tag = slot(CLIP_UNDO);
}

static int cut(int k, int i, int undo, int r)
{
    kept_for_undo(k, i, undo, r);
    return r;
}

/* c: the copy slot's record before stock's paste */
static int paste(int k, void *list, int j, int undo, const void *c, int r)
{
    if ((r & 255) && (unsigned)j < SK_ELEMS && c && c == K[k].copy_tag)
        write_all(k, kit_of(k, list), (unsigned)j, K[k].copy);
    kept_for_undo(k, j, undo, r);
    return r;
}

/* u: the undo slot's record before stock's undo, which may empty the slot */
static int undo(int k, void *list, int j, const void *u, int r)
{
    if ((r & 255) && (unsigned)j < SK_ELEMS && u && u == K[k].undo_tag)
        write_all(k, kit_of(k, list), (unsigned)j, K[k].undo);
    return r;
}

static void clear_one(int k, void *list, int i)
{
    if ((unsigned)i < SK_ELEMS && field(k, 0))
        write_all(k, kit_of(k, list), (unsigned)i, 0);
}

static void clear_all(int k, void *list)
{
    unsigned e;
    if (!field(k, 0))
        return;
    for (e = 0; e < SK_ELEMS; e++)
        write_all(k, kit_of(k, list), e, 0);
}

/* is entry a (of index s) in list b, not yet matched (used)? -> its place,
 * marked used, or -1 */
static int match(const unsigned char *a, const unsigned char *b, unsigned char *used)
{
    int n;
    for (n = 0; n < ENTRIES; n++, b += ENTRY)
        if (!used[n] && b[2] == a[2] && b[3] == a[3] && b[4] == a[4] && b[0] == a[0]) {
            used[n] = 1;
            return n;
        }
    return -1;
}

/* does index s hold the same stock entries in both lists, order ignored? */
static int same(const unsigned char *now, const unsigned char *in, unsigned s)
{
    unsigned char used[ENTRIES];
    unsigned n, a = 0, b = 0;
    for (n = 0; n < ENTRIES; n++)
        used[n] = 0;
    const unsigned char *p;
    for (n = 0, p = now; n < ENTRIES; n++, p += ENTRY)
        if (p[2] < 13 && p[4] == s) {
            a++;
            if (match(p, in, used) < 0)
                return 0;
        }
    for (n = 0, p = in; n < ENTRIES; n++, p += ENTRY)
        b += p[2] < 13 && p[4] == s;
    return a == b;
}

/* the host's list write: in is the received list, decoded as the kit's */
static void received(int k, void *list, const unsigned char *in)
{
    unsigned char *kit;
    unsigned e;
    if (!field(k, 0))
        return;
    kit = kit_of(k, list);
    for (e = 0; e < SK_ELEMS; e++)
        if (!same(kit + (k == SCENE ? SCENE_LIST : PERF_LIST), in, e))
            write_all(k, kit, e, 0);
}

/* ---- the sites (mod.json): each called as the stock routine it replaces ---- */

int core_sk_scene_copy(void *list, int i)
{
    return copy(SCENE, list, i, core_sk_scene_copy_body(list, i));
}

int core_sk_scene_cut(void *list, int i, int u)
{
    before(SCENE, list, i);
    return cut(SCENE, i, u, core_sk_scene_cut_body(list, i, u));
}

int core_sk_scene_paste(void *list, int j, int u)
{
    const void *c = slot(CLIP_COPY);
    before(SCENE, list, j);
    return paste(SCENE, list, j, u, c, core_sk_scene_paste_body(list, j, u));
}

int core_sk_scene_undo(void *list, int j, int kind)
{
    const void *u = slot(CLIP_UNDO);
    return undo(SCENE, list, j, u, core_sk_scene_undo_body(list, j, kind));
}

void core_sk_scene_clear(void *list, int i)
{
    clear_one(SCENE, list, i);
    core_sk_scene_clear_body(list, i);
}

void core_sk_scene_clear_all(void *list)
{
    clear_all(SCENE, list);
    core_sk_scene_clear_all_body(list);
}

/* the receive's call of clear all (scenekeep.s gives the received list) */
void core_sk_scene_rx(void *list, const unsigned char *in)
{
    received(SCENE, list, in);
    core_sk_scene_clear_all_body(list);
}

int core_sk_perf_copy(void *list, int i)
{
    return copy(PERF, list, i, core_sk_perf_copy_body(list, i));
}

int core_sk_perf_cut(void *list, int i, int u)
{
    before(PERF, list, i);
    return cut(PERF, i, u, core_sk_perf_cut_body(list, i, u));
}

int core_sk_perf_paste(void *list, int j, int u)
{
    const void *c = slot(CLIP_COPY);
    before(PERF, list, j);
    return paste(PERF, list, j, u, c, core_sk_perf_paste_body(list, j, u));
}

int core_sk_perf_undo(void *list, int j, int kind)
{
    const void *u = slot(CLIP_UNDO);
    return undo(PERF, list, j, u, core_sk_perf_undo_body(list, j, kind));
}

void core_sk_perf_clear(void *list, int i)
{
    clear_one(PERF, list, i);
    core_sk_perf_clear_body(list, i);
}

void core_sk_perf_clear_all(void *list)
{
    clear_all(PERF, list);
    core_sk_perf_clear_all_body(list);
}

void core_sk_perf_rx(void *list, const unsigned char *in)
{
    received(PERF, list, in);
    core_sk_perf_clear_all_body(list);
}
