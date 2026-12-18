/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.30: the sample scope (docs/ADAPTING.md, "Sample-scope fields").
 * A storage field declared "scope": "sample" is laid out by elekloader as a
 * project array of 127 elements ("bits") or a project blob of 127 equal parts
 * ("bytes", cold or not), slot n's element or part at n - 1, the same layout
 * as such a field declared by hand. Its core_ext_fields entry carries bit 23,
 * and an array's element width in bits 0..5 (store.py's SAMPLE_FLAG).
 *
 * Core keeps core_sample_ids, a project blob of 128 entries of 16 bytes:
 * entry 0 a header, entry n the identity slot n's fields belong to, the
 * slot's reference in the project's pool table (its data + 0x58, 16 bytes a
 * slot; OS 1.74). A slot whose reference is no longer its identity has its
 * fields cleared (each element and part back at its default) and the new
 * reference stored as its identity:
 *   - core_sample_sync, after every project load (store.c, after
 *     core_ext_finish, before ev_project): a project whose blob has no header
 *     (saved before 0.30, or before its first sample-scope field) takes the
 *     slots' references as they are and clears nothing, so data a mod kept
 *     in the same fields declared as project arrays reads unchanged;
 *   - core_sample_check, every slot against the pool table, right after each
 *     of stock's slot functions returns: the load 0x400b719a (proj, ref,
 *     slot or -1: drive.c's core_drive_load), the clear 0x400b730c (proj,
 *     slot) and the reload of every slot's audio 0x400b739c (proj) (slots.s).
 *     -> the slots cleared.
 * A sync that can't run where it is called (the boot's own, finished at
 * ev_boot_drive, can find no pool table or extension yet) runs at the next
 * check instead, and CREATE NEW syncs the new project (core_sample_new
 * where the boot's load is still waiting). They run in the task that called
 * stock's function, never during a load (core_sample_unsync at its start:
 * nothing is checked until the loaded project's sync) and never in the audio interrupt: a cold part is cleared
 * on the card under core's mutex. Nothing is cleared while the live
 * project's blob can't be read whole.
 */

#define SLOTS 128                        /* the pool table's entries; slot 0 is no sample, here the header */
#define ID 16
#define SAMPLE_FLAG (1u << 23)
#define SC_TABLE 13                      /* store.py's: bits 0..15 index core_ext_fields */
#define KIND_ARRAY 1
#define KIND_BLOB 2
#define KIND_COLD 3
#define ZERO_RUN 256

extern const unsigned core_ext_fields[];
int core_store_read(unsigned field, void *item, int index, void *buf, unsigned at, unsigned n);
int core_store_write(unsigned field, void *item, int index, const void *buf, unsigned at, unsigned n);
void core_store_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);

/* the identities' descriptor (0 with no sample-scope field): the flashed
 * linker's core_sample_ids, set at .boot (core_sample_boot_init); the Drive
 * Loader writes its own at ev_boot_drive when only loaded mods have sample
 * fields (drive_store.Placed.sample_ids) */
unsigned core_sample_field;

#ifndef CORE_HOST
extern char core_sample_ids[];
#define IDS_FIELD core_sample_field
/* every entry: the flashed build's, then the Drive Loader's, up to the zero
 * entry that ends the table (as scenekeep.c reads it) */
#define FIELDS_END(i) (!core_ext_fields[3 * (i)])

/* ---- stock's (OS 1.74) ---- */
#define APP() (*(volatile unsigned *)0x419f28a8)                    /* the app, 0 before it is made */
#define APP_PROJECT ((unsigned (*)(unsigned))0x400ae492)              /* app -> the project, in %d0 */
#define POOL 0x58                                                     /* the pool table in the project's data */

/* the live project's pool table, or 0 */
static const unsigned char *pool(void)
{
    unsigned app = APP(), (*data)(void *);
    void *proj;
    unsigned char *d;
    if (!app || !(proj = (void *)APP_PROJECT(app)))
        return 0;
    data = (unsigned (*)(void *))(*(void ***)proj)[0x28 / 4];
    d = (unsigned char *)data(proj);     /* stock answers in %d0 only */
    return d ? d + POOL : 0;
}

void core_sample_clear_stock(void *proj, int slot);     /* slots.s */
void core_sample_clear_seen(void *proj, int slot);      /* samples.c: stock's clear and ev_sample_slot */
void core_sample_reload_stock(void *proj);
#else
const unsigned char *pool(void);
#endif

static const unsigned char magic[ID] = {'X', 'S', '2', '9'};
static unsigned char ids[SLOTS][ID];     /* the live project's core_sample_ids */
static int live;                         /* ids holds it */
static int loading;                      /* a project load is under way: no sync until its own */

static int same(const unsigned char *a, const unsigned char *b)
{
    int i;
    for (i = 0; i < ID; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void copy16(unsigned char *to, const unsigned char *from)
{
    int i;
    for (i = 0; i < ID; i++)
        to[i] = from[i];
}

/* slot's element or part of every sample-scope field, back at its default */
static void clear_slot(unsigned slot)
{
    static const unsigned char zero[ZERO_RUN];
    const unsigned *e;
    unsigned i, at, per, k, n;
    for (i = 0; !FIELDS_END(i); i++) {
        e = core_ext_fields + 3 * i;
        if (!(e[0] & SAMPLE_FLAG))
            continue;
        switch (e[0] >> 24 & 15) {
        case KIND_ARRAY:                 /* 0 kept is the default: the value given is XORed with no init */
            core_store_set_at(SC_TABLE << 28 | (e[0] & 63) << 22 | i, 0, 0, slot - 1, 0);
            break;
        case KIND_BLOB:
        case KIND_COLD:
            per = e[2] / (SLOTS - 1);
            at = (slot - 1) * per;
            for (k = 0; k < per; k += n) {
                n = per - k < ZERO_RUN ? per - k : ZERO_RUN;
                core_store_write(SC_TABLE << 28 | i, 0, 0, zero, at + k, n);
            }
            break;
        }
    }
}

static void take(unsigned slot, const unsigned char *ref)
{
    clear_slot(slot);
    copy16(ids[slot], ref);
    core_store_write(IDS_FIELD, 0, 0, ids[slot], ID * slot, ID);
}

static int sync_ids(void);

int core_sample_check(void)
{
    const unsigned char *p;
    unsigned s;
    int n = 0;
    if (!live && (loading || !sync_ids()))   /* a sync that could not run yet (the boot's) runs here */
        return 0;
    if (!(p = pool()))
        return 0;
    for (s = 1; s < SLOTS; s++)
        if (!same(ids[s], p + ID * s)) {
            take(s, p + ID * s);
            n++;
        }
    return n;
}

/* core_ext_load_begin: the pool table is the loading project's from here */
void core_sample_unsync(void)
{
    live = 0;
    loading = 1;
}

/* CREATE NEW (store.c): a new project, synced at once or at the first check */
void core_sample_new(void)
{
    live = 0;
    loading = 0;
}

#ifndef CORE_HOST
/* .boot (core_store_boot_init): the flashed linker's descriptor */
void core_sample_boot_init(void)
{
    core_sample_field = (unsigned)core_sample_ids;
}

/* 0x400b730c(proj, slot), slots.s */
void core_sample_clear(void *proj, int slot)
{
    core_sample_clear_seen(proj, slot);
    core_sample_check();
}

/* 0x400b739c(proj), slots.s */
void core_sample_reload(void *proj)
{
    core_sample_reload_stock(proj);
    core_sample_check();
}
#endif

/* the live project's identities read, or taken where it has none: 1 when live */
static int sync_ids(void)
{
    const unsigned char *p;
    unsigned s;
    live = 0;
    if (!IDS_FIELD || !(p = pool()))
        return 0;
    if (core_store_read(IDS_FIELD, 0, 0, ids, 0, sizeof ids) != (int)sizeof ids)
        return 0;
    if (!same(ids[0], magic)) {          /* never kept: the slots as they are */
        copy16(ids[0], magic);
        for (s = 1; s < SLOTS; s++)
            copy16(ids[s], p + ID * s);
        if (core_store_write(IDS_FIELD, 0, 0, ids, 0, sizeof ids) != (int)sizeof ids)
            return 0;
    }
    return live = 1;
}

void core_sample_sync(void)
{
    loading = 0;
    if (sync_ids())
        core_sample_check();
}
