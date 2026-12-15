/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.16: the USB input's gain, held by a mod (mods/core-a4mk2/README.md,
 * "USB input gain (0.16)"; usbin.s, usbin.c). A mod that uses it asks for
 * "core": "0.16".
 *
 * Stock multiplies the USB input by the coefficient AUDIO ROUTING's USB TO
 * MAIN [dB] picks (0, +6, +12, +18) and adds it to the outputs, after the
 * point the Overbridge MAIN stream is taken, with a 24-bit clamp after the
 * sum. While a mod holds a gain, that gain is used instead; the setting is
 * not written, and is used again when the mod lets go. One mod holds it at
 * a time. It applies to whatever arrives on the USB input (a DAW's audio
 * too).
 *
 * The calls and steps are core-ar2's (analog-rytm-mk2/usbin.h), plus a fine
 * factor: the A4's gain is a multiplier, so a step can be scaled. The steps
 * name the setting's values from the top: CORE_USB_IN_NONE is +18.
 */
#ifndef ELEKLOADER_A4MK2_USBIN_H
#define ELEKLOADER_A4MK2_USBIN_H

#include <stdint.h>

/* the steps, 6 dB apart: the setting's 0, +6, +12, +18 */
#define CORE_USB_IN_CUT18   0   /* USB TO MAIN 0 */
#define CORE_USB_IN_CUT12   1   /* +6 */
#define CORE_USB_IN_CUT6    2   /* +12 */
#define CORE_USB_IN_NONE    3   /* +18, stock's loudest */
#define CORE_USB_IN_RELEASE (-1)

/* the fine factor, 16.16: unity, and the most, x2 (+6.02 dB) */
#define CORE_USB_IN_UNITY    0x10000u
#define CORE_USB_IN_FINE_MAX 0x20000u
/* fine = 65536 * 10^(dB / 20), rounded: +1.73 dB is 79980 */

/* Hold step for who (any address of the mod's own, the same each call),
 * or with CORE_USB_IN_RELEASE let who's hold go. UI task. 0 done; -1
 * refused: another mod holds it, who is 0, or step is not a step. */
int32_t core_usb_in_gain(const void *who, int32_t step);

/* As core_usb_in_gain, with stock's coefficient for step times fine /
 * 0x10000 (1 .. CORE_USB_IN_FINE_MAX); -1 also for a fine out of range.
 * Calling it again while holding changes the gain from one block to the
 * next, never through the setting's. Above stock's loudest the 24-bit clamp
 * after the sum is reached sooner: about 3 dB of a full-scale USB input fits
 * over CORE_USB_IN_NONE. */
int32_t core_usb_in_fine(const void *who, int32_t step, uint32_t fine);

/* The step in force now, held or the setting's (0..3), and the fine factor
 * (CORE_USB_IN_UNITY while nobody holds). */
int32_t core_usb_in_step(void);
uint32_t core_usb_in_fine_now(void);

/* Who holds it, 0 while nobody does. */
const void *core_usb_in_holder(void);

#endif
