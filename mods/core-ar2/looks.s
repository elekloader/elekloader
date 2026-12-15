| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.13: knob looks (looks.c). Two stock lookups, from their first
| instruction:
|
| 0x400ff5c2, uirec(id): `move.l 4(%sp),%d1; cmpi.l #469,%d1`. Stock's body
| touches only %d0 and %d1, so this keeps %a0 and %a1 as it found them.
|
| 0x40006ff0, range(id), with the 12 bytes' place in %a0: `move.l %d2,-(%sp);
| move.l 8(%sp),%d0`. It answers that place in %d0, as stock.
|
| 0x400a85e8, a knob's graphic (set, id, value, ...), vtable +88 of the
| knob sets: `lea -16(%sp),%sp; movem.l %d2-%d5,(%sp)`. The value argument
| becomes core_knob_dial(id, value) before stock's body runs (stock's body
| rewrites its arguments too). Before that (0.34), core_number_look
| draws a number look's text from the mod (frame: 8 id, 12 value, 24
| bitmap, 28 x, 32 y) and returns without stock's body when it did.

        .text
        .globl  core_uirec_hook, core_range_hook, core_graphic_hook

        .align  2
core_uirec_hook:
        move.l  %a1,-(%sp)
        move.l  %a0,-(%sp)
        move.l  12(%sp),-(%sp)            | id
        jsr     core_uirec
        addq.l  #4,%sp
        move.l  (%sp)+,%a0
        move.l  (%sp)+,%a1
        rts

        .align  2
core_range_hook:
        move.l  %a0,-(%sp)
        move.l  8(%sp),-(%sp)             | id
        move.l  %a0,-(%sp)                | out
        jsr     core_param_range
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
        rts

        .align  2
core_graphic_hook:
        move.l  32(%sp),-(%sp)            | y      (0.34: a number look's text,
        move.l  32(%sp),-(%sp)            | x       core_number_look, looks.c)
        move.l  32(%sp),-(%sp)            | bitmap
        move.l  24(%sp),-(%sp)            | value
        move.l  24(%sp),-(%sp)            | id
        jsr     core_number_look
        lea     20(%sp),%sp
        tst.l   %d0
        beq.s   1f
        rts                               | drawn: stock's graphic is not called
1:      move.l  12(%sp),-(%sp)            | value
        move.l  12(%sp),-(%sp)            | id
        jsr     core_knob_dial
        addq.l  #8,%sp
        move.l  %d0,12(%sp)
        lea     -16(%sp),%sp
        movem.l %d2-%d5,(%sp)
        jmp     0x400a85f0

| 0x40037b0e, in the small knob draw 0x40037a56 (the SAMPLE view's +0x94
| and stock's page rows): the UI record's flags read into %d0 and their
| bit 19 tested (keep the label while turned or locked: SMP's, whose dial
| prints the number). With no dial drawn (%d6.b, page 2 of the SMPL page) and a
| knob face on the id (%d2: a machine's knob), bit 19 is ignored, so the
| value text shows there when turned or locked; stock's own knobs and the
| pages with a dial keep stock's rule (page2-label trace, decided
| 2026-12-06).
        .globl  core_label_site
core_label_site:
        move.l  %a6,%d0
        tst.b   %d6
        beq.s   1f                      | a dial is drawn: stock's test
        btst    #19,%d0
        beq.s   1f
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        clr.l   -(%sp)
        move.l  %d2,-(%sp)
        jsr     core_knob_face
        addq.l  #8,%sp
        tst.l   %d0
        movem.l (%sp),%d0-%d1/%a0-%a1   | movem and lea keep the flags
        lea     16(%sp),%sp
        beq.s   1f                      | no face: stock's knob
        jmp     0x40037b16              | as if bit 19 were clear
1:      btst    #19,%d0
        jmp     0x40037b14              | stock's bne on it

| (0.34) the SAMPLE view's knob draw (vtable slot 0x401e34b4, stock's
| 0x40037a56): looks.c's core_knob_draw_adjust may change its value and
| locked arguments on the stack, then stock's draws (with a copy of the ten
| arguments), then looks.c's core_knob_draw_after draws over it.
        .globl  core_knob_draw_site
        .align  2
core_knob_draw_site:
        pea     4(%sp)                          | the arguments: view, gfx, cx, cy, id, value, ?, locked, turned, compact
        jsr     core_knob_draw_adjust
        addq.l  #4,%sp
        .rept   10
        move.l  40(%sp),-(%sp)                  | the ten arguments again, last first
        .endr
        jsr     0x40037a56
        lea     40(%sp),%sp
        pea     4(%sp)
        jsr     core_knob_draw_after
        addq.l  #4,%sp
        rts

| (0.34) the name popup's draw 0x40037300(w, gfx), from its entry
| (8 bytes: its frame and saved registers), through
| screen.c's core_name_popup, which calls stock's through
| core_name_popup_stock.
        .globl  core_name_popup_stock
core_name_popup_stock:
        link.w  %a6,#-0x1c
        movem.l %d2-%d4/%a2-%a3,(%sp)
        jmp     0x40037308
