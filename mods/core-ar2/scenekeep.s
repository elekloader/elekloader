| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.28, scene- and perf-scope fields (scenekeep.c): each list
| routine's first instructions (the 6 bytes its jmp site replaces), then a
| jump to the next, called like the stock routine; and the two receive sites
| of the host's list write. OS 1.74 (KB scene-perf-trace, "Hook site facts").
        .text
        .globl  core_sk_scene_copy_body, core_sk_scene_cut_body, core_sk_scene_paste_body
        .globl  core_sk_scene_undo_body, core_sk_scene_clear_body, core_sk_scene_clear_all_body
        .globl  core_sk_perf_copy_body, core_sk_perf_cut_body, core_sk_perf_paste_body
        .globl  core_sk_perf_undo_body, core_sk_perf_clear_body, core_sk_perf_clear_all_body
        .globl  core_sk_scene_rx_site, core_sk_perf_rx_site
        .align  2

core_sk_scene_copy_body:                | 0x400b8e60 (list, i)
        link.w  %fp,#-0x20
        moveq   #11,%d0
        jmp     0x400b8e66
core_sk_scene_cut_body:                 | 0x400b8c80 (list, i, undo)
        link.w  %fp,#-0x28
        moveq   #11,%d0
        jmp     0x400b8c86
core_sk_scene_paste_body:               | 0x400b8f16 (list, j, undo)
        link.w  %fp,#-0x34
        moveq   #11,%d0
        jmp     0x400b8f1c
core_sk_scene_undo_body:                | 0x400b8d68 (list, j, kind)
        link.w  %fp,#-0x28
        moveq   #11,%d0
        jmp     0x400b8d6e
core_sk_scene_clear_body:               | 0x400b87fa (list, i)
        link.w  %fp,#-0xc
        move.l  %a2,-(%sp)
        jmp     0x400b8800
core_sk_scene_clear_all_body:           | 0x400b886c (list)
        link.w  %fp,#-0xc
        move.l  %a2,-(%sp)
        jmp     0x400b8872

core_sk_perf_copy_body:                 | 0x400ad74a (list, i)
        link.w  %fp,#-0x20
        moveq   #11,%d0
        jmp     0x400ad750
core_sk_perf_cut_body:                  | 0x400ad56a (list, i, undo)
        link.w  %fp,#-0x28
        moveq   #11,%d0
        jmp     0x400ad570
core_sk_perf_paste_body:                | 0x400ad800 (list, j, undo)
        link.w  %fp,#-0x34
        moveq   #11,%d0
        jmp     0x400ad806
core_sk_perf_undo_body:                 | 0x400ad652 (list, j, kind)
        link.w  %fp,#-0x28
        moveq   #11,%d0
        jmp     0x400ad658
core_sk_perf_clear_body:                | 0x400ad0de (list, i)
        link.w  %fp,#-0xc
        move.l  %a2,-(%sp)
        jmp     0x400ad0e4
core_sk_perf_clear_all_body:            | 0x400ad156 (list)
        link.w  %fp,#-0xc
        move.l  %a2,-(%sp)
        jmp     0x400ad15c

| 0x401037ce and 0x40103712 in the host's message handler 0x40102fd0
| (items 0x11, scenes, and 0x10, performances): `jsr` clear all with the
| list object at (%sp) and the received list, decoded into live form
| (48 x 5 B), at %a2. Core compares, then calls stock's clear all.
core_sk_scene_rx_site:
        move.l  %a2,-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     core_sk_scene_rx
        addq.l  #8,%sp
        rts
core_sk_perf_rx_site:
        move.l  %a2,-(%sp)
        move.l  8(%sp),-(%sp)
        jsr     core_sk_perf_rx
        addq.l  #8,%sp
        rts
