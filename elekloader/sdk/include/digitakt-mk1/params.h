/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1): tracks and voices, as std1's events number them
 * (elekloader/sdk/include/std1.h).
 *
 * Tracks count from 0, the 8 audio tracks first, then the 8 MIDI tracks (8..15) and the FX track
 * as 16, as core's own events number them (ev_midi_cc, ev_mute). The Digitakt has one voice a
 * track, so ev_voice_start's voice and track are the same, 0..7. std1's ev_param_set is not mapped
 * on the Digitakt yet (README), so no parameter ids are named here. */
#ifndef ELEKLOADER_DT1_PARAMS_H
#define ELEKLOADER_DT1_PARAMS_H

#define TRACK_COUNT 17
#define TRACK_AUDIO(n) (n)              /* audio tracks 1..8 as n = 0..7 */
#define TRACK_MIDI(n) (8 + (n))         /* MIDI tracks 1..8 as n = 0..7 */
#define TRACK_FX 16
#define VOICE_COUNT 8

#endif
