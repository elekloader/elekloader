| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-mc 0.5 and core-ms 0.5 (Model:Cycles and Model:Samples 1.13): the
| firmware's moments as events, the Digitakt mk1 core 5.0's (mods/core/
| events.s) at the Models' twins. ColdFire V4; assemble with -mcpu=54455.
| Last of the .s files in "sources", so 0.4's code keeps its place.
|
| Each event is an observer list unless it says "may take": its handlers get
| the routine's own arguments (longs, as the stock pushed them) and every
| register comes back as it went. A handler that may take returns nonzero to
| stop the stock. Tasks are given per event; one marked "interrupt" runs in
| the audio render or the sequencer's tick: short, no blocking.
|
| Model:Cycles' addresses in the comments; mod.json gives each Model its own
| (defsym), each read in its image: Model:Samples' are the twins (twin.py
| first, 13/17 to 17/17), not a constant shift.

| NOTIFY list, nargs[, veto]: call each handler of `list` with the routine's
| first `nargs` stack arguments (at an entry: 4(sp) is the first). With veto,
| a handler's nonzero return returns from the routine at once.
        .macro  NOTIFY list, nargs, veto=0
        tst.l   \list
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     \list, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        .rept   \nargs
        move.l  (20+4*\nargs)(%sp), -(%sp)
        .endr
        jsr     (%a0)
        lea     (4*\nargs)(%sp), %sp
        .if     \veto
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
        rts
        .else
        bra.s   1b
        .endif
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:
        .endm

| CALLV list, value: an observer list called with one long (an immediate or a
| register the macro does not use: not d0-d1/a0-a2); every register kept.
        .macro  CALLV list, val
        tst.l   \list
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     \list, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  \val, -(%sp)
        jsr     (%a0)
        addq.l  #4, %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:
        .endm

        .section .run, "ax"

| ---- ev_boot_ui, ev_idle: the end of the boot, then idle ------------------
| ev_boot_ui: f(void). The init task has mounted the +Drive (ev_fs_ready),
| loaded the working project from MRAM and started the MIDI task, and is
| about to start the UI task (0x400057d0, the call of the UI spawner
| UI_SPAWN 0x40007ac0; Model:Samples 0x400057d6, after its samples task):
| the end of the boot. The views come next, in the UI task.
        .globl  core_boot_ui
core_boot_ui:
        tst.l   ev_boot_ui
        beq.s   7f
        move.l  %a2, -(%sp)
        lea     ev_boot_ui, %a2
8:      move.l  (%a2)+, %d1
        beq.s   6f
        movea.l %d1, %a0
        jsr     (%a0)
        bra.s   8b
6:      movea.l (%sp)+, %a2
7:      jmp     UI_SPAWN                | its rts returns past the site

| ev_idle: f(void), over and over in the init task once the UI task is up,
| where the stock spins (0x400057e6, `bra .`): the init task's last call
| (IDLE_CALL 0x400248e0, one argument) runs first, then the handlers for
| ever. With no handler the stub returns to the stock spin. A handler must
| not wait for anything; it never runs at interrupt level.
        .globl  core_idle
core_idle:
        move.l  4(%sp), -(%sp)
        jsr     IDLE_CALL
        addq.l  #4, %sp
        tst.l   ev_idle
        beq.s   9f
7:      lea     ev_idle, %a2
8:      move.l  (%a2)+, %d1
        beq.s   7b
        movea.l %d1, %a0
        jsr     (%a0)
        bra.s   8b
9:      rts

| ---- ev_usb: the USB device configured or dropped ---------------------------
| ev_usb: f(int configured). A host configured the USB device (1: the USB
| stack's callback 0x40002dd6 sets USB_CONFIGURED, at 0x40002de6) or its
| frames stopped and the stack drops it (0: the frame check 0x40002f1c, at
| 0x40002f78): the gate for USB MIDI out. The same code addresses on both
| Models, the flag's own. The USB stack's callbacks: may be interrupt level.
        .globl  core_usb_on, core_usb_off
core_usb_on:
        CALLV   ev_usb, #1
        move.l  %d0, USB_CONFIGURED     | the store this replaced (d0 = 1)
        rts
core_usb_off:
        CALLV   ev_usb, #0
        clr.l   USB_CONFIGURED
        rts

| ---- the sequencer -----------------------------------------------------------
| ev_seq_tick: f(void). Each sequencer tick (SEQ_TICK 0x40054c1e, the
| sequencer's timer interrupt, playing or not), before it runs: interrupt
| level.
        .globl  core_seq_tick
core_seq_tick:
        NOTIFY  ev_seq_tick, 0
        lea     -72(%sp), %sp           | SEQ_TICK's first two instructions
        movem.l %d0-%fp, (%sp)
        jmp     SEQ_TICK + 8

| ev_pattern_switch: f(void *seq). The sequencer takes up a pattern
| (PATTERN_SWITCH 0x4005419e, which then sends its program change; the
| pattern is the long at seq + 0x77f2, & 0x7f): at boot, one chosen while
| stopped (at once), and a queued one at the end of the current one (the
| sequencer's tick, interrupt level).
        .globl  core_pattern_switch
core_pattern_switch:
        NOTIFY  ev_pattern_switch, 1
        link.w  %fp, #-4
        move.l  %a2, -(%sp)
        move.l  %d2, -(%sp)
        jmp     PATTERN_SWITCH + 8

| ---- MIDI -----------------------------------------------------------------------
| ev_midi_in: f(const uint8_t *msg, int len, int source), may take. Every
| message the MIDI task dispatches (the status byte's handler table), on both
| of its paths (DIN 0x4008075a, source 8 or 0x10 on the auto channel; USB
| 0x400807ca, 2 or 4): notes, controllers, program changes, real time and
| SysEx, before ev_midi_cc, ev_midi_pc and ev_sysex. A handler that takes it:
| the stock never sees the message. The MIDI task.
| Each site is `move.l 52(sp),-(sp)` (msg) and `jsr (a0)` (the handler, a0):
| the stub pushes msg under its return, so the stack is a call's, and the
| stock handler returns to the site's `lea 12(sp),sp`.
        .globl  core_midi_in
core_midi_in:
        move.l  (%sp), -(%sp)
        move.l  60(%sp), 4(%sp)         | msg, where the site would have pushed it
        NOTIFY  ev_midi_in, 3, 1
        jmp     (%a0)                   | the stock handler, a0 as the site had it

| ev_sysex is core 0.4's (system.s).

| ev_midi_cc: f(int track, int cc, int value, int flags), may take. Each
| control change the MIDI dispatcher passes on to the CC router
| (0x4000f2a2, f(this, cc, value, track, flags)), at its flags load
| (0x4000f2c4, `move.l 44(sp),d5`, and the compare with 95 after it). flags
| bit 0 (CORE_MIDI_CC_AUTO): it came on the auto channel. A handler that
| returns nonzero takes the CC: the router stops there (ROUTER_EXIT, its
| registers back, d0 = 1) and the stock does not apply it. The MIDI task.
        .globl  core_midi_cc
core_midi_cc:
        move.l  48(%sp), %d5            | flags: the load the jsr replaced
        tst.l   ev_midi_cc
        beq.s   9f
        lea     -16(%sp), %sp
        movem.l %d1/%a0-%a2, (%sp)
        lea     ev_midi_cc, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        moveq   #1, %d1
        and.l   %d5, %d1
        move.l  %d1, -(%sp)             | flags: the auto channel
        move.l  %d4, -(%sp)             | value
        move.l  %d3, -(%sp)             | cc
        move.l  %d2, -(%sp)             | track
        jsr     (%a0)
        lea     16(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d1/%a0-%a2      | taken
        lea     16(%sp), %sp
        move.l  #ROUTER_EXIT, (%sp)     | the router's exit, in place of the return
        rts
2:      movem.l (%sp), %d1/%a0-%a2      | nobody took it: on into the router
        lea     16(%sp), %sp
9:      moveq   #95, %d0
        cmp.l   %d3, %d0                | the compare the jsr replaced; rts keeps the flags
        rts

| ev_midi_pc: f(int channel, int program, int flags), may take. A program
| change (PC_IN 0x40080c3e), before the stock looks at it (pattern changes
| when the program change receive channel matches). flags: 0. The MIDI task.
        .globl  core_midi_pc
core_midi_pc:
        tst.l   ev_midi_pc
        beq.s   7f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_midi_pc, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        movea.l 24(%sp), %a1            | msg
        clr.l   -(%sp)                  | flags
        moveq   #0, %d1
        move.b  1(%a1), %d1
        move.l  %d1, -(%sp)             | program
        move.b  (%a1), %d1
        moveq   #15, %d0
        and.l   %d0, %d1
        move.l  %d1, -(%sp)             | channel
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
7:      lea     -44(%sp), %sp           | PC_IN's first two instructions
        movem.l %d2-%d4, (%sp)
        jmp     PC_IN + 8

| ev_midi_out: f(const uint8_t *buf, int len, int port), may take. Each
| message or SysEx piece the sender sends (MIDI_SEND 0x400826b0; port 1 the
| settings' output, 2 USB, 3 DIN, 4 both), and each real-time byte (clock,
| start, stop: RT_SEND 0x40082512, len 1, port -1). A handler that takes
| it: it is not sent. The caller's task (the sequencer's real-time bytes
| come from its interrupt).
        .globl  core_midi_out, core_midi_rt_out
core_midi_out:
        tst.l   ev_midi_out
        beq.s   7f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_midi_out, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  32(%sp), -(%sp)         | port
        move.l  28(%sp), -(%sp)         | len (its first argument)
        move.l  36(%sp), -(%sp)         | buf (its second)
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
7:      lea     -12(%sp), %sp           | MIDI_SEND's first two instructions
        movem.l %d2-%d4, (%sp)
        jmp     MIDI_SEND + 8
core_midi_rt_out:
        tst.l   ev_midi_out
        beq.s   7f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_midi_out, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        pea     -1.w                    | port
        pea     1.w                     | len
        pea     35(%sp)                 | buf: the byte, the low one of 4(sp)
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
7:      mvz.b   7(%sp), %d0             | RT_SEND's first two instructions
        move.l  %d0, 4(%sp)
        jmp     RT_SEND + 8

| ---- the UI ----------------------------------------------------------------------
| ev_view: f(int op, void *container, void *a, void *b), before the view stack
| changes (the UI task). op 0 push (VIEW_PUSH 0x4007700e): a = &new view, b =
| flag; op 1 replace (VIEW_REPLACE 0x40077a26): a = &old, b = &new; op 2 pop
| (VIEW_POP 0x400772f0): a and b are not the routine's. The Digitakt mk1's
| routines (core 5.0), the same first instructions.
        .globl  core_view_push, core_view_replace, core_view_pop
core_view_push:
        moveq   #0, %d0
        bsr.s   core_view
        lea     -40(%sp), %sp
        movem.l %d2-%d4/%a2-%fp, (%sp)
        jmp     VIEW_PUSH + 8
core_view_replace:
        moveq   #1, %d0
        bsr.s   core_view
        link.w  %fp, #-44
        movem.l %d2/%a2-%a5, (%sp)
        jmp     VIEW_REPLACE + 8
core_view_pop:
        moveq   #2, %d0
        bsr.s   core_view
        lea     -48(%sp), %sp
        movem.l %d2-%d6/%a2-%fp, (%sp)
        jmp     VIEW_POP + 8

core_view:
        tst.l   ev_view
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        move.l  36(%sp), -(%sp)
        move.l  36(%sp), -(%sp)
        move.l  36(%sp), -(%sp)
        move.l  %d0, -(%sp)
        lea     ev_view, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        movea.l %d1, %a0
        jsr     (%a0)
        bra.s   1b
2:      lea     16(%sp), %sp
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts

| ev_mute: f(void *this, int track, int muted). A track's mute is about to
| change (MUTE_SET 0x4001381c, the Digitakt mk1's 0x40020008: FUNC + a trig
| key through its toggle 0x40013904, and the MIDI mute CCs): track 0-5,
| muted 1 or 0 (a byte in the long). The UI task or the MIDI task.
        .globl  core_mute
core_mute:
        NOTIFY  ev_mute, 3
        link.w  %fp, #-36               | MUTE_SET's first two instructions
        movem.l %d2-%d5/%a2-%a3, (%sp)
        jmp     MUTE_SET + 8

| ev_key_leds: f(void *mgr, void *container). Each UI tick's LED frame
| (0x40006a76), after the LEDs are cleared and before the views set theirs
| (VIEW_LEDS 0x40076ca2): the first setter of an LED wins, so a handler's
| LEDs stay over the stock views'. mgr is the LED manager the frame cleared,
| asked for again as the frame itself does after the views (LEDS_GET, a
| getter once the manager exists); container is the views' (4(sp) here). Set
| an LED with fw_led_set(mgr, led, state, 0) (core.h). The manager comes first
| as it does on the Digitakt II (core-dt2 1.1's ev_key_leds, f(mgr)) and in
| Modwerk's Model:Cycles base, so a handler written f(mgr) is called right.
| The UI task; every register comes back as it went.
        .globl  core_key_leds
core_key_leds:
        tst.l   ev_key_leds
        beq.s   9f
        lea     -24(%sp), %sp
        movem.l %d0-%d1/%a0-%a3, (%sp)
        jsr     LEDS_GET
        movea.l %d0, %a3                | the LED manager
        lea     ev_key_leds, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  28(%sp), -(%sp)         | the container
        move.l  %a3, -(%sp)
        jsr     (%a0)
        addq.l  #8, %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a3
        lea     24(%sp), %sp
9:      jmp     VIEW_LEDS

| ---- voices and parameters -----------------------------------------------------------
| ev_voice_on: f(int voice, int track, void *event). A track's voice starts:
| the render's event loop takes a full trig (event +0x28 bit 7) and sets the
| track's bit in the start mask (0x40059026, `moveq #1,d0; lsl.l d2,d0;
| or.l d0,d4`). One voice a track: voice and track are the same, 0-5; event
| is the trig's record. Interrupt level (the render): a handler must be
| short. Every register kept.
        .globl  core_voice_on
core_voice_on:
        moveq   #1, %d0                 | the three instructions this replaced
        lsl.l   %d2, %d0
        or.l    %d0, %d4
        tst.l   ev_voice_on
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_voice_on, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        movea.l %d1, %a0
        move.l  16(%sp), -(%sp)         | event: the saved a2
        move.l  %d2, -(%sp)             | track
        move.l  %d2, -(%sp)             | voice
        jsr     (%a0)
        lea     12(%sp), %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts

| ev_param_turn: f(void *view, int id, int delta, int knob), may take. A knob
| turned on a parameter page, before the page edits the parameter (the
| encoder handler's not-held side, 0x4001f93e, right before the edit,
| view virtual +0x54): id the parameter table's index (0x4010dce0, 76 rows;
| Model:Samples 0x40109048, 50), delta the stock's step for this turn
| (signed, the accelerated knob accumulator's), knob 1-14: the knob's
| control code less 1, the number ev_enc's thunk gives it (std1's enc;
| model-cycles/keys.h: PITCH 1 .. DELAY TIME 14). Turns with a trig held (locks) or TRACK held go
| round it. A handler that takes it: the page does not edit (the handler
| goes on at its common end, PARAM_CONT 0x4001f918). The UI task.
        .globl  core_param_turn
core_param_turn:
        mvz.b   %d6, %d6                | the first instruction this replaced
        tst.l   ev_param_turn
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_param_turn, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a1
        move.l  %d7, %d1
        addq.l  #1, %d1
        move.l  %d1, -(%sp)             | knob: the control code less 1, as ev_enc's
        move.l  %d4, -(%sp)             | delta
        move.l  %d3, -(%sp)             | id
        move.l  28(%sp), -(%sp)         | view: the saved a2
        jsr     (%a1)
        lea     16(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2  | taken: on at the handler's common end
        lea     24(%sp), %sp            | and this stub's return
        jmp     PARAM_CONT
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      move.l  (%sp), -(%sp)           | the second: pea -36(fp), under the return
        lea     -36(%fp), %a1
        move.l  %a1, 4(%sp)
        rts

| ev_param_set: f(void *this, int id, int value, int track, int send). A
| sound parameter's value is set (PARAM_SET 0x4000ba7a, a virtual of the
| track parameters' object: the knob edits, MIDI CCs and NRPNs): id the
| parameter table's index, value its value (8.8), track 0-5; send nonzero
| (the byte in the long) when the stock also sends it as MIDI. Before the
| stock writes it. The UI task or the MIDI task.
        .globl  core_param_set
core_param_set:
        NOTIFY  ev_param_set, 5
        link.w  %fp, #-28               | PARAM_SET's first two instructions
        movem.l %d2-%d5/%a2, (%sp)
        jmp     PARAM_SET + 8

| ---- ev_settings: rows in SETTINGS > Device Config -------------------------
| ev_settings: f(void *menu). The Models' SETTINGS menu (the Config Menu,
| ModelSettingsMenu) lists submenu views, not rows, so a row of a mod's goes
| in the one submenu built of rows: DeviceSettingsMenuView, "Device
| Config" (its constructor 0x40032726, std::function MenuItems added with
| Menu::addItem, as the Digitakt mk1's SETTINGS). At its end (0x40032aee,
| `movem.l 24(sp),d2-d6/a2-a6`), after its last row, a2 = the menu:
| handlers add rows with core_setting_add (stdfw.s). The UI task, each time
| the submenu is made.
        .globl  core_settings
core_settings:
        tst.l   ev_settings
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_settings, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  16(%sp), -(%sp)         | the menu: the saved a2
        jsr     (%a0)
        addq.l  #4, %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      movem.l 28(%sp), %d2-%d6/%a2-%fp    | the instruction this replaced
        rts

| ---- the project -----------------------------------------------------------------
| ev_project_new: f(void *project). The working project was made a new one
| (defaults, empty kits and patterns): NEW_PROJECT (0x40061738) returned. At
| boot when no working copy survives, and NEW PROJECT. The UI or job task.
        .globl  core_project_new
core_project_new:
        move.l  4(%sp), -(%sp)
        bsr.s   7f
        addq.l  #4, %sp
        NOTIFY  ev_project_new, 1
        rts
        .ifdef  NEW_PROJECT_D5
7:      lea     -24(%sp), %sp           | Model:Samples' first two instructions
        movem.l %d2-%d5/%a2-%a3, (%sp)
        .else
7:      lea     -20(%sp), %sp
        movem.l %d2-%d4/%a2-%a3, (%sp)
        .endif
        jmp     NEW_PROJECT + 8

| ---- for std.c: the LEDs ------------------------------------------------------------
| fw_leds() -> the LED object the frame clears and applies (LEDS_GET
| 0x400cfaf4); fw_led_set(leds, led, state, colour): led 1..53, state 1 off
| (claimed), 2 on; colour is not read (the Models' LEDs have one colour).
        .globl  fw_leds, fw_led_set
        .set    fw_leds, LEDS_GET
        .set    fw_led_set, LED_SET

        .balign 4
