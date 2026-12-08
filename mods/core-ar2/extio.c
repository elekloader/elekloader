/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.27: the project's extension on the Rytm (docs/ADAPTING.md,
 * "Extension storage"): ext.c's records given their RAM, the eMMC and the live
 * project's items. OS 1.74.
 *
 * Where on the card (byte addresses; stock's code never reaches them, KB
 * emmc-map): the extension of project slot n (0..127) at 20000000 + n x 2 MiB,
 * and the working project's beside each of stock's two working-state slots,
 * 0f600000 by A (0f400000) and 0fa00000 by B (0f800000). Stock's boot loads
 * the state slot whose header is valid (A first) and keeps which in
 * 0x40291144; every state write of that power-on (the power-fail save, a
 * full write) then goes to the other slot, which the next boot loads. So the
 * boot reads the working extension beside the slot stock loaded, writes it
 * whole beside the other one, and from then on the UI tick writes a changed
 * sector there, one a tick.
 *
 * The stamp: the project's core_x_id (random, never 0) and core_x_count (its
 * saves), inline in the project's own bytes, so stock saves and loads it with
 * the project. An extension is read back only under the stamp the loaded
 * project carries; any other is every record at defaults.
 *
 * The block driver (0x40092436 read, 0x40092606 write: sector, bytes, buffer;
 * 0 done) takes the card's mutex itself and waits on the card's interrupt,
 * so it runs from a task. Core's own mutex keeps the UI tick and the jobs
 * (load, save, CREATE NEW) from working on the extension at once; the audio
 * interrupt only sets fields, with interrupts masked. */
#include "ext.h"

extern unsigned char __ext_ram[];
extern char __xsz1[], __xsz2[], __xsz3[], __xgen1[], __xgen2[];
extern char core_xh_sound[], core_xh_kit[], core_xh_pattern[], core_x_id[], core_x_count[];

unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);
int core_store_guarded(void);

#define DRV_READ ((int (*)(unsigned, int, void *))0x40092436)
#define DRV_WRITE ((int (*)(unsigned, int, const void *))0x40092606)
#define MUTEX_LOCK ((int (*)(void *))0x400010bc)
#define MUTEX_UNLOCK ((void (*)(void *))0x400011ee)
#define BOOT_STATE (*(volatile int *)0x40291144)    /* the state slot the boot loaded: 0 A, 1 B, < 0 none */
#define CURRENT_TASK (*(volatile unsigned *)0x42f67924)  /* the running task, the mutex's owner word */
#define DTCN0 (*(volatile unsigned *)0xfc07000c)    /* DMA timer 0's count */

#define SLOT_SECTOR(n) (0x100000u + 0x1000u * (n))  /* 20000000 + n x 2 MiB */
#define STATE_SECTOR(i) (0x7b000u + 0x2000u * (i))  /* 0f600000, 0fa00000 */

/* the live project (store.c's addresses) */
#define LIVE_PROJECT ((unsigned char *)0x407c89cb)
#define LIVE_KITS (LIVE_PROJECT + 0xa8cf18)
#define LIVE_KITS_SAVED 0x4f180
#define LIVE_KIT_SIZE 2531
#define LIVE_KIT_SOUNDS 42
#define LIVE_SOUND_SIZE 152
#define LIVE_POOL (LIVE_PROJECT + 0xb4b27c)
#define LIVE_PATTERN0 (LIVE_PROJECT + 24)       /* the working pattern, then the 128 */
#define LIVE_PATTERNS (LIVE_PROJECT + 85784)
#define LIVE_PATTERN_SIZE 85760

#define SC_XSOUND 7                             /* store.py's SCOPE_NUM */
#define SC_XKIT 8
#define SC_XGLOBAL 9
#define SC_XTRACK 10
#define SC_XPATTERN 11
#define SC_XPROJECT 12

static struct ext X;
static unsigned mutex[3];
static unsigned char ready;                     /* set up, with an extension */
static unsigned char live;                      /* the RAM holds the live project's records */
static unsigned cur_id, cur_count;              /* the stamp those records are under */
static unsigned phase;                          /* the UI tick's scan: the step it is at */
unsigned core_ext_dropped;                      /* writes a full scope dropped (stats) */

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

static int io_read(void *c, unsigned s, unsigned char *b)
{
    (void)c;
    return DRV_READ(s, EXT_SECTOR, b) ? -1 : 0;
}

static int io_write(void *c, unsigned s, const unsigned char *b)
{
    (void)c;
    return DRV_WRITE(s, EXT_SECTOR, b) ? -1 : 0;
}

static unsigned io_mask(void *c)
{
    (void)c;
    return irq_mask();
}

static void io_unmask(void *c, unsigned was)
{
    (void)c;
    irq_restore(was);
}

static const struct ext_io io = {io_read, io_write, io_mask, io_unmask, 0};

/* where the working extension goes this power-on: beside the state slot
 * stock writes, the one its boot did not load (A when it loaded none) */
static unsigned work_sector(void)
{
    int b = BOOT_STATE;
    return STATE_SECTOR(b < 0 || b > 1 ? 0 : (b + 1) & 1);
}

/* .boot (core_store_boot_init): the layout the linker gave, every record at
 * defaults */
void core_ext_boot_init(void)
{
    struct ext_geo g;
    ext_geo_from(&g, (unsigned)__xsz1, (unsigned)__xsz2, (unsigned)__xsz3, (unsigned)__xgen1, (unsigned)__xgen2);
    ready = g.sectors != 0;
    if (ready)
        ext_setup(&X, __ext_ram, &g);
}

static void lock(void)
{
    MUTEX_LOCK(mutex);
}

static void unlock(void)
{
    MUTEX_UNLOCK(mutex);
}

/* ---- the scan: every handle the live project's items carry ---- */

static void mark(unsigned scope, unsigned field, void *item)
{
    unsigned h;
    if (!field)
        return;
    h = core_store_get(field, item, 0);
    if (h)
        ext_scan_mark(&X, scope, h);
}

static void scan_kits(int from, int to)
{
    int s, k, t;
    unsigned char *kit;
    unsigned fk = ext_handles(&X, XS_KIT) ? (unsigned)core_xh_kit : 0;
    unsigned fs = ext_handles(&X, XS_SOUND) ? (unsigned)core_xh_sound : 0;
    for (s = 0; s < 2; s++)
        for (k = from; k < to; k++) {
            kit = LIVE_KITS + (s ? LIVE_KITS_SAVED : 0) + LIVE_KIT_SIZE * k;
            mark(XS_KIT, fk, kit);
            if (fs)
                for (t = 0; t < 12; t++)
                    mark(XS_SOUND, fs, kit + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t);
        }
}

static void scan_rest(void)
{
    int k;
    unsigned fs = ext_handles(&X, XS_SOUND) ? (unsigned)core_xh_sound : 0;
    unsigned fp = ext_handles(&X, XS_PATTERN) ? (unsigned)core_xh_pattern : 0;
    if (fs)
        for (k = 0; k < 128; k++)
            mark(XS_SOUND, fs, LIVE_POOL + LIVE_SOUND_SIZE * k);
    if (fp) {
        mark(XS_PATTERN, fp, LIVE_PATTERN0);
        for (k = 0; k < 128; k++)
            mark(XS_PATTERN, fp, LIVE_PATTERNS + LIVE_PATTERN_SIZE * k);
    }
}

static void scan_end(void)
{
    unsigned short sr = irq_mask();
    ext_scan_end(&X);
    irq_restore(sr);
}

/* a whole scan, from a job (under the mutex): the tick's starts again */
static void scan_all(void)
{
    ext_scan_begin(&X);
    scan_kits(0, 128);
    scan_rest();
    scan_end();
    phase = 0;
}

/* ---- the stamp ---- */

static unsigned mint(void)
{
    static unsigned seed;
    unsigned v;
    do {
        seed = seed * 1664525u + 1013904223u + DTCN0 + cur_id;
        v = seed ^ seed >> 15 ^ DTCN0 << 7;
    } while (!v);
    return v;
}

static void stamp(unsigned id, unsigned count)
{
    core_store_set((unsigned)core_x_id, 0, 0, id);
    core_store_set((unsigned)core_x_count, 0, 0, count);
}

/* ---- the project's lifecycle ---- */

/* CREATE NEW and the project reset (st_proj_init, after the stored project's
 * store is cleared): a new project, a new ID, every record at defaults,
 * written whole beside the state slot. During the boot's own load
 * (boot_wait) the extension waits for core_ext_finish. */
void core_ext_new(int boot_wait)
{
    if (!ready)
        return;
    lock();
    cur_id = mint();
    cur_count = 0;
    stamp(cur_id, cur_count);
    ext_clear(&X);
    phase = 0;
    if (!boot_wait) {
        ext_write_all(&X, &io, work_sector(), cur_id, cur_count);
        live = 1;
    }
    unlock();
}

/* After any project load (proj_finish, before ev_project; the stored
 * project already holds the loaded image's stamp): boot, the boot's load
 * (the working extension beside the state slot stock loaded, else the other
 * one); slot, a LOAD PROJECT's slot (0..127, its extension), else -1: a load
 * from another source (a recall of the stored project, SysEx, Overbridge,
 * a file), which keeps the records when the stamp is the one they are under
 * and has none otherwise. A project with no stamp (saved before 0.27, or
 * with no extension fields) gets a new ID now. A device failure leaves
 * every record at defaults and writes no extension. */
void core_ext_finish(int boot, int slot)
{
    unsigned id, count;
    int r, b;
    if (!ready)
        return;
    if (core_store_guarded()) {          /* (0.24) a layout this build can't read: no extension */
        lock();
        ext_clear(&X);
        cur_id = cur_count = 0;
        live = 0;
        unlock();
        return;
    }
    lock();
    id = core_store_get((unsigned)core_x_id, 0, 0);
    count = core_store_get((unsigned)core_x_count, 0, 0);
    if (!boot && slot < 0 && live && id && id == cur_id && count == cur_count) {
        unlock();                        /* the same project's records: kept */
        return;
    }
    if (!id) {
        id = mint();
        count = 0;
        stamp(id, count);
        ext_clear(&X);
        r = EXT_DEFAULTS;
    } else if (boot) {
        b = BOOT_STATE;
        r = EXT_DEFAULTS;
        if (b == 0 || b == 1)
            r = ext_load(&X, &io, STATE_SECTOR(b), id, count);
        if (r == EXT_DEFAULTS)           /* the other mirror: the same stamp, maybe older records of its own */
            r = ext_load(&X, &io, work_sector(), id, count);
    } else if (slot >= 0 && slot < 128)
        r = ext_load(&X, &io, SLOT_SECTOR(slot), id, count);
    else {
        ext_clear(&X);
        r = EXT_DEFAULTS;
    }
    cur_id = id;
    cur_count = count;
    scan_all();
    ext_settle(&X);
    if (r != EXT_FAILED)
        ext_write_all(&X, &io, work_sector(), id, count);
    live = 1;
    unlock();
}

/* A whole save of the live project (st_proj_save, after ev_project_save's
 * pre handlers, before stock serializes): records no item names back to
 * defaults, the slot's extension written whole under the next count, the
 * working one's changed sectors and then its header under it, and the
 * project's stamp last, so stock writes it with the project. */
void core_ext_save(int slot)
{
    unsigned n;
    if (!ready || !live || slot < 0 || slot >= 128 || core_store_guarded())
        return;
    lock();
    scan_all();
    ext_cleanup(&X);
    n = cur_count + 1;
    if (!ext_write_all(&X, &io, SLOT_SECTOR(slot), cur_id, n) && !ext_flush(&X, &io, work_sector()) &&
        !ext_write_header(&X, &io, work_sector(), cur_id, n)) {
        cur_count = n;
        stamp(cur_id, n);
    }
    unlock();
}

/* ev_tick (UI task): a step of the scan of the live items, and a changed
 * sector to the working extension */
#define KITS_A_TICK 16

void core_ext_tick(void *ctrl)
{
    (void)ctrl;
    unsigned short sr;
    if (!ready || !live)
        return;
    sr = irq_mask();                     /* a job holds it: this tick does nothing, the UI keeps running */
    if (mutex[0] && mutex[0] != CURRENT_TASK) {
        irq_restore(sr);
        return;
    }
    lock();
    irq_restore(sr);
    if (phase == 0)
        ext_scan_begin(&X);
    if (phase < 128 / KITS_A_TICK)
        scan_kits(phase * KITS_A_TICK, (phase + 1) * KITS_A_TICK);
    else {
        scan_rest();
        scan_end();
    }
    phase = phase < 128 / KITS_A_TICK ? phase + 1 : 0;
    ext_tick(&X, &io, work_sector());
    core_ext_dropped = X.dropped;
    unlock();
}

/* ---- the fields: core_store_get and core_store_set for the x scopes ---- */

/* the record a field of scope reaches for item (and index); with make, one
 * the item may write: given if it has none, copied if another item shares
 * it. Interrupts masked (core_store_set's). */
static unsigned char *record(unsigned scope, unsigned char *item, int index, int make)
{
    unsigned hf, xs, h, n;
    if (!ready || !live)
        return 0;
    switch (scope) {
    case SC_XGLOBAL:
        return (unsigned)index < 4 ? ext_rec(&X, XS_GLOBAL, index + 1) : 0;
    case SC_XPROJECT:
        return ext_rec(&X, XS_PROJECT, 1);
    case SC_XSOUND:
        hf = (unsigned)core_xh_sound, xs = XS_SOUND;
        break;
    case SC_XKIT:
        hf = (unsigned)core_xh_kit, xs = XS_KIT;
        break;
    case SC_XTRACK:
        if ((unsigned)index >= EXT_TRACKS)
            return 0;
        /* fall through */
    case SC_XPATTERN:
        hf = (unsigned)core_xh_pattern, xs = XS_PATTERN;
        break;
    default:
        return 0;
    }
    if (!item || !hf)
        return 0;
    h = core_store_get(hf, item, 0);
    if (make && (!h || ext_shared(&X, xs, h))) {
        n = h ? ext_clone(&X, xs, h) : ext_alloc(&X, xs);
        if (!n)
            return 0;                    /* none left: the write is dropped (X.dropped) */
        core_store_set(hf, item, 0, n);
        h = n;
    }
    if (!h)
        return 0;
    return scope == SC_XTRACK ? ext_track(&X, h, index) : ext_rec(&X, xs, h);
}

/* field: its descriptor (store.py's: scope 28..31, width 22..27, offset 0..15) */
unsigned core_ext_get(unsigned field, void *item, int index)
{
    unsigned char *r = record(field >> 28, item, index, 0);
    return r ? ext_get(r, field & 0xffff, field >> 22 & 63) : 0;
}

void core_ext_set(unsigned field, void *item, int index, unsigned value)
{
    unsigned o = field & 0xffff, w = field >> 22 & 63;
    unsigned char *r = record(field >> 28, item, index, !!value);   /* a zero into no record: nothing to keep */
    if (!r)
        return;
    ext_put(r, o, w, value);
    ext_touch(&X, r + (o >> 3), ((o & 7) + w + 7) >> 3);
}
