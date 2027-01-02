| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core 5.1 (Digitakt mk1): the parts of the standard events (std1, std.c)
| that call the firmware by its addresses, which each OS's port in mod.json
| gives (the C files see none of them). ColdFire V4; assemble with
| -mcpu=54455. Addresses are 1.53's:
|
|   MIDI_SEND    the MIDI sender (core 5.0's ev_midi_out site); 0x3c before
|                it, the same in 1.53 and 1.54, its port resolver: MIDI
|                CONFIG's OUTPUT TO as the sender's port (2 USB, 3 DIN, 4
|                both, else 1: nowhere)
|   MIDI_UP      nonzero once MIDI is up: the sender sends nothing before
|   STR_CTOR     std::string(this, const char *, allocator &)
|   OP_NEW, ITEM_CTOR, MENU_ADD, FN_MGR: settings.s's
|
| Nothing here is at a site: std.c's handlers on core's own events call it.

        .section .run, "ax"

| ---- core_std_out_port(port) -> the PORT_* mask a send goes to ------------
| port as ev_midi_out passes it: 1 the settings' output, 2 USB, 3 DIN, 4
| both, -1 a real-time byte (which goes where the settings' output does).
| 0 when the stock sends it nowhere. C convention.
        .globl  core_std_out_port
core_std_out_port:
        tst.l   MIDI_UP
        beq.s   8f
        move.l  4(%sp), %d0
        moveq   #1, %d1
        cmp.l   %d1, %d0
        beq.s   1f
        moveq   #-1, %d1
        cmp.l   %d1, %d0
        bne.s   2f
1:      jsr     MIDI_SEND - 0x3c        | the resolver: 1..4
2:      moveq   #2, %d1
        cmp.l   %d1, %d0
        beq.s   3f                      | USB
        moveq   #3, %d1
        cmp.l   %d1, %d0
        beq.s   4f                      | DIN
        moveq   #4, %d1
        cmp.l   %d1, %d0
        bne.s   8f
        moveq   #3, %d0                 | both: PORT_DIN | PORT_USB
        rts
3:      moveq   #2, %d0                 | PORT_USB
        rts
4:      moveq   #1, %d0                 | PORT_DIN
        rts
8:      moveq   #0, %d0
        rts

| ---- core_setting_add(menu, const struct core_setting *s) -----------------
| A SETTINGS row of the firmware's own (a 0x54-byte MenuItem, as
| core_additem builds it), whose label and select carry s as their
| std::function's payload: the stock calls each with the functor's address
| first, the payload in its first word. The label is core_setting_label
| below, the select std.c's core_std_setting_select; draw and change do
| nothing (core_std_setting_none). From an ev_settings handler.
        .globl  core_setting_add
core_setting_add:
        link    %a6, #-64
        lea     -12(%sp), %sp
        movem.l %d2/%a2-%a3, (%sp)
        move.l  8(%a6), %d0
        beq.w   9f
        movea.l %d0, %a2                | the menu
        move.l  12(%a6), %d0
        beq.w   9f
        movea.l %d0, %a3                | s
        tst.l   (%a3)                   | its name
        beq.w   9f
        lea     -64(%a6), %a0           | label: payload = s
        move.l  %a3, (%a0)
        clr.l   4(%a0)
        move.l  #FN_MGR, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_setting_label, %d0
        move.l  %d0, 12(%a0)
        lea     -48(%a6), %a0           | select: payload = s
        move.l  %a3, (%a0)
        clr.l   4(%a0)
        move.l  #FN_MGR, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_std_setting_select, %d0
        move.l  %d0, 12(%a0)
        lea     -32(%a6), %a0           | draw: nothing
        clr.l   (%a0)
        clr.l   4(%a0)
        move.l  #FN_MGR, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_std_setting_none, %d0
        move.l  %d0, 12(%a0)
        lea     -16(%a6), %a0           | change: nothing, payload = the menu
        move.l  %a2, (%a0)
        clr.l   4(%a0)
        move.l  #FN_MGR, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_std_setting_none, %d0
        move.l  %d0, 12(%a0)
        pea     0x54.w
        jsr     OP_NEW
        addq.l  #4, %sp
        move.l  %d0, %d2
        beq.s   9f                      | the heap is full: no row
        pea     8.w
        pea     -1.w
        pea     -16(%a6)
        pea     -32(%a6)
        pea     -48(%a6)
        pea     -64(%a6)
        move.l  %d2, -(%sp)
        jsr     ITEM_CTOR
        lea     28(%sp), %sp
        move.l  %d2, -(%sp)
        move.l  %a2, -(%sp)
        jsr     MENU_ADD
        addq.l  #8, %sp
9:      movem.l -76(%a6), %d2/%a2-%a3
        unlk    %a6
        rts

| core_setting_label: the row's label, a std::function returning a
| std::string: the string to build is at a0 (the hidden result), the
| functor's address the first stack argument, its first word the struct
| core_setting, whose first word is the name; d0 returns a0 (as
| digihealth's SYSTEM INFO label).
        .globl  core_setting_label
core_setting_label:
        link    %a6, #-4
        move.l  %d2, -(%sp)
        move.l  %a0, %d2
        movea.l 8(%a6), %a1             | the functor
        movea.l (%a1), %a1              | the struct core_setting
        pea     -1(%a6)                 | the allocator, a byte on the frame
        move.l  (%a1), -(%sp)           | its name
        move.l  %d2, -(%sp)
        jsr     STR_CTOR
        lea     12(%sp), %sp
        move.l  %d2, %d0
        movea.l %d2, %a0
        move.l  -8(%a6), %d2
        unlk    %a6
        rts
