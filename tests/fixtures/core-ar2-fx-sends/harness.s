| core-ar2 0.27's ev_fx_sends site (fx.s, core_fx_delay_site), run in unicorn
| by tests/test_core_ar2_fx_sends.py: the FX block's side of 0x4010e7c4 with a
| MAC unit the test fills, fx.c's two routines as stubs that note what they
| find, and a handler in assembly that leaves the MAC unit as it likes. And
| (0.34) both sites with the skip off: stock's delay and reverb, which the test
| points at stock_delay and stock_reverb, called by the sites themselves.
        .equ    DELAY_BUS, 0x80007a44
        .equ    REVERB_BUS, 0x80007b44

        .text
        .globl  _start
_start:
        clr.l   %d0
        move.l  %d0,%macsr              | each accumulator loads as it is
        lea     in_mac,%a0
        bsr     mac_load
        move.l  #0x2222,%d2
        move.l  #0x4444,%d4
        movea.l #0xa2a2,%a2
        jsr     core_fx_delay_site      | in place of jsr 0x4010da24; move.w 0x8000fbb6,%d3
        move.l  %d3,out_d3
        move.l  %d2,out_d2
        move.l  %d4,out_d4
        move.l  %a2,out_a2
        lea     out_mac,%a0
        bsr     mac_save
        move.l  %sp,out_sp
        .globl  done
done:   bra.s   done

| the MAC unit to and from eight words at (%a0): MACSR, ACC0..3, ACCext01,
| ACCext23, MASK
mac_save:
        move.l  %macsr,%d0
        move.l  %d0,(%a0)
        clr.l   %d1
        move.l  %d1,%macsr
        move.l  %acc0,%d1
        move.l  %d1,(4,%a0)
        move.l  %acc1,%d1
        move.l  %d1,(8,%a0)
        move.l  %acc2,%d1
        move.l  %d1,(12,%a0)
        move.l  %acc3,%d1
        move.l  %d1,(16,%a0)
        move.l  %accext01,%d1
        move.l  %d1,(20,%a0)
        move.l  %accext23,%d1
        move.l  %d1,(24,%a0)
        move.l  %mask,%d1
        move.l  %d1,(28,%a0)
        move.l  %d0,%macsr
        rts
mac_load:
        clr.l   %d1
        move.l  %d1,%macsr
        move.l  (4,%a0),%d1
        move.l  %d1,%acc0
        move.l  (8,%a0),%d1
        move.l  %d1,%acc1
        move.l  (12,%a0),%d1
        move.l  %d1,%acc2
        move.l  (16,%a0),%d1
        move.l  %d1,%acc3
        move.l  (20,%a0),%d1
        move.l  %d1,%accext01
        move.l  (24,%a0),%d1
        move.l  %d1,%accext23
        move.l  (28,%a0),%d1
        move.l  %d1,%mask
        move.l  (%a0),%d1
        move.l  %d1,%macsr
        rts

| fx.c's routines (C: they keep %d2-%d7/%a2-%a6): the delay notes the buses'
| first words and the MAC unit it would run with
        .globl  core_fx_delay, core_fx_reverb
core_fx_delay:
        addq.l  #1,delay_calls
        move.l  DELAY_BUS,%d0
        move.l  %d0,delay_saw
        move.l  REVERB_BUS,%d0
        move.l  %d0,delay_saw+4
        lea     delay_mac,%a0
        bsr     mac_save
        rts
core_fx_reverb:
        addq.l  #1,reverb_calls
        rts
        .globl  stock_delay, stock_reverb, reverb_start
stock_delay:
        addq.l  #1,stock_delay_calls
        rts
stock_reverb:
        addq.l  #1,stock_reverb_calls
        rts

| the reverb's site, as the FX block calls it at 0x4010e81e
reverb_start:
        move.l  #0x4444,%d4
        jsr     core_fx_reverb_site     | in place of jsr 0x4010d434; move.l #0x1000,%d4
        move.l  %d4,out_d4
        move.l  %sp,out_sp
        bra     done

| a handler that notes the MAC unit it starts with and leaves another: its own
| MACSR and MASK, something in every accumulator
        .globl  dirty
dirty:
        addq.l  #1,dirty_calls
        lea     dirty_mac,%a0
        bsr     mac_save
        move.l  #0x40,%d0
        move.l  %d0,%macsr
        move.l  #0x1234,%d0
        move.l  %d0,%mask
        move.l  #0x7fff1234,%d0
        move.l  #0x00012345,%d1
        mac.l   %d0,%d1,%acc0
        mac.l   %d0,%d0,%acc1
        mac.l   %d1,%d1,%acc2
        mac.l   %d0,%d1,%acc3
        mac.l   %d0,%d0,%acc3
        lea     dirty_left,%a0
        bsr     mac_save
        rts

        .data
        .balign 4
        .globl  in_mac, out_mac, delay_mac, dirty_mac, dirty_left, delay_saw, delay_calls, dirty_calls
        .globl  out_d2, out_d3, out_d4, out_a2, out_sp, ev_fx_sends
        .globl  reverb_calls, stock_delay_calls, stock_reverb_calls
in_mac:         .long 0, 0, 0, 0, 0, 0, 0, 0
out_mac:        .long 0, 0, 0, 0, 0, 0, 0, 0
delay_mac:      .long 0, 0, 0, 0, 0, 0, 0, 0
dirty_mac:      .long 0, 0, 0, 0, 0, 0, 0, 0
dirty_left:     .long 0, 0, 0, 0, 0, 0, 0, 0
delay_saw:      .long 0, 0
delay_calls:    .long 0
dirty_calls:    .long 0
out_d2:         .long 0
out_d3:         .long 0
out_d4:         .long 0
out_a2:         .long 0
out_sp:         .long 0
ev_fx_sends:    .long 0, 0, 0, 0        | the event's table, filled by the test
reverb_calls:   .long 0
stock_delay_calls:  .long 0
stock_reverb_calls: .long 0
