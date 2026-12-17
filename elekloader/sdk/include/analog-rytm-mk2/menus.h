/* SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
 * Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
 * core-ar2 0.37: rows mods add to stock's menus (mods/core-ar2/menurows.c;
 * docs/ADAPTING.md, "Menu rows (core-ar2 0.37, Analog Rytm MKII)").
 *
 * A core_menu_rows entry puts a row into one of the stock menus below,
 * after its stock row `after` (counting from 1; 0 puts it before the
 * first). Core calls make(menu) while stock builds that menu, right after
 * stock has added that row: make returns the row (a MenuItem) for core to
 * add, or 0, having added any rows itself with core_additem(menu, row)
 * (settings.h's four callbacks: label, select, draw, change) or none. The
 * menu is built again from time to time (the sound setup menu, for one, is
 * made again on demand): make is called each time, so build the row anew.
 * Entries for one place come in their table order. UI task.
 *
 *     "contribute": [{"to": "core_menu_rows", "order": 50,
 *                     "data": "0006000100000000",
 *                     "relocs": [[4, "abs32", "sym:my_track_row", 0]]}]
 *
 * puts my_track_row's row after the TRACK menu's first row. SETTINGS rows
 * after its last row are still ev_settings's (core_setting_add); the sound
 * setup menu's after its row 1 are also core_sound_rows's (samples.h).
 */
#ifndef ELEKLOADER_AR2_MENUS_H
#define ELEKLOADER_AR2_MENUS_H

#include <stdint.h>

/* each by stock's class name; the constructor whose adds core counts */
#define CORE_MENU_SETTINGS 1            /* SETTINGS's rows (0x400db1e0, GlobalMenuView's) */
#define CORE_MENU_KIT 2                 /* KitMenuView (0x400dcea2) */
#define CORE_MENU_PATTERN 3             /* PatternMenuView (0x400e02d0) */
#define CORE_MENU_PROJECT 4             /* ProjectMenuView (0x400e0ac8) */
#define CORE_MENU_SOUND_SETUP 5         /* SoundSetupMenuView (0x400eef2e) */
#define CORE_MENU_TRACK 6               /* TrackMenuView (0x400f9ba4) */
#define CORE_MENU_SONG 7                /* SongMenuView (0x4005bb1c) */
#define CORE_MENU_SEQ_SETTINGS 8        /* SeqSettingsMenuView (0x400ebe22) */
#define CORE_MENU_MIDI 9                /* MidiMenuView (0x4004571e) */

struct core_menu_row {
    uint16_t menu;                      /* CORE_MENU_* */
    uint16_t after;                     /* stock rows before it: 0 first, 1 after row 1, ... */
    void *(*make)(void *menu);          /* the row to add, or 0 */
};

#endif
