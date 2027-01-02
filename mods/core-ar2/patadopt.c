/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.38: patterns through ev_store_adopt (store.c, proj_finish), and
 * the two calls a pattern's handler uses (analog-rytm-mk2/store.h): a
 * track's stock p-locks moved from one parameter to another, and the sound
 * the pattern's kit gives a track. Every address is OS 1.74's (pattern-adopt
 * trace, 2026-12-20).
 *
 * The project load (0x4000cd2e) loads the working pattern and the 128
 * patterns before the kits and the pool, so a pattern is handed over only
 * once the whole project is in: proj_finish calls the handlers for each of
 * the 129 when the loaded image's layout ID is not one this build reads.
 *
 * A live pattern keeps its stock p-locks in its live lock store, at +0x2e91
 * (rows.c, LIVE_LOCKS): per track 0x162a bytes, 64 step records of 88
 * bytes (42 lock words, one per stock store code 0..41, big-endian, bit 15
 * set for none, then the step's count at +0x54), then the track's 42 fine
 * bytes at +0x1600 + code (lockroom.c). A store code is the sound index
 * (0..41) it locks: the parameter records give codes 9..16 to the eight
 * SYN knobs of every machine (the records' table, 0x40006ea8). The stored
 * rows are rebuilt from the store (0x40009216, rows.c's core_rebuild), so a
 * move in the store is a move in the rows; it changes no count, so the
 * rows' room (71) is as before.
 *
 * A pattern carries no layout ID of its own, and the image's may be
 * unreadable: a project no core with storage has saved has whatever was
 * in its store bytes, and at the boot's load those are the stored
 * project's in memory, which nothing cleared (0.5.3's state read
 * 0xa72c2d8a, emulator gate 2026-12-20). So a pattern is handed over with
 * the layout ID its kit carried at that kit's last load (st_kit_load),
 * decided 2026-12-20.
 *
 * The pattern's kit: its settings' data (the live pattern +85683, the
 * object 0x400ab34a gives) holds it at +4, a signed byte, -1 for none
 * (0x400aaef8). The pattern objects sit at odd addresses: bytes only. */

#include <stdint.h>
#include "../core/pointers.h"

#define LIVE_PROJECT ((unsigned char *)0x407c89cb)
#define LIVE_PATTERN0 (LIVE_PROJECT + 24)       /* the working pattern, then the 128 */
#define LIVE_PATTERN_SIZE 85760
#define LIVE_KITS (LIVE_PROJECT + 0xa8cf18)
#define LIVE_KIT_SIZE 2531
#define LIVE_KITS_SAVED 0x4f180                 /* then the kits as saved */
#define LIVE_KIT_SOUNDS 42
#define LIVE_SOUND_SIZE 152
#define LIVE_LOCKS 0x2e91
#define LIVE_SETTINGS 85683
#define SETTINGS_KIT 4
#define TRACKS 13
#define STEPS 64
#define CODES 42
#define TRACK_LOCKS 0x162a
#define STEP_LOCKS 0x58
#define FINE_BYTES 0x1600

#ifndef CORE_HOST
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
#define LIVE_BASE LIVE_PATTERN0
#else                                           /* tests/core_ar2_patadopt_host.c */
static unsigned short irq_mask(void) { return 0; }
static void irq_restore(unsigned short sr) { (void)sr; }
extern unsigned char *core_host_patterns, *core_host_kits;
#define LIVE_BASE core_host_patterns
#undef LIVE_KITS
#define LIVE_KITS core_host_kits
#endif

/* the pattern a handler is being handed (store.c sets it around the
 * handlers' calls), and whether a call moved anything in it */
static unsigned char *adopting;
static int moved;

/* live pattern n of the store (0 the working pattern, 1..128), or 0 */
unsigned char *core_patadopt_live(int n)
{
    return (unsigned)n < 129 ? LIVE_BASE + LIVE_PATTERN_SIZE * (unsigned)n : 0;
}

void core_patadopt_begin(unsigned char *live)
{
    adopting = live;
    moved = 0;
}

/* 1 when a handler's call moved a lock in the pattern just handed over */
int core_patadopt_end(void)
{
    adopting = 0;
    return moved;
}

/* the layout ID each kit carried at its last load, and whether it has had one */
static unsigned kit_id[128];
static unsigned char kit_seen[128];

/* st_kit_load: the kit at live (one of the 128, as edited or as saved) was
 * loaded from an item of layout id (0 for none) */
void core_patadopt_kit_loaded(const unsigned char *live, unsigned id)
{
    unsigned o;
    if (live < LIVE_KITS)
        return;
    o = (unsigned)(live - LIVE_KITS);
    if (o >= LIVE_KITS_SAVED)
        o -= LIVE_KITS_SAVED;
    if (o % LIVE_KIT_SIZE || o / LIVE_KIT_SIZE >= 128)
        return;
    kit_id[o / LIVE_KIT_SIZE] = id;
    kit_seen[o / LIVE_KIT_SIZE] = 1;
}

/* the layout ID a live pattern is handed over with: its kit's, else dflt
 * (no kit, or one not loaded since the boot) */
unsigned core_patadopt_id(const unsigned char *pattern, unsigned dflt)
{
    int kit = (signed char)((const volatile unsigned char *)pattern)[LIVE_SETTINGS + SETTINGS_KIT];
    return (unsigned)kit < 128 && kit_seen[kit] ? kit_id[kit] : dflt;
}

/* the sound the pattern's kit gives track (0..11), the live sound as edited,
 * as core_store_get takes it; 0 for a pattern with no kit, the FX track or a
 * bad argument. Any task. */
void *core_pattern_sound(void *pattern, int track) PTR_IN_BOTH(core_pattern_sound);
void *core_pattern_sound(void *pattern, int track)
{
    const volatile unsigned char *p = pattern;
    int kit;
    if (!p || (unsigned)track >= 12)
        return 0;
    kit = (signed char)p[LIVE_SETTINGS + SETTINGS_KIT];
    if ((unsigned)kit >= 128)
        return 0;
    return LIVE_KITS + LIVE_KIT_SIZE * (unsigned)kit + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * (unsigned)track;
}

/* Inside an ev_store_adopt handler's call for a pattern: the stock p-locks of
 * track (0..12) of that pattern move, each lock of code c (every step's, and
 * the track's fine byte for c) to code map[c]. map is 42 bytes, a
 * permutation of 0..41. 1 when a lock moved, 0 when none did, -1 for a bad
 * argument (not the pattern being handed over, not inside the call, a track
 * past 12, a map that is not a permutation). */
int core_pattern_locks_map(void *pattern, int track, const unsigned char *map)
{
    volatile unsigned char *L, *r;
    unsigned char seen[CODES], w[2 * CODES], fine[CODES];
    unsigned short sr;
    int c, s, any = 0;
    if (!pattern || pattern != adopting || (unsigned)track >= TRACKS || !map)
        return -1;
    for (c = 0; c < CODES; c++)
        seen[c] = 0;
    for (c = 0; c < CODES; c++) {
        if (map[c] >= CODES || seen[map[c]])
            return -1;
        seen[map[c]] = 1;
    }
    L = (volatile unsigned char *)pattern + LIVE_LOCKS + TRACK_LOCKS * (unsigned)track;
    for (s = 0; s < STEPS; s++) {
        r = L + STEP_LOCKS * (unsigned)s;
        sr = irq_mask();
        for (c = 0; c < 2 * CODES; c++)
            w[c] = r[c];
        for (c = 0; c < CODES; c++) {
            r[2 * map[c]] = w[2 * c];
            r[2 * map[c] + 1] = w[2 * c + 1];
            if (map[c] != c && !(w[2 * c] & 0x80))
                any = 1;
        }
        irq_restore(sr);
    }
    r = L + FINE_BYTES;
    sr = irq_mask();
    for (c = 0; c < CODES; c++)
        fine[c] = r[c];
    for (c = 0; c < CODES; c++)
        r[map[c]] = fine[c];
    irq_restore(sr);
    if (any)
        moved = 1;
    return any;
}
