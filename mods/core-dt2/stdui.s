| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-dt2 1.3 and core-dn2 0.6: the firmware calls std.c's helpers make.
| ColdFire V4; assemble with -mcpu=54455. Both cores build it; in .sdata.std,
| after every older file's code. The firmware's addresses are each core's
| (mod.json):
|
|   OP_NEW, ITEM_CTOR, MENU_ADD, FN_MGR  as settings.s's core_additem uses them
|   STR_NEW   std::string(dst, const char *, alloc): 0x401e7e7a / 0x401ceab8
|   LED_FN    the LED setter (mgr, logical, layer, value): 0x400308e0 / 0x4002c318
|             (the same routine on both IIs; fw_led_set on the Digitakt II)

        .section .sdata.std.text, "ax"

| core_std_addrow(menu, const void *const cbs[4], payload): a SETTINGS row, the
| firmware's 0x54-byte MenuItem with four std::function objects (label,
| select, draw, change, from cbs), each holding payload as its first word,
| added to the menu: core-dt2's rows.s core_addrow, for both cores.
        .globl  core_std_addrow
core_std_addrow:
        link    %a6, #-64
        lea     -12(%sp), %sp
        movem.l %d2/%a2-%a3, (%sp)
        movea.l 8(%a6), %a2             | the menu
        movea.l 12(%a6), %a3            | the four callbacks
        lea     -64(%a6), %a0
        moveq   #3, %d2
1:      move.l  16(%a6), (%a0)          | the payload
        clr.l   4(%a0)
        move.l  #FN_MGR, %d0
        move.l  %d0, 8(%a0)
        move.l  (%a3)+, %d0
        move.l  %d0, 12(%a0)
        lea     16(%a0), %a0
        subq.l  #1, %d2
        bpl.s   1b
        pea     0x54.w
        jsr     OP_NEW
        addq.l  #4, %sp
        move.l  %d0, %d2
        beq.s   9f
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

| A std row's label: called as a std::function returning a std::string,
| built at a0 (the return slot), d0 returning a0; its storage at 4(sp) holds
| the payload, the mod's struct core_setting, whose first word is the name.
        .globl  core_setting_label
core_setting_label:
        link    %a6, #-4
        move.l  %d2, -(%sp)
        move.l  %a0, %d2
        movea.l 8(%a6), %a1             | the storage
        movea.l (%a1), %a1              | the struct core_setting
        pea     -1(%a6)                 | the allocator, a byte on the frame
        move.l  (%a1), -(%sp)           | its name
        move.l  %d2, -(%sp)
        jsr     STR_NEW
        lea     12(%sp), %sp
        move.l  %d2, %d0
        movea.l %d2, %a0
        move.l  -8(%a6), %d2
        unlk    %a6
        rts

| core_std_led(mgr, logical, layer, value): the stock LED setter
        .globl  core_std_led
core_std_led:
        jmp     LED_FN

| core_std_song(settings) -> the ProjectSettings' song mode word, 0..2: the
| firmware's getter (SONG_GET 0x4004b340 / 0x40047386; its setter
| 0x4004b2da / 0x40047320 clamps to 0..2 and stores it at +48 of the
| settings' data). 0 one pattern, 1 song mode, 2 a chain (the pattern
| select's several picks, 0x400f8f30 / its twin).
        .globl  core_std_song
core_std_song:
        jmp     SONG_GET

| Where std.c reads the firmware (each core's mod.json):
|   EDIT_STATE   the editor state singleton's global (0x44f370c0 /
|                0x446488c8; its getter 0x401998c0 / 0x4018b2a4 allocates
|                0x2f8 bytes), +0x270..+0x272 GRID, LIVE and STEP REC as
|                their setters 0x4005ac9c, 0x4005ad5a, 0x4005ad9c /
|                0x40055d48, 0x40055e06, 0x40055e48 write them (the
|                Digitone mk1's +0x168..+0x16a)
|   PROJECT_PTR  the project singleton's global (0x44f370a0 / 0x446488d0;
|                getter 0x40198b7e / 0x4018ac5a): its ProjectSettings at
|                +48 (0x40041d18 / 0x4003e40e)
|   FW_PATTERN   the sequencer's active pattern pointer, as the setter
|                0x400d756e / 0x400d93b0 stores its first argument
|                (0x4316501c / 0x42c5b9a0; the Digitone mk1's 0x4138e214)
|   PATTERNS, PATTERN_SIZE  the 128 live patterns: k at PATTERNS +
|                PATTERN_SIZE k (0x41776cb8 + 121740 k / 0x4121998c +
|                122478 k, as 0x40034056 / 0x4002f4cc index them by the
|                pattern number, 0..127)
|   PARAM_TABLE, PARAM_COUNT  the parameter records (60 bytes, +4 the sound
|                slot; the slot accessor 0x400da03c / 0x400dbe28 reads it)
|   SLOT_LAST    the setter's last slot (70 / 100)
        .balign 4
        .globl  core_std_addr
core_std_addr:
        .long   EDIT_STATE, PROJECT_PTR, FW_PATTERN, PATTERNS, PATTERN_SIZE
        .long   PARAM_TABLE, PARAM_COUNT, SLOT_LAST

        .balign 4
