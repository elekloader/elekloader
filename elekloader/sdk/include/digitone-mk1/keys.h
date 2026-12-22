/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone mk1 and Digitone Keys (core-dn1 5.6, OS 1.43 and 1.44): the panel. The key ids
 * std1's ev_key passes, the encoders and the UI tick's rate (elekloader/sdk/include/std1.h;
 * mods/core-dn1/README.md, "Standard events (5.6)").
 *
 * The ids are the firmware's KeyEvent codes (+12), the same in both OS versions: the panel driver's
 * index -> id table (0x401a8d34), checked against each view's key handler and the emulator's panel
 * (core-dn1's menu.s uses the same ids). They are named KEYID_*, since std1.h's KEY_* are ev_key's
 * flags. The Digitone Keys' extra keys (63-73) are not named.
 */
#ifndef ELEKLOADER_DN1_KEYS_H
#define ELEKLOADER_DN1_KEYS_H

/* ---- rates ---- */
#define CORE_TICK_HZ 30                 /* ev_tick: the UI's compose check, about 30 a second */

/* ---- keys ---- */
#define KEYID_FUNC 1
#define KEYID_MIDI 2
#define KEYID_KEYBOARD 3
#define KEYID_PTN 4
#define KEYID_BANK 5
#define KEYID_SONG 6
#define KEYID_GLOBAL 7                  /* the SETTINGS key */
#define KEYID_VOICE 8
#define KEYID_TEMPO 9
#define KEYID_RECORD 10
#define KEYID_PLAY 11
#define KEYID_STOP 12
#define KEYID_YES 13
#define KEYID_NO 14
#define KEYID_UP 15
#define KEYID_DOWN 16
#define KEYID_LEFT 17
#define KEYID_RIGHT 18
#define KEYID_PAGE 19
#define KEYID_TRIG 20                   /* the page keys TRIG, SYN1, SYN2, FLTR, AMP, LFO: 20-25 */
#define KEYID_SYN1 21
#define KEYID_SYN2 22
#define KEYID_FLTR 23
#define KEYID_AMP 24
#define KEYID_LFO 25
#define KEYID_STEP(n) (26 + (n))        /* the 16 trig keys, n = 0..15 */
#define KEYID_TRACK(n) (42 + (n))       /* T1-T4, n = 0..3 */
#define KEYID_ENC_PUSH(e) (46 + (e))    /* an encoder's push, e = ENC_A..ENC_H */
#define KEYID_LEVEL_PUSH 54             /* the LEVEL/DATA knob's push */

/* ---- encoders: std1 counts them 0 to ENC_COUNT - 1 from the left ----
 * A..H are 0..7 (the EncoderEvent's 1..8). ev_enc's enc and ev_param_turn's knob are one of these. The
 * LEVEL/DATA knob is not reported yet: its EncoderEvent id is not confirmed. ev_enc's delta is in the
 * panel's counts, 4 a detent. */
#define ENC_COUNT 8
#define ENC_A 0
#define ENC_H 7

#endif
