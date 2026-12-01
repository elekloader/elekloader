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

| The sound setup menu's build, 0x400ef184: stock's jsr (%a5) adds the
| MACHINE row (view, row on the stack), then lea 0x20(%sp),%sp. Add it, then
| the SMPL MACHINE row smpl_menu_row makes, if any.
        .globl  smpl_menu_s
        .align  2
smpl_menu_s:
        move.l  8(%sp),-(%sp)           | row
        move.l  8(%sp),-(%sp)           | view
        jsr     (%a5)                   | 0x400727f2, add a row
        addq.l  #8,%sp
        move.l  4(%sp),-(%sp)           | view
        jsr     smpl_menu_row
        addq.l  #4,%sp
        tst.l   %d0
        beq.s   1f
        move.l  %d0,-(%sp)              | our row
        move.l  8(%sp),-(%sp)           | view
        jsr     (%a5)
        addq.l  #8,%sp
1:      movea.l (%sp)+,%a0
        lea     0x20(%sp),%sp
        jmp     (%a0)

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

| Stock's SRC machine setter, 0x400bd1ba (sound, machine, track, flag):
| smpl_src_before notes the SMPL machine the sound runs, stock's body runs
| as a call (smpl_src_orig: its link and movem, then 0x400bd1c2), and
| smpl_src_after writes the new SMPL machine's defaults if it changed. The
| setter's result stays in %d0.
        .globl  smpl_src_s
        .align  2
smpl_src_s:
        move.l  12(%sp),-(%sp)          | track
        move.l  8(%sp),-(%sp)           | sound
        jsr     smpl_src_before
        addq.l  #8,%sp
        move.l  %d0,-(%sp)              | before
        move.l  20(%sp),-(%sp)          | flag
        move.l  20(%sp),-(%sp)          | track
        move.l  20(%sp),-(%sp)          | machine
        move.l  20(%sp),-(%sp)          | sound
        jsr     smpl_src_orig
        lea     16(%sp),%sp
        move.l  %d0,-(%sp)              | the setter's result
        move.l  4(%sp),-(%sp)           | before
        move.l  24(%sp),-(%sp)          | track
        move.l  20(%sp),-(%sp)          | sound
        jsr     smpl_src_after
        lea     12(%sp),%sp
        move.l  (%sp)+,%d0
        addq.l  #4,%sp                  | before
        rts

smpl_src_orig:
        link.w  %a6,#-0x28
        movem.l %d2-%d6/%a2-%a4,(%sp)
        jmp     SRC_BODY
