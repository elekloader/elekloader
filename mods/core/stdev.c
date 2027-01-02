/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core 5.1 (Digitakt mk1): the C side of stdev.s, the sites 5.1 adds for the standard events
 * (README, "Standard events (5.1)"):
 *
 *   ev_param_set   std_param_set, from stdev.s's core_param_done: (track, id, value) once a
 *                  parameter page's knob has edited the sound
 *   ev_voice_free  from stdev.s's core_voice_stops and core_voice_stop_all, and core's handler on
 *                  ev_voice_on: each voice whose note ends, once a note
 *
 * In .sdata.* sections (the SDK's link script places them last) and last in sources, so 5.0's and
 * 5.1's code, data and .bss keep their places. */

#include <stdint.h>
#include "digitakt-mk1/params.h"

#define STDEV_FN __attribute__((section(".sdata.stdev.text")))

typedef void (*fn_set)(unsigned track, unsigned id, int32_t value);
typedef void (*fn_voice)(int32_t voice);

extern const fn_set std_param_set[];
extern const fn_voice ev_voice_free[];

/* std1's ev_param_set: track the page's (0..15), id the P1 record id, value what the page shows */
STDEV_FN void core_std_param_set(int32_t track, int32_t id, int32_t value)
{
    const fn_set *f;
    if ((uint32_t)track >= TRACK_FX || id < 0 || id > PARAM_LAST)
        return;
    for (f = std_param_set; *f; f++)
        (*f)((unsigned)track, (unsigned)id, value);
}

/* the voices whose note sounds: set when one starts (ev_voice_on), cleared when it ends */
static uint32_t sounding;               /* a word, so .bss stays a multiple of 4 */

STDEV_FN static void voice_end(unsigned v)
{
    const fn_voice *f;
    for (f = ev_voice_free; *f; f++)
        (*f)((int32_t)v);
}

/* ev_voice_on (native), before every mod's: a start on a voice that still sounds ends its note */
STDEV_FN void core_std_voice_on(int32_t voice, int32_t track, void *event)
{
    uint32_t bit;
    (void)track;
    (void)event;
    if (!ev_voice_free[0] || (uint32_t)voice >= VOICE_COUNT)
        return;
    bit = 1u << voice;
    if (sounding & bit)
        voice_end((unsigned)voice);
    sounding |= bit;
}

/* the render's stop mask this block (a bit a voice): each sounding voice in it ends its note */
STDEV_FN void core_voice_ends(uint32_t stop)
{
    unsigned ended = sounding & stop & 0xffu, v;
    sounding &= ~stop;
    for (v = 0; ended; v++, ended >>= 1)
        if (ended & 1u)
            voice_end(v);
}
