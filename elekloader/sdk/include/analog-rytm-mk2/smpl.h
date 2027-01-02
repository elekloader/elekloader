/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* smpl-machines: SMPL machines on the Analog Rytm MKII (mods/smpl-machines,
 * docs/ADAPTING.md "SMPL machines (smpl-machines, Analog Rytm MKII)").
 *
 * The SMPL page's eight knobs are the sound's indices 17..24 (records 39..46:
 * TUN, FIN, SMP, BR, STA, END, LOP, LEV), stock's sample layer, shared by
 * every SRC machine. A SMPL machine takes the page over for the sounds that
 * run it: its own title, knob labels, names, looks, ranges and value texts,
 * on stock's records, so the values are still the sound's own words: they
 * store, p-lock, slide and take the LFO and MIDI as stock's do. While a
 * sound runs one, stock's sample layer stays silent on its voice (unless
 * the machine sets SMPL_STOCK_PLAY, below), and the machine's engine, if
 * it has one, gets the words each audio block. Stock's
 * sample playback is machine 0, so a sound that names none is unchanged.
 *
 * A machine's page shows its knobs in record order, so knob C is SMP's word
 * (index 19, CC 27), where stock's page shows BR; SMPL_STOCK_ORDER (below)
 * swaps C and D back to stock's layout. SMP's word is the sound's sample
 * slot: a move never writes it, and what it holds is the sample stock plays.
 * A machine that needs knob C for something else sets SMPL_OWN_C (below),
 * which gives it a value of its own.
 *
 * A mod adds machines through the table smpl_machines, and asks the
 * framework for their ids by count; the build's lockfile keeps them, so a
 * saved sound finds its machine again. In mod.json:
 *
 *     "pool_ids": {"smpl_machines": 1},
 *     "contribute": [
 *       {"to": "smpl_machines", "order": 50, "data": "00000000",
 *        "relocs": [[0, "abs32", "sym:my_smpl", 0]]}],
 *     "requires": ["core", "smpl-machines"]
 *
 * and in C:
 *
 *     SMPL_MACHINES;
 *     const struct smpl_machine my_smpl = {
 *         SMPL_MACHINE(0), "PLAITS 2", "PLT2", CORE_VOICE_BD | CORE_VOICE_SD, SMPL_REQUIRED, 0,
 *         CORE_MACHINE(0), my_engine,
 *         {{"HRM", "Harmonics", 0, 0, 127 << 8, 64 << 8}, ...}};
 *
 * Which machine a sound runs: the one its SRC machine requires (bind
 * SMPL_REQUIRED and src the SRC machine's slot), else the sound's own choice
 * in the sound setup menu's SMPL MACH row (kept in a sound field of
 * smpl-machines'): DEFAULT, stock's sample layer, or a machine. A machine whose voices leave out the track's
 * voice is not offered there, and a sound that names it plays stock's. A
 * SMPL_REQUIRED machine is not offered either: only its SRC machine runs it.
 * A change of SRC machine that changes the SMPL machine writes the new one's
 * defaults, as a choice in the row does.
 *
 * The engine runs in the audio interrupt, once a block for each voice whose
 * owner track plays a sound that runs the machine (a sound-locked step's
 * pool sound included), before stock's sample layer:
 *
 *     void engine(int32_t voice, int32_t track, const int16_t *words, int32_t trig)
 *
 * words[k] is the track's engine word for sound index 17 + k (knob k, after
 * p-locks, slides and the LFO), value << 8 with the fine part in the low
 * byte; trig is 1 when the voice's sample layer would have started this
 * block (a trig of the track). Keep it short; plain reads. */
#ifndef ELEKLOADER_AR2_SMPL_H
#define ELEKLOADER_AR2_SMPL_H

#include <stdint.h>

struct smpl_knob {
    const char *label;      /* up to 4 characters; 0: a blank knob (no label, no graphic) */
    const char *name;       /* the header's name as it turns; 0: the label */
    int32_t look;           /* a stock id (1..468) whose knob it looks like (it turns as its
                             * own record still, smpl_machine.turn); 0: the record's own,
                             * or a plain dial (BR's, 42) when min < max differs
                             * from the record's range (not knob C's own value) */
    int32_t min, max, def;  /* min < max: the range and default (8.8); else the record's */
    /* the value's text into buf (up to 8 characters), value 8.8; 0: a number,
     * or stock's text when look is 0 and the range the record's (a stock
     * knob: TUN shows +-24, FIN -64..+63) */
    void (*text)(char *buf, int32_t value);
};

typedef void (*smpl_engine)(int32_t voice, int32_t track, const int16_t *words, int32_t trig);
/* (0.5) exported by smpl-machines: knob k's (0..7, A..H) word for
 * track's engine as a trig block gives it (unsmoothed if the machine asks,
 * SMPL_OWN_C's C). For a SMPL_TRIG_WORDS engine, mid-note; audio side. */
int16_t smpl_engine_word(int32_t track, int32_t k);
/* (0.5) exported by smpl-machines: the machine a sound item runs as
 * the UI sees it, from its stored choice (smpl_track_machine follows the
 * sound the audio side plays, which can trail a change); 0 stock's. */
struct smpl_machine;
const struct smpl_machine *smpl_sound_machine(const void *sound);

struct smpl_machine {
    int32_t id;             /* SMPL_MACHINE(i) */
    const char *name;       /* the SMPL page's title, up to 16; the SMPL MACH row
                             * shows about 10 */
    const char *label;      /* four letters */
    uint8_t voices;         /* bit v: voice v may run it (CORE_VOICE_*, machines.h) */
    uint8_t bind;           /* SMPL_FREE or SMPL_REQUIRED, with src */
    uint16_t flags;         /* SMPL_OWN_C, SMPL_WAVEFORM, SMPL_STOCK_PLAY, SMPL_STOCK_ORDER; 0 */
    int32_t src;            /* the SRC machine (its slot: CORE_MACHINE(i), or a number) bind names */
    smpl_engine engine;     /* 0: none */
    struct smpl_knob knobs[8];  /* sound indices 17..24, records 39..46, knobs A..H */
    /* (0.5) the group it is listed in, by name (struct smpl_group,
     * below); 0: none, listed after the groups. Last, so a record that
     * leaves it out is in none. */
    const char *group;
    /* (0.5) a knob's range for one sound, asked each time the page
     * draws or turns it: 1 with *min < *max (8.8) for that range in place of
     * the knob's own, 0 to keep it. knob 0..7 (A..H); sound is the sound's
     * item (core_current_sound_item's). A stored value above it stays as it
     * is (the engine gets it); a turn snaps it to the nearer end. Last, after
     * group, so a record that leaves it out keeps its knobs' ranges. */
    int (*range)(int32_t knob, const void *sound, int32_t *min, int32_t *max);
    /* (0.5) knob k (A..H) turns as stock id turn[k] does (its turn
     * profile: counts a step, speed-up; MUL's, 65, takes 3 counts a step);
     * 0 or no table: the knob's own record's, also under another look.
     * Last, after range. */
    const uint16_t *turn;
    /* (0.5) bit k: the engine gets knob k's word without stock's
     * parameter smoothing lag (about 170 ms to settle after a jump), its
     * target with the slide, routes, performance and LFO added as stock
     * adds them (a scene that holds it: stock's word). For knobs that pick
     * things (a slot, a slice), where the in-between values the smoother
     * passes through would be heard. Last, after turn. */
    uint8_t unsmoothed;
    /* (0.5) bit k: the engine reads knob k's word on a trig; the
     * words it doesn't read come as 0, so the trig block fetches only these
     * (comparison G2). 0: all eight. Last, after unsmoothed. */
    uint8_t reads;
};

/* (0.5) a group of machines in the list TRK + SMPL opens, declared in
 * the table smpl_groups. The list shows DEFAULT first, then each group's
 * machines together (the groups in order of their lowest machine id, the
 * machines by id), then the machines in no group, with stock's dotted
 * divider between the runs. A machine names its group
 * by text, so mods share a group without depending on each other. Two
 * declarations of one name: the one with the lower contribute "order" wins,
 * then the lower mod id. A name nobody declares still groups its machines,
 * with no art. In mod.json:
 *
 *     {"to": "smpl_groups", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_group", 0]]}
 */
struct smpl_group {
    const char *name;       /* matched to smpl_machine.group, exactly */
    const struct smpl_art *art;  /* 0: none */
};

/* (0.5) a project sample slot's tempo, for machines that place
 * things in beats: stock's 1/120 BPM (14400 is 120.0), or 0 when no mod in
 * the build knows one for the slot. smpl-machines works out nothing itself:
 * it asks the lookups mods add to the table smpl_tempo_srcs, in the table's
 * order, and gives the first non-zero answer. Any number of mods may add
 * one. A lookup is uint32_t f(int32_t slot) and only looks up: no detection,
 * waiting, drawing or writes. Call smpl_slot_tempo from the UI task or at a
 * trig, not in every audio block: an engine reads it at the trig and keeps
 * the value. In the provider's mod.json:
 *
 *     {"to": "smpl_tempo_srcs", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_slot_tempo", 0]]}
 */
uint32_t smpl_slot_tempo(int32_t slot);

/* (0.8) the slots' kept tempos. smpl-machines declares a sample-scope
 * field, smpl_tempo (16 bits, 1/120 BPM, 0 none; one value per project
 * sample slot, reset by the core when the slot gets another sample or is
 * cleared), marked "on_request": the linker and the Drive Loader place it
 * only when a mod in the build or set asks for it in its own mod.json (a
 * build with a Drive Loader always has it):
 *
 *     "storage_requests": ["smpl-machines:smpl_tempo"]
 *
 * Not placed, it takes nothing and the project's bytes stay as without
 * it. Once placed, smpl_slot_tempo gives the kept tempo first, and the
 * smpl_tempo_srcs walk only for a slot with none.
 *
 * smpl_tempo_kept: 1 when the field is placed in this build, else 0, so a
 * client can say the tempo is not kept rather than fail silently.
 *
 * smpl_slot_tempo_set: keep tempo (3600..36000, 30.0..300.0 BPM; 0
 * clears) for slot (1..127). 0 done; -1 not kept (the field not placed, or
 * the project's mod data guarded: core_store_guarded) or out of range. It
 * only writes: the caller marks the project edited (core_project_edited)
 * when the change is a user's edit. UI task only. After each write it calls
 * the table smpl_tempo_watch, entries void f(int32_t slot), in the UI task,
 * so a mod caching something worked out from a slot's tempo works it out
 * again (slot changes come through ev_sample_slot, loads through
 * ev_project). A watcher must not call smpl_slot_tempo_set. In mod.json:
 *
 *     {"to": "smpl_tempo_watch", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_tempo_changed", 0]]}
 */
int smpl_tempo_kept(void);
int smpl_slot_tempo_set(int32_t slot, uint32_t tempo);

/* (0.5) a group's icon, as stock's machine menu draws its groups'
 * (BD, SD, SY, ...): beside the first row of the group's run, left of the
 * names, centred on the row's middle, never inverted by the highlight.
 * 1 bit a pixel, one 32-bit word a column, left to right; bit 31 is the
 * column's bottom pixel, bit 32 - height its top. Stock's are 13 wide and
 * 7, 9, 11 or 12 high. The icon is opaque: its box's clear bits clear. */
struct smpl_art {
    uint8_t width;          /* 1..13 */
    uint8_t height;         /* 1..12 */
    const uint32_t *cols;   /* width words */
};

/* flags: knob C keeps a value of its own, a lockable sound field, instead of
 * SMP's word (index 19, the sample stock plays). The bits are taken only
 * when the companion smpl-knob-c is in the build: a mod with such a machine
 * lists "smpl-knob-c" in its "requires". Without it knob C stays SMP's word. */
#define SMPL_OWN_C 0x0001

/* (smpl-machines 0.3, core-ar2 0.15) The SAMPLE view's second page, SMPL
 * WAVEFORM, draws stock's waveform of the sample SMP's word names. A machine
 * that plays that sample sets SMPL_WAVEFORM to keep the page (its knobs,
 * compact, over stock's waveform); without it the machine has one page:
 * the SMPL key stays on it, and a view on page 2 moves back to it. */
#define SMPL_WAVEFORM 0x0002

/* (0.5) Stock's sample
 * layer keeps playing on the voices of the sounds that run the machine:
 * their trigs start the sample SMP's word names and their stops stop it,
 * as for stock's machine 0. The engine still runs first in each block, so
 * it steers that playback rather than replacing it: with core's span
 * (analog-rytm-mk2/samples.h, core_sample_span_set) it sets the start and
 * end frame, and a span set while trig is 1 is the one this trig starts
 * from. Stock's layer reads records 39..46 as its own words (TUN, FIN, SMP,
 * BR, STA, END, LOP, LEV) whatever the machine's knobs call them, except
 * STA and END while a span is set; plan the knobs with that in mind. The
 * machine clears its tracks' spans when they stop running it
 * (smpl_track_machine, at ev_tick). To play nothing for one trig, the
 * engine calls smpl_trig_drop (below). Between trigs the engine is not
 * called for a voice whose sample has stopped (or never started: a muted
 * track's), once 32 blocks (~21 ms) have passed since its last trig
 * (0.5): an idle voice costs nothing, and its engine is next
 * called at its next trig, or when the track's machine or sound changes. */
#define SMPL_STOCK_PLAY 0x0004

/* (0.5) The page shows knob C's and knob D's records swapped, as
 * stock's SMPL page does: BR (index 20) on knob C, SMP (index 19, or
 * SMPL_OWN_C's value) on knob D. knobs[] stays in record order; only where
 * the page draws them changes. Without it the page shows record order. */
#define SMPL_STOCK_ORDER 0x0008

/* (0.5) The engine reads its words on trig blocks only. On a block
 * with a trig the engine gets the words as without the flag (unsmoothed
 * knobs, SMPL_OWN_C's C); on any other block it gets stock's engine words
 * as they stand (smoothed, knob C stock's), which saves building them for
 * every voice every block. A machine that needs a knob mid-note as a trig
 * block would give it asks smpl_engine_word. */
#define SMPL_TRIG_WORDS 0x0010

/* smpl-knob-c's record (smpl-machines imports it weakly: zeros without it) */
struct smpl_knob_c {
    int32_t id;             /* its knob id (CORE_KNOB(0)), 0 when absent */
    uint32_t field;         /* STORE() of its lockable sound field */
};

#define SMPL_FREE 0         /* chosen in the sound setup menu or the list only */
#define SMPL_REQUIRED 2     /* a sound of SRC machine src always runs it (1 is unused:
                             * it was SMPL_DEFAULT, for an AUTO choice now gone) */

/* the i-th SMPL machine id the framework gives the mod ("pool_ids") */
#define SMPL_MACHINES extern char __pool_smpl_machines[]
#define SMPL_MACHINE(i) ((int32_t)__pool_smpl_machines + (i))

/* exported by smpl-machines: the machine track t plays now, as the audio
 * side sees it (the sound last put on the track, a sound lock's pool sound
 * included); 0 for stock's sample layer. Any context. Like a label, a
 * pointer returned to asm is in %a0 and %d0. */
const struct smpl_machine *smpl_track_machine(int32_t track);

/* (0.5) exported by smpl-machines: the sound track t plays now (a
 * live sound item, 152 bytes), the one smpl_track_machine reads its machine
 * from: a sound lock's pool sound while it plays, else the current kit's
 * sound for t; 0 none. For the sound's own words and fields (core_store_get)
 * in the engine. Any context. */
const unsigned char *smpl_track_sound(int32_t track);

/* (0.5) exported by smpl-machines: the current sound (track t
 * must be the current track) runs machine m from now, as a pick in the SMPL
 * MACH row does (m's knob defaults written when the machine changes); 0,
 * or -1 when t is not the current track or m is not offered on it. UI
 * task. */
int32_t smpl_choose(int32_t track, const struct smpl_machine *m);

/* (0.5) exported by smpl-machines: called from a SMPL_STOCK_PLAY
 * machine's engine, drops this block's trig on voice: stock's sample layer
 * starts nothing there and stops what the voice plays, as for a machine
 * without the flag. For this block only; the next trig plays again. Only
 * in the engine; a call anywhere else is undone at the next block. */
void smpl_trig_drop(int32_t voice);

/* (0.5) For a SMPL_STOCK_PLAY machine's engine, mid-note: stock's
 * sample layer starts the voice's sample again this block, from the span
 * (or STA) as on a trig, in the direction the span gives, with no new
 * trig for the rest of the voice (its envelope goes on). For a loop that
 * turns round, say. Only in the engine, for this block. */
void smpl_sample_restart(int32_t voice);

/* (0.5) For a SMPL_STOCK_PLAY machine's engine, on a trig: stock's
 * sample layer neither restarts nor fades the voice for this trig: it plays
 * on from where it is, at its gain, as if no trig had come, while the rest
 * of the voice takes the trig as usual (its envelope). Without it stock
 * ramps a playing voice to 0 over the trig's block and starts again at full
 * gain, which clicks where the new start continues the old audio. With it
 * the engine moves the span on (core_sample_span_set) so that the position
 * stays inside it. Only in the engine, for this block; ignored while a
 * smpl_trig_drop or smpl_sample_restart for the voice is in. */
void smpl_trig_join(int32_t voice);

/* (0.5) a stock-play machine's engine, between trigs: the voice
 * needs no engine calls for the next blocks blocks (0: until its next
 * trig; its sample plays on as stock's). It is called again after them,
 * at the voice's next trig, when the track's machine or sound changes, or
 * after smpl_wake, whichever comes first: an engine that counts blocks
 * counts the ones it missed with smpl_blocks. */
void smpl_quiet(int32_t voice, int32_t blocks);
/* (0.5) the audio blocks so far (smpl-machines' count) */
uint32_t smpl_blocks(void);
/* (0.5) the voices (bit v) that trig in the audio block being
 * handled, as the block began: an engine puts off work that can wait a
 * block while any does, so it doesn't add to a trig's block */
uint32_t smpl_block_trigs(void);
/* (0.5) the UI side: every quiet voice's engine is called again
 * from the next block (a setting the engine applies between trigs moved) */
void smpl_wake(void);

#endif
