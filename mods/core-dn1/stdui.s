| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-dn1 5.6: std.c's firmware locations, from mod.json's defsym (1.43's,
| and 1.44's in its port). ColdFire V4; assemble with -mcpu=54455.
|
|   ITEM_CTOR   MenuItem(this, label, select, draw, change, id, step)
|   FN_MGR      a std::function manager for a 4-byte payload
|   STR_CTOR    std::string(this, const char *, allocator &)
|   LED_SET     the LedManager's set(mgr, led, state, colour): 0x40016e62,
|               the same bytes at the same address in 1.43 and 1.44
|   EDIT_STATE  the editor state singleton's global (0x419efdd8; 1.44
|               0x419f0dd8: its getter 0x40149dec, 1.44 0x4014a060, the same
|               code), whose +0x168..+0x16a are GRID, LIVE and STEP REC
|
| Its section is placed after every other file's code and data (std.c's
| comment says why), so the symbols of 5.5 keep their places.

        .section .sdata.stdui, "ax"

| core_setting_label: a row's label, as stock's MenuItem calls it, a
| std::function returning a std::string: the string to build is at %a0 (the
| hidden result), the functor's address the first stack argument, its first
| word core_setting_add's payload, the mod's struct core_setting, whose first
| word is the name; %d0 returns %a0 (digihealth's item_label builds its own
| the same way).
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

        .globl  core_std_item_ctor, core_std_led
core_std_item_ctor:
        jmp     ITEM_CTOR
core_std_led:
        jmp     LED_SET

        .balign 4
        .globl  core_std_fn_mgr, core_std_edit_state
core_std_fn_mgr:
        .long   FN_MGR
core_std_edit_state:
        .long   EDIT_STATE

| The end of core's .run: 5.5's was 14773 bytes, and the linker puts the
| next mod's .run right after it, unaligned. 5.6 ends at 5.5's length plus a
| multiple of 4, so every mod linked after core keeps the alignment it had
| with 5.5 (digiswarm 0.3 has a branch target that is even only so).
        .byte   0
