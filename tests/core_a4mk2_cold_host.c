/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's cold blobs (mods/core-a4mk2/cold.c, 0.15) on a computer,
 * against a sparse fake card of the region's 130 areas that starts full of
 * factory bytes and can lose power after any write or tear the write it dies
 * in. tests/test_core_a4mk2_cold.py builds and runs it: "ok NAME" or
 * "FAIL NAME: why" for each scenario. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../mods/core-a4mk2/cold.h"

#define CARD (COLD_AREAS * COLD_AREA)
#define WA COLD_SLOTS                   /* the working area beside state slot A */
#define WB (COLD_SLOTS + 1)
#define PB 3000                         /* the layout: project bytes, a global slot's */
#define GB 1200

static unsigned char *card[CARD];
static long limit = -1;                 /* writes left before the power goes; -1: no cut */
static int tear;
static long fail_after = -1;            /* writes left before one fails (the device answers an error) */
static long writes, area_writes[COLD_AREAS];

static void factory_bytes(unsigned s, unsigned char *b)
{
    unsigned i, v = s * 2654435761u + 7;
    for (i = 0; i < COLD_SECTOR; i++) {
        v = v * 1103515245u + 12345u;
        b[i] = v >> 16;
    }
}

static int rd(void *ctx, unsigned s, unsigned char *buf)
{
    (void)ctx;
    if (s >= CARD)
        return -1;
    if (card[s])
        memcpy(buf, card[s], COLD_SECTOR);
    else
        factory_bytes(s, buf);
    return 0;
}

static int wr(void *ctx, unsigned s, const unsigned char *buf)
{
    (void)ctx;
    if (s >= CARD)
        return -1;
    if (limit == 0)
        return 0;                       /* the power is gone: nothing lands, nobody hears back */
    if (fail_after >= 0 && fail_after-- == 0)
        return -1;
    if (!card[s]) {
        card[s] = malloc(COLD_SECTOR);
        factory_bytes(s, card[s]);
    }
    writes++;
    area_writes[s / COLD_AREA]++;
    if (limit > 0 && --limit == 0 && tear) {
        memcpy(card[s], buf, COLD_SECTOR / 2);
        return 0;
    }
    memcpy(card[s], buf, COLD_SECTOR);
    return 0;
}

static unsigned mask(void *ctx) { (void)ctx; return 0; }
static void unmask(void *ctx, unsigned was) { (void)ctx; (void)was; }
static const struct ext_io io = {rd, wr, mask, unmask, 0};

static void factory(void)
{
    unsigned s;
    for (s = 0; s < CARD; s++) {
        free(card[s]);
        card[s] = 0;
    }
    limit = -1;
    tear = 0;
    fail_after = -1;
    writes = 0;
    memset(area_writes, 0, sizeof area_writes);
}

/* a snapshot of the card, to run one scenario again from the same start */
static unsigned char **snap(void)
{
    unsigned s;
    unsigned char **c = calloc(CARD, sizeof *c);
    for (s = 0; s < CARD; s++)
        if (card[s]) {
            c[s] = malloc(COLD_SECTOR);
            memcpy(c[s], card[s], COLD_SECTOR);
        }
    return c;
}

static void restore(unsigned char **c)
{
    unsigned s;
    for (s = 0; s < CARD; s++) {
        free(card[s]);
        card[s] = 0;
        if (c[s]) {
            card[s] = malloc(COLD_SECTOR);
            memcpy(card[s], c[s], COLD_SECTOR);
        }
    }
    limit = -1;
    tear = 0;
}

static void unsnap(unsigned char **c)
{
    unsigned s;
    for (s = 0; s < CARD; s++)
        free(c[s]);
    free(c);
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s: ", name); printf(__VA_ARGS__); printf("\n"); fails++; return; } } while (0)

static struct cold_layout L;

static struct cold *fresh(unsigned gp, unsigned gg)
{
    struct cold *c = calloc(1, sizeof *c);
    cold_layout_from(&L, PB, gp << 24 | gg << 16 | GB);
    cold_setup(c, &L, 0);
    return c;
}

/* the project's bytes as value v wrote them, from at for n */
static void pattern(unsigned char *b, unsigned at, unsigned n, unsigned v)
{
    unsigned i;
    for (i = 0; i < n; i++)
        b[i] = (unsigned char)((at + i) * 31 + v * 7 + 1);
}

static int put(struct cold *c, unsigned at, unsigned n, unsigned v)
{
    unsigned char b[PB];
    pattern(b, at, n, v);
    return cold_write(c, &io, cold_where(c, CS_PROJECT, 0, at, n), b, n) == (int)n;
}

/* the project's bytes [at, at + n) read v's (0: all zero) */
static int is(struct cold *c, unsigned at, unsigned n, unsigned v)
{
    unsigned char b[PB], w[PB];
    if (cold_read(c, &io, cold_where(c, CS_PROJECT, 0, at, n), b, n) != (int)n)
        return 0;
    if (!v) {
        memset(w, 0, n);
    } else
        pattern(w, at, n, v);
    return !memcmp(b, w, n);
}

/* global slot g's bytes [at, at + n) written with v, or read v's (0: zeros) */
static int gput(struct cold *c, unsigned g, unsigned at, unsigned n, unsigned v)
{
    unsigned char b[GB];
    pattern(b, at + g * 977, n, v);
    return cold_write(c, &io, cold_where(c, CS_GLOBAL, g, at, n), b, n) == (int)n;
}

static int gis(struct cold *c, unsigned g, unsigned at, unsigned n, unsigned v)
{
    unsigned char b[GB], w[GB];
    if (cold_read(c, &io, cold_where(c, CS_GLOBAL, g, at, n), b, n) != (int)n)
        return 0;
    if (!v)
        memset(w, 0, n);
    else
        pattern(w, at + g * 977, n, v);
    return !memcmp(b, w, n);
}

static void t_roundtrip(void)
{
    const char *name = "a cold blob reads zeros first, then what was written, across sectors";
    struct cold *c;
    unsigned char b[GB];
    factory();
    c = fresh(1, 1);
    CHECK(cold_new(c, &io, WA, 5, 0, 77) == 0, "new");
    CHECK(is(c, 0, PB, 0), "zeros over the factory bytes");
    CHECK(put(c, 400, 1200, 3), "written");
    CHECK(is(c, 400, 1200, 3) && is(c, 0, 400, 0) && is(c, 1600, PB - 1600, 0), "read back, the rest zeros");
    memset(b, 0xa5, GB);
    CHECK(cold_write(c, &io, cold_where(c, CS_GLOBAL, 3, 0, GB), b, GB) == GB, "global slot 3 written");
    memset(b, 0, GB);
    CHECK(cold_read(c, &io, cold_where(c, CS_GLOBAL, 3, 0, GB), b, GB) == GB && b[0] == 0xa5 && b[GB - 1] == 0xa5,
          "global slot 3 read");
    CHECK(cold_read(c, &io, cold_where(c, CS_GLOBAL, 2, 0, GB), b, GB) == GB && !b[0] && !b[GB - 1],
          "global slot 2 zeros");
    CHECK(cold_where(c, CS_PROJECT, 0, PB - 10, 11) == ~0u && cold_where(c, CS_GLOBAL, 4, 0, 1) == ~0u,
          "past the layout: refused");
    free(c);
    printf("ok %s\n", name);
}

/* a project saved to slot 5 with v=1 everywhere, stamp (9, 1) */
static struct cold *saved5(void)
{
    struct cold *c = fresh(1, 1);
    cold_new(c, &io, WA, 9, 0, 70);
    put(c, 0, PB, 1);
    cold_save(c, &io, 5, 9, 1, 71);
    return c;
}

static void t_overlay(void)
{
    const char *name = "a load copies nothing; a save into the loaded slot copies only the changed sectors";
    struct cold *c;
    long w5;
    factory();
    free(saved5());
    c = fresh(1, 1);
    memset(area_writes, 0, sizeof area_writes);
    CHECK(cold_load(c, &io, WB, 5, 9, 1, 80) == EXT_LOADED, "loaded");
    CHECK(area_writes[5] == 0 && area_writes[WB] <= 2, "a load writes only the working header (%ld, %ld)",
          area_writes[5], area_writes[WB]);
    CHECK(is(c, 0, PB, 1), "the slot's bytes, through the overlay");
    CHECK(put(c, 1000, 10, 2), "a change in one sector");
    CHECK(area_writes[5] == 0, "the slot untouched by a write");
    CHECK(is(c, 1000, 10, 2) && is(c, 0, 1000, 1) && is(c, 1010, PB - 1010, 1), "the change over the slot");
    w5 = area_writes[5];
    CHECK(cold_save(c, &io, 5, 9, 2, 81) == 0, "saved");
    CHECK(area_writes[5] - w5 == 3, "one sector, one map sector and a header copy to the slot (%ld)",
          area_writes[5] - w5);
    free(c);
    c = fresh(1, 1);
    CHECK(cold_load(c, &io, WA, 5, 9, 1, 82) == EXT_LOADED && is(c, 0, PB, 1),
          "the old stamp still loads the old bytes (stock's slot may still hold it)");
    CHECK(cold_load(c, &io, WA, 5, 9, 3, 82) == EXT_DEFAULTS && is(c, 0, PB, 0), "zeros under another stamp");
    CHECK(cold_load(c, &io, WA, 5, 9, 2, 83) == EXT_LOADED, "the new stamp loads");
    CHECK(is(c, 1000, 10, 2) && is(c, 0, 1000, 1), "the save's bytes");
    free(c);
    printf("ok %s\n", name);
}

static void t_save_as(void)
{
    const char *name = "SAVE AS and a new project's save copy every sector; the copy is the new base";
    struct cold *c;
    factory();
    c = saved5();
    CHECK(put(c, 10, 5, 4), "changed");
    CHECK(cold_save(c, &io, 7, 33, 1, 90) == 0, "saved as slot 7");
    CHECK(c->base == 7, "slot 7 is the base");
    free(c);
    c = fresh(1, 1);
    CHECK(cold_load(c, &io, WB, 7, 33, 1, 91) == EXT_LOADED && !c->bad, "slot 7 loads, no sector failed (%u)",
          c->bad);
    CHECK(is(c, 10, 5, 4) && is(c, 0, 10, 1) && is(c, 15, PB - 15, 1), "every byte");
    CHECK(cold_load(c, &io, WB, 5, 9, 1, 92) == EXT_LOADED && is(c, 0, PB, 1), "slot 5 as it was");
    free(c);
    c = fresh(1, 1);
    cold_new(c, &io, WA, 40, 0, 93);
    put(c, 2000, 3, 6);
    CHECK(cold_save(c, &io, 9, 40, 1, 94) == 0, "a new project's first save");
    CHECK(cold_load(c, &io, WB, 9, 40, 1, 95) == EXT_LOADED && is(c, 2000, 3, 6) && is(c, 0, 2000, 0),
          "zeros where nothing was written, over the slot's factory bytes");
    free(c);
    printf("ok %s\n", name);
}

static void t_boot(void)
{
    const char *name = "the boot carries the unsaved changes and the base to this power-on's working area";
    struct cold *c;
    factory();
    free(saved5());
    c = fresh(1, 1);
    cold_load(c, &io, WA, 5, 9, 1, 100);
    put(c, 600, 700, 3);
    free(c);
    c = fresh(1, 1);
    CHECK(cold_boot(c, &io, WB, WB, 9, 1) == EXT_DEFAULTS, "not beside the other state slot");
    CHECK(cold_boot(c, &io, WA, WB, 9, 2) == EXT_DEFAULTS, "not under another stamp");
    CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED, "beside the state slot loaded");
    CHECK(is(c, 600, 700, 3) && is(c, 0, 600, 1) && is(c, 1300, PB - 1300, 1), "the changes over the base");
    put(c, 0, 2, 5);
    free(c);
    c = fresh(1, 1);
    CHECK(cold_boot(c, &io, WB, WA, 9, 1) == EXT_LOADED, "and back");
    CHECK(is(c, 0, 2, 5) && is(c, 600, 700, 3) && is(c, 2, 598, 1), "both power-ons' changes");
    free(c);
    c = fresh(2, 1);
    CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED, "a build that repacked the project's cold scope");
    CHECK(is(c, 0, PB, 0), "that scope at defaults");
    free(c);
    printf("ok %s\n", name);
}

static void t_paste(void)
{
    const char *name = "a paste copies a slot under its stamp; over the live base the base moves to the working area";
    struct cold *c, *d;
    factory();
    c = saved5();
    CHECK(cold_paste(c, &io, 5, 11, 9, 1) == 0, "pasted 5 to 11");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 11, 9, 1, 110) == EXT_LOADED && is(d, 0, PB, 1), "slot 11 holds it");
    cold_new(d, &io, WB, 50, 0, 111);
    put(d, 0, PB, 8);
    cold_save(d, &io, 3, 50, 1, 112);
    free(d);
    CHECK(cold_paste(c, &io, 3, 12, 51, 1) == 0, "a paste whose image is not the slot's saved project");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 12, 51, 1, 113) == EXT_DEFAULTS, "leaves the slot none");
    free(d);
    CHECK(put(c, 20, 4, 2), "the live project changed");
    CHECK(cold_paste(c, &io, 3, 5, 50, 1) == 0, "slot 3 pasted over the live project's base, slot 5");
    CHECK(is(c, 20, 4, 2) && is(c, 0, 20, 1) && is(c, 24, PB - 24, 1), "the live project reads its own bytes");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 5, 50, 1, 114) == EXT_LOADED && is(d, 0, PB, 8), "slot 5 holds slot 3's");
    free(d);
    CHECK(cold_save(c, &io, 5, 9, 2, 115) == 0, "the live project saved over it again");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 5, 9, 2, 116) == EXT_LOADED && is(d, 20, 4, 2) && is(d, 0, 20, 1) &&
          is(d, 24, PB - 24, 1), "every byte of it");
    free(d);
    free(c);
    printf("ok %s\n", name);
}

/* a power cut after k writes of a write, then the boot: each sector reads
 * the old or the new bytes, never another project's */
static void t_cut_write(void)
{
    const char *name = "a cut write leaves each sector old or new";
    unsigned char **s;
    struct cold *c;
    long k, n;
    int t;
    factory();
    c = saved5();
    cold_load(c, &io, WA, 5, 9, 1, 120);
    put(c, 0, 30, 2);                   /* sector 0 mapped, the others not */
    free(c);
    s = snap();
    c = fresh(1, 1);
    cold_boot(c, &io, WA, WA, 9, 1);
    writes = 0;
    put(c, 0, PB, 3);
    n = writes;
    free(c);
    for (t = 0; t < 2; t++)
        for (k = 1; k <= n; k++) {
            restore(s);
            c = fresh(1, 1);
            cold_boot(c, &io, WA, WA, 9, 1);
            limit = k;
            tear = t;
            put(c, 0, PB, 3);
            limit = -1;
            free(c);
            c = fresh(1, 1);
            CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED, "boot after cut %ld (tear %d)", k, t);
            /* sector 0 was mapped: only a torn rewrite of it may read zeros; an unmapped one is old or new */
            CHECK(is(c, 0, 30, 2) || is(c, 0, 30, 3) || (t && is(c, 0, COLD_PAY, 0)),
                  "cut %ld (tear %d): sector 0", k, t);
            CHECK(is(c, 30, COLD_PAY - 30, 1) || is(c, 30, COLD_PAY - 30, 3) || (t && is(c, 0, COLD_PAY, 0)),
                  "cut %ld (tear %d): the rest of sector 0", k, t);
            {
                unsigned at;
                for (at = COLD_PAY; at < PB; at += COLD_PAY) {
                    unsigned m = PB - at < COLD_PAY ? PB - at : COLD_PAY;
                    CHECK(is(c, at, m, 1) || is(c, at, m, 3), "cut %ld (tear %d): sector %u lost", k, t,
                          at / COLD_PAY);
                }
            }
            free(c);
        }
    unsnap(s);
    printf("ok %s\n", name);
}

static void t_cut_save(void)
{
    const char *name = "a cut save: the slot whole under the old stamp or the new; the working project new";
    unsigned char **s;
    struct cold *c;
    long k, n;
    int t, home;
    for (home = 0; home < 2; home++) {
        factory();
        c = saved5();
        put(c, 0, PB, 3);               /* every sector changed since */
        free(c);
        /* slot 6 holds another project's bytes, for SAVE AS to land on */
        c = fresh(1, 1);
        cold_new(c, &io, WB, 60, 0, 130);
        put(c, 0, PB, 7);
        cold_save(c, &io, 6, 60, 1, 131);
        free(c);
        s = snap();
        c = fresh(1, 1);
        cold_boot(c, &io, WA, WA, 9, 1);
        writes = 0;
        cold_save(c, &io, home ? 5 : 6, home ? 9 : 61, home ? 2 : 1, 132);
        n = writes;
        free(c);
        for (t = 0; t < 2; t++)
            for (k = 1; k <= n; k++) {
                unsigned id = home ? 9 : 61, cnt;
                restore(s);
                c = fresh(1, 1);
                cold_boot(c, &io, WA, WA, 9, 1);
                limit = k;
                tear = t;
                cold_save(c, &io, home ? 5 : 6, id, home ? 2 : 1, 132);
                limit = -1;
                free(c);
                /* the working project: stock stamps it after the save, so either stamp; it reads the
                 * new bytes under whichever loads */
                c = fresh(1, 1);
                CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED, "home %d cut %ld (tear %d): the boot under the "
                      "old stamp", home, k, t);
                free(c);
                for (cnt = 1; cnt <= 2; cnt++) {
                    c = fresh(1, 1);
                    if (cold_boot(c, &io, WA, WB, 9, cnt) == EXT_LOADED)
                        CHECK(is(c, 0, PB, 3), "home %d cut %ld (tear %d): the working project, stamp (9, %u)",
                              home, k, t, cnt);
                    free(c);
                }
                c = fresh(1, 1);               /* at home the slot under the old stamp: whole, the old bytes */
                if (home)
                    CHECK(cold_load(c, &io, WB, 5, 9, 1, 1) == EXT_LOADED && is(c, 0, PB, 1),
                          "home cut %ld (tear %d): the slot under the old stamp", k, t);
                free(c);
                c = fresh(1, 1);               /* under the new stamp, if it loads: whole, the new bytes */
                if (cold_load(c, &io, WB, home ? 5 : 6, id, home ? 2 : 1, 1) == EXT_LOADED)
                    CHECK(is(c, 0, PB, 3), "home %d cut %ld (tear %d): the slot under the new stamp", home, k, t);
                free(c);
                c = fresh(1, 1);               /* slot 6 never shows a mix of its own and the new project's */
                if (!home && cold_load(c, &io, WB, 6, 60, 1, 1) == EXT_LOADED)
                    CHECK(is(c, 0, PB, 7), "cut %ld (tear %d): slot 6's old project half overwritten", k, t);
                free(c);
            }
        unsnap(s);
    }
    printf("ok %s\n", name);
}

static void t_cut_boot(void)
{
    const char *name = "a cut boot copy: the next boot reads the same";
    unsigned char **s;
    struct cold *c;
    long k, n;
    int t, r;
    factory();
    free(saved5());
    c = fresh(1, 1);
    cold_load(c, &io, WA, 5, 9, 1, 140);
    put(c, 500, 1500, 3);
    free(c);
    s = snap();
    c = fresh(1, 1);
    writes = 0;
    cold_boot(c, &io, WA, WB, 9, 1);
    n = writes;
    free(c);
    for (t = 0; t < 2; t++)
        for (k = 1; k <= n; k++) {
            restore(s);
            c = fresh(1, 1);
            limit = k;
            tear = t;
            cold_boot(c, &io, WA, WB, 9, 1);
            limit = -1;
            free(c);
            /* stock's state slot write did not happen: the boot loads A again */
            c = fresh(1, 1);
            r = cold_boot(c, &io, WA, WB, 9, 1);
            CHECK(r == EXT_LOADED && is(c, 500, 1500, 3) && is(c, 0, 500, 1) && is(c, 2000, PB - 2000, 1),
                  "cut %ld (tear %d)", k, t);
            free(c);
        }
    unsnap(s);
    printf("ok %s\n", name);
}

static struct cold *fresh_pb(unsigned pb)
{
    struct cold *c = calloc(1, sizeof *c);
    struct cold_layout l;
    cold_layout_from(&l, pb, 1 << 24 | 1 << 16 | GB);
    cold_setup(c, &l, 0);
    return c;
}

static void t_epoch(void)
{
    const char *name = "a grown layout reads zeros, not an earlier project's sectors left in the slot";
    struct cold *c;
    unsigned char b[PB];
    factory();
    c = fresh_pb(2 * PB);
    cold_new(c, &io, WB, 60, 0, 150);
    pattern(b, 0, PB, 7);
    cold_write(c, &io, PB, b, PB);
    put(c, 0, PB, 7);
    cold_save(c, &io, 6, 60, 1, 151);
    free(c);
    c = saved5();
    CHECK(cold_save(c, &io, 6, 61, 1, 152) == 0, "a smaller layout saved as slot 6");
    free(c);
    c = fresh_pb(2 * PB);
    CHECK(cold_load(c, &io, WA, 6, 61, 1, 153) == EXT_LOADED && is(c, 0, PB, 1), "the build that grew the field");
    CHECK(cold_read(c, &io, PB, b, PB) == PB && !b[0] && !b[PB / 2] && !b[PB - 1], "the slot's leftovers read zeros");
    free(c);
    printf("ok %s\n", name);
}

static void t_restart(void)
{
    const char *name = "a working area begun again never takes back an older header copy";
    struct cold *c;
    unsigned k;
    factory();
    free(saved5());
    c = fresh(1, 1);
    cold_load(c, &io, WA, 5, 9, 1, 160);
    for (k = 0; k < 6; k++)
        put(c, k * COLD_PAY, 1, 2);     /* six header copies */
    cold_new(c, &io, WA, 20, 0, 161);   /* one header copy; the other holds the old project's 6th */
    free(c);
    c = fresh(1, 1);
    CHECK(cold_boot(c, &io, WA, WB, 20, 0) == EXT_LOADED, "the new project's header");
    CHECK(is(c, 0, PB, 0), "its bytes");
    free(c);
    printf("ok %s\n", name);
}

/* slot 5 at (9, 1): the project v=1, global slot 3 v=1; then loaded into WA and changed in project
 * sectors 1 and 4 (map sector 0) and global slot 3's first sector (a map sector near the end) */
static void home_start(void)
{
    struct cold *c = fresh(1, 1);
    cold_new(c, &io, WB, 9, 0, 170);
    put(c, 0, PB, 1);
    gput(c, 3, 0, GB, 1);
    cold_save(c, &io, 5, 9, 1, 171);
    free(c);
    c = fresh(1, 1);
    cold_load(c, &io, WA, 5, 9, 1, 172);
    put(c, 600, 300, 2);
    put(c, 2100, 50, 2);
    gput(c, 3, 10, 20, 2);
    free(c);
}

/* the project and global slot 3 as save v left them: v=1 everywhere, or 1 with v=2's changes */
static int home_is(struct cold *c, unsigned v)
{
    if (v == 1)
        return is(c, 0, PB, 1) && gis(c, 3, 0, GB, 1);
    return is(c, 0, 600, 1) && is(c, 600, 300, 2) && is(c, 900, 1200, 1) && is(c, 2100, 50, 2) &&
           is(c, 2150, PB - 2150, 1) && gis(c, 3, 0, 10, 1) && gis(c, 3, 10, 20, 2) && gis(c, 3, 30, GB - 30, 1);
}

static void t_cut_home(void)
{
    const char *name = "a home save cut at any write: the slot loads whole under the old stamp; a retry and "
                       "the next save land";
    unsigned char **s;
    struct cold *c;
    long k, n;
    int t;
    factory();
    home_start();
    s = snap();
    c = fresh(1, 1);
    cold_boot(c, &io, WA, WA, 9, 1);
    writes = 0;
    CHECK(cold_save(c, &io, 5, 9, 2, 173) == 0, "the save");
    n = writes;
    CHECK(c->copied == 3, "three sectors copied (%u)", c->copied);
    free(c);
    for (t = 0; t < 2; t++)
        for (k = 1; k <= n; k++) {
            restore(s);
            c = fresh(1, 1);
            cold_boot(c, &io, WA, WA, 9, 1);
            limit = k;
            tear = t;
            cold_save(c, &io, 5, 9, 2, 173);
            limit = -1;
            free(c);
            c = fresh(1, 1);
            CHECK(cold_load(c, &io, WB, 5, 9, 1, 1) == EXT_LOADED && home_is(c, 1),
                  "cut %ld (tear %d): the slot under the old stamp", k, t);
            if (cold_load(c, &io, WB, 5, 9, 2, 1) == EXT_LOADED)
                CHECK(home_is(c, 2), "cut %ld (tear %d): the slot under the new stamp", k, t);
            free(c);
            /* stock's write did not land: the boot under (9, 1) keeps the changes, and the save again */
            c = fresh(1, 1);
            CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED && home_is(c, 2),
                  "cut %ld (tear %d): the working project's changes", k, t);
            CHECK(cold_save(c, &io, 5, 9, 2, 174) == 0, "cut %ld (tear %d): the retry", k, t);
            CHECK(put(c, 0, 10, 4), "cut %ld (tear %d): a change after it", k, t);
            CHECK(cold_save(c, &io, 5, 9, 3, 175) == 0, "cut %ld (tear %d): the next save", k, t);
            free(c);
            c = fresh(1, 1);
            CHECK(cold_load(c, &io, WB, 5, 9, 3, 1) == EXT_LOADED && is(c, 0, 10, 4) && is(c, 10, 590, 1) &&
                  is(c, 600, 300, 2) && gis(c, 3, 10, 20, 2), "cut %ld (tear %d): the next save loads", k, t);
            CHECK(cold_load(c, &io, WB, 5, 9, 2, 1) == EXT_LOADED && home_is(c, 2),
                  "cut %ld (tear %d): the retry's save still loads", k, t);
            CHECK(cold_load(c, &io, WB, 5, 9, 1, 1) == EXT_DEFAULTS, "cut %ld (tear %d): the first gone", k, t);
            free(c);
        }
    unsnap(s);
    printf("ok %s\n", name);
}

static void t_full_pool(void)
{
    const char *name = "a change bigger than the free pool falls back to a full save, and loads";
    struct cold *c;
    unsigned char *b = malloc(COLD_PMAX);
    unsigned i;
    factory();
    c = fresh_pb(COLD_PMAX);
    cold_new(c, &io, WB, 9, 0, 180);
    for (i = 0; i < COLD_PMAX; i++)
        b[i] = (unsigned char)(i * 13 + 1);
    CHECK(cold_write(c, &io, 0, b, COLD_PMAX) == COLD_PMAX, "a full project part written");
    CHECK(cold_save(c, &io, 5, 9, 1, 181) == 0 && c->copied == COLD_PSEC, "saved (%u)", c->copied);
    for (i = 0; i < 300 * COLD_PAY; i++)
        b[i] = (unsigned char)(i * 7 + 3);
    CHECK(cold_write(c, &io, 0, b, 300 * COLD_PAY) == 300 * COLD_PAY, "300 sectors changed");
    CHECK(cold_save(c, &io, 5, 9, 2, 182) == 0 && c->base == 5, "saved home, past the free pool");
    CHECK(c->copied == COLD_PSEC, "every sector written again (%u)", c->copied);
    free(c);
    c = fresh_pb(COLD_PMAX);
    CHECK(cold_load(c, &io, WA, 5, 9, 2, 183) == EXT_LOADED, "loads");
    memset(b, 0, COLD_PMAX);
    CHECK(cold_read(c, &io, 0, b, COLD_PMAX) == COLD_PMAX, "read");
    for (i = 0; i < COLD_PMAX; i++)
        if (b[i] != (unsigned char)(i < 300 * COLD_PAY ? i * 7 + 3 : i * 13 + 1))
            break;
    CHECK(i == COLD_PMAX, "every byte (first wrong at %u)", i);
    free(c);
    free(b);
    printf("ok %s\n", name);
}

static void t_paste_home(void)
{
    const char *name = "a paste of a home-saved slot copies its sectors through its map";
    struct cold *c;
    factory();
    home_start();
    c = fresh(1, 1);
    cold_boot(c, &io, WA, WA, 9, 1);
    CHECK(cold_save(c, &io, 5, 9, 2, 190) == 0, "home save");
    CHECK(cold_paste(c, &io, 5, 11, 9, 2) == 0, "pasted 5 to 11");
    CHECK(cold_paste(c, &io, 5, 12, 9, 1) == 0, "and the old stamp's copy to 12");
    free(c);
    c = fresh(1, 1);
    CHECK(cold_load(c, &io, WB, 11, 9, 2, 191) == EXT_LOADED && home_is(c, 2), "slot 11 holds the home save");
    CHECK(cold_load(c, &io, WB, 12, 9, 1, 192) == EXT_LOADED && home_is(c, 1), "slot 12 the save before");
    CHECK(put(c, 2400, 5, 6) && cold_save(c, &io, 12, 9, 3, 193) == 0, "slot 12 saved home");
    CHECK(cold_load(c, &io, WB, 12, 9, 3, 194) == EXT_LOADED && is(c, 2400, 5, 6) && is(c, 0, 2400, 1),
          "and loads");
    free(c);
    printf("ok %s\n", name);
}

static void t_device_fails(void)
{
    const char *name = "a device error in a home save: the live project and the slot read as before, the next "
                       "save lands";
    unsigned char **s;
    struct cold *c;
    long k, n;
    factory();
    home_start();
    s = snap();
    c = fresh(1, 1);
    cold_boot(c, &io, WA, WA, 9, 1);
    writes = 0;
    cold_save(c, &io, 5, 9, 2, 200);
    n = writes;
    free(c);
    for (k = 0; k < n - 1; k++) {       /* the last write is the working header, after the slot's */
        restore(s);
        c = fresh(1, 1);
        cold_boot(c, &io, WA, WA, 9, 1);
        fail_after = k;
        CHECK(cold_save(c, &io, 5, 9, 2, 200) == -1, "error at write %ld: reported", k);
        fail_after = -1;
        CHECK(c->base == 5 && home_is(c, 2), "error at write %ld: the live project's bytes", k);
        CHECK(cold_save(c, &io, 5, 9, 2, 201) == 0, "error at write %ld: the save again", k);
        free(c);
        c = fresh(1, 1);
        CHECK(cold_load(c, &io, WB, 5, 9, 2, 1) == EXT_LOADED && home_is(c, 2), "error at write %ld: loads", k);
        CHECK(cold_load(c, &io, WB, 5, 9, 1, 1) == EXT_LOADED && home_is(c, 1), "error at write %ld: the old", k);
        free(c);
    }
    unsnap(s);
    printf("ok %s\n", name);
}

static void t_copied_clear(void)
{
    const char *name = "a save counts the sectors it copies; a cleared area reads as no project's";
    struct cold *c;
    unsigned s, z = 1;
    factory();
    c = saved5();
    CHECK(c->copied == (PB + COLD_PAY - 1) / COLD_PAY, "a first save copies every used sector but zeros (%u)",
          c->copied);
    CHECK(put(c, 1000, 10, 2), "a change in one sector");
    CHECK(cold_save(c, &io, 5, 9, 2, 72) == 0 && c->copied == 1, "a home save copies one (%u)", c->copied);
    CHECK(cold_save(c, &io, 5, 9, 3, 73) == 0 && c->copied == 0, "nothing changed: none (%u)", c->copied);
    CHECK(cold_clear(c, &io, 5) == 0, "slot 5 cleared");
    CHECK(c->base == COLD_NOBASE && is(c, 0, PB, 0), "the live project lost its base: zeros");
    for (s = 0; s < COLD_AREA; s++) {
        unsigned char b[COLD_SECTOR];
        unsigned i;
        rd(0, 5 * COLD_AREA + s, b);
        for (i = 0; i < COLD_SECTOR; i++)
            z &= !b[i];
    }
    CHECK(z, "every sector of area 5 zero");
    free(c);
    c = fresh(1, 1);
    CHECK(cold_load(c, &io, WB, 5, 9, 3, 74) == EXT_DEFAULTS && is(c, 0, PB, 0), "slot 5 loads at defaults");
    CHECK(cold_clear(c, &io, WB) == 0 && !c->live, "the working area cleared: no cold reads or writes");
    CHECK(cold_clear(c, &io, COLD_AREAS) == -1, "past the areas: refused");
    free(c);
    printf("ok %s\n", name);
}

static void t_paste_as(void)
{
    const char *name = "(A4) a paste under the pasted image's new stamp; the old stamp no longer loads it";
    struct cold *c, *d;
    factory();
    c = saved5();
    CHECK(cold_paste_as(c, &io, 5, 11, 9, 1, 77, 1) == 1, "pasted 5 to 11 under (77, 1)");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 11, 77, 1, 120) == EXT_LOADED && is(d, 0, PB, 1), "slot 11 loads under the new stamp");
    CHECK(cold_load(d, &io, WB, 11, 9, 1, 121) == EXT_DEFAULTS && is(d, 0, PB, 0), "not under slot 5's");
    CHECK(cold_load(d, &io, WB, 5, 9, 1, 122) == EXT_LOADED && is(d, 0, PB, 1), "slot 5 as it was");
    free(d);
    CHECK(cold_paste_as(c, &io, 5, 12, 9, 7, 78, 1) == 0, "a stamp slot 5 has no copy of: none copied");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 12, 78, 1, 123) == EXT_DEFAULTS, "slot 12 has none");
    free(d);
    CHECK(cold_paste_as(c, &io, COLD_NOBASE, 11, 0, 0, 79, 1) == 0, "the working project's copy over 11: none");
    d = fresh(1, 1);
    CHECK(cold_load(d, &io, WB, 11, 77, 1, 124) == EXT_DEFAULTS, "slot 11's header is gone");
    free(d);
    free(c);
    printf("ok %s\n", name);
}

static void t_detach(void)
{
    const char *name = "(A4) a detach moves the live base into the working area; a trimmed base then";
    struct cold *c;
    unsigned s;
    factory();
    free(saved5());
    c = fresh(1, 1);
    CHECK(cold_load(c, &io, WA, 5, 9, 1, 130) == EXT_LOADED && put(c, 100, 10, 2), "loaded slot 5, one change");
    CHECK(cold_detach(c, &io) == 0 && c->base == COLD_NOBASE, "detached");
    for (s = 0; s < COLD_AREA; s++) {        /* slot 5's area trimmed (FORMAT +DRIVE) */
        free(card[5 * COLD_AREA + s]);
        card[5 * COLD_AREA + s] = 0;
    }
    CHECK(is(c, 100, 10, 2) && is(c, 0, 100, 1) && is(c, 110, PB - 110, 1), "every byte still reads");
    CHECK(cold_detach(c, &io) == 0, "again: nothing to do");
    free(c);
    c = fresh(1, 1);
    CHECK(cold_boot(c, &io, WA, WB, 9, 1) == EXT_LOADED && is(c, 100, 10, 2) && is(c, 0, 100, 1),
          "and the boot carries it");
    free(c);
    printf("ok %s\n", name);
}

int main(void)
{
    t_epoch();
    t_restart();
    t_roundtrip();
    t_overlay();
    t_save_as();
    t_boot();
    t_paste();
    t_paste_as();
    t_detach();
    t_cut_write();
    t_cut_save();
    t_cut_boot();
    t_copied_clear();
    t_cut_home();
    t_full_pool();
    t_paste_home();
    t_device_fails();
    factory();
    return fails != 0;
}
