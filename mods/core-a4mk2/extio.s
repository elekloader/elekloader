| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.14, the extension (extio.c): PASTE PROJECT's slot write. The
| jmp site 0x40020c30 in the paste job (0x40020bbe) replaces stock's
| "clr.l -8(%a6); jsr 0x40020884" (store, slot, progress already pushed):
| the clear, then store.c's core_paste_write(store, slot, progress), which
| gives the slot its extension and calls 0x40020884 itself, and back with
| its %d0. OS 1.56.
        .text
        .globl  core_paste_site
        .align  2
core_paste_site:                        | 0x40020c30
        clr.l   -8(%a6)
        jsr     core_paste_write
        jmp     0x40020c38
