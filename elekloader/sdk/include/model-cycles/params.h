/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Model:Cycles and the Model:Samples (core-mc and core-ms 0.5): tracks, voices and
 * parameters, as std1's events number them (elekloader/sdk/include/std1.h).
 *
 * Six tracks, 0..5, one voice each: ev_voice_start's voice and track are the same. ev_param_turn's
 * and ev_param_set's id is the index into the firmware's parameter table, 0x38 bytes a row: the
 * Model:Cycles' 76 rows at 0x4010dce0, the Model:Samples' 50 at 0x40109048; ids 0..23 are the same
 * on both (23 is SWING). ev_param_set's value is the stock's 8.8 (127.0 = 32512). */
#ifndef ELEKLOADER_MODELS_PARAMS_H
#define ELEKLOADER_MODELS_PARAMS_H

#define TRACK_COUNT 6
#define VOICE_COUNT 6
#define PARAM_COUNT 76                  /* the Cycles'; the Samples' ids stop at 49 */
#define PARAM_COUNT_MC 76
#define PARAM_COUNT_MS 50
#define PARAM_SWING 23

#endif
