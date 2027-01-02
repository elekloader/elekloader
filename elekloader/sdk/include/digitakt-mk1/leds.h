/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitakt mk1 (core 5.1): the LEDs. ev_key_leds(mgr) is core 5.0's: each LED frame,
 * after the frame's LEDs are cleared and before the views set theirs, and the first setter of an
 * LED wins, so an LED a handler sets stays over the view's. mgr is the main view stack's container,
 * which core_led_set does not need. core_led_set(mgr, led, colour) sets one through the stock's own
 * setter, fw_led_set(fw_leds(), led, 2, colour) (core3.h), as the stock views set a lit LED; led
 * 0 .. LED_COUNT - 1 (the setter skips a number that is no LED), colour the panel's palette index.
 * Which number is which LED, and what each colour shows, are to be measured on a unit. */
#ifndef ELEKLOADER_DT1_LEDS_H
#define ELEKLOADER_DT1_LEDS_H

#define LED_COUNT 45
#define LED_OFF 0u
void core_led_set(void *mgr, unsigned led, unsigned colour);

#endif
