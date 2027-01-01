/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Octatrack (core-ot 0.43): tracks and voices, as std1's events number them.
 * Tracks count from 0, the 8 audio tracks first, then the 8 MIDI tracks (8..15). The Octatrack has
 * one voice a track, so ev_voice_start's voice and track are the same, 0..7. std1's ev_param_turn and
 * ev_param_set are not mapped on the Octatrack (a parameter there is a pair, a page's descriptor and
 * a knob, not one id), so no parameter ids are named here. */
#ifndef ELEKLOADER_OT_PARAMS_H
#define ELEKLOADER_OT_PARAMS_H

#define TRACK_COUNT 16
#define TRACK_AUDIO(n) (n)              /* audio tracks 1..8 as n = 0..7 */
#define TRACK_MIDI(n) (8 + (n))         /* MIDI tracks 1..8 as n = 0..7 */
#define VOICE_COUNT 8

#endif
