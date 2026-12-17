/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1): tracks and voices, as std1's events number them
 * (elekloader/sdk/include/std1.h).
 *
 * Tracks count from 0, the 8 audio tracks first, then the 8 MIDI tracks (8..15) and the FX track
 * as 16, as core's own events number them (ev_midi_cc, ev_mute). The Digitakt has one voice a
 * track, so ev_voice_start's and ev_voice_end's voice is the track, 0..7.
 *
 * Parameter ids (ev_param_turn's and ev_param_set's id) are the firmware's: the index of the stock
 * parameter table's records (164 of 0x34 bytes; 0..5 and 11..14 are fillers), the same on 1.53 and
 * 1.54. machine-pages adds 164..170 (its SRC extras) and raises the firmware's limit to them. FUNC
 * held turns a knob's other parameter, so the id differs, not the step. ev_param_turn's delta and
 * ev_param_set's value are 8.8, the sound's own units. */
#ifndef ELEKLOADER_DT1_PARAMS_H
#define ELEKLOADER_DT1_PARAMS_H

#define TRACK_COUNT 17
#define TRACK_AUDIO(n) (n)              /* audio tracks 1..8 as n = 0..7 */
#define TRACK_MIDI(n) (8 + (n))         /* MIDI tracks 1..8 as n = 0..7 */
#define TRACK_FX 16
#define VOICE_COUNT 8

#define PARAM_STOCK_LAST 163
#define PARAM_MP_FIRST 164              /* machine-pages' extras, with it only */
#define PARAM_LAST 170

#endif
