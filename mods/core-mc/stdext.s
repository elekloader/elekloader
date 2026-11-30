| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-mc 0.5 and core-ms 0.5 (Model:Cycles and Model:Samples 1.13): the
| sites of std1's ev_voice_end and ev_clip, and what stdext.c reads of the
| firmware (stdext.c has the events). ColdFire V4; assemble with
| -mcpu=54455. Model:Cycles' addresses in the comments; mod.json gives each
| Model its own, each read in its image (Model:Samples' prologues differ
| where MODEL_SAMPLES says so):
|
|   RENDER       the audio interrupt's render (0x4005979e), called once a
|                block with the block's record (0x40059382)
|   UI_PTR       where the UI state's getter (0x400cf9a8) keeps the object
|                (0x40fe4218; 0 until it is made)
|   CLIP_SEL     selection_active(selection) (0x40012412); the selection is
|                the project (FW_PROJECT) + 0x30, as the clipboard commands
|                take the active track (0x4000f23e)
|   CLIP_*       the clipboard routines' entries (stdext.c lists them)
|
| Every new thing is in .sdata.*, after std.c and stdfw.s: 0.4's .run,
| .bss and symbols stay a prefix.

        .section .sdata.stdext, "ax"
        .balign 2

| ---- ev_voice_end: the render's call (0x40059382, was: jsr RENDER) -------
| (sp) the return into the audio interrupt, 4(sp) the block's record: +0x10
| the tracks whose trig starts this block, +0x14 the tracks whose gate ends
| (their trig's length ran out, a live note off, or every track when the
| sequencer stops all). The interrupt keeps no scratch register across the
| call.
        .globl  core_ext_voice_gate
core_ext_voice_gate:
        move.l  4(%sp), -(%sp)
        jsr     core_ext_voice_ends
        addq.l  #4, %sp
        jmp     RENDER

| ---- what stdext.c reads ---------------------------------------------------
| core_ext_ui_states() -> the UI state object, or 0
        .globl  core_ext_ui_states
core_ext_ui_states:
        move.l  UI_PTR, %d0
        rts

| core_ext_active_track() -> the active track 0..5, or -1 (UI task)
        .globl  core_ext_active_track
core_ext_active_track:
        jsr     FW_PROJECT
        tst.l   %d0
        beq.s   1f
        addi.l  #0x30, %d0
        move.l  %d0, -(%sp)
        jsr     CLIP_SEL
        addq.l  #4, %sp
        rts
1:      moveq   #-1, %d0
        rts

| ---- ev_clip: the clipboard routines' entries -----------------------------
| Each entry's first instructions (6 or 8 bytes) are a jmp to its stub. The
| stub pushes its continuation (the replaced instructions, then a jmp back)
| and its descriptor (stdext.c: kind, op, where the track and the slot are,
| what the result says) and goes to core_ext_clip_run. The routines are C
| functions of up to six long arguments, so the scratch registers are free.
        .macro  CLIPSITE name, entry, desc, w0, w1, w2, w3=0
        .globl  \name
\name:
        pea     1f
        move.l  #\desc, -(%sp)
        bra.w   core_ext_clip_run
1:      .short  \w0, \w1, \w2
        .if     \w3
        .short  \w3
        jmp     \entry + 8
        .else
        jmp     \entry + 6
        .endif
        .endm

| desc: kind | op << 4 | track << 8 | slot << 12 | result << 16, where track
| and slot are an argument's index, 14 the active track, 15 none; result 0
| always, 1 a true byte, 2 a count above 0
| link.w %fp,#-60; movem.l %d2-%d6/%a2-%a5,(%sp)
        CLIPSITE core_clip_pat_copy, CLIP_PAT_COPY, 0x11f00, 0x4e56, 0xffc4, 0x48d7, 0x3c7c
| link.w %fp,#-72; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_pat_paste, CLIP_PAT_PASTE, 0x11f10, 0x4e56, 0xffb8, 0x48d7, 0x3cfc
        .ifdef  MODEL_SAMPLES
| link.w %fp,#-68; move.b 19(%fp),%d0
        CLIPSITE core_clip_pat_clear, CLIP_PAT_CLEAR, 0x11f20, 0x4e56, 0xffbc, 0x102e, 0x0013
        .else
| link.w %fp,#-76; move.b 19(%fp),%d1
        CLIPSITE core_clip_pat_clear, CLIP_PAT_CLEAR, 0x11f20, 0x4e56, 0xffb4, 0x122e, 0x0013
        .endif
| link.w %fp,#-40; movem.l %d2-%d3/%a2-%a5,(%sp)
        CLIPSITE core_clip_trk_copy, CLIP_TRK_COPY, 0x1fe01, 0x4e56, 0xffd8, 0x48d7, 0x3c0c
        .ifdef  MODEL_SAMPLES
| link.w %fp,#-64; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_trk_paste, CLIP_TRK_PASTE, 0x1fe11, 0x4e56, 0xffc0, 0x48d7, 0x3cfc
        .else
| link.w %fp,#-60; movem.l %d2-%d6/%a2-%a5,(%sp)
        CLIPSITE core_clip_trk_paste, CLIP_TRK_PASTE, 0x1fe11, 0x4e56, 0xffc4, 0x48d7, 0x3c7c
        .endif
| link.w %fp,#-44; movem.l %d2-%d4/%a2-%a5,(%sp)
        CLIPSITE core_clip_trk_clear, CLIP_TRK_CLEAR, 0x1fe21, 0x4e56, 0xffd4, 0x48d7, 0x3c1c
| link.w %fp,#-40; movem.l %d2-%d3/%a2-%a5,(%sp)
        CLIPSITE core_clip_pg_copy, CLIP_PG_COPY, 0x1fe06, 0x4e56, 0xffd8, 0x48d7, 0x3c0c
        .ifdef  MODEL_SAMPLES
| link.w %fp,#-68; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_pg_paste, CLIP_PG_PASTE, 0x1fe16, 0x4e56, 0xffbc, 0x48d7, 0x3cfc
        .else
| link.w %fp,#-64; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_pg_paste, CLIP_PG_PASTE, 0x1fe16, 0x4e56, 0xffc0, 0x48d7, 0x3cfc
        .endif
| link.w %fp,#-56; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_pg_clear, CLIP_PG_CLEAR, 0x1fe26, 0x4e56, 0xffc8, 0x48d7, 0x3cfc
| link.w %fp,#-120; movem.l %d2-%d7/%a2-%a5,(%sp)
        CLIPSITE core_clip_trig_copy, CLIP_TRIG_COPY, 0x2fe07, 0x4e56, 0xff88, 0x48d7, 0x3cfc
| link.w %fp,#-112; lea -72(%fp),%a0
        CLIPSITE core_clip_trig_paste, CLIP_TRIG_PASTE, 0x2fe17, 0x4e56, 0xff90, 0x41ee, 0xffb8
| the TRACK-held copy (view, track), void: link.w %fp,#-60; moveq #5,%d0
        CLIPSITE core_clip_snd_copy, CLIP_SND_COPY, 0x0f103, 0x4e56, 0xffc4, 0x7005
        .ifdef  MODEL_SAMPLES
| (sound, track, 1): link.w %fp,#-44; movem.l %d2-%d3/%a2-%a4,(%sp)
        CLIPSITE core_clip_snd_paste, CLIP_SND_PASTE, 0x1f113, 0x4e56, 0xffd4, 0x48d7, 0x1c0c
| (sound, its current, name, 1, track): link.w %fp,#-40; movem.l %d2-%d4/%a2-%a4,(%sp)
        CLIPSITE core_clip_snd_clear, CLIP_SND_CLEAR, 0x1f423, 0x4e56, 0xffd8, 0x48d7, 0x1c1c
        .else
| (sound, track, 1): link.w %fp,#-40; movem.l %d2-%d3/%a2-%a3,(%sp)
        CLIPSITE core_clip_snd_paste, CLIP_SND_PASTE, 0x1f113, 0x4e56, 0xffd8, 0x48d7, 0x0c0c
| (sound, its current, name, 1, track): link.w %fp,#-36; movem.l %d2/%a2-%a5,(%sp)
        CLIPSITE core_clip_snd_clear, CLIP_SND_CLEAR, 0x1f423, 0x4e56, 0xffdc, 0x48d7, 0x3c04
        .endif

| core_ext_clip_run: (sp) desc, 4(sp) the continuation, 8(sp) the return
| into the caller, 12(sp) the routine's arguments. Before: if a handler
| takes it, return 0 (the stock's "did nothing"). Else call the stock with
| six copies of the arguments, report after, return its result.
core_ext_clip_run:
        pea     12(%sp)                 | the arguments
        move.l  4(%sp), -(%sp)          | desc
        jsr     core_ext_clip_pre
        addq.l  #8, %sp
        tst.l   %d0
        bne.s   8f
        movea.l 4(%sp), %a0
        .rept   6
        move.l  32(%sp), -(%sp)
        .endr
        jsr     (%a0)
        lea     24(%sp), %sp
        move.l  %d0, -(%sp)             | kept
        move.l  %d0, -(%sp)             | result
        pea     20(%sp)                 | the arguments
        move.l  12(%sp), -(%sp)         | desc
        jsr     core_ext_clip_post
        lea     12(%sp), %sp
        move.l  (%sp)+, %d0
        addq.l  #8, %sp
        rts
8:      addq.l  #8, %sp
        moveq   #0, %d0
        rts

| Last in "sources": .run ends on a multiple of 4.
        .balign 4
