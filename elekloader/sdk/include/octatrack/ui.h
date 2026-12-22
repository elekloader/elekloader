/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Octatrack (core-ot 0.43): what std1's UI, sequencer and storage events pass where std1
 * leaves it to each device (mods/core-ot/std.c; docs/ADAPTING.md, "std1 on the Octatrack").
 *
 * ev_view, ev_mute and ev_mode are reported after the change on the Octatrack, so their handlers'
 * return values are not used: nothing is taken. ev_clip is core-ot's own (pre 1 may refuse a PASTE
 * or an UNDO stock asked for). */
#ifndef ELEKLOADER_OT_UI_H
#define ELEKLOADER_OT_UI_H

#include <stdint.h>

/* ev_mode(mode, old, new), old and new 0 or 1: ARRANGEMENT (the Octatrack's song mode), in the UI
 * task at the first tick after it was entered or left. 0..3 are the A4's and the Rytm's modes: not
 * reported on the Octatrack. */
#define MODE_SONG 4
#define MODE_COUNT 5

/* ev_mute(track, muted, scope): an audio track's mute (track 0..7: the live audio mute word's bits
 * 16-23, which the panel's mute toggles), in the UI task at the first tick after it changed. The MIDI
 * tracks' mutes are not reported yet. */
#define MUTE_SCOPE_GLOBAL 0

/* ev_clip(pre, c): core-ot's ev_clip, the same call: a pattern or an audio track of the current bank
 * between the bank and the clipboard or the undo buffer, in the UI task; pre 1 before (nonzero refuses
 * a PASTE or an UNDO stock asked for), 0 after. The layout is core-ot's struct ot_clip (core.h). */
#define CLIP_PATTERN 0
#define CLIP_TRACK 1
#define CLIP_COPY 0
#define CLIP_SNAPSHOT 1
#define CLIP_PASTE 2
#define CLIP_UNDO 3
#define CLIP_NONE 0xffu
struct core_clip {
    uint8_t what;                       /* CLIP_PATTERN or CLIP_TRACK */
    uint8_t how;                        /* CLIP_COPY .. CLIP_UNDO */
    uint8_t bank;                       /* 0-15 */
    uint8_t pattern;                    /* 0-15 */
    uint8_t track;                      /* 0-7; CLIP_NONE for a pattern */
    uint8_t op;                         /* stock's undo number (core.h, struct ot_clip) */
    uint8_t pad[2];
    void *buf;                          /* the clipboard or the undo buffer */
};

/* ev_view(op, container, a, b): the Octatrack has no view stack; a menu, a page's SETUP, a list, a
 * popup or a message box is a window. VIEW_PUSH: a window was created (a = the window, b = its level);
 * VIEW_POP: a window is about to be destroyed (a = the window, b = its holder). In the UI task;
 * container is 0. It is core-ot's ev_window, after the creation: a push cannot be refused. */
#define VIEW_PUSH 0
#define VIEW_REPLACE 1                  /* not reported on the Octatrack */
#define VIEW_POP 2

/* ev_pattern(pre, pattern, how): pattern = bank * 16 + pattern (A01 0 .. P16 255).
 * pre 1: a pick (PTN + TRIG, the BANK window, a MIDI program change; also STOP and the loads), from
 *        core-ot's ev_pattern_select, in the task that picked it; how PATTERN_QUEUED while the
 *        sequencer plays, else PATTERN_NOW. Nonzero refuses the three user picks; the others only
 *        watch.
 * pre 0: the sequencer's playing bank and pattern changed, in the UI task at the first tick after;
 *        how PATTERN_CHANGED. */
#define PATTERN_CHANGED 0
#define PATTERN_NOW 1
#define PATTERN_QUEUED 2
#define PATTERN_NONE 0xffu

/* ev_project(how, dropped): core-ot's ev_project, the same call (octatrack/core.h). */
#ifndef CORE_PROJECT_NEW
#define CORE_PROJECT_NEW 0
#define CORE_PROJECT_LOADED 1
#endif

#endif
