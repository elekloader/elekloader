/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): the panel. The key ids std1's ev_key passes, the encoders
 * and the UI tick's rate (elekloader/sdk/include/std1.h; docs/ADAPTING.md, "Events and std1 (core-dt2 1.3
 * and core-dn2 0.6, Digitakt II and Digitone II)").
 *
 * The ids are the firmware's KeyEvent codes (+0x0c of the event), which are the panel's codes: the
 * firmware's own name table, indexed by them (0x401f3c34), names each one below. They are named KEYID_*,
 * since std1.h's KEY_* are ev_key's flags. The Digitakt II and the Digitone II share 1..49; 50 is
 * the Digitakt II's SAMPLING and the Digitone II's VOICE, and 51..54 are the Digitone II's only.
 */
#ifndef ELEKLOADER_DN2_KEYS_H
#define ELEKLOADER_DN2_KEYS_H

/* ---- rates ---- */
#define CORE_TICK_HZ 30                 /* ev_tick: the UI loop's compose check, as on the mk1s (not
                                         * measured on the II) */

/* ---- keys ---- */
#define KEYID_TRIG_PAGE 1               /* the page keys: TRIG */
#define KEYID_SRC 2
#define KEYID_FLTR 3
#define KEYID_AMP 4
#define KEYID_FX 5
#define KEYID_MOD 6                     /* MOD (LFO) */
#define KEYID_PRESET 7
#define KEYID_SETTINGS 8
#define KEYID_TEMPO 9
#define KEYID_YES 10
#define KEYID_UP 11
#define KEYID_NO 12
#define KEYID_LEFT 13
#define KEYID_DOWN 14
#define KEYID_RIGHT 15
#define KEYID_TRK 16
#define KEYID_FUNC 17
#define KEYID_KEYBOARD 18
#define KEYID_RECORD 19
#define KEYID_PLAY 20
#define KEYID_STOP 21
#define KEYID_PAGE 22
#define KEYID_PTN 23
#define KEYID_SONG 24
#define KEYID_STEP(n) (25 + (n))        /* the 16 trig keys, n = 0 (TRIG 1) .. 15 (TRIG 16) */
#define KEYID_ENC_PUSH(n) (41 + (n))    /* encoders A..H pushed, n = 0..7 */
#define KEYID_LEVEL_PUSH 49             /* the LEVEL/DATA knob pushed */
#define KEYID_VOICE 50
#define KEYID_ARP 51
#define KEYID_PLUS 52
#define KEYID_STACK 53
#define KEYID_MINUS 54

/* ---- encoders: std1 counts them 0 to ENC_COUNT - 1 ----
 * The firmware's EncoderEvent (+0x0c) numbers A..H 1..8 and LEVEL/DATA 9 (the decoder's table of
 * nine ids); core passes A..H less one, 0..7, as the Digitone mk1's does, and LEVEL/DATA's turns
 * are not reported. ev_enc's delta is the driver's detents (+0x10, signed, clamped to -30..30). */
#define ENC_FIRST 1
#define ENC_COUNT 8
#define ENC_COUNTS 1

#endif
