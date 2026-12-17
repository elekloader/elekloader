| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.30: the sample scope's sites on stock's slot functions (slots.c).
| Every address is OS 1.74's. A function's site is its first whole
| instructions, which its _stock body re-emits before jumping back in.
| (0x400b719a, the slot load, is drive.s's core_drive_load_stock.)
        .text
        .globl  core_sample_clear_site, core_sample_clear_stock
        .globl  core_sample_reload_site, core_sample_reload_stock
        .align  2

| 0x400b730c(proj, slot): stock's slot clear (the pool entry set to the
| empty reference), through slots.c's core_sample_clear
core_sample_clear_site:
        move.l  8(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     core_sample_clear
        addq.l  #8,%sp
        rts
core_sample_clear_stock:
        link.w  %fp,#-8
        move.l  %a2,-(%sp)
        jmp     0x400b7312

| 0x400b739c(proj): stock's reload of every slot's audio from its pool
| entry, through slots.c's core_sample_reload
core_sample_reload_site:
        move.l  4(%sp),-(%sp)
        jsr     core_sample_reload
        addq.l  #4,%sp
        rts
core_sample_reload_stock:
        lea     -12(%sp),%sp
        movem.l %d2/%a2-%a3,(%sp)
        jmp     0x400b73a4
