/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core 5.1 (Digitakt mk1): the standard events (std1) over core's own events, and the helpers
 * that go with them (README, "Standard events (5.1)"; elekloader/sdk/include/std1.h,
 * digitakt-mk1/keys.h, leds.h, params.h, ports.h, ui.h). No new site: mod.json's "std" map sends
 * ev_boot_done (ev_boot_ui), ev_idle, ev_tick, ev_crash, ev_draw, ev_key_leds, ev_settings,
 * ev_view, ev_midi_cc, ev_midi_pc, ev_seq_tick, ev_render_in and ev_voice_start (ev_voice_on) to
 * core's native tables (the same prototype, or its first part); the ones below are thunks, a
 * handler of core's on a native event that calls a std table with the arguments converted:
 *
 *   ev_key         std_key, on ev_key: f(key, flags)
 *   ev_enc         std_enc, on ev_enc: f(enc, delta)
 *   ev_usb         std_usb, on ev_usb (which may come at interrupt level): the level, reported
 *                  at the next tick in the UI task when it changed, and once at the first
 *   ev_mode        std_mode, on ev_song_mode: MODE_SONG, when it changes
 *   ev_pattern     std_pattern, on ev_pattern_switch (the sequencer's tick, or the UI task): pre
 *                  0, the pattern, reported at the next tick in the UI task
 *   ev_mute        std_mute, on ev_mute: (track, muted, scope)
 *   ev_clip        std_clip, on ev_clip_op: pre 1, the op as a struct core_clip
 *   ev_project     std_project, on ev_project_new, ev_project_loaded and ev_boot_ui
 *   ev_midi_in     std_midi_in, on ev_midi_in: the source as a PORT_*
 *   ev_sysex_in    std_sysex_in, on ev_sysex: the same
 *   ev_midi_out    std_midi_out, on ev_midi_out: the port as the stock resolves it (stdfw.s)
 *
 * ev_view, ev_mute and ev_clip run before the change and cannot stop it on the Digitakt: their
 * handlers' return values are not used (ui.h). core_redraw, core_post and core_timer run from
 * core's own ev_tick handlers, in the UI task; core_setting_add (stdfw.s) for ev_settings;
 * core_px, core_fill, core_text and core_blit for ev_draw; core_led_set for ev_key_leds. The
 * Rytm's std.c and ui.c (core-ar2 0.17) are the model.
 */

#include <stdint.h>
#include <std1.h>
#include "digitakt-mk1/core3.h"
#include "digitakt-mk1/keys.h"
#include "digitakt-mk1/leds.h"
#include "digitakt-mk1/params.h"
#include "digitakt-mk1/ports.h"
#include "digitakt-mk1/ui.h"

typedef int (*fn_key)(unsigned key, unsigned flags);
typedef int (*fn_enc)(unsigned enc, int delta);
typedef void (*fn_u)(unsigned);
typedef void (*fn_mode)(int, int, int);
typedef int (*fn_pattern)(unsigned, unsigned, unsigned);
typedef int (*fn_mute)(unsigned, unsigned, unsigned);
typedef int (*fn_clip)(unsigned, const struct core_clip *);
typedef void (*fn_project)(int, unsigned);
typedef int (*fn_msg)(const uint8_t *msg, unsigned len, unsigned port);

extern const fn_key std_key[];
extern const fn_enc std_enc[];
extern const fn_u std_usb[];
extern const fn_mode std_mode[];
extern const fn_pattern std_pattern[];
extern const fn_mute std_mute[];
extern const fn_clip std_clip[];
extern const fn_project std_project[];
extern const fn_msg std_midi_in[];
extern const fn_msg std_sysex_in[];
extern const fn_msg std_midi_out[];

unsigned core_std_out_port(int32_t port);          /* stdfw.s */

/* the view controller's "compose again" byte (core.s's ev_tick reads it) */
#define CTRL_DIRTY 0x20
/* KeyEvent: +12 the key, +16 its flags; EncoderEvent: +12 the encoder (1..8 A..H, 9 LEVEL /
 * DATA), +16 the turn (notes: dt1-re/G2-input.md) */
#define EV_KEY 12
#define EV_FLAGS 16
#define EV_ENC 12
#define EV_DELTA 16

static unsigned short irq_mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

static void irq_restore(unsigned short sr)
{
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

/* the UI task is up (ev_boot_ui ran) */
static volatile uint8_t booted;

/* ================================ ev_key ================================== */

/* The Digitakt's KeyEvent flags (+16), as the panel driver sets them: bit 0 down, 1 FUNC held, 2
 * double, 3 held (the repeat), 4 a tap's release, 5 long, 6 very long; a release is 0x10, 0x12
 * under FUNC, or 0 after a long hold. Bits 1..3 are std1's; anything without bit 0, or with 0x10,
 * is std1's KEY_RELEASE. */
#define DT_KEY_DOWN 0x01u
#define DT_KEY_UP 0x10u
#define DT_KEY_SAME (KEY_FUNC | KEY_DOUBLE | KEY_REPEAT)

/* ev_key (native), order 2 (after the Mod Menu's 1): the std handlers, in their own order; the
 * first nonzero takes the key from every later handler and from the stock */
int core_std_key(void *brain, void *ev)
{
    const fn_key *f;
    unsigned key, flags;
    (void)brain;
    if (!std_key[0] || !ev)
        return 0;
    key = *(const uint32_t *)((const uint8_t *)ev + EV_KEY);
    flags = *(const uint32_t *)((const uint8_t *)ev + EV_FLAGS);
    flags = (flags & DT_KEY_SAME)
            | ((flags & DT_KEY_DOWN) && !(flags & DT_KEY_UP) ? KEY_PRESS : KEY_RELEASE);
    for (f = std_key; *f; f++)
        if ((*f)(key, flags))
            return 1;
    return 0;
}

/* ================================ ev_enc ================================== */

/* ev_enc (native), order 2: encoder 1..9 as 0..8 (ENC_A .. ENC_LEVEL), the turn as the driver sent
 * it; the first nonzero takes the turn from every later handler and from the stock */
int core_std_enc(void *brain, void *ev)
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

/* ================================ ev_usb ================================== */

/* core 5.0's ev_usb comes from the USB stack's callback, maybe at interrupt level: the level is
 * kept here and reported at the next tick, in the UI task, when it differs from the last report
 * (the first tick reports the level then) */
static volatile uint8_t usb_level;
static uint8_t usb_last = 0xffu;

void core_std_usb(int32_t configured)
{
    usb_level = configured ? 1u : 0u;
}

static void usb_report(void)
{
    const fn_u *f;
    unsigned now = usb_level;
    if (now == usb_last)
        return;
    usb_last = (uint8_t)now;
    for (f = std_usb; *f; f++)
        (*f)(now);
}

/* ================================ ev_mode ================================= */

static uint8_t song_on;

/* ev_song_mode (native): on 1 or 0, the UI task */
void core_std_song_mode(int32_t on)
{
    const fn_mode *f;
    int now = on ? 1 : 0, old = song_on;
    if (now == old)
        return;
    song_on = (uint8_t)now;
    for (f = std_mode; *f; f++)
        (*f)(MODE_SONG, old, now);
}

/* =============================== ev_pattern =============================== */

/* ev_pattern_switch (native) gets the sequencer's object; the pattern it takes up is the long at
 * +0x1ec64 (the program change it sends, & 0x7f; 1.53 and 1.54). From the tick it is interrupt
 * level, so the number is kept and reported at the next tick, when it differs from the last. */
#define SEQ_PATTERN 0x1ec64
static volatile int16_t pattern_new = -1;
static int16_t pattern_last = -1;

void core_std_pattern_switch(void *seq)
{
    if (!std_pattern[0] || !seq)
        return;
    pattern_new = (int16_t)(*(const volatile uint32_t *)((const uint8_t *)seq + SEQ_PATTERN) & 0x7fu);
}

static void pattern_report(void)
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

/* ev_mute (native): where (MUTE_SCOPE_*), track 0..15, muted, row; before the change, which it
 * cannot stop */
void core_std_mute(int32_t where, int32_t track, int32_t muted, int32_t row)
{
    const fn_mute *f;
    (void)row;
    if (!std_mute[0] || (uint32_t)track >= TRACK_FX)
        return;
    for (f = std_mute; *f; f++)
        (*f)((unsigned)track, muted ? 1u : 0u, (unsigned)where);
}

/* ================================ ev_clip ================================= */

/* ev_clip_op (native): op 0..2 copy, paste, clear on the pattern; 3..5 the same on a track's
 * sound, b the track. Before the op, which it cannot stop: pre 1 only. */
void core_std_clip(int32_t op, void *a, int32_t b)
{
    const fn_clip *f;
    struct core_clip k;
    (void)a;
    if (!std_clip[0] || !booted || (uint32_t)op > 5)
        return;
    k.kind = op < 3 ? CLIP_PATTERN : CLIP_SOUND;
    k.op = (uint8_t)(op % 3);
    k.track = op >= 3 && (uint32_t)b < TRACK_COUNT ? (uint8_t)b : CLIP_NONE;
    k.slot = CLIP_NONE;
    for (f = std_clip; *f; f++)
        (*f)(1, &k);
}

/* =============================== ev_project =============================== */

static uint8_t project_seen;

static void project_report(int how)
{
    const fn_project *f;
    project_seen = 1;
    for (f = std_project; *f; f++)
        (*f)(how, 0);
}

/* ev_project_new (native): the working project was made a new one */
void core_std_project_new(void *project)
{
    (void)project;
    project_report(CORE_PROJECT_NEW);
}

/* ev_project_loaded (native): err 0 is LOAD OK */
void core_std_project_loaded(int32_t slot, int32_t err)
{
    (void)slot;
    if (!err)
        project_report(CORE_PROJECT_LOADED);
}

/* ev_boot_ui (native): the init task loaded the working project; when no ev_project came for it,
 * it is reported here, once */
void core_std_boot_ui(void)
{
    booted = 1;
    if (!project_seen)
        project_report(CORE_PROJECT_LOADED);
}

/* ================================ MIDI =================================== */

/* the MIDI task's source: 8 DIN, 2 or 4 USB (ports.h) */
static unsigned in_port(int32_t source)
{
    if (source & 0x18)
        return PORT_DIN;
    if (source & 0x06)
        return PORT_USB;
    return 0;
}

static int run_msg(const fn_msg *f, const uint8_t *msg, unsigned len, unsigned port)
{
    for (; *f; f++)
        if ((*f)(msg, len, port))
            return 1;
    return 0;
}

/* ev_midi_in (native): every message the MIDI task dispatches */
int core_std_midi_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_midi_in[0] || !msg || len <= 0)
        return 0;
    return run_msg(std_midi_in, msg, (unsigned)len, in_port(source));
}

/* ev_sysex (native): each whole SysEx message */
int core_std_sysex_in(const uint8_t *msg, int32_t len, int32_t source)
{
    if (!std_sysex_in[0] || !msg || len <= 0)
        return 0;
    return run_msg(std_sysex_in, msg, (unsigned)len, in_port(source));
}

/* ev_midi_out (native): each message, SysEx piece or real-time byte (port -1) the sender sends;
 * one the stock would not send is not reported */
int core_std_midi_out(const uint8_t *buf, int32_t len, int32_t port)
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

static volatile int redraw;

void core_redraw(void)
{
    redraw = 1;
}

/* ===================== core_post and core_timer =========================== */

/* Both run from core's first ev_tick handler (the UI task, CORE_TICK_HZ), as on the Rytm and the
 * A4. core_timer takes the kernel timer's mask: one bit, 1 << k, runs fn every 2^k ticks. */
#define POSTS 32                    /* a power of two */
#define TIMERS 16

static struct { void (*fn)(void *); void *arg; } posts[POSTS];
static volatile unsigned post_head, post_tail;

int core_post(void (*fn)(void *), void *arg)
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

int core_timer(void (*fn)(void), unsigned mask)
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
void core_std_tick(void *ctrl)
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
void core_std_tick_end(void *ctrl)
{
    if (redraw && ctrl) {
        redraw = 0;
        *((volatile uint8_t *)ctrl + CTRL_DIRTY) = 1;
    }
}

/* ============================= core_led_set =============================== */

void core_led_set(void *mgr, unsigned led, unsigned colour)
{
    (void)mgr;
    if (led >= LED_COUNT)
        return;
    fw_led_set((void *)fw_leds(), (int32_t)led, 2, (int32_t)(colour & 0xffu));
}

/* ============================= draw helpers =============================== */

/* fb is ev_draw's Bitmap, 128 x 64, whose own rows count from the bottom (y 0 the bottom row, as
 * fw_fillrect and fw_textf take them). The helpers take rows from the top, clip to the frame and
 * turn each row into the Bitmap's (63 - y). */
#define FB_W 128
#define FB_H 64
#define FONT_H 5                    /* fw_font5: 5 rows */

/* a box from (x, y), w x h, in colour (1 set, 0 clear, -1 inverted) */
static void box(void *fb, int x, int y, int w, int h, int32_t colour)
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
    fw_fillrect(fb, x, FB_H - 1 - y1, x1, FB_H - 1 - y, colour);
}

void core_fill(void *fb, int x, int y, int w, int h, int on)
{
    box(fb, x, y, w, h, on ? 1 : 0);
}

void core_px(void *fb, int x, int y, int on)
{
    box(fb, x, y, 1, 1, on ? 1 : 0);
}

/* one row's runs of equal bits, each a fill */
void core_blit(void *fb, int x, int y, int w, int h, const uint8_t *bits)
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

/* fw_font5's width: 4 pixels a character, 3 a space, less the gap after the last (menu.s) */
static int text_width(const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += *s == ' ' ? 3 : 4;
    return w ? w - 1 : 0;
}

/* Every size draws in fw_font5, the only font core exports so far (5 rows): TEXT_MEDIUM and
 * TEXT_LARGE come out as TEXT_SMALL. The box is cleared, the text drawn, and with TEXT_INVERT the
 * box inverted. Text whose box does not start inside the frame is not drawn. */
int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    int w;
    if (!fb || !str || ((style >> 8) & 3) > 2)
        return 0;
    w = text_width(str);
    if ((style & 3) == TEXT_RIGHT)
        x -= w - 1;
    else if ((style & 3) == TEXT_CENTRE)
        x -= w / 2;
    box(fb, x, y, w, FONT_H, 0);
    if (w && x >= 0 && y >= 0 && x < FB_W && y + FONT_H <= FB_H)
        fw_textf(fb, fw_font5, x, FB_H - FONT_H - y, -1, "%s", str);
    if (style & TEXT_INVERT)
        box(fb, x, y, w, FONT_H, -1);
    return w;
}

/* ============================ core_setting_add ============================ */

/* the row's select (stdfw.s's core_setting_add makes it): stock calls it with the functor's
 * address, whose first word is the mod's struct core_setting */
void core_std_setting_select(const struct core_setting *const *f)
{
    const struct core_setting *s = f ? *f : 0;
    if (s && s->select)
        s->select(s);
}

/* the row's draw and change: nothing */
int core_std_setting_none(void)
{
    return 0;
}
