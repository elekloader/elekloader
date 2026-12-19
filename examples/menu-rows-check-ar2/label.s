| SPDX-License-Identifier: GPL-2.0-or-later
| menu-rows-check: the rows' label callbacks. As hooks-check-ar2's label.s
| (the string to build at a0, d0 returns a0, std::string through
| STRING_CTOR), with the text from check.c's mr_fill(which) each draw.
        .text
        .globl  mr_label_k0, mr_label_k2, mr_label_t1, mr_label_k3, mr_label_p2
        .align  2
mr_label_k0:
        moveq   #0, %d0
        bra.s   1f
mr_label_k2:
        moveq   #1, %d0
        bra.s   1f
mr_label_t1:
        moveq   #2, %d0
        bra.s   1f
mr_label_k3:
        moveq   #3, %d0
        bra.s   1f
mr_label_p2:
        moveq   #4, %d0
1:      link    %a6, #-4
        move.l  %d2, -(%sp)
        move.l  %a0, %d2
        move.l  %d0, -(%sp)
        jsr     mr_fill                 | returns nothing; fills mr_buf
        addq.l  #4, %sp
        pea     -1(%a6)                 | the allocator, a byte on the frame
        pea     mr_buf
        move.l  %d2, -(%sp)
        jsr     STRING_CTOR
        lea     12(%sp), %sp
        move.l  %d2, %d0
        move.l  -8(%a6), %d2
        unlk    %a6
        rts
