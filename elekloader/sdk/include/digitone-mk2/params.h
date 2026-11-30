/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): tracks and parameters, as std1's events number them.
 *
 * Tracks count from 0: the 16 tracks (ev_mute's and ev_voice_start's track). std1's ev_param_set is not
 * mapped on the II: core's native ev_param_set has the setter's own arguments, and the meanings of the
 * last two are not settled there (core.h). No list of parameter ids is given yet.
 */
#ifndef ELEKLOADER_DN2_PARAMS_H
#define ELEKLOADER_DN2_PARAMS_H

#define TRACK_COUNT 16

#endif
