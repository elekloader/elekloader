/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2: the USB device leaves the bus before core_restart's reset
 * (README, "Restarts").
 *
 * Without it, the reset controller's software reset stops the USB
 * controller with the device still on the bus: a host's hub has been seen
 * to keep the device attached and silent for the 3 to 4 s until the new boot
 * starts USB again (transaction errors on every endpoint, no disconnect),
 * which a host or hub can mishandle.
 *
 * core_usb_detach takes the device off the bus first, as unplugging the
 * cable would look to the host: the controller's interrupts off (USBINTR),
 * then USBCMD's Run/Stop bit cleared, which in device mode stops the
 * controller and makes it drop the D+ pull-up through the PHY (a detach).
 * Nothing else of the USB stack is told. It then waits USB_DETACH_MS before
 * returning to the reset.
 *
 * Why USB_DETACH_MS is 100 ms: a hub detects a high-speed device's
 * disconnect at the end of a start-of-frame packet, so within one 125 us
 * microframe, and a full- or low-speed one within microseconds of the
 * pull-up going (USB 2.0, 7.1.7.3). 100 ms is 800 microframes: the hub has
 * settled on the disconnect long before the reset, whatever the PHY does
 * while the chip resets. Telling the host's software is the hub's job after
 * that (its next status-change report), and the new boot attaches again
 * about 3 s later, which is the host's time to tear the old device down. The
 * wait runs with interrupts masked, so nothing can start USB again in the
 * gap; it is kept short because the audio interrupt is held for it too, at a
 * moment the unit is about to reset anyway. Masked, not a timed wait in the
 * task: the USB-MIDI sender still sees a configured port, and its waits for
 * room in the ring (usbring.c) have no way out once the controller no longer
 * drains it, so a sending task of higher priority would keep the caller from
 * ever resuming.
 *
 * The timing is DMA timer 0's free-running count (the bus clock, as
 * usbring.c uses it), each loop also capped by its own iteration count, so a
 * timer that does not move cannot keep the unit from resetting.
 *
 * Called by core_restart with interrupts masked, once nothing is pending on
 * the panel link or the UART. Uses d0, d1, a0, a1 only. Returns.
 */

#include <stdint.h>

#define USBCMD (*(volatile uint32_t *)0xfc0b0140)       /* bit 0: Run/Stop */
#define USBINTR (*(volatile uint32_t *)0xfc0b0148)
#define DTCN0 (*(volatile uint32_t *)0xfc07000c)        /* DMA timer 0, the bus clock */

#define BUS_TICKS_PER_MS 132000u                        /* 132 MHz */
#define USB_DETACH_MS 100u                              /* see above */
#define USB_DETACH_TICKS (USB_DETACH_MS * BUS_TICKS_PER_MS)

static void wait_ticks(uint32_t ticks)
{
    uint32_t t0 = DTCN0, n;
    for (n = 0; n < ticks; n++)
        if (DTCN0 - t0 >= ticks)
            break;
}

void core_usb_detach(void)
{
    if (!(USBCMD & 1))
        return;                 /* not running: the device is not on the bus */
    USBINTR = 0;
    USBCMD &= ~1u;              /* Run/Stop off: the pull-up goes, the host sees a detach */
    wait_ticks(USB_DETACH_TICKS);
}
