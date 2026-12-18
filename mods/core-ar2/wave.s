| SPDX-License-Identifier: GPL-2.0-or-later
| core-ar2 0.34: the page 2 playhead's value in a range (wave.c).
| At 0x400d1f3e the SAMPLE view's tick calls 0x4011cfb8(voice) with the
| view in %a2; this passes it on: core_wave_pos(voice, view). %d2-%d5 and
| %a2 are kept, as stock's call keeps them.
        .text
        .globl  core_wave_pos_s
        .align  2
core_wave_pos_s:
        move.l  %a2,-(%sp)
        move.l  8(%sp),-(%sp)           | the voice
        jsr     core_wave_pos
        addq.l  #8,%sp
        rts
