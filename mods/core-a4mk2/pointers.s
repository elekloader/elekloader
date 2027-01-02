| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-a4mk2 0.18: the functions mods call that return a pointer, in %d0 and %a0 (pointers.inc).
        .include "../core/pointers.inc"
        .text
        .align  2
        both    core_dst_macros, 1
        both    core_dst_voice, 3
        both    core_knob_stock_ui, 1
        both    core_current_kit_item, 0
        both    core_current_pattern_item, 0
        both    core_current_sound_item, 0
        both    core_kit_item, 1
        both    core_pattern_item, 1
        both    core_project_name, 0
        both    core_payload, 2
        both    core_track_pattern, 1
        both    core_view_name, 1
        both    core_usb_in_holder, 0
