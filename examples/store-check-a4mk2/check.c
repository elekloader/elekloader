/* SPDX-License-Identifier: GPL-2.0-or-later */
/* store-check: the smallest user of core-a4mk2's mod storage (core-a4mk2 0.1, the
 * Analog Four MKII; the Analog Rytm MKII's store-check with the A4's objects).
 *
 * mod.json declares a field in every scope, and elekloader gives each one a
 * symbol whose value is the field's descriptor. STORE CHECK in SETTINGS
 * writes a marker into every field of every item, through core_store_set:
 * the 6 tracks and the pattern of each of the 128 live patterns (the working
 * copy at the live project +0x10 is left out, as on the Rytm), the 4 sounds
 * of every live kit in both of the A4's kit arrays (the kits as edited, and
 * as last saved: a project save writes the second, and the edited copy of
 * the current kit), every sound of the pool, those kits, the four global
 * slots and the project. Seven columns at the top left of the screen, left
 * to right: pattern tracks, patterns, kit sounds, pool sounds, kits, globals,
 * project; each grows a pixel for every marker core_store_get no longer
 * reads back, up to 16. A 3x3 square at the right end of the same edge
 * changes each time the columns have all been counted.
 *
 * It also hears ev_project: to the right of the columns, a bar as long as the
 * number of project events so far (mod 16, two pixels each), and beside it a
 * dot when the last one was a load (none for CREATE NEW) and one dot for each
 * scope it dropped: global, track, pattern, project.
 *
 * From 1.1 (core-a4mk2 0.14; weak imports, so an older core shows nothing)
 * it reads the extension as store-check-ar2 1.4 does. From 1.2 that
 * readout sits right of the project events (x 64..124, y 47..57, under the
 * screen's top edge), so it covers no stock prompt: a bar two pixels for each item the core's last
 * scan saw naming no extension record (junk: garbage, or a paste from
 * another project), up to 26; the record handles the current kit and the
 * working pattern name, 12 bits each (most significant first, a 2-pixel
 * block a set bit), each followed by a mark when that handle is junk; the
 * last load's result as two blocks (left: records loaded; right: none, a
 * project with no extension or another's stamp; both: failed) and a block
 * when it found a bad sector; and at x 118..123 an eighth column for an
 * array, a byte blob and a wide field in the project's extension.
 */
#include "analog-four-mk2/store.h"

typedef void (*fillrect_t)(void *bmp, int x0, int y0, int x1, int y1, int colour);
#define FILLRECT ((fillrect_t)FILLRECT_AT)

#define LIVE 0x40653c4c                  /* the live project */
#define LIVE_PAT(p) ((void *)(LIVE + 0x10 + 0x16fda * (p)))   /* 1..128: the patterns */
/* kits 0..127 as edited, 128..255 as saved */
#define LIVE_KIT(k) ((unsigned char *)(LIVE + 0xb95cea + 0x960 * ((k) & 127) + ((k) >> 7) * 0x4b000))
#define LIVE_KIT_SOUND(k, s) ((void *)(LIVE_KIT(k) + 0x1c + 0x152 * (s)))
#define LIVE_POOL(i) ((void *)(LIVE + 0xc4bd4e + 0x152 * (i)))

STORE_FIELD(sc_track);
STORE_FIELD(sc_pattern);
STORE_FIELD(sc_sound);
STORE_FIELD(sc_kit_a);
STORE_FIELD(sc_kit_b);
STORE_FIELD(sc_global_a);
STORE_FIELD(sc_global_b);
STORE_FIELD(sc_project_a);
STORE_FIELD(sc_project_b);
/* (1.2) in the project's extension record: an array, a byte blob and a
 * field past bit 65536 (core-a4mk2 0.14's core_ext_fields) */
STORE_FIELD(sc_array);
STORE_FIELD(sc_blob);
STORE_FIELD(sc_wide);
#define SC_ARRAY_N 300
#define SC_BLOB_N 1000

extern void core_additem(void *menu, const void *row);
extern void sc_label(void);

static volatile unsigned sc_ticks;
static int walk(int col, int mode);
/* (1.1) core-a4mk2 0.14's stats, weak imports: 0 on an older core */
extern volatile unsigned core_ext_junk, core_ext_bad, core_ext_last, core_ext_hf[3], core_ext_hn[3];
#define CURRENT_KIT (*(volatile unsigned *)(0x4045c974 + 0x199330))   /* the stored project's current kit */
volatile unsigned sc_proj_n, sc_proj_how, sc_proj_dropped;

void sc_project(int how, unsigned dropped)
{
    sc_proj_how = how;
    sc_proj_dropped = dropped;
    sc_proj_n++;
}


/* a marker for item n of a field, cut to the field's width, never 0 */
static unsigned mark(unsigned field, unsigned n)
{
    unsigned w = STORE_BITS(field), v = (n + 1) * 2654435761u ^ field;
    v = w < 32 ? v & ((1u << w) - 1) : v;
    return v ? v : 1;
}

/* mode 0 writes the markers, mode 1 counts the ones that read back wrong */
static int one(unsigned field, void *item, int index, unsigned n, int mode)
{
    if (mode == 0) {
        core_store_set(field, item, index, mark(field, n));
        return 0;
    }
    return core_store_get(field, item, index) != mark(field, n);
}

/* (1.2) the extension column: the array's elements, the blob's bytes and
 * the wide field, written (mode 0) or counted (mode 1) */
static int extension(int mode)
{
    unsigned char buf[64];
    unsigned e, i, k, v;
    int bad = 0;
    for (e = 0; e < SC_ARRAY_N; e++) {
        v = mark(STORE(sc_array), 3000 + e);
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
    bad += one(STORE(sc_wide), 0, 0, 0, mode);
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
            for (b = 0; b < 6; b++)
                bad += one(STORE(sc_track), LIVE_PAT(a), b, 6 * a + b, mode);
        break;
    case 1:
        for (a = 1; a < 129; a++)
            bad += one(STORE(sc_pattern), LIVE_PAT(a), 0, a, mode);
        break;
    case 2:
        for (a = 0; a < 256; a++)
            for (b = 0; b < 4; b++)
                bad += one(STORE(sc_sound), LIVE_KIT_SOUND(a, b), 0, 4 * (a & 127) + b, mode);
        break;
    case 3:
        for (a = 0; a < 128; a++)
            bad += one(STORE(sc_sound), LIVE_POOL(a), 0, 2000 + a, mode);
        break;
    case 4:
        for (a = 0; a < 256; a++) {
            bad += one(STORE(sc_kit_a), LIVE_KIT(a), 0, a & 127, mode);
            bad += one(STORE(sc_kit_b), LIVE_KIT(a), 0, a & 127, mode);
        }
        break;
    case 5:
        for (a = 0; a < 4; a++) {
            bad += one(STORE(sc_global_a), 0, a, a, mode);
            bad += one(STORE(sc_global_b), 0, a, a, mode);
        }
        break;
    default:
        bad += one(STORE(sc_project_a), 0, 0, 0, mode);
        bad += one(STORE(sc_project_b), 0, 0, 0, mode);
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

/* (1.1) the record handle item names (k: 1 kit, 2 pattern), bit 12 set
 * when it is junk; 0 for none or a core without the stats */
static unsigned handle(int k, void *item)
{
    unsigned h;
    if (!core_ext_hf[k] || !item)
        return 0;
    h = core_store_get(core_ext_hf[k], item, 0);
    return (h & 0xfff) | (h > core_ext_hn[k]) << 12;
}

/* (1.3) the columns' counts and the readout, from the last walk of each:
 * the tick walks one column every fourth tick and the draw only shows what
 * it found, as store-check-ar2 does (walking every column each frame held
 * the CPU at 100% on a unit once its fields were in the extension) */
static volatile unsigned char sc_bad[8];
static volatile unsigned sc_rounds, sc_junk, sc_last, sc_bad_sectors, sc_hkit, sc_hpat;

void sc_tick(void *ctrl)
{
    static int col, redraw;
    int bad;
    unsigned k;
    if ((++sc_ticks & 3) != 0)
        return;
    /* a column every fourth tick: all eight in 32 ticks */
    bad = walk(col, 1);
    if (bad > 16)
        bad = 16;
    if (sc_bad[col] != bad) {
        sc_bad[col] = bad;
        redraw = 1;
    }
    if (col == 7) {
        k = CURRENT_KIT;
        sc_junk = core_ext_junk;
        sc_last = core_ext_last;
        sc_bad_sectors = core_ext_bad;
        sc_hkit = handle(1, k < 128 ? LIVE_KIT(k) : 0);
        sc_hpat = handle(2, LIVE_PAT(0));
        sc_rounds++;
        redraw = 1;
    }
    col = col == 7 ? 0 : col + 1;
    /* the screen is redrawn only when something it shows has changed (and
     * once a round, for the blinking square) */
    if (redraw) {
        *((volatile unsigned char *)ctrl + 0x20) = 1;
        redraw = 0;
    }
}

void sc_draw(void *bmp, void *ctrl)
{
    int col, bad;
    (void)ctrl;
    FILLRECT(bmp, 0, 47, 60, 63, 0);
    for (col = 0; col < 7; col++) {
        bad = sc_bad[col];
        if (bad)
            FILLRECT(bmp, 8 * col, 64 - bad, 8 * col + 5, 63, 1);
    }
    FILLRECT(bmp, 64, 47, 100, 63, 0);
    if (sc_proj_n & 15)
        FILLRECT(bmp, 64, 62, 64 + 2 * (sc_proj_n & 15) - 1, 63, 1);
    if (sc_proj_how == CORE_PROJECT_LOADED)
        FILLRECT(bmp, 64, 58, 65, 59, 1);
    for (col = 0; col < 4; col++)
        if (sc_proj_dropped & STORE_DROPPED(col ? STORE_TRACK + col - 1 : STORE_GLOBAL))
            FILLRECT(bmp, 68 + 4 * col, 58, 69 + 4 * col, 59, 1);
    FILLRECT(bmp, 125, 61, 127, 63, sc_rounds & 1);
    /* the extension readout beside the project events (y counts up from
     * the bottom row, as the columns' does): the junk bar (y 55..56), the
     * current kit's handle (y 47..49) and the working pattern's (y 51..53),
     * 12 bits each at 3 pixels a bit with a junk mark at x 102, at x
     * 108..115 the last load (y 47..49) and a bad sector (y 51..53), and
     * the extension column at x 118..123 */
    FILLRECT(bmp, 64, 47, 124, 57, 0);
    FILLRECT(bmp, 101, 58, 124, 63, 0);
    bad = sc_junk > 26 ? 26 : (int)sc_junk;
    if (bad)
        FILLRECT(bmp, 64, 55, 63 + 2 * bad, 56, 1);
    for (col = 0; col < 12; col++) {
        if (sc_hkit >> (11 - col) & 1)
            FILLRECT(bmp, 64 + 3 * col, 47, 65 + 3 * col, 49, 1);
        if (sc_hpat >> (11 - col) & 1)
            FILLRECT(bmp, 64 + 3 * col, 51, 65 + 3 * col, 53, 1);
    }
    if (sc_hkit >> 12)
        FILLRECT(bmp, 102, 47, 103, 49, 1);
    if (sc_hpat >> 12)
        FILLRECT(bmp, 102, 51, 103, 53, 1);
    if (sc_last == 1 || sc_last == 3)
        FILLRECT(bmp, 108, 47, 110, 49, 1);
    if (sc_last == 2 || sc_last == 3)
        FILLRECT(bmp, 113, 47, 115, 49, 1);
    if (sc_bad_sectors)
        FILLRECT(bmp, 108, 51, 110, 53, 1);
    if (sc_bad[7])
        FILLRECT(bmp, 118, 64 - sc_bad[7], 123, 63, 1);
}
