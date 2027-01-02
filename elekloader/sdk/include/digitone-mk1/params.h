/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone mk1 (core-dn1 5.6, OS 1.43 and 1.44): tracks and parameters, as std1's events
 * number them (elekloader/sdk/include/std1.h).
 *
 * Tracks count from 0, the synth tracks first, then the MIDI tracks (ev_mute's 0-7; ev_param_set reports
 * the synth tracks only). */
#ifndef ELEKLOADER_DN1_PARAMS_H
#define ELEKLOADER_DN1_PARAMS_H

#define TRACK_COUNT 8
#define TRACK_SYNTH(n) (n)              /* T1..T4 as n = 0..3 */
#define TRACK_MIDI(n) (4 + (n))         /* the MIDI tracks 1..4 as n = 0..3 */

/* Parameter ids are the firmware's (fw_params' index, 60 bytes a record), as the pages, ev_param_turn and
 * ev_param_set use them: stock's 0..PARAM_STOCK_LAST, the mods' own (core3.h's core_params)
 * PARAM_MOD_FIRST..PARAM_MOD_LAST. ev_param_set's value is the sound slot's, 8.8. */
#define PARAM_STOCK_LAST 181
#define PARAM_MOD_FIRST 182
#define PARAM_MOD_LAST 191

#endif
