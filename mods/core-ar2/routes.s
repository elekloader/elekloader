| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.9: the engine push's route entries, for velocity and
| aftertouch routes to a mod parameter (routes.c); from 0.33 one site for
| both loops. OS 1.74.
|
| The engine push (0x4011f60a, sound, track) writes track t's route entries
| at 0x8000ea3c + 0x20 t: 4 velocity {s16 amount, s16 index} at +0x00, then
| 4 aftertouch at +0x10, index = t x 42 + 26 + code into the engine's
| parameter words (0x8000f774); the audio interrupt adds g x amount to each
| (0x4011de2a). A code above 41 would index another track's parameter, so
| here such an entry gets stock's empty one (index 25, amount 0, as stock's
| scene and performance builds give it), and core keeps the route's amount
| and code in core_routes, laid out as the engine's entries (one long per
| route, {s16 amount, s16 code}, 0 for a stock route), for core_mod_offset.
        .text
        .globl  core_route_push
        .align  2

        .equ    ENTRIES, 0x8000ea3c

| 0x4011f6a8, the first instruction of the push's velocity loop:
| `move.w 112(%a1),1216(%a0)`. Here a2 is the sound, d0 = t x 42 + 26 and
| d2 = t << 5. Both loops (4 velocity routes at sound +0x70, then 4
| aftertouch routes at +0x8c, 3 bytes each: amount word, code) run here in
| one pass, and the stub rejoins at 0x4011f6e6 (`clr.l %d0`, then the
| push's exit, which restores d2-d4 and a2 from its own save). d1 and a0-a1
| are free. A velocity amount keeps only its high byte (the low byte is mod
| storage, route.s); an aftertouch amount goes as stored.
| One route at a2, its amount word in d3 and its code at 2(%a2): up to 41
| stock's entry {amount, t x 42 + 26 + code}; above, stock's empty entry
| {0, 25} and {amount, code} in core_routes.
        .macro  ROUTE
        mvs.b   2(%a2),%d2
        addq.l  #3,%a2
        cmpi.l  #41,%d2
        bgt.s   8f
        add.l   %d0,%d2
        move.w  %d3,(%a0)+
        move.w  %d2,(%a0)+
        clr.l   (%a1)+
        bra.s   9f
8:      clr.w   (%a0)+
        move.w  #25,(%a0)+
        move.w  %d3,(%a1)+
        move.w  %d2,(%a1)+
9:
        .endm

core_route_push:
        lea     ENTRIES,%a0
        adda.l  %d2,%a0
        lea     core_routes,%a1
        adda.l  %d2,%a1
        lea     0x70(%a2),%a2
        moveq   #4,%d1
1:      move.w  (%a2),%d3
        and.l   #0xffffff00,%d3
        ROUTE
        subq.l  #1,%d1
        bne.s   1b
        lea     0x8c-0x7c(%a2),%a2
        moveq   #4,%d1
2:      move.w  (%a2),%d3
        ROUTE
        subq.l  #1,%d1
        bne.s   2b
        jmp     0x4011f6e6

| 0x4004b81a, a route's knob in the VELOCITY MOD and AFTERTOUCH views (the
| destination's id in %d6, its short label already at 44(%sp), from record 0
| for an id above 468): `move.l %d6,-(%sp); jsr 0x40006eca; move.l
| %d0,-(%sp); jsr 0x40007296`, the id's category name, in %d0, with the two
| arguments left on the stack for the caller's later pop. A pseudo id's knob
| shows its category (MOD when it has none) and its short name, where stock
| would show record 0's (ERR, ERR); (0.34) a faced stock id its face's
| label (core_dst_face_label).
        .globl  core_route_label
core_route_label:
        cmp.l   #469,%d6
        bcc.s   3f
        move.l  %d6,-(%sp)
        jsr     core_dst_face_label
        addq.l  #4,%sp
        tst.l   %d0
        beq.s   1f
        move.l  %d0,44(%sp)
        bra.s   1f
3:
        move.l  %d6,-(%sp)
        jsr     core_pseudo_short
        addq.l  #4,%sp
        tst.l   %d0
        beq.s   1f
        move.l  %d0,44(%sp)
        move.l  %d6,-(%sp)
        jsr     core_pseudo_category
        move.l  %d0,-(%sp)               | in place of stock's second argument
        jmp     0x4004b82a
1:      move.l  %d6,-(%sp)
        jsr     0x40006eca
        move.l  %d0,-(%sp)
        jsr     0x40007296
        jmp     0x4004b82a
