/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Model:Cycles and the Model:Samples (core-mc and core-ms 0.5): the LEDs. ev_key_leds
 * (mgr, container) is core's: each LED frame, after the frame's LEDs are cleared and before the views
 * set theirs, and the first setter of an LED wins, so an LED a handler sets stays over the view's.
 * core_led_set(mgr, led, colour) sets one through the stock's own setter (fw_led_set(fw_leds(),
 * led, state, 0), core.h): colour nonzero lights it (state 2), 0 keeps it dark (state 1, claimed);
 * the Models' LEDs have one colour each. led LED_FIRST .. LED_FIRST + LED_COUNT - 1 (another number
 * is ignored). The ids are the firmware's, the same on both Models (the id-to-bit tables 0x4010abf8
 * and 0x40105f28 are identical): the 16 trig keys are 1..16, the six TRACK LEDs 48..53 and the
 * pattern page LEDs 32..35 (notes/manual-catalog/events/static-mc-ms-leds.md); the rest are to be
 * measured. */
#ifndef ELEKLOADER_MODELS_LEDS_H
#define ELEKLOADER_MODELS_LEDS_H

#define LED_FIRST 1
#define LED_COUNT 53
#define LED_STEP(n) (1 + (n))           /* the trig keys' LEDs, n = 0..15 */
#define LED_TRACK(t) (48 + (t))         /* the six tracks', t = 0..5 */
#define LED_OFF 0u
void core_led_set(void *mgr, unsigned led, unsigned colour);

#endif
