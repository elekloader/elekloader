/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.5: machines mods add (docs/ADAPTING.md, "Machines (core-ar2 0.5,
 * Analog Rytm MKII)"). The Rytm has 53 machine slots; 34..52 are hidden
 * factory machines (mask 0: no voice may pick them). A mod takes one of
 * slots 34..52 (44..52 from core 0.13) through the table core_machines,
 * contributed in mod.json:
 *
 *     "contribute": [
 *       {"to": "core_machines", "order": 50, "data": "00000000",
 *        "relocs": [[0, "abs32", "sym:my_machine", 0]]}],
 *     "resources": {"core": "0.5"}
 *
 * elekloader names the entry's slot as the resource "machine:<slot>" (the
 * profile's slot_claims), so two mods that take the same slot are refused.
 * At boot, before the OS reads them, core writes each entry's engine, home
 * track, voice mask and names into the machine table, and its knobs' labels,
 * maximum and default into the slot's parameter records. A record keeps its
 * id, its slot in the sound (indices 9..16, LEV first) and its MIDI CC and
 * NRPN, so a sound stores the knobs as it stores any machine's. A knob
 * whose name is 0 keeps the stock record as it is. Slots 35..42 (the hidden
 * "2" machines) have all eight records; 34 (BT IMPROVED) and 43 (FUNC. GEN.)
 * have five (LEV and four more), and a knob with no record is ignored.
 *
 * From core 0.13 the TEST machines' slots 44..52 are offered too (ask for
 * "core": "0.13"). Their records have no MIDI of their own: core gives each
 * record a mod knob uses CC 16 + k and NRPN 1:k (k = sound index - 9), as
 * the hidden machines 34..42 have. They have fewer records:
 *
 *     44 BD TEST   9..16 (all eight)     49 MT TEST   9..12
 *     45 SD TEST   9..12, 15, 16         50 HH TEST   9..13, 16
 *     46 RS TEST   9..16 (all eight)     51 CY TEST   9..16 (all eight)
 *     47 BT TEST   9..13                 52 CB TEST   10..12, 16 (no LEV)
 *     48 LT TEST   9..12
 *
 * From core 0.15 a filled TEST slot shows its knobs in the public order,
 * knobs[1..7] on A..G and LEV on H (stock's TEST pages put LEV on A and the
 * rest in each test's own order), and CORE_MACHINE_LOOKS (below) gives a
 * knob a stock knob's look in place of the test machine's.
 *
 * The hidden slots 34..43 keep their stock machine's knob order: LEV on H,
 * but the rest on A..G in that machine's own order (40, 41 and 42 shuffle
 * them). From core 0.38 an entry there that sets CORE_MACHINE_ORDER in
 * flags gets the public order too, knobs[1..7] on A..G and LEV on H (ask
 * for "core": "0.38"). Without the flag the page keeps the stock order.
 *
 * A machine's records take CC 16 + k and NRPN 1:k for sound index 9 + k
 * (LEV, knobs[0], CC 16), whichever knob shows them. From core 0.38 an
 * entry that sets CORE_MACHINE_ORDER (hidden or TEST slot) gets them by
 * knob instead: A..H CC 16..23 and NRPN 1:0..7, so knobs[1..7] take CC
 * 16..22 and LEV on H CC 23, in and out (PARAM OUTPUT). Ask for
 * "core": "0.38".
 *
 * Mods that used these records as spare parameters (fx-sends, duck,
 * voice-dac) move off them for 0.13; one that still uses a slot's records
 * declares "machine:<n>" in its resources, so the linker refuses it next to
 * a machine in that slot. The value's text and the knob's turn can be
 * changed through core_params (pages.h).
 *
 * A kit or sound that names the machine loads on a build without the mod (or
 * on stock) with that sound's machine set to DISABLE: stock's kit load does
 * that for any machine its voice may not run.
 *
 * The engine is called once per 32-frame audio block for each physical voice
 * running the machine, as stock's are (the audio interrupt):
 *
 *     void engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch)
 *
 * frame is the analog control frame (0x800063c0), blk the track's parameter
 * block (word k is sound index 9 + k, so word 0 is LEV), pitch the note. An
 * engine may run a stock engine (CORE_ENGINE_*) with a block of its own.
 *
 * From core 0.13 the engine table holds core's trampoline, which calls the
 * mod's engine after latching, for the voice, what the interrupt's trig
 * intake set for its owner track this block (the intake runs before the
 * engines):
 *
 *     core_voice_trigged(voice)   1 when the track trigged this block, else 0
 *     core_voice_velocity(voice)  the track's velocity word (0x800067c4 + 2t),
 *                                 before accent
 *     core_voice_released(voice)  1 when the track's note was released this
 *                                 block (pad, key or MIDI note-off, the
 *                                 note's length, the sequencer), 2 when
 *                                 stock cut every track at once (the kit
 *                                 and project loads do), else 0. Stock's
 *                                 stop and the loads send a note-off to
 *                                 every track, so an end can come for a
 *                                 note that already ended: a mod that
 *                                 needs one end per note keeps its own
 *                                 flag.
 *
 * Call them from the engine, for its own voice: they read the latch of the
 * voice's last call, so outside it they hold that call's values. Plain
 * reads, no locks.
 */
#ifndef ELEKLOADER_AR2_MACHINES_H
#define ELEKLOADER_AR2_MACHINES_H

#include <stdint.h>

typedef void (*core_engine)(int32_t voice, void *frame, uint16_t *blk, int32_t pitch);

struct core_machine_knob {
    const char *name;       /* long name ("Decay Time"); 0: the record as stock has it */
    const char *label;      /* the knob's three letters ("DEC") */
    uint8_t min, max;       /* the range, in the record's units (0..127 for most) */
    uint8_t def;            /* the default */
    uint8_t centred;        /* 1: shown around the middle of the range (stock's Tune) */
};

struct core_machine {
    int32_t slot;           /* 34..43; 34..52 from core 0.13 (a +Drive mod's from 0.22); CORE_MACHINE(i) by count */
    core_engine engine;     /* 0: the slot's stock engine */
    int8_t home;            /* the track the machine list files it under: 0 BD,
                               1 SD, 4 BT, -1 none (as XT CLASSIC) */
    uint8_t voices;         /* bit v: physical voice v may run it (0 BD, 1 BT,
                               2 SD, 3 LT, 4 CH/OH, 5 MT/HT, 6 CY/CB, 7 RS/CP) */
    uint16_t flags;         /* CORE_MACHINE_*; 0 before core 0.15 */
    const char *name;       /* "BD TX-9"; 0: the slot's stock name */
    const char *label;      /* four letters: "BDT9"; 0: the slot's stock label */
    struct core_machine_knob knobs[8];  /* sound indices 9..16: LEV, then A..H's order */
    const struct core_machine_look *looks;  /* CORE_MACHINE_LOOKS: 8, knobs[]' order */
    const struct core_machine_fns *fns;     /* CORE_MACHINE_FNS (core 0.38) */
};

/* flags (core 0.15) */
#define CORE_MACHINE_LOOKS 0x0002   /* looks follows knobs[] */
/* flags (core 0.38) */
#define CORE_MACHINE_ORDER 0x0004   /* slots 34..43: knobs[1..7] on A..G, LEV on H,
                                       as a filled TEST slot shows them; in
                                       any slot: CC 16..23 and NRPN
                                       1:0..7 on A..H (LEV CC 23) */
/* flags (core 0.38) */
#define CORE_MACHINE_FNS 0x0008     /* fns follows looks */

/* core 0.15: a knob's look (docs/ADAPTING.md, "Machines (core-ar2 0.5,
 * Analog Rytm MKII)"). A slot's records keep the UI record stock built for
 * them at boot (a TEST record's is its test machine's: a dial where the
 * machine wants a switch, a switch where it wants a dial). With
 * CORE_MACHINE_LOOKS set, looks[k] gives knobs[k] the look of any stock knob,
 * as core_knob_looks does for a mod's own ids (pages.h):
 *
 *     look  the stock id (1..468) whose knob it is drawn as; 0 keeps the
 *           record's own
 *     ui    an 84-byte UI record of the mod's own, or 0 for look's
 *
 * The look brings look's value text with its graphic (a FIN look shows
 * -64..+63, a switch 0/1): pick one whose text fits the knob. The range
 * stays the knob's (min..max), and the graphic spans it. The look
 * belongs to the record while the mod fills the slot, so it shows wherever
 * the machine is on a track and nowhere else. A knob whose name is 0 keeps
 * the stock record and its look. */
struct core_machine_look {
    int32_t look;
    const void *(*ui)(int32_t id);
};

/* core 0.38: a knob's value text and face of the machine's own. With
 * CORE_MACHINE_FNS set, fns answers for the slot's records while the mod
 * fills it, by knob (k, knobs[]' index: 0 is LEV), so a machine needs no
 * stock record ids:
 *
 *     text  writes knobs[k]'s value text for value (8.8, the sound's word)
 *           into buf (up to 11 characters and the 0) and answers 1, or 0
 *           for the look's own text. Asked wherever stock asks the value's
 *           text (the header as the knob turns, the bottom bar) and by a
 *           number look (look 41, SMP's: the text drawn in place of the
 *           graphic, centred on the knob but kept on the screen), after
 *           the mods' core_params entries.
 *     face  knobs[k]'s face for sound (pages.h, core_knob_faces' rules: a
 *           live sound item, or 0 for the current track's), or 0 for the
 *           record's: a label and name that follow the sound (a knob whose
 *           meaning changes with another knob's value), after the mods'
 *           core_knob_faces entries. A face with no look and no ui keeps
 *           the knob's CORE_MACHINE_LOOKS look.
 *
 * Either may be 0. Called in the UI task, often: answer from RAM. */
struct core_knob_face;
struct core_machine_fns {
    int (*text)(int32_t k, int32_t value, char *buf);
    const struct core_knob_face *(*face)(int32_t k, void *sound);
};

/* flags (core 0.15) */
#define CORE_MACHINE_DESTS 0x0001   /* slots 44..52: the knobs are LFO, velocity
                                       and aftertouch destinations */

#define CORE_VOICE_BD 0x01
#define CORE_VOICE_BT 0x02
#define CORE_VOICE_SD 0x04
#define CORE_VOICE_LT 0x08
#define CORE_VOICE_HH 0x10
#define CORE_VOICE_MT 0x20
#define CORE_VOICE_CY 0x40
#define CORE_VOICE_RS 0x80

/* stock engines (OS 1.74) */
#define CORE_ENGINE_BD_CLASSIC ((core_engine)0x401105c8)
#define CORE_ENGINE_SD_CLASSIC ((core_engine)0x401179bc)
#define CORE_ENGINE_BT_CLASSIC ((core_engine)0x4011b5a0)
#define CORE_ENGINE_XT_CLASSIC ((core_engine)0x4011b850)
#define CORE_ENGINE_DISABLE ((core_engine)0x40113f68)
#define CORE_ENGINE_UT_NOISE ((core_engine)0x401140c8)   /* machine 15; reads only blk */

/* Machines by count: a mod that declares "machine_knobs": [k0, k1, ...] in mod.json
 * (the knobs each machine needs, from LEV) is given a slot per machine by the
 * linker, one with records for at least that many knobs, past the slots mods
 * claim by number, kept in the lockfile so saved sounds keep their machine.
 * CORE_MACHINE(i) is the i-th machine's slot, for the entry's slot field:
 *
 *     CORE_MACHINES;
 *     const struct core_machine my_machine = {CORE_MACHINE(0), my_engine, ...};
 *
 * The linker writes the slot itself, so CORE_MACHINE(i) is not a number to
 * compute with: use it as a whole value only. */
#define CORE_MACHINES extern char __machines[]
#define CORE_MACHINE(i) ((int32_t)__machines + (i))

/* core 0.13 */
int core_voice_trigged(int32_t voice);
int core_voice_velocity(int32_t voice);

/* core 0.15: stock engines for any machine. Plain reads, for the
 * audio interrupt as well as the UI.
 *
 *     core_track_default_machine(t)  track t's default machine (0..52), -1 out
 *                                    of range (tracks 0..11)
 *     core_machine_engine(m)         the engine the interrupt calls for m
 *     core_machine_voices(m)         m's voice mask (bit v: voice v may run it)
 *     core_machine_knob(m, k, ...)   1 and the range and default of m's
 *                                    record at sound index 9 + k, as record
 *                                    words (value << 8); 0 when m has none
 *     core_machine_defaults(m, blk)  writes m's defaults into blk[0..7]
 *                                    (16-bit words, as the interrupt's blk
 *                                    holds them); returns bit k for each
 *                                    word written, the rest is left
 *     core_voice_engine_reset(v)     the voice's state as after a machine
 *                                    change: call it when an engine starts
 *                                    running a different stock engine on v
 *
 * A mod's engine may call a stock engine with its own voice, frame and pitch
 * and a block of its own, on a voice the engine's mask allows (the
 * interrupt does not check). The stock engine keeps its own state for the
 * voice (0x8000fef8 + 32v, its noise and wave buffers): the mod's engine
 * leaves those alone. */
int core_track_default_machine(int32_t track);
core_engine core_machine_engine(int32_t m);
int core_machine_voices(int32_t m);
int core_machine_knob(int32_t m, int32_t k, int32_t *min, int32_t *max, int32_t *def);
int core_machine_defaults(int32_t m, uint16_t *blk);
void core_voice_engine_reset(int32_t voice);

/* core 0.15: the sound a trig plays. The sound item stock last pushed
 * to track t's engine (tracks 0..11): the track's sound in a live kit (a
 * plain trig, a kit apply; the item core_current_sound_item gives) or a pool
 * sound (a sound lock), 0 before the first push. Plain reads, from the audio
 * interrupt or the UI task.
 *
 *     core_track_sound(t)       the item
 *     core_track_pool_sound(t)  its pool sound 0..127, or -1 for a kit's sound
 */
void *core_track_sound(int32_t track);
int core_track_pool_sound(int32_t track);

/* core 0.15: set sound index i (0..41) of track t's sound (0..11) in
 * the current kit as a knob turn does: value is the sound's 16-bit word
 * (display value << 8, the fine part in the low byte), clamped to the
 * record's range; the live value, the kit word, a lock while live recording,
 * the host's notification and the screen follow; out 1 also sends it as
 * PARAM OUTPUT does. A trig held is not a p-lock here. 1 when set, 0 when
 * the sound's machine has no such parameter. UI task only. */
int core_param_set(int32_t track, int32_t index, int32_t value, int32_t out);

/* core 0.15 */
int core_voice_released(int32_t voice);

/* core 0.39: the machine list's categories. The list (FUNC + SRC) files
 * machines in categories, a dotted line and the category's icon at each
 * change, and sorts each track group by category. Stock knows machines
 * 0..33 only. A mod names its slot's category in a table of 4-byte records
 * ending in slot 0, and contributes a pointer to the table:
 *
 *     const struct core_machine_section my_sections[] = {{41, 11}, {0}};
 *     "contribute": [{"to": "core_machine_sections", "order": 50, "data": "00000000",
 *                     "relocs": [[0, "abs32", "sym:my_sections", 0]]}]
 *
 * section: BD 1, SD 2, CP 4, BT 5, RS 6, HH 7, CY 8, CB 9, UT 10, SY 11 (an SY
 * machine sorts after stock's three). The first record for a slot decides;
 * one naming any other number counts as none. A slot 34..52 with none is
 * filed by its home: -1 (no track) in a category of its own just before
 * DISABLE, any other at the top of the list, as stock. Flashed and +Drive
 * tables alike (the Drive Loader fills the spare entries). */
struct core_machine_section {
    uint8_t slot;           /* 34..52; 0 ends the table */
    uint8_t section;
    uint8_t pad[2];
};

#endif
