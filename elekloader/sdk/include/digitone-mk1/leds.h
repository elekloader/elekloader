/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std1 on the Digitone mk1 (core-dn1 5.6, OS 1.43 and 1.44): the LEDs. ev_key_leds(mgr) runs each UI
 * frame after the frame cleared the LEDs and before the stock views set theirs; the first setter of an LED
 * wins, so one a handler sets stays over the view's. core_led_set(mgr, led, colour) sets one through the
 * LedManager's own setter (0x40016e62 in both versions): LED_OFF claims it dark, any other colour lights it.
 *
 * Ids are the LedManager's (the panel MCU's id + 1), colours its palette's indices, both as the emulator's
 * traces showed them. The Digitone Keys' extra LEDs are not named. */
#ifndef ELEKLOADER_DN1_LEDS_H
#define ELEKLOADER_DN1_LEDS_H

#define LED_FIRST 1u
#define LED_LAST 70u
#define LED_STEP(n) (1u + (n))          /* the 16 trig keys, n = 0..15 */
#define LED_BANK 17u
#define LED_PTN 18u
#define LED_KEYBOARD 19u
#define LED_TRIG 20u                    /* the page keys TRIG..LFO: 20-25 */
#define LED_LFO 25u
#define LED_PAGE 26u
#define LED_STOP 27u
#define LED_TEMPO 28u
#define LED_YES 29u
#define LED_NO 30u
#define LED_UP 31u
#define LED_LEFT 32u
#define LED_DOWN 33u
#define LED_RIGHT 34u
#define LED_FUNC 35u
#define LED_SONG 36u
#define LED_GLOBAL 37u
#define LED_VOICE 38u
#define LED_RECORD 39u
#define LED_PLAY 40u
#define LED_MIDI 41u
#define LED_PATTERN_PAGE(p) (46u - (p)) /* the four pattern-page LEDs, p = 0..3 */
#define LED_TRACK(n) (47u + (n))        /* T1-T4, n = 0..3 */

/* colours: the palette's indices */
#define LED_OFF 2u
#define LED_RED 3u
#define LED_RED_DIM 4u
#define LED_GREEN 9u
#define LED_GREEN_DIM 11u
#define LED_CYAN 18u
#define LED_WHITE 20u
#define LED_YELLOW 23u
#define LED_MAGENTA 26u

void core_led_set(void *mgr, unsigned led, unsigned colour);

#endif
