/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.14: the project's extension on the A4 (docs/ADAPTING.md,
 * "Extension storage"): core-ar2 0.28's ext.c (built here with 6 tracks a
 * pattern and an 11-bit sound handle, mod.json's cflags) given its RAM, the
 * eMMC and the live project's items. core-ar2's extio.c with the A4's
 * addresses; OS 1.56 (KB analog-four-mkii/ext-store-sites.md).
 *
 * Where on the card (byte addresses; stock's code never reaches them, KB
 * emmc-map): the extension of project slot n (0..127) at 20000000 + n x 2 MiB,
 * and the working project's beside each of stock's two working-state slots,
 * 0f600000 by A (0f400000) and 0fa00000 by B (0f800000). Stock's boot reads
 * the state slot whose COKI mark is valid (A first) and keeps which in
 * 0x40219fb0 for the whole power-on; the power-fail save and the OS
 * upgrade's keep write the other one, which the next boot reads. So the
 * boot reads the working extension beside the slot stock read (with the
 * home slot's copy under what it leaves out), writes the sectors it holds
 * beside the other one, and from then on core's drain task writes the
 * changed sectors there (0.14, core-ar2 0.28's: the UI tick only scans and
 * wakes it). The range 00600000..0f400000, free on the Rytm,
 * is drive-loader-a4mk2's store here; nothing below 20000000 is used.
 *
 * The stamp: the project's core_x_id (random, never 0) and core_x_count (its
 * saves), inline in the project's tagged store, so stock saves and loads it
 * with the project. An extension is read back only under the stamp the
 * loaded project carries; any other is every record at defaults.
 *
 * The block driver: the raw read 0x400721a6 and write 0x40072376 (sector,
 * bytes, buffer; 0 done) and trim 0x400720be (sector, count) each take the
 * card mutex 0x428a7590 themselves (non-recursive) and wait on the card's
 * interrupt, so they run from a task or from main() before the scheduler,
 * never with that mutex held. The MmcFs wrapper 0x40073c28 refuses sectors
 * at or past 20000000, so core calls the raw ones. Each takes up to 64 KiB
 * in one transfer and splits a larger count itself: the write as CMD23
 * (reliable write) and CMD25 from its bounce buffer 0x4d427280, the read as
 * CMD18 into it, then copied out (Ghidra 2026-12-10, as the Rytm's). Core's
 * own mutex keeps the UI tick, the drain task and the jobs (load, save,
 * CREATE NEW, paste) from working on the extension at once; the audio
 * interrupt only sets fields, with interrupts masked.
 *
 * The drain task (0.14, core-ar2 0.28's; Ghidra 2026-12-10): the A4's
 * kernel is the Rytm's at other addresses. Create 0x4000197c (tcb, entry,
 * prio, stack base, size; TCB 0x54 bytes, ready slots 0x4287c564 + 4 prio,
 * the running task at 0x4287c5a4), start 0x400019c8 (interrupts masked, no
 * switch), event wait 0x40001ace (one waiter, clears the latch), event set
 * 0x40001c10 (task or interrupt; kept once with no waiter). Stock's job
 * worker is prio 2 (TCB 0x41342cb0, stack 0x4000), the UI prio 6 and main()
 * the only prio-1 task. Core's task runs at prio 1: it waits on an event
 * the UI tick sets while ext_due says there is work, then writes every
 * changed sector a run (EXT_RUN sectors) at a time, taking the mutex for
 * each run only. A boot that never reaches ev_boot_done has no task, and
 * the tick writes a run itself. */
#include "ext.h"
#include "cold.h"                      /* (0.15) cold blobs */

extern unsigned char __ext_ram[];
extern char __xsz1[], __xszg[], __xszp[], __xsz3[], __xgen1[], __xgen2[];
extern char __xcold1[], __xcold2[];             /* (0.15) the cold layout (cold.c's cold_layout_from) */
#define CORE_EXT_LAYOUT_WORDS 6                  /* (0.14) core_ext_layout's: the six above */
extern const unsigned core_ext_fields[];        /* (wide fields, arrays, blobs) by index: scope and kind, first bit, count */
extern char core_xh_sound[], core_xh_kit[], core_xh_pattern[], core_x_id[], core_x_count[];

unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);
int core_store_guarded(void);
int core_store_field_in(unsigned field, void *item, unsigned a, unsigned n);

#define DRV_READ ((int (*)(unsigned, unsigned, void *))0x400721a6)
#define DRV_WRITE ((int (*)(unsigned, unsigned, const void *))0x40072376)
#define DRV_TRIM ((int (*)(unsigned, unsigned))0x400720be)
#define MUTEX_LOCK ((void (*)(void *))0x40001c54)
#define MUTEX_UNLOCK ((void (*)(void *))0x40001d86)
#define TRY_LOCK ((int (*)(void *))0x40001d34)     /* 1 taken, 0 held by another */
#define BOOT_STATE (*(volatile int *)0x40219fb0)    /* the state slot the boot read: 0 A, 1 B, < 0 none */
#define DTCN0 (*(volatile unsigned *)0xfc07000c)    /* DMA timer 0's count */
#define TICKS_MS 132000u                        /* (0.14) DMA timer 0 a millisecond: the 132 MHz bus clock (usbdetach.c) */
#define TASK_CREATE ((void (*)(void *, void (*)(void), int, void *, unsigned))0x4000197c) /* tcb, entry, prio, stack base, size */
#define TASK_START ((void (*)(void *))0x400019c8)   /* ready; no switch until the next tick */
#define EVENT_WAIT ((void (*)(void *))0x40001ace)   /* {flag, waiter}: one waiter, blocks forever, clears the flag */
#define EVENT_SET ((void (*)(void *))0x40001c10)    /* any task or interrupt; a set with no waiter is kept once */
#define DRAIN_PRIO 1
#define DRAIN_STACK 0x4000                      /* the job worker's, which calls the same driver */

#define SLOT_SECTOR(n) (0x100000u + 0x1000u * (n))  /* 20000000 + n x 2 MiB */
#define STATE_SECTOR(i) (0x7b000u + 0x2000u * (i))  /* 0f600000, 0fa00000 */
/* (0.15) cold blobs: 130 areas of COLD_AREA sectors
 * from 30000000, the 128 slots' and then one beside each working-state slot,
 * above the 128 slots' extensions (20000000..30000000); the last ends at
 * 351c2000, inside the smallest card the A4's part table lists (3a4000
 * sectors, KB analog-four-mkii/emmc-map "Card size") */
#define COLD_FIRST 0x180000u

/* the live project (0x40653c4c; KB ext-store-sites "Live items", read from
 * the project load 0x40011054) */
#define LIVE_PROJECT ((unsigned char *)0x40653c4c)
#define LIVE_KITS (LIVE_PROJECT + 0xb95cea)     /* the 128 kits as edited, then as saved */
#define LIVE_KITS_SAVED 0x4b000
#define LIVE_KIT_SIZE 0x960
#define LIVE_KIT_SOUNDS 0x1c                    /* a kit's 4 sounds */
#define KIT_SOUNDS 4
#define LIVE_SOUND_SIZE 0x152
#define LIVE_POOL (LIVE_PROJECT + 0xc4bd4e)     /* the 128 pool sounds */
#define LIVE_PATTERN0 (LIVE_PROJECT + 0x10)     /* the working pattern, then the 128 */
#define LIVE_PATTERNS (LIVE_PROJECT + 0x16fea)
#define LIVE_PATTERN_SIZE 0x16fda

/* the clipboard (KB item-buffer-lifetimes): slot 0 the copy at +0x04, slot
 * 1 undo at +0x0c, each a shared pointer to a record whose word 0 is its
 * kind's vtable and whose item bytes follow from +4 as the live item's */
#define CLIPBOARD (*(unsigned char *volatile *)0x418717d8)
#define VT_SOUND 0x4018d00cu
#define VT_KIT 0x401a0cc4u
#define VT_PATTERN 0x401a1e30u
#define CLIP_RECORD_MAX 0x16fe0                 /* the largest of them, a PatternCopy */

#define SC_XSOUND 7                             /* store.py's SCOPE_NUM */
#define SC_XKIT 8
#define SC_XGLOBAL 9
#define SC_XTRACK 10
#define SC_XPATTERN 11
#define SC_XPROJECT 12
#define SC_TABLE 13                             /* bits 0..15 index core_ext_fields */

static struct ext X;
static struct cold C;
static unsigned char cold_ready;                /* (0.15) the layout keeps cold fields */
unsigned core_ext_cold[2];                      /* (0.15) __xcold1, __xcold2 from .boot; a Drive Loader may
                                                   raise them in ev_boot_drive (core_ext_cold_relayout) */
static unsigned built_cold[2];
unsigned core_ext_cold_bad;                     /* (0.15, stats) cold sectors that failed their footer */
unsigned core_ext_cold_last;                    /* (0.15, stats) 1 + the last load's cold result, as core_ext_last */
unsigned core_ext_cold_copied;                  /* (0.15, stats) data sectors the last cold save wrote */
unsigned core_ext_cold_ms;                      /* (0.15, stats) how long it took, in ms (to 32 s) */
static unsigned mutex[3];                       /* {owner, wait head, wait tail} */
static unsigned char ready;                     /* set up, with an extension */
static unsigned char live;                      /* the RAM holds the live project's records */
unsigned char core_ext_follow;                  /* ready, live and no load: rows.c calls core_ext_copied */
static unsigned cur_id, cur_count;              /* the stamp those records are under */
static unsigned phase;                          /* the UI tick's scan: the step it is at */
static unsigned drain_tcb[0x54 / 4] __attribute__((aligned(4)));           /* the drain task's TCB (0x54 bytes, zeroed: the switch loads its registers) */
static unsigned drain_stack[DRAIN_STACK / 4] __attribute__((aligned(4)));
static unsigned drain_ev[2] __attribute__((aligned(4)));                    /* the event the UI tick sets */
static unsigned char drain_on;                  /* the task runs: the tick no longer writes */
unsigned core_ext_drained;                      /* card writes the drain task made (stats) */
unsigned core_ext_busy;                         /* (0.14) 1 while changed sectors wait for the working copy (stats) */
volatile unsigned core_ext_wrote;                        /* (0.14, stats) data sectors the last slot save wrote */
volatile unsigned core_ext_save_ms;                      /* (0.14, stats) how long its extension part took, in ms (to 32 s) */
unsigned core_ext_dropped;                      /* writes a full scope dropped (stats) */
unsigned core_ext_junk;                         /* items the last scan saw naming no record (stats) */
unsigned core_ext_bad;                          /* sectors the last load found bad (stats) */
unsigned core_ext_hf[3], core_ext_hn[3];       /* (stats) the handle fields of a sound, kit, pattern, and the
                                                   records each scope has: an item's handle past its n is junk */
unsigned core_ext_last;                         /* 1 + the last load's ext_load result (EXT_LOADED, EXT_DEFAULTS:
                                                   no extension or another stamp, EXT_FAILED); 0 none yet */
static unsigned log_n, loading, log_dropped;   /* a project load's write log (below) */
static void log_replay(int keep);
void core_store_stage_replay(int keep);                       /* store.c: a load's staged conversions */
int core_store_stage_get(unsigned field, void *item, int index, unsigned *raw);
extern unsigned core_store_stage_dropped;

/* core_ext_follow from ready, live and loading, after each changes */
static void follow(void)
{
    core_ext_follow = ready && live && !loading;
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

/* (0.14) n sectors in one call: up to 64 KiB as one CMD23 and CMD25 */
static int io_write_n(void *c, unsigned s, unsigned n, const unsigned char *b)
{
    (void)c;
    return DRV_WRITE(s, EXT_SECTOR * n, b) ? -1 : 0;
}

/* (0.14) n sectors in one call: up to 64 KiB as one CMD18 through the
 * driver's bounce buffer, so any buffer at any alignment */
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

/* (0.15) the cold working area of this power-on: beside the state slot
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
 * stock writes, the one its boot did not read (A when it read none). Stock's
 * own write index (0x40219fac) is set only at UI start, after the boot's
 * load, so it is worked out the way stock does (0x40106f82) */
static unsigned work_sector(void)
{
    int b = BOOT_STATE;
    return STATE_SECTOR(b < 0 || b > 1 ? 0 : (b + 1) & 1);
}

static unsigned char *stash;                     /* after the records' RAM: the linker's ext_geometry 'clip' */
static unsigned stash_n;
static unsigned char *track_kept, *track_undo;   /* after the stash: the linker's 'track_keep', a track record each */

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

/* (0.14, core-ar2 0.28's) the layout, in RAM: __xsz1, __xszg, __xszp, __xsz3,
 * __xgen1 and __xgen2 as the linker gave them, which .boot copies here and
 * the Drive Loader may change in ev_boot_drive to its mods' layout. The
 * records stay at __ext_ram: the loader grows them in place, up into the
 * +Drive area, zeroed (core_ext_relayout below) */
unsigned core_ext_layout[CORE_EXT_LAYOUT_WORDS];
static unsigned built_layout[CORE_EXT_LAYOUT_WORDS];

static void setup(void)
{
    struct ext_geo g;
    const unsigned *w = core_ext_layout;
    ext_geo_from(&g, w[0], w[1], w[2], w[3], w[4], w[5]);
    ready = g.sectors != 0 || cold_ready;       /* (0.15) cold fields alone keep the stamp and the hooks too */
    if (ready) {
        ext_setup(&X, __ext_ram, &g);
        X.named = stored_named;
        /* the clipboard's stash: the linker's 'clip' bytes after the records and smap (store.ext_geometry) */
        stash = __ext_ram + ext_ram_bytes(&g);
        stash_n = g.rec[XS_SOUND];
        if (g.rec[XS_KIT] + KIT_SOUNDS * g.rec[XS_SOUND] > stash_n)
            stash_n = g.rec[XS_KIT] + KIT_SOUNDS * g.rec[XS_SOUND];
        if (g.rec[XS_PATTERN] + EXT_TRACKS * g.rec[XS_TRACK] > stash_n)
            stash_n = g.rec[XS_PATTERN] + EXT_TRACKS * g.rec[XS_TRACK];
        /* the track copy's and its undo's record bytes: store.ext_geometry's 'track_keep' after the stash */
        track_kept = stash + (stash_n + 15 & ~15u);
        track_undo = track_kept + (g.rec[XS_TRACK] + 15 & ~15u);
        /* (0.14) the write runs' staging after them (store.ext_geometry's 'ram') */
        X.run = track_undo + (g.rec[XS_TRACK] + 15 & ~15u);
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

/* (0.15) core_boot_drive, after ev_boot_drive: 1 when a Drive Loader changed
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

/* (0.14) core_boot_drive, after ev_boot_drive: the layout again if the Drive
 * Loader changed it (1), before the boot's project load reads the working
 * extension under it. Nothing has read or written the extension since
 * .boot: on the A4 the boot's load is the call right after core_boot_drive
 * (store.s, core_boot_drive_site), and the tick waits for a live project. A
 * saved extension's header names the layout its records are in, so the
 * load moves them into this one (ext.c, remap) */
int core_ext_relayout(void)
{
    unsigned k;
    for (k = 0; k < CORE_EXT_LAYOUT_WORDS; k++)
        if (core_ext_layout[k] != built_layout[k])
            break;
    if (k == CORE_EXT_LAYOUT_WORDS)
        return 0;
    for (k = 0; k < CORE_EXT_LAYOUT_WORDS; k++)
        built_layout[k] = core_ext_layout[k];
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
                for (t = 0; t < KIT_SOUNDS; t++)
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
 * a sound; a kit and its 4 sounds; a pattern (its handle names its tracks'
 * records too). n of them, at most 5 */
#define CLIP_ITEMS (1 + KIT_SOUNDS)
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
        for (t = 0; t < KIT_SOUNDS; t++)
            it[n].item = rec + 4 + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t, it[n].field = (unsigned)core_xh_sound,
            it[n++].xs = XS_SOUND;
    } else if (vt == VT_PATTERN)
        it[n].item = rec + 4, it[n].field = (unsigned)core_xh_pattern, it[n++].xs = XS_PATTERN;
    return n;
}

static void scan_rest(void)
{
    int k, s, n;
    struct clip_item it[CLIP_ITEMS];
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
 * this after each copy of a step record (0xe4 bytes) or more: each live
 * item whose handle's bytes the source or destination covers has its handle
 * marked shared at once (a step record's move, which leaves the handle,
 * marks nothing). Copies longer than a pattern (a project's image at save)
 * are left out. That stock's item copies on the A4 all go through memcpy
 * (0x40077fa0) is core-ar2's finding on the Rytm, not traced here. */
/* (0.14, core-ar2 0.28's) whether a copy can carry a live item's handle:
 * not into a stored image (the stored project's part saves, a whole save's
 * image: the stored image's keep covers those), and its source or
 * destination within the live items' span, the patterns' start to the
 * pool's end. The Rytm's copies elsewhere (about 15,000 a second at idle)
 * and a save's into its image cost it 3.4 s a save and 8 points of idle CPU
 * when every one was followed (T628). */
#define STORED ((unsigned)0x4045c974)           /* store.c's S */
#define IMAGE_BYTES 0x1f72d6u                   /* store.c's IMAGE_SIZE */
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
            for (t = 0; t < KIT_SOUNDS; t++)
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
 * Stock keeps the copy through LOAD PROJECT, CREATE NEW and a recall (undo
 * it empties at each). Before the records are replaced, the copy's items'
 * records are kept here; after the new project's are in, each gets a record
 * of the new project with the same values, and its handle. A ProjectCopy
 * needs none: its handles name its own slot's extension. */
static struct clip_item kept[CLIP_ITEMS];
static unsigned short kept_n, kept_has;          /* items, and which of them had a record */

/* the bytes item k's record holds (and a pattern's tracks'), into or out of p */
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
        if (!kept[k].field || !ext_handles(&X, kept[k].xs))
            continue;
        h = 0;
        if (kept_has >> k & 1) {
            h = ext_alloc(&X, kept[k].xs);
            if (h)
                item_bytes(kept[k].xs, h, stash + at, 1);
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
        if ((r = clip_record(s)) && src >= r && src < r + CLIP_RECORD_MAX)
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
 * written whole beside the state slot. */
void core_ext_new(void)
{
    if (!ready)
        return;
    lock();
    if (live)
        clip_keep();
    else
        kept_n = 0;
    cur_id = mint();
    cur_count = 0;
    stamp(cur_id, cur_count);
    ext_clear(&X);
    X.home = EXT_NOHOME;
    phase = 0;
    live = 1;
    follow();
    scan_all();
    clip_rehome();
    ext_restage(&X, &io, work_sector(), cur_id, cur_count);   /* drained by the drain task (the tick without it) */
    if (cold_ready)                      /* (0.15) the cold working area begun empty */
        core_ext_cold_last = 1 + (cold_new(&C, &io, cold_work(), cur_id, cur_count, mint()) ? EXT_FAILED
                                                                                         : EXT_DEFAULTS);
    unlock();
}

/* (0.15) the cold side of core_ext_finish, once its stamp is known: the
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
    unsigned id, count;
    int r, b;
    id = core_store_get((unsigned)core_x_id, 0, 0);
    count = core_store_get((unsigned)core_x_count, 0, 0);
    if (!boot && slot < 0 && live && id && id == cur_id && count == cur_count) {
        log_replay(1);                   /* the same project's records: kept */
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
        X.home = EXT_NOHOME;
        r = EXT_DEFAULTS;
    }
    if (cold_ready)
        cold_finish(boot, slot, id, count);
    cur_id = id;
    cur_count = count;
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
    log_replay(1);                       /* fields the load wrote (ev_store_adopt), after its conversions */
    if (r != EXT_FAILED)
        ext_restage(&X, &io, work_sector(), id, count);   /* drained by the drain task, header last */
}

/* After a project load that worked (st_proj_load, before ev_project; the
 * stored project already holds the loaded image's stamp): boot, the boot's
 * load (the working extension beside the state slot stock read, else the
 * other one); slot, a LOAD PROJECT's slot (0..127, its extension), else -1:
 * a load from another source (a recall, which leaves no active slot, a
 * file), which keeps the records when the stamp is the one they are under
 * and has none otherwise. A project with no stamp (saved before 0.14, or
 * with no extension fields) gets a new ID now. A device failure leaves
 * every record at defaults and writes no extension. */
void core_ext_finish(int boot, int slot)
{
    if (!ready)
        return;
    if (core_store_guarded()) {          /* (0.12) a layout this build can't read: no extension */
        lock();
        ext_clear(&X);
        C.live = 0;                      /* (0.15) no cold reads or writes either */
        cur_id = cur_count = 0;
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

/* A project load that failed (st_proj_load's result byte 0): stock checked
 * the image's header before it wrote anything, so the live project and its
 * records are as they were; what the load logged or staged is dropped. */
void core_ext_load_failed(void)
{
    if (!ready)
        return;
    lock();
    log_replay(0);
    unlock();
}

/* A whole save of the live project (st_proj_save, after ev_project_save's
 * pre handlers, before stock serializes): records no item names back to
 * defaults, the slot's extension under the next count (to the home
 * slot only the sectors changed since its last copy, which stays whole
 * until stock writes the new stamp: ext_save), the working copy over it,
 * and the project's stamp last, so stock writes it with the project. A save into a
 * slot other than the records' home (SAVE PROJECT AS, the first save of a
 * new, recalled or unmatched project) gives the project a new ID, count 1,
 * as on the Rytm (decided 2026-12-08). */
void core_ext_save(int slot)
{
    unsigned id, n, was, t0, ct = 0;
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
    t0 = DTCN0;
    if (!((unsigned)slot == was ? ext_save(&X, &io, SLOT_SECTOR(slot), cur_id, cur_count, id, n)
                                : ext_write_all(&X, &io, SLOT_SECTOR(slot), id, n)) &&
        !ext_rebase(&X, &io, work_sector(), id, n)) {
        if (cold_ready) {                /* (0.15) a failed cold save leaves that slot no cold data */
            ct = DTCN0;
            cold_save(&C, &io, (unsigned)slot, id, n, mint());
            ct = DTCN0 - ct;             /* kept out of core_ext_save_ms */
            core_ext_cold_ms = ct / TICKS_MS;
            core_ext_cold_copied = C.copied;
        }
        cur_id = id;
        cur_count = n;
        stamp(id, n);
    } else
        X.home = was;
    core_ext_wrote = X.wrote;
    core_ext_save_ms = (DTCN0 - t0 - ct) / TICKS_MS;
    unlock();
}

/* (0.14) The drain task: on each wake, every changed sector to the working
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

/* (0.14) ev_boot_done (ui.c, the scheduler running): the drain task */
void core_ext_start(void)
{
    if (!ready || drain_on)
        return;
    TASK_CREATE(drain_tcb, drain_task, DRAIN_PRIO, drain_stack, sizeof drain_stack);
    TASK_START(drain_tcb);
    drain_on = 1;
}

/* ev_tick (UI task): a step of the scan of the live items; the drain task
 * woken while a changed sector waits (without it, one written here). A job
 * holding the mutex: this tick does nothing, and the UI keeps running. */
#define KITS_A_TICK 16

void core_ext_tick(void *ctrl)
{
    (void)ctrl;
    if (!ready || !live || !TRY_LOCK(mutex))
        return;
    if (phase == 0)
        ext_scan_begin(&X);
    if (phase < 128 / KITS_A_TICK)
        scan_kits(phase * KITS_A_TICK, (phase + 1) * KITS_A_TICK);
    else {
        scan_rest();
        scan_end();
    }
    phase = phase < 128 / KITS_A_TICK ? phase + 1 : 0;
    if (!drain_on)
        ext_tick(&X, &io, work_sector());
    else if (ext_due(&X))
        EVENT_SET(drain_ev);
    core_ext_busy = ext_due(&X);
    core_ext_dropped = X.dropped + log_dropped + core_store_stage_dropped;
    core_ext_junk = X.junk;
    unlock();
}

/* ---- FORMAT +DRIVE (core_drive_format, 0x40074af6, after stock trimmed
 * the project slots): every slot's extension goes with its project, one trim
 * of 20000000..30000000. The working extension stays, as the working
 * project does. Holding the store's mutex, which comes before the card's. */
void core_ext_format(void)
{
    if (!ready)
        return;
    lock();
    if (live && X.mbase)                 /* (0.14) the working copy reads its home slot: take what it holds first */
        ext_detach(&X, &io, work_sector(), cur_id, cur_count);
    DRV_TRIM(SLOT_SECTOR(0), SLOT_SECTOR(128) - SLOT_SECTOR(0));
    if (cold_ready) {                    /* (0.15) and the slots' cold areas (the working ones stay), the live */
        cold_detach(&C, &io);            /* project's base sectors moved into its working area first */
        DRV_TRIM(COLD_FIRST, COLD_SLOTS * COLD_AREA);
    }
    unlock();
}

static unsigned char *record(unsigned scope, unsigned char *item, int index, int make);

/* ---- track copy and paste: a track's record has no handle of its own ----
 * The sequencer view's FUNC+REC and FUNC+STOP in grid record (0x40027e14
 * and 0x40027e94, ui.s's CLIP stubs) copy the active track of the working
 * pattern into the clipboard's TrackCopy (0x400b7cd6) and paste it back over
 * the active track (0x400b9470), or, while the clipboard's undo holds a
 * track's, undo the last paste (0x400b8656), which empties the undo. Neither
 * carries the track's record, which is the pattern's. ui.c calls these with
 * the active track's live bytes (the track object's virtual +0x28): core
 * keeps the copied track's record bytes at the copy and writes them into the
 * active track's record at a paste (a record of its own first if its
 * pattern shares one), keeping what that record held for an undo. A paste
 * is told from an undo by the clipboard's undo record: a paste leaves a new
 * one, an undo none. */
#define LIVE_TRACK 0x3b1                        /* a live track's bytes, 6 at the live pattern's start */
static unsigned char track_has;
static signed char undo_t = -1;
static unsigned char *undo_was, *undo_rec;      /* the undo record before the key; the one our paste left */

static int track_of(const unsigned char *live)
{
    unsigned o = (unsigned)(live - LIVE_PATTERN0);
    return live >= LIVE_PATTERN0 && o % LIVE_TRACK == 0 && o / LIVE_TRACK < EXT_TRACKS ? (int)(o / LIVE_TRACK) : -1;
}

/* the track's record bytes into p (zeros for none) */
static void track_read(int t, unsigned char *p)
{
    unsigned char *rec = record(SC_XTRACK, LIVE_PATTERN0, t, 0);
    unsigned i;
    for (i = 0; i < X.g.rec[XS_TRACK]; i++)
        p[i] = rec ? rec[i] : 0;
}

/* p into the track's record (none made for zeros) */
static void track_write(int t, const unsigned char *p)
{
    unsigned char *rec;
    unsigned i, n = X.g.rec[XS_TRACK];
    int any = 0;
    for (i = 0; i < n; i++)
        any |= p[i];
    rec = record(SC_XTRACK, LIVE_PATTERN0, t, any);
    if (rec) {
        for (i = 0; i < n; i++)
            rec[i] = p[i];
        ext_touch(&X, rec, n);
    }
}

void core_ext_track_copy(const unsigned char *live)
{
    int t = track_of(live);
    unsigned short sr;
    if (!ready || !live || t < 0 || !X.g.rec[XS_TRACK])
        return;
    sr = irq_mask();
    track_read(t, track_kept);
    track_has = 1;
    irq_restore(sr);
}

/* before the paste key's routine: which undo record the clipboard holds */
void core_ext_track_pre(void)
{
    undo_was = clip_record(1);
}

void core_ext_track_paste(const unsigned char *live)
{
    int t = track_of(live);
    unsigned char *now = clip_record(1);
    unsigned short sr;
    if (!ready || !live || t < 0 || !X.g.rec[XS_TRACK])
        return;
    sr = irq_mask();
    if (now && now != undo_was && track_has) {          /* pasted */
        track_read(t, track_undo);
        undo_t = (signed char)t;
        undo_rec = now;
        track_write(t, track_kept);
    } else if (undo_was && undo_was == undo_rec && !now && undo_t == t) {   /* that paste undone */
        track_write(t, track_undo);
        undo_t = -1;
        undo_rec = 0;
    }
    irq_restore(sr);
}

/* ---- PASTE PROJECT (store.c's core_paste_write, at the paste's slot write
 * 0x40020c34) ----
 * The copied image is in slot to's cache, not yet written. Its extension
 * comes along from slot from's when that one's header carries the image's
 * stamp. Then the image and the extension take a new ID, count 1, with slot
 * to as home (decided 2026-12-08), so no two slots share a stamp. Otherwise
 * slot to is left with no extension (its records load at defaults): a copy
 * of the working project (from -1) too, as on the Rytm, since the working
 * extension may have changed since the copy. Job task. The
 * PROJECT list's clear (0x40020442) is not hooked: the cleared slot's
 * extension stays, and no project's stamp matches it. */
void core_ext_paste(int from, int to, unsigned id, unsigned count, unsigned *nid)
{
    unsigned base = 0, s;
    *nid = 0;
    if (!ready || (unsigned)to >= 128)
        return;
    lock();
    if (live && X.mbase == SLOT_SECTOR(to))  /* (0.14) over the slot the working copy reads: take what it holds first */
        ext_detach(&X, &io, work_sector(), cur_id, cur_count);
    /* (0.15) the cold area's own paste does the same for its base (cold.c, cold_paste_as) */
    if ((unsigned)from < 128)
        base = SLOT_SECTOR(from);
    else
        id = 0;                          /* the working project's copy, or unknown: no extension */
    if (!id) {
        ext_copy(&X, &io, SLOT_SECTOR(to), SLOT_SECTOR(to), 0, 0);   /* reads it, invalidates it */
        if (cold_ready)                  /* (0.15) nor cold data: to's area loses its header */
            cold_paste(&C, &io, COLD_NOBASE, (unsigned)to, 0, 0);
        unlock();
        return;
    }
    s = mint();
    if (!ext_copy(&X, &io, base, SLOT_SECTOR(to), id, count) &&
        ext_restamp(&X, &io, SLOT_SECTOR(to), id, count, s, 1, (unsigned)to) == 1)
        *nid = s;
    /* (0.15) the cold area alike, under the same new stamp (the live
     * project's base kept readable); cold data alone gives the image it too */
    if (cold_ready && cold_paste_as(&C, &io, (unsigned)from, (unsigned)to, id, count, s, 1) == 1)
        *nid = s;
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
    if (h > ext_handles(&X, xs))         /* past this build's records (an older build's handle): none */
        h = 0;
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

/* ---- during a project load ----
 * From st_proj_load's start to core_ext_finish the records in RAM are the
 * previous project's, and the loaded items' handles name the next one's:
 * a field written then (ev_store_adopt moving a field out of an item's
 * spare bits into its record) is kept in this log, and core_ext_finish
 * writes it once the loaded project's records are in, after the moved
 * fields store.c staged (one entry an item, whatever the fields). A read
 * then gets the value logged for it, else the staged conversion's, else
 * the default. A full log drops the write and counts it in
 * core_ext_dropped. */
#define LOG_N 4096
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
    if (!r)
        return;
    ext_put(r, o, w, value);
    ext_touch(&X, r + (o >> 3), ((o & 7) + w + 7) >> 3);
}

/* st_proj_load, before stock's load (any task; the boot's too) */
int core_ext_loading(void)
{
    return loading;
}

void core_ext_load_begin(void)
{
    unsigned short sr;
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

void core_ext_set(unsigned field, void *item, int index, unsigned value)
{
    core_ext_set_at(field, item, index, 0, value);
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

/* (0.15) a cold blob (kind 3: project or global scope, its first bit on a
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

/* (0.15) a test's cleanup: cold area a (0..127 the slots', 128 and 129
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

/* ---- (0.14) a sound's record for the +Drive library (libkeep.c) ---- */

/* the bytes of sound's record into out (zeros for none), at most max; ->
 * the record's size, 0 with no sound records or during a project load */
unsigned core_ext_sound_get(void *sound, unsigned char *out, unsigned max)
{
    unsigned char *r;
    unsigned n, i;
    unsigned short sr;
    if (!ready || loading || !sound || !(n = X.g.rec[XS_SOUND]))
        return 0;
    sr = irq_mask();
    r = record(SC_XSOUND, sound, 0, 0);
    for (i = 0; i < n && i < max; i++)
        out[i] = r ? r[i] : 0;
    irq_restore(sr);
    return n;
}

/* sound (a sound that names no record of this project: a library sound
 * just loaded) gets a record of its own holding in's n bytes (the rest
 * zeros); none is made for all zeros. -> 1 when it has one */
int core_ext_sound_give(void *sound, const unsigned char *in, unsigned n)
{
    unsigned char *r;
    unsigned h, i, size, any = 0;
    unsigned short sr;
    if (!ready || loading || !sound || !(size = X.g.rec[XS_SOUND]) || !(unsigned)core_xh_sound)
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
        r = ext_rec(&X, XS_SOUND, h);
        for (i = 0; i < size; i++)
            r[i] = i < n ? in[i] : 0;
        ext_touch(&X, r, size);
    }
    irq_restore(sr);
    return h != 0;
}
