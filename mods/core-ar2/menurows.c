/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.36: rows mods add to stock's menus (docs/ADAPTING.md, "Menu
 * rows (core-ar2 0.36, Analog Rytm MKII)";
 * elekloader/sdk/include/analog-rytm-mk2/menus.h). Every address is OS
 * 1.74's; nothing of stock's code or tables is copied.
 *
 * Every stock menu is built by a constructor that adds its rows one by one
 * with 0x400727f2(menu, item), directly, through a register or through the
 * menu's virtual add (the base menu's slot 8, the same routine). Core takes
 * that routine's entry (menurows.s) and knows the menu by where the call
 * comes from: each constructor below is one function, so its range names
 * it. After stock's row k of such a menu (counting from 1), core adds the
 * rows core_menu_rows gives for (menu, k); with k 0, before its first row.
 * An add from anywhere else (core_additem, a mod, a menu not in the list)
 * goes to stock untouched and is not counted.
 *
 * A menu built again counts from 0 again: a constructor's first add finds
 * the menu's row list empty. The sound setup menu is one such: its
 * constructor (0x400eef2e) runs for the SOUND menu's constructor and again
 * from a view's handler (0x400cc928) that makes it on demand.
 *
 * core_sound_rows (0.34) is the sound setup menu's rows after its row 1,
 * as before; core_sound_rows_add stays for anything that called it. */
#include <stdint.h>

struct core_menu_row {
    uint16_t menu;                      /* CORE_MENU_* */
    uint16_t after;                     /* stock's rows before it: 0 first, 1 after row 1, ... */
    void *(*make)(void *menu);          /* the row, or 0 (none, or it added its own) */
};
extern const struct core_menu_row core_menu_rows[];

typedef void *(*core_sound_row_t)(void *view);
extern const core_sound_row_t core_sound_rows[];

unsigned core_menu_add_stock(void *menu, void *item);

#define MENU_SETTINGS 1
#define MENU_KIT 2
#define MENU_PATTERN 3
#define MENU_PROJECT 4
#define MENU_SOUND_SETUP 5
#define MENU_TRACK 6
#define MENU_SONG 7
#define MENU_SEQ_SETTINGS 8
#define MENU_MIDI 9

/* the constructors, by their code's range [lo, hi) */
static const struct builder {
    uint32_t lo, hi;
    uint16_t menu;
} builders[] = {
    {0x4004571e, 0x400459ca, MENU_MIDI},
    {0x4005bb1c, 0x4005bdf2, MENU_SONG},
    {0x400db1e0, 0x400db906, MENU_SETTINGS},
    {0x400dcea2, 0x400dd5b2, MENU_KIT},
    {0x400e02d0, 0x400e04f6, MENU_PATTERN},
    {0x400e0ac8, 0x400e0d92, MENU_PROJECT},
    {0x400ebe22, 0x400ec250, MENU_SEQ_SETTINGS},
    {0x400eef2e, 0x400ef5ee, MENU_SOUND_SETUP},
    {0x400f9ba4, 0x400f9f0e, MENU_TRACK},
};
#define BUILDERS (sizeof builders / sizeof builders[0])

/* a menu's row list: begin at +4, end at +8, 8 bytes a row */
#define ROWS(m) ((((const uint32_t *)(m))[2] - ((const uint32_t *)(m))[1]) >> 3)

/* menus being built: a constructor may build one inside another */
#define OPEN 4
static struct {
    void *menu;
    uint16_t id, count;
} open[OPEN];
static unsigned open_next;

static unsigned menu_of(uint32_t ret)
{
    unsigned i;
    for (i = 0; i < BUILDERS; i++)
        if (ret >= builders[i].lo && ret < builders[i].hi)
            return builders[i].menu;
    return 0;
}

static void add_rows(void *menu, unsigned id, unsigned after)
{
    const struct core_menu_row *r;
    const core_sound_row_t *f;
    void *row;
    if (id == MENU_SOUND_SETUP && after == 1)
        for (f = core_sound_rows; *f; f++)
            if ((row = (*f)(menu)))
                core_menu_add_stock(menu, row);
    for (r = core_menu_rows; r->make; r++)
        if (r->menu == id && r->after == after && (row = r->make(menu)))
            core_menu_add_stock(menu, row);
}

/* menurows.s: stock's add, called from ret */
unsigned core_menu_add(void *menu, void *item, uint32_t ret)
{
    unsigned id = menu_of(ret), i, r;
    if (!id || !menu)
        return core_menu_add_stock(menu, item);
    for (i = 0; i < OPEN; i++)
        if (open[i].menu == menu && open[i].id == id)
            break;
    if (i == OPEN || !ROWS(menu)) {     /* a menu's first row: (again) from 0 */
        if (i == OPEN)
            i = open_next++ % OPEN;
        open[i].menu = menu;
        open[i].id = (uint16_t)id;
        open[i].count = 0;
        add_rows(menu, id, 0);
    }
    r = core_menu_add_stock(menu, item);
    open[i].count++;
    add_rows(menu, id, open[i].count);
    return r;
}

/* (0.34) the sound setup menu's rows: kept for a caller of its own */
void core_sound_rows_add(void (*add)(void *, void *), void *view)
{
    const core_sound_row_t *f;
    void *row;
    for (f = core_sound_rows; *f; f++)
        if ((row = (*f)(view)))
            add(view, row);
}
