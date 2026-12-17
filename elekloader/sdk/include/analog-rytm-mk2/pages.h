/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.4: parameter pages and parameter overrides (docs/ADAPTING.md,
 * "Parameter pages (core-ar2 0.4, Analog Rytm MKII)"). Core owns the entries
 * of stock's four page routines (page_info, page_get_value,
 * param_apply_delta, param_value_text) and asks the mods through two tables,
 * contributed in mod.json:
 *
 *     "contribute": [
 *       {"to": "core_pages", "order": 14, "data": "00000000",
 *        "relocs": [[0, "abs32", "sym:my_page", 0]]},
 *       {"to": "core_params", "order": 50, "data": "00000000",
 *        "relocs": [[0, "abs32", "sym:my_params", 0]]}]
 *
 * and in C:
 *
 *     const struct core_page my_page = {14, "MY PAGE", {449, 450, 0, 0, 0, 0, 0, 0}};
 *     const struct core_param my_params = {449, 450, my_get, my_delta, my_text};
 *
 * Entries are asked in table order (by "order"); the first that answers wins.
 * A page id must be one stock does not have (stock's are 0..11) and no other
 * mod uses. A function left 0 passes.
 *
 * From core-ar2 0.6 a page whose knobs change with the sound (a knob that
 * means nothing for the selected type left empty) contributes to
 * core_page_fns instead: page_info asks info(page) on each call, before
 * core_pages, and answers the entry it returns; 0 passes.
 *
 *     {"to": "core_page_fns", "order": 14, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_page_fn", 0]]}
 *
 *     static const struct core_page *my_info(int32_t page)
 *     { return selected_type() ? &my_page : &my_page_short; }
 *     const struct core_page_fn my_page_fn = {14, my_info};
 *
 * Every reader of the page (the knobs' draw, the knob -> id lookup of a
 * turn) calls page_info afresh, so the knobs follow at the next redraw.
 *
 * The page key reaches the page through core_view_pages: its view, and the
 * page. Each view's list is stock's pages, then the mods' entries in order:
 *
 *     {"to": "core_view_pages", "order": 30, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_view_page", 0]]}
 *
 *     const struct core_view_page my_view_page = {CORE_VIEW_COMP, 14, 0};
 *
 * The page key steps over the page while shown, if set, answers 0, and puts
 * each page's title in the header. A view keeps its page when it is shown
 * again (stock's FX track went back to the first page).
 */
#ifndef ELEKLOADER_AR2_PAGES_H
#define ELEKLOADER_AR2_PAGES_H

#include <stdint.h>

/* page_info answers &page->name: the rest is stock's entry layout */
struct core_page {
    int32_t page;
    const char *name;
    int32_t ids[8];         /* knobs A..H, 0 for none */
};

/* core-ar2 0.6: the entry page_info answers for page, asked on each call */
struct core_page_fn {
    int32_t page;
    const struct core_page *(*info)(int32_t page);   /* 0: pass */
};

/* param_value_text's own arguments */
struct core_text {
    void *obj;
    int32_t id;
    int32_t value;          /* 8.8 */
    char *buf;
};

#define CORE_TEXT_PASS 0    /* not this entry's: the next entry, then stock */
#define CORE_TEXT_DONE 1    /* buf is written */
#define CORE_TEXT_STOCK 2   /* stock formats t->id and t->value (changed or not) */

struct core_param {
    int32_t first, last;    /* the ids this entry answers for */
    /* 1 and *value (8.8) when it answers, 0 to pass */
    int (*get)(int32_t id, int32_t *value);
    /* delta in 8.8, func 1 while FUNC is held; 1 when it took the turn (core
     * redraws the view and stock makes no lock), 0 to pass */
    int (*delta)(void *view, int32_t id, int32_t delta, int32_t func);
    int (*text)(struct core_text *t);
};

/* core-ar2 0.11: locks a mod keeps itself. A knob whose id is in an entry's
 * range, from CORE_PARAM_LOCK_FIRST up: with a trig held, stock's
 * lock calls for it come here, on the current track (0..11, 12 on the FX
 * track) and the held step, once for each held trig; core keeps nothing.
 * Contributed to core_param_locks:
 *
 *     {"to": "core_param_locks", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_locks", 0]]}
 *
 *     const struct core_param_lock my_locks = {560, 573, my_get, my_turn, my_set, my_clear,
 *                                              my_label, my_name};
 *
 * A function left 0 answers "none" (get, turn: -1; set, clear: 0; label,
 * name: stock's). Called in the UI task. A turn that answers a lock marks the
 * project modified. What stock does, seen in the emulator:
 *   - a turn's first call for a step without a lock is set, with the value
 *     the knob has without one; the turns after it are turn. So a mod that
 *     keeps locks needs set.
 *   - get runs for every knob of the page each time it is drawn with a trig
 *     held (50 to 170 calls a hold): answer from RAM.
 *   - live recording (a knob turned with no trig held while it records,
 *     after a core_params entry took the turn): turn gets the step the
 *     track plays with CORE_LOCK_RECORDING set in step, once for each turn;
 *     core has added a lock trig there as it does for its own locks.
 * The linker refuses an entry here or in core_params whose ids take
 * 469..554, one here below 555, and two mods' entries sharing an id from 555
 * up (the profile's param_ids). */
/* the first id a core_param_locks entry may use: stock's records end at
 * 468 and core's lockable parameters take pseudo ids 469..554 (469 + code
 * - 42, codes 42..127, lock.c) */
#define CORE_PARAM_LOCK_FIRST 555
#define CORE_LOCK_RECORDING 0x100   /* in step: live recording; the step is step & 0xff */

/* core-ar2 0.13: knob ids by count. A mod that declares "knobs": n in its
 * mod.json gets n ids in a row from 555 up, past every other mod's; the
 * linker defines __knobs, the mod's own, as the first. CORE_KNOB(k) is knob
 * k's id, 0..n-1, a constant in a const table (an abs32 relocation):
 *
 *     CORE_KNOBS;
 *     const struct core_page my_page = {14, "MY PAGE", {CORE_KNOB(0), CORE_KNOB(1)}};
 *     const struct core_param_lock my_locks = {CORE_KNOB(0), CORE_KNOB(1), ...};
 *
 * The ids can differ from one build to the next with other mods, so keep a
 * knob's values by id - CORE_KNOB(0), never by the id. */
#define CORE_KNOBS extern char __knobs[]
#define CORE_KNOB(k) ((int32_t)__knobs + (k))

/* Page ids by count. A mod that declares "pages": n in its mod.json gets n
 * page ids in a row from 12 up (stock's are 0..11), past the ids other mods'
 * core_pages, core_page_fns and core_view_pages entries name themselves; the
 * linker defines __pages, the mod's own, as the first. CORE_PAGE(k) is page
 * k's id, 0..n-1, as CORE_KNOB(k):
 *
 *     CORE_PAGES;
 *     const struct core_page my_page = {CORE_PAGE(0), "MY PAGE", {CORE_KNOB(0), 0, 0, 0, 0, 0, 0, 0}};
 *     const struct core_view_page my_view_page = {CORE_VIEW_COMP, CORE_PAGE(0), 0};
 *
 * Page ids are not saved, so they are not kept in the lockfile: they can
 * differ from one build to the next. */
#define CORE_PAGES extern char __pages[]
#define CORE_PAGE(k) ((int32_t)__pages + (k))

/* core-ar2 0.13: knob looks. A mod's own id (555 up) has no stock records,
 * so stock draws its knob as record 0's dial on record 0's range. An entry
 * in core_knob_looks gives the ids the look of any stock knob, or a UI
 * record of the mod's own:
 *
 *     {"to": "core_knob_looks", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_looks", 0]]}
 *
 *     const struct core_knob_look my_looks = {CORE_KNOB(0), CORE_KNOB(0), 457, 0, 0, 0};
 *
 * look is a stock id (1..468): the knob is drawn as that id's knob, its
 * graphic (dial, switch, select box, bipolar dial, ...), the parts its flags
 * draw, its turn's steps, its pop-ups, and its range, which min and max
 * replace when min < max (8.8, as the parameter record's); then the graphic
 * also spans min..max (core moves the value onto look's range for it). ui, when not 0,
 * answers an 84-byte UI record of the mod's own for the id (stock's layout:
 * flags +0, steps +4..+0x10, delegates +0x14 text, +0x24 graphic, +0x34,
 * +0x44 pop-up), or 0 for look's; a mod builds one by copying a stock record,
 * core_knob_stock_ui(id), and changing fields, once stock has built its
 * records (any draw: not in ev_boot). Like a label, a pointer it returns is
 * read from %a0 (asm: return it in %a0 and %d0). The label and the name
 * stay core_param_locks', the value and its text core_params', and nothing
 * else of look's parameter (its sound slot, its lists, MIDI) comes along.
 * The linker refuses an entry below 555 and two mods' entries sharing an
 * id, as for core_param_locks. */
struct core_knob_look {
    int32_t first, last;    /* the ids this entry answers for */
    int32_t look;           /* the stock id whose knob these look like, 1..468 (0: record 0) */
    const void *(*ui)(int32_t id);  /* an 84-byte UI record of the mod's own, or 0 for look's */
    int32_t min, max;       /* min < max: the range (8.8) in place of look's, the graphic's too */
};

/* the stock UI record of id (0..468; record 0 for any other id), to copy */
const void *core_knob_stock_ui(int32_t id);

/* core-ar2 0.17: knob flags. A mod's own id (555 up) has no stock parameter
 * record, so stock reads record 0's flags (+0x24) for it, and no own knob
 * opens a list when turned or pushed, as LFO DEST does. An entry in
 * core_knob_flags adds flags to what stock reads for the ids:
 *
 *     {"to": "core_knob_flags", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_flags", 0]]}
 *
 *     const struct core_knob_flag my_flags = {CORE_KNOB(0), CORE_KNOB(1), CORE_KNOB_LIST};
 *
 * Only CORE_KNOB_LIST is honoured; core masks the other bits off. The list
 * is stock's destination list (the one LFO DEST opens); the knob's look is
 * its core_knob_looks entry's (look 67 draws it as LFO DEST), its value the
 * mod's (core_params). Stock ids are never changed. The linker refuses an
 * entry below 555 and two mods' entries sharing an id, as for
 * core_knob_looks. */
#define CORE_KNOB_LIST 0x10000  /* a turn or a push opens the knob's list */

struct core_knob_flag {
    int32_t first, last;    /* the ids this entry answers for */
    uint32_t flags;         /* added to the record's +0x24 flags: CORE_KNOB_LIST */
};

/* the id of the knob the picker last created a list for (any knob's). The
 * list keeps no id, and every own id has container index -1, so a mod with
 * two list knobs reads which one the open list is for here. */
extern int32_t core_knob_list_id;

/* Stock knob faces (core 0.15). A mod whose own machine takes over stock
 * parameter records (machines on the SMPL page's records 39..46, say) keeps the records, so the sound's slots, its
 * p-locks, slides, LFO, MIDI and storage stay stock's, and changes how the
 * knob shows for the sound that runs it. An entry in core_knob_faces answers
 * for stock ids (1..468):
 *
 *     {"to": "core_knob_faces", "order": 50, "data": "00000000",
 *      "relocs": [[0, "abs32", "sym:my_faces", 0]]}
 *
 *     static const struct core_knob_face *my_face(int32_t id, void *sound);
 *     const struct core_knob_faces my_faces = {39, 46, my_face};
 *
 * face(id, sound) is asked whenever stock reads the knob's label (+0x30) or
 * name (+0x28), its UI record or its range: sound is the live sound item the
 * page's knob set edits (core_current_sound_item's kind), or 0 where stock
 * passes only the id (the UI record, the range, the graphic), meaning the
 * current track's. It answers a face, or 0 for stock's. A face's label and
 * name replace the record's (0: the record's); look, when not 0, is the
 * stock id whose UI record draws the knob, and ui, when not 0, an 84-byte UI
 * record of the mod's own (core_knob_looks' rules); min < max replace the
 * range and the default (8.8), which stock's setter (0x400a906c) clamps a
 * turn, a lock and MIDI to, and the graphic spans them as core_knob_looks'
 * do. The value's text stays core_params' (a core_params entry may answer
 * stock ids). Called in the UI task, often: answer from RAM. The linker
 * refuses an entry whose ids take 469..554.
 *
 * (0.34) The destination lists (LFO DEST's menu and value, the
 * VELOCITY MOD and AFTERTOUCH knobs) show a faced stock id under its face's
 * name and label too, asked with sound 0 (the current track's) and with
 * core_face_dst set to 1 for the call: a face that only shows a state on
 * the page (a mode's label, say) answers 0 then, so that the destination
 * keeps the machine's name. A face whose label is the record's own short
 * label keeps stock's names there. */
struct core_knob_face {
    const char *label;      /* up to 4 characters; 0: the record's */
    const char *name;       /* up to 32; 0: the record's */
    int32_t look;           /* a stock id (1..468) whose knob it looks like; 0: its own */
    const void *ui;         /* an 84-byte UI record of the mod's own; 0: look's */
    int32_t min, max, def;  /* min < max: the range and default (8.8); else the record's */
};

extern int32_t core_face_dst;   /* 1 while a destination list asks (0.34) */

struct core_knob_faces {
    int32_t first, last;    /* the stock ids this entry answers for */
    const struct core_knob_face *(*face)(int32_t id, void *sound);
};

struct core_param_lock {
    int32_t first, last;    /* the ids this entry answers for */
    /* step's lock of id on track, 8.8, or -1 for none (what the knob shows) */
    int (*get)(int32_t id, int32_t track, int32_t step);
    /* the knob turned by delta (8.8) with step's trig held: the new lock
     * (8.8), the first turn starting from the value without one; -1 none.
     * With CORE_LOCK_RECORDING in step, live recording (above) */
    int (*turn)(int32_t id, int32_t track, int32_t step, int32_t delta);
    /* step's lock set to value (8.8), as stock's paste and value entry do,
     * and a turn's first step: 1 */
    int (*set)(int32_t id, int32_t track, int32_t step, int32_t value);
    /* step's lock of id cleared: 1 */
    int (*clear)(int32_t id, int32_t track, int32_t step);
    /* the knob's label (up to 4 characters) and the header's name (up to
     * 32; the header shows the first 13), for any page that shows the id,
     * locks or not; 0 for stock's (which reads ERR / ERROR above 468) */
    const char *(*label)(int32_t id);
    const char *(*name)(int32_t id);
};

/* the trig held while a knob of an id in core_param_locks is drawn: its
 * step, and its track in *track (may be 0); -1 when none. For a core_params
 * text entry, which gets the lock's value but not the step: it is the step
 * of the last lock call (a page draws a knob's lock with get just before its
 * text) and lasts 4 ms. With no core_params text entry, an id here shows its
 * value as a number. */
int core_held_step(int32_t *track);

/* core-ar2 0.11: what the view's held pad is, for a mod drawing its own
 * knob: 0 none (or a trig: core_held_step), CORE_HELD_SCENE or
 * CORE_HELD_PERF, when the value the page passes is a performance's depth
 * (in dial steps for a parameter in core_param_scales, lock.h). UI task. */
#define CORE_HELD_SCENE 1
#define CORE_HELD_PERF 2
int core_held_kind(void *view);

/* the page keys' views (a voice track's five, then the FX track's) */
#define CORE_VIEW_SRC 0         /* page 0, the machine's */
#define CORE_VIEW_SAMPLE 1      /* pages 4 and 5 */
#define CORE_VIEW_FILTER 2      /* page 6 */
#define CORE_VIEW_AMP 3         /* page 7 */
#define CORE_VIEW_LFO 4         /* page 3 */
#define CORE_VIEW_DELAY 5       /* page 8 */
#define CORE_VIEW_REVERB 6      /* page 9 */
#define CORE_VIEW_DIST 7        /* page 10 */
#define CORE_VIEW_COMP 8        /* page 11 */
#define CORE_VIEW_FX_LFO 9      /* page 3, on the FX track */

struct core_view_page {
    int32_t view;           /* CORE_VIEW_* */
    int32_t page;           /* a page id: a mod's own (core_pages), or a stock one listed again */
    int32_t (*shown)(void *view);   /* 0: always; else non-0 while the key may step to it.
                                     * (0.15) On one of the view's stock pages it adds no
                                     * page: it is that page's shown */
};

/* ---- ev_knob_key (0.34) ----------------------------------------------
 * A knob's push, repeat and release on a parameter page (keys 0x70..0x77,
 * knob 0..7 A..H), with the knob's parameter id, before stock's knob set
 * handles it: f(view, id, knob, key, flags, held), flags the key event's
 * (0x01 press, 0x08 repeat, 0x10 release), held CORE_KNOB_HELD_TRIG and/or
 * CORE_KNOB_HELD_PAD. Return 1 to take it: stock does nothing with it.
 * Stock has no FUNC + push of its own (a FUNC + push is a plain push: a list
 * for a list knob, else the name); with a trig held a push and release clears
 * the knob's lock. UI task.
 *
 *     "subscribe": [{"event": "ev_knob_key", "fn": "my_knob_key", "order": 50}] */
#define CORE_KNOB_HELD_TRIG 1
#define CORE_KNOB_HELD_PAD 2
typedef int (*ev_knob_key_t)(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held);

/* ---- core_param_guards (0.34) -------------------------------------
 * A core_param_guards entry may refuse a set of a parameter of track
 * 0..11's sound through stock's setter (0x400a906c): a knob's turn, MIDI CC
 * and NRPN, RANDOMIZE PAGE. It answers 1 with *stored the value the
 * parameter holds (8.8), and stock stores, locks and sends nothing; 0 lets
 * the set through. A lock made with a trig held, live recording and RELOAD
 * PAGE don't go through the setter. Called in the UI and MIDI tasks: answer
 * from RAM.
 *     "contribute": [{"to": "core_param_guards", "order": 50, "data": "00000000",
 *                     "relocs": [[0, "abs32", "sym:my_guard", 0]]}] */
typedef int (*core_param_guard_t)(int32_t track, int32_t id, int32_t *stored);

/* ---- core_knob_draws (0.34) ----------------------------------------
 * A core_knob_draws entry may change how the SAMPLE view (the SMPL page)
 * draws a knob: *value is the value its dial shows (8.8) and *locked, when
 * set, draws the knob inverted as a p-locked step's knob is. *turned is 1
 * while the knob is being turned or was just pushed (stock then shows its
 * value text in place of its label, as it always does for an inverted
 * knob); set to 0, the label shows. It answers 1 when it changed them (the
 * first such entry wins), 0 to pass. The stored value is not touched. UI
 * task. */
typedef int (*core_knob_draw_t)(int32_t id, int32_t *value, int32_t *locked, int32_t *turned);

/* ---- core_knob_overdraws (0.34) ------------------------------------
 * A core_knob_overdraws entry is called right after the SAMPLE view (the
 * SMPL page) draws a knob, to draw over it: gfx the screen's bitmap, (cx,
 * cy) the knob's centre as stock's draw takes it, id its parameter,
 * compact 1 on SMPL page 2 (no dial) and locked 1 when stock drew it
 * inverted (after core_knob_draws). Stock's own marks, relative to it: an
 * inverted knob's XOR box (0x40070726) is cx - 9, cy - 7 .. cx + 9, cy + 7,
 * compact cx - 13, cy - 14 .. cx + 13, cy - 8 (the text line); the text
 * line is drawn at cy - 13. UI task. */
typedef void (*core_knob_overdraw_t)(void *gfx, int32_t cx, int32_t cy, int32_t id, int32_t compact,
                                     int32_t locked);

/* ---- core_name_popups (0.34) --------------------------------------
 * As a knob turns, stock names it in a popup at the bottom left: a lit box
 * (0, 0x37)..(0x43, 0x3f) with the name in it unlit, from x 2, y 0x39. A
 * core_name_popups entry is called right after stock draws it, while it
 * shows, with the screen's bitmap, the name and its width in pixels (the
 * name ends at x 2 + width): to draw beside the name, say. UI task. */
typedef void (*core_name_popup_t)(void *gfx, const char *name, int32_t width);

#endif
