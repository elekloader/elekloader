/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.28: the project's extension on the Rytm (docs/ADAPTING.md,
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
 * boot reads the working extension beside the slot stock loaded (with the
 * home slot's copy under what it leaves out), writes the sectors it holds
 * beside the other one, and from then on core's drain task writes the changed
 * sectors there (0.28: the UI tick only scans and wakes it).
 *
 * The stamp: the project's core_x_id (random, never 0) and core_x_count (its
 * saves), inline in the project's own bytes, so stock saves and loads it with
 * the project. An extension is read back only under the stamp the loaded
 * project carries; any other is every record at defaults.
 *
 * The block driver (0x40092436 read, 0x40092606 write: sector, bytes, buffer;
 * 0 done) takes the card's mutex itself and waits on the card's interrupt,
 * so it runs from a task, and blocks only that task. Core's own mutex keeps
 * the UI tick, the drain task and the jobs (load, save, CREATE NEW) from
 * working on the extension at once; the audio interrupt only sets fields,
 * with interrupts masked.
 *
 * The drain task (KB rtos-tasks-and-powerfail; decided 2026-12-09): stock
 * never writes the card from the UI task, and keeps its own working copy
 * (the RAM image) current from its job worker (prio 2). Core's task runs at
 * prio 1, below the worker, the UI (6) and every other task but main's idle
 * spin it shares round robin with; it waits on an event the UI tick sets
 * while ext_due says there is work, then writes every changed sector, a run
 * (EXT_RUN sectors) at a time, taking the mutex for each run only, so the
 * tick's scan and the jobs get in between. The mutex has no priority
 * inheritance: a save that arrives during a run waits for that one run. A
 * boot that never reaches ev_boot_done (flag 0x80) has no task, and the tick
 * writes a run itself as before. */
#include "ext.h"
#include "cold.h"

extern unsigned char __ext_ram[];
extern char __xsz1[], __xszg[], __xszp[], __xsz3[], __xgen1[], __xgen2[];
extern char __xcold1[], __xcold2[];             /* (0.29) the cold layout (cold.c's cold_layout_from) */
#define CORE_EXT_LAYOUT_WORDS 6                  /* (0.28) core_ext_layout's: the six above */
extern const unsigned core_ext_fields[];        /* (wide fields) by index: scope and kind, first bit, count */
extern char core_xh_sound[], core_xh_kit[], core_xh_pattern[], core_x_id[], core_x_count[];

unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);
int core_store_guarded(void);
int core_store_field_in(unsigned field, void *item, unsigned a, unsigned n);

#define DRV_READ ((int (*)(unsigned, int, void *))0x40092436)
#define DRV_WRITE ((int (*)(unsigned, int, const void *))0x40092606)
#define MUTEX_LOCK ((int (*)(void *))0x400010bc)
#define MUTEX_UNLOCK ((void (*)(void *))0x400011ee)
#define BOOT_STATE (*(volatile int *)0x40291144)    /* the state slot the boot loaded: 0 A, 1 B, < 0 none */
#define CURRENT_TASK (*(volatile unsigned *)0x42f67924)  /* the running task, the mutex's owner word */
#define DTCN0 (*(volatile unsigned *)0xfc07000c)    /* DMA timer 0's count */
#define TASK_CREATE ((void (*)(void *, void (*)(void), int, void *, unsigned))0x40000de4) /* tcb, entry, prio, stack base, size */
#define TASK_START ((void (*)(void *))0x40000e30)   /* ready; no switch until the next tick */
#define EVENT_WAIT ((void (*)(void *))0x40000f36)   /* {flag, waiter}: one waiter, blocks forever, clears the flag */
#define EVENT_SET ((void (*)(void *))0x40001078)    /* any task or interrupt; a set with no waiter is kept once */
#define DRAIN_PRIO 1
#define DRAIN_STACK 0x4000                      /* the job worker's, which calls the same driver */

#define SLOT_SECTOR(n) (0x100000u + 0x1000u * (n))  /* 20000000 + n x 2 MiB */
#define STATE_SECTOR(i) (0x7b000u + 0x2000u * (i))  /* 0f600000, 0fa00000 */
/* (0.29) cold blobs: 130 areas of COLD_AREA sectors from 0a23e000, the 128
 * slots' and then one beside each working-state slot; the last ends at
 * 0f400000. Below them, from 00608000 (past a refused sound upload's worst
 * overrun, 00607a00), is the Drive Loader's mods store */
#define COLD_FIRST 0x511f0u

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

/* the clipboard (KB item-buffer-lifetimes): slot 0 the copy, slot 1 undo,
 * each a shared pointer to a record whose word 0 is its kind's vtable and
 * whose item bytes follow from +4 as the live item's */
#define CLIPBOARD (*(unsigned char *volatile *)0x419f28b8)
#define VT_SOUND 0x401cbd64u
#define VT_KIT 0x401dc560u
#define VT_PATTERN 0x401dd338u
#define VT_PROJECT 0x401cbc5cu
#define PROJECT_IMAGE 0x1f9f32                  /* a ProjectCopy's image, from +4 */

#define SC_XSOUND 7                             /* store.py's SCOPE_NUM */
#define SC_XKIT 8
#define SC_XGLOBAL 9
#define SC_XTRACK 10
#define SC_XPATTERN 11
#define SC_XPROJECT 12
#define SC_TABLE 13                             /* (wide fields) bits 0..15 index core_ext_fields */
#define EXT_STEP_FLAG (1u << 20)                /* (0.39) store.py's STEP_FLAG: a step-scope field's entry */

static struct ext X;
static struct cold C;
static unsigned char cold_ready;                /* (0.29) the layout keeps cold fields */
unsigned core_ext_cold[2];                      /* (0.29) __xcold1, __xcold2 from .boot; a Drive Loader may
                                                   raise them in ev_boot_drive (core_ext_cold_relayout) */
static unsigned built_cold[2];
unsigned core_ext_cold_bad;                     /* (0.29, stats) cold sectors that failed their footer */
unsigned core_ext_cold_last;                    /* (0.29, stats) 1 + the last load's cold result, as core_ext_last */
unsigned core_ext_cold_copied;                  /* (0.29, stats) data sectors the last cold save wrote */
unsigned core_ext_cold_ms;                      /* (0.29, stats) how long it took, in ms (to 32 s) */
#define TICKS_MS 132000u                        /* DMA timer 0 a millisecond (rows.c's HELD_TICKS) */
static unsigned mutex[3];
static unsigned char ready;                     /* set up, with an extension */
static unsigned char live;                      /* the RAM holds the live project's records */
extern volatile unsigned core_follow_flags;     /* (0.33) rows.s's gate word: byte 3 is core_ext_follow */
#define core_ext_follow (((volatile unsigned char *)&core_follow_flags)[3])   /* ready, live and no load:
                                                   rows.s calls core_ext_copied */
static unsigned cur_id, cur_count;              /* the stamp those records are under */
static unsigned phase;                          /* the UI tick's scan: the step it is at */
static unsigned drain_tcb[0x54 / 4] __attribute__((aligned(4)));           /* the drain task's TCB (0x54 bytes, zeroed: the switch loads its registers) */
static unsigned drain_stack[DRAIN_STACK / 4] __attribute__((aligned(4)));
static unsigned drain_ev[2] __attribute__((aligned(4)));                    /* the event the UI tick sets */
static unsigned char drain_on;                  /* the task runs: the tick no longer writes */
unsigned core_ext_drained;                      /* card writes the drain task made (stats) */
unsigned core_ext_busy;                         /* 1 while changed sectors wait for the working copy (stats) */
unsigned core_ext_dropped;                      /* writes a full scope dropped (stats) */
unsigned core_ext_junk;                         /* items the last scan saw naming no record (stats) */
unsigned core_ext_bad;                          /* sectors the last load found bad (stats) */
unsigned core_ext_hf[3], core_ext_hn[3];       /* (stats) the handle fields of a sound, kit, pattern, and the
                                                   records each scope has: an item's handle past its n is junk */
unsigned core_ext_last;                         /* 1 + the last load's ext_load result (EXT_LOADED, EXT_DEFAULTS:
                                                   no extension or another stamp, EXT_FAILED); 0 none yet */
static unsigned log_n, loading, log_dropped;   /* a project load's write log (S5, below) */
static void log_replay(int keep);
void core_store_stage_replay(int keep);                       /* store.c: a load's staged conversions */
int core_store_stage_get(unsigned field, void *item, int index, unsigned *raw);
extern unsigned core_store_stage_dropped;

/* (0.39) per-step fields' data gate (stepxio.c): the track records may
 * have changed wholesale, or a record's step data was written or rewritten */
void core_stepx_stale(void);
void core_stepx_mark(const unsigned char *rec);
void core_stepx_check(const unsigned char *rec);
void core_stepx_handle(unsigned h);
void core_stepx_tick(void);

/* core_ext_follow from ready, live and loading, after each changes; (0.39)
 * the step fields' map is built again before the gate trusts it */
static void follow(void)
{
    core_ext_follow = ready && live && !loading;
    core_stepx_stale();
}

#ifndef CORE_HOST                              /* tests/core_*_extio_host.c: no interrupts there */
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
static unsigned short irq_mask(void) { return 0; }
static void irq_restore(unsigned short sr) { (void)sr; }
#endif

/* ---- (0.37) ev_ext: what happens to the records, delivered at the UI tick ----
 * For a mod that keeps something of its own per item elsewhere (expander-core:
 * its records on the box, keyed on core_x_id, the scope and the item's
 * handle): f(what, a, b, c), in the UI task, from core_ext_tick.
 *   CORE_EXT_ID     the project's stamp changed: a the id, b the count, c the
 *                   id before; what's bits 8..15 why (CREATE NEW, a load, a
 *                   save into another slot, a save into its home)
 *   CORE_EXT_SPLIT  an item about to write a record it shared got a copy of
 *                   its own: a the scope, b the handle copied, c the copy's
 *   CORE_EXT_GIVEN  an item got a record at defaults, or one of a clipboard
 *                   or library copy: a the scope, b the handle
 *   CORE_EXT_FREED  a record no item names was zeroed, or may be given again:
 *                   a the scope, b the handle
 *   CORE_EXT_LOST   events were lost (the queue was full): read again
 * The scope is STORE_SOUND, STORE_KIT or STORE_PATTERN. Each tick gives the
 * queued events in order, then the handles freed; an event that gives a
 * handle drops a FREED of that handle not yet given, since the handle's
 * old contents are gone either way. Splits and gives can come from the
 * audio interrupt (a field's set); the queue is filled with interrupts
 * masked. */
typedef void (*ev_ext_t)(unsigned what, unsigned a, unsigned b, unsigned c);
extern const ev_ext_t ev_ext[];

#define EXT_EV_ID 1
#define EXT_EV_SPLIT 2
#define EXT_EV_GIVEN 3
#define EXT_EV_FREED 4
#define EXT_EV_LOST 5
#define EXT_ID_NEW 1                            /* bits 8..15 of EXT_EV_ID */
#define EXT_ID_LOAD 2
#define EXT_ID_SAVE_AS 3
#define EXT_ID_SAVE 4
#define EXT_ID_KEEP 5                           /* a load that kept the records as they were */
#define EXT_ID_BARE 6                           /* a load that came without its records: all at defaults */

#define EVQ 64
static unsigned evq[EVQ][4];
static volatile unsigned evq_in, evq_out;
static volatile unsigned char evq_lost;
static unsigned char freed_map[EXT_HMAX / 8];
static volatile unsigned char freed_any;
static unsigned ev_id, ev_count;                /* the stamp ev_ext last told */
static const unsigned char xs_store[XS_N] = {0, 0, 1, 2, 5, 0};   /* STORE_SOUND, STORE_KIT, STORE_PATTERN */
static const unsigned short xs_hbase[XS_N] = {0, 0, EXT_HSOUND, EXT_HKIT, EXT_HPATTERN, 0};

static int has_ev(void)
{
    return ev_ext[0] != 0;
}

static void ev_push(unsigned what, unsigned a, unsigned b, unsigned c)
{
    unsigned short sr;
    if (!has_ev())
        return;
    sr = irq_mask();
    if (evq_in - evq_out < EVQ) {
        unsigned *e = evq[evq_in % EVQ];
        e[0] = what, e[1] = a, e[2] = b, e[3] = c;
        evq_in++;
    } else
        evq_lost = 1;
    irq_restore(sr);
}

/* an item's record (xs, h) is now new contents: no FREED for it pending */
static void ev_handle(unsigned what, unsigned xs, unsigned from, unsigned h)
{
    unsigned b = xs_hbase[xs] + h;
    if (!has_ev() || !xs_store[xs] || !h || b >= EXT_HMAX)
        return;
    freed_map[b >> 3] &= ~(1 << (b & 7));
    ev_push(what, xs_store[xs], what == EXT_EV_SPLIT ? from : h, what == EXT_EV_SPLIT ? h : 0);
}

/* X.freed (ext.c, with interrupts masked or under core's mutex) */
static void on_freed(struct ext *x, unsigned xs, unsigned h)
{
    unsigned b = xs_hbase[xs] + h;
    unsigned short sr;
    (void)x;
    if (!has_ev() || !xs_store[xs] || !h || b >= EXT_HMAX)
        return;
    sr = irq_mask();
    freed_map[b >> 3] |= 1 << (b & 7);
    freed_any = 1;
    irq_restore(sr);
}

/* after the stamp may have changed (cur_id, cur_count) */
static void ev_stamp(unsigned why)
{
    if (cur_id == ev_id && cur_count == ev_count)
        return;
    ev_push(EXT_EV_ID | why << 8, cur_id, cur_count, ev_id);
    ev_id = cur_id;
    ev_count = cur_count;
}

/* after every project load, the stamp changed or not: a load of the same project
 * can still put its records back to the last save (decided 2026-12-17, for the
 * Expander's saved and working records), so a mod is told what the load did */
static void ev_stamp_load(unsigned why)
{
    ev_push(EXT_EV_ID | why << 8, cur_id, cur_count, ev_id);
    ev_id = cur_id;
    ev_count = cur_count;
}

/* core_ext_tick: the queued events, then the handles freed */
static void ev_deliver(void)
{
    const ev_ext_t *f;
    unsigned e[4], k, h, n, b, lost;
    unsigned short sr;
    if (!has_ev())
        return;
    while (evq_out != evq_in) {
        sr = irq_mask();
        e[0] = evq[evq_out % EVQ][0], e[1] = evq[evq_out % EVQ][1];
        e[2] = evq[evq_out % EVQ][2], e[3] = evq[evq_out % EVQ][3];
        evq_out++;
        irq_restore(sr);
        for (f = ev_ext; *f; f++)
            (*f)(e[0], e[1], e[2], e[3]);
    }
    sr = irq_mask();
    lost = evq_lost;
    evq_lost = 0;
    irq_restore(sr);
    if (lost)
        for (f = ev_ext; *f; f++)
            (*f)(EXT_EV_LOST, 0, 0, 0);
    if (!freed_any)
        return;
    freed_any = 0;
    for (k = XS_SOUND; k <= XS_PATTERN; k++)
        for (h = 1, n = ext_handles(&X, k); h <= n; h++) {
            b = xs_hbase[k] + h;
            if (b >= EXT_HMAX || !(freed_map[b >> 3] >> (b & 7) & 1))
                continue;
            sr = irq_mask();
            freed_map[b >> 3] &= ~(1 << (b & 7));
            irq_restore(sr);
            for (f = ev_ext; *f; f++)
                (*f)(EXT_EV_FREED, xs_store[k], h, 0);
        }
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

/* n sectors in one call: stock's write takes up to 64 KiB as one CMD23 and
 * CMD25 (Ghidra, 2026-12-09) */
static int io_write_n(void *c, unsigned s, unsigned n, const unsigned char *b)
{
    (void)c;
    return DRV_WRITE(s, EXT_SECTOR * n, b) ? -1 : 0;
}

/* n sectors in one call: stock's read takes up to 64 KiB as one CMD18 (auto
 * CMD12) through its bounce buffer, so any buffer at any alignment, and
 * splits a larger count itself (Ghidra, 2026-12-09; KB emmc-map) */
static int io_read_n(void *c, unsigned s, unsigned n, unsigned char *b)
{
    (void)c;
    return n && DRV_READ(s, EXT_SECTOR * n, b) ? -1 : 0;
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

static unsigned io_slot(void *c, unsigned n)
{
    (void)c;
    return n < 128 ? SLOT_SECTOR(n) : 0;
}

static const struct ext_io io = {io_read, io_write, io_mask, io_unmask, 0, io_slot, io_write_n, io_read_n};

/* (0.29) the cold working area of this power-on: beside the state slot
 * stock writes, as work_sector */
static unsigned cold_work(void)
{
    int b = BOOT_STATE;
    return COLD_SLOTS + (b < 0 || b > 1 ? 0 : (b + 1) & 1);
}

static void cold_init(void)
{
    struct cold_layout l;
    cold_ready = (unsigned char)cold_layout_from(&l, core_ext_cold[0], core_ext_cold[1]);
    cold_setup(&C, &l, COLD_FIRST);
}

/* where the working extension goes this power-on: beside the state slot
 * stock writes, the one its boot did not load (A when it loaded none) */
static unsigned work_sector(void)
{
    int b = BOOT_STATE;
    return STATE_SECTOR(b < 0 || b > 1 ? 0 : (b + 1) & 1);
}

static unsigned char *stash;                     /* after the records' RAM: the linker's ext_geometry 'clip' */
static unsigned stash_n;

/* the full-scope retry's: the records the stored project's copies name */
void core_store_stored_handles(unsigned fs, unsigned fk, unsigned fp, void (*f)(int what, unsigned h));

static void keep_one(int what, unsigned h)
{
    static const unsigned char xs[3] = {XS_SOUND, XS_KIT, XS_PATTERN};
    ext_keep(&X, xs[what], h);
}

static void stored_named(struct ext *x)
{
    (void)x;
    core_store_stored_handles(ext_handles(&X, XS_SOUND) ? (unsigned)core_xh_sound : 0,
                              ext_handles(&X, XS_KIT) ? (unsigned)core_xh_kit : 0,
                              ext_handles(&X, XS_PATTERN) ? (unsigned)core_xh_pattern : 0, keep_one);
}

/* (0.28) the layout, in RAM: __xsz1, __xszg, __xszp, __xsz3, __xgen1 and
 * __xgen2 as the linker gave them, which .boot copies here and the Drive
 * Loader may change in ev_boot_drive to its mods' layout. The records stay
 * at __ext_ram: the loader grows them in place, up into the +Drive area,
 * zeroed (core_ext_relayout below) */
unsigned core_ext_layout[CORE_EXT_LAYOUT_WORDS];
static unsigned built_layout[CORE_EXT_LAYOUT_WORDS];

/* (0.37) a mod subscribed to ev_ext (flashed, or +Drive from ev_boot_drive
 * on) keys things of its own on the stamp and the handles, so with one every
 * sound, kit and pattern has a handle, no field declared (ext_geo_handles):
 * a layout with no record is its header sector alone, whose smap is here,
 * as the linker gives such a build's __ext_ram no bytes */
static unsigned char handles_on;                /* setup's has_ev() */
static unsigned char bare_ram[16] __attribute__((aligned(16)));

static void setup(void)
{
    struct ext_geo g;
    const unsigned *w = core_ext_layout;
    unsigned char *ram = __ext_ram;
    ext_geo_from(&g, w[0], w[1], w[2], w[3], w[4], w[5]);
    handles_on = (unsigned char)has_ev();
    if (handles_on) {
        if (!g.sectors)
            ram = bare_ram;
        ext_geo_handles(&g);
    }
    ready = g.sectors != 0 || cold_ready;       /* (0.29) cold fields alone keep the stamp and the hooks too */
    if (ready) {
        ext_setup(&X, ram, &g);
        X.named = stored_named;
        X.freed = on_freed;             /* (0.37) ev_ext */
        /* the clipboard's stash: the linker's 'clip' bytes after the records and smap (store.ext_geometry) */
        stash = ram + ext_ram_bytes(&g);
        stash_n = g.rec[XS_SOUND];
        if (g.rec[XS_KIT] + 12 * g.rec[XS_SOUND] > stash_n)
            stash_n = g.rec[XS_KIT] + 12 * g.rec[XS_SOUND];
        if (g.rec[XS_PATTERN] + EXT_TRACKS * g.rec[XS_TRACK] > stash_n)
            stash_n = g.rec[XS_PATTERN] + EXT_TRACKS * g.rec[XS_TRACK];
        /* the write runs' staging after the clip (store.ext_geometry's 'ram'); none in bare_ram, where
         * the header goes out a sector at a time */
        X.run = ram == bare_ram ? 0 : stash + ((stash_n + 15) & ~15u);
    }
    follow();
}

/* .boot (core_store_boot_init): the layout the linker gave, every record at
 * defaults */
void core_ext_boot_init(void)
{
    unsigned k;
    built_layout[0] = (unsigned)__xsz1;
    built_layout[1] = (unsigned)__xszg;
    built_layout[2] = (unsigned)__xszp;
    built_layout[3] = (unsigned)__xsz3;
    built_layout[4] = (unsigned)__xgen1;
    built_layout[5] = (unsigned)__xgen2;
    for (k = 0; k < CORE_EXT_LAYOUT_WORDS; k++)
        core_ext_layout[k] = built_layout[k];
    core_ext_cold[0] = built_cold[0] = (unsigned)__xcold1;
    core_ext_cold[1] = built_cold[1] = (unsigned)__xcold2;
    cold_init();
    setup();
}

/* core_boot_drive, after ev_boot_drive: the layout again if the Drive Loader
 * changed it (1), or (0.37) only whether a mod subscribes to ev_ext (2), before the boot's load reads the working extension under
 * it. Nothing has read or written the extension since .boot: the boot's
 * load waits for ev_boot_drive, and the tick waits for a live project. A
 * saved extension's header names the layout its records are in, so
 * ext_load moves them into this one (ext.c, remap) */
int core_ext_relayout(void)
{
    unsigned k;
    for (k = 0; k < CORE_EXT_LAYOUT_WORDS; k++)
        if (core_ext_layout[k] != built_layout[k])
            break;
    if (k == CORE_EXT_LAYOUT_WORDS) {
        if (handles_on == has_ev())
            return 0;
        setup();                        /* (0.37) a +Drive mod subscribed to ev_ext: the handles, the */
        return 2;                       /* fields where they were */
    }
    for (k = 0; k < CORE_EXT_LAYOUT_WORDS; k++)
        built_layout[k] = core_ext_layout[k];
    setup();
    return 1;
}

/* (0.29) core_boot_drive, after ev_boot_drive: 1 when a Drive Loader changed
 * core_ext_cold, whose layout then holds. Nothing has read or written a
 * cold area since .boot: the boot's load waits for ev_boot_drive */
int core_ext_cold_relayout(void)
{
    if (core_ext_cold[0] == built_cold[0] && core_ext_cold[1] == built_cold[1])
        return 0;
    built_cold[0] = core_ext_cold[0];
    built_cold[1] = core_ext_cold[1];
    cold_init();
    if (cold_ready && !ready)            /* the stamp and the hooks, with no hot records */
        setup();
    return 1;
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

/* the clipboard's record in slot (0 the copy, 1 undo), or 0 */
static unsigned char *clip_record(int slot)
{
    unsigned char *c = CLIPBOARD;
    return c ? *(unsigned char *volatile *)(c + 4 + 8 * slot) : 0;
}

/* the items a clipboard record holds, with their handle fields and scopes:
 * a sound; a kit and its 12 sounds; a pattern (its handle names its
 * tracks' records too). n of them, at most 13 */
struct clip_item {
    unsigned char *item;
    unsigned field, xs;
};

static int clip_items(unsigned char *rec, struct clip_item *it)
{
    unsigned vt;
    int t, n = 0;
    if (!rec)
        return 0;
    vt = *(volatile unsigned *)rec;
    if (vt == VT_SOUND) {
        it[n].item = rec + 4, it[n].field = (unsigned)core_xh_sound, it[n++].xs = XS_SOUND;
    } else if (vt == VT_KIT) {
        it[n].item = rec + 4, it[n].field = (unsigned)core_xh_kit, it[n++].xs = XS_KIT;
        for (t = 0; t < 12; t++)
            it[n].item = rec + 4 + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t, it[n].field = (unsigned)core_xh_sound,
            it[n++].xs = XS_SOUND;
    } else if (vt == VT_PATTERN)
        it[n].item = rec + 4, it[n].field = (unsigned)core_xh_pattern, it[n++].xs = XS_PATTERN;
    return n;
}

static void scan_rest(void)
{
    int k, s, n;
    struct clip_item it[13];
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
    for (s = 0; s < 2; s++)                     /* the copy and undo records name records too */
        for (k = 0, n = clip_items(clip_record(s), it); k < n; k++)
            if (ext_handles(&X, it[k].xs))
                mark(it[k].xs, it[k].field, it[k].item);
}

/* ---- copies: an item's bytes copied carry its handle ----
 * Stock copies a sound, kit or pattern whole with memcpy: to the clipboard's
 * copy or undo record, back at a paste, or from one live item to another.
 * The handle is then named twice, but the scan learns that only when it
 * next passes; a write before then would land in the record the other copy
 * names too (UNDO bringing back the new value). So core_rows_memcpy calls
 * this after each copy of 88 bytes or more: each live item whose handle's
 * bytes the source or destination covers has its handle marked shared at
 * once (a step record's move, which leaves the handle, marks nothing). Copies longer
 * than a pattern (a project's image at save, which the stored image's keep
 * covers) are left out. */
/* (0.28) whether a copy can carry a live item's handle: not into a stored
 * image (the stored project's part saves, a whole save's image: the stored
 * image's keep covers those), and its source or destination within the live
 * items' span, the patterns' start to the pool's end. rows.s tests the same
 * before it calls here, so the copies elsewhere (about 15,000 a second at
 * idle on a unit) and a save's 114,000 into its image go straight to stock's
 * memcpy: with every copy followed, a save took 7.4 s against 4.0 s and the
 * idle CPU was 8 points higher (T628). */
#define STORED ((unsigned)0x405c8f20)
#define IMAGE_BYTES 0x1f9f32u
#define SPAN_LO ((unsigned)(LIVE_PATTERN0))
#define SPAN_HI ((unsigned)(LIVE_POOL + LIVE_SOUND_SIZE * 128))
unsigned core_follow_img;                       /* st_file_save's image, or 0 (store.c) */

static int core_follow_meets(unsigned dst, unsigned src, unsigned n)
{
    if (dst - STORED < IMAGE_BYTES || (core_follow_img && dst - core_follow_img < IMAGE_BYTES))
        return 0;
    return (src < SPAN_HI && src + n > SPAN_LO) || (dst < SPAN_HI && dst + n > SPAN_LO);
}

static void copied_in(unsigned a, unsigned n, unsigned char *base, unsigned size, unsigned count,
                      unsigned field, unsigned xs, int kit)
{
    unsigned b = (unsigned)base, first, last, i;
    int t;
    if (!field || !ext_handles(&X, xs) || a + n <= b || a >= b + size * count)
        return;
    first = a > b ? (a - b) / size : 0;
    last = (a + n - 1 - b) / size;
    if (last >= count)
        last = count - 1;
    for (i = first; i <= last; i++) {
        unsigned char *it = base + size * i, *s;
        if (core_store_field_in(field, it, a, n))
            ext_mark_shared(&X, xs, core_store_get(field, it, 0));
        if (kit && ext_handles(&X, XS_SOUND))
            for (t = 0; t < 12; t++)
                if (core_store_field_in((unsigned)core_xh_sound, s = it + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t, a, n))
                    ext_mark_shared(&X, XS_SOUND, core_store_get((unsigned)core_xh_sound, s, 0));
    }
}

static void copied_at(unsigned a, unsigned n)
{
    unsigned fk = (unsigned)core_xh_kit, fs = (unsigned)core_xh_sound, fp = (unsigned)core_xh_pattern;
    copied_in(a, n, LIVE_KITS, LIVE_KIT_SIZE, 256, fk, XS_KIT, 1);   /* the kits, then their saved copies */
    copied_in(a, n, LIVE_POOL, LIVE_SOUND_SIZE, 128, fs, XS_SOUND, 0);
    copied_in(a, n, LIVE_PATTERN0, LIVE_PATTERN_SIZE, 1, fp, XS_PATTERN, 0);
    copied_in(a, n, LIVE_PATTERNS, LIVE_PATTERN_SIZE, 128, fp, XS_PATTERN, 0);
}

/* (rows.c's memcpy hook, after the copy) */
void core_ext_copied(unsigned dst, unsigned src, unsigned n)
{
    unsigned short sr;
    if (!core_ext_follow || dst == src || n > LIVE_PATTERN_SIZE || !core_follow_meets(dst, src, n))
        return;
    sr = irq_mask();
    copied_at(src, n);
    copied_at(dst, n);
    irq_restore(sr);
}

/* ---- the clipboard across projects: its copy's records come along ----
 * Stock keeps the copy through LOAD PROJECT and CREATE NEW (undo it empties
 * at each). Before the records are replaced, the copy's items' records are
 * kept here; after the new project's are in, each gets a record of the new
 * project with the same values, and its handle. */
static struct clip_item kept[13];
static unsigned short kept_n, kept_has;          /* items, and which of them had a record */

/* the bytes item k's record holds (and a pattern's 13 tracks'), into or out of p */
static unsigned item_bytes(unsigned xs, unsigned h, unsigned char *p, int in)
{
    unsigned t, n = 0, len, i;
    unsigned char *r;
    for (t = 0; t <= (xs == XS_PATTERN ? EXT_TRACKS : 0); t++) {
        r = t ? ext_track(&X, h, t - 1) : ext_rec(&X, xs, h);
        len = X.g.rec[t ? XS_TRACK : xs];
        if (r)
            for (i = 0; i < len; i++) {
                if (in)
                    r[i] = p[n + i];
                else
                    p[n + i] = r[i];
            }
        if (r && in)
            ext_touch(&X, r, len);
        n += r ? len : 0;
    }
    return n;
}

static unsigned item_size(unsigned xs)
{
    return X.g.rec[xs] + (xs == XS_PATTERN ? EXT_TRACKS * X.g.rec[XS_TRACK] : 0);
}

static void clip_keep(void)
{
    unsigned k, h, at = 0;
    kept_n = clip_items(clip_record(0), kept);
    kept_has = 0;
    for (k = 0; k < kept_n; k++) {
        h = kept[k].field && ext_handles(&X, kept[k].xs) ? core_store_get(kept[k].field, kept[k].item, 0) : 0;
        if (!h || at + item_size(kept[k].xs) > stash_n)
            continue;
        at += item_bytes(kept[k].xs, h, stash + at, 0);
        kept_has |= 1 << k;
    }
}

/* after the scan and settle of the new project's records */
static void clip_rehome(void)
{
    unsigned k, h, at = 0;
    for (k = 0; k < kept_n; k++) {
        if (!kept[k].field)
            continue;
        h = 0;
        if (kept_has >> k & 1) {
            h = ext_alloc(&X, kept[k].xs);
            if (h) {
                item_bytes(kept[k].xs, h, stash + at, 1);
                ev_handle(EXT_EV_GIVEN, kept[k].xs, 0, h);   /* (0.37) */
            }
            at += item_size(kept[k].xs);
        }
        core_store_set(kept[k].field, kept[k].item, 0, h);
    }
    kept_n = 0;
}

/* (store.c's loads) does src, an item being loaded, belong to the clipboard?
 * Then its handle is this project's. */
int core_ext_clip_item(const unsigned char *src)
{
    unsigned char *r;
    int s;
    for (s = 0; s < 2; s++)
        if ((r = clip_record(s)) && src >= r && src < r + 0x14f04)
            return 1;
    return 0;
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
    if (live && !boot_wait)
        clip_keep();
    else
        kept_n = 0;
    cur_id = mint();
    cur_count = 0;
    stamp(cur_id, cur_count);
    ev_stamp(EXT_ID_NEW);
    ext_clear(&X);
    X.home = EXT_NOHOME;
    phase = 0;
    if (!boot_wait) {
        live = 1;
        follow();
        scan_all();
        clip_rehome();
        ext_restage(&X, &io, work_sector(), cur_id, cur_count);   /* drained by the drain task (the tick without it) */
        if (cold_ready)
            core_ext_cold_last = 1 + (cold_new(&C, &io, cold_work(), cur_id, cur_count, mint()) ? EXT_FAILED
                                                                                                 : EXT_DEFAULTS);
    }
    unlock();
}

/* (0.29) the cold side of core_ext_finish, once its stamp is known: the
 * boot's working area beside the state slot stock loaded, else this
 * power-on's, else the slot the hot records name as their home (a guess the
 * slot's stamp confirms); a LOAD PROJECT's slot; a load from elsewhere has
 * no base. A build with cold fields alone takes the base as the home */
static void cold_finish(int boot, int slot, unsigned id, unsigned count)
{
    int r = EXT_DEFAULTS, b = BOOT_STATE;
    unsigned w = cold_work();
    if (boot) {
        if (b == 0 || b == 1)
            r = cold_boot(&C, &io, COLD_SLOTS + (unsigned)b, w, id, count);
        if (r == EXT_DEFAULTS)
            r = cold_boot(&C, &io, w, w, id, count);
        if (r == EXT_DEFAULTS)
            r = cold_load(&C, &io, w, X.home < COLD_SLOTS ? X.home : COLD_NOBASE, id, count, mint());
    } else
        r = cold_load(&C, &io, w, slot >= 0 && slot < COLD_SLOTS ? (unsigned)slot : COLD_NOBASE, id, count, mint());
    if (!X.g.sectors)
        X.home = C.base < COLD_SLOTS ? C.base : EXT_NOHOME;
    core_ext_cold_last = (unsigned)r + 1;
    core_ext_cold_bad = C.bad;
}

/* core_ext_finish's load, under the lock, for a project the guard leaves
 * alone: its records from where its stamp says, else at defaults */
static void ext_start(int boot, int slot)
{
    unsigned id, count, why;
    int r, b;
    id = core_store_get((unsigned)core_x_id, 0, 0);
    count = core_store_get((unsigned)core_x_count, 0, 0);
    if (!boot && slot < 0 && live && id && id == cur_id && count == cur_count) {
        log_replay(1);                   /* the same project's records: kept */
        ev_stamp_load(EXT_ID_KEEP);
        return;
    }
    if (live)
        clip_keep();
    else
        kept_n = 0;
    if (!id) {
        id = mint();
        count = 0;
        stamp(id, count);
        ext_clear(&X);
        X.home = EXT_NOHOME;
        r = EXT_DEFAULTS;
        why = EXT_ID_NEW;
    } else if (boot) {
        why = EXT_ID_KEEP;
        b = BOOT_STATE;
        r = EXT_DEFAULTS;
        if (b == 0 || b == 1)
            r = ext_load(&X, &io, STATE_SECTOR(b), id, count);
        if (r == EXT_DEFAULTS)           /* the other mirror: the same stamp, maybe older records of its own */
            r = ext_load(&X, &io, work_sector(), id, count);
    } else if (slot >= 0 && slot < 128) {
        why = EXT_ID_LOAD;
        r = ext_load(&X, &io, SLOT_SECTOR(slot), id, count);
    } else {
        why = EXT_ID_BARE;
        ext_clear(&X);
        X.home = EXT_NOHOME;
        r = EXT_DEFAULTS;
    }
    if (cold_ready)
        cold_finish(boot, slot, id, count);
    cur_id = id;
    cur_count = count;
    /* what the load did to the records (0.37): a new stamp, the boot's working
     * copy kept, a slot's records as saved there, or none at all */
    ev_stamp_load(why == EXT_ID_NEW ? why : r != EXT_LOADED ? EXT_ID_BARE : why);
    core_ext_last = r + 1;
    core_ext_bad = X.bad;
    core_ext_hf[0] = (unsigned)core_xh_sound, core_ext_hn[0] = ext_handles(&X, XS_SOUND);
    core_ext_hf[1] = (unsigned)core_xh_kit, core_ext_hn[1] = ext_handles(&X, XS_KIT);
    core_ext_hf[2] = (unsigned)core_xh_pattern, core_ext_hn[2] = ext_handles(&X, XS_PATTERN);
    scan_all();
    core_ext_junk = X.junk;
    ext_settle(&X);
    clip_rehome();
    live = 1;
    follow();
    log_replay(1);                       /* fields the load wrote (ev_store_adopt) */
    if (r != EXT_FAILED)
        ext_restage(&X, &io, work_sector(), id, count);   /* drained by the drain task, header last */
}

/* After any project load (proj_finish, before ev_project; the stored
 * project already holds the loaded image's stamp): boot, the boot's load
 * (the working extension beside the state slot stock loaded, else the other
 * one); slot, a LOAD PROJECT's slot (0..127, its extension), else -1: a load
 * from another source (a recall of the stored project, SysEx, Overbridge,
 * a file), which keeps the records when the stamp is the one they are under
 * and has none otherwise. A project with no stamp (saved before 0.28, or
 * with no extension fields) gets a new ID now. A device failure leaves
 * every record at defaults and writes no extension. */
void core_ext_finish(int boot, int slot)
{
    if (!ready)
        return;
    if (core_store_guarded()) {          /* (0.24) a layout this build can't read: no extension */
        lock();
        ext_clear(&X);
        C.live = 0;                      /* (0.29) no cold reads or writes either */
        cur_id = cur_count = 0;
        ev_stamp_load(EXT_ID_BARE);
        live = 0;
        follow();
        log_replay(0);
        unlock();
        return;
    }
    lock();
    ext_start(boot, slot);
    unlock();
}

/* The guard lifted (core_store_guard(0), after stored_clear): a project the
 * guard's load left with no extension starts it as that load would have
 * unguarded (boot and slot as it had them), so its fields take writes
 * again. One the guard was put on later (live) keeps its records. UI task. */
void core_ext_unguard(int boot, int slot)
{
    if (!ready || core_store_guarded())
        return;
    lock();
    if (!live)
        ext_start(boot, slot);
    unlock();
}

/* A whole save of the live project (st_proj_save, after ev_project_save's
 * pre handlers, before stock serializes): records no item names back to
 * defaults, the slot's extension under the next count (to the home slot only
 * the sectors changed since its last copy, which stays whole until stock
 * writes the new stamp: ext_save), the working copy over it, and the
 * project's stamp last, so stock writes it with the project. A save into a
 * slot other than the records' home (SAVE PROJECT AS, the first save of a
 * new, pasted or unmatched project) gives the project a new ID, count 1,
 * so two slots share a stamp only while they hold the same pasted copy
 * (decided 2026-12-08). */
void core_ext_save(int slot)
{
    unsigned id, n, was;
    if (!ready || !live || slot < 0 || slot >= 128 || core_store_guarded())
        return;
    lock();
    scan_all();
    ext_cleanup(&X);
    was = X.home;
    if ((unsigned)slot == was)
        id = cur_id, n = cur_count + 1;
    else
        id = mint(), n = 1;
    X.home = (unsigned)slot;
    if (!((unsigned)slot == was ? ext_save(&X, &io, SLOT_SECTOR(slot), cur_id, cur_count, id, n)
                                : ext_write_all(&X, &io, SLOT_SECTOR(slot), id, n)) &&
        !ext_rebase(&X, &io, work_sector(), id, n)) {
        if (cold_ready) {                /* (0.29) a failed cold save leaves that slot no cold data */
            unsigned t0 = DTCN0;
            cold_save(&C, &io, (unsigned)slot, id, n, mint());
            core_ext_cold_ms = (DTCN0 - t0) / TICKS_MS;
            core_ext_cold_copied = C.copied;
        }
        cur_id = id;
        cur_count = n;
        stamp(id, n);
        ev_stamp((unsigned)slot == was ? EXT_ID_SAVE : EXT_ID_SAVE_AS);
    } else
        X.home = was;
    unlock();
}

/* The drain task: on each wake, every changed sector to the working
 * extension, a run under the mutex at a time; a failed write ends the pass
 * (its sectors stay dirty, and the next tick wakes it again). */
static void drain_task(void)
{
    int r;
    for (;;) {
        EVENT_WAIT(drain_ev);
        do {
            lock();
            r = ready && live ? ext_drain(&X, &io, work_sector()) : 0;
            unlock();
            if (r == 1)
                core_ext_drained++;
        } while (r == 1);
    }
}

/* ev_boot_done (ui.c, main's task, the scheduler running): the drain task */
void core_ext_start(void)
{
    if (!ready || drain_on)
        return;
    TASK_CREATE(drain_tcb, drain_task, DRAIN_PRIO, drain_stack, sizeof drain_stack);
    TASK_START(drain_tcb);
    drain_on = 1;
}

/* ev_tick (UI task): a step of the scan of the live items; the drain task
 * woken while a changed sector waits (without it, one written here) */
#define KITS_A_TICK 16

void core_ext_tick(void *ctrl)
{
    (void)ctrl;
    unsigned short sr;
    if (ready)
        ev_deliver();                    /* (0.37) the events since the last tick */
    if (!ready || !live)
        return;
    sr = irq_mask();                     /* a job holds it: this tick does nothing, the UI keeps running */
    if (mutex[0] && mutex[0] != CURRENT_TASK) {
        irq_restore(sr);
        return;
    }
    lock();
    irq_restore(sr);
    core_stepx_tick();                   /* (0.39) the step fields' map, after a load: under the lock, as the scan */
    /* (0.39) a cycle only while a handle may have changed since the last one
     * began (X.scan_due: a record given, a copy, a clear): with none, the
     * last scan still holds. It only makes the shared marks exact again and
     * counts junk; a save scans everything itself first */
    if (phase || X.scan_due) {
        if (phase == 0)
            ext_scan_begin(&X);
        if (phase < 128 / KITS_A_TICK)
            scan_kits(phase * KITS_A_TICK, (phase + 1) * KITS_A_TICK);
        else {
            scan_rest();
            scan_end();
        }
        phase = phase < 128 / KITS_A_TICK ? phase + 1 : 0;
    }
    if (!drain_on)
        ext_tick(&X, &io, work_sector());
    else if (ext_due(&X))
        EVENT_SET(drain_ev);
    core_ext_busy = ext_due(&X);
    core_ext_dropped = X.dropped + log_dropped + core_store_stage_dropped;
    core_ext_junk = X.junk;
    unlock();
}

/* ---- track copy and paste: a track's record has no handle of its own ----
 * 0x400c2f68(track) copies a track (its 0x395 bytes and its locks) into the
 * clipboard's TrackCopy, 0x400c47c0(track, undo) pastes it back over a
 * track: neither carries the track's record, which is the pattern's. Core
 * keeps the copied track's record bytes at the copy and writes them into
 * the target track's record at the paste (a record of its own first if its
 * pattern shares one). The track object: its pattern object at word 11, its
 * index at word 16; each object's data at its vtable's +0x28. A page paste
 * carries only steps, so nothing. UNDO PASTE does not bring the record back. */
static unsigned char track_kept[EXT_PAY];
static unsigned char track_has;

static unsigned char *track_pattern(void *track, int *t)
{
    unsigned *o = track, *p = (unsigned *)o[11];
    if (!p)
        return 0;
    *t = (int)o[16];
    return ((unsigned char *(*)(void *)) * (unsigned *)(p[0] + 0x28))(p);
}

static unsigned char *record(unsigned scope, unsigned char *item, int index, int make);

int core_track_copy_body(void *track);
int core_track_paste_body(void *track, int undo);

int core_track_copy(void *track)
{
    int r = core_track_copy_body(track), t;
    unsigned char *p, *rec;
    unsigned i, n;
    unsigned short sr;
    if (!(r & 255) || !ready || !live || !X.g.rec[XS_TRACK])
        return r;
    p = track_pattern(track, &t);
    sr = irq_mask();
    rec = p && (unsigned)t < EXT_TRACKS ? record(SC_XTRACK, p, t, 0) : 0;
    n = X.g.rec[XS_TRACK];
    for (i = 0; i < n; i++)
        track_kept[i] = rec ? rec[i] : 0;
    track_has = 1;
    irq_restore(sr);
    return r;
}

int core_track_paste(void *track, int undo)
{
    int r = core_track_paste_body(track, undo), t, any = 0;
    unsigned char *p, *rec;
    unsigned i, n;
    unsigned short sr;
    if (!(r & 255) || !ready || !live || !track_has)
        return r;
    p = track_pattern(track, &t);
    if (!p || (unsigned)t >= EXT_TRACKS)
        return r;
    n = X.g.rec[XS_TRACK];
    for (i = 0; i < n; i++)
        any |= track_kept[i];
    sr = irq_mask();
    rec = record(SC_XTRACK, p, t, any);
    if (rec) {
        core_stepx_mark(rec);            /* (0.39) before the data, then the truth */
        for (i = 0; i < n; i++)
            rec[i] = track_kept[i];
        ext_touch(&X, rec, n);
        core_stepx_check(rec);
    }
    irq_restore(sr);
    return r;
}

/* ---- PASTE PROJECT (moments.c's core_slot_paste) ----
 * The copied image goes over slot to. Its extension comes along from the
 * copied slot's when that one's header carries the image's stamp (the
 * image is the slot's saved project); otherwise slot to is left with none
 * (its records load at defaults). From a file, none. Job task. */
unsigned core_store_image_word(const unsigned char *img, unsigned field);    /* store.c */

void core_ext_paste(int from, int to, int file)
{
    unsigned char *rec = clip_record(0);
    unsigned id = 0, count = 0;
    if (!ready || (unsigned)to >= 128)
        return;
    if (!file && (unsigned)from < 128 && rec && *(volatile unsigned *)rec == VT_PROJECT) {
        id = core_store_image_word(rec + 4, (unsigned)core_x_id);
        count = core_store_image_word(rec + 4, (unsigned)core_x_count);
    }
    lock();
    if (live && X.mbase == SLOT_SECTOR(to))  /* over the slot the working copy reads: take what it holds first */
        ext_detach(&X, &io, work_sector(), cur_id, cur_count);
    ext_copy(&X, &io, SLOT_SECTOR((unsigned)from < 128 ? from : 0), SLOT_SECTOR(to), id, count);
    if (cold_ready)                      /* (0.29) the cold area alike, the live project's base kept readable */
        cold_paste(&C, &io, (unsigned)from < 128 ? (unsigned)from : COLD_NOBASE, (unsigned)to, id, count);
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
    if (h > ext_handles(&X, xs))         /* past this build's records (an older 0.28 build's handle): none */
        h = 0;
    if (make && (!h || ext_shared(&X, xs, h))) {
        n = h ? ext_clone(&X, xs, h) : ext_alloc(&X, xs);
        if (!n)
            return 0;                    /* none left: the write is dropped (X.dropped) */
        core_store_set(hf, item, 0, n);
        if (xs == XS_PATTERN)
            core_stepx_handle(n);        /* (0.39) its tracks' step data, copied or at defaults */
        ev_handle(h ? EXT_EV_SPLIT : EXT_EV_GIVEN, xs, h, n);   /* (0.37) */
        h = n;
    }
    if (!h)
        return 0;
    return scope == SC_XTRACK ? ext_track(&X, h, index) : ext_rec(&X, xs, h);
}

/* (0.37) item's handle in scope (STORE_SOUND, STORE_KIT, STORE_PATTERN), 0
 * for none; with make, the item first gets a record of its own as a
 * field's set does (a copy of a shared one, or one at defaults, told by
 * ev_ext), so a mod can key something of its own on the handle. 0 also
 * when the scope has none left. Any task, the audio interrupt too. */
unsigned core_ext_handle(unsigned scope, void *item, int make)
{
    unsigned sc, xs, hf, h = 0;
    unsigned short sr;
    switch (scope) {
    case 1:
        sc = SC_XSOUND, xs = XS_SOUND, hf = (unsigned)core_xh_sound;
        break;
    case 2:
        sc = SC_XKIT, xs = XS_KIT, hf = (unsigned)core_xh_kit;
        break;
    case 5:
        sc = SC_XPATTERN, xs = XS_PATTERN, hf = (unsigned)core_xh_pattern;
        break;
    default:
        return 0;
    }
    if (!item || !hf)
        return 0;
    sr = irq_mask();
    if (ready && live) {
        if (make)
            record(sc, item, 0, 1);
        h = core_store_get(hf, item, 0);
        if (h > ext_handles(&X, xs))
            h = 0;
    }
    irq_restore(sr);
    return h;
}

/* (0.42) for smooth.c, in the audio interrupt: the record of a sound's (a
 * kit's) handle h, or 0 for none, whose fields' bits are then all 0; 1 while
 * a project loads, when a field is asked by core_store_get (the log, below) */
const unsigned char *core_ext_record(int kit, unsigned h)
{
    if (loading)
        return (const unsigned char *)1;
    return ready && live ? ext_rec(&X, kit ? XS_KIT : XS_SOUND, h) : 0;
}

/* (0.39) the track records by index (0..core_ext_track_count() - 1), for
 * the step fields' map (stepxio.c): a record's index, -1 for none */
unsigned core_ext_track_count(void)
{
    return ready && live && X.g.rec[XS_TRACK] ? X.g.count[XS_TRACK] : 0;
}

int core_ext_track_index(const unsigned char *rec)
{
    const unsigned char *b = ext_rec(&X, XS_TRACK, 1);
    unsigned i, n = core_ext_track_count();
    if (!rec || !b || !n || rec < b)
        return -1;
    i = (unsigned)(rec - b) / X.g.rec[XS_TRACK];
    return i < n ? (int)i : -1;
}

const unsigned char *core_ext_track_at(unsigned i)
{
    return i < core_ext_track_count() ? ext_rec(&X, XS_TRACK, i + 1) : 0;
}

/* (0.39) pattern handle h's track records: their index from */
int core_ext_track_first(unsigned h)
{
    return h && h <= ext_handles(&X, XS_PATTERN) ? core_ext_track_index(ext_track(&X, h, 0)) : -1;
}

/* per-step fields (stepxio.c): track t's record of the live pattern object
 * item, made the item's own with make (as a field's set does); and its
 * bytes changed. Interrupts masked. */
unsigned char *core_ext_track_rec(unsigned char *item, int t, int make)
{
    return record(SC_XTRACK, item, t, make);
}

/* the live project's records are in RAM, with track parts: none during a
 * project load (its records are not in yet) or without an extension */
int core_ext_track_ready(void)
{
    return ready && live && !loading && X.g.rec[XS_TRACK] && !core_store_guarded();
}

/* per-step fields: the live pattern object item has no records of its own
 * or shared (no handle, or one past this build's), so its steps' entries are
 * all 0; 1 too when the track records are not in */
int core_ext_pattern_none(unsigned char *item)
{
    unsigned h;
    if (!core_ext_track_ready() || !(unsigned)core_xh_pattern)
        return 1;
    h = core_store_get((unsigned)core_xh_pattern, item, 0);
    return !h || h > ext_handles(&X, XS_PATTERN);
}

/* a live pattern object copied whole: its handle is named twice now, so
 * the next write makes a record of its own (before a scan would see it) */
void core_ext_pattern_named(unsigned char *item)
{
    unsigned h;
    if (!ready || !live || !(unsigned)core_xh_pattern)
        return;
    h = core_store_get((unsigned)core_xh_pattern, item, 0);
    ext_mark_shared(&X, XS_PATTERN, h);
}

void core_ext_track_touch(const unsigned char *rec, unsigned len)
{
    if (ready && live && rec)
        ext_touch(&X, rec, len);
}

/* field: its descriptor (store.py's: scope 28..31, width 22..27, offset 0..15) */
/* ---- during a project load (S5) ----
 * From st_proj_load's start to core_ext_finish the records in RAM are the
 * previous project's, and the loaded items' handles name the next one's:
 * a field written then (ev_store_adopt moving a field out of an item's
 * spare bits into its record) is kept in this log, and core_ext_finish
 * writes it once the loaded project's records are in, after the moved
 * fields store.c staged (one entry an item, whatever the fields). A read
 * then gets the value logged for it, else the staged conversion's, else
 * the default. A full log drops the write and counts it in
 * core_ext_dropped. */
#define LOG_N 4096                       /* the handlers' writes and the project's moves; the moves into the
                                            extension wait in store.c's stage, one entry an item */
static unsigned log_field[LOG_N], log_value[LOG_N];
static void *log_item[LOG_N];
static unsigned char log_index[LOG_N];
static unsigned short log_elem[LOG_N];   /* an array's element; 0 for a field */

#define PAGE_BITS (8 * EXT_PAY)          /* an array's elements run inside a payload, each from its first bit */

/* a field's extension scope and first bit: from its descriptor, or for one
 * in core_ext_fields (scope SC_TABLE: bits 0..15 its index; entries read by
 * index only, the +Drive's after the flashed) from its entry: a wide field,
 * or element elem of an array (0 for anything else; past its count none) */
static unsigned where(unsigned field, unsigned elem, unsigned *o)
{
    const unsigned *e;
    unsigned w = field >> 22 & 63, per;
    if (field >> 28 != SC_TABLE) {
        *o = field & 0xffff;
        return elem ? 0 : field >> 28;
    }
    e = core_ext_fields + 3 * (field & 0xffff);
    switch (e[0] >> 24 & 15) {
    case 0:                              /* a wide field */
        *o = e[1];
        return elem ? 0 : e[0] >> 28;
    case 1:                              /* an array: element elem */
        if (elem >= e[2] || !w)
            return 0;
        per = PAGE_BITS / w;
        *o = e[1] + elem / per * PAGE_BITS + elem % per * w;
        return e[0] >> 28;
    }
    return 0;
}

static void put_field(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    unsigned o, w = field >> 22 & 63;
    unsigned char *r = record(where(field, elem, &o), item, index, !!value);   /* a zero into no record: nothing to keep */
    int step;
    if (!r)
        return;
    step = field >> 28 == SC_TABLE && core_ext_fields[3 * (field & 0xffff)] & EXT_STEP_FLAG;
    if (step && value)
        core_stepx_mark(r);              /* (0.39) the gate opens before the data is there */
    ext_put(r, o, w, value);
    ext_touch(&X, r + (o >> 3), ((o & 7) + w + 7) >> 3);
    if (step && !value)
        core_stepx_check(r);             /* (0.39) maybe the record's last step data */
}

/* st_proj_load, before stock's load (any task; the boot's too) */
int core_ext_loading(void)
{
    return loading;
}

void core_sample_unsync(void);          /* (0.30) slots.c */

void core_ext_load_begin(void)
{
    unsigned short sr;
    core_sample_unsync();                /* (0.30) no slot checked until the loaded project's sync */
    if (!ready)
        return;
    sr = irq_mask();
    log_n = 0;
    loading = 1;
    follow();
    irq_restore(sr);
}

/* core_ext_finish, under the lock: the log into the loaded project's records */
static void log_replay(int keep)
{
    unsigned i;
    unsigned short sr;
    loading = 0;                         /* the load job is done: nothing logs now */
    follow();
    core_store_stage_replay(keep);       /* the conversions first, so a handler's write wins */
    for (i = 0; keep && i < log_n; i++) {
        sr = irq_mask();
        put_field(log_field[i], log_item[i], log_index[i], log_elem[i], log_value[i]);
        irq_restore(sr);
    }
    log_n = 0;
}

/* the log's entry for a field of an item, or -1 (interrupts masked). Only
 * the run of entries at its end for this item is searched: a load adopts
 * one item at a time, so its fields' entries follow each other */
static int log_find(unsigned field, void *item, int index, unsigned elem)
{
    unsigned i;
    for (i = log_n; i-- && log_item[i] == item; )
        if (log_field[i] == field && log_index[i] == (unsigned)index && log_elem[i] == elem)
            return (int)i;
    return -1;
}

/* field (element elem of an array, 0 otherwise) of item, interrupts masked */
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem)
{
    unsigned char *r;
    unsigned i, o;
    if (loading) {
        if ((i = (unsigned)log_find(field, item, index, elem)) != (unsigned)-1)
            return log_value[i];
        return !elem && core_store_stage_get(field, item, index, &i) ? i : 0;
    }
    r = record(where(field, elem, &o), item, index, 0);
    return r ? ext_get(r, o, field >> 22 & 63) : 0;
}

void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    int k;
    if (loading) {
        if ((k = log_find(field, item, index, elem)) >= 0)
            log_value[k] = value;        /* the field's last write */
        else if (!value)
            ;                            /* a default into no entry: nothing to keep */
        else if (log_n < LOG_N && elem <= 0xffff) {
            log_field[log_n] = field;
            log_item[log_n] = item;
            log_index[log_n] = (unsigned char)index;
            log_elem[log_n] = (unsigned short)elem;
            log_value[log_n++] = value;
        } else
            log_dropped++;
        return;
    }
    put_field(field, item, index, elem, value);
}

unsigned core_ext_get(unsigned field, void *item, int index)
{
    return core_ext_get_at(field, item, index, 0);
}

/* a byte blob ("bytes", kind 2): n of its bytes from byte at, into buf
 * (write 0) or from it (write 1), a 64-byte run at a time with the audio
 * interrupt kept out. -> the bytes copied: none past the blob, during a
 * project load or without a record (a read gives zeros then, its default);
 * fewer when a load begins part way */
#define BLOB_RUN 64

static void copy_bytes(unsigned char *d, const unsigned char *s, unsigned n)
{
    while (n--)
        *d++ = *s++;
}

/* (0.29) a cold blob (kind 3: project or global scope, its first bit on a
 * byte, its bytes): n bytes from byte at, out of the card or into it, under
 * core's mutex (a load or save in another task is waited for). -> the bytes
 * copied: none past the blob, during a project load or with no live
 * project; fewer when the card fails part way */
static int cold_blob(const unsigned *e, int index, unsigned char *buf, unsigned at, unsigned n, int write)
{
    unsigned sc = e[0] >> 28, off;
    int r = 0;
    if (!cold_ready || (sc != SC_XPROJECT && sc != SC_XGLOBAL) || e[1] & 7 || at >= e[2] || n > e[2] - at ||
        loading)
        return 0;
    lock();
    off = cold_where(&C, sc == SC_XPROJECT ? CS_PROJECT : CS_GLOBAL, (unsigned)index, (e[1] >> 3) + at, n);
    if (live && C.live && !loading && off != ~0u)
        r = write ? cold_write(&C, &io, off, buf, n) : cold_read(&C, &io, off, buf, n);
    core_ext_cold_bad = C.bad;
    unlock();
    return r;
}

/* (0.29) a test's cleanup: cold area a (0..127 the slots', 128 and 129
 * beside the working states) zeroed. From a task, not during a load: 0
 * done, -1 not done. The live project's area cleared keeps no cold data
 * until the next load */
int core_ext_cold_clear(unsigned a)
{
    int r = -1;
    if (loading || a >= COLD_AREAS)
        return -1;
    lock();
    if (!loading)
        r = cold_clear(&C, &io, a);
    unlock();
    return r;
}

int core_ext_blob(unsigned field, void *item, int index, unsigned char *buf, unsigned at, unsigned n, int write)
{
    const unsigned *e;
    unsigned char *r, *p;
    unsigned i, k;
    unsigned short sr;
    if (field >> 28 != SC_TABLE || !n)
        return 0;
    e = core_ext_fields + 3 * (field & 0xffff);
    if ((e[0] >> 24 & 15) == 3)
        return cold_blob(e, index, buf, at, n, write);
    if ((e[0] >> 24 & 15) != 2 || at >= e[2] || n > e[2] - at)
        return 0;
    for (i = 0; i < n; i += k) {
        k = n - i < BLOB_RUN ? n - i : BLOB_RUN;
        sr = irq_mask();
        /* the record again each run: a copy between runs may have shared it */
        r = loading ? 0 : record(e[0] >> 28, item, index, write);
        if (!r) {
            irq_restore(sr);
            if (loading || write)
                return (int)i;
            for (; i < n; i++)           /* no record: the blob reads its default */
                buf[i] = 0;
            return (int)n;
        }
        p = r + (e[1] >> 3) + at + i;
        if (write) {
            copy_bytes(p, buf + i, k);
            ext_touch(&X, p, k);
        } else
            copy_bytes(buf + i, p, k);
        irq_restore(sr);
    }
    return (int)n;
}

void core_ext_set(unsigned field, void *item, int index, unsigned value)
{
    core_ext_set_at(field, item, index, 0, value);
}

/* ---- (0.30) a sound's record for the +Drive library (libkeep.c) ---- */

/* the bytes of sound's record into out (zeros for none), at most max; ->
 * the record's size, 0 with no sound records or during a project load */
unsigned core_ext_sound_get(void *sound, unsigned char *out, unsigned max)
{
    unsigned char *r;
    unsigned n, i;
    unsigned short sr;
    if (!ready || !live || loading || !sound || !(n = X.g.rec[XS_SOUND]))
        return 0;
    sr = irq_mask();
    r = record(SC_XSOUND, sound, 0, 0);
    for (i = 0; i < n && i < max; i++)
        out[i] = r ? r[i] : 0;
    irq_restore(sr);
    return n;
}

/* sound (a live sound that names no record of this project: a library sound
 * just loaded) gets a record of its own holding in's n bytes (the rest
 * zeros); none is made for all zeros. -> 1 when it has one */
int core_ext_sound_give(void *sound, const unsigned char *in, unsigned n)
{
    unsigned char *r;
    unsigned h, i, size, any = 0;
    unsigned short sr;
    if (!ready || !live || loading || !sound || !(size = X.g.rec[XS_SOUND]) || !(unsigned)core_xh_sound)
        return 0;
    for (i = 0; i < n && i < size; i++)
        any |= in[i];
    sr = irq_mask();
    core_store_set((unsigned)core_xh_sound, sound, 0, 0);
    if (!any) {
        irq_restore(sr);
        return 0;
    }
    h = ext_alloc(&X, XS_SOUND);
    if (h) {
        core_store_set((unsigned)core_xh_sound, sound, 0, h);
        ev_handle(EXT_EV_GIVEN, XS_SOUND, 0, h);   /* (0.37) */
        r = ext_rec(&X, XS_SOUND, h);
        for (i = 0; i < size; i++)
            r[i] = i < n ? in[i] : 0;
        ext_touch(&X, r, size);
    }
    irq_restore(sr);
    return h != 0;
}
