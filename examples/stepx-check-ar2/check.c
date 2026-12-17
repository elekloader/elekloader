/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * stepx-check: a test for core-ar2's per-step fields ("scope": "step"). Two
 * of them, xc_a (8 bits) and xc_b (5 bits). STEPX CHECK in SETTINGS writes
 * track 1 (BD) of the pattern playing (core_pattern_now): step s gets
 * xc_a = s + 1 and xc_b = 31 - s % 16, through core_store_set_at.
 *
 * The bottom edge then shows BD's steps 1..16 (y counts from the bottom
 * row): xc_a's at x 0..47, a column 2 pixels wide every 3, its height the
 * value (up to 16, with a pixel at y 17 above it when the value is past
 * 16); xc_b's at x 64..111, its height the value less 15 (0 below 16). A
 * bar at x 120..123 shows that the core lost a per-step value
 * (core_stepx_dropped, a weak import). A pixel at y 17 above an xc_b
 * column marks a step with a trig (bit 0 of the step's flag word, at the
 * start of the track in the live pattern), stock's own record of where the
 * trigs are, to compare a move with. The values are read in the
 * background, a step every UI tick, and the screen is redrawn only when one
 * changes.
 */
#include "analog-rytm-mk2/store.h"
#include "analog-rytm-mk2/seq.h"

typedef void (*fillrect_t)(void *bmp, int x0, int y0, int x1, int y1, int colour);
#define FILLRECT ((fillrect_t)FILLRECT_AT)

#define LIVE 0x407c89cb
#define LIVE_PAT(p) ((void *)(LIVE + 24 + 85760 * (p)))  /* 0 the playing copy, p + 1 pattern p */
#define SHOWN 16

STORE_FIELD(xc_a);
STORE_FIELD(xc_b);

extern void core_additem(void *menu, const void *row);
extern void xc_label(void);
extern volatile unsigned core_stepx_dropped;

static volatile unsigned char xa[SHOWN], xb[SHOWN], xt[SHOWN], lost;

static void *current(void)
{
    int p = core_pattern_now();
    return LIVE_PAT(p < 0 ? 1 : p + 1);
}

static void xc_select(void)
{
    void *item = current();
    unsigned s;
    for (s = 0; s < 64; s++) {
        core_store_set_at(STORE(xc_a), item, 0, s, s + 1);
        core_store_set_at(STORE(xc_b), item, 0, s, 31 - s % 16);
    }
}

static int xc_nothing(void)
{
    return 0;
}

static const void *const xc_row[4] = {
    (const void *)xc_label, (const void *)xc_select,
    (const void *)xc_nothing, (const void *)xc_nothing,
};

void xc_settings(void *menu)
{
    core_additem(menu, xc_row);
}

void xc_tick(void *ctrl)
{
    static unsigned s;
    void *item = current();
    unsigned a = core_store_get_at(STORE(xc_a), item, 0, s), b = core_store_get_at(STORE(xc_b), item, 0, s);
    unsigned t = ((volatile unsigned short *)item)[s] & 1;
    int redraw = 0;
    if (xa[s] != a || xb[s] != b || xt[s] != t) {
        xa[s] = (unsigned char)a;
        xb[s] = (unsigned char)b;
        xt[s] = (unsigned char)t;
        redraw = 1;
    }
    if (s == SHOWN - 1 && lost != (core_stepx_dropped != 0)) {
        lost = core_stepx_dropped != 0;
        redraw = 1;
    }
    s = (s + 1) % SHOWN;
    if (redraw)
        *((volatile unsigned char *)ctrl + 0x20) = 1;
}

void xc_draw(void *bmp, void *ctrl)
{
    int i, h;
    (void)ctrl;
    FILLRECT(bmp, 0, 0, 127, 17, 0);
    for (i = 0; i < SHOWN; i++) {
        h = xa[i] > 16 ? 16 : xa[i];
        if (h)
            FILLRECT(bmp, 3 * i, 0, 3 * i + 1, h - 1, 1);
        if (xa[i] > 16)
            FILLRECT(bmp, 3 * i, 17, 3 * i + 1, 17, 1);
        h = xb[i] > 15 ? xb[i] - 15 : 0;
        if (h)
            FILLRECT(bmp, 64 + 3 * i, 0, 65 + 3 * i, h - 1, 1);
        if (xt[i])
            FILLRECT(bmp, 64 + 3 * i, 17, 65 + 3 * i, 17, 1);
    }
    if (lost)
        FILLRECT(bmp, 120, 0, 123, 15, 1);
}
