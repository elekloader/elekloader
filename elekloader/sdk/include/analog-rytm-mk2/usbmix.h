/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.35: the USB return's level in the main mix, held by a mod
 * (docs/ADAPTING.md, "USB return level (core-ar2 0.35, Analog Rytm MKII)";
 * mods/core-ar2/usbmix.c, usbmix.s). A mod that uses it asks for
 * "core": "0.35".
 *
 * Stock mixes the host's MAIN L/R (the first two channels of what arrives on
 * USB, in every USB mode) into the digital main with one fixed coefficient,
 * which no setting changes: in Overbridge mode USB TO MAIN does not act on
 * it. While a mod holds a factor, that coefficient times the factor is used
 * instead. Nothing is written; letting go is the restore. One mod holds it
 * at a time.
 *
 * The factor is 16.16: CORE_USB_MIX_UNITY is stock's level, CORE_USB_MIX_MAX
 * (x2, +6.02 dB) the most, CORE_USB_MIX_MIN (x1/16, -24.1 dB) the least.
 * The mix saturates (stock's EMAC mode), so a held factor above unity gives
 * a host's full-scale return less headroom than stock does.
 */
#ifndef ELEKLOADER_AR2_USBMIX_H
#define ELEKLOADER_AR2_USBMIX_H

#include <stdint.h>

#define CORE_USB_MIX_UNITY   0x10000
#define CORE_USB_MIX_MAX     0x20000
#define CORE_USB_MIX_MIN     0x01000
#define CORE_USB_MIX_RELEASE (-1)

/* Hold factor for who (any address of the mod's own, the same each call), or
 * with CORE_USB_MIX_RELEASE let who's hold go. UI task. 0 done; -1 refused:
 * another mod holds it, who is 0, the factor is out of range, or the stock
 * code the coefficient is read from is not OS 1.74's. */
int32_t core_usb_mix_gain(const void *who, int32_t factor);

/* The factor in force now: the held one, or CORE_USB_MIX_UNITY. */
int32_t core_usb_mix_factor(void);

/* Who holds it, 0 while nobody does. */
const void *core_usb_mix_holder(void);

#endif
