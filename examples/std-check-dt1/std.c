/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std-check (Digitakt mk1): core 5.1's standard events (std1), one mod built with "events": "std1"
 * against elekloader/sdk/include/std1.h and the Digitakt's headers. One handler on each std event
 * core maps but ev_idle (digiemu's cold boot waits for the stock's idle spin, as hooks-check-dt1's
 * note says): each counts its calls in hc_counts[] and keeps its arguments in hc_args[][], for
 * the emulator probe to read through the link map (HCNAMES, README). It takes nothing.
 *
 * It also uses the helpers: core_timer (every 8th tick, counted at 23), core_post (once per 1024
 * audio blocks from ev_render_in, run in the UI task, counted at 24) and core_setting_add (a
 * SETTINGS row, STD CHECK, whose select arms and disarms it, counted at 25). While armed, ev_draw
 * draws a test pattern over the screen's right half with core_fill, core_px, core_text and
 * core_blit (frames counted at 26, with core_text's widths), core_redraw asks for a frame every 8
 * ticks, and ev_key_leds lights LED 0.
 */
#include <stdint.h>
#include <std1.h>
#include "digitakt-mk1/keys.h"
#include "digitakt-mk1/leds.h"
#include "digitakt-mk1/params.h"
#include "digitakt-mk1/ports.h"
#include "digitakt-mk1/ui.h"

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

/*  0 */ void sc_boot_done(void) { note(0, core_timer(sc_timed, 8), 0, 0, 0); }
/*  1 */ void sc_tick(void) { note(1, 0, 0, 0, 0); }
/*  2 */ void sc_crash(const void *frame) { note(2, (int32_t)(uintptr_t)frame, 0, 0, 0); }
/*  3 */ void sc_usb(unsigned configured) { note(3, (int32_t)configured, 0, 0, 0); }
/*  4 */ int sc_key(unsigned key, unsigned flags) { note(4, (int32_t)key, (int32_t)flags, 0, 0); return 0; }
/*  5 */ int sc_enc(unsigned enc, int delta) { note(5, (int32_t)enc, delta, 0, 0); return 0; }
/*  7 */ void sc_key_leds(void *mgr)
{
    note(7, (int32_t)(uintptr_t)mgr, 0, 0, 0);
    if (armed)
        core_led_set(mgr, 0, 1);
}
/*  8 */ void sc_settings(void *menu) { note(8, (int32_t)(uintptr_t)menu, 0, 0, 0); core_setting_add(menu, &sc_row); }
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
/* 16 */ void sc_seq_tick(void) { note(16, 0, 0, 0, 0); }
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
/* 20 */ int sc_clip(unsigned pre, const struct core_clip *c)
{
    note(20, (int32_t)pre, c->kind, c->op, c->track);
    return 0;
}
/* 21 */ void sc_render_in(void)
{
    static unsigned blocks;
    hc_counts[21]++;
    if (!(++blocks & 1023) && core_post(sc_posted, (void *)1) < 0)
        hc_args[21][0]++;                       /* core_post refused */
}
/* 22 */ void sc_voice_start(unsigned voice, unsigned track) { note(22, (int32_t)voice, (int32_t)track, 0, 0); }
/* 27 */ int sc_param_turn(void *view, int id, int delta, int knob)
{
    note(27, (int32_t)(uintptr_t)view, id, delta, knob);
    return 0;
}
/* 28 */ void sc_param_set(unsigned track, unsigned id, int32_t value)
{
    note(28, (int32_t)track, (int32_t)id, value, 0);
}
/* 29 */ int sc_seq_midi(const uint8_t *msg, unsigned len, unsigned buffer)
{
    note(29, msg[0], (int32_t)len, (int32_t)buffer, len > 1 ? msg[1] : -1);
    return 0;
}
/* 30 */ void sc_voice_end(unsigned voice) { note(30, (int32_t)voice, 0, 0, 0); }

/* ev_draw: counted at 6; armed, the pattern over the right half (glass coordinates, x 0 the left
 * column, y 0 the top row): a frame, a filled box, four corner pixels, two texts (the second
 * inverted, right-aligned at x 127) and a 16 x 8 checker; 26 counts the frames drawn so and keeps
 * the texts' widths */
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
    w1 = core_text(fb, 68, 14, TEXT_SMALL | TEXT_LEFT, "STD1 DT");
    w2 = core_text(fb, 124, 24, TEXT_SMALL | TEXT_RIGHT | TEXT_INVERT, "HELLO");
    core_blit(fb, 68, 40, 16, 8, checker);
    note(26, w1, w2, 0, 0);
}
