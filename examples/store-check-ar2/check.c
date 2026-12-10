/* SPDX-License-Identifier: GPL-2.0-or-later */
/* store-check: the smallest user of core-ar2's mod storage (core 0.3).
 *
 * mod.json declares a field in every scope, and elekloader gives each one a
 * symbol whose value is the field's descriptor. STORE CHECK in SETTINGS
 * writes a marker into every field of every item, through core_store_set:
 * the pattern tracks and patterns of the 128 live patterns (the working
 * pattern is left out: stock rebuilds it from the current pattern), the
 * sounds of every live kit and of the pool, every live kit, the four global
 * slots and the project. Seven columns at the bottom left of the screen, left
 * to right: pattern tracks, patterns, kit sounds, pool sounds, kits, globals,
 * project; each grows a pixel for every marker core_store_get no longer
 * reads back, up to 16, counted one column every fourth UI tick (from 1.2).
 * A 3x3 square at the right end of the same edge changes each time all seven
 * have been counted (about every 1.4 s) while it runs.
 *
 * It also hears ev_project: to the right of the columns, a bar as long as the
 * number of project events so far (mod 16, two pixels each), and beside it a
 * dot when the last one was a load (none for CREATE NEW) and one dot for each
 * scope it dropped: global, track, pattern, project.
 *
 * From 1.4 (core-ar2 0.28; weak imports, so an older core shows nothing),
 * above the project events and right of them (x 64..124, y 6..16): a bar
 * two pixels for each item the core's last scan saw naming no extension
 * record (junk: garbage, or a paste from another project), up to 30; the
 * record handles the working kit and the working pattern name, 12 bits each
 * (most significant first, a 2-pixel block a set bit), each followed by a
 * mark when that handle is junk; the last load's result as two blocks
 * (left: records loaded; right: none, a project with no extension or
 * another's stamp; both: failed) and a block when it found a bad sector;
 * and at x 118..123 an eighth column for the array, blob and wide field.
 */
#include "analog-rytm-mk2/store.h"

typedef void (*fillrect_t)(void *bmp, int x0, int y0, int x1, int y1, int colour);
#define FILLRECT ((fillrect_t)FILLRECT_AT)

#define LIVE 0x407c89cb
#define LIVE_PAT(p) ((void *)(LIVE + 24 + 85760 * (p)))
#define LIVE_KIT(k) ((unsigned char *)((k) < 0 ? LIVE + 0xa8cf18 : LIVE + 0xadc098 + 2531 * (k)))
#define LIVE_KIT_SOUND(k, s) ((void *)(LIVE_KIT(k) + 42 + 152 * (s)))
#define LIVE_POOL(i) ((void *)(LIVE + 0xb4b27c + 152 * (i)))

STORE_FIELD(sc_track);
STORE_FIELD(sc_pattern);
STORE_FIELD(sc_sound);
STORE_FIELD(sc_sound_b);
STORE_FIELD(sc_kit_a);
STORE_FIELD(sc_kit_b);
STORE_FIELD(sc_global_a);
STORE_FIELD(sc_global_b);
STORE_FIELD(sc_project_a);
STORE_FIELD(sc_project_b);
/* (1.4) in the project's extension record: an array, a byte blob and a
 * field past bit 65536 (core-ar2 0.28's core_ext_fields) */
STORE_FIELD(sc_array);
STORE_FIELD(sc_blob);
STORE_FIELD(sc_wide);
/* (1.5) a sound field in the sound's extension record ("inline": false),
 * which a +Drive library sound keeps only with core-ar2 0.30's libkeep.c */
STORE_FIELD(sc_sound_x);
#define SC_ARRAY_N 300
#define SC_BLOB_N 1000

extern void core_additem(void *menu, const void *row);
extern void sc_label(void);

static volatile unsigned sc_ticks;
/* (1.3) core-ar2 0.28's count of extension writes it had to drop; a weak
 * import, so it reads 0 on a core without it */
extern volatile unsigned core_ext_dropped;
static volatile unsigned char sc_lost;
/* (1.4) core-ar2 0.28's stats */
extern volatile unsigned core_ext_junk, core_ext_bad, core_ext_last, core_ext_hf[3], core_ext_hn[3];
static volatile unsigned sc_junk, sc_last, sc_bad_sectors, sc_hkit, sc_hpat;
/* (1.5) the working kit's track 1 sound: its inline fields (bit 0) and its
 * extension field (bit 1) read the markers STORE CHECK gave it */
static volatile unsigned sc_t1;
volatile unsigned sc_proj_n, sc_proj_how, sc_proj_dropped;

void sc_project(int how, unsigned dropped)
{
    sc_proj_how = how;
    sc_proj_dropped = dropped;
    sc_proj_n++;
}

static int walk(int col, int mode);
static int one(unsigned field, unsigned salt, void *item, int index, unsigned n, int mode);

/* (1.4) the record handle item names (k: 1 kit, 2 pattern), bit 12 set
 * when it is junk; 0 for none or a core without the stats */
static unsigned handle(int k, void *item)
{
    unsigned h;
    if (!core_ext_hf[k])
        return 0;
    h = core_store_get(core_ext_hf[k], item, 0);
    return (h & 0xfff) | (h > core_ext_hn[k]) << 12;
}

/* the columns' counts, from the last walk of each: the draw only shows them,
 * so a frame costs no more than stock's (walking every column each frame
 * kept the CPU busy enough to stall an OS upgrade) */
static volatile unsigned char sc_bad[8];
static volatile unsigned sc_rounds;

void sc_tick(void *ctrl)
{
    static int col, redraw;
    int bad;
    if ((++sc_ticks & 3) != 0)
        return;
    /* a column every fourth tick: all eight in 1.6 s */
    bad = walk(col, 1);
    if (bad > 16)
        bad = 16;
    if (sc_bad[col] != bad) {
        sc_bad[col] = bad;
        redraw = 1;
    }
    if (col == 7) {
        sc_lost = core_ext_dropped != 0;
        sc_junk = core_ext_junk;
        sc_last = core_ext_last;
        sc_bad_sectors = core_ext_bad;
        sc_hkit = handle(1, LIVE_KIT(-1));
        sc_hpat = handle(2, LIVE_PAT(0));
        sc_t1 = (!one(STORE(sc_sound), 3, LIVE_KIT_SOUND(-1, 0), 0, 0, 1)
                 && !one(STORE(sc_sound_b), 4, LIVE_KIT_SOUND(-1, 0), 0, 0, 1))
              | !one(STORE(sc_sound_x), 13, LIVE_KIT_SOUND(-1, 0), 0, 0, 1) << 1;
        sc_rounds++;
        redraw = 1;
    }
    col = col == 7 ? 0 : col + 1;
    /* the screen is redrawn only when something it shows has changed: every
     * forced redraw sends the panel bytes, and stock's reset after an OS
     * upgrade waits for those with interrupts masked */
    if (redraw) {
        *((volatile unsigned char *)ctrl + 0x20) = 1;
        redraw = 0;
    }
}

/* a marker for item n of a field, cut to the field's width, never 0. From
 * 1.3 it depends on the field's width and its own salt, not on its
 * descriptor, so a build that moves the field (core-ar2 0.28's extension)
 * expects the same markers an older build wrote */
static unsigned mark(unsigned field, unsigned salt, unsigned n)
{
    unsigned w = STORE_BITS(field), v = (n + 1) * 2654435761u ^ salt * 0x9e3779b9u ^ w << 24;
    v = w < 32 ? v & ((1u << w) - 1) : v;
    return v ? v : 1;
}

/* mode 0 writes the markers, mode 1 counts the ones that read back wrong */
static int one(unsigned field, unsigned salt, void *item, int index, unsigned n, int mode)
{
    if (mode == 0) {
        core_store_set(field, item, index, mark(field, salt, n));
        return 0;
    }
    return core_store_get(field, item, index) != mark(field, salt, n);
}

/* (1.4) the extension column: the array's elements, the blob's bytes and
 * the wide field, written (mode 0) or counted (mode 1) */
static int extension(int mode)
{
    unsigned char buf[64];
    unsigned e, i, k, v;
    int bad = 0;
    for (e = 0; e < SC_ARRAY_N; e++) {
        v = mark(STORE(sc_array), 11, e);
        if (mode == 0)
            core_store_set_at(STORE(sc_array), 0, 0, e, v);
        else
            bad += core_store_get_at(STORE(sc_array), 0, 0, e) != v;
    }
    for (i = 0; i < SC_BLOB_N; i += k) {
        k = SC_BLOB_N - i < sizeof buf ? SC_BLOB_N - i : sizeof buf;
        if (mode == 0) {
            for (e = 0; e < k; e++)
                buf[e] = (unsigned char)((i + e) * 13 + 7);
            core_store_write(STORE(sc_blob), 0, 0, buf, i, k);
        } else {
            if (core_store_read(STORE(sc_blob), 0, 0, buf, i, k) != (int)k)
                bad += k;
            else
                for (e = 0; e < k; e++)
                    bad += buf[e] != (unsigned char)((i + e) * 13 + 7);
        }
    }
    bad += one(STORE(sc_wide), 12, 0, 0, 0, mode);
    return bad;
}

static int walk(int col, int mode)
{
    int a, b, bad = 0;
    switch (col) {
    case 7:
        return extension(mode);
    case 0:
        for (a = 1; a < 129; a++)
            for (b = 0; b < 13; b++)
                bad += one(STORE(sc_track), 1, LIVE_PAT(a), b, 13 * a + b, mode);
        break;
    case 1:
        for (a = 1; a < 129; a++)
            bad += one(STORE(sc_pattern), 2, LIVE_PAT(a), 0, a, mode);
        break;
    case 2:
        for (a = -1; a < 128; a++)
            for (b = 0; b < 12; b++) {
                bad += one(STORE(sc_sound), 3, LIVE_KIT_SOUND(a, b), 0, 12 * (a + 1) + b, mode);
                bad += one(STORE(sc_sound_b), 4, LIVE_KIT_SOUND(a, b), 0, 12 * (a + 1) + b, mode);
                bad += one(STORE(sc_sound_x), 13, LIVE_KIT_SOUND(a, b), 0, 12 * (a + 1) + b, mode);
            }
        break;
    case 3:
        for (a = 0; a < 128; a++) {
            bad += one(STORE(sc_sound), 3, LIVE_POOL(a), 0, 2000 + a, mode);
            bad += one(STORE(sc_sound_b), 4, LIVE_POOL(a), 0, 2000 + a, mode);
            bad += one(STORE(sc_sound_x), 13, LIVE_POOL(a), 0, 2000 + a, mode);
        }
        break;
    case 4:
        for (a = -1; a < 128; a++) {
            bad += one(STORE(sc_kit_a), 5, LIVE_KIT(a), 0, a + 1, mode);
            bad += one(STORE(sc_kit_b), 6, LIVE_KIT(a), 0, a + 1, mode);
        }
        break;
    case 5:
        for (a = 0; a < 4; a++) {
            bad += one(STORE(sc_global_a), 7, 0, a, a, mode);
            bad += one(STORE(sc_global_b), 8, 0, a, a, mode);
        }
        break;
    default:
        bad += one(STORE(sc_project_a), 9, 0, 0, 0, mode);
        bad += one(STORE(sc_project_b), 10, 0, 0, 0, mode);
        break;
    }
    return bad;
}

static void sc_select(void)
{
    int col;
    for (col = 0; col < 8; col++)
        walk(col, 0);
}

static int sc_nothing(void)
{
    return 0;
}

static const void *const sc_row[4] = {
    (const void *)sc_label, (const void *)sc_select,
    (const void *)sc_nothing, (const void *)sc_nothing,
};

void sc_settings(void *menu)
{
    core_additem(menu, sc_row);
}

void sc_draw(void *bmp, void *ctrl)
{
    int col, bad;
    (void)ctrl;
    /* y counts from the bottom row: 0..16 is the bottom edge */
    FILLRECT(bmp, 0, 0, 60, 16, 0);
    for (col = 0; col < 7; col++) {
        bad = sc_bad[col];
        if (bad)
            FILLRECT(bmp, 8 * col, 0, 8 * col + 5, bad - 1, 1);
    }
    if (sc_lost)                         /* (1.3) the core dropped writes */
        FILLRECT(bmp, 56, 0, 59, 15, 1);
    FILLRECT(bmp, 64, 0, 100, 16, 0);
    if (sc_proj_n & 15)
        FILLRECT(bmp, 64, 0, 64 + 2 * (sc_proj_n & 15) - 1, 1, 1);
    if (sc_proj_how == CORE_PROJECT_LOADED)
        FILLRECT(bmp, 64, 4, 65, 5, 1);
    for (col = 0; col < 4; col++)
        if (sc_proj_dropped & STORE_DROPPED(col ? STORE_TRACK + col - 1 : STORE_GLOBAL))
            FILLRECT(bmp, 68 + 4 * col, 4, 69 + 4 * col, 5, 1);
    FILLRECT(bmp, 125, 0, 127, 2, sc_rounds & 1);
    /* (1.4) beside the project events, x 64..124 of the same edge (the
     * screen above it is stock's): the junk bar (y 7..8), the working
     * kit's handle (y 14..16) and pattern's (y 10..12), 12 bits each at 3
     * pixels a bit with a junk mark at x 102, and at x 108..124 the last
     * load (y 14..16) and a bad sector (y 10..12) */
    FILLRECT(bmp, 64, 6, 124, 16, 0);
    FILLRECT(bmp, 101, 0, 124, 5, 0);
    bad = sc_junk > 30 ? 30 : sc_junk;
    if (bad)
        FILLRECT(bmp, 64, 7, 63 + 2 * bad, 8, 1);
    for (col = 0; col < 12; col++) {
        if (sc_hkit >> (11 - col) & 1)
            FILLRECT(bmp, 64 + 3 * col, 14, 65 + 3 * col, 16, 1);
        if (sc_hpat >> (11 - col) & 1)
            FILLRECT(bmp, 64 + 3 * col, 10, 65 + 3 * col, 12, 1);
    }
    if (sc_hkit >> 12)
        FILLRECT(bmp, 102, 14, 103, 16, 1);
    if (sc_hpat >> 12)
        FILLRECT(bmp, 102, 10, 103, 12, 1);
    if (sc_last == 1 || sc_last == 3)
        FILLRECT(bmp, 108, 14, 110, 16, 1);
    if (sc_last == 2 || sc_last == 3)
        FILLRECT(bmp, 113, 14, 115, 16, 1);
    if (sc_bad_sectors)
        FILLRECT(bmp, 108, 10, 110, 12, 1);
    /* (1.5) the working kit's track 1 sound reads its markers: x 108..110
     * its inline fields, x 113..115 its extension field (y 0..2) */
    if (sc_t1 & 1)
        FILLRECT(bmp, 108, 0, 110, 2, 1);
    if (sc_t1 & 2)
        FILLRECT(bmp, 113, 0, 115, 2, 1);
    if (sc_bad[7])                       /* the extension column (array, blob, wide field) */
        FILLRECT(bmp, 118, 0, 123, sc_bad[7] - 1, 1);
}
