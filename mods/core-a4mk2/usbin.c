/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.16: the USB input's gain, held by a mod: the calls
 * (analog-four-mk2/usbin.h; README, "USB input gain (0.16)"). The site is
 * usbin.s's.
 *
 * A hold is one of stock's four steps times a fine factor (16.16, unity
 * 0x10000, at most 0x20000, +6.02 dB). The held coefficient is stock's
 * entry for the step, read from stock's table at the time of the call and
 * scaled here, so no stock value is written into the mod.
 */

#include <stdint.h>
#include "analog-four-mk2/usbin.h"

#ifndef USB_IN_TABLE                   /* the host test gives its own */
#define USB_IN_TABLE ((const volatile int32_t *)0x401b3f28)   /* stock's coefficients, by step */
#define USB_TO_MAIN (*(const volatile int32_t *)0x800051b4)   /* the setting's step, a long */
#endif

volatile uint32_t core_usb_in_on;      /* not 0 while a mod holds: usbin.s reads it */
volatile int32_t core_usb_in_tab[4];   /* the held coefficient, four times */
static const void *holder;
static int32_t held_step;
static uint32_t held_fine;

/* c * fine / 0x10000, rounded toward 0; 0 when it would not fit a long (then
 * refused). No 64-bit multiply: a mod has no C library. */
static int32_t scale(int32_t c, uint32_t fine)
{
    uint32_t a = c < 0 ? 0u - (uint32_t)c : (uint32_t)c;
    uint32_t fh = fine >> 16, fl = fine & 0xffffu;
    uint32_t r = 0, part;
    if (fh) {
        if (a > 0x7fffffffu / fh) return 0;
        r = a * fh;
    }
    part = (a >> 16) * fl + (((a & 0xffffu) * fl) >> 16);
    if (part > 0x7fffffffu - r) return 0;
    r += part;
    return c < 0 ? -(int32_t)r : (int32_t)r;
}

int32_t core_usb_in_fine(const void *who, int32_t step, uint32_t fine)
{
    int32_t c;
    if (!who || (holder && holder != who)) return -1;
    if (step == CORE_USB_IN_RELEASE) {
        core_usb_in_on = 0;            /* stock's table first, then the holder */
        holder = 0;
        return 0;
    }
    if (step < CORE_USB_IN_CUT18 || step > CORE_USB_IN_NONE) return -1;
    if (fine == 0 || fine > CORE_USB_IN_FINE_MAX) return -1;
    c = scale(USB_IN_TABLE[step], fine);
    if (!c) return -1;
    /* The interrupt reads one entry a block, a whole long: while a hold changes it sees
       the old coefficient or the new one, never stock's in between (no dip, no click). */
    core_usb_in_tab[0] = c;
    core_usb_in_tab[1] = c;
    core_usb_in_tab[2] = c;
    core_usb_in_tab[3] = c;
    holder = who;
    held_step = step;
    held_fine = fine;
    core_usb_in_on = 1;                /* after the table: the first held block reads it whole */
    return 0;
}

int32_t core_usb_in_gain(const void *who, int32_t step)
{
    return core_usb_in_fine(who, step, CORE_USB_IN_UNITY);
}

int32_t core_usb_in_step(void)
{
    return core_usb_in_on ? held_step : USB_TO_MAIN;
}

uint32_t core_usb_in_fine_now(void)
{
    return core_usb_in_on ? held_fine : CORE_USB_IN_UNITY;
}

const void *core_usb_in_holder(void)
{
    return holder;
}
