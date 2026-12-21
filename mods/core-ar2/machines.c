/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.5: machines mods add, in the hidden slots 34..43 (OS 1.74);
 * from 0.13 in 34..52, the TEST machines' slots 44..52 included, with
 * per-voice trig and velocity getters (core_voice_trigged, _velocity).
 *
 * The machine table is three arrays of the main OS's data, each indexed by
 * the machine's number m (0..52):
 *
 *   0x401bf254 + 8m   long name, short name (pointers)
 *   0x401bf42c + 2m   home track (signed byte), voice mask (bit v: voice v)
 *   0x402906dc + 4m   the engine the audio interrupt calls
 *
 * and each machine owns its parameter records (0x401bfbc8 + 0x34 id)
 * whose owner (+0x00) is m, at sound indices 9..16 (+0x04). Stock hides
 * machines 34..52 with mask 0 and nothing else. Before the OS reads any of
 * this (core_boot_init, from core.s's .boot), core writes each core_machines entry into
 * it (analog-rytm-mk2/machines.h). The OS then builds the knobs' runtime
 * copies, the machine list and the MIDI maps from them as it does for its
 * own machines. elekloader refuses two entries for one slot (the profile's
 * slot_claims), so the first entry for a slot is the only one.
 *
 * An entry whose engine is 0 keeps the slot's stock engine (no trampoline: the
 * trig getters are not latched for it), and one whose name or label is 0 keeps
 * the slot's stock name or label, so a mod can unhide a stock hidden machine as
 * a claim the linker checks (machines.h).
 *
 * (0.13) The engine table gets core's trampoline for the slot, which latches
 * the voice's trig and velocity for core_voice_trigged and
 * core_voice_velocity (and its note end for core_voice_released) and calls
 * the mod's engine. In the audio interrupt
 * the trig intake runs before the per-voice engine calls, so the latch
 * holds this block's trig.
 */
#include <stdint.h>
#include "analog-rytm-mk2/machines.h"

#define NAMES ((const char **)0x401bf254)
#define AVAIL ((volatile uint8_t *)0x401bf42c)
#define ENGINES ((core_engine *)0x402906dc)
#define RECORDS ((uint8_t *)0x401bfbc8)
#define RECORD_SIZE 0x34
#define RECORD_COUNT 469
#define SLOT_FIRST 34
#define SLOT_LAST 52
#define SLOT_TEST 44                /* 44..52: the TEST machines (0.13) */
#define SLOT_REF 35                 /* a hidden machine with all eight records */
#define NSLOTS (SLOT_LAST - SLOT_FIRST + 1)
#define SRC_PAGES ((uint8_t *)0x40288028)   /* (0.15) per machine 0x24: name, ids A..H */
#define SRC_PAGE_SIZE 0x24

/* (0.13) the per-voice trig getters' sources (README, "Trig getters") */
#define VOICES 8
#define TRACKS 13
#define OWNER ((const volatile uint8_t *)0x40291138)    /* the track voice v plays (bytes) */
#define TRIG ((const volatile int32_t *)0x8000e508)    /* per track: 1 trig, 2 release */
#define VELOCITY ((const volatile uint16_t *)0x800067c4) /* per track */

extern const struct core_machine *const core_machines[];

#define L(p, o) (*(volatile int32_t *)((p) + (o)))

/* (0.13) The engine table holds core's trampoline for each slot a mod
 * fills: it latches the voice's trig and velocity, as the audio interrupt
 * has them for this block (trig intake runs before the engines), then calls
 * the mod's engine. */
static core_engine mod_engine[NSLOTS];
static const struct core_machine *slot_machine[NSLOTS];
static volatile uint8_t trigged[VOICES];
static volatile uint8_t released[VOICES];   /* 1: the trig state's 2, 2: its 3 */
static volatile uint16_t velocity[VOICES];

static __attribute__((noinline)) void latch(int32_t v)
{
    if ((uint32_t)v >= VOICES)
        return;
    uint32_t t = OWNER[v];
    if (t >= TRACKS) {
        trigged[v] = 0;
        released[v] = 0;
        velocity[v] = 0;
        return;
    }
    int32_t state = TRIG[t];
    trigged[v] = state == 1;
    released[v] = state == 2 ? 1 : state == 3 ? 2 : 0;
    velocity[v] = VELOCITY[t];
}

int core_voice_trigged(int32_t voice)
{
    return (uint32_t)voice < VOICES ? trigged[voice] : 0;
}

/* The voice's note end this block, from its owner track's trig state: 1
 * for a release (state 2: a pad, key or MIDI note-off, 0x4011e426; the
 * note's length running out; the sequencer's note-off), 2 for a cut of
 * every track at once (state 3: 0x4012171e, which the kit and project
 * loads call), else 0. Read like core_voice_trigged. Stock's stop
 * (0x4009c19a, 0x4009c43a) and the kit and project loads call 0x4011e426
 * for every track, so state 2 can come for a note that already ended; core
 * reports it as stock has it; a mod that needs one end per note keeps its
 * own flag. */
int core_voice_released(int32_t voice)
{
    return (uint32_t)voice < VOICES ? released[voice] : 0;
}

int core_voice_velocity(int32_t voice)
{
    return (uint32_t)voice < VOICES ? velocity[voice] : 0;
}

#define TRAMP(n) \
    static void tramp_##n(int32_t v, void *f, uint16_t *b, int32_t p) \
    { latch(v); mod_engine[n](v, f, b, p); }
TRAMP(0) TRAMP(1) TRAMP(2) TRAMP(3) TRAMP(4) TRAMP(5) TRAMP(6) TRAMP(7)
TRAMP(8) TRAMP(9) TRAMP(10) TRAMP(11) TRAMP(12) TRAMP(13) TRAMP(14)
TRAMP(15) TRAMP(16) TRAMP(17) TRAMP(18)
static const core_engine tramps[NSLOTS] = {
    tramp_0, tramp_1, tramp_2, tramp_3, tramp_4, tramp_5, tramp_6, tramp_7,
    tramp_8, tramp_9, tramp_10, tramp_11, tramp_12, tramp_13, tramp_14,
    tramp_15, tramp_16, tramp_17, tramp_18};

/* (0.13) A TEST record has no MIDI (+0x18 and +0x1c -1). A mod knob on one
 * takes the hidden machines' CC 16 + k (+0x18: the CC in the high half, no
 * LSB 0xffff in the low) and NRPN 1:k (+0x1c: msb << 7 | lsb) for sound
 * index 9 + k, copied from slot 35's record at the same index (34..42 carry
 * the same). +0x20 is 0 on every hidden record, 34..43 included, so it is
 * left as it is. */
static uint8_t *ref_record(int32_t k)
{
    for (int id = 0; id < RECORD_COUNT; id++) {
        uint8_t *r = RECORDS + RECORD_SIZE * id;
        if (L(r, 0x00) == SLOT_REF && L(r, 0x04) == 9 + k)
            return r;
    }
    return 0;
}

/* (0.38) Slot 35's CC and NRPN words for sound index 9 + k, read once
 * before any entry is written: an entry in 35 itself that sets
 * CORE_MACHINE_ORDER moves its records' words to their knobs, and the
 * TEST slots and later (+Drive) entries copy stock's. -1 where 35 has no
 * record at that index. */
static int32_t ref_midi[8][2];
static int ref_midi_taken;

static void take_ref_midi(void)
{
    if (ref_midi_taken)
        return;
    ref_midi_taken = 1;
    for (int k = 0; k < 8; k++) {
        uint8_t *q = ref_record(k);
        ref_midi[k][0] = q ? L(q, 0x18) : -1;
        ref_midi[k][1] = q ? L(q, 0x1c) : -1;
    }
}

void core_store_boot_init(void);    /* store.c (0.14) */

/* (0.38) machfns.c: the machine filling the slot of stock record id, and
 * the knob (knobs[]' index) the record is, else 0 */
const struct core_machine *core_machine_knob_at(const uint8_t *records, int32_t id,
                                                const struct core_machine *const *slots, int32_t *k);
int core_machine_text_at(const struct core_machine *m, int32_t k, int32_t value, char *buf);
const struct core_knob_face *core_machine_face_at(const struct core_machine *m, int32_t k, void *sound);

/* (0.15) looks.c: the look core_machines gives stock record id, while a
 * mod fills its slot (CORE_MACHINE_LOOKS; machines.h), else 0 */
const struct core_machine_look *core_machine_look_of(int32_t id)
{
    const struct core_machine *m;
    const struct core_machine_look *l;
    int32_t k;
    if (!(m = core_machine_knob_at(RECORDS, id, slot_machine, &k)))
        return 0;
    if (!(m->flags & CORE_MACHINE_LOOKS) || !m->looks)
        return 0;
    l = &m->looks[k];
    return l->look || l->ui ? l : 0;
}

/* (0.38) lock.c and looks.c: the value text and the face the machine
 * filling the slot of stock record id gives (CORE_MACHINE_FNS; machines.h):
 * 1 when buf is written, 0 for the look's own; the face, or 0 */
int core_machine_text(int32_t id, int32_t value, char *buf)
{
    int32_t k;
    const struct core_machine *m = core_machine_knob_at(RECORDS, id, slot_machine, &k);
    return m ? core_machine_text_at(m, k, value, buf) : 0;
}

const struct core_knob_face *core_machine_face(int32_t id, void *sound)
{
    int32_t k;
    const struct core_machine *m = core_machine_knob_at(RECORDS, id, slot_machine, &k);
    return m ? core_machine_face_at(m, k, sound) : 0;
}

/* (0.15) Which knob of the SRC page shows a record is not in the record:
 * the machine's entry in the SRC page table (0x40288028 + 0x24m: the
 * page's name, then the ids on A..H; read through 0x400ff606, for the
 * knobs' draw and turn, 0x400d35b0) lists them. Every public machine and
 * the hidden 34..42 put sound index 9 (LEV) on H, but a hidden machine
 * puts 10..16 on A..G in an order of its own (0.38: 40, 41 and 42 do, seen
 * on the knobs of a mod's machine in each); the TEST machines put LEV on
 * A and the rest in an order of each test's own (44 and 46: 15 and 16 on
 * E and F). For a TEST slot a mod fills, and (0.38) for a hidden slot
 * whose entry sets CORE_MACHINE_ORDER, core writes the public order:
 * index 10..16 on A..G, 9 on H, a position whose index has no record
 * getting the entry's own empty value. The sound's words, the CCs and
 * NRPNs follow the index, not the knob, so they do not move. */
int core_knob_order(int32_t *ids, const uint8_t *records, int32_t s);  /* knoborder.c */
int core_knob_midi(const int32_t *ids, uint8_t *records, int32_t s, const int32_t ref[8][2]);

static void place_knobs(int32_t s)
{
    core_knob_order((int32_t *)(SRC_PAGES + SRC_PAGE_SIZE * s + 4), RECORDS, s);
}

/* (0.38) For an entry that sets CORE_MACHINE_ORDER (hidden or TEST slot),
 * the CCs and NRPNs follow the knob, not the sound index: the record on
 * knob A..H gets CC 16..23 and NRPN 1:0..7 (so LEV, index 9, on H takes
 * CC 23), as 0.5.3-era machines that showed index 9 on A had them on
 * MIDI. Stock's CC and NRPN in (its MIDI-in maps, one record id per CC
 * 16..23 and NRPN 1:0..7, filed from each record's +0x18 and +0x1c) and
 * its PARAM OUTPUT send read the record, so the words are all that moves;
 * the sound's words and p-locks stay at their indices. A record with no
 * MIDI (a TEST record no mod knob uses) keeps none. Without the flag the
 * CCs follow the index, as before. */
static void place_midi(int32_t s)
{
    core_knob_midi((const int32_t *)(SRC_PAGES + SRC_PAGE_SIZE * s + 4), RECORDS, s,
                   (const int32_t (*)[2])ref_midi);
}

/* (0.15) Stock engines for any machine. The default machine of
 * track t is the signed long at 0x401bf3fc + 4t (stock's accessor
 * 0x40007130). A machine's knob records are filed by param_tables_build
 * (0x40006cd8) by id only; their range and default live in the static
 * records, so core files them itself, after its own writes, in rec_of.
 * The interrupt calls ENGINES[m](v, 0x800063c0, blk, pitch) for each voice
 * v whose owner track's machine (0x8000ea00[t]) is m, without checking the
 * mask; blk is the track's live sound words from index 9
 * (0x8000f7a8 + 0x54t + 18). An engine keeps the voice's state at
 * 0x8000fef8 + 32v (word 0 a phase: 0 on a reset trig, 4 on a stop, -1 on
 * a machine change) and its noise and wave buffers; UT NOISE (machine 15)
 * reads only blk. Only the destination-list builder (0x400aa280) reads a
 * record's +0x24, when a list is built, so the boot write is early enough. */
#define DEFAULT_MACHINE ((const volatile int32_t *)0x401bf3fc)
#define MACHINES 53
#define NO_RECORD 0xffff
#define VOICE_STATE ((volatile int32_t *)0x8000fef8)   /* 32 bytes per voice; word 0: phase */
static uint16_t rec_of[MACHINES][8];

int core_track_default_machine(int32_t track)
{
    return (uint32_t)track < 12 ? DEFAULT_MACHINE[track] : -1;
}

core_engine core_machine_engine(int32_t m)
{
    return (uint32_t)m < MACHINES ? ENGINES[m] : 0;
}

int core_machine_voices(int32_t m)
{
    return (uint32_t)m < MACHINES ? AVAIL[2 * m + 1] : 0;
}

int core_machine_knob(int32_t m, int32_t k, int32_t *min, int32_t *max, int32_t *def)
{
    if ((uint32_t)m >= MACHINES || (uint32_t)k >= 8 || rec_of[m][k] == NO_RECORD)
        return 0;
    const uint8_t *r = RECORDS + RECORD_SIZE * rec_of[m][k];
    if (min)
        *min = L(r, 0x08);
    if (max)
        *max = L(r, 0x0c);
    if (def)
        *def = L(r, 0x10);
    return 1;
}

int core_machine_defaults(int32_t m, uint16_t *blk)
{
    int got = 0;
    if ((uint32_t)m >= MACHINES)
        return 0;
    for (int k = 0; k < 8; k++) {
        if (rec_of[m][k] == NO_RECORD)
            continue;
        blk[k] = (uint16_t)L(RECORDS + RECORD_SIZE * rec_of[m][k], 0x10);
        got |= 1 << k;
    }
    return got;
}

void core_voice_engine_reset(int32_t voice)
{
    if ((uint32_t)voice < VOICES)
        VOICE_STATE[8 * voice] = -1;
}

static void file_records(void)
{
    for (int m = 0; m < MACHINES; m++)
        for (int k = 0; k < 8; k++)
            rec_of[m][k] = NO_RECORD;
    for (int id = 0; id < RECORD_COUNT; id++) {
        const uint8_t *r = RECORDS + RECORD_SIZE * id;
        uint32_t m = L(r, 0x00), k = L(r, 0x04) - 9;
        if (m < MACHINES && k < 8 && rec_of[m][k] == NO_RECORD)
            rec_of[m][k] = id;
    }
}

void core_std_boot(void);           /* std.c (0.17): std1's ev_boot, last */

/* Write one core_machines entry into the machine table and its slot's
 * records, unless an earlier entry took the slot (done). */
static uint32_t done;

static int machine_setup(const struct core_machine *m)
{
    int32_t s = m->slot;
    if (s < SLOT_FIRST || s > SLOT_LAST || (done >> (s - SLOT_FIRST) & 1))
        return 0;
    done |= 1u << (s - SLOT_FIRST);
    if (m->engine) {                /* 0: the slot's stock engine, as it is */
        mod_engine[s - SLOT_FIRST] = m->engine;
        ENGINES[s] = tramps[s - SLOT_FIRST];
    }
    slot_machine[s - SLOT_FIRST] = m;
    AVAIL[2 * s] = (uint8_t)m->home;
    AVAIL[2 * s + 1] = m->voices;
    if (m->name)                    /* 0: the slot's stock names, as they are */
        NAMES[2 * s] = m->name;
    if (m->label)
        NAMES[2 * s + 1] = m->label;
    take_ref_midi();
    if (m->engine && (s >= SLOT_TEST || (m->flags & CORE_MACHINE_ORDER)))
        place_knobs(s);                 /* a mod's own machine; a stock one keeps its order */
    for (int id = 0; id < RECORD_COUNT; id++) {
        uint8_t *r = RECORDS + RECORD_SIZE * id;
        int32_t k = L(r, 0x04) - 9;
        if (L(r, 0x00) != s || k < 0 || k > 7)
            continue;
        const struct core_machine_knob *n = &m->knobs[k];
        if (!n->name)
            continue;
        L(r, 0x08) = n->min << 8;               /* min, max, default: value << 8 */
        L(r, 0x0c) = n->max << 8;
        L(r, 0x10) = n->def << 8;
        L(r, 0x14) = n->centred;
        L(r, 0x28) = (int32_t)n->name;
        if (m->name)
            L(r, 0x2c) = (int32_t)m->name;     /* the group: the machine */
        L(r, 0x30) = (int32_t)n->label;
        if (s >= SLOT_TEST) {
            uint8_t *q = ref_record(k);
            if (q) {
                L(r, 0x18) = ref_midi[k][0];   /* CC 16 + k */
                L(r, 0x1c) = ref_midi[k][1];   /* NRPN 1:k */
                if (m->flags & CORE_MACHINE_DESTS)
                    L(r, 0x24) = L(q, 0x24);   /* LFO, velocity, aftertouch */
            }
        }
    }
    if (m->engine && (m->flags & CORE_MACHINE_ORDER))
        place_midi(s);                  /* (0.38) CC 16 + p on knob p */
    return 1;
}

void core_boot_init(void)
{
    const struct core_machine *const *e;
    core_store_boot_init();
    for (e = core_machines; *e; e++)
        machine_setup(*e);
    file_records();
    core_std_boot();
}

/* (0.38) Stock's MIDI-in maps: one pass over the records
 * (FUN_40006cd8, no arguments; its only call is in main()'s setup, at
 * 0x40100966, between .boot and ev_boot_drive) files each record's +0x18
 * and +0x1c into the tables a CC or NRPN in reads (per machine, CC 16..23
 * at 0x413dd3b4 + 32m and NRPN 1:0..7 at 0x413dcd14 + 32m; per track and
 * for the FX track), with the knob-to-record map. Nothing builds them
 * again, so a TEST slot written at ev_boot_drive had no machine rows and
 * its CCs and NRPNs did nothing. The pass clears what it rebuilds and only
 * writes the rest, allocates nothing, and at ev_boot_drive no task runs. */
#define MIDI_MAPS_BUILD ((void (*)(void))0x40006cd8)

/* (0.22) The +Drive mods' machines. The Drive Loader merges their
 * core_machines entries into the table's spare entries at ev_boot_drive,
 * after .boot has walked it, so core walks it again there (store.c,
 * core_boot_drive), before the boot's project load is finished: the
 * flashed entries are done and skipped, a +Drive entry for a free slot is
 * written as a flashed one is at .boot. rec_of follows the records' owner
 * and index, which no entry changes, so it stays as filed. (0.38) When it
 * wrote one, stock's MIDI-in maps are built again from the records, so
 * the slot's CCs and NRPNs reach it as a flashed one's do. Returns how
 * many it wrote: the boot's load of the working project ran before them,
 * with those slots still hidden (voice mask 0), so it set a track playing
 * one to DISABLE, and core_boot_drive loads the project again. */
int core_boot_drive_machines(void)
{
    const struct core_machine *const *e;
    int n = 0;
    for (e = core_machines; *e; e++)
        n += machine_setup(*e);
    if (n)
        MIDI_MAPS_BUILD();
    return n;
}

/* (0.39) DISABLE last in the machine list. The SRC machine list's builder
 * (0x400bebce; its users: the list menu 0x400def76 and the SRC knob's step
 * 0x400bedce) fills a vector of machine numbers in three groups: the
 * track's own machines, the other tracks' machines (each group sorted),
 * then the machines with home -1 in number order (8, 15, 16, then DISABLE,
 * 27). Every hidden slot is above 27, so a mod's machine with home -1 came
 * after DISABLE. At the builder's end (0x400bed90, before its call freeing
 * the second group's vector) core moves DISABLE to the vector's end, so it is
 * the list's last entry whatever mods add, flashed or +Drive; with no such
 * machine it is already there and nothing moves. Runs when the list is
 * built (a menu opened, a knob step), never in audio. */
#define MACHINE_DISABLE 27

void core_machine_list_order(int32_t *const *vec)
{
    int32_t *p = vec[0], *end = vec[1];
    for (; p < end; p++)
        if (*p == MACHINE_DISABLE)
            break;
    if (p == end || p + 1 == end)
        return;                         /* none, or already last */
    for (; p < end - 1; p++)
        p[0] = p[1];
    p[0] = MACHINE_DISABLE;
}

/* (0.39) the machine list's categories. The list menu draws a dotted line
 * between categories and a category's icon beside its first row; the
 * category is FUN_400df664's (a byte per machine 0..33 at 0x40257d70, 0 for
 * every other number), and a line goes in only where the category changes
 * from one that is not 0. So a hidden-slot machine with home -1 (category 0)
 * just before DISABLE (14) shared DISABLE's category. Core takes the routine
 * (0x400df664) and gives such a machine a category of its own, 15, which no
 * stock machine has: a line above it and one between it and DISABLE, and no
 * icon (the icon switch has none for 15). Its other callers sort the track
 * groups (0x400bdc5e, 0x400bde1c), which never hold a home -1 machine, and
 * draw the rows (0x400dec98, 0x400de6d8). */
#define CATEGORIES ((const uint8_t *)0x40257d70)
#define CATEGORY_HOMELESS 15

int core_machine_category(uint32_t m)
{
    if (m < 34)
        return CATEGORIES[m];
    if (m <= SLOT_LAST && (int8_t)AVAIL[2 * m] == -1)
        return CATEGORY_HOMELESS;
    return 0;
}
