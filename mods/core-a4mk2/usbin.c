/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.16: the USB input's gain, held by a mod: the calls
 * (analog-four-mk2/usbin.h; docs/ADAPTING.md, "USB input gain (core-a4mk2
 * 0.16, Analog Four MKII)"). The site is usbin.s's.
 *
 * A hold is one of stock's four steps. The held coefficient is stock's
 * entry for the step, read from stock's table at the time of the call into
 * core's own table, so no stock value is written into the mod.
 */

#include <stdint.h>
#include "analog-four-mk2/usbin.h"
#include "../core/pointers.h"

#ifndef USB_IN_TABLE                   /* the host test gives its own */
#define USB_IN_TABLE ((const volatile int32_t *)0x401b3f28)   /* stock's coefficients, by step */
#define USB_TO_MAIN (*(const volatile int32_t *)0x800051b4)   /* the setting's step, a long */
#endif

volatile uint32_t core_usb_in_on;      /* not 0 while a mod holds: usbin.s reads it */
volatile int32_t core_usb_in_tab[4];   /* the held coefficient, four times */
static const void *holder;
static int32_t held_step;

int32_t core_usb_in_gain(const void *who, int32_t step)
{
    int32_t c;
    if (!who || (holder && holder != who)) return -1;
    if (step == CORE_USB_IN_RELEASE) {
        core_usb_in_on = 0;            /* stock's table first, then the holder */
        holder = 0;
        return 0;
    }
    if (step < CORE_USB_IN_CUT18 || step > CORE_USB_IN_NONE) return -1;
    c = USB_IN_TABLE[step];
    /* The interrupt reads one entry a block, a whole long: while a hold changes it sees
       the old coefficient or the new one, never stock's in between (no dip, no click). */
    core_usb_in_tab[0] = c;
    core_usb_in_tab[1] = c;
    core_usb_in_tab[2] = c;
    core_usb_in_tab[3] = c;
    holder = who;
    held_step = step;
    core_usb_in_on = 1;                /* after the table: the first held block reads it whole */
    return 0;
}

int32_t core_usb_in_step(void)
{
    return core_usb_in_on ? held_step : USB_TO_MAIN;
}

const void *core_usb_in_holder(void) PTR_IN_BOTH(core_usb_in_holder);
const void *core_usb_in_holder(void)
{
    return holder;
}
