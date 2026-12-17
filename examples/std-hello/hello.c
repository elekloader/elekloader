/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std-hello: one std1 mod for every core that maps std1's shared events. It
 * uses std1.h and nothing of one device: a SETTINGS row, HELLO, turns a small
 * badge on and off in the screen's top right corner; the badge counts the keys
 * pressed (ev_key, never taken) and blinks with the sequencer while it plays
 * (ev_seq_tick). It names no key, LED or parameter number, so the same source
 * builds for each device; python -m elekloader.portable says where it links. */
#include <stdint.h>
#include <std1.h>

static volatile int shown = 1;
static volatile unsigned keys;
static volatile unsigned ticks;

static void toggle(const struct core_setting *s)
{
    (void)s;
    shown = !shown;
    core_redraw();
}

static const struct core_setting row = {"HELLO", toggle};

void hello_settings(void *menu)
{
    core_setting_add(menu, &row);
}

int hello_key(unsigned key, unsigned flags)
{
    (void)key;
    if (flags & KEY_PRESS) {
        keys++;
        core_redraw();
    }
    return 0;
}

void hello_seq_tick(void)
{
    ticks++;
}

void hello_tick(void)
{
    static unsigned last;
    if ((ticks >> 4) != last) {         /* a blink every 16 sequencer ticks */
        last = ticks >> 4;
        if (shown)
            core_redraw();
    }
}

void hello_draw(void *fb)
{
    char num[4];
    unsigned n = keys % 1000;
    if (!shown)
        return;
    num[0] = (char)('0' + n / 100);
    num[1] = (char)('0' + n / 10 % 10);
    num[2] = (char)('0' + n % 10);
    num[3] = 0;
    core_fill(fb, 104, 0, 24, 9, 1);
    core_text(fb, 125, 1, TEXT_SMALL | TEXT_RIGHT | TEXT_INVERT, num);
    core_fill(fb, 105, 1, 3, 3, (ticks >> 4) & 1);
}
