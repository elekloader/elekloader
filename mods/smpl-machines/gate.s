| SPDX-License-Identifier: GPL-2.0-or-later
| smpl-machines: its code sites (core-ar2 0.23 owns the sample-trig intake,
| where smpl_gate runs as an ev_sample_intake handler).
        .text

| The audio side's routine that puts a sound on a track, 0x4011f60a
| (sound, track): smpl_apply notes it, then stock's first two instructions
| (lea -16(%sp),%sp; movem.l %d2-%d4/%a2,(%sp)) and on.
        .globl  smpl_apply_s
        .align  2
smpl_apply_s:
        move.l  8(%sp),-(%sp)           | track
        move.l  8(%sp),-(%sp)           | sound
        jsr     smpl_apply
        addq.l  #8,%sp
        lea     -16(%sp),%sp
        movem.l %d2-%d4/%a2,(%sp)
        jmp     APPLY_BODY

| The row's label, a functor invoker returning a std::string (into %a0), as
| stock's MACHINE label 0x400ee184 does with "MACHINE".
        .globl  smpl_row_label_s
        .align  2
smpl_row_label_s:
        link.w  %a6,#-4
        move.l  %d2,-(%sp)
        pea     -1(%a6)                 | the allocator
        pea     smpl_row_text
        move.l  %a0,%d2
        move.l  %a0,-(%sp)
        jsr     STRING_INIT
        lea     12(%sp),%sp
        move.l  %d2,%d0
        move.l  -8(%a6),%d2
        unlk    %a6
        rts


| the machine list's row label: stock's label functor invoker, (out in %a0,
| functor, row) -> the std::string at out, from smpl_list_label(row)
        .globl  smpl_list_label_s
        .align  2
smpl_list_label_s:
        link.w  %a6,#-4
        move.l  %d2,-(%sp)
        move.l  %a0,%d2                 | out
        move.l  12(%a6),-(%sp)          | the row
        jsr     smpl_list_label
        addq.l  #4,%sp
        pea     -1(%a6)                 | the allocator
        move.l  %d0,-(%sp)
        move.l  %d2,-(%sp)
        jsr     STRING_INIT
        lea     12(%sp),%sp
        move.l  %d2,%d0
        movea.l %d2,%a0
        move.l  -8(%a6),%d2
        unlk    %a6
        rts

