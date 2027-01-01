| core-mc and core-ms 0.5's ev_key_leds site (mods/core-mc/events.s,
| core_key_leds), run in unicorn by tests/test_models_key_leds.py: the LED
| frame's side of the site (the manager the clear was called with still on the
| stack under the views' container, as at 0x40006a76), every register a word
| the test knows, and events.s's other lists, empty. The test writes the
| stock's two routines (LEDS_GET, VIEW_LEDS) as stubs at each Model's addresses.
        .equ    CONTAINER, 0x00c0c0c0
        .equ    STALE, 0x0bad0bad       | the clear's argument slot: not what a handler gets

        .text
        .globl  _start
_start:
        lea     in_regs,%a0
        movem.l (%a0),%d0-%d7/%a0-%a6
        move.l  #STALE,-(%sp)
        move.l  #CONTAINER,-(%sp)
        jsr     core_key_leds           | in place of jsr VIEW_LEDS
        move.l  %a0,out_regs+32
        lea     out_regs,%a0
        movem.l %d0-%d7,(%a0)
        movem.l %a1-%a6,(36,%a0)
        addq.l  #8,%sp
        move.l  %sp,out_sp
        .globl  done
done:   bra.s   done

        .data
        .globl  in_regs, out_regs, out_sp
in_regs:
        .long   0xd0d0d0d0, 0xd1d1d1d1, 0xd2d2d2d2, 0xd3d3d3d3, 0xd4d4d4d4, 0xd5d5d5d5, 0xd6d6d6d6, 0xd7d7d7d7
        .long   0x00a0a0a0, 0x00a1a1a1, 0x00a2a2a2, 0x00a3a3a3, 0x00a4a4a4, 0x00a5a5a5, 0x00a6a6a6
out_regs:
        .fill   15, 4, 0
out_sp: .long   0

| events.s's lists, as the linker lays a collection out: entries, then 0
        .macro  LIST name
        .globl  \name
\name:  .long   0, 0, 0, 0, 0
        .endm
        LIST    ev_boot_ui
        LIST    ev_idle
        LIST    ev_key_leds
        LIST    ev_midi_cc
        LIST    ev_midi_in
        LIST    ev_midi_out
        LIST    ev_midi_pc
        LIST    ev_mute
        LIST    ev_param_set
        LIST    ev_param_turn
        LIST    ev_pattern_switch
        LIST    ev_project_new
        LIST    ev_seq_tick
        LIST    ev_settings
        LIST    ev_usb
        LIST    ev_view
        LIST    ev_voice_on
