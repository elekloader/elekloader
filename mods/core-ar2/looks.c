/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.13: knob looks (README, "Knob looks (0.13)"). A mod's own knob
 * id (555 up, core_params / core_param_locks) has no stock records: stock
 * reads record 0 for it, so the knob draws as record 0's dial with record
 * 0's range, whatever it shows. An entry in core_knob_looks gives the ids
 * the look of a stock knob, or a UI record of the mod's own:
 *
 *     {first, last, look, ui, min, max}
 *
 * Stock finds a knob's look in two places, and core answers both for the
 * entry's ids:
 *
 *   - its UI record (84 bytes an id, built in RAM at boot from 0x419a4888),
 *     through 0x400ff5c2, uirec(id), the only reader of that table (12
 *     callers): the flags at +0 (which parts the knob draws), the turn's
 *     steps at +4..+0x10, and four delegates from +0x14 (the value text, the
 *     graphic: dial, switch, select box, bipolar dial and the others, the
 *     pop-up, the value pop-up's bar). The entry's ui(id), when it answers,
 *     else look's stock record;
 *   - its range (min, max and the third long of the parameter record's +8,
 *     12 bytes), through 0x40006ff0, range(id) (32 callers: the pop-ups and
 *     the header): look's, with min and max in its place when min < max.
 *
 * The label and the name stay the mod's (core_param_locks' label and name),
 * the value and its text the mod's (core_params), and what stock does with
 * a parameter (its sound slot, its lists, MIDI, the +0x24 flags) is not
 * taken from look: only how the knob is drawn. An id without an entry is
 * unchanged (record 0).
 *
 * (0.15) A stock id whose record a core_machines slot fills (machines.c)
 * takes the look its knob entry names (machines.h, CORE_MACHINE_LOOKS):
 * uirec answers look's UI record (or the entry's ui), the range stays the
 * record's own (core wrote the knob's min..max into it), and the graphic
 * spans that range on look's scale, as an entry with min < max does. */
#include <stdint.h>
#include "analog-rytm-mk2/machines.h"
#include "analog-rytm-mk2/screen.h"
#include "../core/pointers.h"

#define UIRECS ((uint8_t *)0x419a4888)  /* stock's UI records, 84 bytes an id */
#define UIREC_SIZE 84
#define PARAMS ((const uint8_t *)0x401bfbc8)  /* the parameter records, 52 bytes an id */
#define PARAM_SIZE 52
#define STOCK_IDS 469                   /* stock's records: 0..468 */
#define OWN_FIRST 555                   /* pages.h CORE_PARAM_LOCK_FIRST */

struct core_knob_look {                 /* pages.h */
    int32_t first, last;
    int32_t look;
    const void *(*ui)(int32_t id);
    int32_t min, max;
};

extern const struct core_knob_look *const core_knob_looks[];   /* zero-terminated */

/* (0.15) a stock knob's face, per call (pages.h). A stock id
 * (1..468) a core_knob_faces entry answers for is drawn, labelled, named and
 * ranged as the face its function returns for the sound: a framework mod
 * whose own machine takes over stock records (machines on the SMPL page's
 * records 39..46, say) shows that machine's knobs on stock's page, while the
 * records, so the sound's slots, its p-locks, slides, LFO, MIDI and
 * storage, stay stock's. 0 from the function (or no entry): stock's. */
struct core_knob_face {
    const char *label, *name;
    int32_t look;
    const void *ui;
    int32_t min, max, def;
};

struct core_knob_faces {
    int32_t first, last;
    const struct core_knob_face *(*face)(int32_t id, void *sound);
};

extern const struct core_knob_faces *const core_knob_faces[];   /* zero-terminated */

/* the face of id for sound (a live sound item; 0: the current track's), or
 * 0 for stock's. lock.c asks it for the label and the name. (0.15) An own
 * id (555 up) takes a face too: a framework mod's knob whose value it keeps
 * itself shows the machine's label, name, look and
 * range, as a stock id under a face does. */
const struct core_knob_face *core_machine_face(int32_t id, void *sound);   /* machines.c (0.38) */

const struct core_knob_face *core_knob_face(int32_t id, void *sound)
{
    const struct core_knob_faces *const *e;
    const struct core_knob_face *f;
    if (id <= 0 || (id >= STOCK_IDS && id < OWN_FIRST))
        return 0;
    for (e = core_knob_faces; *e; e++)
        if (id >= (*e)->first && id <= (*e)->last && (*e)->face && (f = (*e)->face(id, sound)) != 0)
            return f;
    if (id < STOCK_IDS)                 /* (0.38) the machine filling the slot (CORE_MACHINE_FNS) */
        return core_machine_face(id, sound);
    return 0;
}

static const struct core_knob_look *look_of(int32_t id)
{
    const struct core_knob_look *const *e;
    if (id < OWN_FIRST)
        return 0;
    for (e = core_knob_looks; *e; e++)
        if (id >= (*e)->first && id <= (*e)->last)
            return *e;
    return 0;
}

const struct core_machine_look *core_machine_look_of(int32_t id);   /* machines.c */

/* a stock id's own UI record, record 0 for any other (stock's lookup) */
const void *core_knob_stock_ui(int32_t id) PTR_IN_BOTH(core_knob_stock_ui);
const void *core_knob_stock_ui(int32_t id)
{
    return UIRECS + UIREC_SIZE * ((uint32_t)id < STOCK_IDS ? id : 0);
}

/* looks.s, from 0x400ff5c2: uirec(id), into %d0 */
uint32_t core_uirec(int32_t id)
{
    const struct core_knob_look *l;
    const struct core_knob_face *f;
    const void *p;
    const struct core_machine_look *ml;
    if ((f = core_knob_face(id, 0)) != 0 && (f->ui || f->look)) {
        if (f->ui)
            return (uint32_t)f->ui;
        return (uint32_t)core_knob_stock_ui(f->look);
    }
    /* (0.15) a machine knob's look; (0.38) also under a face with no look
     * or ui of its own, which before drew the record's own */
    if ((uint32_t)id < STOCK_IDS) {
        if (!(ml = core_machine_look_of(id)))
            return (uint32_t)core_knob_stock_ui(id);
        if (ml->ui && (p = ml->ui(id)) != 0)
            return (uint32_t)p;
        return (uint32_t)core_knob_stock_ui(ml->look ? ml->look : id);
    }
    if (!(l = look_of(id)))
        return (uint32_t)core_knob_stock_ui(id);
    if (l->ui && (p = l->ui(id)) != 0)
        return (uint32_t)p;
    return (uint32_t)core_knob_stock_ui(l->look);
}

/* looks.s, from 0x40006ff0: range(id) into out (12 bytes: min, max and the
 * record's third long, 8.8) */
volatile unsigned char core_range_plain;    /* store.c: stock's sound init is asking (no face) */

void core_param_range(int32_t *out, int32_t id)
{
    const struct core_knob_look *l = (uint32_t)id < STOCK_IDS ? 0 : look_of(id);
    /* a sound stock is initializing takes the records' own defaults: a face
     * is the current track's sound's, not that sound's, and core clears the
     * sound's fields after (st_sound_init) */
    const struct core_knob_face *f = core_range_plain ? 0 : core_knob_face(id, 0);
    int32_t from = f && f->look && (uint32_t)id >= STOCK_IDS ? f->look : l ? l->look : id;
    const int32_t *r = (const int32_t *)(PARAMS + 8 + PARAM_SIZE * ((uint32_t)from < STOCK_IDS ? from : 0));
    out[0] = r[0];
    out[1] = r[1];
    out[2] = r[2];
    if (l && l->min < l->max) {
        out[0] = l->min;
        out[1] = l->max;
    }
    if (f && f->min < f->max) {         /* a face's range and default, the id's own record otherwise */
        out[0] = f->min;
        out[1] = f->max;
        out[2] = f->def;
    }
}

/* looks.s, from 0x400a85e8, a knob's graphic (set, id, value, ...): the
 * UI record's delegate at +0x24 draws value on the scale of the parameter
 * it was made for (a dial: 0..127). For an entry with min < max, value
 * moves from min..max onto look's range (0..127 where look's is 0..0), so
 * the graphic spans the knob's own range: min at its start, max at its end. */
int32_t core_knob_dial(int32_t id, int32_t value)
{
    const struct core_knob_look *l = (uint32_t)id < STOCK_IDS ? 0 : look_of(id);
    const struct core_knob_face *f = core_knob_face(id, 0);
    const struct core_machine_look *ml =      /* (0.38) also under a face that draws nothing of its own */
        (uint32_t)id < STOCK_IDS && !(f && (f->look || f->ui || f->min < f->max)) ? core_machine_look_of(id) : 0;
    const int32_t *r;
    int32_t lo, hi, min, max, look;
    uint32_t span, off, out;
    int sh;
    if (l && l->min < l->max) {
        min = l->min;
        max = l->max;
        look = l->look;
    } else if (f && f->min < f->max) {  /* a face: onto its look's range, or the id's own */
        min = f->min;
        max = f->max;
        look = f->look ? f->look : id;
    } else if (ml && ml->look && ml->look != id) {  /* (0.15) a machine knob's look: its own range onto look's */
        r = (const int32_t *)(PARAMS + 8 + PARAM_SIZE * id);
        min = r[0];
        max = r[1];
        look = ml->look;
        if (min >= max)
            return value;
    } else
        return value;
    r = (const int32_t *)(PARAMS + 8 + PARAM_SIZE * ((uint32_t)look < STOCK_IDS ? look : 0));
    lo = r[0];
    hi = r[1];
    if (lo >= hi) {
        lo = 0;
        hi = 127 << 8;
    }
    if (lo == min && hi == max)
        return value;
    if (value <= min)
        return lo;
    if (value >= max)
        return hi;
    off = (uint32_t)(value - min);              /* 0 < off < span */
    span = (uint32_t)(max - min);
    out = (uint32_t)(hi - lo);
    sh = 0;
    while (out > 0xffff) {                      /* off * out in 32 bits */
        out >>= 1;
        sh++;
    }
    while (off > 0xffff) {
        off >>= 1;
        span >>= 1;
    }
    return lo + (int32_t)((off * out / (span ? span : 1)) << sh);
}

/* (0.34) number looks: stock's number graphic (0x400fbefc, SMP's,
 * built only for record 41) prints the value itself ("OFF" for 0, else
 * value >> 8, centred in font 16 at x, y - 2) and never asks the value
 * text. A knob whose UI record carries that graphic (SMP, or a face or own
 * id that takes look 41) shows the mod's core_params text there instead,
 * when an entry answers 1 for the id and value (0.38: or the machine
 * filling a stock id's slot gives a text, CORE_MACHINE_FNS); otherwise
 * stock draws.
 * looks.s calls it first at 0x400a85e8, with the graphic's own arguments
 * (id, value before core_knob_dial, bitmap, x, y): 1 when it drew. */
#define UIREC(id) ((const uint8_t *)((uint32_t (*)(int32_t))0x400ff5c2)(id))   /* answers in %d0 */
#define NUMBER_GRAPHIC 0x400fbefcu
struct core_text {                      /* pages.h */
    void *obj;
    int32_t id, value;
    char *buf;
};
struct core_param {                     /* pages.h */
    int32_t first, last;
    int (*get)(int32_t id, int32_t *value);
    int (*delta)(void *view, int32_t id, int32_t delta, int32_t func);
    int (*text)(struct core_text *t);
};
extern const struct core_param *const core_params[];   /* zero-terminated */

int core_machine_text(int32_t id, int32_t value, char *buf);    /* machines.c (0.38) */

int32_t core_number_left(int32_t x, int32_t w);                    /* machfns.c (0.38) */

/* (0.38) a number look's text, centred on the knob as stock's, unless
 * that would run off the screen: then it is kept on it */
static void number_text(void *bmp, int32_t x, int32_t y, const char *buf)
{
    int32_t w = core_text_width(CORE_FONT_MAIN, buf);
    int32_t left = core_number_left(x, w);
    if (left == x - w / 2)
        core_text_draw(bmp, CORE_FONT_MAIN, x, y - 2, CORE_ALIGN_CENTRE, buf);
    else
        core_text_draw(bmp, CORE_FONT_MAIN, left, y - 2, CORE_ALIGN_LEFT, buf);
}

int core_number_look(int32_t id, int32_t value, void *bmp, int32_t x, int32_t y)
{
    const uint8_t *u = UIREC(id);
    const struct core_param *const *p;
    struct core_text t;
    char buf[16];
    int r;
    if (!u || !*(const uint32_t *)(u + 0x2c) || *(const uint32_t *)(u + 0x30) != NUMBER_GRAPHIC)
        return 0;
    for (p = core_params; *p; p++) {
        if (id < (*p)->first || id > (*p)->last || !(*p)->text)
            continue;
        buf[0] = 0;
        t.obj = 0;
        t.id = id;
        t.value = value;
        t.buf = buf;
        r = (*p)->text(&t);
        if (r == 0)
            continue;                   /* not its id: the next entry */
        if (r != 1)
            return 0;                   /* 2: stock goes on with its own number */
        buf[sizeof buf - 1] = 0;
        number_text(bmp, x, y, buf);
        return 1;
    }
    if ((uint32_t)id < STOCK_IDS && core_machine_text(id, value, buf)) {   /* (0.38) the machine's text */
        number_text(bmp, x, y, buf);
        return 1;
    }
    return 0;
}

/* (0.34) core_knob_draws (pages.h): the SAMPLE view's knob draw is
 * its vtable's slot +0x94 (0x401e34b4), stock's 0x40037a56(view, gfx, cx,
 * cy, id, value, ?, locked, turned, compact): value is what the dial shows,
 * turned (a byte) is set while the knob turns, and locked draws the knob
 * inverted, as a p-locked step's knob (an XOR box
 * through 0x40070726). looks.s points the slot at core_knob_draw_site,
 * which lets the entries change those three arguments in place before it
 * jumps to stock's. The first entry that answers 1 wins. */
typedef int (*core_knob_draw_t)(int32_t id, int32_t *value, int32_t *locked, int32_t *turned);
extern const core_knob_draw_t core_knob_draws[];    /* zero-terminated */

void core_knob_draw_adjust(int32_t *args)
{
    const core_knob_draw_t *d;
    int32_t turned = (args[8] & 0xff) != 0;
    for (d = core_knob_draws; *d; d++)
        if ((*d)(args[4], &args[5], &args[7], &turned) == 1) {
            args[8] = turned != 0;      /* stock reads its byte */
            return;
        }
}

/* (0.34) core_knob_overdraws (pages.h): each entry draws over the
 * knob stock has just drawn: the screen's bitmap, the knob's centre (cx,
 * cy, as stock's draw has them), its id, compact (SMPL page 2's knobs, no
 * dial) and locked (drawn inverted) */
typedef void (*core_knob_overdraw_t)(void *gfx, int32_t cx, int32_t cy, int32_t id, int32_t compact,
                                     int32_t locked);
extern const core_knob_overdraw_t core_knob_overdraws[];    /* zero-terminated */

void core_knob_draw_after(int32_t *args)
{
    const core_knob_overdraw_t *d;
    for (d = core_knob_overdraws; *d; d++)
        (*d)((void *)args[1], args[2], args[3], args[4], (args[9] & 0xff) != 0, (args[7] & 0xff) != 0);
}
