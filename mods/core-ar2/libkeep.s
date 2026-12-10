| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.30, the sound library's records (libkeep.c): two sites inside
| the library's get and put. Each calls libkeep.c with every register kept,
| then runs the instructions its jmp replaced (last, since stock's next
| instruction may test the flags the second one sets) and jumps back.
| OS 1.74 (KB library-hooks-174, "Patch-site summary").
        .text
        .globl  core_lib_get_site, core_lib_put_site
        .align  2

| get 0x40094b86, its success point: %d5 n, %d2 the stored sound read
| (converted), (-0x8,%a6) the new live sound; the store mutex held
core_lib_get_site:
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  %d5,-(%sp)              | n
        move.l  %d2,-(%sp)              | the stored sound
        move.l  -0x8(%a6),-(%sp)        | the live sound
        jsr     core_lib_got
        lea     12(%sp),%sp
        movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        move.l  -0x4(%a6),%d0
        move.l  -0x8(%a6),(%a2)
        jmp     0x40094b8e

| put 0x40094c4a, after the raw write: %d0 its status (0 written), %d4 the
| live sound, %d5 the stored sound as written, (0x10,%a6) n; the raw
| write's three arguments still on the stack; the store mutex held
core_lib_put_site:
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  0x10(%a6),-(%sp)        | n
        move.l  %d5,-(%sp)              | the stored sound
        move.l  %d4,-(%sp)              | the live sound
        move.l  %d0,-(%sp)              | the status
        jsr     core_lib_put
        lea     16(%sp),%sp
        movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        lea     12(%sp),%sp
        move.l  %d0,%d2
        jmp     0x40094c50
