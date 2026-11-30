/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Octatrack (core-ot 0.43): the LEDs. The panel's LEDs are on/off bits of the LED map
 * (OT_LED_MAP, 17 bytes, id = byte * 8 + bit; octatrack/core.h); the trig and track LEDs are
 * two-colour pairs, id and id + 1. The map goes to the panel from the UI task, the key-repeat task
 * and the redraws, so core runs std1's ev_key_leds(mgr) in the UI task, once a tick after every
 * ev_tick handler, into an overlay of its own (mgr): core_led_set(mgr, led, colour) claims one LED,
 * lit when colour is not LED_OFF, dark when it is. core-ot's ev_leds puts the claimed LEDs over the
 * map at every flush until the next tick, so an LED a handler sets stays over stock's; one no
 * handler sets in a tick goes back to stock. led 0 .. LED_COUNT - 1; an LED has no colour but on. */
#ifndef ELEKLOADER_OT_LEDS_H
#define ELEKLOADER_OT_LEDS_H

#define LED_COUNT 136                   /* the map's 17 bytes of bits */
#define LED_OFF 0u
#define LED_ON 1u
void core_led_set(void *mgr, unsigned led, unsigned colour);

#endif
