| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.11: the sequencer clock's two sites (seq.c), OS 1.74. The clock
| is the exception handler at 0x4009b0b4, one call a tick (96 a quarter
| note, also while stopped).
        .text
        .globl  core_seq_fired_site, core_seq_exit_site, core_seq_take_site
        .align  2

| 0x4009b68a in the clock's loop over the 13 tracks, after trig_fire
| (0x4009aa28) has filled the trig record at 0x42ac1704 for the track %d2's
| next step and it was copied to the trig queue: `tst.l 0x42ac1704`, whose
| flags the next instruction (beq) takes. Core notes the track (%d2), the
| queue slot the record went to (%d3) and the clock's per-track bytes (%a3:
| -0xa7 the step it made, -0xd the pattern flag), and whether the record
| holds a trig, then sets the same flags.
core_seq_fired_site:
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  %a3,-(%sp)
        move.l  %d3,-(%sp)
        move.l  %d2,-(%sp)
        jsr     core_seq_fired
        lea     12(%sp),%sp
        movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        tst.l   0x42ac1704
        rts

| 0x4009c00a, the clock's exit, after it restored the SR it entered with:
| `movem.l (%sp),%d0-%d7/%a0-%a6; lea 76(%sp),%sp`, then its rte. Every
| register is on the stack there, so core's part may use any.
core_seq_exit_site:
        jsr     core_seq_exit
        movem.l (%sp),%d0-%d7/%a0-%a6
        lea     76(%sp),%sp
        rte

| (0.34) 0x40120028 in the audio interrupt's trig queue intake
| (0x4011fb66), where a due entry of track %d2's queue slot %d6 is taken to
| play (6 bytes: the entry's address made in %a3, and %d1 set to 1). Core notes which
| slot the track's trig came from (core_trig_step), then does the same.
| A trig the clock queued (the usual one) is taken here, in %d1 and %a3, both
| set below anyway; any other goes to core_seq_take.
        .balign 16
core_seq_take_site:
        moveq   #12,%d1
        cmp.l   %d2,%d1
        bcs.s   1f
        moveq   #3,%d1
        cmp.l   %d6,%d1
        bcs.s   1f
        move.l  %d2,%d1
        lsl.l   #2,%d1
        add.l   %d6,%d1
        lea     core_seq_queued,%a3
        lea     (%a3,%d1.l*4),%a3
        move.l  (%a3),%d1
        beq.s   1f
        clr.l   (%a3)
        lea     core_seq_taken,%a3
        move.l  %d1,(%a3,%d2.l*4)
        movea.l %d5,%a3
        adda.l  %d4,%a3
        moveq   #1,%d1
        rts
1:      lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  %d6,-(%sp)
        move.l  %d2,-(%sp)
        jsr     core_seq_take
        addq.l  #8,%sp
        movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        movea.l %d5,%a3
        adda.l  %d4,%a3
        moveq   #1,%d1
        rts
