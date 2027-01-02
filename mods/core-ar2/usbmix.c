/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.35: the USB return's level in the main mix, held by a mod: the
 * calls (analog-rytm-mk2/usbmix.h; docs/ADAPTING.md, "USB return level
 * (core-ar2 0.35, Analog Rytm MKII)"). The site is usbmix.s's.
 *
 * The held coefficient is stock's, read at the call from the immediate of
 * the `move.l #imm,%d6` that loads it (left in place: the site is the two
 * instructions after it), times the factor. So no stock value is written
 * into the mod, and a hold is refused if that instruction is not there.
 */

#include <stdint.h>
#include "analog-rytm-mk2/usbmix.h"
#include "../core/pointers.h"

#ifndef USB_MIX_INSN                   /* the host test gives its own */
#define USB_MIX_INSN ((const volatile uint16_t *)0x4010edae)   /* move.l #imm,%d6 */
#endif

extern volatile int32_t usb_mix_held;  /* hot.s: the held coefficient, 0 while nobody holds */
static const void *holder;
static int32_t held_factor;

/* |c| * factor / 65536, rounded, or 0 when it does not fit in 31 bits. Only
   32-bit multiplies: the core links no 64-bit helpers. */
static uint32_t scale(uint32_t u, uint32_t f)
{
    uint32_t uh = u >> 16, ul = u & 0xffff, fh = f >> 16, fl = f & 0xffff, r, t;
    if (fh && u > 0x7fffffffu / fh)
        return 0;
    r = u * fh;
    t = uh * fl;                       /* < 2^32 */
    if (t > 0x7fffffffu - r)
        return 0;
    r += t;
    t = (ul * fl + 0x8000u) >> 16;     /* ul * fl < 2^32 - 2^17 */
    if (t > 0x7fffffffu - r)
        return 0;
    return r + t;
}

int32_t core_usb_mix_gain(const void *who, int32_t factor)
{
    const volatile uint16_t *insn = USB_MIX_INSN;
    int32_t c;
    uint32_t u, r;
    if (!who || (holder && holder != who)) return -1;
    if (factor == CORE_USB_MIX_RELEASE) {
        usb_mix_held = 0;              /* stock's coefficient first, then the holder */
        holder = 0;
        return 0;
    }
    if (factor < CORE_USB_MIX_MIN || factor > CORE_USB_MIX_MAX) return -1;
    if (insn[0] != 0x2c3c) return -1;  /* move.l #imm,%d6 */
    c = (int32_t)(((uint32_t)insn[1] << 16) | insn[2]);
    u = c < 0 ? 0u - (uint32_t)c : (uint32_t)c;
    r = scale(u, (uint32_t)factor);
    if (!r) return -1;
    holder = who;
    held_factor = factor;
    /* One long, read once a block by the site: the old coefficient or the new one,
       never stock's in between. */
    usb_mix_held = c < 0 ? -(int32_t)r : (int32_t)r;
    return 0;
}

int32_t core_usb_mix_factor(void)
{
    return usb_mix_held ? held_factor : CORE_USB_MIX_UNITY;
}

const void *core_usb_mix_holder(void) PTR_IN_BOTH(core_usb_mix_holder);
const void *core_usb_mix_holder(void)
{
    return holder;
}
