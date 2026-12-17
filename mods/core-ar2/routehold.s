| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.31: the audio routing, held by a mod, and the Overbridge
| stream's last block with audio from the host (docs/ADAPTING.md,
| "Routing holds (core-ar2 0.31, Analog Rytm MKII)";
| elekloader/sdk/include/analog-rytm-mk2/routing.h). Every address is OS
| 1.74's; nothing of stock's code or tables is copied.
|
| Once an audio block the interrupt (0x4011fb66) picks the two track masks
| it works with: ROUTE TO MAIN and SEND TO FX, each the kit's own when the
| kit has one and the global setting otherwise. Right after that choice,
| where it goes on to load the address of its voice output table, is the
| first site: core ORs the held masks into the two registers and loads
| that address itself. A second routine, the sampler's monitor mix into
| the main output, makes the same choice of ROUTE TO MAIN for itself; its
| choice is the second site, which core makes in its place and ORs the
| held mask into. So the sampler monitors a held track that is its source
| as it does a track with ROUTE TO MAIN off. Neither the kit nor the global setting
| is written, so letting go is the restore. While core_route_bypass is not
| 0 the held masks are left out, whoever holds them: any code, an
| interrupt too, sets it with one store.
|
| In every USB mode but USB AUDIO/MIDI the interrupt fetches the host's
| audio once a block with one call, the third site. Core makes the call with the same
| arguments and looks at the fetch's own place in what the host sent
| before and after it: it moves only when the fetch takes frames. A block
| where it moved is noted in core_usb_stream_block. The fetch fills what
| the host did not send with silence and tells nobody, so this is the only
| sign that a host has stopped sending.
|
| With nobody holding, the masks are stock's: two ORs of zero a block. The
| stream note is two compares a block, and nothing in USB AUDIO/MIDI
| mode, whose branch of the interrupt does not reach the call. Only an
| Overbridge host sends frames, so the note moves in that mode alone.

        .equ    VOICE_OUTS, 0x401f888c          | the address the first site's place loads
        .equ    KIT_MAIN, 0x8000ed6c            | the kit's ROUTE TO MAIN, negative for none
        .equ    SET_MAIN_LOW, 0x8000ee5a        | the low word of the global ROUTE TO MAIN
        .equ    SET_MAIN, 0x8000ee58            | (0.37) the global ROUTE TO MAIN
        .equ    KIT_FX, 0x8000ed70              | (0.37) the kit's SEND TO FX, negative for none
        .equ    SET_FX, 0x8000ee5c              | (0.37) the global SEND TO FX
        .equ    OB_FETCH, 0x40005e9c            | the Overbridge fetch, four arguments
        .equ    OB_HEAD, 0x402d7394             | its place in the host's packets
        .equ    OB_AT, 0x402d7148               | and in the current one

| (0.35) The three sites are in .text.core_hot, each from a 16-byte line;
| core_route_bypass, the two masks and core_usb_stream_block are in core's
| hot data (hot.s).
        .section .text.core_hot, "ax", @progbits
        .globl  core_route_hold_site, core_route_hold_site2, core_usb_stream_site
        .globl  core_route_hold, core_route_release, core_route_holder
        .globl  core_route_masks
        .balign 16

| 0x401212da, in the audio interrupt, with ROUTE TO MAIN in %d2 and SEND
| TO FX in %d3. What follows sets the flags again before it reads them.
core_route_hold_site:
        tst.l   core_route_bypass
        bne.s   1f
        or.l    route_out_main, %d2
        or.l    route_out_fx, %d3
1:      lea     VOICE_OUTS, %a0
        rts

        .balign 16
| 0x4010ecc6, 14 bytes: ROUTE TO MAIN into %d1, the kit's or the low word
| of the setting.
core_route_hold_site2:
        move.l  KIT_MAIN, %d1
        bge.s   1f
        move.w  SET_MAIN_LOW, %d1
1:      tst.l   core_route_bypass
        bne.s   2f
        or.l    route_out_main, %d1
2:      rts

        .balign 16
| 0x4011fdac, in the audio interrupt: the call of the Overbridge fetch.
| Its four arguments are on the stack above the return address; the caller
| drops them. %d0, %d1, %a0 and %a1 are the call's to use.
core_usb_stream_site:
        move.l  OB_AT, -(%sp)
        move.l  OB_HEAD, -(%sp)
        move.l  24(%sp), -(%sp)
        move.l  24(%sp), -(%sp)
        move.l  24(%sp), -(%sp)
        move.l  24(%sp), -(%sp)
        jsr     OB_FETCH
        lea     16(%sp), %sp
        move.l  (%sp)+, %d0             | the head before
        move.l  (%sp)+, %d1             | the offset before
        cmp.l   OB_HEAD, %d0
        bne.s   1f
        cmp.l   OB_AT, %d1
        beq.s   2f
1:      move.l  core_block, %d0
        move.l  %d0, core_usb_stream_block
2:      rts
        .section .run, "ax"
        .align  2

| int32_t core_route_hold(const void *who, uint32_t main_out, uint32_t fx_out)
| Hold the two masks for who. 0 done, -1 refused: another holds them or
| who is 0. The interrupt reads each mask whole, so it sees the old one or
| the new one.
core_route_hold:
        move.l  4(%sp), %d1             | who
        beq.s   9f
        move.l  route_holder, %d0
        beq.s   1f                      | nobody holds them
        cmp.l   %d0, %d1
        bne.s   9f                      | someone else does
1:      move.l  %d1, route_holder
        move.l  8(%sp), %d0
        move.l  %d0, route_out_main
        move.l  12(%sp), %d0
        move.l  %d0, route_out_fx
        moveq   #0, %d0
        rts
9:      moveq   #-1, %d0
        rts

| int32_t core_route_release(const void *who): let who's hold go. 0 done,
| -1 refused: who does not hold them.
core_route_release:
        move.l  4(%sp), %d1
        beq.s   9b
        cmp.l   route_holder, %d1
        bne.s   9b
        clr.l   route_out_main          | the masks first, then the holder
        clr.l   route_out_fx
        clr.l   route_holder
        moveq   #0, %d0
        rts

| const void *core_route_holder(void): who holds them, 0 for nobody. A
| pointer comes back in %a0 (gcc's m68k ABI), and in %d0 as well.
core_route_holder:
        move.l  route_holder, %d0
        movea.l %d0, %a0
        rts

| (0.37) uint32_t core_route_masks(uint32_t *main_out, uint32_t *fx_out)
| The two masks the audio code uses, the tracks left out: stock's choice
| (the kit's when it has one, else the global setting; as the interrupt
| reads them just before the first site) with the held masks ORed in
| unless core_route_bypass is set. Either pointer may be 0; returns the
| main mask. Any task or interrupt: each word is read whole.
core_route_masks:
        move.l  KIT_MAIN, %d0
        bge.s   1f
        move.l  SET_MAIN, %d0
1:      move.l  KIT_FX, %d1
        bge.s   2f
        move.l  SET_FX, %d1
2:      tst.l   core_route_bypass
        bne.s   3f
        or.l    route_out_main, %d0
        or.l    route_out_fx, %d1
3:      tst.l   4(%sp)                  | main_out
        beq.s   4f
        movea.l 4(%sp), %a0
        move.l  %d0, (%a0)
4:      tst.l   8(%sp)                  | fx_out
        beq.s   5f
        movea.l 8(%sp), %a0
        move.l  %d1, (%a0)
5:      rts

        .bss
        .align  2
route_holder:
        .space  4
