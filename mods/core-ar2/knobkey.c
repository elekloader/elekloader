/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: ev_knob_key, a knob's push and release on a
 * parameter page, with the knob's parameter id (knobkey.s; pages.h). OS
 * 1.74's knob set key handler 0x4003a544 (the push opens a list for a knob
 * with the list flag, shows the parameter's name; a push and release with a
 * trig held clears that knob's lock) has no FUNC case: a FUNC + push is a
 * plain push. A handler f(view, id, knob, key, flags, held) taking it (1)
 * ends stock's handler as taken; held: CORE_KNOB_HELD_TRIG while a trig is
 * held (0x400367c6, the view's held trigs within the track's length),
 * CORE_KNOB_HELD_PAD while a pad is (the view +0x6c's +0x1b8). */
#include <stdint.h>

#define HELD_TRIGS ((unsigned char (*)(unsigned))0x400367c6)
#define HELD_PAD(ctx) (*(volatile uint32_t *)((ctx) + 0x1b8))

typedef int (*ev_knob_key_t)(void *view, int32_t id, int32_t knob, int32_t key, uint32_t flags, uint32_t held);
extern const ev_knob_key_t ev_knob_key[];

int core_knob_key(void *view, int32_t id, int32_t knob, void *ev)
{
    const ev_knob_key_t *f;
    unsigned ctx;
    uint32_t held = 0;
    int32_t key;
    uint32_t flags;
    if (!ev_knob_key[0] || !view || !ev)
        return 0;
    key = *(const int32_t *)((const uint8_t *)ev + 12);
    flags = *(const uint32_t *)((const uint8_t *)ev + 16);
    ctx = *(const unsigned *)((const uint8_t *)view + 0x6c);
    if (ctx) {
        if (HELD_TRIGS(ctx))
            held |= 1;
        if (HELD_PAD(ctx))
            held |= 2;
    }
    for (f = ev_knob_key; *f; f++)
        if ((*f)(view, id, knob, key, flags, held))
            return 1;
    return 0;
}
