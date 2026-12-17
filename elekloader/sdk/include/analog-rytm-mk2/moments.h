/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.11: moments and getters (docs/ADAPTING.md, "Moments
 * (core-ar2 0.11, Analog Rytm MKII)"). Events are subscribed in mod.json,
 * {"event": "ev_kit", "fn": "my_kit"}; calls are core's exports.
 */
#ifndef ELEKLOADER_AR2_MOMENTS_H
#define ELEKLOADER_AR2_MOMENTS_H

#include <stdint.h>

/* ev_sysex_in: int32_t f(const unsigned char *data, int32_t len, int32_t iface),
 * MIDI task, for every SysEx message in (from F0, not the universal F0 7E
 * ones) before stock and core's own pattern dump in. Return nonzero to take
 * it: no later handler, nor core, nor stock sees it. Keep it short: it runs
 * in the MIDI task, between messages. */

/* a whole MIDI message (a status byte first; a SysEx F0 .. F7 in one call)
 * out of USB, or nothing: 1 sent (or queued, from an interrupt), 0 not now
 * (USB not configured, a stock SysEx under way, stock's sender busy or its
 * buffer too full). It never waits, and messages leave in the order sent.
 * From a task it goes through stock's sender under its mutex. From an
 * interrupt it goes out at once (at level 5) when no task is in the sender
 * and nothing waits before it; otherwise into core's ring of 1024 bytes, at
 * most 128 a message, which the next sequencer tick or ev_tick sends. */
int core_midi_try_send(int len, const unsigned char *msg);
/* 1 while USB is on and the host has configured the MIDI port, else 0 (the
 * first thing core_midi_try_send checks). Any task or interrupt. */
int core_usb_midi_up(void);

/* core 0.15: DIN MIDI out and the track mutes */

/* DIN MIDI out: a whole message (1..256 bytes) into stock's DIN ring, now
 * or never: 1 when it went in, 0 when the ring had no room for it or the
 * MIDI OUT port is not a MIDI port (OUT PORT FUNC DIN24 or DIN48). Never
 * waits; any task or interrupt. Messages go out whole and in order, each
 * between two of stock's own (clock, notes). */
int core_midi_din_try_send(int len, const unsigned char *msg);
/* 1 while OUT PORT FUNC is MIDI (read at each ev_tick), else 0 */
int core_midi_din_up(void);

/* the track mutes, bit t for track t (0..12, 12 the FX track), as the mute
 * screens show them; core_set_track_mutes sets them as Overbridge's settings
 * write does (the engine and the screens follow, no MIDI goes out). UI
 * task. */
unsigned core_track_mutes(void);
void core_set_track_mutes(unsigned mask);

/* the UI's current kit (0..127), track (0..12, 12 the FX track) and pattern
 * (0..127), -1 for none; and their items for core_store_get/set: the live
 * kit, the current track's sound in it (0 on the FX track), the live
 * pattern (a track field's index is the track). UI task. */
int core_current_kit(void);
void *core_current_kit_item(void);
int core_current_track(void);
void *core_current_sound_item(void);
int core_current_pattern(void);
void *core_current_pattern_item(void);
/* live kit k (as edited) and live pattern p, 0..127 (0 out of range): the
 * items core_handle_fields passes for them, so a handle can be matched to a
 * kit or pattern by number. Any task. */
void *core_kit_item(int k);
void *core_pattern_item(int p);

/* the live project's name: 16 bytes, not always zero-terminated. At
 * ev_project_save's pre 1 of a SAVE AS it is already the new name. */
const char *core_project_name(void);

/* ev_kit: void f(int32_t kit, int32_t how), at the next ev_tick (UI task)
 *   CORE_KIT_SELECTED  the UI's current kit is now kit (the pattern's kit,
 *                      KIT menu LOAD, project load, CREATE NEW, boot); the
 *                      engine moves to it track by track, at each track's
 *                      next trig. A change of kit while stopped drops the
 *                      tracks' playing-trig mod locks (core_lock_value -1).
 *   CORE_KIT_PUSHED    kit's whole data went to the engine (RELOAD KIT,
 *                      project load, CREATE NEW, boot, a SysEx kit in);
 *                      kit -1 for data in no kit slot.
 *   CORE_KIT_SAVED     (core 0.36) the working kit was saved into kit's
 *                      saved copy: SAVE KIT, or a SysEx kit to a slot. In
 *                      the project in RAM: a project save puts it on +Drive.
 *   CORE_KIT_RELOADED  (core 0.36) kit's working copy was set back to its
 *                      saved copy (RELOAD KIT; a PUSHED of the kit follows);
 *                      kit -1: every kit's (the reload of all kits).
 * Several events of one kind and kit since the last tick are one; in a
 * tick, the select first, then saves, reloads and pushes. */
#define CORE_KIT_SELECTED 1
#define CORE_KIT_PUSHED 2
#define CORE_KIT_SAVED 3
#define CORE_KIT_RELOADED 4

/* (core 0.36) ev_machine_set: void f(uint32_t pre, void *sound,
 * int32_t machine, int32_t track), UI task, around stock's SRC machine
 * setter (0x400bd1ba), every route to a new SRC machine (the SRC page's
 * stepper and list, MIDI CC 15 and NRPN, a page's paste and clear,
 * Overbridge): pre 1 before it writes, pre 0 after. sound answers the live
 * sound item at its vtable +0x28; machine is the one asked for. Read the
 * sound after (pre 0): stock can return without writing. */

/* (core 0.36) ev_live_rec: int32_t f(int32_t track, int32_t note,
 * int32_t vel, int32_t step), where live recording (RECORD + PLAY) writes
 * a played trig into the current pattern, before stock writes it: track
 * 0..11, the note and velocity played, step the step it lands on (stock
 * clamps it to 0..63). Nonzero takes it: stock writes nothing, and the
 * handlers after it are not called. In the task that plays the trig. */

/* ev_project_slot: void f(int32_t slot, uint32_t how), at the next ev_tick,
 * for a +Drive slot written outside a project save (ev_project_save):
 *   CORE_SLOT_CLEARED  slot now holds a new, empty project: the project
 *                      manager's CLEAR or INIT NEW (or Transfer's clear);
 *                      CLEAR of the active slot leaves the live project
 *   CORE_SLOT_INIT     the live project initialized in place through the
 *                      slot clear (Transfer's, slot -1): ev_project 0 came
 *                      first; slot is the slot that was active, 255 for
 *                      none. LOAD PROJECT's CREATE NEW gives no slot event
 *   CORE_SLOT_PASTED   a copied project pasted into slot; (core-ar2 0.24)
 *                      CORE_SLOT_FROM(how) is the slot it was copied
 *                      from, 255 when unknown
 *   CORE_SLOT_RENAMED  (core 0.36) the project manager's RENAME of slot
 *   CORE_SLOT_DELETED  (core 0.36) the project manager's DELETE of slot
 * with CORE_SLOT_FAILED set when stock reported a failure. */
#define CORE_SLOT_CLEARED 1
#define CORE_SLOT_INIT 2
#define CORE_SLOT_PASTED 3
#define CORE_SLOT_RENAMED 4
#define CORE_SLOT_DELETED 5
#define CORE_SLOT_FAILED 0x10000
#define CORE_SLOT_KIND(how) ((how) & 255)
#define CORE_SLOT_FROM(how) ((how) >> 8 & 255)

/* every handle field's value in the live project ("handle": true in a
 * storage field's declaration; 0 is none): fn(field, item, index, value)
 * for each item whose handle is not 0, with core_store_get's item and index:
 * the 128 kits as edited, then as last saved (with their sounds), the 128
 * pool sounds, the 4 global slots, the 128 patterns and their tracks, the
 * project. UI task. */
void core_handle_fields(void (*fn)(unsigned field, void *item, int index, unsigned value));

#endif
