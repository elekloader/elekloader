| SPDX-License-Identifier: GPL-2.0-or-later
| Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
| Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
| core-ar2: a restart a mod can ask for, and the working project kept before it
| (Analog Rytm MKII, OS 1.74), core-a4mk2's restart.s with the Rytm's
| addresses. ColdFire V4; beside finish.s, whose FINISH_PANEL, FINISH_UART and
| FINISH_DRAIN it uses. The device's mod.json gives:
|
|   STORE_PTR    the +Drive slot store's singleton (0 until it is built)
|   STORE_MUTEX  the offset of its mutex, held across each whole store
|                operation (a project save or load, the slots); RMUTEX_LOCK
|                locks it (the RTOS's recursive mutex)
|   DRIVE_MUTEX  ekFS's mutex, held inside each +Drive file operation
|   CARD_MUTEX   the eMMC's mutex, held across each raw sector transfer
|   MUTEX_LOCK   locks either of those two (the RTOS's plain mutex)
|   KEEP_PACK    the full pack of the live project into the working image
|   KEEP_WRITE   the working image written to the eMMC's next working slot
|   RESET_DDR, RESET_CTRL  what stock's restart clears and writes last
|   USB_CMD, USB_INTR      the USB controller's command and interrupt-enable
|                registers, which stock's USB stop (0x4000406a) clears
|   TIMER_MODE, TIMER_EVENT, TIMER_REF  the DMA timer stock's timed wait
|                uses (the OS upgrade's 3 s pause): mode, event flags and
|                reference registers
|
| ---- core_restart: reboot, from a task ----------------------------------------
| void core_restart(void). Waits for the +Drive to be idle: takes the store's
| mutex, then ekFS's, then the eMMC's (stock takes each of the first two before
| the third), and never gives them back, so
| no save, load or transfer starts or is cut short. Then lets the interrupts
| send what the panel link and the UART still hold, and does what every stock
| restart does: interrupts masked, the drain, then leaves the USB bus, its
| PHY parked, for 100 ms (below, "USB at a restart"), the restart's last
| writes. The
| stock restart masks the interrupts first and then waits on counts only an
| interrupt moves, which can hang (README, "The OS upgrade's restart"); this
| does not.
|
| From a task, with interrupts on: it blocks on the mutexes. A mod that writes
| the +Drive under a lock of its own takes that lock before calling. A save
| stock has queued but not started is not waited for. From an interrupt or
| ev_crash use core_restart_now (no waiting).

        .section .run, "ax"
        .globl  core_restart
core_restart:
        move.w  %sr, %d1
        move.l  %d1, -(%sp)             | the caller's interrupt mask
        move.l  STORE_PTR, %d0
        beq.s   1f                      | no store yet: nothing of it runs
        addi.l  #STORE_MUTEX, %d0
        move.l  %d0, -(%sp)
        jsr     RMUTEX_LOCK             | no store operation runs past this
        addq.l  #4, %sp
1:      pea     DRIVE_MUTEX
        jsr     MUTEX_LOCK              | nor a file operation
        addq.l  #4, %sp
        pea     CARD_MUTEX
        jsr     MUTEX_LOCK              | nor a raw transfer; never unlocked
        addq.l  #4, %sp
2:      tst.l   FINISH_PANEL            | interrupts on: let them send it
        bgt.s   2b
        tst.l   FINISH_UART
        bgt.s   2b
        move.w  #0x2700, %sr
        tst.l   FINISH_PANEL            | queued since: send it and look again
        bgt.s   3f
        tst.l   FINISH_UART
        bgt.s   3f
        jsr     FINISH_DRAIN            | nothing pending: waits for the link only
        moveq   #-2, %d0
        and.l   %d0, USB_CMD            | the run bit off: off the bus
        clr.l   USB_INTR                | and no more of its interrupts
        jsr     core_usb_park           | the PHY parked, its record pushed (usbphy.c)
        lea     TIMER_MODE, %a0
        clr.w   (%a0)                   | the timer stopped and reset
        move.l  #100000, %d0
        move.l  %d0, TIMER_REF-TIMER_MODE(%a0) | 100 ms in 1 us ticks
        moveq   #3, %d0
        move.b  %d0, TIMER_EVENT-TIMER_MODE(%a0) | its flags cleared
        move.w  #0x840b, %d0            | 1 MHz from the bus clock (CLK 01), FRR, no interrupt
        move.w  %d0, (%a0)
        move.l  #0x01000000, %d1        | a cap, should the timer never run
5:      move.b  TIMER_EVENT-TIMER_MODE(%a0), %d0
        btst    #1, %d0                 | reference reached
        bne.s   6f
        subq.l  #1, %d1
        bne.s   5b
6:      bra.w   core_restart_now
3:      move.l  (%sp), %d1
        move.w  %d1, %sr                | interrupts back on: send it
        bra.s   2b

| ---- USB at a restart (0.25) ----------------------------------------------------
| Every stock 1.74 restart (the OS upgrade's commit, the factory console's
| reboot) writes the software reset with the USB controller running: run bit
| set, device attached, endpoints primed. Nothing calls the USB stop
| (0x4000406a, run bit and interrupt enables cleared at a USB CONFIG change)
| first, and the boot copier does not touch USB, so the host sees an attached
| unit that answers nothing until the new OS's USB start, about 3 s later;
| a Raspberry Pi 4's hub has wedged at that moment.
| core_restart clears USB_CMD's run bit and USB_INTR as that stop does,
| without its class callbacks, after its drain with interrupts masked, then
| parks the PHY (usbphy.c's core_usb_park: the controller halted and its
| endpoints flushed, the external ULPI PHY woken if it is out of sync, its
| Function Control written 0x49, non-driving with the pull-up off, and its
| Interface Control cleared, each read back; every wait capped, and a step
| that runs out leaves the rest as before), then counts 100 ms on the DMA timer stock's timed wait uses (polled, no
| interrupt; a loop cap ends the wait should the timer never run) for the
| hub to see the unit go, and resets. Done earlier, with interrupts on, a
| USB-MIDI sender could spin on a ring USB no longer drains (usbring.c) and
| starve the restarting task. The audio stops for those 100 ms. Analog Four
| MKII's core_restart does the same. core_restart_now and the OS upgrade's own
| restart are unchanged.

| ---- core_keep_push: kept bytes pushed from the data cache ---------------------
| void core_keep_push(const volatile void *p, uint32_t len). DDR is data-cached
| (1.74's CACR 0xA50CE100, set at 0x400008e4, with its ACR0) and the software
| reset invalidates the cache without pushing it, so a dirty line of what
| core_restart's last steps write for the next boot never reaches DDR. This
| pushes the data cache's lines over p..p+len to DDR: each line's set, all 4
| ways (CPUSHL takes a set and way, not an address; 512 sets as
| drive-loader-ar2's flush.s counts them, the MCF5441x's 8 KB aliasing the
| extra ones). The lines are
| invalidated too (CACR DPI 0), so a read after it comes from DDR. Any context.
        .globl  core_keep_push
core_keep_push:
        lea     -8(%sp), %sp
        movem.l %d2-%d3, (%sp)
        move.w  %sr, %d2
        move.w  #0x2700, %sr            | no line refilled between the ways
        move.l  12(%sp), %d1
        move.l  %d1, %d0
        add.l   16(%sp), %d0            | the end
        and.l   #-16, %d1               | the first line
1:      cmp.l   %d0, %d1
        bcc.s   2f
        move.l  %d1, %d3
        and.l   #0x1FF0, %d3            | its set, way 0
        move.l  %d3, %a0
        cpushl  %dc, (%a0)
        addq.l  #1, %a0
        cpushl  %dc, (%a0)
        addq.l  #1, %a0
        cpushl  %dc, (%a0)
        addq.l  #1, %a0
        cpushl  %dc, (%a0)
        add.l   #16, %d1
        bra.s   1b
2:      nop                             | the pushes done before what follows
        move.w  %d2, %sr
        movem.l (%sp), %d2-%d3
        lea     8(%sp), %sp
        rts

| ---- core_project_keep: the working project kept, from a task ------------------
| void core_project_keep(void). The Rytm keeps its working project as an image
| in RAM (0x405c8f20, README "The project save") that the power-fail handler
| writes to one of two eMMC working slots and the boot reads back. Stock keeps
| the image current with its write-through saves, and a change none of them
| makes (a mod's own field) never reaches it. This packs the whole image from
| the live project (KEEP_PACK, the boot's full pack) and writes it to the next
| slot at once (KEEP_WRITE, what stock's OS upgrade does before its reboot), so
| a restart after it boots on the project as it is now. KEEP_WRITE works once a
| boot and disarms the power-fail write: only a restart may follow. It takes
| the eMMC's mutex for each transfer: call it before core_restart, never with
| the +Drive held. The pack serializes the whole project, a pause. Returns.
        .globl  core_project_keep
core_project_keep:
        jsr     KEEP_PACK
        jsr     KEEP_WRITE
        rts

| ---- core_restart_now: reboot at once -----------------------------------------
| void core_restart_now(void), never returns: the stock restart's last steps
| without its drain, for an interrupt or an ev_crash handler.
        .globl  core_restart_now
core_restart_now:
        move.w  #0x2700, %sr
        clr.l   RESET_DDR
        .rept   27
        nop
        .endr
        moveq   #-128, %d0
        move.b  %d0, RESET_CTRL
4:      bra.s   4b
