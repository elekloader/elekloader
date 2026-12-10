| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.14, perf-scope fields (perfkeep.c): each perf routine's first
| instructions (the 8 bytes its jmp site covers), then a jump past them,
| called like the stock routine; and the host's write of one entry. OS 1.56
| (KB storage-scope-trace, "Build inputs" 6).
        .text
        .globl  core_pk_setup_copy_body, core_pk_setup_paste_body, core_pk_setup_clear_body
        .globl  core_pk_param_copy_body, core_pk_param_paste_body, core_pk_param_clear_body
        .globl  core_pk_rx_site
        .align  2

core_pk_setup_copy_body:                | 0x4009ddec (kit object)
        link.w  %fp,#-0x20
        movem.l %d2/%a2-%a4,(%sp)
        jmp     0x4009ddf4
core_pk_setup_paste_body:               | 0x4009e410 (kit object)
        link.w  %fp,#-0x2c
        movem.l %d2-%d3/%a2-%a4,(%sp)
        jmp     0x4009e418
core_pk_setup_clear_body:               | 0x4009e570 (kit object, undo)
        link.w  %fp,#-0x30
        movem.l %d2-%d5/%a2-%a5,(%sp)
        jmp     0x4009e578
core_pk_param_copy_body:                | 0x400a4414 (PerfParam)
        link.w  %fp,#-0x24
        movem.l %d2-%d3/%a2-%a4,(%sp)
        jmp     0x400a441c
core_pk_param_paste_body:               | 0x400a46d2 (PerfParam)
        link.w  %fp,#-0x34
        movem.l %d2-%d3/%a2-%a4,(%sp)
        jmp     0x400a46da
core_pk_param_clear_body:               | 0x400a45cc (PerfParam, undo)
        link.w  %fp,#-0x30
        movem.l %d2-%d4/%a2-%a4,(%sp)
        jmp     0x400a45d4

| 0x400f8ba0 in the host handler 0x400f8022, kind 0x10, once the received
| entry decoded: %a3 its PerfParam object, %d3 the decoded entry (live
| form), the live entry still the old one. Core compares, then the three
| instructions the jmp site covers, and on.
core_pk_rx_site:
        lea     -16(%sp),%sp
        movem.l %d0-%d1/%a0-%a1,(%sp)
        move.l  %d3,-(%sp)
        move.l  %a3,-(%sp)
        jsr     core_pk_rx
        addq.l  #8,%sp
        movem.l (%sp),%d0-%d1/%a0-%a1
        lea     16(%sp),%sp
        movea.l (%a3),%a0
        movea.l %d3,%a2
        clr.l   -(%sp)
        jmp     0x400f8ba6
