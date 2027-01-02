/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1): what std1's UI, sequencer and storage events pass where
 * std1 leaves it to each device (mods/core/std.c; README, "Standard events (5.1)"). The Rytm's
 * and the A4's numbers are kept where the Digitakt has the same thing.
 *
 * On the Digitakt, core 5.0's events at these moments run before the change and cannot stop it,
 * so ev_view, ev_mute and ev_clip are reported and their handlers' return values are not used:
 * nothing is taken. */
#ifndef ELEKLOADER_DT1_UI_H
#define ELEKLOADER_DT1_UI_H

#include <stdint.h>

/* ev_mode(mode, old, new), old and new 0 or 1. Only song mode so far, from core 5.0's
 * ev_song_mode (the UI task), when it changes. 0..3 are the A4's and the Rytm's modes (trig held,
 * grid, live and step recording): not reported on the Digitakt yet. */
#define MODE_SONG 4
#define MODE_COUNT 5

/* ev_mute(track, muted, scope): track 0..15 (params.h), before the mute changes; scope says which
 * mutes, as core 5.0's ev_mute's `where` */
#define MUTE_SCOPE_GLOBAL 0             /* FUNC + a trig key: the global mutes */
#define MUTE_SCOPE_PATTERN 1            /* "Pattern mutes" mode (FUNC + BANK twice) */
#define MUTE_SCOPE_SONG_ROW 2           /* a song row's mutes */

/* ev_clip(pre, c): pre 1 only, before the stock's op (core 5.0's ev_clip_op); never pre 0. A
 * paste the boot runs is not reported. */
#define CLIP_PATTERN 0                  /* FUNC + RECORD / STOP / PLAY on the pattern: copy, paste,
                                         * clear (or the held trig's step: the same ops) */
#define CLIP_SOUND 3                    /* TRK held + FUNC + RECORD / STOP / PLAY on the SRC page:
                                         * a track's sound (track 0..7), a MIDI track's settings
                                         * (8..15) or the FX track's (16) */
#define CLIP_COPY 0
#define CLIP_PASTE 1
#define CLIP_CLEAR 2
#define CLIP_NONE 0xffu
struct core_clip {
    uint8_t kind;                       /* CLIP_PATTERN or CLIP_SOUND */
    uint8_t op;                         /* CLIP_COPY, CLIP_PASTE or CLIP_CLEAR */
    uint8_t track;                      /* CLIP_SOUND: params.h's track; else CLIP_NONE */
    uint8_t slot;                       /* CLIP_NONE */
};

/* ev_view(op, container, a, b): core 5.0's ev_view, before the main view stack changes, in the
 * UI task: push (a = &the new view, b nonzero: views of the same name close first), replace (the
 * page keys: a = &old, b = &new), pop (NO, FUNC release: a and b are not the routine's). */
#define VIEW_PUSH 0
#define VIEW_REPLACE 1
#define VIEW_POP 2

/* ev_pattern(pre, pattern, how): pre 0 only, when the sequencer took up another pattern
 * (pattern 0..127, A01 0), in the UI task at the next tick; the requests (pre 1) are not reported
 * yet. */
#define PATTERN_CHANGED 0
#define PATTERN_NONE 0xffu

/* ev_project(how, dropped): CORE_PROJECT_NEW after the working project was made a new one,
 * CORE_PROJECT_LOADED after a load that went through (and once at boot, for the project the boot
 * loaded). dropped is 0: core keeps no mod storage on the Digitakt. */
#define CORE_PROJECT_NEW 0
#define CORE_PROJECT_LOADED 1

#endif
