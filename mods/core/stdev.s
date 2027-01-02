| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core 5.1 (Digitakt mk1): the moments the standard events (std1) need that
| core 5.0 had no site for: the parameter pages' knob turns (ev_param_turn)
| and the edit they make (std1's ev_param_set), the MIDI tracks' messages
| (ev_seq_midi) and the voices' ends (ev_voice_free). ColdFire V4; assemble
| with -mcpu=54455. In .sdata.stdev, which the SDK's link script places after
| every .run, .text and .rodata, so 5.0's and 5.1's code keep their places.
| Addresses are 1.53's; the 1.54 port in mod.json gives its own:
|
|   PT_GO, PT_TAKE   the knob handler (FUN_40032a78) past the turn site, and
|                    its tail, where a taken turn goes on (no edit, no pop-up)
|   PT_ALL_GO        the same handler past the TRK-held site
|   PS_HELD, PS_BACK the call the edit site replaced (0x4001d8a8) and past it
|   TRACK_OF         the page owner's track (0x4001d24e)
|   SEQ_MIDI_A_GO, SEQ_MIDI_B_GO  the MIDI-track engine's two append
|                    routines, past the instructions the sites replaced

        .section .sdata.stdev, "ax"
        .balign 4

| ---- ev_param_turn ------------------------------------------------------------
| ev_param_turn: int f(void *view, int id, int delta, int knob), may take. A
| knob turned on a parameter page, at the knob handler's two edit paths: the
| turn the stock would put into the active track's sound (no trig held,
| 0x40032cc4) and the turn with TRK held, on the held tracks (0x40032c3e).
| id the parameter (P1's record id, params.h), delta the stock's step in 8.8
| (acceleration and the press's x16 applied; FUNC picks another id, not a
| finer step), knob 0-7 A-H, 8 LEVEL. A held trig's turn (a p-lock) is not
| asked. Nonzero takes it: no edit, no CC out, no pop-up. The UI task.
| Registers there: a2 the view, d2 id, d3 knob, d5 step; a0 = (a2) at the
| first site.

| param_ask: each handler, until one takes it. d0 nonzero: taken. Every
| other register kept.
param_ask:
        lea     -16(%sp), %sp
        movem.l %d1/%a0-%a1/%a3, (%sp)
        lea     ev_param_turn, %a3
1:      move.l  (%a3)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  %d3, -(%sp)             | knob
        move.l  %d5, -(%sp)             | delta
        move.l  %d2, -(%sp)             | id
        move.l  %a2, -(%sp)             | view
        jsr     (%a0)
        lea     16(%sp), %sp
        tst.l   %d0
        beq.s   1b
2:      movem.l (%sp), %d1/%a0-%a1/%a3
        lea     16(%sp), %sp
        tst.l   %d0
        rts

        .globl  core_param_turn, core_param_turn_all
core_param_turn:
        tst.l   ev_param_turn
        beq.s   8f
        bsr.s   param_ask
        bne.s   9f
8:      move.l  %d3, -(%sp)             | the instructions this replaced
        move.l  %a2, -(%sp)
        movea.l 204(%a0), %a0
        jmp     PT_GO
9:      jmp     PT_TAKE

core_param_turn_all:
        tst.l   ev_param_turn
        beq.s   8f
        bsr.s   param_ask
        bne.s   9f
8:      movea.l (%a2), %a0              | the instructions this replaced
        move.l  %d5, -(%sp)
        move.l  %d3, -(%sp)
        jmp     PT_ALL_GO
9:      jmp     PT_TAKE

| ---- std1's ev_param_set --------------------------------------------------------
| The not-held turn's edit is in the sound (the page's vt+0x58 returned,
| 0x40032cec): std_param_set's handlers get (track, id, value), the track
| the page's owner's (TRACK_OF) and the value what the page shows, its view's
| value routine (vt+0x54, the stock's own call for the pop-up just after),
| through core_std_param_set (stdev.c). Then the call this replaced.
        .globl  core_param_done
core_param_done:
        tst.l   std_param_set
        beq.s   8f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a1/%a3, (%sp)
        move.l  116(%a2), -(%sp)        | the page's owner
        jsr     TRACK_OF
        addq.l  #4, %sp
        movea.l %d0, %a3                | the track
        movea.l (%a2), %a0
        pea     -1.w                    | no step: the value as it is
        move.l  %d2, -(%sp)             | id
        move.l  %a2, -(%sp)             | view
        movea.l 84(%a0), %a0
        jsr     (%a0)
        lea     12(%sp), %sp
        move.l  %d0, -(%sp)             | value
        move.l  %d2, -(%sp)             | id
        move.l  %a3, -(%sp)             | track
        jsr     core_std_param_set
        lea     12(%sp), %sp
        movem.l (%sp), %d0-%d1/%a0-%a1/%a3
        lea     20(%sp), %sp
8:      move.l  116(%a2), -(%sp)        | the instructions this replaced
        jsr     PS_HELD
        jmp     PS_BACK

| ---- ev_seq_midi ----------------------------------------------------------------
| ev_seq_midi: int f(const uint8_t *msg, int len, int buffer), may take. Each
| message the MIDI tracks' engine (its task, FUN_400e0fbc, fed by the render)
| queues for its output, whole, before it goes into one of the engine's two
| buffers (0x400e0dda, buffer 0; 0x400e0b84, buffer 1), which 0x400e076a then
| writes straight to DIN and USB: they do not pass the sender, so ev_midi_out
| does not see them. The site is past each routine's first instruction (its
| length byte's load, which midi-loopback hooks; it comes back to the site).
| Nonzero takes the message: it is not queued, so it is not sent. The engine's
| task: keep it short.
        .macro  SEQ_MIDI_ASK buffer, go
        tst.l   ev_seq_midi
        beq.s   8f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_seq_midi, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        pea     \buffer
        move.l  28(%sp), -(%sp)         | len (4(sp) at entry)
        move.l  36(%sp), -(%sp)         | msg (8(sp) at entry)
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2  | taken: the message is not queued
        lea     20(%sp), %sp
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
8:      move.l  %d2, -(%sp)             | the two instructions this replaced
        move.l  8(%sp), %d0
        jmp     \go
        .endm

        .globl  core_seq_midi_a, core_seq_midi_b
core_seq_midi_a:
        SEQ_MIDI_ASK 0, SEQ_MIDI_A_GO
core_seq_midi_b:
        SEQ_MIDI_ASK 1, SEQ_MIDI_B_GO

| ---- ev_voice_free ----------------------------------------------------------------
| ev_voice_free: f(int voice). A voice's note ends: its note-off, its gate run
| out, the sequencer's stop, a kit change's stop, or a new start on the voice
| (retriggered). Once a note: stdev.c keeps which voices sound (core's
| handler on ev_voice_on sets them, core_voice_ends clears them). The render (interrupt level, 1500 blocks a second): keep it short.
| Two sites in the render's block, where its stop mask is complete
| (0x40077d88: the note-offs, gates and the sequencer's stop, d2) and where a kit change stops every voice (0x40077f20).
| Every register kept.
        .globl  core_voice_stops, core_voice_stop_all
core_voice_stops:
        or.l    %d6, %d2                | the first instruction this replaced
        tst.l   ev_voice_free
        beq.s   8f
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0-%a1, (%sp)
        move.l  %d2, -(%sp)             | stop
        jsr     core_voice_ends
        addq.l  #4, %sp
        movem.l (%sp), %d0-%d1/%a0-%a1
        lea     16(%sp), %sp
8:      move.l  %d4, %d6                | the other two
        not.l   %d6
        rts

core_voice_stop_all:
        moveq   #-1, %d6                | the instructions this replaced
        clr.l   %d4
        tst.l   ev_voice_free
        beq.s   8f
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0-%a1, (%sp)
        pea     -1.w                    | stop: every voice
        jsr     core_voice_ends
        addq.l  #4, %sp
        movem.l (%sp), %d0-%d1/%a0-%a1
        lea     16(%sp), %sp
8:      moveq   #-1, %d2
        rts
