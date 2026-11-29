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

#endif
