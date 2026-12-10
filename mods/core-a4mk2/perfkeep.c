/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.14: perf-scope storage fields (docs/ADAPTING.md, "Scene and
 * perf scopes"), core-ar2 0.28's scenekeep.c for the A4, which has no
 * scenes. Every address is OS 1.56's (KB storage-scope-trace, sections 1
 * and "Build inputs" 3 and 6).
 *
 * A field declared "scope": "perf" is a kit array of 12 in the kit's
 * extension record (the linker lays it out so), element n for performance
 * entry n: macros A..J, then CONTROL IN 1 and 2. The A4 keeps the 12 as a
 * fixed array of the kit (+0x764, 0x26 bytes each), and stock never moves an
 * entry to another index, so whole-kit moves (kit copy, paste, load, save,
 * project load, SysEx, the host's kit writes) carry the kit's record and
 * need nothing here. Stock also edits them through:
 *
 *   PerfSetup copy (kit)          all 12 -> the copy shadow, tagged with the
 *                                 clipboard's copy record (a PerfSetupCopy)
 *   PerfSetup paste (kit)         on success all 12 <- the copy shadow if the
 *                                 copy slot still holds its record
 *   PerfSetup clear (kit, undo)   all 12 -> defaults
 *   PerfParam copy (entry)        entry i -> the copy shadow (a PerfParamCopy)
 *   PerfParam paste (entry)       entry j <- the copy shadow, as above
 *   PerfParam clear (entry, undo) entry i -> defaults
 *   host write, kind 0x10         one entry, field by field: when its
 *                                 targets or bipolar flag change, the
 *                                 entry's elements -> defaults (core-ar2's
 *                                 option C); a name or value alone keeps them
 *
 * Both pastes always leave an undo record, but stock's two undo routines
 * have no caller in 1.56, so there is no undo to follow. Stock's records hold
 * no kit or index, so a copy in one kit pastes into another, as stock's own
 * entries do. An element is moved raw (the value XOR its init). The shadows
 * keep 12 elements of each field, at most PK_MAX perf fields (store.py
 * MAX_SCENE_FIELDS). All of these run in the UI task.
 */

#define PK_MAX 32
#define PK_PERF (1u << 21)                      /* store.py PERF_FLAG */
#define ELEMS 12
#define SC_TABLE 13
#define KIND_ARRAY 1

#define PERF_AT 0x764                           /* a live kit's 12 entries */
#define ENTRY 0x26                              /* name 16, 5 targets x 4, value, bipolar */
#define ENTRY_TARGETS 0x10
#define ENTRY_VALUE 0x24
#define ENTRY_BIPOLAR 0x25
#define KIT_LIVE_VT 0x34                        /* the kit object's virtual: its live kit */
#define PARAM_ENTRY_VT 0x28                     /* the PerfParam object's: its live entry */
#define PARAM_INDEX 0x98                        /* its entry's index */

#ifndef STOCK                                   /* tests/core_a4mk2_perfkeep_host.c gives its own */
#define CLIPBOARD (*(unsigned char *volatile *)0x418717d8)
#endif
#define CLIP_COPY 4
#define VT_SETUP_COPY 0x401a1108u               /* PerfSetupCopy: all 12 */
#define VT_PARAM_COPY 0x401a2880u               /* PerfParamCopy: one */

extern const unsigned core_ext_fields[];
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem);
void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);

/* stock's routines past their first instructions (perfkeep.s) */
int core_pk_setup_copy_body(void *kit);
int core_pk_setup_paste_body(void *kit);
int core_pk_setup_clear_body(void *kit, int undo);
int core_pk_param_copy_body(void *param);
int core_pk_param_paste_body(void *param);
int core_pk_param_clear_body(void *param, int undo);

unsigned core_perf_moved;                       /* (stats) entries moved, cleared or reset; the linker's mark too */

static unsigned shadow[PK_MAX][ELEMS];
static const void *tag;                         /* the copy record the shadow goes with */
static unsigned tag_vt;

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
#else
static unsigned short irq_mask(void)
{
    return 0;
}

static void irq_restore(unsigned short sr)
{
    (void)sr;
}
#endif

static unsigned field(unsigned n)
{
    const unsigned *e;
    unsigned i;
    for (i = 0, e = core_ext_fields; e[0]; i++, e += 3)
        if ((e[0] >> 24 & 15) == KIND_ARRAY && e[0] & PK_PERF && !n--)
            return (unsigned)SC_TABLE << 28 | (e[0] & 63) << 22 | i;
    return 0;
}

static const unsigned char *copy_record(void)
{
    unsigned char *c = CLIPBOARD;
    return c ? *(const unsigned char **)(c + CLIP_COPY) : 0;
}

/* is the copy slot's record still the one the shadow was taken with? */
static int still(const unsigned char *rec, unsigned vt)
{
    return rec && rec == tag && tag_vt == vt
        && ((unsigned)rec[0] << 24 | rec[1] << 16 | rec[2] << 8 | rec[3]) == vt;
}

/* a virtual of obj with no argument: stock returns in %d0 only, so it is
 * called as returning an integer, never a pointer, which GCC would take
 * from %a0 (as moments.c) */
static void *call(void *obj, unsigned vt)
{
    return obj ? (void *)((unsigned long (*)(void *))(*(void ***)obj)[vt / 4])(obj) : 0;
}

/* a PerfParam object's live kit and index, or 0 */
static unsigned char *kit_of_param(void *param, unsigned *i)
{
    unsigned char *e = call(param, PARAM_ENTRY_VT);
    *i = param ? *(unsigned *)((unsigned char *)param + PARAM_INDEX) : ELEMS;
    return e && *i < ELEMS ? e - PERF_AT - ENTRY * *i : 0;
}

static void read(void *kit, unsigned lo, unsigned n, unsigned at)
{
    unsigned k, f, e;
    unsigned short sr;
    for (k = 0; k < PK_MAX && (f = field(k)); k++)
        for (e = 0; e < n; e++) {
            sr = irq_mask();
            shadow[k][at + e] = core_ext_get_at(f, kit, 0, lo + e);
            irq_restore(sr);
        }
}

/* elements lo.. of every perf field from the shadow at at.. (v 0: defaults) */
static void write(void *kit, unsigned lo, unsigned n, int v, unsigned at)
{
    unsigned k, f, e;
    unsigned short sr;
    for (k = 0; k < PK_MAX && (f = field(k)); k++)
        for (e = 0; e < n; e++) {
            sr = irq_mask();
            core_ext_set_at(f, kit, 0, lo + e, v ? shadow[k][at + e] : 0);
            irq_restore(sr);
        }
    if (k)
        core_perf_moved++;
}

/* ---- the sites (mod.json): each called as the stock routine it replaces ---- */

int core_pk_setup_copy(void *kobj)
{
    int r = core_pk_setup_copy_body(kobj);
    void *kit = call(kobj, KIT_LIVE_VT);
    if ((r & 255) && kit && field(0)) {
        read(kit, 0, ELEMS, 0);
        tag = copy_record(), tag_vt = VT_SETUP_COPY;
    }
    return r;
}

int core_pk_setup_paste(void *kobj)
{
    const unsigned char *c = copy_record();
    int ok = still(c, VT_SETUP_COPY);
    int r = core_pk_setup_paste_body(kobj);
    void *kit = call(kobj, KIT_LIVE_VT);
    if ((r & 255) && ok && kit && field(0))
        write(kit, 0, ELEMS, 1, 0);
    return r;
}

int core_pk_setup_clear(void *kobj, int undo)
{
    int r = core_pk_setup_clear_body(kobj, undo);
    void *kit = call(kobj, KIT_LIVE_VT);
    if ((r & 255) && kit && field(0))
        write(kit, 0, ELEMS, 0, 0);
    return r;
}

int core_pk_param_copy(void *param)
{
    int r = core_pk_param_copy_body(param);
    unsigned i;
    unsigned char *kit = kit_of_param(param, &i);
    if ((r & 255) && kit && field(0)) {
        read(kit, i, 1, 0);
        tag = copy_record(), tag_vt = VT_PARAM_COPY;
    }
    return r;
}

int core_pk_param_paste(void *param)
{
    const unsigned char *c = copy_record();
    int ok = still(c, VT_PARAM_COPY);
    int r = core_pk_param_paste_body(param);
    unsigned j;
    unsigned char *kit = kit_of_param(param, &j);
    if ((r & 255) && ok && kit && field(0))
        write(kit, j, 1, 1, 0);
    return r;
}

int core_pk_param_clear(void *param, int undo)
{
    int r = core_pk_param_clear_body(param, undo);
    unsigned i;
    unsigned char *kit = kit_of_param(param, &i);
    if ((r & 255) && kit && field(0))
        write(kit, i, 1, 0, 0);
    return r;
}

/* the host's write of one entry (perfkeep.s, 0x400f8ba0): param the entry's
 * PerfParam object, in the received entry decoded in live form; the live
 * entry still the old one */
void core_pk_rx(void *param, const unsigned char *in)
{
    unsigned i, b;
    unsigned char *kit = kit_of_param(param, &i), *now;
    if (!kit || !in || !field(0))
        return;
    now = kit + PERF_AT + ENTRY * i;
    for (b = ENTRY_TARGETS; b < ENTRY; b++)
        if (b != ENTRY_VALUE && now[b] != in[b]) {
            write(kit, i, 1, 0, 0);
            return;
        }
}
