/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone mk1 (core-dn1 5.6, OS 1.43 and 1.44): what std1's UI events pass. std1 leaves
 * modes, mute scopes and views to each device; the numbers follow core-a4mk2's and core-ar2's
 * (analog-four-mk2/ui.h) where the Digitone has the same thing. */
#ifndef ELEKLOADER_DN1_UI_H
#define ELEKLOADER_DN1_UI_H

/* ev_mode(mode, old, new): the editor state's mode bytes, old and new as stock stores them (0 off), at the
 * A4's and the Rytm's offsets. Compared at each tick, so a mode set and cleared within one tick
 * (1/CORE_TICK_HZ) is not heard. Mode 0 (MODE_TRIG_HELD on the Analogs) is not reported here. */
#define MODE_GRID_REC 1                 /* RECORD: grid recording (+0x168) */
#define MODE_LIVE_REC 2                 /* RECORD + PLAY: live recording (+0x169) */
#define MODE_STEP_REC 3                 /* RECORD + STOP: step recording (+0x16a); its setter also turns
                                         * grid recording on and live recording off */
#define MODE_COUNT 4

/* ev_mute(track, muted, scope): track 0..7 (params.h), before the mute is set or cleared. A take is not
 * honoured on the Digitone: the mute is set whatever a handler returns. */
#define MUTE_SCOPE_GLOBAL 0             /* FUNC + a track key, core_mute_set */
#define MUTE_SCOPE_PATTERN 1            /* quick mute in "Pattern mutes" mode */
#define MUTE_SCOPE_SONG_ROW 2           /* a song row's mutes */

/* ev_view(op, container, view, 0): the view stack, in the UI task, before it changes; container is the
 * stack's (MainScreen + 0x40 for the main one). Reported: a push (VIEW_PUSH, also one stock then refuses:
 * a view already there, or the same-name toggle), and a page key's replace as a VIEW_POP of the old page
 * and a VIEW_PUSH of the new. A view closed (NO, a key again) is not reported. The return value is not
 * used: a push cannot be taken here. */
#define VIEW_PUSH 0
#define VIEW_POP 2

/* ev_pattern(pre, pattern, how): pre 0 only so far, when the playing pattern changed (how
 * PATTERN_CHANGED), pattern 0..127 (A01 is 0), compared at each tick in the UI task; the requests (pre 1)
 * are not reported yet. */
#define PATTERN_CHANGED 0
#define PATTERN_NONE 0xffu

#endif
