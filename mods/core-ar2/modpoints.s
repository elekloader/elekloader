| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.36: three points where a mod changes what stock plays, OS 1.74
| (modpoints.c; analog-rytm-mk2/seq.h).
        .text
        .globl  core_trig_vel_site, core_param_block_site, core_analog_frame_site
        .align  2

| 0x4009b00c, in the sequencer's trig fire (0x4009aa28, the clock's
| software interrupt; frame 88, the track at 92(%sp)), where the trig's
| velocity is read: `move.l 60(%sp),%d0; adda.l %a2,%a3`. The step's own
| velocity, shifted left 8, is at 72(%sp), -1 for none. With ev_trig_vel
| handlers, the velocity goes through them and back into both words; with
| none, the two instructions alone. %d1, %a0 and %a1 are kept.
core_trig_vel_site:
        tst.l   ev_trig_vel
        beq.s   9f
        lea     -12(%sp),%sp
        movem.l %d1/%a0-%a1,(%sp)
        move.l  72(%sp),-(%sp)          | the velocity (60 + 12)
        move.l  108(%sp),-(%sp)         | the track (92 + 12 + 4)
        jsr     core_trig_vel_tell
        addq.l  #8,%sp
        move.l  %d0,72(%sp)
        moveq   #-1,%d1
        cmp.l   84(%sp),%d1             | the step's own (72 + 12)
        beq.s   1f
        move.l  %d0,%d1
        lsl.l   #8,%d1
        move.l  %d1,84(%sp)
1:      movem.l (%sp),%d1/%a0-%a1
        lea     12(%sp),%sp
9:      move.l  60(%sp),%d0
        adda.l  %a2,%a3
        jmp     0x4009b012

| 0x4012101a, in the audio interrupt: `jsr 0x4009e7fc` (keep2), stock's
| LFO pass over the tracks' parameter words, once a block, its one argument
| on the stack. With ev_param_block handlers they run before (pre 1) and
| after (pre 0) it; with none, the pass alone.
core_param_block_site:
        tst.l   ev_param_block
        bne.s   1f
        jmp     0x4009e7fc
1:      pea     1.w
        jsr     core_param_block_tell
        addq.l  #4,%sp
        move.l  4(%sp),-(%sp)
        jsr     0x4009e7fc
        addq.l  #4,%sp
        clr.l   -(%sp)
        jsr     core_param_block_tell
        addq.l  #4,%sp
        rts

| 0x401214d0, at the audio render's end: `jsr 0x4007a5a4` (keep2), stock's
| send of the analog voices' control frame (0x800063c0, pushed as its one
| argument), once a block. With ev_analog_frame handlers they run first,
| given the frame; with none, the send alone.
core_analog_frame_site:
        tst.l   ev_analog_frame
        beq.s   1f
        move.l  4(%sp),-(%sp)
        jsr     core_analog_frame_tell
        addq.l  #4,%sp
1:      jmp     0x4007a5a4
