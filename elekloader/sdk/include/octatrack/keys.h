/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Octatrack (core-ot 0.43, OS 1.40C, MKI and MKII): the panel. The key ids std1's ev_key
 * passes, the encoders and the UI tick's rate (elekloader/sdk/include/std1.h; docs/ADAPTING.md,
 * "std1 on the Octatrack (core-ot 0.43)").
 *
 * The ids are the firmware's key codes, core-ot's own ev_key's: the index of the key in the panel's
 * scan table (0..63). They are octabam's list (its docs/firmware/PANEL.md), each key probed alone in
 * its emulator; a static read of the key maps agrees except for the arrows, which it reads as LEFT
 * 0x20, RIGHT 0x21, UP 0x33, DOWN 0x34 (the probe's are below). Named KEYID_*, since std1.h's KEY_*
 * are ev_key's flags. KEYID_PROJ and KEYID_REC3 are the MKII's: the MKI has no REC3 key. */
#ifndef ELEKLOADER_OT_KEYS_H
#define ELEKLOADER_OT_KEYS_H

/* ---- rates ---- */
#define CORE_TICK_HZ 60                 /* ev_tick: the sys task's tick (its message 5) */

/* ---- keys ---- */
#define KEYID_TRIG(n) (n)               /* the 16 trig keys, n = 0 (1) .. 15 (16) */
#define KEYID_TRACK(n) (0x10 + (n))     /* TRACK 1-8, n = 0..7 */
#define KEYID_TEMPO 0x18
#define KEYID_SCENE_A 0x19
#define KEYID_SCENE_B 0x1a
#define KEYID_PAGE 0x1b
#define KEYID_PROJ 0x1c
#define KEYID_PART 0x1d
#define KEYID_AED 0x1e
#define KEYID_ARR 0x1f
#define KEYID_DOWN 0x20
#define KEYID_RIGHT 0x21
#define KEYID_SRC 0x22                  /* the page keys: SRC, AMP, LFO, FX1, FX2 */
#define KEYID_AMP 0x23
#define KEYID_LFO 0x24
#define KEYID_FX1 0x25
#define KEYID_FX2 0x26
#define KEYID_STOP 0x27
#define KEYID_PLAY 0x28
#define KEYID_RECORD 0x29
#define KEYID_CUE 0x2a
#define KEYID_REC1 0x2b
#define KEYID_REC2 0x2c
#define KEYID_FUNC 0x2d
#define KEYID_PTN 0x2e
#define KEYID_BANK 0x2f
#define KEYID_MIX 0x30
#define KEYID_YES 0x31
#define KEYID_NO 0x32
#define KEYID_UP 0x33
#define KEYID_LEFT 0x34
#define KEYID_MIDI 0x35
#define KEYID_REC3 0x36
#define KEYID_PUSH(e) (0x38 + (e))      /* a knob pushed, e an ENC_* below: A..F 0x38..0x3d, LEVEL 0x3e */

/* ---- encoders: std1 counts them 0 to ENC_COUNT - 1 ----
 * The firmware's encoder ids, as core-ot's ev_enc passes them: A..F are 0..5 and LEVEL is 6 (the CUE
 * layer's handler for id 6 is the cue level). delta is the panel's count for the message, positive
 * clockwise. The crossfader is not an encoder (core-ot's ev_crossfader). */
#define ENC_COUNT 7
#define ENC_A 0
#define ENC_F 5
#define ENC_LEVEL 6

#endif
