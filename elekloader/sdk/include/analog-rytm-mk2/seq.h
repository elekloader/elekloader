/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.11: the sequencer's events and getters (docs/ADAPTING.md, "The
 * sequencer (core-ar2 0.11, Analog Rytm MKII)"). Events are subscribed in
 * mod.json, {"event": "ev_seq_step", "fn": "my_step"}; calls are core's
 * exports. The events run in the sequencer clock's interrupt: keep them
 * short, never wait, and send MIDI only with core_midi_try_send (sent at
 * once when the sender has room, else queued).
 */
#ifndef ELEKLOADER_AR2_SEQ_H
#define ELEKLOADER_AR2_SEQ_H

#include <stdint.h>

/* ev_seq_step: void f(uint32_t steps, uint32_t trigs), at the end of a clock
 * tick where any track reached a step boundary. Bit t of steps: track t
 * (0..12, 12 the FX track) made its next step's trig, one step ahead of the
 * sound (the step after core_track_step(t)); bit t of trigs: that step
 * plays a trig, a trigless lock trig too (core_step_trig tells them
 * apart). A step without a trig, a failed condition (FILL, PRE, a ratio)
 * and a failed probability are no trig. Microtiming and retrigs don't add
 * calls: they ride in the trig. Each track keeps its own speed, so the
 * masks hold only the tracks at a boundary this tick.
 * The first step after PLAY comes as its own call first, at the tick the
 * play state becomes 1: steps 0x1fff | CORE_SEQ_FIRST, trigs the tracks
 * whose step-1 trig stock had made before PLAY (its condition evaluated).
 * Their mod locks are set then too (core_lock_value). The same tick's
 * ordinary call, for step 2, follows it. */
#define CORE_SEQ_FIRST 0x80000000u

/* ev_seq_tick: void f(void), each clock tick (96 a quarter note), playing or
 * stopped, after ev_seq_step. */

/* ev_transport: void f(int32_t state), at the first tick the play state
 * differs from the last tick's: core_transport()'s new value. */

/* the play state: 1 playing, 0 stopped */
int core_transport(void);
/* the pattern playing (0..127), and the one it changes to next: a pattern
 * selected while playing, or a chain's next; the one playing when none is
 * queued. -1 for none */
int core_pattern_now(void);
int core_pattern_next(void);
/* the tempo, BPM x 120 */
unsigned core_tempo(void);
/* track t's speed as the clock plays it, 0..6: 0 2x, 1 3/2x, 2 1x, 3 3/4x,
 * 4 1/2x, 5 1/4x, 6 1/8x (a 1x step is 24 ticks, a 1/2x one 48); a change
 * takes effect at the track's next step. And the step starting now (0..63).
 * -1 for a track out of range */
int core_track_speed(int track);
int core_track_step(int track);
/* the length track t's steps wrap at as the clock plays the pattern now
 * playing: the track's own in per-track scale mode, else the pattern's.
 * -1 for a track out of range or no pattern playing */
int core_track_length(int track);
/* step (0..63) of track t in live pattern p (0..127), as stored:
 * CORE_STEP_NOTE a trig that triggers the sound, CORE_STEP_LOCK a trigless
 * lock trig, 0 none, -1 out of range. A track in euclidean mode answers
 * from its map (note trigs only). Before conditions and probability, unlike
 * ev_seq_step's trigs. ev_seq_step's steps are one ahead of the sound, so
 * at a pattern change a step it reports may be in core_pattern_next(), not
 * core_pattern_now(): pass the one the step belongs to. While the change
 * copies the new pattern in, a read may see either pattern's step. Any
 * context. */
#define CORE_STEP_NOTE 1
#define CORE_STEP_LOCK 2
int core_step_trig(int pattern, int track, int step);

/* ---- (0.34) the step a trig plays ----
 * core_trig_step: the step of the trig track's voice took last, from the
 * audio interrupt's trig queue intake (0x40120028), which runs before the
 * block's voices: so a machine's engine with a trig this block reads its
 * own. pattern is the pattern the step is in (0..127), step the step the
 * trig plays (0..63, after stock's remap and per-track wrap, the landing
 * step in euclidean mode, not the data step), speed the track's speed
 * there (0..6, as core_track_speed). 1 known; 0 not: a pad's or a trig
 * key's play, or nothing taken yet. Any context; one word, read whole.
 * Microtiming moves a trig, not its step: a trig delayed past the next
 * step boundary still reads its own step, as each queue slot keeps its own. */
struct core_trig_step {
    int8_t pattern, step, speed, known;
};
int core_trig_step(int track, struct core_trig_step *out);

/* step's delay in pattern's track, as stock times the trig it makes there:
 * micro timing (the hit's data step's in euclidean mode, after stock's
 * quantize) plus swing where the step's trig word swings, in 1/65536 of a
 * step (signed). 0 out of range or for a euclidean step with no hit. Any
 * context. */
int core_step_delay(int pattern, int track, int step);

/* a key for core_step_delay(pattern, track, step), from the bytes it reads,
 * without its divides: equal keys give equal delays, so a delay kept with
 * its key still holds while the key is unchanged. 0xffffffff where the
 * delay is 0 for a euclidean step with no hit or out of range. Any context. */
unsigned core_step_delay_key(int pattern, int track, int step);

/* the euclidean sequencer's settings of pattern's track: on (1 euclidean
 * mode), the pulses PL1 and PL2, op 0..3 OR, XOR, AND, SUB (gen 1 and not
 * gen 2), the rotations RO1, RO2 and TRO as shown (-63..+63), the length
 * the generators run over (the track's in per-track scale mode, else the
 * pattern's) and the track's speed (0..6). Stock clamps the rotations to
 * +-(length - 1) and the pulses to 0..length when it generates. Answers on;
 * 0 too for out of range. Any context. */
struct core_euclid {
    uint8_t on, pl1, pl2, op;
    int8_t ro1, ro2, tro;
    uint8_t length, speed;
};
int core_euclid(int pattern, int track, struct core_euclid *e);
/* (0.34) whether pattern's track has EUC on, reading that byte only:
 * for an audio-side test before core_euclid's whole read */
int core_euclid_on(int pattern, int track);

/* FREEZE TRACK (FUNC + EUC off on the TRIG page) bakes the euclidean
 * sequence into trigs: each sounding hit step gets a copy of the step whose
 * data it played (trig, note, flags with that step's swing bit, micro
 * timing, condition, every lock), every other step is cleared. A handler in
 * ev_euclid_bake gets f(track, 0) just before the bake, while
 * core_euclid_data_step still answers for the euclidean map, and f(track, 1)
 * just after it (a mod may then rewrite the track, with core_track_edit).
 * UI task. (0.34; mods/core-ar2/eucbake.c) */
typedef void (*ev_euclid_bake_t)(int track, int after);

/* the step whose data the current pattern's track plays on step (a hit's,
 * in euclidean mode; stock's map), -1 none (no hit there, or out of
 * range). UI task. */
int core_euclid_data_step(int track, int step);

/* (core 0.37) ev_trig_vel: int32_t f(int32_t track, int32_t vel), the
 * velocity a sequencer trig plays, each handler given the one before's; in
 * the clock's interrupt. ev_param_block: void f(uint32_t pre), before
 * (pre 1) and after (pre 0) stock's per-block LFO pass over the tracks'
 * parameter words, in the audio interrupt. ev_analog_frame:
 * void f(uint32_t *frame), the analog voices' control frame (0x800063c0)
 * once a block, before stock sends it, in the audio interrupt; std1's
 * ev_voice_start and ev_voice_end say which track owns each voice.
 * core_track_words(t): track t's (0..12, 12 the FX track) 42 parameter
 * words as its trigs left them, after the p-locks and before the LFO (read
 * them in ev_param_block's pre 1), 0 for another t. */
const volatile uint16_t *core_track_words(int32_t t);

/* audio blocks: core_block in analog-rytm-mk2/load.h */

#endif
