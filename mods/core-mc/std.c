/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-mc 0.5 and core-ms 0.5 (Model:Cycles and Model:Samples 1.13): the standard events (std1)
 * over core's own events, and the helpers that go with them (docs/ADAPTING.md, "Events and
 * std1 (core-mc and core-ms 0.5, Models)"; elekloader/sdk/include/std1.h, model-cycles/keys.h, leds.h, params.h, ports.h,
 * ui.h). The Digitakt mk1 core 5.1's std.c with the Models' numbers. mod.json's "std" map sends
 * ev_boot (Model:Cycles), ev_boot_done (ev_boot_ui), ev_idle, ev_tick, ev_crash, ev_draw,
 * ev_key_leds, ev_view, ev_param_turn, ev_midi_cc, ev_midi_pc, ev_seq_tick, ev_render_in and
 * ev_voice_start (ev_voice_on) to core's native tables (the same prototype, or its first part);
 * the ones below are thunks, a handler of core's on a native event that calls a std table with the
 * arguments converted:
 *
 *   ev_key         std_key, on ev_key: f(key, flags)
 *   ev_enc         std_enc, on ev_enc: f(enc, delta)
 *   ev_usb         std_usb, on ev_usb (the USB stack's callbacks): the level, reported at the next
 *                  tick in the UI task when it changed, and once at the first
 *   ev_pattern     std_pattern, on ev_pattern_switch (the sequencer's tick, or the UI task): pre
 *                  0, the pattern, reported at the next tick in the UI task
 *   ev_mute        std_mute, on ev_mute: (track, muted, MUTE_SCOPE_GLOBAL)
 *   ev_param_set   std_param_set, on ev_param_set: (track, id, value)
 *   ev_project     std_project, on ev_project_new, ev_project_loaded and ev_boot_ui
 *   ev_midi_in     std_midi_in, on ev_midi_in: the source as a PORT_*
 *   ev_sysex_in    std_sysex_in, on ev_sysex: the same
 *   ev_midi_out    std_midi_out, on ev_midi_out: the port as the stock resolves it (stdfw.s)
 *
 * ev_settings (Device Config's rows, events.s) is native too, with core_setting_add (stdfw.s).
 *
 * ev_view and ev_mute run before the change and cannot stop it on the Models: their handlers'
 * return values are not used (ui.h). core_redraw, core_post and core_timer run from core's own
 * ev_tick handlers, in the UI task; core_px, core_fill, core_text and core_blit for ev_draw;
 * core_led_set for ev_key_leds.
 *
 * C code goes after every .s file's in the SDK's link script; its sections here are .sdata.*,
 * which the script takes last of all, so 0.4's .run, .bss and symbols are a prefix of 0.5's. */

#include <stdint.h>
#include <std1.h>
#include "model-cycles/core.h"
#include "model-cycles/keys.h"
#include "model-cycles/leds.h"
#include "model-cycles/params.h"
#include "model-cycles/ports.h"
#include "model-cycles/ui.h"

#define STD_FN __attribute__((section(".sdata.std.text")))
#define STD_DATA __attribute__((section(".sdata.std.data")))
#define STD_CONST __attribute__((section(".sdata.std.rodata")))

typedef int (*fn_key)(unsigned key, unsigned flags);
typedef int (*fn_enc)(unsigned enc, int delta);
typedef void (*fn_u)(unsigned);
typedef int (*fn_pattern)(unsigned, unsigned, unsigned);
typedef int (*fn_mute)(unsigned, unsigned, unsigned);
typedef void (*fn_param_set)(unsigned, unsigned, int32_t);
typedef void (*fn_project)(int, unsigned);
typedef int (*fn_msg)(const uint8_t *msg, unsigned len, unsigned port);

extern const fn_key std_key[];
extern const fn_enc std_enc[];
extern const fn_u std_usb[];
extern const fn_pattern std_pattern[];
extern const fn_mute std_mute[];
extern const fn_param_set std_param_set[];
extern const fn_project std_project[];
extern const fn_msg std_midi_in[];
extern const fn_msg std_sysex_in[];
extern const fn_msg std_midi_out[];

unsigned core_std_out_port(int32_t port);          /* stdfw.s */

/* the view controller's "compose again" byte (core.s's ev_tick reads it) */
#define CTRL_DIRTY 0x20
/* KeyEvent: +12 the key, +16 its flags; EncoderEvent: +12 the encoder, +16 the turn (the
 * firmware's KeyEvent::keyId and ::flags, 0x4007240c and 0x40072416, read those words) */
#define EV_KEY 12
#define EV_FLAGS 16
#define EV_ENC 12
#define EV_DELTA 16
/* the sequencer's pattern: the long at +0x77f2, & 0x7f (PATTERN_SWITCH sends it as its program
 * change; the same on both Models) */
#define SEQ_PATTERN 0x77f2

STD_FN static unsigned short irq_mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

STD_FN static void irq_restore(unsigned short sr)
{
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

/* the UI task is up (ev_boot_ui ran) */
STD_DATA static volatile uint8_t booted;

/* ================================ ev_key ================================== */

/* KeyEvent flags (+16), as on the Digitakt mk1 (KeyEvent::isDown bit 0, ::isHeld bit 3, ::isTap
 * bit 4, ::isLong bit 5): bits 1..3 are std1's; anything without bit 0, or with 0x10, is std1's
 * KEY_RELEASE. */
#define MD_KEY_DOWN 0x01u
#define MD_KEY_UP 0x10u
#define MD_KEY_SAME (KEY_FUNC | KEY_DOUBLE | KEY_REPEAT)

/* ev_key (native), order 2: the std handlers, in their own order; the first nonzero takes the key
 * from every later handler and from the stock */
STD_FN int core_std_key(void *brain, void *ev)
{
    const fn_key *f;
    unsigned key, flags;
    (void)brain;
    if (!std_key[0] || !ev)
        return 0;
    key = *(const uint32_t *)((const uint8_t *)ev + EV_KEY);
    flags = *(const uint32_t *)((const uint8_t *)ev + EV_FLAGS);
    flags = (flags & MD_KEY_SAME)
            | ((flags & MD_KEY_DOWN) && !(flags & MD_KEY_UP) ? KEY_PRESS : KEY_RELEASE);
    for (f = std_key; *f; f++)
        if ((*f)(key, flags))
            return 1;
    return 0;
}

/* ================================ ev_enc ================================== */

/* ev_enc (native), order 2: the EncoderEvent's encoder less ENC_FIRST (keys.h), the turn as the
 * driver sent it; the first nonzero takes the turn from every later handler and from the stock */
STD_FN int core_std_enc(void *brain, void *ev)
{
    const fn_enc *f;
    unsigned enc;
    int delta;
    (void)brain;
    if (!std_enc[0] || !ev)
        return 0;
    enc = *(const uint32_t *)((const uint8_t *)ev + EV_ENC) - (unsigned)ENC_FIRST;
    if (enc >= ENC_COUNT)
        return 0;
    delta = *(const int32_t *)((const uint8_t *)ev + EV_DELTA);
    for (f = std_enc; *f; f++)
        if ((*f)(enc, delta))
            return 1;
    return 0;
}

/* ================================ ev_usb ================================== */

STD_DATA static volatile uint8_t usb_level;
STD_DATA static uint8_t usb_last = 0xffu;

/* ev_usb (native): the USB stack's callbacks, maybe at interrupt level: kept, reported at a tick */
STD_FN void core_std_usb(int32_t configured)
{
    usb_level = configured ? 1u : 0u;
}

STD_FN static void usb_report(void)
{
    const fn_u *f;
    unsigned now = usb_level;
    if (now == usb_last)
        return;
    usb_last = (uint8_t)now;
    for (f = std_usb; *f; f++)
        (*f)(now);
}

/* =============================== ev_pattern =============================== */

STD_DATA static volatile int16_t pattern_new = -1;
STD_DATA static int16_t pattern_last = -1;

/* ev_pattern_switch (native): from the tick it is interrupt level, so the number is kept and
 * reported at the next tick, when it differs from the last */
STD_FN void core_std_pattern_switch(void *seq)
{
    if (!std_pattern[0] || !seq)
        return;
    pattern_new = (int16_t)(*(const volatile uint32_t *)((const uint8_t *)seq + SEQ_PATTERN) & 0x7fu);
}

STD_FN static void pattern_report(void)
{
    const fn_pattern *f;
    unsigned short sr = irq_mask();
    int p = pattern_new;
    pattern_new = -1;
    irq_restore(sr);
    if (p < 0 || p == pattern_last)
        return;
    pattern_last = (int16_t)p;
    for (f = std_pattern; *f; f++)
        if ((*f)(0, (unsigned)p, PATTERN_CHANGED))
            break;
}

/* ================================ ev_mute ================================= */

/* ev_mute (native): (this, track 0..5, muted: the low byte); before the change, which it cannot
 * stop */
STD_FN void core_std_mute(void *self, int32_t track, int32_t muted)
{
    const fn_mute *f;
    (void)self;
    if (!std_mute[0] || (uint32_t)track >= TRACK_COUNT)
        return;
    for (f = std_mute; *f; f++)
        (*f)((unsigned)track, (muted & 0xff) ? 1u : 0u, MUTE_SCOPE_GLOBAL);
}

/* ============================== ev_param_set ============================== */

/* ev_param_set (native): (this, id, value, track, send) */
STD_FN void core_std_param_set(void *self, int32_t id, int32_t value, int32_t track, int32_t send)
{
    const fn_param_set *f;
    (void)self;
    (void)send;
    if (!std_param_set[0] || (uint32_t)track >= TRACK_COUNT || (uint32_t)id >= PARAM_COUNT)
        return;
    for (f = std_param_set; *f; f++)
        (*f)((unsigned)track, (unsigned)id, value);
}

/* =============================== ev_project =============================== */

STD_DATA static uint8_t project_seen;

STD_FN static void project_report(int how)
{
    const fn_project *f;
    project_seen = 1;
    for (f = std_project; *f; f++)
        (*f)(how, 0);
}

/* ev_project_new (native): the working project was made a new one */
STD_FN void core_std_project_new(void *project)
{
    (void)project;
    project_report(CORE_PROJECT_NEW);
}

/* ev_project_loaded (native): err 0 is Load OK */
STD_FN void core_std_project_loaded(int32_t slot, int32_t err)
{
    (void)slot;
    if (!err)
        project_report(CORE_PROJECT_LOADED);
}

/* ev_boot_ui (native): the init task loaded the working project; when no ev_project came for it,
 * it is reported here, once */
STD_FN void core_std_boot_ui(void)
{
    booted = 1;
    if (!project_seen)
        project_report(CORE_PROJECT_LOADED);
}

/* ================================ MIDI =================================== */

/* the MIDI task's source: 8 or 0x10 DIN, 2 or 4 USB (ports.h) */
STD_FN static unsigned in_port(int32_t source)
{
    if (source & 0x18)
        return PORT_DIN;
    if (source & 0x06)
        return PORT_USB;
    return 0;
}

STD_FN static int run_msg(const fn_msg *f, const uint8_t *msg, unsigned len, unsigned port)
{
    for (; *f; f++)
        if ((*f)(msg, len, port))
            return 1;
    return 0;
}

/* ev_midi_in (native): every message the MIDI task dispatches */
STD_FN int core_std_midi_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_midi_in[0] || !msg || len <= 0)
        return 0;
    return run_msg(std_midi_in, msg, (unsigned)len, in_port(source));
}

/* ev_sysex (native): each whole SysEx message */
STD_FN int core_std_sysex_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_sysex_in[0] || !msg || len <= 0)
        return 0;
    return run_msg(std_sysex_in, msg, (unsigned)len, in_port(source));
}

/* ev_midi_out (native): (len, buf, port) for a message or SysEx piece, as MIDI_SEND takes them;
 * core passes a real-time byte as (buf, 1, -1). One the stock would not send is not reported. */
STD_FN int core_std_midi_out(const uint8_t *buf, int32_t len, int32_t port)
{
    unsigned p;
    if (!std_midi_out[0] || !buf || len <= 0)
        return 0;
    p = core_std_out_port(port);
    if (!p)
        return 0;
    return run_msg(std_midi_out, buf, (unsigned)len, p);
}

/* ============================ core_redraw ================================= */

STD_DATA static volatile int redraw;

STD_FN void core_redraw(void)
{
    redraw = 1;
}

/* ===================== core_post and core_timer =========================== */

#define POSTS 32                    /* a power of two */
#define TIMERS 16

STD_DATA static struct { void (*fn)(void *); void *arg; } posts[POSTS];
STD_DATA static volatile unsigned post_head, post_tail;

STD_FN int core_post(void (*fn)(void *), void *arg)
{
    unsigned short sr;
    unsigned h;
    if (!fn)
        return -1;
    sr = irq_mask();
    h = post_head;
    if (h - post_tail >= POSTS) {
        irq_restore(sr);
        return -1;
    }
    posts[h & (POSTS - 1)].fn = fn;
    posts[h & (POSTS - 1)].arg = arg;
    post_head = h + 1;
    irq_restore(sr);
    return 0;
}

STD_DATA static struct { void (*fn)(void); unsigned mask; } timers[TIMERS];
STD_DATA static unsigned ticks;

STD_FN int core_timer(void (*fn)(void), unsigned mask)
{
    unsigned short sr;
    int i, free_ = -1, r = -1;
    if (!fn || (mask != CORE_TIMER_STOP && (!mask || (mask & (mask - 1)))))
        return -1;                  /* one bit, as the kernel timer's */
    sr = irq_mask();
    for (i = 0; i < TIMERS; i++) {
        if (timers[i].fn == fn) {
            if (mask == CORE_TIMER_STOP)
                timers[i].fn = 0;
            else
                timers[i].mask = mask;
            r = 0;
            goto out;
        }
        if (!timers[i].fn && free_ < 0)
            free_ = i;
    }
    if (mask == CORE_TIMER_STOP)
        r = 0;
    else if (free_ >= 0) {
        timers[free_].mask = mask;
        timers[free_].fn = fn;
        r = 0;
    }
out:
    irq_restore(sr);
    return r;
}

/* ev_tick (native), before every mod: the posted calls, the timers due, then what came since the
 * last tick from other contexts (the USB level, the pattern) */
STD_FN void core_std_tick(void *ctrl)
{
    unsigned t, end = post_head;    /* calls posted meanwhile wait for the next tick */
    int i;
    (void)ctrl;
    while ((t = post_tail) != end) {
        void (*fn)(void *) = posts[t & (POSTS - 1)].fn;
        void *arg = posts[t & (POSTS - 1)].arg;
        post_tail = t + 1;
        fn(arg);
    }
    for (i = 0; i < TIMERS; i++) {
        void (*fn)(void) = timers[i].fn;
        if (fn && !(ticks & (timers[i].mask - 1)))
            fn();
    }
    ticks++;
    if (std_usb[0])
        usb_report();
    if (std_pattern[0])
        pattern_report();
}

/* ev_tick (native), after every mod's: a redraw asked since the last one */
STD_FN void core_std_tick_end(void *ctrl)
{
    if (redraw && ctrl) {
        redraw = 0;
        *((volatile uint8_t *)ctrl + CTRL_DIRTY) = 1;
    }
}

/* ============================= core_led_set =============================== */

/* the stock setter: state 2 lights the LED, 1 claims it dark; the Models' LEDs have no colour */
STD_FN void core_led_set(void *mgr, unsigned led, unsigned colour)
{
    (void)mgr;
    if (led < LED_FIRST || led >= LED_FIRST + LED_COUNT)
        return;
    fw_led_set(fw_leds(), (int32_t)led, colour ? 2 : 1, 0);
}

/* ============================= draw helpers =============================== */

/* fb is ev_draw's Bitmap, 128 x 64, whose own rows count from the bottom (y 0 the bottom row, as
 * fw_fill and fw_text take them). The helpers take rows from the top, clip to the frame and turn
 * each row into the Bitmap's (63 - y). */
#define FB_W 128
#define FB_H 64

/* a box from (x, y), w x h, in colour (1 set, 0 clear, -1 inverted) */
STD_FN static void box(void *fb, int x, int y, int w, int h, int32_t colour)
{
    int x1 = x + w - 1, y1 = y + h - 1;
    if (!fb || w <= 0 || h <= 0)
        return;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x1 >= FB_W)
        x1 = FB_W - 1;
    if (y1 >= FB_H)
        y1 = FB_H - 1;
    if (x > x1 || y > y1)
        return;
    fw_fill(fb, x, FB_H - 1 - y1, x1, FB_H - 1 - y, colour, 1);
}

STD_FN void core_fill(void *fb, int x, int y, int w, int h, int on)
{
    box(fb, x, y, w, h, on ? 1 : 0);
}

STD_FN void core_px(void *fb, int x, int y, int on)
{
    box(fb, x, y, 1, 1, on ? 1 : 0);
}

/* one row's runs of equal bits, each a fill */
STD_FN void core_blit(void *fb, int x, int y, int w, int h, const uint8_t *bits)
{
    int stride = (w + 7) / 8, r, c, start;
    if (!fb || !bits || w <= 0 || h <= 0)
        return;
    for (r = 0; r < h; r++) {
        const uint8_t *row = bits + r * stride;
        start = 0;
        for (c = 1; c <= w; c++) {
            int prev = (row[(c - 1) >> 3] >> (7 - ((c - 1) & 7))) & 1;
            if (c == w || ((row[c >> 3] >> (7 - (c & 7))) & 1) != prev) {
                box(fb, x + start, y + r, c - start, 1, prev);
                start = c;
            }
        }
    }
}

/* fw_font_small, made into a font object the first time (in the UI task, as ev_draw runs) */
STD_DATA static uint32_t font[2];
STD_DATA static uint8_t font_made;

#define FONT_H 9                    /* fw_font_small's box: 9 rows, its top row blank */
#define FONT_ADV 6                  /* its advance: 5 pixels and a gap */

STD_FN static int text_width(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += FONT_ADV;
    return w ? w - 1 : 0;
}

/* Every size draws in fw_font_small, the font core exports for both Models: TEXT_MEDIUM and
 * TEXT_LARGE come out as TEXT_SMALL. The box is cleared, the text drawn, and with TEXT_INVERT the
 * box inverted. Text whose box does not start inside the frame is not drawn. */
STD_FN int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    int w;
    if (!fb || !str || ((style >> 8) & 3) > 2)
        return 0;
    if (!font_made) {
        fw_font_make(font, fw_font_small);
        font_made = 1;
    }
    w = text_width(str);
    if ((style & 3) == TEXT_RIGHT)
        x -= w - 1;
    else if ((style & 3) == TEXT_CENTRE)
        x -= w / 2;
    box(fb, x, y, w, FONT_H, 0);
    if (w && x >= 0 && y >= 0 && x < FB_W && y + FONT_H <= FB_H)
        fw_text(fb, font, x, FB_H - FONT_H - y, 0, "%s", str);
    if (style & TEXT_INVERT)
        box(fb, x, y, w, FONT_H, -1);
    return w;
}

/* ============================ core_setting_add ============================ */

/* the row's select (stdfw.s's core_setting_add makes it): stock calls it with the functor's
 * address, whose first word is the mod's struct core_setting */
STD_FN void core_std_setting_select(const struct core_setting *const *f)
{
    const struct core_setting *s = f ? *f : 0;
    if (s && s->select)
        s->select(s);
}

/* the row's draw and change: nothing */
STD_FN int core_std_setting_none(void)
{
    return 0;
}
