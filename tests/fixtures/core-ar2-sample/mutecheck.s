| sample-mute-check (examples/sample-mute-check-ar2/mute.c) run block by
| block by tests/test_core_ar2_sample.py: core's two symbols it reads and
| writes, and a call of its handler with the masks.
        .text
        .globl  call_smc, back
call_smc:
        pea     masks
        jsr     smc_intake
        addq.l  #4,%sp
back:   bra.s   back

        .data
        .balign 4
        .globl  masks, core_sample_mute, core_sample_mutes
masks:  .long 0, 0
core_sample_mutes: .long 0
core_sample_mute: .space 8
