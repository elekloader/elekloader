| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.14, the sound library's records (libkeep.c): the library's
| put, get and copy past the instructions their jmp sites cover. OS 1.56
| (KB storage-scope-trace, "Build inputs" 7).
        .text
        .globl  core_lib_put_body, core_lib_copy_body, core_lib_get
        .align  2

core_lib_put_body:                      | 0x400748bc (fs, live sound, n)
        link.w  %fp,#-0x24
        movem.l %d2-%d5/%a2,(%sp)
        jmp     0x400748c4
core_lib_copy_body:                     | 0x40074fee (fs, n)
        link.w  %fp,#-0x2c
        movea.l #0x24e78,%a0
        jmp     0x40074ff8

| get 0x400747b2 (fs, n), its result through %a0: the 8-byte shared
| pointer the caller gave, whose first word stock sets to the new sound.
| Stock's get runs with %a0 as it came; then libkeep.c's core_lib_got
| (result, n); %d0 and %a0 as stock left them.
core_lib_get:
        move.l  %a0,-(%sp)              | the result
        move.l  12(%sp),-(%sp)          | n
        move.l  12(%sp),-(%sp)          | fs
        movea.l 8(%sp),%a0
        jsr     core_lib_get_body
        addq.l  #8,%sp
        move.l  %d0,-(%sp)
        move.l  %a0,-(%sp)
        move.l  20(%sp),-(%sp)          | n
        move.l  12(%sp),-(%sp)          | the result
        jsr     core_lib_got
        addq.l  #8,%sp
        movea.l (%sp)+,%a0
        move.l  (%sp)+,%d0
        addq.l  #4,%sp
        rts
core_lib_get_body:                      | 0x400747b2
        link.w  %fp,#-0x2c
        movem.l %d2-%d6/%a2-%a3,(%sp)
        jmp     0x400747ba
