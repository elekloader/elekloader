/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): what std1's UI and storage events pass where std1
 * leaves it to each device. The Digitone mk1's numbers (digitone-mk1/ui.h) are kept: the II's
 * framework is the mk1's. */
#ifndef ELEKLOADER_DN2_UI_H
#define ELEKLOADER_DN2_UI_H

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
