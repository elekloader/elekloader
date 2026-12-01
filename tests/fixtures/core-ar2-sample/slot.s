| core-ar2's sample-layer sites (sample.s), run in unicorn by
| tests/test_core_ar2_sample.py: h1 and h2 called as stock's slot loop calls
| them, with the loop's frame (the slot at 0x58 past the return address).
        .text
        .globl  call_h1, call_h1_mac, call_h2, back
call_h1_mac:                            | stock's MAC mode first (MACSR 0x20)
        moveq   #0x20,%d0
        move.l  %d0,%macsr
call_h1:
        jsr     core_sample_h1
        bra.s   back
call_h2:
        jsr     core_sample_h2
back:   bra.s   back

        .data
        .balign 4
        .globl  core_voice_skip_hold
core_voice_skip_hold: .long 0
