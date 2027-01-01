/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-mc 0.5 and core-ms 0.5 (Model:Cycles and Model:Samples 1.13): three more standard events
 * (std1), after std.c's (docs/ADAPTING.md, "Events and std1 (core-mc and core-ms 0.5, Models)";
 * model-cycles/ui.h, params.h):
 *
 *   ev_mode        std_mode, from core's own ev_tick handler: the UI state's two recording bytes,
 *                  compared at each tick (UI task, observer)
 *   ev_voice_end   std_voice_end: f(voice), in the audio interrupt (observer). A voice ends when
 *                  the render's call gets its track's bit in the block's gate-end word (stdext.s:
 *                  its trig's length ran out, a live note off, or the sequencer stopped every
 *                  track), or when a voice still started starts again (a retrig: the end comes
 *                  first). core keeps a bit per started voice, so each start gets one end and an
 *                  end comes only after a start. A trig with an endless length ends only at the
 *                  next start.
 *   ev_clip        std_clip: f(pre, c), at the entries of the clipboard routines (stdext.s), in
 *                  the UI task; pre 1 may take
 *
 * Its sections are .sdata.*, after std.c's, so 0.4's .run, .bss and symbols stay a prefix. */

#include <stdint.h>
#include <std1.h>
#include "model-cycles/params.h"
#include "model-cycles/ui.h"

#define EXT_FN __attribute__((section(".sdata.ext.text")))
#define EXT_DATA __attribute__((section(".sdata.ext.data")))

typedef void (*fn_mode)(int mode, int old, int new_);
typedef void (*fn_end)(unsigned voice);
typedef int (*fn_clip)(unsigned pre, const struct core_clip *c);

extern const fn_mode std_mode[];
extern const fn_end std_voice_end[];
extern const fn_clip std_clip[];

uint32_t core_ext_ui_states(void);              /* stdext.s */
int32_t core_ext_active_track(void);

/* ================================= ev_mode ================================= */

/* the UI state's bytes (0x4006b978 reads grid recording as +0x166 while +0x165 allows it; the
 * setters 0x4006b9f6 and 0x4006ba90 write +0x166 and +0x167) */
#define UI_GRID_GATE 0x165
#define UI_GRID 0x166
#define UI_LIVE 0x167

EXT_DATA static uint8_t mode_last[MODE_COUNT];
EXT_DATA static uint8_t mode_seen;

/* ev_tick (native), right after std.c's core_std_tick */
EXT_FN void core_ext_tick(void *ctrl)
{
    const uint8_t *ui;
    uint8_t now[MODE_COUNT];
    int m;
    (void)ctrl;
    if (!std_mode[0])
        return;
    ui = (const uint8_t *)core_ext_ui_states();
    if (!ui)
        return;
    now[0] = 0;
    now[MODE_GRID_REC] = ui[UI_GRID_GATE] ? ui[UI_GRID] : 0;
    now[MODE_LIVE_REC] = ui[UI_LIVE];
    for (m = MODE_GRID_REC; m < MODE_COUNT; m++) {
        if (mode_seen && now[m] != mode_last[m]) {
            const fn_mode *f;
            for (f = std_mode; *f; f++)
                (*f)(m, mode_last[m], now[m]);
        }
        mode_last[m] = now[m];
    }
    mode_seen = 1;
}

/* =============================== ev_voice_end ============================== */

/* only the audio interrupt touches it */
EXT_DATA static uint8_t started;                /* a bit per voice */

EXT_FN static void voice_end(unsigned v)
{
    const fn_end *f;
    started &= (uint8_t)~(1u << v);
    for (f = std_voice_end; *f; f++)
        (*f)(v);
}

/* ev_voice_on (native), before every other handler: a voice still started ends first */
EXT_FN void core_ext_voice_on(int32_t voice, int32_t track, void *event)
{
    (void)track;
    (void)event;
    if ((uint32_t)voice >= VOICE_COUNT)
        return;
    if (started & (1u << voice))
        voice_end((unsigned)voice);
    started |= (uint8_t)(1u << voice);
}

/* stdext.s, the render's call: the block's record, +0x14 the tracks whose gate ends */
EXT_FN void core_ext_voice_ends(const uint32_t *block)
{
    unsigned v, ends = block[5] & started;
    for (v = 0; ends && v < VOICE_COUNT; v++)
        if (ends & (1u << v)) {
            ends &= ~(1u << v);
            voice_end(v);
        }
}

/* ================================= ev_clip ================================= */

/* stdext.s's descriptors: kind | op << 4 | track << 8 | slot << 12 | result << 16; track and
 * slot an argument's index, 14 the active track, 15 none; result 0 always acted, 1 a true byte,
 * 2 a count above 0 */
#define D_ACTIVE 14
#define D_NONE 15

EXT_FN static int clip_fill(uint32_t desc, const int32_t *args, struct core_clip *c)
{
    unsigned t = (desc >> 8) & 15, s = (desc >> 12) & 15;
    int32_t track;
    c->kind = (uint8_t)(desc & 15);
    c->op = (uint8_t)((desc >> 4) & 15);
    if (t == D_NONE)
        track = -1;
    else if (t == D_ACTIVE)
        track = core_ext_active_track();
    else if ((track = args[t]) < 0 || track >= TRACK_COUNT)
        return 0;                               /* stock does nothing for it either */
    c->track = track < 0 || track >= TRACK_COUNT ? CLIP_NONE : (uint8_t)track;
    c->slot = s == D_NONE || (uint32_t)args[s] > 0xfe ? CLIP_NONE : (uint8_t)args[s];
    return 1;
}

/* stdext.s, before the routine: nonzero takes it */
EXT_FN int core_ext_clip_pre(uint32_t desc, const int32_t *args)
{
    struct core_clip c;
    const fn_clip *f;
    if (!std_clip[0] || !clip_fill(desc, args, &c))
        return 0;
    for (f = std_clip; *f; f++)
        if ((*f)(1, &c))
            return 1;
    return 0;
}

/* stdext.s, after it: only when it acted */
EXT_FN void core_ext_clip_post(uint32_t desc, const int32_t *args, int32_t result)
{
    struct core_clip c;
    const fn_clip *f;
    unsigned r = (desc >> 16) & 15;
    if (!std_clip[0] || (r == 1 && !(result & 0xff)) || (r == 2 && result <= 0)
        || !clip_fill(desc, args, &c))
        return;
    for (f = std_clip; *f; f++)
        (*f)(0, &c);
}
