| SPDX-License-Identifier: GPL-2.0-or-later
| Drive Loader: the sites' writes and the cache flush (Analog Four MKII, OS 1.56: the
| Rytm 1.74's (drive-loader-ar2 0.16), unchanged: the A4 sets the same CACR and ACR0,
| 0x4000119c..0x400011ac).

        .text

| dl_flush(lo, hi): push the data cache's lines over [lo, hi) (the area the link wrote) to
| memory, then invalidate the instruction and branch caches. Each line is pushed by its own
| address, `cpushl %dc,(line)`, as the Rytm's stock 1.74 does: on the MCF5441x core both
| units use, a set-and-way operand pushes nothing, the address form reaches DDR (both probed
| on a Rytm unit). The mods' code then reaches the instruction cache from DDR, not from a
| copyback line that eviction had not yet written. Then CACR 0xA40CE100: MAIN's own value
| (0xA50CE100, set at 0x400008e4) without DCINVA, so no dirty line is ever dropped.
        .globl  dl_flush
dl_flush:
        move.l  4(%sp), %d0
        and.l   #-16, %d0               | lo's line
        move.l  %d0, %a0
        move.l  8(%sp), %d1             | hi
1:      cmp.l   %d1, %a0
        bcc.s   2f
        cpushl  %dc, (%a0)
        lea     16(%a0), %a0
        bra.s   1b
2:      nop                             | the pushes are done
        move.l  #0xA40CE100, %d0
        movec   %d0, %cacr
        nop
        rts

| dl_apply_site(addr, src, len): one +Drive site's new bytes over the running main OS, with
| interrupts masked (SR 0x2700) from the first byte to the last push, then the data cache's
| lines over it pushed to memory, each by its own address (as dl_flush). dl_flush, after the
| last site, invalidates the instruction and branch caches.
        .globl  dl_apply_site
dl_apply_site:
        move.l  %d2, -(%sp)
        move.l  8(%sp), %a0
        move.l  12(%sp), %a1
        move.l  16(%sp), %d1
        move.w  %sr, %d2
        move.w  #0x2700, %sr
        move.l  %a0, %d0
        add.l   %d1, %d0                | the site's end
        tst.l   %d1
        beq.s   2f
1:      move.b  (%a1)+, (%a0)+
        subq.l  #1, %d1
        bne.s   1b
2:      move.l  8(%sp), %d1
        and.l   #-16, %d1               | the site's first line
3:      cmp.l   %d0, %d1
        bcc.s   4f
        move.l  %d1, %a0
        cpushl  %dc, (%a0)
        add.l   #16, %d1
        bra.s   3b
4:      nop                             | the pushes are done
        move.w  %d2, %sr
        move.l  (%sp)+, %d2
        rts
