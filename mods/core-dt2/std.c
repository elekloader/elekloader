/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-dt2 1.3 and core-dn2 0.6 (Digitakt II 1.17, Digitone II 1.12): the standard events (std1) over
 * core's own events, and the helpers that go with them (README, "Standard events (1.3)";
 * elekloader/sdk/include/std1.h and each device's keys.h, leds.h, params.h, ports.h, ui.h). Both
 * cores build it, core-dn2 with -DCORE_DN2. The Digitone mk1 core 5.6's std.c: the IIs' framework is
 * that one's (the same KeyEvent, Bitmap, MenuItem and LED setter). mod.json's "std" map sends
 * ev_boot_done (ev_boot_ui), ev_idle, ev_tick, ev_crash, ev_draw, ev_key_leds, ev_settings,
 * ev_midi_cc, ev_midi_pc, ev_seq_tick and ev_voice_start (ev_voice_on), and on the Digitone II
 * ev_voice_end (ev_voice_free), to core's native tables (the same prototype, or its first part); the
 * ones below are thunks, a handler of core's on a native event that calls a std table with the
 * arguments converted:
 *
 *   ev_key         std_key         ev_key: (key, flags), flags as std1's
 *   ev_enc         std_enc         ev_enc: encoders A-H (1-8) as 0-7
 *   ev_usb         std_usb         ev_usb (maybe interrupt level): reported at the next ev_tick, in the
 *                                  UI task, once per change
 *   ev_midi_in     std_midi_in     ev_midi_in: source 2/4 USB, 8/0x10 DIN as PORT_USB, PORT_DIN
 *   ev_sysex_in    std_sysex_in    ev_sysex (an observer: a take is not honoured), the same
 *   ev_midi_out    std_midi_out    ev_midi_out: port 2 USB, 3 DIN, 4 both, 1 the default as PORT_ANY
 *   ev_mute        std_mute        ev_mute: the global mute; a take is not honoured
 *   ev_view        std_view        ev_view: a push, and a page key's replace as a pop and a push
 *   ev_project     std_project     ev_project_new, ev_project_loaded and ev_boot_ui
 *
 * and core_redraw, core_post, core_timer (run from core's first ev_tick handler, in the UI task),
 * core_setting_add (ev_settings' rows; stdui.s), core_px, core_fill, core_text, core_blit (ev_draw's
 * frame) and core_led_set (ev_key_leds' LED manager).
 *
 * Everything here is in .sdata.std.*, which the SDK's link script takes last of all, so every symbol,
 * all code and all data of 1.2 (0.5) keep their places; .bss is not used. */

#include <stdint.h>
#include <std1.h>
#ifdef CORE_DN2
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

#define STD_FN __attribute__((section(".sdata.std.text")))
#define STD_DATA __attribute__((section(".sdata.std.data")))
#define STD_CONST __attribute__((section(".sdata.std.rodata")))

typedef int (*fn_key)(unsigned key, unsigned flags);
typedef int (*fn_enc)(unsigned enc, int delta);
typedef void (*fn_u)(unsigned);
typedef int (*fn_midi)(const uint8_t *msg, unsigned len, unsigned port);
typedef int (*fn_mute)(unsigned track, unsigned muted, unsigned scope);
typedef int (*fn_view)(int op, void *container, void *a, void *b);
typedef void (*fn_project)(int how, unsigned dropped);

extern const fn_key std_key[];
extern const fn_enc std_enc[];
extern const fn_u std_usb[];
extern const fn_midi std_midi_in[];
extern const fn_midi std_sysex_in[];
extern const fn_midi std_midi_out[];
extern const fn_mute std_mute[];
extern const fn_view std_view[];
extern const fn_project std_project[];

/* fw.s's exports */
extern void fw_fillrect(void *bmp, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t colour);
extern int32_t fw_textf(void *bmp, const void *font, int32_t x, int32_t y, int32_t flags, const char *fmt, ...);
extern const char fw_font5[];

/* stdui.s */
extern void core_std_led(void *mgr, int32_t led, int32_t state, int32_t colour);
extern void core_std_addrow(void *menu, const void *const *cbs, const void *payload);
extern void core_setting_label(void);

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

/* ============================ ev_key, ev_enc ============================== */

/* KeyEvent (its constructor 0x40114904 / 0x40116278): +12 the key's id (keys.h), +16 its flags. The
 * firmware's accessors read bit 0 (down, kept on the held repeats; its release test is bit 0 clear),
 * 1, 2, 3 (held: a press is bit 0 without bit 3), 4, 5 and 6, as the Digitone mk1's, whose measured
 * meanings are std1's: 1 FUNC, 2 double, 3 repeat. A release is bit 0 clear. */
#define EV_KEY 12
#define EV_FLAGS 16
#define MK2_KEY_DOWN 0x01u
#define MK2_KEY_SAME (KEY_FUNC | KEY_DOUBLE | KEY_REPEAT)

STD_FN int core_std_key(void *brain, void *ev)
{
    const fn_key *f;
    unsigned key, flags;
    (void)brain;
    if (!std_key[0] || !ev)
        return 0;
    key = *(const uint32_t *)((const uint8_t *)ev + EV_KEY);
    flags = *(const uint32_t *)((const uint8_t *)ev + EV_FLAGS);
    flags = (flags & MK2_KEY_SAME) | ((flags & MK2_KEY_DOWN) ? KEY_PRESS : KEY_RELEASE);
    for (f = std_key; *f; f++)
        if ((*f)(key, flags))
            return 1;
    return 0;
}

/* EncoderEvent (its constructor 0x401119b8 on the Digitakt II): +12 the encoder, 1-8 for A-H, 9
 * LEVEL/DATA; +16 the turn in detents, positive clockwise. LEVEL/DATA is not reported. */
#define EV_ENC 12
#define EV_DELTA 16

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

/* ================================== MIDI =================================== */

/* the MIDI task's source: 8 or 0x10 DIN, 2 or 4 USB */
STD_FN static unsigned port_of_source(int32_t source)
{
    if (source & 0x18)
        return PORT_DIN;
    if (source & 0x06)
        return PORT_USB;
    return PORT_ANY;
}

STD_FN static int midi_run(const fn_midi *f, const uint8_t *msg, int32_t len, unsigned port)
{
    if (!msg || len <= 0)
        return 0;
    for (; *f; f++)
        if ((*f)(msg, (unsigned)len, port))
            return 1;
    return 0;
}

STD_FN int core_std_midi_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_midi_in[0])
        return 0;
    return midi_run(std_midi_in, msg, len, port_of_source(source));
}

/* ev_sysex (native) is an observer: the message goes on to the stock whatever a std handler returns */
STD_FN void core_std_sysex_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (std_sysex_in[0])
        (void)midi_run(std_sysex_in, msg, len, port_of_source(source));
}

/* the port switch (len, buf, port), as its callers push them */
STD_FN __attribute__((optimize("no-tree-switch-conversion"))) int core_std_midi_out(int32_t len, const uint8_t *buf, int32_t port)
{
    unsigned p;
    if (!std_midi_out[0])
        return 0;
    if (port == 2)                      /* no table: it would be in .rodata */
        p = PORT_USB;
    else if (port == 3)
        p = PORT_DIN;
    else if (port == 4)
        p = PORT_DIN | PORT_USB;
    else
        p = PORT_ANY;
    return midi_run(std_midi_out, buf, len, p);
}

/* ================================= ev_mute ================================= */

/* ev_mute (native): (this, track, muted: the low byte), before the change, which it cannot stop */
STD_FN void core_std_mute(void *self, int32_t track, int32_t muted)
{
    const fn_mute *f;
    (void)self;
    if (!std_mute[0] || (uint32_t)track >= TRACK_COUNT)
        return;
    for (f = std_mute; *f; f++)
        (*f)((unsigned)track, (muted & 0xff) ? 1u : 0u, MUTE_SCOPE_GLOBAL);
}

/* ================================= ev_view ================================= */

/* ev_view (native): push a = &the view's shared_ptr (its first word the view); replace (a page key) a =
 * &old, b = &new. The pop carries no view and is not reported. Every report is made; a std handler's
 * return is not used. */
STD_FN static void view_report(int op, void *container, void *view)
{
    const fn_view *f;
    if (!view)
        return;
    for (f = std_view; *f; f++)
        (*f)(op, container, view, 0);
}

STD_FN void core_std_view(int32_t op, void *container, void *a, void *b)
{
    if (!std_view[0])
        return;
    if (op == 0 && a)
        view_report(VIEW_PUSH, container, *(void **)a);
    else if (op == 1 && a && b) {
        view_report(VIEW_POP, container, *(void **)a);
        view_report(VIEW_PUSH, container, *(void **)b);
    }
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

/* ev_project_loaded (native): err 0 is LOAD OK */
STD_FN void core_std_project_loaded(int32_t slot, int32_t err)
{
    (void)slot;
    if (!err)
        project_report(CORE_PROJECT_LOADED);
}

/* ev_boot_ui (native): the init task loaded the working project; when no ev_project came for it, it is
 * reported here, once */
STD_FN void core_std_boot_ui(void)
{
    if (!project_seen)
        project_report(CORE_PROJECT_LOADED);
}

/* ================================= ev_usb ================================== */

STD_DATA static volatile uint8_t usb_now, usb_pending;
STD_DATA static uint8_t usb_last = 0xff;

STD_FN void core_std_usb(int32_t configured)
{
    usb_now = configured ? 1 : 0;
    usb_pending = 1;
}

STD_FN static void usb_report(void)
{
    const fn_u *f;
    unsigned now;
    usb_pending = 0;
    now = usb_now;
    if (now == usb_last)
        return;
    usb_last = (uint8_t)now;
    for (f = std_usb; *f; f++)
        (*f)(now);
}

/* ============================ core_redraw ================================= */

#define CTRL_DIRTY 0x20                 /* the view controller's "compose again" byte (core.s's ev_tick) */
STD_DATA static volatile int redraw;

STD_FN void core_redraw(void)
{
    redraw = 1;
}

/* ===================== core_post and core_timer =========================== */

/* Both run from core's first ev_tick handler, in the UI task, at CORE_TICK_HZ. core_timer keeps the kernel
 * soft timer's mask: one bit, 1 << k, runs fn every 2^k ticks. */
#define POSTS 32                        /* a power of two */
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
        return -1;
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

/* ev_tick (native), before every mod: ev_usb's report, the posted calls, the timers due */
STD_FN void core_std_tick(void *ctrl)
{
    unsigned t, end = post_head;        /* calls posted meanwhile wait for the next tick */
    int i;
    (void)ctrl;
    if (usb_pending && std_usb[0])
        usb_report();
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
}

/* ev_tick (native), after every mod: a redraw asked for since the last one */
STD_FN void core_std_tick_end(void *ctrl)
{
    if (redraw && ctrl) {
        redraw = 0;
        *((volatile uint8_t *)ctrl + CTRL_DIRTY) = 1;
    }
}

/* ============================ core_setting_add ============================ */

/* A SETTINGS row as core_additem builds one (settings.s): the firmware's MenuItem with four
 * std::function objects whose payload, their first word, is the mod's struct core_setting; stock calls
 * each with the functor's storage first. The label is stdui.s's (it returns a std::string); select
 * calls the row's select and asks for a frame; draw and change do nothing. */
STD_FN static void setting_select(const struct core_setting *const *f)
{
    const struct core_setting *s = *f;
    if (s && s->select)
        s->select(s);
    core_redraw();
}

STD_FN static void setting_nothing(void)
{
}

STD_FN void core_setting_add(void *menu, const struct core_setting *s)
{
    const void *cbs[4];
    if (!menu || !s || !s->name)
        return;
    cbs[0] = (const void *)core_setting_label;
    cbs[1] = (const void *)setting_select;
    cbs[2] = (const void *)setting_nothing;
    cbs[3] = (const void *)setting_nothing;
    core_std_addrow(menu, cbs, s);
}

/* ============================== core_led_set =============================== */

STD_FN void core_led_set(void *mgr, unsigned led, unsigned colour)
{
    if (!mgr || led < LED_FIRST || led > LED_LAST)
        return;
    colour &= 0xffu;
    core_std_led(mgr, (int32_t)led, colour == LED_OFF ? 1 : 2, (int32_t)colour);
}

/* ============================= draw helpers =============================== */

/* fb is ev_draw's Bitmap: +4 its width, +8 its height (128 x 64), rows from the bottom, as the Digitone
 * mk1's. fw_fillrect takes x0, y0, x1, y1 inclusive in those rows and clips; colour 1 sets, 0 clears,
 * -1 inverts. */
#define BMP_H(b) (*(const int32_t *)((const uint8_t *)(b) + 8))

STD_FN static void fill(void *fb, int x, int y, int w, int h, int colour)
{
    int fh;
    if (!fb || w <= 0 || h <= 0)
        return;
    fh = BMP_H(fb);
    fw_fillrect(fb, x, fh - y - h, x + w - 1, fh - 1 - y, colour);
}

STD_FN void core_fill(void *fb, int x, int y, int w, int h, int on)
{
    fill(fb, x, y, w, h, on ? 1 : 0);
}

STD_FN void core_px(void *fb, int x, int y, int on)
{
    fill(fb, x, y, 1, 1, on ? 1 : 0);
}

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
                fill(fb, x + start, y + r, c - start, 1, prev);
                start = c;
            }
        }
    }
}

/* fw_textf(bmp, font, x, y, flags, fmt, ...) draws from its y up, in the Bitmap's rows (from the bottom),
 * and returns the text's width. Its flags (read in 0x40113dc8 on the Digitakt II): 2 centre (x less half
 * the width), 4 right-align (x less the width), 8 invert the box after, 16 clear the box first; the box
 * is the text's, one pixel wider on each side. The font's height is the halfword at +6 of the record its
 * second word points to (0x4011480e reads it so). Every size draws in fw_font5: no larger font is exported
 * yet. */
#define TEXT_MAX 60                     /* fw_textf formats into 128 bytes */
#define TF_CENTRE 2
#define TF_RIGHT 4
#define TF_INVERT 8
#define TF_CLEAR 16

static const char text_fmt[3] STD_CONST = "%s";

STD_FN int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    unsigned size = (style >> 8) & 3;
    const char *font = fw_font5;
    char buf[TEXT_MAX + 1];
    int i, h, flags = TF_CLEAR;
    if (!fb || !str || size > 2)
        return 0;
    for (i = 0; i < TEXT_MAX && str[i]; i++)
        buf[i] = str[i];
    buf[i] = 0;
    h = *(const uint16_t *)(*(const uint8_t *const *)(font + 4) + 6);
    if ((style & 3) == TEXT_RIGHT) {
        flags |= TF_RIGHT;
        x += 1;                         /* std1's x is the last column; the firmware's one past it */
    } else if ((style & 3) == TEXT_CENTRE)
        flags |= TF_CENTRE;
    if (style & TEXT_INVERT)
        flags |= TF_INVERT;
    return fw_textf(fb, font, x, BMP_H(fb) - y - h, flags, text_fmt, buf);
}
