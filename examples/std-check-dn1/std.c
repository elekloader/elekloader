/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* std-check for the Digitone mk1: core-dn1 5.6's standard events (std1), one mod built with
 * "events": "std1" against elekloader/sdk/include/std1.h and digitone-mk1/'s keys.h, leds.h, ports.h and
 * ui.h. One handler on each of the 27 events core maps: each counts its calls in hc_counts[] and keeps its
 * first four arguments in hc_args[][] (as examples/hooks-check-dn1), for an emulator probe to read through
 * the link map. It takes nothing (every may-take handler returns 0), so the unit does what it does without
 * it, except: a STD TEST row in SETTINGS (core_setting_add), whose selects count in hc_counts[STD_SELECT];
 * the FUNC key's LED lit green from ev_key_leds (core_led_set); a 3 x 3 square top right, drawn with
 * core_fill, and a text with core_text, both at the screen's top; core_post (once a second from
 * ev_seq_tick) and core_timer (every 8th tick) counted, and core_redraw asked for every 8th tick.
 */
#include <stdint.h>
#include <std1.h>
#include "digitone-mk1/keys.h"
#include "digitone-mk1/leds.h"
#include "digitone-mk1/ports.h"
#include "digitone-mk1/ui.h"

enum {
    I_BOOT, I_BOOT_DONE, I_IDLE, I_TICK, I_CRASH, I_USB, I_KEY, I_DRAW, I_KEY_LEDS, I_ENC, I_SETTINGS,
    I_VIEW, I_MODE, I_PARAM_TURN, I_PARAM_SET, I_MIDI_IN, I_SYSEX_IN, I_MIDI_CC, I_MIDI_PC, I_MIDI_OUT,
    I_SEQ_MIDI, I_SEQ_TICK, I_PATTERN, I_MUTE, I_RENDER_IN, I_VOICE_START, I_VOICE_END,
    STD_SELECT, STD_POSTED, STD_TIMED, STD_POST_FAIL, STD_TEXT_W, HC_N
};
volatile int32_t hc_counts[HC_N];
volatile int32_t hc_args[HC_N][4];

static void note(int i, int32_t a, int32_t b, int32_t c, int32_t d)
{
    hc_counts[i]++;
    hc_args[i][0] = a; hc_args[i][1] = b; hc_args[i][2] = c; hc_args[i][3] = d;
}

void sc_boot(void) { note(I_BOOT, 0x53544431, 0, 0, 0); }
void sc_boot_done(void) { note(I_BOOT_DONE, 0, 0, 0, 0); }
void sc_idle(void) { hc_counts[I_IDLE]++; }
void sc_crash(const void *frame) { note(I_CRASH, (int32_t)(uintptr_t)frame, 0, 0, 0); }
void sc_usb(unsigned configured) { note(I_USB, (int32_t)configured, 0, 0, 0); }

static void sc_timed(void) { hc_counts[STD_TIMED]++; }
static void sc_posted(void *arg) { hc_counts[STD_POSTED] += (int32_t)(uintptr_t)arg; }

void sc_tick(void)
{
    hc_counts[I_TICK]++;
    if (hc_counts[I_TICK] == 1)
        core_timer(sc_timed, 8);
    if (!(hc_counts[I_TICK] & 7))
        core_redraw();
}

void sc_draw(void *fb)
{
    hc_counts[I_DRAW]++;
    core_fill(fb, 124, 0, 3, 3, (hc_counts[I_TICK] >> 3) & 1);
    hc_counts[STD_TEXT_W] = core_text(fb, 100, 0, TEXT_SMALL | TEXT_RIGHT, "STD1");
}

void sc_key_leds(void *mgr)
{
    hc_counts[I_KEY_LEDS]++;
    core_led_set(mgr, LED_FUNC, LED_GREEN);
}

int sc_key(unsigned key, unsigned flags) { note(I_KEY, (int32_t)key, (int32_t)flags, 0, 0); return 0; }
int sc_enc(unsigned enc, int delta) { note(I_ENC, (int32_t)enc, delta, 0, 0); return 0; }

static void sc_select(const struct core_setting *s) { (void)s; hc_counts[STD_SELECT]++; }
static const struct core_setting sc_row = {"STD TEST", sc_select};

void sc_settings(void *menu)
{
    note(I_SETTINGS, (int32_t)(uintptr_t)menu, 0, 0, 0);
    core_setting_add(menu, &sc_row);
}

int sc_view(int op, void *container, void *a, void *b)
{
    note(I_VIEW, op, (int32_t)(uintptr_t)container, (int32_t)(uintptr_t)a, (int32_t)(uintptr_t)b);
    return 0;
}

void sc_mode(int mode, int old, int new_) { note(I_MODE, mode, old, new_, 0); }

int sc_param_turn(void *view, int id, int delta, int knob)
{
    note(I_PARAM_TURN, (int32_t)(uintptr_t)view, id, delta, knob);
    return 0;
}

void sc_param_set(unsigned track, unsigned id, int32_t value) { note(I_PARAM_SET, (int32_t)track, (int32_t)id, value, 0); }

int sc_midi_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(I_MIDI_IN, len ? msg[0] : -1, (int32_t)len, (int32_t)port, 0);
    return 0;
}

int sc_sysex_in(const uint8_t *msg, unsigned len, unsigned port)
{
    note(I_SYSEX_IN, len ? msg[0] : -1, (int32_t)len, (int32_t)port, 0);
    return 0;
}

int sc_midi_cc(int track, int cc, int value, int flags) { note(I_MIDI_CC, track, cc, value, flags); return 0; }
int sc_midi_pc(int channel, int program, int flags) { note(I_MIDI_PC, channel, program, flags, 0); return 0; }

int sc_midi_out(const uint8_t *msg, unsigned len, unsigned port)
{
    note(I_MIDI_OUT, len ? msg[0] : -1, (int32_t)len, (int32_t)port, 0);
    return 0;
}

int sc_seq_midi(const uint8_t *msg, unsigned len, unsigned buffer)
{
    note(I_SEQ_MIDI, len ? msg[0] : -1, (int32_t)len, (int32_t)buffer, 0);
    return 0;
}

void sc_seq_tick(void)
{
    hc_counts[I_SEQ_TICK]++;
    if (!(hc_counts[I_SEQ_TICK] & 127) && core_post(sc_posted, (void *)1))
        hc_counts[STD_POST_FAIL]++;
}

int sc_pattern(unsigned pre, unsigned pattern, unsigned how) { note(I_PATTERN, (int32_t)pre, (int32_t)pattern, (int32_t)how, 0); return 0; }
int sc_mute(unsigned track, unsigned muted, unsigned scope) { note(I_MUTE, (int32_t)track, (int32_t)muted, (int32_t)scope, 0); return 0; }
void sc_render_in(void) { hc_counts[I_RENDER_IN]++; }
void sc_voice_start(unsigned voice, unsigned track) { note(I_VOICE_START, (int32_t)voice, (int32_t)track, 0, 0); }
void sc_voice_end(unsigned voice) { note(I_VOICE_END, (int32_t)voice, 0, 0, 0); }
