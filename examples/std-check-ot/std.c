/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std-check (Octatrack): core-ot 0.43's standard events (std1), one mod built with "events": "std1"
 * against elekloader/sdk/include/std1.h and the Octatrack's headers. One handler on each std event
 * core-ot maps: each counts its calls in hc_counts[] and keeps its last arguments in hc_args[][], at
 * the index in the comment before it, for an emulator probe to read through the link map. It takes
 * nothing.
 *
 * It also uses the helpers: core_timer (every 8th tick, counted at 23), core_post (once per 4096
 * frames from ev_render_in, run in the UI task, counted at 24), core_redraw, and from ev_draw
 * core_fill, core_px, core_text and core_blit (a test pattern in the screen's top right corner;
 * frames counted at 26 with core_text's widths); ev_key_leds lights LED 0 with
 * core_led_set. A probe that writes nonzero to sc_trap makes the next tick run trap #15, an
 * exception the OS has no handler for, for ev_crash (stock then halts, as on any such exception).
 */
#include <stdint.h>
#include <std1.h>
#include "octatrack/keys.h"
#include "octatrack/leds.h"
#include "octatrack/params.h"
#include "octatrack/ports.h"
#include "octatrack/ui.h"

#define HC_N 32
volatile int32_t hc_counts[HC_N];
volatile int32_t hc_args[HC_N][4];
volatile int32_t sc_trap;

static void note(int i, int32_t a, int32_t b, int32_t c, int32_t d)
{
    hc_counts[i]++;
    hc_args[i][0] = a; hc_args[i][1] = b; hc_args[i][2] = c; hc_args[i][3] = d;
}

static void sc_timed(void)
{
    note(23, 0, 0, 0, 0);
    core_redraw();
}

static void sc_posted(void *arg)
{
    note(24, (int32_t)(uintptr_t)arg, 0, 0, 0);
}

static const uint8_t sc_glyph[5] = {0x88, 0x50, 0x20, 0x50, 0x88};     /* an X, 5 x 5 */

/*  0 */ void sc_boot_done(void) { note(0, core_timer(sc_timed, 8), 0, 0, 0); }
/*  1 */ void sc_tick(void)
{
    note(1, 0, 0, 0, 0);
    if (sc_trap)
        __asm__ volatile("trap #15");     /* vector 47: no handler of the OS's */
}
/*  2 */ void sc_crash(const void *frame)
{
    note(2, (int32_t)(uintptr_t)frame, frame ? ((const int32_t *)frame)[0] : 0,
         frame ? ((const int32_t *)frame)[1] : 0, 0);
}
/*  3 */ void sc_boot(void) { note(3, 0, 0, 0, 0); }
/*  4 */ int sc_key(unsigned key, unsigned flags) { note(4, (int32_t)key, (int32_t)flags, 0, 0); return 0; }
/*  5 */ int sc_enc(unsigned enc, int delta) { note(5, (int32_t)enc, delta, 0, 0); return 0; }
/*  6 */ void sc_idle(void) { hc_counts[6]++; }
/*  7 */ void sc_key_leds(void *mgr)
{
    note(7, (int32_t)(uintptr_t)mgr, 0, 0, 0);
    core_led_set(mgr, 0, LED_ON);
}
/*  9 */ int sc_view(int op, void *container, void *a, void *b)
{
    note(9, op, (int32_t)(uintptr_t)container, (int32_t)(uintptr_t)a, (int32_t)(uintptr_t)b);
    return 0;
}
/* 10 */ void sc_mode(int mode, int old, int new_) { note(10, mode, old, new_, 0); }
/* 11 */ int sc_midi_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(11, msg[0], (int32_t)len, (int32_t)port, 0);
    return 0;
}
/* 12 */ int sc_sysex_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(12, msg[1], (int32_t)len, (int32_t)port, msg[len - 1]);
    return 0;
}
/* 13 */ int sc_midi_cc(int track, int cc, int value, int flags) { note(13, track, cc, value, flags); return 0; }
/* 14 */ int sc_midi_pc(int channel, int program, int flags) { note(14, channel, program, flags, 0); return 0; }
/* 15 */ int sc_midi_out(const uint8_t *msg, unsigned len, unsigned port)
{
    note(15, msg[0], (int32_t)len, (int32_t)port, 0);
    return 0;
}
/* 16 */ void sc_seq_tick(void) { hc_counts[16]++; }
/* 17 */ int sc_pattern(unsigned pre, unsigned pattern, unsigned how)
{
    note(17, (int32_t)pre, (int32_t)pattern, (int32_t)how, 0);
    return 0;
}
/* 18 */ int sc_mute(unsigned track, unsigned muted, unsigned scope)
{
    note(18, (int32_t)track, (int32_t)muted, (int32_t)scope, 0);
    return 0;
}
/* 19 */ void sc_project(int how, unsigned dropped) { note(19, how, (int32_t)dropped, 0, 0); }
/* 20 */ void sc_render_in(void)
{
    if ((++hc_counts[20] & 4095) == 0)
        core_post(sc_posted, (void *)(uintptr_t)hc_counts[20]);
}
/* 21 */ void sc_voice_start(unsigned voice, unsigned track) { note(21, (int32_t)voice, (int32_t)track, 0, 0); }
/* 22 */ int sc_clip(unsigned pre, const struct core_clip *c)
{
    note(22, (int32_t)pre, c->what, c->how, c->track);
    return 0;
}
/* 26 */ void sc_draw(void *fb)
{
    int w;
    core_fill(fb, 100, 0, 28, 20, 1);
    core_fill(fb, 101, 1, 26, 18, 0);
    core_px(fb, 102, 2, 1);
    core_blit(fb, 121, 12, 5, 5, sc_glyph);
    w = core_text(fb, 103, 9, TEXT_SMALL | TEXT_LEFT, "STD1");
    note(26, w, core_text(fb, 126, 2, TEXT_SMALL | TEXT_RIGHT | TEXT_INVERT, "OK"), 0, 0);
}
