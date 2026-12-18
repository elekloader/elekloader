/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Model:Cycles and the Model:Samples (core-mc and core-ms 0.5): what std1's UI,
 * sequencer and storage events pass where std1 leaves it to each device (mods/core-mc/std.c;
 * docs/ADAPTING.md, "Events and std1 (core-mc and core-ms 0.5, Models)"). The Digitakt mk1's numbers are kept where the Models have the
 * same thing.
 *
 * Core's events at these moments run before the change and cannot stop it, so ev_view and ev_mute
 * are reported and their handlers' return values are not used: nothing is taken. */
#ifndef ELEKLOADER_MODELS_UI_H
#define ELEKLOADER_MODELS_UI_H

#include <stdint.h>

/* ev_mute(track, muted, scope): track 0..5, before the mute changes; the Models have one set of
 * mutes (FUNC + a trig key, and the MIDI mute CCs) */
#define MUTE_SCOPE_GLOBAL 0

/* ev_view(op, container, a, b): core's ev_view, before the main view stack changes, in the UI
 * task: push (a = &the new view, b the routine's flag), replace (a = &old, b = &new), pop (a and b
 * are not the routine's). */
#define VIEW_PUSH 0
#define VIEW_REPLACE 1
#define VIEW_POP 2

/* ev_pattern(pre, pattern, how): pre 0 only, when the sequencer took up another pattern (pattern
 * 0..95, A01 0: one chosen while stopped, or a queued one at the end of the current one), in the
 * UI task at the next tick; the requests (pre 1) are not reported. */
#define PATTERN_CHANGED 0
#define PATTERN_NONE 0xffu

/* ev_project(how, dropped): CORE_PROJECT_NEW after the working project was made a new one,
 * CORE_PROJECT_LOADED after a LOAD PROJECT that went through (and once at boot, for the project
 * the boot loaded). dropped is 0: core keeps no mod storage on the Models. */
#define CORE_PROJECT_NEW 0
#define CORE_PROJECT_LOADED 1

/* ev_mode(mode, old, new): the two recording modes the Models have, bytes of the UI state (the
 * object the getter 0x400cf9a8 keeps at 0x40fe4218; Model:Samples 0x400cb676, 0x40dc199c), old and
 * new 0 off, 1 on, the numbers the Rytm and the A4 give them. Compared at each tick in the UI
 * task, so a mode set and cleared within one tick (1/CORE_TICK_HZ) is not heard. The Models have
 * no song mode, step recording or other mode core reports. */
#define MODE_GRID_REC 1                 /* RECORD: grid recording, as stock reads it (+0x166 while
                                         * +0x165 allows it; its setter 0x4006b9f6) */
#define MODE_LIVE_REC 2                 /* RECORD + PLAY: live recording (+0x167; 0x4006ba90) */
#define MODE_COUNT 3

/* ev_clip(pre, c): pre 1 before the stock's routine, in the UI task: a handler's nonzero takes it
 * (stock does nothing and shows nothing; no later handler is asked and no pre 0 comes); pre 0
 * after it, only when it acted (it returned true, or a count above 0; a sound copy always). Each
 * comes once per pattern a PATTERN-held selection copies, pastes or clears. An undo (a paste or
 * a clear again, when stock's one-step history undoes the last) brings neither. */
#define CLIP_PATTERN 0                  /* a pattern and its kit: FUNC + RECORD / STOP / PLAY, PATTERN
                                         * held + trigs, SETTINGS > PATTERN > CLEAR (whole, sound or
                                         * sequence: each a CLEAR); slot the pattern 0..95 */
#define CLIP_TRACK 1                    /* the active track's sequence, in grid recording */
#define CLIP_SOUND 3                    /* a track's sound: TRACK held + FUNC + RECORD / STOP / PLAY */
#define CLIP_PAGE 6                     /* the active track's sequencer page: PAGE held, grid recording */
#define CLIP_TRIGS 7                    /* the held trigs, in grid recording: copy and paste only
                                         * (FUNC + STOP clears their locks, not reported) */
#define CLIP_COPY 0
#define CLIP_PASTE 1
#define CLIP_CLEAR 2
#define CLIP_NONE 0xffu
struct core_clip {
    uint8_t kind;                       /* CLIP_PATTERN .. CLIP_TRIGS */
    uint8_t op;                         /* CLIP_COPY, CLIP_PASTE or CLIP_CLEAR */
    uint8_t track;                      /* 0..5 (params.h), the active track for CLIP_TRACK, _PAGE
                                         * and _TRIGS; CLIP_PATTERN: CLIP_NONE */
    uint8_t slot;                       /* CLIP_PATTERN: the pattern 0..95 (A01 0); else CLIP_NONE */
};

#endif
