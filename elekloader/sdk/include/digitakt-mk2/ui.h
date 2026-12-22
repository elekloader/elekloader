/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt II (core-dt2 1.3, OS 1.17): what std1's UI and storage events pass where std1
 * leaves it to each device. The Digitone mk1's numbers (digitone-mk1/ui.h) are kept: the II's
 * framework is the mk1's. */
#ifndef ELEKLOADER_DT2_UI_H
#define ELEKLOADER_DT2_UI_H

#include <stdint.h>

/* ev_mode(mode, old, new), compared at each tick in the UI task, so a mode set and cleared within one
 * tick (1/CORE_TICK_HZ) is not heard. 1..3 are the editor state's record bytes, old and new as the stock
 * stores them (0 off), at the Digitone mk1's numbers; MODE_SONG is the project's song mode, old and new 0
 * or 1 (a chain of patterns is not song mode). Mode 0 (MODE_TRIG_HELD on the Analogs) is not reported. */
#define MODE_GRID_REC 1                 /* RECORD: grid recording */
#define MODE_LIVE_REC 2                 /* RECORD + PLAY: live recording */
#define MODE_STEP_REC 3                 /* step recording: its setter also turns grid recording on and live
                                         * recording off */
#define MODE_SONG 4                     /* song mode (the Digitakt mk1's number) */
#define MODE_COUNT 5

/* ev_pattern(pre, pattern, how): pre 0 only, when the sequencer's active pattern changed (how
 * PATTERN_CHANGED), pattern 0..127 (A01 is 0), compared at each tick in the UI task; the requests (pre
 * 1) are not reported, and a handler's return is not used. */
#define PATTERN_CHANGED 0
#define PATTERN_NONE 0xffu

/* ev_clip(pre, c): pre 1 only, before a pattern's copy, paste or clear runs (the pattern view's FUNC +
 * RECORD / PLAY / STOP, the pattern select's, once for all its picks, and the PTN menu's CLEAR rows), never
 * pre 0. A handler's return is not used: the stock goes on. Other clipboards (tracks, pages, trigs,
 * parameter pages, sounds) are not reported. */
#define CLIP_PATTERN 0
#define CLIP_COPY 0
#define CLIP_PASTE 1
#define CLIP_CLEAR 2
#define CLIP_NONE 0xffu
struct core_clip {
    uint8_t kind;                       /* CLIP_PATTERN */
    uint8_t op;                         /* CLIP_COPY, CLIP_PASTE or CLIP_CLEAR */
    uint8_t track;                      /* CLIP_NONE */
    uint8_t slot;                       /* CLIP_NONE */
};

/* ev_mute(track, muted, scope): track 0..15, before the track's global mute (FUNC + a trig key, the
 * MIDI mute CCs) is set or cleared. A take is not honoured: the mute is set whatever a handler
 * returns. Pattern and song-row mutes are not reported. */
#define MUTE_SCOPE_GLOBAL 0

/* ev_view(op, container, view, 0): the view stack, in the UI task, before it changes; container is
 * the stack's. Reported: a push (VIEW_PUSH, also one stock then refuses), and a page key's replace as
 * a VIEW_POP of the old page and a VIEW_PUSH of the new. A view closed is not reported. The return
 * value is not used: a push cannot be taken here. */
#define VIEW_PUSH 0
#define VIEW_POP 2

/* ev_project(how, dropped): CORE_PROJECT_NEW after the working project was made a new one,
 * CORE_PROJECT_LOADED after a LOAD PROJECT that went through (and once at boot, for the project the
 * boot loaded). dropped is 0: no mod's data is dropped by a load (core's project data keeps its
 * own). */
#define CORE_PROJECT_NEW 0
#define CORE_PROJECT_LOADED 1

#endif
