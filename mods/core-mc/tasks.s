| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-mc 0.4 (Model:Cycles 1.13): core_tasks, the OS's static tasks, for a
| loader that must know no task is stopped where it writes (TELOS): {count,
| the init task's row, the TCB's saved-SP offset}, then per task {TCB, the
| stack's low end, its size}, as each call of the task create (0x400019ec,
| the Digitakt mk1's routine: the saved SP at TCB+72) pushes them. Read from
| the twelve calls (eleven seen in a boot in digiemu; the MIDI async task's,
| 0x40081f3c, from its code). The init task (row 1, entry 0x400054a2) runs
| ev_fs_ready; a task not created yet has a saved SP outside its stack.
        .section .run, "ax"
        .balign 4
        .globl  core_tasks
core_tasks:
        .long   12, 1, 72
        .long   0x404a0ab0, 0x404a0b04, 0x4000   | main (0x40005410), prio 0
        .long   0x404a4b04, 0x404a4b58, 0x4000   | init (0x400054a2), prio 1
        .long   0x404e9a80, 0x404e5a80, 0x4000   | 0x40044188, prio 2
        .long   0x4049eae8, 0x4049eb3c, 0x1000   | deferred (0x400015c4), prio 9
        .long   0x4049fd74, 0x4049fdc8, 0x0800   | timers (0x400020e6), prio 10
        .long   0x40a785c0, 0x40a745c0, 0x4000   | 0x40053a6c, prio 7
        .long   0x40fccb10, 0x40fcbb10, 0x1000   | 0x4008a0ba, prio 8
        .long   0x40ea5660, 0x40ea1660, 0x4000   | 0x40078436, prio 2
        .long   0x40fb740c, 0x40fb7460, 0x8000   | MIDI (0x40080674), prio 7
        .long   0x404a9100, 0x404a9974, 0x28000  | UI (0x40007d46), prio 6
        .long   0x40a7aec8, 0x40a7cb28, 0x4000   | 0x40068c78, prio 2
        .long   0x40fc00c8, 0x40fc011c, 0x8000   | MIDI async (0x40082082), prio 3
