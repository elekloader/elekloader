/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.2 and 0.3: mod storage (docs/ADAPTING.md, "Mod storage
 * (core-ar2 0.2, Analog Rytm MKII)"). Declare each field in mod.json:
 *
 *     "storage": [{"sym": "my_accent", "scope": "track", "bits": 4}]
 *
 * and in C:
 *
 *     STORE_FIELD(my_accent);
 *     unsigned v = core_store_get(STORE(my_accent), live_pattern, track);
 *     core_store_set(STORE(my_accent), live_pattern, track, v + 1);
 *
 * A field reads its default where its bits are zero: in a new project, in one
 * saved by another layout, and after its scope was reset. The default is 0,
 * or from core-ar2 0.10 the field's "init" in mod.json ("init": 127): core
 * keeps value ^ init, so the value read and written is the field's own. Both
 * calls mask
 * interrupts while they read or write the field: use them from any context,
 * the audio interrupt too.
 *
 * item and index, by scope (room per item: sound 56 bits with core 0.3, 24
 * with 0.2; kit 64; global 40; track and pattern the store's split):
 *   sound    the live sound (a kit's or the pool's)     index unused
 *   kit      the live kit                               index unused
 *   global   unused (0)                                 the slot, 0..3
 *   track    the live pattern                           the track, 0..12
 *   pattern  the live pattern                           index unused
 *   project  unused (0)                                 index unused
 */
#ifndef ELEKLOADER_AR2_STORE_H
#define ELEKLOADER_AR2_STORE_H

/* a field's descriptor: elekloader defines the field's symbol as its value */
#define STORE_FIELD(sym) extern char sym[]
#define STORE(sym) ((unsigned)(sym))

#define STORE_SCOPE(f) ((f) >> 28)            /* 1 sound .. 6 project */
#define STORE_BITS(f) ((f) >> 22 & 63)        /* 1..32 */
#define STORE_INIT_SLOT(f) ((f) >> 16 & 63)   /* core-ar2 0.10: its slot in core_field_inits, 0 for none */
#define STORE_OFFSET(f) ((f) & 0xffff)        /* the first bit, most significant first */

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

/* core-ar2 0.10: ev_project_save handlers: void f(unsigned pre, unsigned how),
 * subscribed in mod.json ({"event": "ev_project_save", "fn": ...}), called
 * around every whole save of the live project to a +Drive slot: pre 1 before
 * anything is written, pre 0 after. CORE_SAVE_KIND(how) is CORE_SAVE_SAME (a
 * save to the active slot: SAVE PROJECT), CORE_SAVE_OTHER (to another slot:
 * SAVE PROJECT AS, or a new project's first save) or CORE_SAVE_NEW (LOAD of
 * an empty slot, which writes the new project there after ev_project's
 * CORE_PROJECT_NEW); CORE_SAVE_SLOT(how) is the slot, 0..127 (the screen's\n * number less one; 255: none);
 * CORE_SAVE_FAILED is set in the call after when the slot was not written.
 * A field set with core_store_set in the call before is in the saved copy.
 * Both calls come from the job stock starts for the save ("Project Save", or
 * "Project Load" for CORE_SAVE_NEW), not from a UI tick: keep
 * them short, start no load or save, and leave slow work (MIDI, USB) to the
 * next ev_tick. Don't call core_project_edited from them: the save clears
 * the modified mark after the call before. */
#define CORE_SAVE_SAME 1
#define CORE_SAVE_OTHER 2
#define CORE_SAVE_NEW 3
#define CORE_SAVE_KIND(how) ((how) & 255)
#define CORE_SAVE_SLOT(how) ((how) >> 8 & 255)
#define CORE_SAVE_FAILED 0x10000u

/* core-ar2 0.20: ev_store_adopt handlers: void f(unsigned scope, void *live,
 * const unsigned char *src, unsigned id), subscribed in mod.json
 * ({"event": "ev_store_adopt", "fn": ...}). Called for each sound or kit
 * that loads with a layout ID or generation this build does not read
 * (saved by stock, by a build from before the mod used core storage, or by
 * another layout), after core zeroed its fields and before anything reads
 * them. scope is STORE_SOUND or STORE_KIT; live is the live sound or kit,
 * the item core_store_get and core_store_set take; src the stored sound
 * (162 B) or stored kit (2610 B) it was loaded from, read only; id the
 * layout ID src carries, 0 for none. A kit with this layout's ID whose
 * sounds carry none comes with id 0: stock, or a build with no kit fields,
 * saved it since, and its kit bytes are this layout's last ones or that
 * build's own (stock's kit save leaves them as they were). A stock save
 * keeps no field data: after one, a sound's spare bytes are 0. A handler
 * that recognises its own
 * older bytes in src sets its fields in live with core_store_set; every
 * handler is called. From the task doing the load, on every path (project,
 * library, pool, SysEx, copy): keep it short and start no load or save.
 * The fields reach storage with the item's next save, which also writes
 * this build's ID; until then each load calls the handler again with the
 * same bytes, so a handler should give the same result each time. */
typedef void (*ev_store_adopt_fn)(unsigned scope, void *live, const unsigned char *src, unsigned id);

/* core-ar2 0.38: patterns through ev_store_adopt. After a project load
 * whose image carries a layout ID this build does not read (id 0: stock,
 * or a build from before the mod used core storage), once the whole
 * project is in (its kits load after its patterns), each of its 129
 * patterns comes with scope STORE_PATTERN: live the live pattern (the
 * working pattern first, then core_pattern_item(0..127)), src its stored
 * pattern (13,101 B) in the loaded image, read only, id the layout ID its
 * kit carried at that kit's load (the image's for a pattern with no kit:
 * a project no core with storage saved may hold anything in its store
 * bytes). Only from a whole project's load (the boot's too, after the +Drive
 * mods are linked), before ev_project: a single pattern's SysEx dump is
 * not handed over, since one without mod rows carries no layout ID.
 * Pattern and track fields set here reach storage with the next save, as
 * a sound's do; stock p-locks a handler moves are written into the stored
 * project at once, so the pattern is adopted once.
 *
 * core_pattern_sound: the sound the pattern's kit gives track (0..11), the
 * live sound as edited, as core_store_get takes it (+104 its machine); 0
 * for a pattern with no kit, track 12 or a bad argument. Any task.
 *
 * core_pattern_locks_map: only inside a STORE_PATTERN handler's call, for
 * the pattern it was handed: every stock p-lock of track (0..12) of code c
 * (the sound index it locks, 0..41: 9..16 are the SYN page's eight knobs)
 * moves to code map[c], with its fine part. map is 42 bytes, a permutation
 * of 0..41, so the pattern's rows keep their count. 1 when a lock moved, 0
 * when none did, -1 for a bad argument. A mod's own lock codes (42..127)
 * are not touched. */
void *core_pattern_sound(void *pattern, int track);
int core_pattern_locks_map(void *pattern, int track, const unsigned char *map);

/* core-ar2 0.24: per-project layouts (mods/core-ar2/store.c, its "per-project
 * state" comment), for a Drive Loader that gives each project slot its own
 * +Drive layout.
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

/* core-ar2 0.28: an array field ("count": n in the mod's "storage"; n
 * elements of "bits" each, kept in the item's extension record) is read and
 * written an element at a time, index as for core_store_get. An element
 * past n reads the field's default and takes no write. A "scope": "scene"
 * or "perf" field is a kit array of 12 (item the live kit, element the
 * scene or performance, 0..11) that core moves with stock's scene and
 * performance copy, paste, clear and undo. */
unsigned core_store_get_at(unsigned field, void *item, int index, unsigned element);
void core_store_set_at(unsigned field, void *item, int index, unsigned element, unsigned value);

/* core-ar2 0.28: a byte blob ("bytes": n in the mod's "storage", no "bits")
 * is copied out of its item's extension record or into it, n bytes from
 * byte at. Returns the bytes copied: 0 past the blob's end or while a
 * project loads; a read of an item that keeps no record gives zeros. Not
 * for an interrupt or the audio path. */
int core_store_read(unsigned field, void *item, int index, void *buf, unsigned at, unsigned n);

/* core-ar2 0.28 stats, for checks such as store-check (weak imports read 0
 * on an older core): core_ext_junk, the items the last scan saw naming no
 * extension record of this layout (garbage, or a paste from another
 * project); core_ext_bad, the sectors the last load found bad;
 * core_ext_last, the last load's result (1 records loaded; 2 none: no
 * extension or another project's stamp; 3 failed; 0 no load yet);
 * core_ext_hf[3], the handle fields of a sound, a kit and a pattern
 * (core_store_get(core_ext_hf[k], item, 0) is the record an item names, 0
 * none), and core_ext_hn[3], the records of each: a handle past it is
 * junk. All set from the first project load. core_ext_busy, set each UI
 * tick, is 1 while changed sectors still wait for the working copy and 0
 * once it is up to date. */
extern volatile unsigned core_ext_junk, core_ext_bad, core_ext_last, core_ext_hf[3], core_ext_hn[3];
extern volatile unsigned core_ext_busy;
int core_store_write(unsigned field, void *item, int index, const void *buf, unsigned at, unsigned n);

/* core-ar2 0.29: a cold blob ("cold": true on a project or global byte blob)
 * goes through core_store_read and core_store_write too, index naming the
 * global slot; the copy goes to the eMMC and waits for it: call them for a
 * cold blob only from a task (ev_tick, a mod's own). Stats (weak imports read
 * 0 on an older core): core_ext_cold_bad, the cold sectors whose footer
 * failed; core_ext_cold_last, 1 + the last load's cold result, as
 * core_ext_last; core_ext_cold_copied and core_ext_cold_ms, the data
 * sectors the last save wrote and how long that took (ms, to 32 s). */
extern volatile unsigned core_ext_cold_bad, core_ext_cold_last, core_ext_cold_copied, core_ext_cold_ms;

/* core-ar2 0.29, for a test's cleanup: cold area a (0..127 the slots',
 * 128 and 129 beside the working states) zeroed; 0 done, -1 not (a load
 * running, or a past 129). From a task; the live project's area cleared
 * keeps no cold data until the next load. */
int core_ext_cold_clear(unsigned a);

/* core-ar2 0.8: after a mod's own keys, encoders or settings change a field
 * of the live project, so that a project load asks first (ANY CHANGES WILL
 * BE LOST), as after a stock edit. Any context; the mark is made on the next
 * UI tick. Core calls it itself for a mod page's knob, a lockable
 * parameter's CC or NRPN, and RANDOMIZE and RELOAD PAGE. */
void core_project_edited(void);

/* core-ar2 0.37: ev_ext, what happens to the extension's records
 * (mods/core-ar2/extio.c; docs/ADAPTING.md, "Record events (core-ar2
 * 0.37)"), for a mod that keeps something of its own per item elsewhere,
 * keyed on the project's core_x_id, a scope and the item's record handle
 * (core_xh_sound, core_xh_kit, core_xh_pattern). Handlers
 * void f(uint32_t what, uint32_t a, uint32_t b, uint32_t c), subscribed in
 * mod.json ({"event": "ev_ext", "fn": ...}), in the UI task at its tick: the
 * events queued since the last tick in order, then the records freed.
 * CORE_EXT_WHAT(what) is the kind:
 *   CORE_EXT_ID     the stamp changed, or a project loaded (told after every
 *                   load, the stamp changed or not): a the id, b the count,
 *                   c the id before; CORE_EXT_WHY(what) CORE_EXT_NEW (CREATE
 *                   NEW, the reset, a load of a project with no stamp),
 *                   CORE_EXT_LOAD (a LOAD PROJECT: the records as saved in
 *                   its slot, so edits since its last save are gone),
 *                   CORE_EXT_KEEP (the boot's load of the working state, or a
 *                   recall of the project in hand: the records as they were),
 *                   CORE_EXT_BARE (a load without records: another source,
 *                   no extension, or a layout this build can't read),
 *                   CORE_EXT_SAVE_AS (a save into a slot not the records'
 *                   home: a new id) or CORE_EXT_SAVE (into its home: count+1)
 *   CORE_EXT_SPLIT  an item about to write a record it shared got a copy:
 *                   a the scope, b the handle copied, c the copy's
 *   CORE_EXT_GIVEN  an item got a record: a the scope, b the handle (at
 *                   defaults, or from the clipboard or the sound library)
 *   CORE_EXT_FREED  a record no item names was zeroed or may be given again:
 *                   a the scope, b the handle
 *   CORE_EXT_LOST   the queue was full and events were lost: read again
 * The scope is STORE_SOUND, STORE_KIT or STORE_PATTERN. A SPLIT or GIVEN of
 * a handle drops its FREED not yet told. A build with an ev_ext handler
 * (flashed, or a +Drive mod's) has the stamp and every sound, kit and
 * pattern a handle with no storage field declared: a scope with no field
 * has records of 0 bytes, and with no field at all the extension on the
 * card is its header sector alone. */
#define CORE_EXT_WHAT(w) ((w) & 255)
#define CORE_EXT_WHY(w) ((w) >> 8 & 255)
#define CORE_EXT_ID 1
#define CORE_EXT_SPLIT 2
#define CORE_EXT_GIVEN 3
#define CORE_EXT_FREED 4
#define CORE_EXT_LOST 5
#define CORE_EXT_NEW 1
#define CORE_EXT_LOAD 2
#define CORE_EXT_SAVE_AS 3
#define CORE_EXT_SAVE 4
#define CORE_EXT_KEEP 5
#define CORE_EXT_BARE 6

/* core-ar2 0.37: item's record handle in scope (STORE_SOUND, STORE_KIT,
 * STORE_PATTERN), 0 for none; with make, the item first gets a record of
 * its own as a field's set does (a GIVEN or SPLIT told), so it has a handle
 * to key on. 0 also when the scope has none left. Any context. With no
 * ev_ext handler in the build, a scope without a field has no handles. */
unsigned core_ext_handle(unsigned scope, void *item, int make);

#endif
