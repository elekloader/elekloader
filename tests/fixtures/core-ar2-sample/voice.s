| core-ar2's silent-voice skip site (idle.s, core_voice_site), run in unicorn
| by tests/test_core_ar2_sample.py (0.34): called as the render's slot loop
| calls it, with idle.c's two routines as stubs that count their calls and
| core_voice_state as 8 slots of two longs the test fills.
        .text
        .globl  call_voice, core_voice_quiet, core_voice_off
call_voice:
        jsr     core_voice_site
        move.l  %a1,out_a1
        move.l  %sp,out_sp
        .globl  voice_done
voice_done:
        bra.s   voice_done
core_voice_quiet:
        addq.l  #1,quiet_calls
        move.l  12(%sp),%d0             | the pointer: stock's call
        rts
core_voice_off:
        addq.l  #1,off_calls
        rts

        .data
        .balign 4
        .globl  core_voice_state, quiet_calls, off_calls, out_a1, out_sp, core_voice_skips
core_voice_state: .long 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
quiet_calls:    .long 0
off_calls:      .long 0
out_a1:         .long 0
out_sp:         .long 0
core_voice_skips: .long 0
