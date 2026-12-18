| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.15: the sound a trig plays (sound.c). OS 1.74.
|
| 0x4011f5c4 (item, track) pushes a sound to the engine: a kit's sound on a
| plain trig or a kit apply, a pool sound on a sound lock. It is called from
| the audio interrupt (0x4011fb66) and from the UI's kit apply. At 0x4011f5f6
| the machine check has passed, a2 is the sound item and d2 the track, and
| stock pushes the push's arguments: `move.l %d2,-(%sp); pea 20(%a2)`, then
| `jsr 0x4011dace` (PC-relative, left in place). Core's jmp site pushes the
| same two arguments, files the item for the track in core_trig_items and
| rejoins at the jsr (0x4011f5fc). a0 is free there (the jsr's callee is
| called with its arguments on the stack).
        .text
        .globl  core_trig_sound
        .align  2

core_trig_sound:
        move.l  %d2,-(%sp)
        pea     20(%a2)
        cmpi.l  #12,%d2
        bcc.s   1f
        lea     core_trig_items,%a0
        move.l  %a2,(%a0,%d2.l*4)
1:      jmp     0x4011f5fc
