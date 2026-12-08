| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.27, the extension (extio.c): the track copy's and paste's first
| instructions (the bytes their jmp sites replace), then a jump to the next.
| Called like the stock routine. OS 1.74.
        .text
        .globl  core_track_copy_body, core_track_paste_body
        .align  2
core_track_copy_body:                   | 0x400c2f68 (track)
        link.w  %fp,#-40
        movem.l %d2-%d3/%a2-%a5,(%sp)
        jmp     0x400c2f70
core_track_paste_body:                  | 0x400c47c0 (track, undo)
        link.w  %fp,#-60
        movem.l %d2-%d6/%a2-%a5,(%sp)
        jmp     0x400c47c8
