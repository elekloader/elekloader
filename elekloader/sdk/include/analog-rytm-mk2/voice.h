/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
 * Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
 * core-ar2 0.16: the silent-voice skip's switch (mods/core-ar2/idle.c,
 * mods/core-ar2/SKIPS.md, "The silent-voice skip (0.16)").
 *
 * The skip runs only when a mod asks for it and no mod holds it off:
 * core_voice_skip_want nonzero and core_voice_skip_hold 0. It is off at boot.
 * It changes the sound slightly (a silent voice's next note starts from its
 * power-on state), so the mod that offers it as a setting writes the user's
 * choice into core_voice_skip_want; nothing else writes it. A byte, read once
 * per slot per audio block, so any context may write it at any time.
 *
 * A mod that needs stock's exact render while it works (one that reads a
 * voice's machine state, or measures stock's load) calls
 * core_voice_skip_hold_add() when it starts and core_voice_skip_hold_release()
 * when it ends, once each: core_voice_skip_hold counts the holds. Each call is
 * one instruction, so any context may call them.
 *
 * Off by either path, a slot that was skipped gets its machine call again
 * from the next audio block, and its digital state still goes back to the
 * boot's at its next SYN trig.
 */
#ifndef ELEKLOADER_AR2_VOICE_H
#define ELEKLOADER_AR2_VOICE_H

#include <stdint.h>

extern volatile uint8_t core_voice_skip_want;
extern volatile uint32_t core_voice_skip_hold;
void core_voice_skip_hold_add(void);
void core_voice_skip_hold_release(void);

/* the audio blocks the skip has saved a machine call in, since boot */
extern volatile uint32_t core_voice_skips;

/* The sample-layer skip (0.16, mods/core-ar2/sample.s; README, "The
 * sample-layer skip (0.16)"): a slot whose sample layer is not playing and
 * whose filter history is zero no longer runs its resample, filter and output
 * stage. The sound is unchanged, bit for bit. Off at boot; it runs while
 * core_sample_skip_want is nonzero and core_voice_skip_hold is 0. The mod that
 * offers it as a setting writes the user's choice; nothing else writes it. A
 * byte, read once per slot per audio block, so any context may write it. */
extern volatile uint8_t core_sample_skip_want;

/* the slot-blocks the sample-layer skip has left out, since boot */
extern volatile uint32_t core_sample_skips;

/* ---- ev_sample_intake (0.23) ----
 * void f(uint32_t *masks), the audio interrupt, once per audio block, at the
 * render's call of the sample layer's trig intake (0x40121134; mods/core-ar2/SKIPS.md,
 * "The sample intake (0.23)"), after the track trig intake (so after
 * ev_voice_start and ev_voice_end) and before the voices' machine engines
 * and the sample player. Subscribe in mod.json,
 * {"event": "ev_sample_intake", "fn": "my_intake"}; ask for "core": "0.23".
 *   masks[CORE_INTAKE_START]  bit v: voice slot v (0..7) starts its sample
 *                             layer this block (its trig)
 *   masks[CORE_INTAKE_STOP]   bit v: voice slot v stops its sample layer
 *                             this block (stock's own stop)
 * Change them in place: clear a start bit and the sample does not start; set
 * a start bit and the slot starts as if it had a trig; set a stop bit and
 * stock stops the slot as it stops any sample. A start takes effect a block
 * later: stock sets the slot up in the next block (this block's start mask
 * becomes its last-block mask, 0x80005868), so to drop a trig clear its
 * start bit here; muting this block (core_sample_mute) doesn't drop it.
 * Bits above 7 are stock's: leave them. Handlers run in `order`, each
 * seeing what the ones before it changed, and what the last leaves is what
 * stock acts on, in both of its routines (0x4011c1e0 for voice 0,
 * 0x4011c6b8 for 1..7). With no handler the site is stock's call. Keep it
 * short: no firmware calls, nothing that waits. Leave MACSR and the MAC
 * accumulators as you found them: the sample player after the site runs
 * in stock's MAC mode and core doesn't save them. */
#define CORE_INTAKE_START 0
#define CORE_INTAKE_STOP 1

/* ---- the sample-layer mute (0.23) ----
 * core_sample_mute[v] nonzero: in this block, voice slot v's sample layer
 * is silent whatever stock plays there, whatever core_sample_skip_want and
 * core_voice_skip_hold say (mods/core-ar2/SKIPS.md, "The sample-layer mute
 * (0.23)"). Core stops the slot (its playing flag), clears its filter
 * history and leaves out its resample, filter and output stage, so the
 * output is zeros from that block: a hard cut, no fade. It changes the
 * sound; it is a mod's decision, not a skip.
 * The rule, so that several mods compose:
 *   - store 1, a plain byte store, in every block the slot should stay
 *     muted, from the audio interrupt before the sample player: in an
 *     ev_sample_intake handler or a machine's engine;
 *   - core clears the byte once the sample player has used it, so a slot
 *     no mod stores 1 for is unmuted in the next block;
 *   - never store 0, and never read-modify-write it.
 * After an unmute the slot stays silent until its next trig. */
extern volatile uint8_t core_sample_mute[8];

/* the slot-blocks the mute has silenced, since boot */
extern volatile uint32_t core_sample_mutes;

/* ---- the trig-intake veto (0.38) ----
 * core_trig_veto[t] nonzero: track t's trigs and releases never reach the
 * voices (mods/core-ar2/stdvoice.s). At the audio interrupt's trig intake
 * (0x40121090) the track is passed over: it takes no voice, so the track
 * sharing its voice (RS-CP, MT-HT, CH-OH, CY-CB) may take it in the same
 * block and is never cut by it; its sample layer does not start; its
 * release does not end the voice's envelope, whoever owns the voice;
 * ev_voice_start and ev_voice_end do not run for it. Everything before the
 * intake is stock's: the sequencer, p-locks, TRK SEND MIDI's note
 * (ev_seq_midi), core_trig_step. A vetoed trig is dropped, not deferred.
 * Tracks 0..11 (BD..CB); the FX track has no voice.
 * The rule, so that several mods compose: each mod owns one bit (a
 * CORE_VETO_ bit below, or another agreed one) and sets and clears only
 * that bit, with core_trig_veto_set and core_trig_veto_clear (one bset or
 * bclr, so any context, the audio interrupt included, may call them).
 * Set it before the track's next trig: a voice the track took before stays
 * the track's until its partner takes it or a trig after the veto lifts. A
 * byte read only when a trig or release reaches the intake: nothing per
 * block. Ask for "core": "0.38". */
extern volatile uint8_t core_trig_veto[12];
#define CORE_VETO_MACHINE 0x01                  /* a machine that never sounds on the voice (a MIDI machine) */
#define CORE_VETO_LEGATO 0x02                   /* a legato note: the voice plays on, no retrig */
#define CORE_VETO_LINK 0x04                     /* a track whose voice another track plays */

static inline void core_trig_veto_set(unsigned track, unsigned bit)
{
    if (track < 12)
        __asm__ volatile("bset %0,(%1)" : : "d"(__builtin_ctz(bit) & 7), "a"(&core_trig_veto[track]) : "memory");
}

static inline void core_trig_veto_clear(unsigned track, unsigned bit)
{
    if (track < 12)
        __asm__ volatile("bclr %0,(%1)" : : "d"(__builtin_ctz(bit) & 7), "a"(&core_trig_veto[track]) : "memory");
}

#endif
