| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-mc 0.4 and core-ms 0.4 (Model:Cycles and Model:Samples 1.13): the
| system's moments, for a mod that links more mods on the unit (TELOS). The
| Digitakt mk1 core 4.5's system.s with the Models' addresses; both Models
| build this file, each with its own (mod.json):
|
|   FS_MOUNTED    the +Drive file system's mounted flag
|   BOOTFLAGS     the boot's flags word, which the init task reads at the join
|   CRASH_SET     sets the default exception handler's RAM hook
|   SOFT_RESET    the reset controller's soft reset (no drain: the Models
|                 have no panel MCU link to drain)
|   SYSEX_IN      the system switch's SysEx case (the MIDI task)
|   PROJ_SAVE     the whole save: (project, slot or -1, progress) -> ok
|   PROJ_LOAD     the whole load: (project, slot, progress) -> ok
|   FW_PROJECT_SLOT   the project's slot (-1: unsaved), a byte read into d0
|
| Model:Cycles' addresses in the comments; Model:Samples' are its twins.

| ---- ev_fs_ready: the +Drive's file system is mounted ----------------------
| At 0x400056da the init task's paths join after the card bring-up: ekFS
| mounted (0x4007d91c), formatted on a format boot (0x4007d8fc), or neither
| when the card failed (0x4007d906). Next comes the boot's own project, from
| MRAM (0x4004485c), then the tasks and the views. Handlers: f(int mounted):
| nonzero when ekFS is up, so fw_fs_* work. The site was `move.l
| BOOTFLAGS,%d0`; core_fs_ready ends with it (the next instruction copies d0).
        .section .run, "ax"
        .globl  core_fs_ready
core_fs_ready:
        tst.l   ev_fs_ready
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d1/%a0-%a2/%d2, (%sp)
        lea     ev_fs_ready, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        movea.l %d1, %a0
        move.l  FS_MOUNTED, -(%sp)
        jsr     (%a0)
        addq.l  #4, %sp
        bra.s   1b
2:      movem.l (%sp), %d1/%a0-%a2/%d2
        lea     20(%sp), %sp
9:      move.l  BOOTFLAGS, %d0
        rts

| ---- project saves and loads ---------------------------------------------
| ev_project_saved: f(void *project, int slot, int ok). The save job
| (0x400386fc, SAVE / SAVE AS / overwrite) and the load job's empty-slot
| branch (a new project made and saved there) call PROJ_SAVE, which writes the
| slot and then the hidden Temp Area (slot 96). Core calls it, then each
| handler with the slot the project now has and ok nonzero when written.
| The job task.
        .globl  core_project_save
core_project_save:
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        jsr     PROJ_SAVE
        lea     12(%sp), %sp
        tst.l   ev_project_saved
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_project_saved, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        move.l  %d1, -(%sp)             | the handler
        moveq   #0, %d1
        move.b  4+3(%sp), %d1           | ok: the saved d0's low byte
        move.l  %d1, -(%sp)
        jsr     FW_PROJECT_SLOT             | d0 only
        extb.l  %d0
        move.l  %d0, -(%sp)             | slot
        move.l  12+24(%sp), -(%sp)      | project
        movea.l 12(%sp), %a0
        jsr     (%a0)
        lea     16(%sp), %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts

| ev_project_loaded: f(int slot, int err). The load job (0x400387a6, LOAD
| PROJECT) called PROJ_LOAD: err 0 when it loaded ("Load OK"), and slot is
| the project's slot. The job task, before the completion's popup; on the
| Model:Samples the samples reload after it. The boot's own project (from
| MRAM) does not call it.
        .globl  core_project_load
core_project_load:
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        move.l  12(%sp), -(%sp)
        jsr     PROJ_LOAD
        lea     12(%sp), %sp
        tst.l   ev_project_loaded
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_project_loaded, %a2
1:      move.l  (%a2)+, %d1
        beq.s   2f
        move.l  %d1, -(%sp)             | the handler
        moveq   #0, %d1
        tst.b   4+3(%sp)
        seq     %d1                     | err: nonzero when the load failed
        extb.l  %d1
        move.l  %d1, -(%sp)
        jsr     FW_PROJECT_SLOT
        extb.l  %d0
        move.l  %d0, -(%sp)             | slot
        movea.l 8(%sp), %a0
        jsr     (%a0)
        lea     12(%sp), %sp
        bra.s   1b
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      rts

| ---- ev_crash: an exception the firmware does not handle --------------------
| Every vector's default handler (0x40001976) masks the interrupts and calls
| a hook in RAM with the exception frame; if the hook returns, it returns
| from the exception. At boot the OS installs its crash printer (0x40078ce2)
| with a tail jump to CRASH_SET (0x40078e84, the printer at 4(sp)): core
| jumps to core_crash_install there instead, keeps the printer, and installs
| core_crash. core_crash calls each handler of ev_crash, f(void *frame), then
| the printer. Interrupts are masked: no blocking, no heap. A handler that
| wants the unit back calls core_restart_now.
        .globl  core_crash_install
core_crash_install:
        move.l  4(%sp), %d0
        move.l  %d0, core_crash_stock   | the stock printer
        pea     core_crash
        jsr     CRASH_SET
        addq.l  #4, %sp
        rts

        .globl  core_crash
core_crash:
        move.l  %a2, -(%sp)
        lea     ev_crash, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        move.l  8(%sp), -(%sp)          | the frame
        jsr     (%a0)
        addq.l  #4, %sp
        bra.s   1b
2:      movea.l (%sp)+, %a2
        movea.l core_crash_stock, %a0
        jmp     (%a0)                   | the printer, with the frame at 4(sp)

| ---- core_restart: reboot ---------------------------------------------------
| void core_restart(void), void core_restart_now(void): the firmware's soft
| reset (SOFT_RESET, 0x40004d10: interrupts off, the boot stack's word
| cleared, the reset controller's soft reset). Both the same on the Models.
        .globl  core_restart, core_restart_now
core_restart:
core_restart_now:
        jmp     SOFT_RESET

| ---- ev_sysex: each whole SysEx message -------------------------------------
| ev_sysex: f(const uint8_t *msg, int len, int source), may take. Each whole
| SysEx message, F0 to F7, at the system switch's SysEx case (SYSEX_IN,
| 0x400812f6), the Digitakt mk1's routine. A handler that returns nonzero
| takes it: the stock does not see it. The MIDI task. Reply with
| fw_sysex_send.
        .globl  core_sysex
core_sysex:
        tst.l   ev_sysex
        beq.s   9f
        lea     -20(%sp), %sp
        movem.l %d0-%d1/%a0-%a2, (%sp)
        lea     ev_sysex, %a2
1:      move.l  (%a2)+, %d0
        beq.s   2f
        movea.l %d0, %a0
        .rept   3
        move.l  (20+12)(%sp), -(%sp)    | source, len, msg
        .endr
        jsr     (%a0)
        lea     12(%sp), %sp
        tst.l   %d0
        beq.s   1b
        movem.l (%sp), %d0-%d1/%a0-%a2  | taken: the routine returns at once
        lea     20(%sp), %sp
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a2
        lea     20(%sp), %sp
9:      lea     -16(%sp), %sp           | the two instructions this replaced
        movem.l %d2-%d3/%a2-%a3, (%sp)
        jmp     SYSEX_IN + 8

        .section .bss
        .align  4
core_crash_stock:
        .space  4
