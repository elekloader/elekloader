/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1, OS 1.53 and 1.54): the panel. The key ids std1's ev_key
 * passes, the encoders and the UI tick's rate (elekloader/sdk/include/std1.h; mods/core/README.md,
 * "Standard events (5.1)").
 *
 * The ids are the firmware's KeyEvent codes, the same in 1.53 and 1.54. They are named KEYID_*,
 * since std1.h's KEY_* are ev_key's flags. Each was seen in the emulator (digikit) with a probe that
 * logged every key (notes: dt1-re/G2-input.md); core's Mod Menu (mods/core/menu.s) relies on FUNC,
 * PLAY, STOP, YES, NO, the arrows, the page keys and the trig keys.
 */
#ifndef ELEKLOADER_DT1_KEYS_H
#define ELEKLOADER_DT1_KEYS_H

/* ---- rates ---- */
#define CORE_TICK_HZ 30                 /* ev_tick: the UI's 30 Hz compose check */

/* ---- keys ---- */
#define KEYID_FUNC 1
#define KEYID_TRK 2
#define KEYID_PTN 3
#define KEYID_BANK 4
#define KEYID_SONG 5                    /* SONG MODE */
#define KEYID_SETTINGS 6
#define KEYID_SAMPLING 7
#define KEYID_TEMPO 8
#define KEYID_RECORD 9
#define KEYID_PLAY 10
#define KEYID_STOP 11
#define KEYID_YES 12
#define KEYID_NO 13
#define KEYID_UP 14
#define KEYID_DOWN 15
#define KEYID_LEFT 16
#define KEYID_RIGHT 17
#define KEYID_PAGE 18
#define KEYID_TRIG 19                   /* the page keys: TRIG, SRC, FLTR, AMP, LFO */
#define KEYID_SRC 20
#define KEYID_FLTR 21
#define KEYID_AMP 22
#define KEYID_LFO 23
#define KEYID_STEP(n) (24 + (n))        /* the 16 trig keys, n = 0 (1) .. 15 (16) */
#define KEYID_PUSH(e) (40 + (e))        /* a knob pushed, e an ENC_* below: A..H 40..47, LEVEL 48 */

/* ---- encoders: std1 counts them 0 to ENC_COUNT - 1 ----
 * A..H are 0..7 and LEVEL / DATA is 8: the firmware's EncoderEvent numbers them 1..9 (A..H, then
 * LEVEL), and core passes that less one, as the Rytm's core does. ev_enc's delta is the driver's,
 * the counts one knob sent in a 4-tick window (clamped to -30..30); the emulator sends 4 counts a
 * detent, which is ENC_COUNTS. */
#define ENC_COUNT 9
#define ENC_A 0
#define ENC_H 7
#define ENC_LEVEL 8
#define ENC_COUNTS 4

#endif
