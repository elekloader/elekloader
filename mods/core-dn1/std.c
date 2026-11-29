/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-dn1 5.6: the standard events (std1) over core's own events, and the helpers that go with them
 * (README, "Standard events (5.6)"; elekloader/sdk/include/std1.h, digitone-mk1/keys.h, leds.h, params.h,
 * ports.h, ui.h). No new site: mod.json's "std" map sends fifteen std events to native tables (the same
 * prototype or its first part) and the twelve below to tables of this file's, which core's own handlers of
 * native events (subscribed in mod.json) or core.s's .boot call with the arguments converted:
 *
 *   ev_boot        std_boot        .boot's BOOT_INIT call, before the OS: f(void)
 *   ev_key         std_key         ev_key (native), order 0: (key, flags), flags as std1's
 *   ev_enc         std_enc         ev_enc (native), order 0: encoders 1-8 as 0-7
 *   ev_usb         std_usb         ev_usb (native, may be interrupt level): reported at the next ev_tick,
 *                                  in the UI task, once per change
 *   ev_midi_in     std_midi_in     ev_midi_in (native): source 2/4 USB, 8/0x10 DIN as PORT_USB, PORT_DIN
 *   ev_sysex_in    std_sysex_in    ev_sysex (native), the same
 *   ev_midi_out    std_midi_out    ev_midi_out (native): port 2 USB, 3 DIN, 4 both, 1 the default as
 *                                  PORT_ANY
 *   ev_param_set   std_param_set   ev_param_set (native): the setter's commits to the sound (not to locks)
 *   ev_mute        std_mute        ev_mute (native): scope its where; a take is not honoured
 *   ev_view        std_view        ev_view (native): a push, and a page key's replace as a pop and a push
 *   ev_mode        std_mode        the editor state's GRID, LIVE and STEP REC bytes, compared each tick
 *   ev_pattern     std_pattern     the playing pattern (fw_pattern's index), compared each tick: pre 0
 *
 * and core_redraw, core_post, core_timer (run from core's first ev_tick handler, in the UI task),
 * core_setting_add (ev_settings' rows; stdui.s), core_px, core_fill, core_text, core_blit (ev_draw's
 * frame) and core_led_set (ev_key_leds' LedManager).
 */

#include <stdint.h>
#include <std1.h>
#include "digitone-mk1/keys.h"
#include "digitone-mk1/leds.h"
#include "digitone-mk1/params.h"
#include "digitone-mk1/ui.h"

/* Everything here is placed after the code and data of the files before it (all of the .run output's
 * input sections: the SDK's link script takes *(.sdata.*) last), so every symbol of 5.5 keeps its place. */
#define STD_FN __attribute__((section(".sdata.std.text")))
#define STD_DATA __attribute__((section(".sdata.std.data")))
#define STD_CONST __attribute__((section(".sdata.std.rodata")))

typedef void (*fn_void)(void);
typedef int (*fn_key)(unsigned key, unsigned flags);
typedef int (*fn_enc)(unsigned enc, int delta);
typedef void (*fn_u)(unsigned);
typedef int (*fn_midi)(const uint8_t *msg, unsigned len, unsigned port);
typedef void (*fn_set)(unsigned track, unsigned id, int32_t value);
typedef int (*fn_mute)(unsigned track, unsigned muted, unsigned scope);
typedef int (*fn_view)(int op, void *container, void *a, void *b);
typedef void (*fn_mode)(int mode, int old, int new_);
typedef int (*fn_pattern)(unsigned pre, unsigned pattern, unsigned how);

extern const fn_void std_boot[];
extern const fn_key std_key[];
extern const fn_enc std_enc[];
extern const fn_u std_usb[];
extern const fn_midi std_midi_in[];
extern const fn_midi std_sysex_in[];
extern const fn_midi std_midi_out[];
extern const fn_set std_param_set[];
extern const fn_mute std_mute[];
extern const fn_view std_view[];
extern const fn_mode std_mode[];
extern const fn_pattern std_pattern[];

/* fw.s's exports */
extern uint8_t *volatile fw_pattern;
extern uint8_t fw_patterns[];
extern void fw_fillrect(void *bmp, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t colour);
extern int32_t fw_textf(void *bmp, const void *font, int32_t x, int32_t y, int32_t maxlen, const char *fmt, ...);
extern const char fw_font5[];
extern const char fw_font_title[];

/* stdui.s: the editor state (its singleton's global), the LED setter */
extern uint8_t *volatile *const core_std_edit_state;
extern void core_std_led(void *mgr, int32_t led, int32_t state, int32_t colour);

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

/* ================================ ev_boot ================================= */

/* core.s's .boot, with BOOT_INIT: the mods' RAM image is in place and their .bss clear; the OS has not
 * started, so a handler calls no firmware */
STD_FN void core_boot_init(void)
{
    const fn_void *f;
    for (f = std_boot; *f; f++)
        (*f)();
}

/* ============================ ev_key, ev_enc ============================== */

/* KeyEvent: +12 the key's id (keys.h), +16 its flags: bit 0 down (kept on the held repeats), 1 FUNC, 2 double,
 * 3 held (repeat), 4 a tap's release, 5 and 6 long and very long holds. std1's are bit 0 PRESS, 1-3 the same,
 * 4 RELEASE: a release is bit 0 clear, whether or not stock calls it a tap (after a long hold it does not). */
#define EV_KEY 12
#define EV_FLAGS 16
#define DN_KEY_DOWN 0x01u
#define DN_KEY_SAME (KEY_FUNC | KEY_DOUBLE | KEY_REPEAT)

STD_FN int core_std_key(void *brain, void *ev)
{
    const fn_key *f;
    unsigned key, flags;
    (void)brain;
    if (!std_key[0] || !ev)
        return 0;
    key = *(const uint32_t *)((const uint8_t *)ev + EV_KEY);
    flags = *(const uint32_t *)((const uint8_t *)ev + EV_FLAGS);
    flags = (flags & DN_KEY_SAME) | ((flags & DN_KEY_DOWN) ? KEY_PRESS : KEY_RELEASE);
    for (f = std_key; *f; f++)
        if ((*f)(key, flags))
            return 1;
    return 0;
}

/* EncoderEvent: +12 the encoder, 1-8 for A-H; +16 the turn in the panel's counts (4 a detent), positive
 * clockwise. Others (the LEVEL/DATA knob's id is not confirmed) are not reported. */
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
    enc = *(const uint32_t *)((const uint8_t *)ev + EV_ENC) - 1u;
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
    if (len < 0)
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

STD_FN int core_std_sysex_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_sysex_in[0])
        return 0;
    return midi_run(std_sysex_in, msg, len, port_of_source(source));
}

/* the port switch 0x400edf32(len, buf, port), as its callers push them (the send API 0x400ee354 passes each
 * piece's length first; core3.h's ev_midi_out_fn names the first two the other way round): port 1 MIDI
 * CONFIG's own choice (not read: PORT_ANY), 2 USB, 3 DIN, 4 both */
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

/* ============================== ev_param_set ============================== */

/* 0x40020fc0(page, id, value, track, rec, lock), at its entry: with lock clear it writes value (8.8) into
 * the track's sound slot of id and sends it to the track's voices; with lock set into the held steps'
 * locks, which is not a set of the sound and not reported. */
STD_FN void core_std_param_set(void *page, int32_t id, int32_t value, int32_t track, int32_t rec, int32_t lock)
{
    const fn_set *f;
    (void)page;
    (void)rec;
    if (!std_param_set[0] || (lock & 0xff) || id < 0 || (uint32_t)track >= TRACK_COUNT)
        return;
    for (f = std_param_set; *f; f++)
        (*f)((unsigned)track, (unsigned)id, (int32_t)(int16_t)value);
}

/* ================================= ev_mute ================================= */

/* ev_mute (native) is an observer: the mute is set whatever a std handler returns */
STD_FN void core_std_mute(int32_t where, int32_t track, int32_t muted, int32_t row)
{
    const fn_mute *f;
    (void)row;
    if (!std_mute[0] || (uint32_t)track >= TRACK_COUNT)
        return;
    for (f = std_mute; *f; f++)
        (*f)((unsigned)track, muted ? 1u : 0u, (unsigned)where);
}

/* ================================= ev_view ================================= */

/* ev_view (native): push a = &the view's shared_ptr (its first word the view); replace (a page key) a =
 * &old, b = &new. The sweep core-dn1 calls "pop" carries no view and is not reported (README). Every
 * report is made; a std handler's return is not used. */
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

/* ================================= ev_usb ================================== */

static volatile uint8_t usb_now, usb_pending;
static uint8_t usb_last STD_DATA = 0xff;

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

/* ================================= ev_mode ================================= */

/* The editor state (one object, its singleton's global in stdui.s): +0x168 GRID REC, +0x169 LIVE REC,
 * +0x16a STEP REC, as its setters write them (0x400adca2, 0x400add52, 0x400add94; framework notes). */
static const uint16_t mode_at[MODE_COUNT] STD_CONST = {0, 0x168, 0x169, 0x16a};
static uint8_t mode_last[MODE_COUNT];
static uint8_t mode_seen;

STD_FN static void mode_poll(void)
{
    const uint8_t *st = *core_std_edit_state;
    int m;
    if (!st)
        return;
    for (m = MODE_GRID_REC; m < MODE_COUNT; m++) {
        uint8_t now = st[mode_at[m]];
        if (mode_seen && now != mode_last[m]) {
            const fn_mode *f;
            for (f = std_mode; *f; f++)
                (*f)(m, mode_last[m], now);
        }
        mode_last[m] = now;
    }
    mode_seen = 1;
}

/* =============================== ev_pattern ================================ */

/* fw_pattern is one of fw_patterns' 128, PATTERN_SIZE apart: its index is the playing pattern */
#define PATTERN_SIZE 0x1611du
static unsigned pattern_last STD_DATA = 0x100u;

STD_FN static unsigned pattern_now(void)
{
    const uint8_t *p = fw_pattern;
    uint32_t off;
    if (!p || p < fw_patterns)
        return PATTERN_NONE;
    off = (uint32_t)(p - fw_patterns);
    if (off % PATTERN_SIZE || off / PATTERN_SIZE >= 128)
        return PATTERN_NONE;
    return off / PATTERN_SIZE;
}

STD_FN static void pattern_poll(void)
{
    unsigned now = pattern_now();
    const fn_pattern *f;
    if (now == PATTERN_NONE)
        return;
    if (pattern_last <= 0xffu && now != pattern_last)
        for (f = std_pattern; *f; f++)
            if ((*f)(0, now, PATTERN_CHANGED))
                break;
    pattern_last = now;
}

/* ============================ core_redraw ================================= */

#define CTRL_DIRTY 0x20                 /* the view controller's "compose again" byte (core.s's ev_tick) */
static volatile int redraw;

STD_FN void core_redraw(void)
{
    redraw = 1;
}

/* ===================== core_post and core_timer =========================== */

/* Both run from core's first ev_tick handler, in the UI task, at CORE_TICK_HZ. core_timer keeps the kernel
 * soft timer's mask: one bit, 1 << k, runs fn every 2^k ticks. */
#define POSTS 32                        /* a power of two */
#define TIMERS 16

static struct { void (*fn)(void *); void *arg; } posts[POSTS];
static volatile unsigned post_head, post_tail;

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

static struct { void (*fn)(void); unsigned mask; } timers[TIMERS];
static unsigned ticks;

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

/* ev_tick (native), before every mod: ev_usb's report, the posted calls, the timers due, the modes and the
 * pattern */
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
    if (std_mode[0])
        mode_poll();
    if (std_pattern[0])
        pattern_poll();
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

/* A SETTINGS row as core_additem builds one (settings.s): a 0x54-byte MenuItem from rows.s's pool (the heap
 * past its eight), with four std::function objects whose payload, their first word, is the mod's struct
 * core_setting. Stock calls each with the functor's address first. The label is stdui.s's (it returns a
 * std::string); select calls the row's select and asks for a frame; draw and change do nothing. */
struct fn { const void *payload[2]; uint32_t mgr; const void *invoke; };

extern const uint32_t core_std_fn_mgr;          /* stdui.s: FN_MGR */
extern void core_setting_label(void);           /* stdui.s */
extern void core_std_item_ctor(void *it, void *label, void *select, void *draw, void *change, int32_t id,
                               int32_t step);  /* stdui.s: ITEM_CTOR */
extern uint32_t core_row_new(uint32_t size);    /* rows.s */
extern void core_row_add(void *menu, void *item);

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
    struct fn l = {{s, 0}, core_std_fn_mgr, (const void *)core_setting_label};
    struct fn c = {{s, 0}, core_std_fn_mgr, (const void *)setting_select};
    struct fn d = {{0, 0}, core_std_fn_mgr, (const void *)setting_nothing};
    struct fn h = {{menu, 0}, core_std_fn_mgr, (const void *)setting_nothing};
    void *it;
    if (!menu || !s || !s->name)
        return;
    it = (void *)core_row_new(0x54);
    if (!it)
        return;
    core_std_item_ctor(it, &l, &c, &d, &h, -1, 8);
    core_row_add(menu, it);
}

/* ============================== core_led_set =============================== */

/* the LedManager's setter 0x40016e62(mgr, led, state, colour), the same in 1.43 and 1.44: state 0 leaves
 * the LED to a later setter (the stock view), 1 claims it dark, 2 lit in colour (a palette index) */
STD_FN void core_led_set(void *mgr, unsigned led, unsigned colour)
{
    if (!mgr || led < LED_FIRST || led > LED_LAST)
        return;
    colour &= 0xffu;
    core_std_led(mgr, (int32_t)led, colour == LED_OFF ? 1 : 2, (int32_t)colour);
}

/* ============================= draw helpers =============================== */

/* fb is ev_draw's Bitmap: +4 its width, +8 its height (128 x 64), rows from the bottom. fw_fillrect takes
 * x0, y0, x1, y1 inclusive in those rows and clips; colour 1 sets, 0 clears, -1 inverts. */
#define BMP_W(b) (*(const int32_t *)((const uint8_t *)(b) + 4))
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

/* The firmware's fonts (fw_textf's): +4 the ascent << 16 | the height in rows, +8 each character's width
 * (a signed byte); fw_textf (0x400ddb68) puts a character's rows from its y less the ascent up, and moves
 * on by its width + 1. TEXT_SMALL fw_font5 (3 x 5), TEXT_MEDIUM fw_font_title (6 rows, upper and lower
 * case); no larger font is known, so TEXT_LARGE draws as TEXT_MEDIUM. */
#define TEXT_MAX 60                     /* fw_textf formats into 128 bytes */

static const char *const text_fonts[3] STD_CONST = {fw_font5, fw_font_title, fw_font_title};
static const char text_fmt[3] STD_CONST = "%s";

STD_FN static int text_width(const char *font, const char *s)
{
    const int8_t *wt = *(const int8_t *const *)(font + 8);
    int w = 0;
    for (; *s; s++)
        w += wt[(uint8_t)*s] + 1;
    return w ? w - 1 : 0;
}

STD_FN int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    unsigned size = (style >> 8) & 3;
    const char *font;
    char buf[TEXT_MAX + 1];
    int w, i, h, asc;
    uint32_t hd;
    if (!fb || !str || size > 2)
        return 0;
    for (i = 0; i < TEXT_MAX && str[i]; i++)
        buf[i] = str[i];
    buf[i] = 0;
    font = text_fonts[size];
    hd = *(const uint32_t *)(font + 4);
    h = (int)(hd & 0xffff);
    asc = (int)(hd >> 16);
    w = text_width(font, buf);
    if ((style & 3) == TEXT_RIGHT)
        x -= w - 1;
    else if ((style & 3) == TEXT_CENTRE)
        x -= w / 2;
    fill(fb, x, y, w, h, 0);
    fw_textf(fb, font, x, BMP_H(fb) - y - h + asc, -1, text_fmt, buf);
    if (style & TEXT_INVERT)
        fill(fb, x, y, w, h, -1);
    return w;
}
