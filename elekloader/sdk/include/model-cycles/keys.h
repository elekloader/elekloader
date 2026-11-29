/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Model:Cycles and the Model:Samples (core-mc and core-ms 0.5, OS 1.13): the panel. The
 * key ids std1's ev_key passes, the encoders and the UI tick's rate (elekloader/sdk/include/std1.h;
 * docs/ADAPTING.md, "Events and std1 (core-mc and core-ms 0.5, Models)"). Both Models have the same panel and the same
 * numbers.
 *
 * The ids are the firmware's KeyEvent codes (KeyEvent::keyId, 0x4007240c on the Cycles). They are
 * named KEYID_*, since std1.h's KEY_* are ev_key's flags. The Models' panel driver in digiemu
 * (emu/modelboard.py) sends them, and each was seen there.
 */
#ifndef ELEKLOADER_MODELS_KEYS_H
#define ELEKLOADER_MODELS_KEYS_H

/* ---- rates ---- */
#define CORE_TICK_HZ 30                 /* ev_tick: the UI's 30 Hz compose check */

/* ---- keys ---- */
#define KEYID_FUNC 1                    /* FUNCTION */
#define KEYID_TRACK 2
#define KEYID_PATTERN 3
#define KEYID_RETRIG 4
#define KEYID_MACHINE 5                 /* the Cycles' MACHINE, the Samples' WAVE */
#define KEYID_LOOP 6                    /* LOOP / PUNCH */
#define KEYID_FLIP 7                    /* FLIP / GATE */
#define KEYID_LFO 8
#define KEYID_RECORD 9
#define KEYID_PLAY 10
#define KEYID_STOP 11
#define KEYID_BACK 12
#define KEYID_SETTINGS 13
#define KEYID_TEMPO 14
#define KEYID_PAGE 15
#define KEYID_STEP(n) (16 + (n))        /* the 16 trig keys, n = 0 (1) .. 15 (16) */
#define KEYID_PITCH_PUSH 32             /* the PITCH knob pushed */

/* ---- encoders: std1 counts them 0 to ENC_COUNT - 1 ----
 * The firmware's EncoderEvent numbers them 1..16; core passes that less one (ENC_FIRST is the firmware's
 * first). Each was seen in digiemu, turning each knob (its device files name them). ev_param_turn's knob is the
 * same number: the parameter knobs are ENC_PITCH .. ENC_DELAY_TIME. Where the Model:Samples' knob differs, its
 * name follows. ev_enc's delta is the driver's counts (one a detent in digiemu, ENC_COUNTS). */
#define ENC_FIRST 1
#define ENC_COUNT 16
#define ENC_LEVEL 0                     /* LEVEL / DATA */
#define ENC_PITCH 1
#define ENC_DECAY 2
#define ENC_COLOR 3                     /* Samples: SMPL START */
#define ENC_SHAPE 4                     /* Samples: SMPL LENGTH */
#define ENC_SWEEP 5                     /* Samples: CUTOFF */
#define ENC_CONTOUR 6                   /* Samples: RESONANCE */
#define ENC_DELAY_SEND 7
#define ENC_REVERB_SEND 8
#define ENC_LFO_SPEED 9
#define ENC_VOL_DIST 10
#define ENC_SWING 11                    /* Samples: SWING / NUDGE */
#define ENC_CHANCE 12                   /* Samples: CHANCE / COND */
#define ENC_REVERB_SIZE 13
#define ENC_DELAY_TIME 14
#define ENC_VOLUME 15
#define ENC_COUNTS 1

#endif
