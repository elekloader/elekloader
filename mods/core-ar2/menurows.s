| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.36: rows mods add to stock's menus (menurows.c;
| elekloader/sdk/include/analog-rytm-mk2/menus.h). Every address is OS
| 1.74's; nothing of stock's code or tables is copied.
|
| Every row of every stock menu goes in through one routine, 0x400727f2
| (menu, item), the menu's add (the base menu's virtual slot 8 too). Its
| first two instructions (6 bytes) are the site: core takes the call, with
| the caller's return address, and adds the row through core_menu_add_stock,
| which re-emits them and goes on into stock's body.

        .text
        .globl  core_menu_add_site, core_menu_add_stock
        .align  2

| 0x400727f2: (%sp) the return address, 4(%sp) the menu, 8(%sp) the item.
| core_menu_add(menu, item, return address) -> %d0, as stock's.
core_menu_add_site:
        move.l  (%sp),-(%sp)                    | the return address
        move.l  12(%sp),-(%sp)                  | the item
        move.l  12(%sp),-(%sp)                  | the menu
        jsr     core_menu_add
        lea     12(%sp),%sp
        rts

| stock's add itself: its first two instructions, then the rest of it
core_menu_add_stock:
        link.w  %a6,#-8
        move.l  %a2,-(%sp)
        jmp     0x400727f8
