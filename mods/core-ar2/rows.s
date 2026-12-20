| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.8: the sites of the mod p-lock rows (rows.c). Each is a jmp
| site at a routine's entry: core runs the routine (its displaced
| instructions, then a jump back into it), then its own part (OS 1.74).
        .text
        .globl  core_memcpy, core_row_load, core_rebuild, core_trig_locks
        .globl  core_memset, core_new, core_new_array, core_track_clear, core_step_clear
        .globl  core_trig_list, core_euclid_list, core_lock_paste, core_dump_check
        .globl  core_lockclr_list, core_lockclr_step, core_memcpy_stream
        .globl  core_follow_flags, core_rows_lo, core_rows_hi
        .align  2

| 0x40098bc0, memcpy (dst, src, n): `movea.l 4(%sp),%a1; movea.l 8(%sp),%a0`.
| A copy of 88 bytes or more takes the mod locks of the step records copied.
| (0.33) core_follow_flags first: while nothing is followed, stock's copy.
core_memcpy:
        moveq   #88,%d0
        cmp.l   12(%sp),%d0
        bhi.w   0f
        tst.l   core_follow_flags         | (0.33) no step owners, per-step fields,
        beq.w   0f                        | lock entries or extension follow
        tst.w   core_follow_flags         | (0.33) step owners or per-step fields:
        beq.w   4f                        | a copy whose source or destination
        move.l  8(%sp),%d0                | meets the live patterns (the step
        move.l  %d0,%d1                   | owners' dense tags and the per-step
        add.l   12(%sp),%d1               | fields' records) or the side store's
        bsr.w   stepx_meets               | span; any other copy can carry tags or
        bne.w   1f                        | fields only as ledger entries, which
        move.l  4(%sp),%d0                | the test at 4 finds (the 0.17 step
        move.l  %d0,%d1                   | owners' "always followed", README)
        add.l   12(%sp),%d1
        bsr.w   stepx_meets
        bne.w   1f
4:      tst.b   core_follow_flags+2       | no lock entries: nothing to follow,
        beq.w   3f                        | stock's copy alone (or the extension's)
        move.l  8(%sp),%d0                | (0.17) src and dst both outside
        cmp.l   core_rows_hi,%d0          | [core_rows_lo, core_rows_hi), the
        bcc.w   2f                        | span every entry's address is in:
        add.l   12(%sp),%d0               | the same
        cmp.l   core_rows_lo,%d0
        bhi.w   1f
2:      move.l  4(%sp),%d0
        cmp.l   core_rows_hi,%d0
        bcc.w   3f
        add.l   12(%sp),%d0
        cmp.l   core_rows_lo,%d0
        bhi.w   1f
3:      tst.b   core_follow_flags+3       | (0.28) an item's copy carries its
        beq.w   0f                        | extension handle: core_ext_copied
        move.l  4(%sp),%d0                | (0.28) not into a stored image: the
        sub.l   #0x405c8f20,%d0           | stored project's (a part save) or
        cmp.l   #0x1f9f32,%d0             | a whole save's (st_file_save); the
        bcs.w   0f                        | stored image's keep covers those
        move.l  4(%sp),%d0
        sub.l   core_follow_img,%d0
        cmp.l   #0x1f9f32,%d0
        bcs.w   0f
        move.l  8(%sp),%d0                | (0.28) only a copy whose source or
        cmp.l   #0x41318847,%d0           | destination meets the live items'
        bcc.w   5f                        | span [0x407c89e3, 0x41318847) (the
        add.l   12(%sp),%d0               | patterns, kits and pool sounds
        cmp.l   #0x407c89e3,%d0           | core_ext_copied looks at); the
        bhi.w   6f                        | rest (about 15,000 a second at
5:      move.l  4(%sp),%d0                | idle on a unit) go straight to stock's
        cmp.l   #0x41318847,%d0
        bcc.w   0f
        add.l   12(%sp),%d0
        cmp.l   #0x407c89e3,%d0
        bls.w   0f
6:      move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     memcpy_body
        lea     12(%sp),%sp
        move.l  %d0,-(%sp)
        move.l  16(%sp),-(%sp)            | n
        move.l  16(%sp),-(%sp)            | src
        move.l  16(%sp),-(%sp)            | dst
        jsr     core_ext_copied
        lea     12(%sp),%sp
        move.l  (%sp)+,%d0
        rts
0:      movea.l 4(%sp),%a1
        movea.l 8(%sp),%a0
        jmp     0x40098bc8
1:      move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     memcpy_body
        lea     12(%sp),%sp
        move.l  %d0,-(%sp)
        move.l  16(%sp),-(%sp)            | n
        move.l  16(%sp),-(%sp)            | src
        move.l  16(%sp),-(%sp)            | dst
        jsr     core_rows_memcpy
        lea     12(%sp),%sp
        move.l  (%sp)+,%d0
        rts

| (0.33) stock's memcpy past the hook: the displaced instructions, then its
| body. Also core_memcpy_stream, the target of the two Overbridge packers'
| keep2 sites (0x40005d06 in the to-host packer 0x40005c6e, 0x40005f60 in
| the from-host packer 0x40005e9c): each loads memcpy's address into a
| register once and calls it for whole 48-byte frames between the USB
| packet buffers and the audio rings, never pattern, kit, sound or
| extension memory, so the audio interrupt's stream copies skip the tests
| above (about 15,400 a second with the stream on). (0.35) In
| .text.core_hot, on its own 16-byte line.
        .section .text.core_hot, "ax", @progbits
        .balign 16
core_memcpy_stream:
memcpy_body:
        movea.l 4(%sp),%a1
        movea.l 8(%sp),%a0
        jmp     0x40098bc8
        .text

| 0x40098c08, memset (dst, c, n): `movea.l 8(%sp),%a0; moveq...`. The mod
| locks in a block of 88 bytes or more go.
core_memset:
        moveq   #88,%d0
        cmp.l   12(%sp),%d0
        bhi.s   1f
        tst.l   core_follow_flags         | (0.33) nothing followed
        beq.s   1f
        tst.w   core_follow_flags         | (0.33) step owners or per-step
        beq.s   4f                        | fields: a block that meets the live
        move.l  4(%sp),%d0                | patterns or the side store's span;
        move.l  %d0,%d1                   | elsewhere tags and fields are ledger
        add.l   12(%sp),%d1               | entries (4)
        bsr.w   stepx_meets
        bne.s   0f
4:      tst.b   core_follow_flags+2       | and the block outside the entries'
        beq.s   1f                        | span (or none)
        move.l  4(%sp),%d0
        cmp.l   core_rows_hi,%d0
        bcc.s   1f
        add.l   12(%sp),%d0
        cmp.l   core_rows_lo,%d0
        bls.s   1f
0:      move.l  12(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     core_rows_drop
        addq.l  #8,%sp
1:      movea.l 8(%sp),%a0
        mvz.b   11(%sp),%d0
        jmp     0x40098c10

| 0x40082a40, 0x40082a46, operator new and new[] (n): `jmp 0x400827c4`.
| No mod locks are left in memory given out afresh.
core_new:
core_new_array:
        move.l  4(%sp),-(%sp)
        jsr     0x400827c4
        addq.l  #4,%sp
        tst.l   %d0
        beq.s   1f
        tst.l   core_follow_flags         | (0.33) nothing followed
        beq.s   1f
        tst.b   core_follow_flags+1       | per-step fields: the side store's
        beq.s   4f                        | span (a block given out is never in
        move.l  %d0,-(%sp)                | the live patterns, so a step owner's
        move.l  %d0,%d1                   | dense tags are never there either)
        add.l   8(%sp),%d1
        bsr.w   stepx_meets
        move.l  (%sp)+,%d0
        tst.l   %d1
        bne.s   0f
4:      tst.b   core_follow_flags+2       | and the block outside the entries'
        beq.s   1f                        | span (or none)
        cmp.l   core_rows_hi,%d0
        bcc.s   1f
        move.l  %d0,%d1
        add.l   4(%sp),%d1
        cmp.l   core_rows_lo,%d1
        bls.s   1f
0:      move.l  %d0,-(%sp)
        move.l  8(%sp),-(%sp)
        move.l  %d0,-(%sp)
        jsr     core_rows_drop
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
1:      move.l  %d0,%a0
        rts

| (0.28) %d1 non-zero (and the flags so) when the block [%d0, %d1) meets
| the live patterns [core_stepx_lo, core_stepx_hi) or the side store's
| span [core_stepx_slo, core_stepx_shi) (empty: both 0); %d0 kept.
stepx_meets:
        cmp.l   core_stepx_hi,%d0
        bcc.s   1f
        cmp.l   core_stepx_lo,%d1
        bhi.s   9f
1:      cmp.l   core_stepx_shi,%d0
        bcc.s   8f
        cmp.l   core_stepx_slo,%d1
        bhi.s   9f
8:      moveq   #0,%d1
        rts
9:      moveq   #1,%d1
        rts

| 0x4001197c, a track's clear (data, locks): `lea -16(%sp),%sp; movem.l
| %d2-%d3/%a2-%a3,(%sp)`. Its 64 step records' mod locks go.
core_track_clear:
        move.l  8(%sp),%d0
        beq.s   1f
        pea     64*88
        move.l  %d0,-(%sp)
        jsr     core_rows_drop
        addq.l  #8,%sp
1:      lea     -16(%sp),%sp
        movem.l %d2-%d3/%a2-%a3,(%sp)
        jmp     0x40011984

| 0x400ac86e, a step's clear (pattern, track, step): `lea -28(%sp),%sp;
| movem.l %d2-%d7/%a2,(%sp)`. Then its mod locks go.
core_step_clear:
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     step_clear_body
        lea     12(%sp),%sp
        move.l  %d0,-(%sp)
        move.l  16(%sp),-(%sp)            | step
        move.l  16(%sp),-(%sp)            | track
        move.l  16(%sp),-(%sp)            | pattern
        jsr     core_rows_step_clear
        lea     12(%sp),%sp
        move.l  (%sp)+,%d0
        rts
step_clear_body:
        lea     -28(%sp),%sp
        movem.l %d2-%d7/%a2,(%sp)
        jmp     0x400ac876

| 0x4003dd44 and 0x4003e010 in the trig page's handler (0x4003cc94), the
| two calls that clear held trigs' locks and nothing else: `jsr 0x400c1d2c`
| (a list of steps) and `jsr 0x400c0624` (one step). The steps' per-step
| fields stay (stepxio.c), as their NOTE and VELOCITY do; a trig's or a
| page's clear still clears them.
core_lockclr_list:
        addq.l  #1,core_stepx_keep
        move.l  8(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     0x400c1d2c
        addq.l  #8,%sp
        subq.l  #1,core_stepx_keep
        rts
core_lockclr_step:
        addq.l  #1,core_stepx_keep
        move.l  8(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     0x400c0624
        addq.l  #8,%sp
        subq.l  #1,core_stepx_keep
        rts

| 0x400c4d62 in trig copy, after its loop over a held step's 42 codes
| (the track record %a3, the step at (%a2), the lock list %d2, the entry
| %d6): `movea.l -84(%fp),%a4; move.l 8(%a4),%d0`. The step's mod locks
| join the list.
core_trig_list:
        move.l  %d6,-(%sp)
        move.l  %d2,-(%sp)
        move.l  (%a2),-(%sp)
        move.l  %a3,-(%sp)
        jsr     core_rows_list
        lea     16(%sp),%sp
        movea.l -84(%fp),%a4
        move.l  8(%a4),%d0
        jmp     0x400c4d6a

| 0x400c3eb0 in Euclid's convert, after its loop (the track record %a2,
| the step %d2, the lock list %d4, the entry 44(%sp)): `move.l %d2,-(%sp);
| move.l #0x400c070a,%d7`.
core_euclid_list:
        pea     44(%sp)
        move.l  %d4,-(%sp)
        move.l  %d2,-(%sp)
        move.l  %a2,-(%sp)
        jsr     core_rows_list
        lea     16(%sp),%sp
        move.l  %d2,-(%sp)
        move.l  #0x400c070a,%d7
        jmp     0x400c3eb8

| 0x400c058c, a lock's set (track record, step, code, value, fine), as a
| paste of a listed step makes it: `lea -12(%sp),%sp; movem.l
| %d2-%d3/%a2,(%sp)`. A code above 41 is a mod lock.
core_lock_paste:
        moveq   #41,%d0
        cmp.l   12(%sp),%d0
        blt.s   1f
        lea     -12(%sp),%sp
        movem.l %d2-%d3/%a2,(%sp)
        jmp     0x400c0594
1:      move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        jsr     core_rows_paste
        lea     16(%sp),%sp
        rts

| 0x40008f98, row load (live lock store, rows): `lea -36(%sp),%sp; movem.l
| %d2-%d6/%a2-%a5,(%sp)`. Then the rows with mod codes become the shadow.
core_row_load:
        move.l  8(%sp),-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     row_load_body
        addq.l  #8,%sp
        move.l  %d0,-(%sp)
        move.l  12(%sp),-(%sp)            | rows
        move.l  12(%sp),-(%sp)            | the lock store
        jsr     core_rows_load
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
        rts
row_load_body:
        lea     -36(%sp),%sp
        movem.l %d2-%d6/%a2-%a5,(%sp)
        jmp     0x40008fa0

| 0x40009216, rebuild (rows, live lock store, ...): `lea -48(%sp),%sp;
| movem.l %d2-%d7/%a2-%a6,(%sp)`. Then the shadow's rows go after stock's.
core_rebuild:
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        move.l  12(%sp),-(%sp)
        jsr     rebuild_body
        lea     12(%sp),%sp
        move.l  %d0,-(%sp)
        move.l  12(%sp),-(%sp)            | the lock store
        move.l  12(%sp),-(%sp)            | rows
        jsr     core_rows_save
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
        rts
rebuild_body:
        lea     -48(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        jmp     0x4000921e

| 0x4009a954, a trig's locks (track, out, the step's locks, fine bytes):
| `clr.w %d0; lea -32(%sp),%sp`. Then core notes the trig's mod locks.
core_trig_locks:
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        move.l  16(%sp),-(%sp)
        jsr     trig_locks_body
        lea     16(%sp),%sp
        move.l  %d0,-(%sp)
        move.l  16(%sp),-(%sp)            | the step's locks
        move.l  12(%sp),-(%sp)            | track
        jsr     core_rows_trig
        addq.l  #8,%sp
        move.l  (%sp)+,%d0
        rts
trig_locks_body:
        clr.w   %d0
        lea     -32(%sp),%sp
        jmp     0x4009a95a

| 0x4000d79c in a received pattern's load, once stock's check has passed
| (the live pattern %d3, the buffer %d2): `move.l %d2,16(%sp); move.l
| %d3,12(%sp)`, then stock's tail call of the load. The buffer's mod rows
| stay only with this build's marker.
core_dump_check:
        move.l  %d2,-(%sp)
        jsr     core_dump_in
        addq.l  #4,%sp
        move.l  %d2,16(%sp)
        move.l  %d3,12(%sp)
        jmp     0x4000d7a4

| (0.33) the wrappers' gate line, 16-byte aligned: core_follow_flags's four
| bytes are step owners present (steps.c, at core_boot_drive), per-step
| fields followed (stepxio.c), lock entries present (rows.c, with
| core_rows_ents) and the extension's follow (extio.c); each starts as "on"
| where it is not yet known. Then the span every ledger entry's address is
| in (rows.c).
        .data
        .balign 16
core_follow_flags:
        .byte   1, 1, 0, 0
core_rows_lo:
        .long   0xffffffff
core_rows_hi:
        .long   0
        .long   0
| (0.38) the per-step fields' data gate's map (stepxio.c): a bit per live
| track record that may hold step data, read by the follower's take and
| give, on lines of its own after the gate line
        .globl  core_stepx_map, core_stepx_dirty, core_stepx_state
        .hidden core_stepx_dirty, core_stepx_state
        .balign 16
core_stepx_map:
        .space  256
core_stepx_dirty:
        .space  256
core_stepx_state:                       | stale (1 until the first rescan), building
        .byte   1, 0
        .balign 4
