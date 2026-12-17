| SPDX-License-Identifier: GPL-2.0-or-later
| core-ar2 0.34: the sites of the sample services (samples.c;
| elekloader/sdk/include/analog-rytm-mk2/samples.h). Every address is OS
| 1.74's. A function's site is its first whole instructions, which its
| _stock body re-emits before jumping back in.
        .text
        .globl  core_span_site
        .globl  core_sound_rows_site
        .align  2

| 0x4011bf44(STA, END, frames) -> %d0 the start frame, %d1 the end frame,
| in the audio interrupt, 8 times a block. Both callers (0x4011c2a4,
| 0x4011c84c) point %a2 at the track's sound block, track t's at
| 0x8000f776 + 0x54 (t + 1). With a span set for t, its frames; else
| stock's. Only %d0 and %d1 change, as in stock's (it keeps the MAC's
| accumulators to itself; core leaves them alone).
        .equ    BLOCK0, 0x8000f776 + 0x54       | track 0's %a2
core_span_site:
        move.l  %a2,%d0
        subi.l  #BLOCK0,%d0
        cmpi.l  #12 * 0x54,%d0
        bcc.w   9f                              | not a track's block (unsigned)
        | the track without a divide (trig path R8a): t = offset x 781 >>
        | 16, exact for every multiple of 0x54 below 12 x 0x54; an offset
        | that isn't one is refused by t x 0x54 != offset
        move.l  %d0,%d1
        mulu.w  #781,%d1
        swap    %d1
        mvz.w   %d1,%d1
        mulu.w  #0x54,%d1
        cmp.l   %d0,%d1
        bne.w   9f
        mulu.w  #781,%d0
        swap    %d0
        mvz.w   %d0,%d0                         | the track
        move.l  %a0,-(%sp)
        lea     core_span_sel,%a0
        mvz.b   (%a0,%d0.l),%d1                 | 0 none, 1 or 2 its buffer
        beq.w   8f
        move.l  %a1,-(%sp)
        move.l  %d2,-(%sp)
        | the track's voice not playing: the span as set, without the call
        | (core_span_answer moves nothing then; comparison F3)
        lea     0x4025a3a0,%a1                  | VOICE_OF: track -> voice
        mvz.b   (%a1,%d0.l),%d2
        cmpi.l  #8,%d2
        bcc.w   5f
        lea     0x40291138,%a1                  | VOICE_OWNER: voice -> track
        mvz.b   (%a1,%d2.l),%d2
        cmp.l   %d0,%d2
        bne.w   5f
        lea     0x4025a3a0,%a1
        mvz.b   (%a1,%d0.l),%d2
        mulu.w  #0x5c,%d2
        movea.l %d2,%a1
        adda.l  #0x80005b30,%a1                 | VREC(v)
        tst.b   0x28(%a1)                       | V_PLAYING
        beq.w   5f
        | playing, nothing armed and the position inside the span: the span
        | as set, without the call (core_span_answer moves nothing then;
        | trig path R2). Forward [start, end): pos < end. Backwards
        | [end, start]: end <= pos <= start. Else the C routine.
        lea     core_span_pend_on,%a0
        tst.b   (%a0,%d0.l)
        bne.s   7f
        subq.l  #1,%d1
        lsl.l   #3,%d1
        lea     core_span_v,%a0
        adda.l  %d1,%a0
        move.l  %d0,%d1
        lsl.l   #4,%d1
        adda.l  %d1,%a0                         | core_span_v[t][sel - 1]
        move.l  4(%a1),%d2                      | V_POS
        move.l  4(%a0),%d1                      | end
        cmp.l   (%a0),%d1
        blt.s   6f                              | end < start: backwards
        cmp.l   %d1,%d2
        bge.s   7f                              | pos >= end
        cmp.l   0x14(%a1),%d2
        bge.s   7f                              | pos >= V_FRAMES (the top's cap)
        bra.s   4f
6:      cmp.l   %d1,%d2
        blt.s   7f                              | pos < end
        cmp.l   (%a0),%d2
        bgt.s   7f                              | pos > start
4:      move.l  (%a0),%d0                       | start; %d1 end
        move.l  (%sp)+,%d2
        movea.l (%sp)+,%a1
        movea.l (%sp)+,%a0
        rts
7:      move.l  (%sp)+,%d2
        move.l  %d0,-(%sp)
        jsr     core_span_answer                | samples.c: %d0 start, %d1 end
        addq.l  #4,%sp
        movea.l (%sp)+,%a1
        movea.l (%sp)+,%a0
        rts
5:      lsl.l   #4,%d0                          | core_span_v[t][sel - 1]: 16 bytes a track,
        subq.l  #1,%d1                          | 8 a buffer
        lsl.l   #3,%d1
        add.l   %d1,%d0
        lea     core_span_v,%a1
        move.l  4(%a1,%d0.l),%d1                | end
        move.l  (%a1,%d0.l),%d0                 | start
        move.l  (%sp)+,%d2
        movea.l (%sp)+,%a1
        movea.l (%sp)+,%a0
        rts
8:      movea.l (%sp)+,%a0
9:      move.l  %d3,-(%sp)                      | stock's first two instructions
        move.l  #0x44444444,%d3
        jmp     0x4011bf4c

| 0x400ef184, in the sound setup menu's constructor 0x400eef2e: the call
| that adds row 1 (0x400727f2(view, row)) and the stack clean-up after it
| (6 bytes). Core adds the row, then the mods' rows (core_sound_rows_add),
| and cleans up the stack as stock does.
core_sound_rows_site:
        move.l  8(%sp),-(%sp)                   | the row
        move.l  8(%sp),-(%sp)                   | the view
        jsr     (%a5)
        addq.l  #8,%sp
        move.l  4(%sp),-(%sp)                   | the view
        move.l  %a5,-(%sp)                      | the add routine
        jsr     core_sound_rows_add
        addq.l  #8,%sp
        movea.l (%sp)+,%a0
        lea     0x20(%sp),%sp
        jmp     (%a0)

| (0.34) the rate: 0x4011c686 in 0x4011c1e0's loop over the voices
| (6 bytes: the step's last scaling and the move to the voice's record),
| just before the step in %d0 is stored at -0x68(%a0) (R + 0x0c). %a1 is past the voice's entry in the
| voice -> track list 0x40291138, so -1(%a1) is the track; R + 0x18 is
| -0x5c(%a0) after the lea. Live after it: every register but %d0, %d1 and
| %d6. With a rate set for the track (core_rate_w), samples.c's
| core_rate_step answers the step. It uses no MAC (the loop's next mac.l
| counts on ACC0 = 0).
        .globl  core_rate_site
core_rate_site:
        asr.l   #1,%d0
        lea     0x5c(%a0),%a0
        moveq   #0,%d1
        move.b  -1(%a1),%d1                     | the track
        cmpi.l  #12,%d1
        bcc.s   9f
        move.l  %a0,-(%sp)
        move.l  %a1,-(%sp)
        lea     core_rate_w,%a1
        move.l  (%a1,%d1.l*4),%d6               | w
        beq.s   8f                              | stock's step
        | the memo (trig path R3): the step answered last for this w and b
        | (b: stock's step in mode 2, SCALE; else the rate factor >> 3)
        lsl.l   #4,%d1
        lea     core_rate_memo,%a1
        adda.l  %d1,%a1                         | core_rate_memo[t]
        cmp.l   (%a1),%d6
        bne.s   7f
        andi.l  #0xc0000000,%d6
        cmpi.l  #0x80000000,%d6
        bne.s   6f
        move.l  %d0,%d1                         | mode 2: b = stock's step
        bra.s   5f
6:      move.l  -0x5c(%a0),%d1
        lsr.l   #3,%d1                          | b = the rate factor >> 3
5:      cmp.l   4(%a1),%d1
        bne.s   7f
        move.l  8(%a1),%d0                      | the memo's step
        bra.s   8f
7:      move.l  %a1,%d1
        subi.l  #core_rate_memo,%d1
        lsr.l   #4,%d1                          | the track again
        move.l  -0x5c(%a0),%d6                  | R + 0x18, the slot's rate factor
        move.l  %d6,-(%sp)
        move.l  %d1,-(%sp)
        move.l  %d0,-(%sp)
        jsr     core_rate_step
        lea     12(%sp),%sp
8:      movea.l (%sp)+,%a1
        movea.l (%sp)+,%a0
9:      rts
