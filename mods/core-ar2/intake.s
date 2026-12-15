| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.23: ev_sample_intake, at the render's call of the sample
| layer's trig intake (0x40121134, `jsr 0x4011c1e0`, OS 1.74; SKIPS.md,
| "The sample intake (0.23)"). The render ORs the voices whose sample layer
| starts this block into %d3 and those that stop into %d5 (0x401210ee,
| 0x401210f8), pushes %d5 then %d3 and calls 0x4011c1e0, which takes voice 0
| and hands the rest to 0x4011c6b8 through 0x8000586c; the render pushes %d5
| and %d3 again for 0x4011c6b8 (0x4012127e), which stops voices 1..7 by %d5.
| Nothing else reads %d3 or %d5 between the two calls, and 0x4011c1e0 keeps
| them (C). So the handlers' masks go into both the registers and the pushed
| copies, and both routines see them. With no handler the site is stock's
| call and one test.
| (0.35) In .text.core_hot, from a 16-byte line.
        .section .text.core_hot, "ax", @progbits
        .globl  core_sample_intake_s
        .balign 16
core_sample_intake_s:
        tst.l   ev_sample_intake
        beq.s   9f
        move.l  %d5,-(%sp)              | masks[1]: stops
        move.l  %d3,-(%sp)              | masks[0]: starts
        pea     (%sp)
        jsr     core_sample_intake
        addq.l  #4,%sp
        move.l  (%sp)+,%d3
        move.l  (%sp)+,%d5
        move.l  %d3,4(%sp)              | the pushed copies, past the return address
        move.l  %d5,8(%sp)
9:      jmp     SAMPLE_INTAKE
