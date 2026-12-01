| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ms 0.4 (Model:Samples 1.13): core_tasks, as core-mc's (mods/core-mc/tasks.s)
| with the Samples' tasks: thirteen calls of the task create (0x400019ec),
| twelve seen in a boot in digiemu and the MIDI async task's (0x40080f88) from
| its code. The init task is row 1 (entry 0x400054a2).
        .section .run, "ax"
        .balign 4
        .globl  core_tasks
core_tasks:
        .long   13, 1, 72
        .long   0x404af924, 0x404af978, 0x4000   | main (0x40005410), prio 0
        .long   0x404b3978, 0x404b39cc, 0x4000   | init (0x400054a2), prio 1
        .long   0x404f653c, 0x404f253c, 0x4000   | 0x4004569c, prio 2
        .long   0x404ad95c, 0x404ad9b0, 0x1000   | deferred (0x400015c4), prio 9
        .long   0x404aebe8, 0x404aec3c, 0x0800   | timers (0x400020e6), prio 10
        .long   0x40967ed0, 0x40963ed0, 0x4000   | 0x40052a44, prio 7
        .long   0x40d9c25c, 0x40d9b25c, 0x1000   | 0x40089242, prio 8
        .long   0x40c74dac, 0x40c70dac, 0x4000   | 0x40077496, prio 2
        .long   0x40d86b58, 0x40d86bac, 0x8000   | MIDI (0x4007f6d4), prio 7
        .long   0x4211152c, 0x40dbb05c, 0x4000   | samples (0x400a102c), prio 5
        .long   0x404b80f4, 0x404b8968, 0x28000  | UI (0x4000855a), prio 6
        .long   0x4096a614, 0x4096c274, 0x4000   | 0x40067cbc, prio 2
        .long   0x40d8f814, 0x40d8f868, 0x8000   | MIDI async (0x400810ce), prio 3
