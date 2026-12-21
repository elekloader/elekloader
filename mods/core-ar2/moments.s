| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.11: the sites of the moments (moments.c), OS 1.74. Each body is
| the routine's displaced first instructions, then a jump to the next one,
| called like the stock routine.
        .text
        .globl  core_sysex_site
        .globl  core_kit_select_body, core_kit_push_body, core_slot_clear_body, core_slot_paste_body
        .globl  core_slot_delete_body, core_slot_rename_site
        .globl  core_slot_copy_body
        .globl  core_kit_save_body, core_kit_reload_body, core_kit_reload_all_body
        .globl  core_machine_set_site, core_live_rec_site, core_machine_list_site
        .align  2

| 0x40083dd8, the SysEx router (data, len, iface), MIDI task: `lea
| -16(%sp),%sp; movem.l %d2-%d3/%a2-%a3,(%sp)`. A message a mod takes
| (ev_sysex_in nonzero) goes no further; any other goes on to stock.
core_sysex_site:
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     core_sysex_in
        lea     12(%sp),%sp
        tst.l   %d0
        beq.s   1f
        rts
1:      lea     -16(%sp),%sp
        movem.l %d2-%d3/%a2-%a3,(%sp)
        jmp     0x40083de0

core_kit_select_body:                   | 0x400a65f6 (working kits, kit, a, b)
        lea     -32(%sp),%sp
        movem.l %d2-%d5/%a2-%a5,(%sp)
        jmp     0x400a65fe
core_kit_push_body:                     | 0x4011f90a (kit data)
        lea     -24(%sp),%sp
        movem.l %d2-%d3/%a2-%a5,(%sp)
        jmp     0x4011f912
core_kit_save_body:                     | (0.37) 0x400b1208 (app, kit, name)
        lea     -60(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        jmp     0x400b1210
core_kit_reload_body:                   | (0.37) 0x400af13e (app)
        lea     -20(%sp),%sp
        movem.l %d2-%d4/%a2-%a3,(%sp)
        jmp     0x400af146
core_kit_reload_all_body:               | (0.37) 0x400b1386 (app)
        lea     -28(%sp),%sp
        movem.l %d2-%d4/%a2-%a5,(%sp)
        jmp     0x400b138e
| (0.37) 0x400bd1ba, the SRC machine setter (sound, machine, track, flag),
| UI task: ev_machine_set's handlers with pre 1, stock's body as a call,
| then the handlers with pre 0. The setter's result stays in %d0.
core_machine_set_site:
        link.w  %a6,#0
        move.l  %d2,-(%sp)
        move.l  16(%a6),-(%sp)          | track
        move.l  12(%a6),-(%sp)          | machine
        move.l  8(%a6),-(%sp)           | sound
        pea     1.w
        jsr     core_machine_set_tell
        lea     16(%sp),%sp
        move.l  20(%a6),-(%sp)          | flag
        move.l  16(%a6),-(%sp)
        move.l  12(%a6),-(%sp)
        move.l  8(%a6),-(%sp)
        jsr     core_machine_set_body
        lea     16(%sp),%sp
        move.l  %d0,%d2                 | its result
        move.l  16(%a6),-(%sp)
        move.l  12(%a6),-(%sp)
        move.l  8(%a6),-(%sp)
        clr.l   -(%sp)
        jsr     core_machine_set_tell
        lea     16(%sp),%sp
        move.l  %d2,%d0
        move.l  -4(%a6),%d2
        unlk    %a6
        rts
core_machine_set_body:                  | 0x400bd1ba's first two
        link.w  %a6,#-0x28
        movem.l %d2-%d6/%a2-%a4,(%sp)
        jmp     0x400bd1c2
| (0.37) 0x400b464c, live recording's trig write (this, track, note, vel,
| step): ev_live_rec's handlers first (core_live_rec_tell); one that takes
| the trig and stock records nothing (its caller ignores %d0). %d0, %d1,
| %a0 and %a1 are free at the entry.
core_live_rec_site:
        move.l  20(%sp),-(%sp)          | step
        move.l  20(%sp),-(%sp)          | vel
        move.l  20(%sp),-(%sp)          | note
        move.l  20(%sp),-(%sp)          | track
        jsr     core_live_rec_tell
        lea     16(%sp),%sp
        tst.l   %d0
        beq.s   1f
        rts
1:      link.w  %a6,#-48
        moveq   #12,%d0
        jmp     0x400b4652
| (0.37) 0x40034a54(store, slot), the project manager's DELETE of a slot:
| its first three instructions, then the rest of stock's.
core_slot_delete_body:
        move.l  %d2,-(%sp)
        moveq   #-1,%d0
        move.l  12(%sp),%d2
        jmp     0x40034a5c
| (0.37) 0x400519a2, the rename job's `jsr 0x40034e98` (keep2), the slot
| write (store, slot, name): the write, then core_slot_renamed(slot, its
| result); %d0 comes back as stock's.
core_slot_rename_site:
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     0x40034e98
        lea     12(%sp),%sp
        move.l  %d0,-(%sp)              | kept
        move.l  %d0,-(%sp)
        move.l  16(%sp),-(%sp)          | the slot (8 + 8)
        jsr     core_slot_renamed
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
        rts
core_slot_clear_body:                   | 0x40034bd2 (store, slot); the cmp after it sets the flags
        moveq   #-1,%d1
        move.l  8(%sp),%d0
        jmp     0x40034bd8
core_slot_paste_body:                   | 0x400351d2 (store, slot, from a file)
        link.w  %a6,#-56
        movem.l %d2-%d6/%a2,(%sp)
        jmp     0x400351da
core_slot_copy_body:                    | 0x4003502c (store, slot), 0.24
        link.w  %a6,#-28
        movem.l %d2-%d3/%a2,(%sp)
        jmp     0x40035034

| (0.39) 0x400bed90, the SRC machine list builder's end (the list's vector
| in %a2): `move.l 0x2c(%sp),-(%sp); jsr (pc)` to 0x400bc4cc, which frees
| the second group's vector. DISABLE moves to the list's end (machines.c),
| then both stock instructions, the argument left pushed as stock leaves it,
| and back to 0x400bed98. %d0, %d1, %a0, %a1 are free here.
core_machine_list_site:
        move.l  %a2,-(%sp)
        jsr     core_machine_list_order
        addq.l  #4,%sp
        move.l  0x2c(%sp),-(%sp)
        jsr     0x400bc4cc
        jmp     0x400bed98
