/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core for the Octatrack, OS 1.40C: the standard events (std1) over core's own events, and the
 * helpers that go with them (core-ot 0.43; docs/ADAPTING.md, "std1 on the Octatrack (core-ot 0.43)";
 * elekloader/sdk/include/std1.h, octatrack/keys.h, leds.h, params.h, ports.h, ui.h). mod.json's "std"
 * map sends ev_boot (ev_boot_early), ev_boot_done, ev_idle, ev_tick, ev_crash, ev_draw, ev_enc,
 * ev_seq_tick, ev_project, ev_clip and ev_render_in (ev_frame_begin) to core's own tables (the same
 * prototype, or its first part); the ones below are thunks, a handler of core's on one of its own
 * events that calls a std table with the arguments converted:
 *
 *   ev_key          std_key, on ev_key: (code, KEY_PRESS or KEY_RELEASE, | KEY_FUNC while FUNC is held)
 *   ev_key_leds     std_key_leds, at each tick after every ev_tick handler, into core's overlay,
 *                   which core's ev_leds handler puts over the LED map at every flush
 *   ev_view         std_view, on ev_window: VIEW_PUSH after a window's creation, VIEW_POP before its end
 *   ev_mode         std_mode: ARRANGEMENT's flag, read at each tick
 *   ev_midi_in      std_midi_in, on ev_midi: every message, its length from its status (a SysEx's
 *                   from its F7), port PORT_ANY
 *   ev_sysex_in     std_sysex_in, on ev_midi: the same, for F0 .. F7
 *   ev_midi_cc      std_midi_cc, on ev_midi: once for each audio track on the CC's channel, and for
 *                   the panel's track with CORE_MIDI_CC_AUTO on the auto channel
 *   ev_midi_pc      std_midi_pc, on ev_midi: (channel, program, 0)
 *   ev_midi_out     std_midi_out, on ev_midi_out and ev_midi_out_rt: reported, never taken
 *   ev_pattern      std_pattern: pre 1 on ev_pattern_select; pre 0 from the playing bank and
 *                   pattern, read at each tick
 *   ev_mute         std_mute, on ev_mute (audio tracks), reported at the next tick
 *   ev_voice_start  std_voice_start, on ev_voice_start, last: a track's posted START (voice = track)
 *
 * core_redraw, core_post and core_timer run from core's own ev_tick handlers, in the UI (sys) task;
 * core_px, core_fill, core_text and core_blit are for ev_draw's frame; core_led_set for ev_key_leds.
 *
 * C code goes after every .s file's in the SDK's link script; its sections here are .sdata.*, which
 * the script takes last of all, so 0.42's .run, .bss and symbols are a prefix of 0.43's. */

#include <stdint.h>
#include <std1.h>
#include "octatrack/keys.h"
#include "octatrack/leds.h"
#include "octatrack/params.h"
#include "octatrack/ports.h"
#include "octatrack/ui.h"

#define STD_FN __attribute__((section(".sdata.std.text")))
#define STD_DATA __attribute__((section(".sdata.std.data")))
#define STD_CONST __attribute__((section(".sdata.std.rodata")))

#define U8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define S8(a)  (*(volatile int8_t *)(uintptr_t)(a))
#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))

typedef int (*fn_key)(unsigned, unsigned);
typedef void (*fn_ptr)(void *);
typedef int (*fn_view)(int, void *, void *, void *);
typedef void (*fn_mode)(int, int, int);
typedef int (*fn_msg)(const uint8_t *, unsigned, unsigned);
typedef int (*fn_cc)(int, int, int, int);
typedef int (*fn_pc)(int, int, int);
typedef int (*fn_pattern)(unsigned, unsigned, unsigned);
typedef int (*fn_mute)(unsigned, unsigned, unsigned);
typedef void (*fn_voice)(unsigned, unsigned);

extern const fn_key std_key[];
extern const fn_ptr std_key_leds[];
extern const fn_view std_view[];
extern const fn_mode std_mode[];
extern const fn_msg std_midi_in[];
extern const fn_msg std_sysex_in[];
extern const fn_cc std_midi_cc[];
extern const fn_pc std_midi_pc[];
extern const fn_msg std_midi_out[];
extern const fn_pattern std_pattern[];
extern const fn_mute std_mute[];
extern const fn_voice std_voice_start[];

/* ---- the firmware's (OS 1.40C) --------------------------------------------------------------- */
#define REDRAW          0x46c7c72cu     /* the sys task composes the frame while it is nonzero */
#define ARRANGEMENT     0x460d1aecu     /* nonzero while ARRANGEMENT mode is on (core-ot's ev_arr_mode) */
#define PLAY_BANK       0x800065bdu     /* the sequencer's playing bank and pattern (signed, -1 none) */
#define PLAY_PATTERN    0x800065beu
#define PART_MUTES_AUDIO 0x100b14d4u    /* the Part's copy, which ev_mute's site is about to store */
#define UI_TRACK        0x80000000u     /* the panel's track 0-7 (OT_TRACK) */
#define UI_MIDI         0x80000012u     /* nonzero: the panel's track is a MIDI track */
#define MIDI_ROUTE      0x46c7febeu     /* 16 longs, one a channel: bit t audio track t, bit 8 the auto
                                         * channel, bit 16 + t MIDI track t */
/* the MIDI handlers' first call: it builds MIDI_ROUTE from the settings and the Part */
#define fw_midi_route   ((void (*)(void))0x40001854u)
/* text (static-ot-ui): draw (font, bitmap, x, y, max chars or -1, str); width (font, -1, str) */
#define fw_text         ((void (*)(const void *, void *, int32_t, int32_t, int32_t, const char *))0x40012bd8u)
#define fw_text_width   ((int32_t (*)(const void *, int32_t, const char *))0x40012f30u)
#define FONT_SMALL      ((const void *)0x400ba876u)     /* the usual font: 6 rows, 1 below the line */
#define FONT_TITLE      ((const void *)0x400ba83au)     /* the window titles' font: 8 rows */

#define KEYS 64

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

/* ================================ ev_key ================================== */

STD_DATA static uint8_t func_down;

/* ev_key (native), order 2: (code, pressed). FUNC is down from its press to its release as this
 * handler sees them: a key an earlier handler takes reaches neither it nor the firmware. */
STD_FN int core_std_key(int32_t code, int32_t pressed)
{
    const fn_key *f;
    unsigned flags;
    if ((uint32_t)code >= KEYS)
        return 0;
    if (code == KEYID_FUNC)
        func_down = pressed ? 1 : 0;
    if (!std_key[0])
        return 0;
    flags = pressed ? KEY_PRESS : KEY_RELEASE;
    if (code != KEYID_FUNC && func_down)
        flags |= KEY_FUNC;
    for (f = std_key; *f; f++)
        if ((*f)((unsigned)code, flags))
            return 1;
    return 0;
}

/* ================================ ev_view ================================= */

/* ev_window (native): op 0 created (a = its level), 1 about to be destroyed (a = its holder) */
STD_FN void core_std_window(uint32_t op, void *w, uint32_t a, uint32_t ra)
{
    const fn_view *f;
    (void)ra;
    if (!std_view[0] || op > 1)
        return;
    for (f = std_view; *f; f++)
        if ((*f)(op ? VIEW_POP : VIEW_PUSH, 0, w, (void *)(uintptr_t)a))
            break;
}

/* ================================ MIDI =================================== */

/* the message's length from its status; a SysEx's up to and with its F7 (the receive ring keeps it
 * whole, at most 8,192 bytes); 0 for a byte that is not a status */
STD_FN static unsigned msg_len(const uint8_t *m)
{
    unsigned s = m[0], n;
    if (s < 0x80)
        return 0;
    if (s < 0xf0)
        return (s & 0xe0) == 0xc0 ? 2 : 3;
    if (s == 0xf0) {
        for (n = 1; n < 8194; n++)
            if (m[n] == 0xf7)
                return n + 1;
        return 0;
    }
    if (s == 0xf1 || s == 0xf3)
        return 2;
    return s == 0xf2 ? 3 : 1;
}

STD_FN static int run_msg(const fn_msg *f, const uint8_t *msg, unsigned len, unsigned port)
{
    for (; *f; f++)
        if ((*f)(msg, len, port))
            return 1;
    return 0;
}

STD_FN static int run_cc(int track, int cc, int value, int flags)
{
    const fn_cc *f;
    for (f = std_midi_cc; *f; f++)
        if ((*f)(track, cc, value, flags))
            return 1;
    return 0;
}

/* ev_midi (native), order 0: each message the MIDI thread dispatches. A taker takes it from the
 * firmware's handler and every later handler. */
STD_FN int core_std_midi(const uint8_t *msg)
{
    unsigned len, s;
    if (!msg || !(std_midi_in[0] || std_sysex_in[0] || std_midi_cc[0] || std_midi_pc[0]))
        return 0;
    len = msg_len(msg);
    if (!len)
        return 0;
    if (std_midi_in[0] && run_msg(std_midi_in, msg, len, PORT_ANY))
        return 1;
    s = msg[0];
    if (s == 0xf0)
        return std_sysex_in[0] ? run_msg(std_sysex_in, msg, len, PORT_ANY) : 0;
    if ((s & 0xf0) == 0xb0 && std_midi_cc[0]) {
        uint32_t route;
        unsigned t;
        fw_midi_route();                /* as the CC handler does first */
        route = U32(MIDI_ROUTE + 4 * (s & 15));
        for (t = 0; t < 8; t++)
            if ((route & (1u << t)) && run_cc((int)t, msg[1], msg[2], 0))
                return 1;
        if (route & 0x100u) {
            int trk = (int)(U8(UI_TRACK) & 7) + (U8(UI_MIDI) ? 8 : 0);
            if (run_cc(trk, msg[1], msg[2], CORE_MIDI_CC_AUTO))
                return 1;
        }
        return 0;
    }
    if ((s & 0xf0) == 0xc0 && std_midi_pc[0]) {
        const fn_pc *f;
        for (f = std_midi_pc; *f; f++)
            if ((*f)((int)(s & 15), msg[1], 0))
                return 1;
    }
    return 0;
}

/* ev_midi_out (native): each message midi_send sends, before it does; ev_midi_out_rt: each
 * real-time byte. core-ot's are observers: a std handler's return is not used. */
STD_FN void core_std_midi_out(const uint8_t *msg, uint32_t len)
{
    if (std_midi_out[0] && msg && len)
        run_msg(std_midi_out, msg, len, PORT_ANY);
}

STD_FN void core_std_midi_out_rt(uint32_t byte)
{
    uint8_t b = (uint8_t)byte;
    if (std_midi_out[0])
        run_msg(std_midi_out, &b, 1, PORT_ANY);
}

/* =============================== ev_pattern =============================== */

/* ev_pattern_select (native): (bank, pattern, ra, queued); nonzero refuses the user picks */
STD_FN int core_std_pattern_select(uint32_t bank, uint32_t pattern, uint32_t ra, uint32_t queued)
{
    const fn_pattern *f;
    (void)ra;
    if (!std_pattern[0] || bank > 15 || pattern > 15)
        return 0;
    for (f = std_pattern; *f; f++)
        if ((*f)(1, bank * 16 + pattern, queued ? PATTERN_QUEUED : PATTERN_NOW))
            return 1;
    return 0;
}

STD_DATA static int16_t pattern_last = -1;

STD_FN static void pattern_report(void)
{
    const fn_pattern *f;
    int b = S8(PLAY_BANK), p = S8(PLAY_PATTERN), now;
    if (b < 0 || b > 15 || p < 0 || p > 15)
        return;
    now = b * 16 + p;
    if (now == pattern_last)
        return;
    pattern_last = (int16_t)now;
    for (f = std_pattern; *f; f++)
        if ((*f)(0, (unsigned)now, PATTERN_CHANGED))
            break;
}

/* ================================ ev_mode ================================= */

STD_DATA static uint8_t arr_last;

STD_FN static void mode_report(void)
{
    const fn_mode *f;
    int now = U32(ARRANGEMENT) ? 1 : 0;
    if (now == arr_last)
        return;
    arr_last = (uint8_t)now;
    for (f = std_mode; *f; f++)
        (*f)(MODE_SONG, !now, now);
}

/* ================================ ev_mute ================================= */

STD_DATA static volatile uint32_t mute_word, mute_changed;
STD_DATA static uint8_t mute_seen;

/* ev_mute (native), first: kind OT_MUTE_AUDIO (0) or _MIDI (1), the live word just stored; the
 * audio word's bits 16-23 are the tracks' mutes. Any task: kept, reported at the next tick. Returns
 * the word: the Part keeps what stock and the other handlers make it. */
STD_FN uint32_t core_std_mute(uint32_t kind, uint32_t word)
{
    unsigned short sr;
    if (kind != 0 || !std_mute[0])
        return word;
    sr = irq_mask();
    if (!mute_seen)                     /* the Part's copy is the word before this store */
        mute_word = U32(PART_MUTES_AUDIO);
    mute_changed |= (word ^ mute_word) & 0x00ff0000u;
    mute_word = word;
    mute_seen = 1;
    irq_restore(sr);
    return word;
}

STD_FN static void mute_report(void)
{
    const fn_mute *f;
    unsigned short sr = irq_mask();
    uint32_t ch = mute_changed, w = mute_word;
    unsigned t;
    mute_changed = 0;
    irq_restore(sr);
    for (t = 0; t < 8; t++)
        if (ch & (1u << (16 + t)))
            for (f = std_mute; *f; f++)
                if ((*f)(t, (w >> (16 + t)) & 1u, MUTE_SCOPE_GLOBAL))
                    break;
}

/* ============================= ev_voice_start ============================= */

/* ev_voice_start (native), last: the DSP command byte posted for the track this frame, as the
 * other handlers left it; every START form posts one (a trig 0x10 | n, the panel 0x30), and 0 is none */
STD_FN uint32_t core_std_voice_start(uint32_t trk, uint32_t cmd)
{
    const fn_voice *f;
    if ((cmd & 0xff) && trk < VOICE_COUNT)
        for (f = std_voice_start; *f; f++)
            (*f)(trk, trk);
    return cmd;
}

/* ============================== ev_key_leds =============================== */

/* the overlay: claimed LEDs, and which of them are lit */
struct leds { uint8_t claim[17], on[17]; };
STD_DATA static struct leds overlay, building;

STD_FN void core_led_set(void *mgr, unsigned led, unsigned colour)
{
    struct leds *o = mgr;
    uint8_t bit;
    if (!o || led >= LED_COUNT)
        return;
    bit = (uint8_t)(1u << (led & 7));
    o->claim[led >> 3] |= bit;
    if (colour != LED_OFF)
        o->on[led >> 3] |= bit;
    else
        o->on[led >> 3] &= (uint8_t)~bit;
}

STD_FN static void leds_build(void)
{
    const fn_ptr *f;
    unsigned i;
    unsigned short sr;
    for (i = 0; i < 17; i++)
        building.claim[i] = building.on[i] = 0;
    for (f = std_key_leds; *f; f++)
        (*f)(&building);
    sr = irq_mask();
    for (i = 0; i < 17; i++) {
        overlay.claim[i] = building.claim[i];
        overlay.on[i] = building.on[i];
    }
    irq_restore(sr);
}

/* ev_leds (native), last: at each flush, from any of the tasks that flush */
STD_FN void core_std_leds(uint8_t *map)
{
    unsigned i;
    if (!std_key_leds[0] || !map)
        return;
    for (i = 0; i < 17; i++)
        map[i] = (uint8_t)((map[i] & ~overlay.claim[i]) | (overlay.on[i] & overlay.claim[i]));
}

/* ============================ core_redraw ================================= */

STD_FN void core_redraw(void)
{
    U32(REDRAW) = 1;                    /* as stock's 109 places do; the sys task composes */
}

/* ===================== core_post and core_timer =========================== */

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
        return -1;                      /* one bit */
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

/* ev_tick (native), before every mod's: the posted calls, the timers due, then what came since the
 * last tick (the mutes, the playing pattern, ARRANGEMENT) */
STD_FN void core_std_tick(void)
{
    unsigned t, end = post_head;        /* calls posted meanwhile wait for the next tick */
    int i;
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
    if (std_mute[0])
        mute_report();
    if (std_pattern[0])
        pattern_report();
    if (std_mode[0])
        mode_report();
}

/* ev_tick (native), after every mod's: the LEDs for the next flushes */
STD_FN void core_std_tick_end(void)
{
    if (std_key_leds[0])
        leds_build();
}

/* ============================= draw helpers =============================== */

/* fb is ev_draw's frame: 128 columns of 8 bytes; pixel (x, y), y 0 the top row, is the bit
 * 0x80 >> ((63 - y) & 7) of byte x * 8 + ((63 - y) >> 3). */
#define FB_W 128
#define FB_H 64

STD_FN static void px(uint8_t *fb, int x, int y, int on)
{
    uint8_t *b = fb + x * 8 + ((63 - y) >> 3);
    uint8_t m = (uint8_t)(0x80u >> ((63 - y) & 7));
    if (on > 0)
        *b |= m;
    else if (on == 0)
        *b &= (uint8_t)~m;
    else
        *b ^= m;
}

/* a box from (x, y), w x h: on 1 set, 0 clear, -1 inverted; clipped to the frame */
STD_FN static void box(void *fb, int x, int y, int w, int h, int on)
{
    int x1 = x + w, y1 = y + h, i, j;
    if (!fb || w <= 0 || h <= 0)
        return;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x1 > FB_W)
        x1 = FB_W;
    if (y1 > FB_H)
        y1 = FB_H;
    for (i = x; i < x1; i++)
        for (j = y; j < y1; j++)
            px(fb, i, j, on);
}

STD_FN void core_px(void *fb, int x, int y, int on)
{
    box(fb, x, y, 1, 1, on ? 1 : 0);
}

STD_FN void core_fill(void *fb, int x, int y, int w, int h, int on)
{
    box(fb, x, y, w, h, on ? 1 : 0);
}

STD_FN void core_blit(void *fb, int x, int y, int w, int h, const uint8_t *bits)
{
    int stride = (w + 7) / 8, r, c;
    if (!fb || !bits || w <= 0 || h <= 0)
        return;
    for (r = 0; r < h; r++)
        for (c = 0; c < w; c++)
            if (x + c >= 0 && x + c < FB_W && y + r >= 0 && y + r < FB_H)
                px(fb, x + c, y + r, (bits[r * stride + (c >> 3)] >> (7 - (c & 7))) & 1);
}

/* the firmware's bitmap (a window's): width, height, 32-bit words a column, the columns; its row r
 * (counted from the bottom: the firmware's y runs up) is bit 31 - (r & 31) of word r >> 5 of its
 * column (the fill routine 0x40012254). The text is drawn into this one, a word a column, from row
 * `desc` up, and copied into the frame top row first. */
struct fw_bitmap { int32_t w, h, words; uint32_t *data; };
STD_DATA static uint32_t text_cols[FB_W];

/* TEXT_SMALL and TEXT_MEDIUM draw in the usual font (6 rows), TEXT_LARGE in the window titles' (8
 * rows). The box (the text's width x the font's rows) is cleared, the text drawn, and with
 * TEXT_INVERT the box inverted. The text is drawn only if its box starts inside the frame. */
STD_FN int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    struct fw_bitmap bm;
    const void *font;
    int32_t w, h, desc, c, r, size = (int32_t)((style >> 8) & 3);
    if (!fb || !str || size > 2)
        return 0;
    font = size == 2 ? FONT_TITLE : FONT_SMALL;
    h = (int32_t)(*(const uint32_t *)((const uint8_t *)font + 4) & 0xffffu);
    desc = (int32_t)(*(const uint32_t *)((const uint8_t *)font + 4) >> 16);
    w = fw_text_width(font, -1, str);
    if (w <= 0)
        return 0;
    if (w > FB_W)
        w = FB_W;
    if ((style & 3) == TEXT_RIGHT)
        x -= w - 1;
    else if ((style & 3) == TEXT_CENTRE)
        x -= w / 2;
    box(fb, x, y, w, h, 0);
    if (x < 0 || y < 0 || x >= FB_W || y >= FB_H)
        return w;
    for (c = 0; c < FB_W; c++)
        text_cols[c] = 0;
    bm.w = FB_W;
    bm.h = 32;
    bm.words = 1;
    bm.data = text_cols;
    fw_text(font, &bm, 0, desc, -1, str);
    for (c = 0; c < w && x + c < FB_W; c++)
        for (r = 0; r < h && y + r < FB_H; r++)
            if ((text_cols[c] >> (31 - (h - 1 - r))) & 1)
                px(fb, x + c, y + r, 1);
    if (style & TEXT_INVERT)
        box(fb, x, y, w, h, -1);
    return w;
}
