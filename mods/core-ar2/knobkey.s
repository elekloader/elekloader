| SPDX-License-Identifier: GPL-2.0-or-later
| core-ar2 0.34: ev_knob_key (knobkey.c). OS 1.74's knob set key
| handler 0x4003a544(view, event) takes a knob's push and release (keys
| 0x70..0x77, knob A..H in %d5) once it has the knob's parameter id in %d4
| and its store code in %d0: the site 0x4003a5fc (10 bytes) keeps the
| store code, and with no parameter id goes to 0x4003a91c (the key
| taken), as stock does. The site does the same, then
| offers the key to ev_knob_key; a handler that takes it ends stock's
| handler there as taken. Stock's path from 0x4003a606 loads every
| register it reads again (%d0, %d1, %a0, %a1 are free).

        .text
        .globl  core_knob_key_site

        .align  2
core_knob_key_site:
        move.l  %d0,-0x14(%a6)
        tst.l   %d4
        beq.s   1f
        move.l  0xc(%a6),-(%sp)           | the event
        move.l  %d5,-(%sp)                | knob 0..7
        move.l  %d4,-(%sp)                | parameter id
        move.l  %a2,-(%sp)                | the view
        jsr     core_knob_key
        lea     16(%sp),%sp
        tst.l   %d0
        bne.s   1f
        jmp     0x4003a606
1:      jmp     0x4003a91c
