| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| smpl-machines 0.9: the functions mods call that return a pointer, in %d0 and %a0 (pointers.inc).
        .include "../core/pointers.inc"
        .text
        .align  2
        both    smpl_sound_machine, 1
        both    smpl_track_machine, 1
        both    smpl_track_sound, 1
