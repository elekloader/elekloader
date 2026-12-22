| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-mc 0.5 and core-ms 0.5 (Model:Cycles and Model:Samples 1.13): the
| parts of the standard events (std1, std.c) that call the firmware by its
| addresses, which mod.json gives each Model (the C file sees none of them).
| ColdFire V4; assemble with -mcpu=54455. Model:Cycles' addresses:
|
|   MIDI_RESOLVE  the MIDI sender's port resolver (0x40082686): MIDI
|                 CONFIG's output as the sender's port (2 USB, 3 DIN, 4
|                 both, else 1: nowhere)
|   MIDI_UP       nonzero once MIDI is up (0x40fe4228): the sender sends
|                 nothing before
|   OP_NEW        operator new(size) -> d0 (0x400802e0)
|   ITEM_CTOR     MenuItem(this, label, select, draw, change, id, step)
|                 (0x400734b0)
|   MENU_ADD      Menu::addItem(menu, item) (0x40072ce6)
|   STR_CTOR      std::string(this, const char *, allocator &) (0x400f980c)
|
| Nothing here is at a site: std.c's handlers on core's own events call it.

        .section .sdata.stdfw, "ax"
        .balign 4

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
1:      jsr     MIDI_RESOLVE            | 1..4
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
| A row of the firmware's own (a 0x54-byte MenuItem, as Device Config's are
| built) at the end of the menu ev_settings gives, whose label and select
| carry s as their std::function's payload: the stock calls each with the
| functor's address first, the payload in its first word. The label is
| core_setting_label below, the select std.c's core_std_setting_select;
| draw and change do nothing (core_std_setting_none). Their manager is
| core_std_fn_mgr below. From an ev_settings handler.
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
        move.l  #core_std_fn_mgr, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_setting_label, %d0
        move.l  %d0, 12(%a0)
        lea     -48(%a6), %a0           | select: payload = s
        move.l  %a3, (%a0)
        clr.l   4(%a0)
        move.l  #core_std_fn_mgr, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_std_setting_select, %d0
        move.l  %d0, 12(%a0)
        lea     -32(%a6), %a0           | draw: nothing
        clr.l   (%a0)
        clr.l   4(%a0)
        move.l  #core_std_fn_mgr, %d0
        move.l  %d0, 8(%a0)
        move.l  #core_std_setting_none, %d0
        move.l  %d0, 12(%a0)
        lea     -16(%a6), %a0           | change: nothing, payload = the menu
        move.l  %a2, (%a0)
        clr.l   4(%a0)
        move.l  #core_std_fn_mgr, %d0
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
| core_setting, whose first word is the name; d0 returns a0 (as the
| stock's labels, 0x40031e18).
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

| core_std_fn_mgr(dest, src, op): the std::function manager of these
| functors, whose payload lives in the functor's own 8 bytes: 0 its type
| (none: 0), 1 a pointer to the payload (src itself), 2 a copy (the 8
| bytes), 3 the end (nothing to free). -> 0. The firmware's own managers
| keep their lambdas on the heap; this one needs no heap.
        .globl  core_std_fn_mgr
core_std_fn_mgr:
        movea.l 4(%sp), %a0             | dest
        movea.l 8(%sp), %a1             | src
        move.l  12(%sp), %d0
        beq.s   0f
        subq.l  #1, %d0
        beq.s   1f
        subq.l  #1, %d0
        bne.s   9f
        move.l  (%a1), (%a0)            | 2: clone
        move.l  4(%a1), 4(%a0)
        bra.s   9f
0:      clr.l   (%a0)                   | 0: no type_info
        bra.s   9f
1:      move.l  %a1, (%a0)              | 1: the payload is in src
9:      moveq   #0, %d0
        rts

| Last in "sources" and in the link: .run ends on a multiple of 4, so mods
| linked after core keep their alignment.
        .balign 4
