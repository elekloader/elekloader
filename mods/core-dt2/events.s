| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-dt2 1.3 and core-dn2 0.6: the firmware's moments as events, on the
| Digitakt II (OS 1.17) and the Digitone II (OS 1.12). ColdFire V4; assemble
| with -mcpu=54455. Both cores build this file, each with its own addresses
| (mod.json's defsym); the comments give the Digitakt II's, then the
| Digitone II's. Each routine is core-dn1 5.0's (mods/core-dn1/events.s) at
| the IIs' twin of the Digitone mk1's site (the two IIs share the code
| instruction for instruction, the mk1 too where it says so), each address
| read in its image: README, "The firmware's moments (1.3)".
|
| All of it is in .sdata.ev, which the SDK's link script places after every
| file's .run, .text, .data and .rodata: 1.2's (0.5's) code, data and
| symbols keep their places.
|
| Each event is an observer list unless it says "may take": its handlers get
| the routine's own arguments (longs, as the stock pushed them) and every
| register comes back as it went. A handler that may take returns nonzero to
| stop the stock. "Interrupt" means the sequencer's tick or the block
| interrupt (vector 191, which sends the DSP its frame): short, no blocking.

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

        .section .sdata.ev, "ax"

| ---- ev_boot_ui, ev_idle: the end of the boot, then idle ------------------
| ev_boot_ui: f(void). The init task (0x400cc9c8 / 0x400cedfc) has brought
| up the card and the file system (ev_card_ready, ev_fs_ready), loaded the
| working project and started the MIDI task, and is about to start the UI
| task: the call of the main OS task's spawner (UI_SPAWN 0x4003324e /
| 0x4002e8d0) at 0x400cce4a / 0x400cf24e, the Digitone mk1's 0x4008d3d4.
| The views come next, in the UI task.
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
7:      jsr     UI_SPAWN
| ev_idle: f(void), over and over in the init task once the UI task is up,
| where the stock spins (`bra .` at 0x400cce3c / 0x400cf246, which the site's
| next instruction branches to): the init task is the lowest-priority task
| that runs (RTOS priority 1), so only when no other task is ready. With no
| handler the stub returns to the stock spin. A handler must not wait for
| anything; it never runs at interrupt level.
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
| ev_usb: f(int configured). The USB stack's frame check (the same code at
| the same addresses on both IIs) marks the device configured, `move.l
| d0,USB_CONFIGURED` with d0 = 1 at 0x400042e0, or dropped, `clr.l
| USB_CONFIGURED` at 0x40004336 when its frames stop; USB_CONFIGURED
| 0x409659d8 / 0x4058f220 (the Digitone mk1's 0x40004778 and 0x400047ce, the
| same instructions). The USB stack's callbacks: may be interrupt level.
        .globl  core_usb_on, core_usb_off
core_usb_on:
        CALLV   ev_usb, #1
        move.l  %d0, USB_CONFIGURED     | the store this replaced (d0 = 1), last: its flags
        rts
core_usb_off:
        CALLV   ev_usb, #0
        clr.l   USB_CONFIGURED
        rts

| ---- ev_seq_tick: the sequencer's tick ---------------------------------------
| ev_seq_tick: f(void). Each sequencer tick (SEQ_TICK 0x400d7b92 /
| 0x400d99de, its timer interrupt: it acknowledges 0xfc048010 first, playing
| or not), before it runs: interrupt level. SEQ_FRAME is its first
| instruction's frame (148 / 144 bytes).
        .globl  core_seq_tick
core_seq_tick:
        NOTIFY  ev_seq_tick, 0
        lea     -SEQ_FRAME(%sp), %sp    | SEQ_TICK's first two instructions
        movem.l %d0-%fp, (%sp)
        jmp     SEQ_TICK + 8

| ---- MIDI in ----------------------------------------------------------------------
| ev_midi_in: f(const uint8_t *msg, int len, int source), may take. Every
| message the MIDI task (0x4011f08e / 0x40120a02) dispatches through the
| status byte's handler table, on both of its paths (DIN 0x4011f178 /
| 0x40120aec, source 8, or 0x10 on the auto channel; USB 0x4011f1e2 /
| 0x40120b56, 2 or 4): notes, controllers, program changes, real time and
| SysEx, before ev_midi_cc, ev_midi_pc and ev_sysex. A handler that takes
| it: the stock never sees the message. The MIDI task. Each site is
| `movea.l (a2,dN.l*4),a0; jsr (a0)` with (msg, len, source) pushed, as on
| the Digitone mk1 (0x400e99f4, 0x400e9a5e).
        .globl  core_midi_in_a, core_midi_in_b
core_midi_in_a:
        bsr.s   core_midi_in
        bne.s   8f
        movea.l (%a2,%d0.l*4), %a0      | the two instructions this replaced
        jmp     (%a0)                   | with the site's return address on top
8:      rts
core_midi_in_b:
        bsr.s   core_midi_in
        bne.s   8f
        movea.l (%a2,%d1.l*4), %a0
        jmp     (%a0)
8:      rts
| -> Z clear when a handler took it; every register kept
core_midi_in:
        tst.l   ev_midi_in
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_midi_in, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  36(%sp), -(%sp)         | source  (20 saved + 2 returns + msg, len)
        move.l  36(%sp), -(%sp)         | len
        move.l  36(%sp), -(%sp)         | msg
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
        moveq   #1, %d1                 | taken: Z clear (d1 is the dispatch's, unused after)
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      cmp.l   %d0, %d0                | Z set: dispatch it
        rts

| ev_midi_pc: f(int channel, int program, int flags), may take. The
| firmware's program change handler (0x4011f922 / 0x40121296, the message in
| a0) first tests whether program changes are received, `tst.l PC_RECV` at
| 0x4011f92e / 0x401212a2 (0x429368e6 / 0x42432b2d); on, it takes the one on
| PROG CH IN's channel (PC_CHAN 0x429368ba / 0x42432b01; negative: the auto
| channel, AUTO_CHAN 0x42936872 / 0x42432ab9) and changes the pattern. Core
| takes those six bytes, as core-dn1 4.0 at the Digitone mk1's 0x400ea1a8:
| every program change, on any channel; flags bit 0 (CORE_MIDI_CC_AUTO) it
| came on the auto channel, bit 1 (CORE_MIDI_PC_STOCK) the stock would apply
| it. A handler that takes it: the handler's exit (PC_EXIT 0x4011f996 /
| 0x4012130a, the branch for "not received"), and the pattern stays. The
| MIDI task.
        .globl  core_midi_pc
core_midi_pc:
        tst.l   ev_midi_pc
        beq.s   7f
        lea     -20(%sp), %sp
        movem.l %d2-%d4/%a0/%a2, (%sp)
        moveq   #0, %d3
        move.b  (%a0), %d3
        moveq   #15, %d0
        and.l   %d0, %d3                | the channel, 0-15
        moveq   #0, %d4
        move.b  1(%a0), %d4             | the program, 0-127
        moveq   #0, %d2
        cmp.l   AUTO_CHAN, %d3
        bne.s   1f
        moveq   #1, %d2                 | on the auto channel
1:      tst.l   PC_RECV
        beq.s   3f                      | receiving them is off: the stock ignores it
        move.l  PC_CHAN, %d0
        bge.s   2f
        tst.l   %d2                     | PROG CH IN is the auto channel: is this it?
        beq.s   3f
        bra.s   4f
2:      cmp.l   %d0, %d3
        bne.s   3f
4:      addq.l  #2, %d2                 | the stock would apply it
3:      lea     ev_midi_pc, %a2
5:      move.l  (%a2)+, %d0
        beq.s   6f
        movea.l %d0, %a0
        move.l  %d2, -(%sp)             | flags
        move.l  %d4, -(%sp)             | program
        move.l  %d3, -(%sp)             | channel
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   5b
        movem.l (%sp), %d2-%d4/%a0/%a2  | taken
        lea     20(%sp), %sp
        move.l  #PC_EXIT, (%sp)         | the handler's exit, in place of the return
        rts
6:      movem.l (%sp), %d2-%d4/%a0/%a2
        lea     20(%sp), %sp
7:      tst.l   PC_RECV                 | the test the site replaced: its flags are the
        rts                             | stock's next branch's

| ---- MIDI out ----------------------------------------------------------------------
| ev_midi_out: f(int len, const uint8_t *buf, int port), may take. Every
| message and SysEx piece the port switch sends (MIDI_SEND 0x40121adc /
| 0x40123484, the Digitone mk1's 0x400edf32 instruction for instruction):
| port 1 MIDI CONFIG's choice (0x40121aa0 / 0x40123448 picks it), 2 USB
| (0x40004734), 3 DIN (0x40002612, which takes (len, buf)), 4 both. A handler
| that takes it: not sent. The caller's task (the sequencer's sends from its
| interrupt).
        .globl  core_midi_out
core_midi_out:
        NOTIFY  ev_midi_out, 3, 1
        lea     -12(%sp), %sp           | MIDI_SEND's first two instructions
        movem.l %d2-%d4, (%sp)
        jmp     MIDI_SEND + 8

| ---- the view stack ------------------------------------------------------------------
| ev_view: f(int op, void *container, void *a, void *b), before the view
| stack changes (the UI task): op 0 push (VIEW_PUSH 0x4011c08a / 0x4011d9fe):
| a = &the new view's shared_ptr, b = the flag (nonzero: first close views of
| the same name); op 1 replace (VIEW_REPLACE 0x4011ca80 / 0x4011e3f4, the
| page keys): a = &old, b = &new; op 2 pop (VIEW_POP 0x4011c36c / 0x4011dce0):
| a = the matcher. The Digitone mk1's routines (0x400e60de, 0x400e6ad4,
| 0x400e63c0), the same first instructions.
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

| ---- ev_mute ------------------------------------------------------------------------
| ev_mute: f(void *this, int track, int muted). A track's global mute is
| about to change (MUTE_SET 0x4004df88 / 0x40049746, the Digitone mk1's
| 0x4002f994: it sets or clears bit `track` of the mute word at +36 of the
| track object's state, +28 on the mk1): track 0-15, muted 1 or 0 (a byte in
| the long). The routine after it (0x4004e130 / 0x400498ee) is the solo's,
| at +40. The UI task (FUNC + a trig key) or the MIDI task.
        .globl  core_mute
core_mute:
        NOTIFY  ev_mute, 3
        link.w  %fp, #-48               | MUTE_SET's first two instructions
        movem.l %d2-%d6/%a2-%a5, (%sp)
        jmp     MUTE_SET + 8

| ---- ev_param_set -------------------------------------------------------------------
| ev_param_set: f(void *page, int id, int value, int track, int rec, int lock).
| The stock setter commits a parameter (PARAM_SET 0x4003be06 / 0x40037b74,
| the Digitone mk1's 0x40020fc0, a virtual: the vtable word 0x401f2ee4 /
| 0x401dbc88; the wrapper 0x4003b570 calls it): the same six arguments, the
| last two bytes; id the firmware's parameter, value 8.8, track 0-15. On the
| mk1 rec sends it as MIDI and lock puts it in the held steps' locks; on the
| II a plain knob turn was seen with both 1 (digikit's emulator), so their
| meanings are not settled here. Before it writes. The UI task.
        .globl  core_param_set
core_param_set:
        NOTIFY  ev_param_set, 6
        .ifdef  PARAM_SET_A3                    | the Digitakt II's first two instructions
        link.w  %fp, #-44
        movem.l %d2-%d7/%a2-%a3, (%sp)
        .else                                   | the Digitone II's (and the mk1's)
        link.w  %fp, #-40
        movem.l %d2-%d7/%a2, (%sp)
        .endif
        jmp     PARAM_SET + 8

| ---- ev_project_new -------------------------------------------------------------------
| ev_project_new: f(void *project). The working project was made a new one:
| the load of slot -1 copies the empty project over it (NEW_COPY(dst, src,
| bytes), the jsr at 0x400f5270 / 0x400f6c4c, the Digitone mk1's 0x400acbf4,
| which core-dn1's project data hooks); after the copy. At boot when no
| working copy survives, and NEW PROJECT. A worker task or the UI task.
        .globl  core_project_new
core_project_new:
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        jsr     NEW_COPY
        lea     12(%sp), %sp
        move.l  4(%sp), -(%sp)          | the project: the copy's destination
        CALLV   ev_project_new, (%sp)
        addq.l  #4, %sp
        rts

| ---- ev_voice_on --------------------------------------------------------------------
| ev_voice_on: f(int voice, int track). The block interrupt (vector 191:
| 0x4002dd0c / 0x40025e36, once per 32-sample block) starts a voice for a
| trig, in the frame it sends the DSP next. Interrupt level: short.
        .globl  core_voice_on
core_voice_on:
        .ifdef  VOICE_PER_TRACK
| Digitakt II: one voice a track, so voice and track are the same (0-15).
| The event pump's trig branch (event +0x38 bit 7) sets the track's start
| bit at 0x4002e43e: `moveq #1,d0; lsl.l d2,d0; movea.l -152(fp),a0`, then
| `or.l d0,-144(fp)` (d2 the track). A sound whose type the stock does not
| start (config byte +0x68 = 3, 0x4002e89c) has its bit cleared later.
        moveq   #1, %d0                 | the three instructions this replaced
        lsl.l   %d2, %d0
        movea.l -152(%fp), %a0
        tst.l   ev_voice_on
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_voice_on, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        movea.l %d1, %a0
        move.l  %d2, -(%sp)             | track
        move.l  %d2, -(%sp)             | voice
        jsr     (%a0)
        addq.l  #8, %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts
        .else
| Digitone II: the voice allocator (0x4002a6a2) hands the note-on loop
| (0x40026960) a mask of voices to start; for each, voice d2 (0-15), the loop
| stores the voice's track (d3, 0-15) at 0x80005308 + 4 v, `move.l
| d3,(a3,d0.l*4)` at 0x40026a3c, then loads its pitch word, `move.l
| -104(fp),d0`: those 8 bytes are the site (the Digitone mk1's 0x4009e928).
        move.l  %d3, (%a3,%d0.l*4)      | the two instructions this replaced
        move.l  -104(%fp), %d0
        tst.l   ev_voice_on
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_voice_on, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        movea.l %d1, %a0
        move.l  %d3, -(%sp)             | track
        move.l  %d2, -(%sp)             | voice
        jsr     (%a0)
        addq.l  #8, %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts

| ev_voice_free: f(int voice). A voice is released (VOICE_FREE 0x4002b06e,
| the Digitone mk1's 0x4009f9bc): its note ended, a note-off ran out, it was
| stolen or its track stopped. The block interrupt.
        .globl  core_voice_free
core_voice_free:
        NOTIFY  ev_voice_free, 1
        lea     -16(%sp), %sp           | VOICE_FREE's first two instructions
        moveq   #15, %d1                | (the mk1's 7: its eight voices)
        jmp     VOICE_FREE + 6
        .endif

| ---- ev_param_turn (1.3 / 0.6, later) ------------------------------------------
| ev_param_turn: f(void *view, int id, int delta, int knob), may take: core-dn1
| 4.2's event. A parameter page's knob turn that the stock would put into the
| track's sound: no trig is held (the held steps' lock edit, view +0x9c, is
| not reported) and the page took none of its earlier branches. The pages'
| knob handler (TURN_FN 0x4006cb14 / 0x40067470, one for every parameter
| page) has asked whether steps are held (0x4005b336 / 0x400563e2, `bne` to
| the lock edit) and is about to ask the view whether the parameter may be
| edited (+0xec, the "Func+Press to enable" pop-up when not): the site,
| TURN_SITE 0x4006ce38 / 0x40067794, `move.l d3,-(sp); move.l a2,-(sp);
| movea.l 236(a0),a0` (a0 the view's vtable), the Digitone mk1's 0x400455ca.
| There a2 is the view, d2 the parameter (the firmware's id), d3 the knob
| (0-7 for A-H; 8 for the other encoder, not reported) and d4 the step the
| stock would add, 8.8, acceleration in. A handler that takes it: the
| handler's tail (TURN_TAKE 0x4006cd5e / 0x400676ba, where the stock's edit
| joins, its edit flag at -37(fp) still clear), so the sound is not edited,
| no CC or NRPN goes out and no pop-up shows. The UI task.
        .globl  core_param_turn
core_param_turn:
        tst.l   ev_param_turn
        beq.s   8f
        moveq   #7, %d0
        cmp.l   %d3, %d0
        bcs.s   8f                      | the other encoder (d0 is free here: the
        lea     -20(%sp), %sp           | stock's next use loads it)
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_param_turn, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  %d3, -(%sp)             | knob
        move.l  %d4, -(%sp)             | delta
        move.l  %d2, -(%sp)             | id
        move.l  28(%sp), -(%sp)         | view (the saved a2)
        jsr     (%a0)
        lea     16(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2  | taken
        lea     20(%sp), %sp
        jmp     TURN_TAKE
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
8:      move.l  %d3, -(%sp)             | the three instructions this replaced
        move.l  %a2, -(%sp)
        movea.l 236(%a0), %a0
        jmp     TURN_SITE + 8

| ---- ev_pattern_clip (1.3 / 0.6, later) -----------------------------------------
| ev_pattern_clip: f(int op), op 0 copy, 1 paste, 2 clear. A pattern's copy,
| paste or clear is about to run: the workers' entries (PTN_COPY 0x40047934 /
| 0x40043b92, PTN_PASTE 0x4004a572 / 0x400466ee, PTN_CLEAR 0x4004a324 /
| 0x400464a0), whose callers are the pattern view's FUNC + RECORD / PLAY /
| STOP commands, the pattern select's (its several picks, once for all) and
| the PTN menu's CLEAR rows (whole, kit, sequence); a paste or clear after
| its undo check (a second press, UNDO, restores and is not reported).
| Before it runs; it cannot stop it. The UI task.
        .globl  core_ptn_copy, core_ptn_paste, core_ptn_clear
core_ptn_copy:
        CALLV   ev_pattern_clip, #0
        link.w  %fp, #-40               | PTN_COPY's first two instructions
        movem.l %d2-%d4/%a2-%a4, (%sp)
        jmp     PTN_COPY + 8
core_ptn_paste:
        CALLV   ev_pattern_clip, #1
        link.w  %fp, #-64               | PTN_PASTE's
        lea     -24(%fp), %a0
        jmp     PTN_PASTE + 8
core_ptn_clear:
        CALLV   ev_pattern_clip, #2
        link.w  %fp, #-56               | PTN_CLEAR's
        lea     -16(%fp), %a0
        jmp     PTN_CLEAR + 8

        .balign 4
