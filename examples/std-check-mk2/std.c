/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std-check (Digitakt II and Digitone II): core-dt2 1.3's and core-dn2 0.6's standard events (std1),
 * one mod built with "events": "std1" against elekloader/sdk/include/std1.h and the IIs' headers
 * (-DMK2_DN2 picks the Digitone II's, from mod.json's port). One handler on each std event both cores
 * map but ev_idle (the init task's spin, kept stock here), and ev_voice_end on the Digitone II only
 * (ev_mode 10, ev_pattern 17, ev_param_turn 21, ev_clip 27, ev_param_set 28):
 * each counts its calls in hc_counts[] and keeps its arguments in hc_args[][], for the emulator probe to
 * read through the link map. It takes nothing.
 *
 * It also uses the helpers: core_timer (every 8th tick, counted at 23), core_post (once per 64
 * sequencer ticks from ev_seq_tick, run in the UI task, counted at 24) and core_setting_add (a row, STD
 * CHECK, at the end of SETTINGS, whose select disarms and arms it, counted at 25). Armed from the
 * boot, ev_draw draws a test pattern over the screen's right half with core_fill, core_px, core_text
 * and core_blit (frames counted at 26, with core_text's widths), core_redraw asks for a frame every 8
 * ticks, and ev_key_leds lights the first trig key's LED.
 */
#include <stdint.h>
#include <std1.h>
#ifdef MK2_DN2
#include "digitone-mk2/keys.h"
#include "digitone-mk2/leds.h"
#include "digitone-mk2/params.h"
#include "digitone-mk2/ports.h"
#include "digitone-mk2/ui.h"
#else
#include "digitakt-mk2/keys.h"
#include "digitakt-mk2/leds.h"
#include "digitakt-mk2/params.h"
#include "digitakt-mk2/ports.h"
#include "digitakt-mk2/ui.h"
#endif

#define HC_N 32
volatile int32_t hc_counts[HC_N];
volatile int32_t hc_args[HC_N][4];

static void note(int i, int32_t a, int32_t b, int32_t c, int32_t d)
{
    hc_counts[i]++;
    hc_args[i][0] = a; hc_args[i][1] = b; hc_args[i][2] = c; hc_args[i][3] = d;
}

static volatile uint8_t armed;

static void sc_timed(void)
{
    note(23, 0, 0, 0, 0);
    if (armed)
        core_redraw();
}

static void sc_posted(void *arg)
{
    note(24, (int32_t)(uintptr_t)arg, 0, 0, 0);
}

static void sc_select(const struct core_setting *s)
{
    (void)s;
    armed = !armed;
    note(25, armed, 0, 0, 0);
    core_redraw();
}

static const struct core_setting sc_row = {"STD CHECK", sc_select};

/*  0 */ void sc_boot_done(void) { armed = 1; note(0, core_timer(sc_timed, 8), 0, 0, 0); }
/*  1 */ void sc_tick(void) { note(1, 0, 0, 0, 0); }
/*  2 */ void sc_crash(const void *frame) { note(2, (int32_t)(uintptr_t)frame, 0, 0, 0); }
/*  3 */ void sc_usb(unsigned configured) { note(3, (int32_t)configured, 0, 0, 0); }
/*  4 */ int sc_key(unsigned key, unsigned flags) { note(4, (int32_t)key, (int32_t)flags, 0, 0); return 0; }
/*  5 */ int sc_enc(unsigned enc, int delta) { note(5, (int32_t)enc, delta, 0, 0); return 0; }
/*  7 */ void sc_key_leds(void *mgr)
{
    note(7, (int32_t)(uintptr_t)mgr, 0, 0, 0);
    if (armed)
        core_led_set(mgr, LED_STEP(0), 1);
}
/*  8 */ void sc_settings(void *menu) { note(8, (int32_t)(uintptr_t)menu, 0, 0, 0); core_setting_add(menu, &sc_row); }
/*  9 */ int sc_view(int op, void *container, void *a, void *b)
{
    note(9, op, (int32_t)(uintptr_t)container, (int32_t)(uintptr_t)a, (int32_t)(uintptr_t)b);
    return 0;
}
/* 11 */ int sc_midi_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(11, msg[0], (int32_t)len, (int32_t)port, 0);
    return 0;
}
/* 12 */ int sc_sysex_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(12, msg[1], (int32_t)len, (int32_t)port, 0);
    return 0;
}
/* 13 */ int sc_midi_cc(int track, int cc, int value, int flags) { note(13, track, cc, value, flags); return 0; }
/* 14 */ int sc_midi_pc(int channel, int program, int flags) { note(14, channel, program, flags, 0); return 0; }
/* 15 */ int sc_midi_out(const uint8_t *msg, unsigned len, unsigned port)
{
    note(15, msg[0], (int32_t)len, (int32_t)port, 0);
    return 0;
}
/* 16 */ void sc_seq_tick(void)
{
    static unsigned ticks;
    note(16, 0, 0, 0, 0);
    if (!(++ticks & 63) && core_post(sc_posted, (void *)1) < 0)
        hc_args[16][1]++;                       /* core_post refused */
}
/* 18 */ int sc_mute(unsigned track, unsigned muted, unsigned scope)
{
    note(18, (int32_t)track, (int32_t)muted, (int32_t)scope, 0);
    return 0;
}
/* 19 */ void sc_project(int how, unsigned dropped) { note(19, how, (int32_t)dropped, 0, 0); }
/* 10 */ void sc_mode(int mode, int old, int new_) { note(10, mode, old, new_, 0); }
/* 17 */ int sc_pattern(unsigned pre, unsigned pattern, unsigned how)
{
    note(17, (int32_t)pre, (int32_t)pattern, (int32_t)how, 0);
    return 0;
}
/* 21 */ int sc_param_turn(void *view, int id, int delta, int knob)
{
    note(21, (int32_t)(uintptr_t)view, id, delta, knob);
    return 0;
}
/* 27 */ int sc_clip(unsigned pre, const struct core_clip *c)
{
    note(27, (int32_t)pre, c->kind, c->op, c->track | (c->slot << 8));
    return 0;
}
/* 28 */ void sc_param_set(unsigned track, unsigned id, int32_t value)
{
    note(28, (int32_t)track, (int32_t)id, value, 0);
}
/* 22 */ void sc_voice_start(unsigned voice, unsigned track) { note(22, (int32_t)voice, (int32_t)track, 0, 0); }
#ifdef MK2_DN2
/* 20 */ void sc_voice_end(unsigned voice) { note(20, (int32_t)voice, 0, 0, 0); }
#endif
/* ev_draw: counted at 6; the pattern over the right half (x 0 the left column, y 0 the top row):
 * a frame, a filled box, four corner pixels, two texts (the second inverted, right-aligned at x
 * 124) and a 16 x 8 checker; 26 counts the frames drawn so and keeps the texts' widths */
static const uint8_t checker[16] = {0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55,
                                    0xaa, 0xaa, 0x55, 0x55, 0xaa, 0xaa, 0x55, 0x55};

/*  6 */ void sc_draw(void *fb)
{
    int w1, w2;
    note(6, (int32_t)(uintptr_t)fb, 0, 0, 0);
    if (!armed)
        return;
    core_fill(fb, 64, 0, 64, 64, 0);
    core_fill(fb, 64, 0, 64, 1, 1);
    core_fill(fb, 64, 63, 64, 1, 1);
    core_fill(fb, 64, 0, 1, 64, 1);
    core_fill(fb, 127, 0, 1, 64, 1);
    core_fill(fb, 68, 4, 10, 6, 1);
    core_px(fb, 66, 2, 1);
    core_px(fb, 125, 2, 1);
    core_px(fb, 66, 61, 1);
    core_px(fb, 125, 61, 1);
    w1 = core_text(fb, 68, 14, TEXT_SMALL | TEXT_LEFT, "STD1 MK2");
    w2 = core_text(fb, 124, 26, TEXT_SMALL | TEXT_RIGHT | TEXT_INVERT, "HELLO");
    core_blit(fb, 68, 44, 16, 8, checker);
    note(26, w1, w2, 0, 0);
}
