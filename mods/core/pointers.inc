| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2 0.41, core-a4mk2 0.18, smpl-machines 0.9: `both NAME, args` is a function mods call that
| returns a pointer, which they get in %d0 and %a0, whichever gcc built it and the mod (pointers.h).
| It calls the C function, NAME_in_d0, with the caller's arguments, args long words.
        .macro  both name, args
        .globl  \name
\name:
        .rept   \args
        move.l  4*\args(%sp),-(%sp)      | the last one first; each push brings the one before it here
        .endr
        jsr     \name\()_in_d0
        .if     \args
        lea     4*\args(%sp),%sp
        .endif
        movea.l %d0,%a0
        rts
        .endm
