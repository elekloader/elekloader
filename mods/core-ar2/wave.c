/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: core_sample_ranges, a part of a slot across the
 * SMPL page's waveform (page 2). Traced in 1.74 (page2-waveform-widget-
 * trace.md, 2026-12-09):
 *   - The widget's draw 0x4006cb16 finds its 124-column entry as
 *     widget +0 (the slot) x 0x201 + the SampleWaveformsFactory's cache
 *     base (0x40188b82()'s +4), with no range check, and draws whatever
 *     the entry holds (+0 hash word, a flat line when it is the empty hash
 *     0x4027c548; +0x10 124 signed mins, +0x8c 124 maxes, the high bytes
 *     of int16; +0x200 stereo, 0 here). 0x201 is odd, so a widget +0 of
 *     (B - base) x 0xF803FE01 (its inverse mod 2^32) lands on any
 *     address B: core's own entry, for one draw.
 *   - The playhead's value is worked out in the view's tick 0x400d1ef6:
 *     its only call of 0x4011cfb8(voice) (pos x 256 / the slot's frames,
 *     0 when not playing) at 0x400d1f3e, then 0x4006ca8a puts
 *     0x7b x value >> 8 in the widget and dirties it when the column
 *     moves. core_wave_pos_s (wave.s) stands there: in a range, the
 *     voice's frame (record 0x80005b30 + 0x5c x voice: +4 the frame, +0x14
 *     the slot's frames, +0x28 playing) as a part of it, -256 (off the
 *     screen) outside it.
 * How: the entry is filled in the draw (UI task) when the slot, the range
 * or the slot's audio differ from the last fill, reading at most 64 evenly
 * spaced frames a column (at most 7936 reads), and checked against the
 * slot table again after, so a slot that moved meanwhile is filled again
 * at the next draw. It is RAM only, never saved. Stock's own cache entry
 * for the slot is never written. */
#include <stdint.h>
#include "analog-rytm-mk2/samples.h"

typedef int32_t (*core_sample_range_t)(void *view, int32_t slot, uint32_t *start, uint32_t *end);
extern const core_sample_range_t core_sample_ranges[];

#define FACTORY ((uint32_t (*)(void))0x40188b82)        /* the singleton, in %d0 */
#define EMPTY_HASH (*(const volatile uint32_t *)0x4027c548)
#define STOCK_POS ((int32_t (*)(int32_t))0x4011cfb8)
#define VOICE_POS(v) (*(const volatile int32_t *)(0x80005b34 + 0x5c * (v)))
#define VOICE_PLAYING(v) (*(const volatile uint8_t *)(0x80005b58 + 0x5c * (v)))
#define VOICES 8
#define COLS 124
#define ENTRY 0x201
#define MINS 0x10
#define MAXES 0x8c
#define STEREO 0x200
#define READS 64                        /* frames a column at most */

static uint32_t ent_words[(ENTRY + 3) / 4];
#define ent ((uint8_t *)ent_words)
static struct {
    int32_t slot;
    uint32_t start, end, frames;
    const int16_t *data;
} key;
static int filled;
static void *shown_view;                /* the view whose last draw showed a range */
static uint32_t shown_start, shown_end;

static void fill(const struct core_sample_audio *a, uint32_t s, uint32_t e)
{
    uint32_t n = e - s, c, i;
    uint32_t h = 0x434f5245u;           /* any word but the empty hash */
    if (h == EMPTY_HASH)
        h ^= 1;
    ent_words[0] = h;
    for (i = 4; i < MINS; i++)
        ent[i] = 0;
    for (c = 0; c < COLS; c++) {
        /* n < 2^25, so n x 124 fits 32 bits */
        uint32_t from = s + n * c / COLS, to = s + n * (c + 1) / COLS, step, f;
        int32_t mn = 0, mx = 0;
        if (to <= from)
            to = from + 1 <= e ? from + 1 : from;
        step = (to - from) / READS ? (to - from) / READS : 1;
        for (f = from; f < to; f += step) {
            int32_t v = a->data[f];
            if (v < mn)
                mn = v;
            if (v > mx)
                mx = v;
        }
        ent[MINS + c] = (uint8_t)(mn >> 8);
        ent[MAXES + c] = (uint8_t)(mx >> 8);
    }
    for (i = MAXES + COLS; i <= STEREO; i++)
        ent[i] = 0;                     /* the second channel's, and mono */
}

/* samples.c's core_sample_marks_draw, before stock's draw: 1 with widget
 * +0 pointed at core's entry for slot's range, 0 for stock's (nothing
 * changed) */
int core_wave_begin(void *view, int32_t *w)
{
    const core_sample_range_t *f;
    struct core_sample_audio a, b;
    uint32_t s = 0, e = 0, base;
    int32_t slot = w[0];
    if (shown_view == view)
        shown_view = 0;
    if (slot < 1 || slot > 127)
        return 0;
    for (f = core_sample_ranges; *f; f++)
        if ((*f)(view, slot, &s, &e) == 1)
            break;
    if (!*f || core_sample_slot_audio(slot, &a) != 1)
        return 0;
    if (e > a.frames)
        e = a.frames;
    if (s >= e)
        return 0;
    if (!filled || key.slot != slot || key.start != s || key.end != e || key.frames != a.frames ||
        key.data != a.data) {
        filled = 0;
        fill(&a, s, e);
        if (core_sample_slot_audio(slot, &b) != 1 || b.data != a.data || b.frames != a.frames)
            return 0;                   /* moved under the scan: stock's now, again next draw */
        key.slot = slot;
        key.start = s;
        key.end = e;
        key.frames = a.frames;
        key.data = a.data;
        filled = 1;
    }
    base = *(const volatile uint32_t *)(FACTORY() + 4);
    w[0] = (int32_t)(((uint32_t)ent - base) * 0xF803FE01u);
    shown_view = view;
    shown_start = s;
    shown_end = e;
    return 1;
}

int32_t core_sample_wave_range(void *view, uint32_t *start, uint32_t *end)
{
    if (!view || view != shown_view)
        return 0;
    *start = shown_start;
    *end = shown_end;
    return 1;
}

/* wave.s, at 0x400d1f3e in the view's tick (view = its %a2) */
int32_t core_wave_pos(int32_t voice, void *view)
{
    uint32_t p, s, e, n;
    if (!view || view != shown_view || voice < 0 || voice >= VOICES)
        return STOCK_POS(voice);
    if (!VOICE_PLAYING(voice))
        return 0;
    p = (uint32_t)VOICE_POS(voice);
    s = shown_start;
    e = shown_end;
    if (p < s || p >= e)
        return -256;                    /* column -0x7b: off the screen */
    p -= s;
    n = e - s;
    if (n >= 1u << 23) {                /* (p - s) x 256 in 32 bits */
        p >>= 4;
        n = (n >> 4) + 1;
    }
    return (int32_t)(p * 256 / n);
}
