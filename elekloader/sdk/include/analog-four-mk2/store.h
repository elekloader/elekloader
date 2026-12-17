/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.1: mod storage on the Analog Four MKII (docs/ADAPTING.md, "Mod
 * storage"; the design is core-ar2's). Declare each field in mod.json:
 *
 *     "storage": [{"sym": "my_accent", "scope": "track", "bits": 4}]
 *
 * and in C:
 *
 *     STORE_FIELD(my_accent);
 *     unsigned v = core_store_get(STORE(my_accent), live_pattern, track);
 *     core_store_set(STORE(my_accent), live_pattern, track, v + 1);
 *
 * Zero is the default: a field reads 0 in a new project, in one saved by
 * another layout, and after its scope was reset. From core-a4mk2 0.6 a field
 * declared with "init": N reads N there instead (docs/ADAPTING.md, "Mod
 * storage (core-ar2 0.2, Analog Rytm MKII)"); the bits keep value ^ N, and both calls take and give the value. Both calls mask
 * interrupts while they read or write the field: use them from any context,
 * the audio interrupt too.
 *
 * item and index, by scope (room per item: sound 32 bits; kit 128; global
 * 64; track and pattern the store's split):
 *   sound    the live sound (a kit's or the pool's)     index unused
 *   kit      the live kit                               index unused
 *   global   unused (0)                                 the slot, 0..3
 *   track    the live pattern                           the track, 0..5
 *   pattern  the live pattern                           index unused
 *   project  unused (0)                                 index unused
 */
#ifndef ELEKLOADER_A4_STORE_H
#define ELEKLOADER_A4_STORE_H

/* a field's descriptor: elekloader defines the field's symbol as its value */
#define STORE_FIELD(sym) extern char sym[]
#define STORE(sym) ((unsigned)(sym))

#define STORE_SCOPE(f) ((f) >> 28)            /* 1 sound .. 6 project */
#define STORE_BITS(f) ((f) >> 22 & 63)        /* 1..32 */
#define STORE_OFFSET(f) ((f) & 0xffff)        /* the first bit, most significant first (bits
                                                 16..21: the init's slot, from 0.6) */

#define STORE_SOUND 1
#define STORE_KIT 2
#define STORE_GLOBAL 3
#define STORE_TRACK 4
#define STORE_PATTERN 5
#define STORE_PROJECT 6

/* ev_project handlers: void f(int how, unsigned dropped), subscribed in
 * mod.json ({"event": "ev_project", "fn": ...}). how is CORE_PROJECT_NEW after
 * CREATE NEW or the project reset, CORE_PROJECT_LOADED after any project load
 * (at boot too); dropped has STORE_DROPPED(scope) set for each of
 * STORE_GLOBAL, STORE_TRACK, STORE_PATTERN and STORE_PROJECT that came in as
 * zeros (saved by another layout, or with no mods). */
#define CORE_PROJECT_NEW 0
#define CORE_PROJECT_LOADED 1
#define STORE_DROPPED(scope) (1u << (scope))

/* core-a4mk2 0.6: ev_project_save handlers: void f(unsigned pre, unsigned how),
 * subscribed in mod.json ({"event": "ev_project_save", "fn": ...}), called
 * around every whole save of the live project to a +Drive slot: pre 1 before
 * anything is written, pre 0 after. CORE_SAVE_KIND(how) is CORE_SAVE_SAME (a
 * save to the active slot: SAVE PROJECT), CORE_SAVE_OTHER (to another slot:
 * SAVE PROJECT AS, SAVE TO an empty slot, or a new project's first save) or
 * CORE_SAVE_NEW (the load job's new project for an empty slot, after
 * ev_project's CORE_PROJECT_NEW; no panel action on 1.56 reaches it); CORE_SAVE_SLOT(how) is the slot, 0..127 (the screen's
 * number less one; 255: none); CORE_SAVE_FAILED is set in the call after
 * when the slot was not written. A field set with core_store_set in the call
 * before is in the saved copy. Both calls come from the job stock starts for
 * the save, not from a UI tick: keep them short, start no load or save, and
 * leave slow work (MIDI, USB) to the next ev_tick. Don't call
 * core_project_edited from them: the save clears the modified mark after the
 * call before. (mods/core-a4mk2/README.md, "The project save (0.6)") */
#define CORE_SAVE_SAME 1
#define CORE_SAVE_OTHER 2
#define CORE_SAVE_NEW 3
#define CORE_SAVE_KIND(how) ((how) & 255)
#define CORE_SAVE_SLOT(how) ((how) >> 8 & 255)
#define CORE_SAVE_FAILED 0x10000u

/* core-a4mk2 0.12: ev_store_adopt handlers: void f(unsigned scope, void
 * *live, const unsigned char *src, unsigned id), subscribed in mod.json
 * ({"event": "ev_store_adopt", "fn": ...}), core-ar2 0.20's. Called for each
 * sound or kit that loads with a layout ID or generation this build does not
 * read, after core zeroed its fields and before anything reads them. scope
 * is STORE_SOUND or STORE_KIT; live is the live sound or kit, the item
 * core_store_get and core_store_set take; src the stored sound or kit it was
 * loaded from, read only (its mod bytes at mods/core-a4mk2/store.c's places);
 * id the layout ID src carries, 0 for none. A handler that recognises src's
 * layout sets its fields in live with core_store_set; every handler is
 * called. From the task doing the load, on every path: keep it short and
 * start no load or save. The fields reach storage with the item's next save,
 * which writes this build's ID. */
typedef void (*ev_store_adopt_fn)(unsigned scope, void *live, const unsigned char *src, unsigned id);

/* core-a4mk2 0.12: per-project layouts (core-ar2 0.24's; mods/core-a4mk2/
 * store.c, its "per-project state" comment), for a Drive Loader that gives
 * each project slot its own +Drive layout.
 * core_project_slot: the live project's slot, 0..127, or -1 (none); in
 *   ev_project already the slot just loaded.
 * core_project_layout_id: the layout ID the last loaded project image
 *   carried; 0 for none.
 * core_store_guard(1) / (0): the live project's saved mod data stays as
 *   saved while on; off writes the live layout's header into the stored
 *   project and starts the extension a guarded load left out, so extension
 *   fields take writes again. core_store_guarded: on or not.
 * core_store_guard_auto(1), from ev_boot_drive: a load of a project whose
 *   layout this build can't read turns the guard on before ev_project;
 *   its sounds and kits reach their mods through ev_store_adopt. */
extern int core_project_slot(void);
extern unsigned core_project_layout_id(void);
extern void core_store_guard(int on);
extern int core_store_guarded(void);
extern void core_store_guard_auto(int on);

unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);

/* core-a4mk2 0.14 (core-ar2 0.28's): an array field ("count": n in the
 * mod's "storage"; n elements of "bits" each, kept in the item's extension
 * record) is read and written an element at a time, index as for
 * core_store_get. An element past n reads the field's default and takes no
 * write. */
unsigned core_store_get_at(unsigned field, void *item, int index, unsigned element);
void core_store_set_at(unsigned field, void *item, int index, unsigned element, unsigned value);

/* core-a4mk2 0.14: a byte blob ("bytes": n in the mod's "storage", no
 * "bits") is copied out of its item's extension record or into it, n bytes
 * from byte at. Returns the bytes copied: 0 past the blob's end or while a
 * project loads; a read of an item that keeps no record gives zeros. Not
 * for an interrupt or the audio path. */
int core_store_read(unsigned field, void *item, int index, void *buf, unsigned at, unsigned n);
int core_store_write(unsigned field, void *item, int index, const void *buf, unsigned at, unsigned n);

/* core-a4mk2 0.14 stats, as core-ar2 0.28's (analog-rytm-mk2/store.h; weak
 * imports read 0 on an older core): core_ext_junk, core_ext_bad,
 * core_ext_last, core_ext_hf[3] and core_ext_hn[3].
 * core_ext_busy, set each UI tick, is 1 while changed sectors still wait
 * for the working copy and 0 once it is up to date. */
extern volatile unsigned core_ext_junk, core_ext_bad, core_ext_last, core_ext_hf[3], core_ext_hn[3];
extern volatile unsigned core_ext_busy;
/* core-a4mk2 0.14 save timers (stats): the last slot save's extension part
 * in ms and the data sectors it wrote, and the last whole-image serialize
 * (stock's project save into an image) in ms. */
extern volatile unsigned core_ext_save_ms, core_ext_wrote, core_ser_ms;

/* core-a4mk2 0.15 (cold blobs): a cold blob ("cold": true on
 * a project or global byte blob) goes through core_store_read and
 * core_store_write too, index naming the global slot; the copy goes to the
 * eMMC and waits for it: call them for a cold blob only from a task (ev_tick,
 * a mod's own). Stats (weak imports read 0 on an older core):
 * core_ext_cold_bad, the cold sectors whose footer failed;
 * core_ext_cold_last, 1 + the last load's cold result, as core_ext_last;
 * core_ext_cold_copied and core_ext_cold_ms, the data sectors the last save
 * wrote and how long that took (ms, to 32 s). */
extern volatile unsigned core_ext_cold_bad, core_ext_cold_last, core_ext_cold_copied, core_ext_cold_ms;

/* core-a4mk2 0.15, for a test's cleanup: cold area a (0..127 the slots',
 * 128 and 129 beside the working states) zeroed; 0 done, -1 not (a load
 * running, or a past 129). From a task; the live project's area cleared
 * keeps no cold data until the next load. */
int core_ext_cold_clear(unsigned a);

/* core-a4mk2 0.6: after a mod's own keys, encoders or settings change a field
 * of the live project, so that a project load asks first, as after a stock
 * edit. Any context; the mark is made on the next UI tick. Core calls it
 * itself for a mod page's knob and a lockable parameter's CC or NRPN. */
void core_project_edited(void);

#endif
