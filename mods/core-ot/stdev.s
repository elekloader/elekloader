| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core for the Octatrack, OS 1.40C: two events std1 needs that the bus did not
| have (core-ot 0.43). ColdFire V4 (MCF5445x); assemble with -mcpu=54455.
|
| The code is in .sdata.stdev, which the SDK's link script puts after every
| other part of .run, so 0.42's .run stays the first part of 0.43's.
|
|   0x4003af94  lea -44(sp),sp ; movem.l d2-d3/a2,(sp)   ev_crash (a jmp)
|   0x400a1e68  tst.l 0x46107568                         ev_seq_tick (a jsr)
        .section .sdata.stdev, "ax"

| ---- ev_crash: a CPU exception, before stock's dump and halt -------------------
| Every vector the OS has not given a handler of its own is 0x40000d74: it masks
| every interrupt, keeps sp (the exception frame: the format/vector word, then
| the PC) in 0x460ba974 and calls the fault routine in 0x460ba970 with it. The
| sys task's start sets that to 0x4003af94 (0x40040b84, 0x40040b9c), which
| writes the frame to UART1 and halts. The site is its first two instructions:
| the handlers run first, with the frame. Handlers: void f(const void *frame),
| with every interrupt masked; nothing the OS does runs after them.
        .globl  core_crash
core_crash:
        move.l  %a2, -(%sp)
        lea     ev_crash, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        move.l  8(%sp), -(%sp)          | the frame (past a2 and the return)
        movea.l %d0, %a0
        jsr     (%a0)
        addq.l  #4, %sp
        bra.s   1b
2:      movea.l (%sp)+, %a2
        lea     -44(%sp), %sp           | the instructions this replaced
        movem.l %d2-%d3/%a2, (%sp)
        jmp     0x4003af9c

| ---- ev_seq_tick: the sequencer's timer interrupt ------------------------------
| The sequencer's one interrupt, 0x400a1e0c (installed by 0x400a1050 for vector
| 0x60, DMA timer 1 at 0xfc048060), runs each of its ticks: it acknowledges the
| timer, sends the clock bytes, lowers its mask to level 2 (0x400a1e64) and then
| runs the clock and the step engine. The site is the instruction after that
| (was: tst.l 0x46107568, whose flags the next bne reads): the handlers run each
| tick, playing or not, at interrupt level 2. Every register is the
| interrupt's own (it saved them all); d0-d1/a0-a1 are kept here anyway.
| Handlers: void f(void): keep them short.
        .globl  core_seq_tick
core_seq_tick:
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0/%a2, (%sp)
        lea     ev_seq_tick, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        jsr     (%a0)
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0/%a2
        lea     16(%sp), %sp
        tst.l   0x46107568              | the instruction this replaced, last:
        rts                             | its flags go on to stock's bne
