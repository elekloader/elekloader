/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): tracks and parameters, as std1's events number them.
 *
 * Tracks count from 0: the 16 tracks (ev_mute's, ev_voice_start's and ev_param_set's track).
 *
 * Parameter ids are the firmware's: the index of its parameter records (60 bytes each), as the pages,
 * ev_param_turn and ev_param_set use them, 0..PARAM_LAST. ev_param_set's value is the page's, 8.8, as the
 * stock's setter takes it; ev_param_turn's delta the step the stock would add, 8.8.
 */
#ifndef ELEKLOADER_DN2_PARAMS_H
#define ELEKLOADER_DN2_PARAMS_H

#define TRACK_COUNT 16
#define PARAM_LAST 320

#endif
