| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.14, step-scope fields (stepkeep.c): each step routine's first
| instructions (the 8 bytes its jmp site covers), then a jump past them,
| called like the stock routine. None of them is PC-relative. OS 1.56 (KB
| storage-scope-trace, "Build inputs" 9 and 10). Trig copy and page copy
| keep ui.s's ev_clip stubs, which stepkeep.c calls instead.
        .text
        .globl  core_st_track_copy_body, core_st_track_paste_body, core_st_track_clear_body
        .globl  core_st_track_undo_body, core_st_shift_body, core_st_trig_paste_body
        .globl  core_st_page_paste_body, core_st_page_clear_body, core_st_page_undo_body
        .globl  core_st_page_move_body, core_st_freeze_body, core_st_trig_clear_body
        .align  2

core_st_track_copy_body:                | 0x400b7cd6 (track)
        link.w  %fp,#-0x28
        movem.l %d2-%d3/%a2-%a5,(%sp)
        jmp     0x400b7cde
core_st_track_paste_body:               | 0x400b9470 (track, undo)
        link.w  %fp,#-0x3c
        movem.l %d2-%d6/%a2-%a5,(%sp)
        jmp     0x400b9478
core_st_track_clear_body:               | 0x400b9666 (track, undo)
        link.w  %fp,#-0x2c
        movem.l %d2-%d4/%a2-%a5,(%sp)
        jmp     0x400b966e
core_st_track_undo_body:                | 0x400b8656 (track, key)
        link.w  %fp,#-0x30
        movem.l %d2-%d5/%a2-%a5,(%sp)
        jmp     0x400b865e
core_st_shift_body:                     | 0x400b6ab4 (track, dir, len)
        lea     -0x120(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        jmp     0x400b6abc
core_st_trig_paste_body:                | 0x400b888a (track, dst step)
        link.w  %fp,#-0x6c
        lea     -0x44(%fp),%a0
        jmp     0x400b8892
core_st_page_paste_body:                | 0x400b8188 (track, undo)
        link.w  %fp,#-0x48
        movem.l %d2-%d7/%a2-%a5,(%sp)
        jmp     0x400b8190
core_st_page_clear_body:                | 0x400b916a (track, undo)
        link.w  %fp,#-0x38
        movem.l %d2-%d7/%a2-%a5,(%sp)
        jmp     0x400b9172
core_st_page_undo_body:                 | 0x400b8444 (track, key)
        link.w  %fp,#-0x38
        movem.l %d2-%d7/%a2-%a5,(%sp)
        jmp     0x400b844c
core_st_page_move_body:                 | 0x400b6502 (track, src page, dst page)
        lea     -0x28(%sp),%sp
        movem.l %d2-%d6/%a2-%a6,(%sp)
        jmp     0x400b650a
core_st_freeze_body:                    | 0x400b8ad8 (track)
        lea     -0x74(%sp),%sp
        movem.l %d2-%d7/%a2-%a6,(%sp)
        jmp     0x400b8ae0
core_st_trig_clear_body:                | 0x400b752c (track, step, lock) (0.14)
        lea     -0x10(%sp),%sp
        movem.l %d2-%d5,(%sp)
        jmp     0x400b7534
