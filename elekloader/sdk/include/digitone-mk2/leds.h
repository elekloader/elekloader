/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone II (core-dn2 0.6, OS 1.12): the LEDs. ev_key_leds(mgr) is core's: each LED frame,
 * after the LEDs are cleared and before the views set theirs; the first setter of an LED wins, so
 * an LED a handler sets stays over the views'. core_led_set(mgr, led, colour) sets one through the
 * stock setter (mgr, led, state, colour): colour LED_OFF claims it unlit (state 1), any other lights
 * it (state 2) in that colour, a palette index. The ids are the firmware's logical LEDs, named by
 * its own table (0x401f393c): 1 TRACK .. 25 the page keys, 26..41 the trig keys, 42..49 the pattern page
 * LEDs, 50..53 ARP, PLUS, STACK, MINUS; another id is ignored. */
#ifndef ELEKLOADER_DN2_LEDS_H
#define ELEKLOADER_DN2_LEDS_H

#define LED_FIRST 1
#define LED_LAST 53
#define LED_STEP(n) (26 + (n))          /* the trig keys', n = 0..15 */
#define LED_PAGE(n) (42 + (n))          /* the pattern pages', n = 0..7 */
#define LED_OFF 0u
void core_led_set(void *mgr, unsigned led, unsigned colour);

#endif
