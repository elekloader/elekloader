/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's extension (mods/core-ar2/ext.c) on a computer, against a fake
 * card that starts full of factory bytes and can lose power after any write
 * or tear the write it dies in. tests/test_core_ar2_ext.py builds and runs
 * it: with no argument every scenario, "ok NAME" or "FAIL NAME: why" each;
 * with "geo XSZ1 XSZG XSZP XSZ3 XGEN1 XGEN2" the layout ext_geo_from gives. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../mods/core-ar2/ext.h"

#define CARD 24000                      /* sectors */
#define WORK 100                        /* the working-state mirror */
#define SLOT 12000                      /* project slot 0's mirror */
#define SLOT2 (SLOT + 5000)             /* project slot 1's */

static unsigned char card[CARD][EXT_SECTOR];
static long limit = -1;                 /* writes left before the power goes; -1: no cut */
static int tear;                        /* the write the power goes in lands half */
static long writes;
static void (*on_write)(unsigned sector);

static long rcalls, rsectors;           /* read calls (a run is one), sectors read */
static unsigned badread = ~0u;          /* a sector the card fails to read */

static int rd(void *ctx, unsigned s, unsigned char *buf)
{
    (void)ctx;
    if (s >= CARD || s == badread)
        return -1;
    rsectors++;
    memcpy(buf, card[s], EXT_SECTOR);
    return 0;
}

static int wr(void *ctx, unsigned s, const unsigned char *buf)
{
    (void)ctx;
    if (s >= CARD)
        return -1;
    if (on_write)
        on_write(s);
    if (limit == 0)
        return 0;                       /* the power is gone: nothing lands, nobody hears back */
    if (limit > 0 && --limit == 0 && tear) {
        memcpy(card[s], buf, EXT_SECTOR / 2);
        writes++;
        return 0;
    }
    memcpy(card[s], buf, EXT_SECTOR);
    writes++;
    return 0;
}

static unsigned mask(void *ctx) { (void)ctx; return 0; }
static void unmask(void *ctx, unsigned was) { (void)ctx; (void)was; }
static unsigned slotfn(void *ctx, unsigned n) { (void)ctx; return n == 0 ? SLOT : n == 1 ? SLOT2 : 0; }
static long calls;                      /* write calls (a run is one) */

/* n sectors in one call: the card takes them in order, so a cut lands a part */
static int wrn(void *ctx, unsigned s, unsigned n, const unsigned char *buf)
{
    unsigned i;
    calls++;
    for (i = 0; i < n; i++)
        if (wr(ctx, s + i, buf + EXT_SECTOR * i))
            return -1;
    return 0;
}

static int wr1(void *ctx, unsigned s, const unsigned char *buf)
{
    calls++;
    return wr(ctx, s, buf);
}

static int rd1(void *ctx, unsigned s, unsigned char *buf)
{
    rcalls++;
    return rd(ctx, s, buf);
}

/* n sectors in one call: one the card fails fails the call */
static int rdn(void *ctx, unsigned s, unsigned n, unsigned char *buf)
{
    unsigned i;
    rcalls++;
    for (i = 0; i < n; i++)
        if (rd(ctx, s + i, buf + EXT_SECTOR * i))
            return -1;
    return 0;
}

/* the second pass runs every scenario without the run calls (read_n and write_n 0) */
static struct ext_io io = {rd1, wr1, mask, unmask, 0, slotfn, wrn, rdn};

static void factory(void)
{
    unsigned s, i, v = 12345;
    for (s = 0; s < CARD; s++)
        for (i = 0; i < EXT_SECTOR; i++) {
            v = v * 1103515245u + 12345u;
            card[s][i] = v >> 16;
        }
    limit = -1;
    tear = 0;
    on_write = 0;
    badread = ~0u;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s: ", name); printf(__VA_ARGS__); printf("\n"); fails++; return; } } while (0)

/* sounds 6 bytes, kits 3, globals 2, project 5, tracks 1, patterns' own 2 */
static void geo(struct ext_geo *g, unsigned snd, unsigned kit, unsigned gsound, unsigned gkit)
{
    unsigned pay, sectors;
    struct ext_geo t;
    ext_geo_from(&t, snd << 16 | kit, 2, 5, 1 << 16 | 2, gsound << 24 | gkit << 16 | 1 << 8 | 1,
                 1 << 24 | 1 << 16 | EXT_MAXSEC);
    pay = t.at[XS_TRACK] + EXT_PAY * ((t.count[XS_TRACK] + t.per[XS_TRACK] - 1) / t.per[XS_TRACK]);
    sectors = 1 + pay / EXT_PAY;
    ext_geo_from(g, snd << 16 | kit, 2, 5, 1 << 16 | 2, gsound << 24 | gkit << 16 | 1 << 8 | 1,
                 1 << 24 | 1 << 16 | sectors);
}

static struct ext *fresh(const struct ext_geo *g)
{
    struct ext *x = calloc(1, sizeof *x);
    ext_setup(x, calloc(1, g->sectors ? ext_ram_bytes(g) : 1), g);   /* exactly the RAM the linker gives */
    x->run = malloc(EXT_SECTOR * EXT_RUN);
    return x;
}

static void gone(struct ext *x)
{
    free(x->run);
    free(x->pay);
    free(x);
}

static unsigned sget(struct ext *x, unsigned scope, unsigned h, unsigned o, unsigned w)
{
    unsigned char *r = ext_rec(x, scope, h);
    return r ? ext_get(r, o, w) : 0;
}

static void sput(struct ext *x, unsigned scope, unsigned h, unsigned o, unsigned w, unsigned v)
{
    unsigned char *r = ext_rec(x, scope, h);
    ext_put(r, o, w, v);
    ext_touch(x, r + (o >> 3), ((o & 7) + w + 7) >> 3);
}

static void drain(struct ext *x)
{
    while (ext_tick(x, &io, WORK) == 1)
        ;
}

/* the glue's load end: the working copy restaged and drained */
static int working(struct ext *x, unsigned id, unsigned count)
{
    if (ext_restage(x, &io, WORK, id, count))
        return -1;
    drain(x);
    return 0;
}

/* the glue's save: clean up, the slot's mirror, the working mirror, then the
 * new stamp (which stock writes with the project) */
static int save(struct ext *x, unsigned id, unsigned count)
{
    int r, home = x->home == 0;
    ext_scan_end(x);
    ext_cleanup(x);
    x->home = 0;
    r = home && x->mbase == SLOT && x->mid == id ? ext_save(x, &io, SLOT, id, x->mcount, id, count)
                                                 : ext_write_all(x, &io, SLOT, id, count);
    if (r || ext_rebase(x, &io, WORK, id, count))
        return -1;
    return 0;
}

/* the values a few sounds hold, in sound records 1..n (h) */
static void fill(struct ext *x, unsigned n, unsigned seed)
{
    unsigned h;
    for (h = 1; h <= n; h++) {
        unsigned got = ext_alloc(x, XS_SOUND);
        (void)got;
        sput(x, XS_SOUND, h, 0, 32, seed * 1000 + h);
        sput(x, XS_SOUND, h, 32, 16, h);
    }
}

static int holds(struct ext *x, unsigned n, unsigned seed)
{
    unsigned h;
    for (h = 1; h <= n; h++)
        if (sget(x, XS_SOUND, h, 0, 32) != seed * 1000 + h || sget(x, XS_SOUND, h, 32, 16) != h)
            return 0;
    return 1;
}

static int either(struct ext *x, unsigned n, unsigned a, unsigned b)
{
    unsigned h, v;
    for (h = 1; h <= n; h++) {
        v = sget(x, XS_SOUND, h, 0, 32);
        if (!((v == a * 1000 + h || v == b * 1000 + h) && sget(x, XS_SOUND, h, 32, 16) == h) &&
            !(x->bad && !v && !sget(x, XS_SOUND, h, 32, 16)))
            return 0;
    }
    return 1;
}

static int blank(struct ext *x, unsigned n)
{
    unsigned h;
    for (h = 1; h <= n; h++)
        if (sget(x, XS_SOUND, h, 0, 32) || sget(x, XS_SOUND, h, 32, 16))
            return 0;
    return 1;
}

static void mark(struct ext *x, unsigned n)
{
    unsigned h;
    ext_scan_begin(x);
    for (h = 1; h <= n; h++)
        ext_scan_mark(x, XS_SOUND, h);
}

static void t_tick_survives(void)
{
    const char *name = "an edit drained by ticks comes back after a power cycle";
    struct ext_geo g;
    struct ext *x, *y;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    CHECK(working(x, 77, 0) == 0, "write_all");
    fill(x, 200, 1);
    drain(x);
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 77, 0) == EXT_LOADED, "load");
    CHECK(holds(y, 200, 1), "values");
    CHECK(y->bad == 0, "bad %u", y->bad);
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_save_then_reboot(void)
{
    const char *name = "a save with no edit after it: both mirrors read back under the new stamp";
    struct ext_geo g;
    struct ext *x, *y;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    working(x, 77, 0);
    fill(x, 200, 2);
    drain(x);
    mark(x, 200);
    CHECK(save(x, 77, 1) == 0, "save");
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 77, 1) == EXT_LOADED && holds(y, 200, 2), "working mirror");
    CHECK(ext_load(y, &io, SLOT, 77, 1) == EXT_LOADED && holds(y, 200, 2), "slot mirror");
    CHECK(ext_load(y, &io, SLOT, 77, 0) == EXT_DEFAULTS && blank(y, 200), "the old stamp reads defaults");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* a power cut after any write of a save: the slot reads the new values
 * under the new stamp, the old ones under the old, or defaults; never a mix */
static void t_cut_during_save(void)
{
    const char *name = "a power cut at any write of a save, torn or not";
    struct ext_geo g;
    struct ext *x, *y;
    long total, k;
    int t, r;
    geo(&g, 6, 3, 1, 1);
    factory();
    x = fresh(&g);
    working(x, 9, 0);
    fill(x, 100, 3);
    mark(x, 100);
    save(x, 9, 1);
    writes = 0;
    for (k = 1; k <= 100; k++)
        sput(x, XS_SOUND, k, 0, 32, 4000 + k);
    mark(x, 100);
    save(x, 9, 2);
    total = writes;
    gone(x);
    for (t = 0; t < 2; t++)
        for (k = 0; k <= total; k++) {
            factory();
            x = fresh(&g);
            working(x, 9, 0);
            fill(x, 100, 3);
            mark(x, 100);
            save(x, 9, 1);
            for (r = 1; r <= 100; r++)
                sput(x, XS_SOUND, r, 0, 32, 4000 + r);
            mark(x, 100);
            limit = k;
            tear = t;
            r = save(x, 9, 2);
            limit = -1;
            y = fresh(&g);
            /* stock writes the project after the save returns: the slot's stamp is new only if it did */
            r = ext_load(y, &io, SLOT, 9, k == total ? 2 : 1);
            CHECK(r == EXT_DEFAULTS || (r == EXT_LOADED && y->bad == 0 && (k == total ? holds(y, 100, 4) : holds(y, 100, 3))),
                  "cut after %ld of %ld writes (torn %d): load %d, bad %u", k, total, t, r, y->bad);
            r = ext_load(y, &io, WORK, 9, k == total ? 2 : 1);
            /* the working mirror is the live state: each record new or not yet written through */
            CHECK(r == EXT_DEFAULTS || (r == EXT_LOADED && either(y, 100, 3, 4)),
                  "working mirror after %ld (torn %d)", k, t);
            gone(x);
            gone(y);
        }
    printf("ok %s\n", name);
}

static void t_torn_tick(void)
{
    const char *name = "a torn tick write costs its own sector's records only";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned per = EXT_PAY / 6, h;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    working(x, 5, 0);
    fill(x, 400, 6);
    drain(x);
    for (h = 1; h <= 400; h++)
        sput(x, XS_SOUND, h, 32, 16, 0xbeef);
    limit = 2;                          /* the second tick's write tears */
    tear = 1;
    drain(x);
    limit = -1;
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 5, 0) == EXT_LOADED, "load");
    CHECK(y->bad == 1, "bad %u", y->bad);
    CHECK(sget(y, XS_SOUND, 1, 32, 16) == 0xbeef, "the sector before the torn one");
    CHECK(sget(y, XS_SOUND, 1 + per, 0, 32) == 0, "the torn sector");
    for (h = 1; h <= 400; h++) {
        unsigned v = sget(y, XS_SOUND, h, 32, 16), w = sget(y, XS_SOUND, h, 0, 32);
        CHECK((v == 0xbeef && w == 6000 + h) || (v == h && w == 6000 + h) || (v == 0 && w == 0),
              "sound %u: %x %u", h, v, w);
    }
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static struct ext *victim;
static unsigned victim_sector;

static void interrupt(unsigned s)
{
    if (victim && s == victim_sector) {
        sput(victim, XS_SOUND, 1, 0, 32, 0x1234567);
        victim = 0;
    }
}

static void t_write_during_write(void)
{
    const char *name = "a field set while its sector is being written goes out at the next tick";
    struct ext_geo g;
    struct ext *x, *y;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    working(x, 5, 0);
    fill(x, 3, 7);
    victim = x;
    victim_sector = WORK + 1 + g.at[XS_SOUND] / EXT_PAY;   /* sound 1's sector */
    on_write = interrupt;
    CHECK(ext_tick(x, &io, WORK) == 1, "tick");
    on_write = 0;
    CHECK(ext_tick(x, &io, WORK) == 1 && ext_tick(x, &io, WORK) == 1, "the header with the new sector, then the sector again");
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 5, 0) == EXT_LOADED && sget(y, XS_SOUND, 1, 0, 32) == 0x1234567, "the new value");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* the records each scope keeps (ext.c's real_of, store.py's 'records') */
#define NSOUND (2 * 128 * 12 + 128 + 2 * 12)
#define NKIT (2 * 128 + 2)
#define NPATTERN (1 + 128 + 2)

static void t_layout_grows(void)
{
    const char *name = "a build whose records grew reads the old records into their places";
    struct ext_geo g1, g2;
    struct ext *x, *y;
    unsigned h;
    factory();
    geo(&g1, 6, 0, 1, 1);
    geo(&g2, 10, 3, 1, 1);
    x = fresh(&g1);
    working(x, 5, 0);
    fill(x, NSOUND, 8);
    for (h = 1; h <= 4; h++)
        sput(x, XS_GLOBAL, h, 0, 16, 0x100 + h);
    sput(x, XS_PROJECT, 1, 0, 40, 0x55);
    for (h = 1; h <= NPATTERN; h++)
        sput(x, XS_PATTERN, h, 0, 16, 0x7000 + h), ext_put(ext_track(x, h, 12), 0, 8, h);
    ext_write_all(x, &io, SLOT, 5, 3);
    y = fresh(&g2);
    CHECK(ext_load(y, &io, SLOT, 5, 3) == EXT_LOADED, "load");
    CHECK(holds(y, NSOUND, 8), "sounds");
    for (h = 1; h <= NSOUND; h++)
        CHECK(sget(y, XS_SOUND, h, 48, 32) == 0, "the grown part");
    for (h = 1; h <= NKIT; h++)
        CHECK(sget(y, XS_KIT, h, 0, 24) == 0, "the new scope");
    for (h = 1; h <= 4; h++)
        CHECK(sget(y, XS_GLOBAL, h, 0, 16) == 0x100 + h, "globals");
    CHECK(sget(y, XS_PROJECT, 1, 0, 40) == 0x55, "project");
    for (h = 1; h <= NPATTERN; h++)
        CHECK(ext_get(ext_track(y, h, 12), 0, 8) == h && sget(y, XS_PATTERN, h, 0, 16) == 0x7000 + h, "patterns");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_generation(void)
{
    const char *name = "a scope whose generation went up reads defaults, the others keep theirs";
    struct ext_geo g1, g2;
    struct ext *x, *y;
    factory();
    geo(&g1, 6, 3, 1, 1);
    geo(&g2, 6, 3, 2, 1);
    x = fresh(&g1);
    fill(x, 10, 9);
    sput(x, XS_KIT, 3, 0, 24, 0xabcdef);
    ext_write_all(x, &io, SLOT, 5, 3);
    y = fresh(&g2);
    CHECK(ext_load(y, &io, SLOT, 5, 3) == EXT_LOADED, "load");
    CHECK(blank(y, 10), "sounds at defaults");
    CHECK(sget(y, XS_KIT, 3, 0, 24) == 0xabcdef, "kits kept");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_stamps(void)
{
    const char *name = "no extension, factory bytes, another stamp or none: defaults";
    struct ext_geo g;
    struct ext *x, *y;
    factory();
    geo(&g, 6, 3, 1, 1);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 5, 3) == EXT_DEFAULTS && blank(y, 10), "factory bytes");
    x = fresh(&g);
    fill(x, 10, 1);
    ext_write_all(x, &io, SLOT, 5, 3);
    CHECK(ext_load(y, &io, SLOT, 6, 3) == EXT_DEFAULTS && blank(y, 10), "another ID");
    CHECK(ext_load(y, &io, SLOT, 5, 4) == EXT_DEFAULTS && blank(y, 10), "another count");
    CHECK(ext_load(y, &io, SLOT, 0, 0) == EXT_DEFAULTS && blank(y, 10), "no stamp");
    CHECK(ext_load(y, &io, SLOT, 5, 3) == EXT_LOADED && holds(y, 10, 1), "the stamp");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* a project paste's copy: the source's records and home under its stamp,
 * nothing under another; the home a load reads says a pasted slot's are
 * another slot's (its first save gives a new ID) */
static void t_copy(void)
{
    const char *name = "a project paste copies the extension under its stamp, home included";
    struct ext_geo g;
    struct ext *x, *y;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    fill(x, 10, 3);
    x->home = 5;
    ext_write_all(x, &io, SLOT, 7, 2);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 7, 2) == EXT_LOADED && y->home == 5, "home read back");
    CHECK(ext_copy(y, &io, SLOT, SLOT2, 7, 2) == 0, "copy");
    CHECK(ext_load(y, &io, SLOT2, 7, 2) == EXT_LOADED && holds(y, 10, 3) && y->home == 5, "copied, home the source's");
    CHECK(ext_copy(y, &io, SLOT, SLOT2, 8, 2) == 0, "another stamp");
    CHECK(ext_load(y, &io, SLOT2, 7, 2) == EXT_DEFAULTS && blank(y, 10) && y->home == EXT_NOHOME, "none copied");
    CHECK(ext_load(y, &io, SLOT, 7, 2) == EXT_LOADED && holds(y, 10, 3), "source kept");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* the stored project's copies (a recall restores them) name sound 8 */
static void stored_8(struct ext *x)
{
    ext_keep(x, XS_SOUND, 8);
}

static void t_handles(void)
{
    const char *name = "handles: shared ones cloned, held ones given before a save only when none is free, "
                       "named, stored and foreign ones never";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned h, n;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    fill(x, 10, 1);
    ext_write_all(x, &io, SLOT, 5, 3);
    y = fresh(&g);
    ext_load(y, &io, SLOT, 5, 3);
    /* the loaded items name 1..5 (5 twice) and 7 (a sound from another project's dump);
     * 6, 8, 9 and 10 hold bytes nobody names */
    ext_scan_begin(y);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_mark(y, XS_SOUND, 5);
    ext_scan_mark(y, XS_SOUND, 7);
    ext_scan_end(y);
    ext_settle(y);
    y->named = stored_8;
    CHECK(ext_shared(y, XS_SOUND, 5) && !ext_shared(y, XS_SOUND, 4), "shared");
    /* a copy marks its handle shared at once, and a scan under way keeps the mark; the next scan that sees
     * it named once clears it */
    ext_mark_shared(y, XS_SOUND, 4);
    CHECK(ext_shared(y, XS_SOUND, 4), "marked at the copy");
    ext_scan_begin(y);
    ext_mark_shared(y, XS_SOUND, 3);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_mark(y, XS_SOUND, 5);
    ext_scan_mark(y, XS_SOUND, 7);
    ext_scan_end(y);
    CHECK(ext_shared(y, XS_SOUND, 3) && !ext_shared(y, XS_SOUND, 4), "a scan keeps a mark made during it");
    ext_scan_begin(y);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_mark(y, XS_SOUND, 5);
    ext_scan_mark(y, XS_SOUND, 7);
    ext_scan_end(y);
    CHECK(!ext_shared(y, XS_SOUND, 3) && ext_shared(y, XS_SOUND, 5), "the next scan clears it");
    CHECK(blank(y, 0) && sget(y, XS_SOUND, 6, 0, 32) == 0 && sget(y, XS_SOUND, 7, 0, 32) == 1007, "settle zeroes what nobody names");
    n = ext_clone(y, XS_SOUND, 5);
    CHECK(n > 10 && sget(y, XS_SOUND, n, 0, 32) == 1005 && sget(y, XS_SOUND, n, 32, 16) == 5, "clone %u", n);
    CHECK(ext_handles(y, XS_SOUND) == 2 * 128 * 12 + 128 + 2 * 12, "sound records %u", ext_handles(y, XS_SOUND));
    while ((h = ext_alloc(y, XS_SOUND)) > 10)
        ;
    /* the scope is full: the held records no live item and no stored copy names (6, 9, 10) are given
     * again, at defaults; 8, which the stored project names, is not */
    CHECK(h == 6 && y->reused == 3 && sget(y, XS_SOUND, 6, 0, 32) == 0, "first held one given: %u, reused %u", h,
          y->reused);
    CHECK(ext_alloc(y, XS_SOUND) == 9 && ext_alloc(y, XS_SOUND) == 10, "the others");
    CHECK(ext_alloc(y, XS_SOUND) == 0 && y->dropped == 1, "then none: dropped %u", y->dropped);
    CHECK(sget(y, XS_SOUND, 7, 0, 32) == 1007 && sget(y, XS_SOUND, 5, 0, 32) == 1005, "named ones untouched");
    /* at a save only what the items name stays */
    ext_scan_begin(y);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_end(y);
    ext_cleanup(y);
    h = ext_alloc(y, XS_SOUND);
    CHECK(h == 6, "after the save the first free record is 6, got %u", h);
    CHECK(sget(y, XS_SOUND, 6, 0, 32) == 0, "at defaults");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* (core-ar2 0.38) the scan is due only after a handle may have changed: a record given, a copy's mark; a
 * scan's begin takes it, and a change during the scan asks for another */
static void t_scan_due(void)
{
    const char *name = "scan due: set by a given record and a copy's mark, taken by a scan's begin";
    struct ext_geo g;
    struct ext *x;
    unsigned h;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    CHECK(x->scan_due, "due after the clear");
    ext_scan_begin(x);
    ext_scan_end(x);
    CHECK(!x->scan_due, "taken by the scan");
    sput(x, XS_SOUND, 1, 0, 32, 5);              /* a field's write names nothing new */
    CHECK(!x->scan_due, "not due after a write");
    h = ext_alloc(x, XS_SOUND);
    CHECK(h && x->scan_due, "due after a record given");
    ext_scan_begin(x);
    ext_scan_mark(x, XS_SOUND, h);
    ext_scan_end(x);
    CHECK(!x->scan_due, "taken again");
    ext_mark_shared(x, XS_SOUND, h);
    CHECK(x->scan_due, "due after a copy's mark");
    ext_scan_begin(x);
    ext_mark_shared(x, XS_SOUND, h);
    ext_scan_mark(x, XS_SOUND, h);
    ext_scan_end(x);
    CHECK(x->scan_due, "a mark during a scan asks for another");
    h = ext_clone(x, XS_SOUND, h);
    CHECK(h, "clone");
    gone(x);
    printf("ok %s\n", name);
}

/* (core-ar2 0.38) ext_due walks the dirty map only after a bit was set since its last walk found none */
static void t_due_flag(void)
{
    const char *name = "due flag: a write sets it, a drained tick's walk takes it, the next write sets it again";
    struct ext_geo g;
    struct ext *x;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    drain(x);
    CHECK(!ext_due(x) && !x->dany, "nothing due after a drain");
    CHECK(ext_tick(x, &io, WORK) == 0, "an idle tick writes nothing");
    sput(x, XS_SOUND, ext_alloc(x, XS_SOUND), 0, 32, 9);
    CHECK(x->dany && ext_due(x) && x->dany, "a write: due, and the flag kept");
    drain(x);
    CHECK(!ext_due(x) && !x->dany, "taken again");
    gone(x);
    printf("ok %s\n", name);
}

/* a header written with more records than the build keeps (0.28 before 2026-12-09: every handle value) */
static void t_fewer_records(void)
{
    const char *name = "an extension written with every handle's record loads into the real counts";
    struct ext_geo g, o;
    struct ext *x, *y;
    unsigned k, p = 0;
    factory();
    geo(&g, 6, 3, 1, 1);
    o = g;
    o.count[XS_SOUND] = 4095;
    o.count[XS_KIT] = 511;
    o.count[XS_PATTERN] = 255;
    o.count[XS_TRACK] = 255 * EXT_TRACKS;
    for (k = 0; k < XS_N; k++) {
        o.at[k] = p;
        if (o.rec[k] && o.count[k])
            p += EXT_PAY * (o.per[k] ? (o.count[k] + o.per[k] - 1) / o.per[k] : o.count[k] * o.span[k]);
    }
    o.sectors = 1 + p / EXT_PAY;
    for (k = 0, p = 0; k < XS_N; k++) {   /* in RAM back to back (ext.c's place) */
        o.ram[k] = p;
        p += o.rec[k] * o.count[k];
    }
    o.bytes = p;
    x = fresh(&o);
    sput(x, XS_SOUND, 3, 0, 32, 333);
    sput(x, XS_SOUND, 3224, 0, 32, 3224);
    sput(x, XS_SOUND, 4000, 0, 32, 4000);
    sput(x, XS_KIT, 258, 0, 16, 258);
    CHECK(ext_write_all(x, &io, SLOT, 9, 1) == 0, "written");
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 9, 1) == EXT_LOADED, "loaded");
    CHECK(sget(y, XS_SOUND, 3, 0, 32) == 333 && sget(y, XS_SOUND, 3224, 0, 32) == 3224 &&
          sget(y, XS_KIT, 258, 0, 16) == 258, "the records the build keeps came along");
    CHECK(ext_rec(y, XS_SOUND, 4000) == 0, "one past them has none");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static unsigned be(const unsigned char *p, int n)
{
    unsigned v = 0;
    while (n--)
        v = v << 8 | *p++;
    return v;
}

static void tobe(unsigned char *p, unsigned v, int n)
{
    while (n--)
        p[n] = v, v >>= 8;
}

/* a byte blob (core-ar2 0.28) across a sector's payload: extio.c's
 * core_ext_blob copies into the record and touches the bytes in runs */
static void t_blob(void)
{
    const char *name = "a byte blob across sector payloads comes back whole";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned char *r;
    unsigned i, at = EXT_PAY - 100, n = 1000, ok = 1;
    factory();
    ext_geo_from(&g, 6 << 16 | 3, 2, 4000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | EXT_MAXSEC);
    i = 1 + (g.at[XS_TRACK] + EXT_PAY * ((g.count[XS_TRACK] + g.per[XS_TRACK] - 1) / g.per[XS_TRACK])) / EXT_PAY;
    ext_geo_from(&g, 6 << 16 | 3, 2, 4000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | i);
    x = fresh(&g);
    r = ext_rec(x, XS_PROJECT, 1);
    for (i = 0; i < n; i += 64) {
        unsigned k = n - i < 64 ? n - i : 64, j;
        for (j = 0; j < k; j++)
            r[at + i + j] = (unsigned char)(i + j) * 7 + 1;
        ext_touch(x, r + at + i, k);
    }
    CHECK(ext_write_all(x, &io, SLOT, 9, 1) == 0, "written");
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 9, 1) == EXT_LOADED, "loaded");
    r = ext_rec(y, XS_PROJECT, 1);
    for (i = 0; i < n; i++)
        ok &= r[at + i] == (unsigned char)((unsigned char)i * 7 + 1);
    CHECK(ok, "the blob's bytes come back");
    gone(y);
    gone(x);
    printf("ok %s\n", name);
}

/* store-check 1.4's junk count: a scan's handles past the layout's records */
static void t_junk(void)
{
    const char *name = "a scan counts the handles that name no record as junk";
    struct ext_geo g;
    struct ext *x;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    ext_scan_begin(x);
    ext_scan_mark(x, XS_KIT, 1);
    ext_scan_mark(x, XS_KIT, ext_handles(x, XS_KIT) + 1);
    ext_scan_mark(x, XS_SOUND, 0xfff);
    CHECK(x->junk == 0, "not before the scan ends");
    ext_scan_end(x);
    CHECK(x->junk == (ext_handles(x, XS_SOUND) < 0xfff ? 2u : 1u), "junk %u", x->junk);
    ext_scan_begin(x);
    ext_scan_end(x);
    CHECK(x->junk == 0, "the next scan counts again");
    gone(x);
    printf("ok %s\n", name);
}

/* a load's copy to the working mirror goes out a sector a tick, header last */
static void t_restage(void)
{
    const char *name = "ext_restage drains by tick and writes the header last";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned n = 0;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    sput(x, XS_SOUND, 3, 0, 32, 4242);
    CHECK(ext_write_all(x, &io, WORK, 5, 1) == 0, "an older mirror");
    memset(x->dirty, 0, sizeof x->dirty);
    CHECK(ext_restage(x, &io, WORK, 6, 2) == 0, "restaged");
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 5, 1) == EXT_DEFAULTS && ext_load(y, &io, WORK, 6, 2) == EXT_DEFAULTS,
          "no header while it drains");
    while (ext_tick(x, &io, WORK) == 1)
        n++;
    CHECK(n == 2, "a tick for the one sector holding data and one for the header (%u)", n);
    CHECK(ext_load(y, &io, WORK, 6, 2) == EXT_LOADED && sget(y, XS_SOUND, 3, 0, 32) == 4242, "then it loads");
    gone(y);
    gone(x);
    printf("ok %s\n", name);
}

/* only the sectors holding data are written, and a sector the map leaves
 * out loads as defaults whatever an older copy left in it */
static void t_map(void)
{
    const char *name = "only sectors holding data are written; one left out loads as defaults";
    struct ext_geo g;
    struct ext *x, *y;
    long w;
    unsigned per;
    factory();
    geo(&g, 6, 3, 1, 1);
    per = g.per[XS_SOUND];
    x = fresh(&g);
    w = writes;
    CHECK(ext_restage(x, &io, WORK, 3, 0) == 0 && writes - w == 1, "a new project: the header alone (%ld)", writes - w);
    CHECK(ext_tick(x, &io, WORK) == 0, "nothing left to drain");
    sput(x, XS_SOUND, 1, 0, 32, 111);
    sput(x, XS_SOUND, 1 + per, 0, 32, 222);   /* the next sector */
    w = writes;
    CHECK(ext_write_all(x, &io, SLOT, 4, 1) == 0 && writes - w == 6,
          "a save: both header copies zeroed, two sectors, a map sector and the header (%ld)", writes - w);
    sput(x, XS_SOUND, 1 + per, 0, 32, 0);     /* the second sector back to zeros */
    CHECK(ext_write_all(x, &io, SLOT, 4, 2) == 0, "saved again");
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 4, 2) == EXT_LOADED && sget(y, XS_SOUND, 1, 0, 32) == 111 &&
          sget(y, XS_SOUND, 1 + per, 0, 32) == 0, "the left-out sector's old 222 is not read");
    w = writes;
    CHECK(ext_copy(y, &io, SLOT, SLOT2, 4, 2) == 0 && writes - w == 5,
          "a copy: both header copies zeroed, the map sector, the one sector and the header (%ld)", writes - w);
    gone(y);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT2, 4, 2) == EXT_LOADED && sget(y, XS_SOUND, 1, 0, 32) == 111, "the copy loads");
    gone(y);
    gone(x);
    printf("ok %s\n", name);
}

static void t_wide(void)
{
    const char *name = "a project record past 64 KiB, and a header of format 1 still loads";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned char old[EXT_SECTOR];
    unsigned k, pay, sec;
    factory();
    ext_geo_from(&g, 6 << 16 | 3, 2, 70000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | EXT_MAXSEC);
    pay = g.at[XS_TRACK] + EXT_PAY * ((g.count[XS_TRACK] + g.per[XS_TRACK] - 1) / g.per[XS_TRACK]);
    sec = 1 + pay / EXT_PAY;
    ext_geo_from(&g, 6 << 16 | 3, 2, 70000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | sec);
    CHECK(g.sectors == sec && g.rec[XS_PROJECT] == 70000 && g.span[XS_PROJECT] == (70000 + EXT_PAY - 1) / EXT_PAY,
          "geometry %u", g.rec[XS_PROJECT]);
    x = fresh(&g);
    sput(x, XS_PROJECT, 1, 8 * 69996, 32, 0x12345678);
    sput(x, XS_PROJECT, 1, 8 * 65536, 16, 0xbeef);
    CHECK(ext_write_all(x, &io, SLOT, 9, 1) == 0, "written");
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 9, 1) == EXT_LOADED, "loaded");
    CHECK(sget(y, XS_PROJECT, 1, 8 * 69996, 32) == 0x12345678 && sget(y, XS_PROJECT, 1, 8 * 65536, 16) == 0xbeef,
          "fields past bit 65536 come back");
    gone(y);
    gone(x);
    /* the same layout under a format 1 header (16-bit record sizes): a small one */
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    sput(x, XS_SOUND, 3, 0, 32, 333);
    CHECK(working(x, 9, 1) == 0, "written");   /* a working copy (format 3, sectors in place) */
    memcpy(old, card[WORK], EXT_SECTOR);
    CHECK(be(old + 4, 2) == 3, "format 3 written");
    tobe(old + 4, 1, 2);
    memset(old + 24, 0, 480);
    for (k = 0; k < XS_N; k++) {
        tobe(old + 24 + 8 * k, be(card[WORK] + 24 + 12 * k, 4), 2);
        tobe(old + 26 + 8 * k, be(card[WORK] + 28 + 12 * k, 2), 2);
        tobe(old + 28 + 8 * k, be(card[WORK] + 32 + 12 * k, 4), 4);
    }
    tobe(old + 508, ext_crc32(old, 508), 4);
    memcpy(card[WORK], old, EXT_SECTOR);
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 9, 1) == EXT_LOADED && sget(y, XS_SOUND, 3, 0, 32) == 333, "format 1 loads");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_bits(void)
{
    const char *name = "fields across byte boundaries, 1 to 32 bits";
    unsigned char r[16];
    unsigned o, w, v;
    for (o = 0; o < 64; o += 3)
        for (w = 1; w <= 32; w++) {
            memset(r, 0xa5, sizeof r);
            v = 0x9e3779b9u * (o + 1) * w;
            if (w < 32)
                v &= (1u << w) - 1;
            ext_put(r, o, w, v);
            CHECK(ext_get(r, o, w) == v, "o %u w %u", o, w);
            CHECK(o < 8 || r[0] == 0xa5, "o %u w %u touched byte 0", o, w);
        }
    printf("ok %s\n", name);
}

static void t_patterns(void)
{
    const char *name = "a pattern's handle carries its 13 tracks' records: given, cloned and released together";
    struct ext_geo g;
    struct ext *x;
    unsigned t, n, m;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    n = ext_alloc(x, XS_PATTERN);
    CHECK(n == 1, "first pattern %u", n);
    sput(x, XS_PATTERN, n, 0, 16, 0x4242);
    for (t = 0; t < EXT_TRACKS; t++)
        ext_put(ext_track(x, n, t), 0, 8, 0x80 + t);
    CHECK(ext_track(x, n, 13) == 0 && ext_track(x, 0, 0) == 0, "track 13 or handle 0");
    CHECK(ext_track(x, NPATTERN, 12) != 0 && ext_track(x, NPATTERN + 1, 0) == 0, "the last pattern's tracks");
    ext_scan_begin(x);
    ext_scan_mark(x, XS_PATTERN, n);
    ext_scan_mark(x, XS_PATTERN, n);
    ext_scan_end(x);
    CHECK(ext_shared(x, XS_PATTERN, n), "shared");
    m = ext_clone(x, XS_PATTERN, n);
    CHECK(m == 2 && sget(x, XS_PATTERN, m, 0, 16) == 0x4242, "clone %u", m);
    for (t = 0; t < EXT_TRACKS; t++)
        CHECK(ext_get(ext_track(x, m, t), 0, 8) == 0x80 + t, "cloned track %u", t);
    /* a save where only the clone is named: the first pattern and its tracks go back to defaults */
    ext_scan_begin(x);
    ext_scan_mark(x, XS_PATTERN, m);
    ext_scan_end(x);
    ext_cleanup(x);
    CHECK(sget(x, XS_PATTERN, n, 0, 16) == 0, "own record released");
    for (t = 0; t < EXT_TRACKS; t++)
        CHECK(ext_get(ext_track(x, n, t), 0, 8) == 0 && ext_get(ext_track(x, m, t), 0, 8) == 0x80 + t, "track %u", t);
    CHECK(ext_alloc(x, XS_PATTERN) == n, "released handle given again");
    gone(x);
    printf("ok %s\n", name);
}

static void t_big_records(void)
{
    const char *name = "records over a sector start one each and come back after a reload";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned h, sec, pay;
    factory();
    /* kits 1000 bytes: two sectors each */
    ext_geo_from(&g, 6 << 16 | 1000, 2, 5, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | EXT_MAXSEC);
    pay = g.at[XS_TRACK] + EXT_PAY * ((g.count[XS_TRACK] + g.per[XS_TRACK] - 1) / g.per[XS_TRACK]);
    sec = 1 + pay / EXT_PAY;
    ext_geo_from(&g, 6 << 16 | 1000, 2, 5, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | sec);
    CHECK(g.sectors == sec && g.span[XS_KIT] == 2 && g.per[XS_KIT] == 0, "geometry");
    x = fresh(&g);
    for (h = 1; h <= NKIT; h++) {
        unsigned char *r = ext_rec(x, XS_KIT, h);
        CHECK((unsigned)(r - x->pay) == g.ram[XS_KIT] + 1000 * (h - 1), "kit %u packed in RAM", h);
        ext_put(r, 0, 32, 0x10000 + h);
        ext_put(r, 8 * 996, 32, 0x20000 + h);
    }
    ext_write_all(x, &io, SLOT, 9, 1);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 9, 1) == EXT_LOADED, "load");
    for (h = 1; h <= NKIT; h++)
        CHECK(sget(y, XS_KIT, h, 0, 32) == 0x10000 + h && sget(y, XS_KIT, h, 8 * 996, 32) == 0x20000 + h, "kit %u", h);
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_crc(void)
{
    const char *name = "CRC-32 is the usual one";
    const char *name2 = "123456789";
    CHECK(ext_crc32((const unsigned char *)name2, 9) == 0xcbf43926u, "%08x", ext_crc32((const unsigned char *)name2, 9));
    printf("ok %s\n", name);
}

/* ---- saves to the home slot (format 4's map) and the working copy over it (format 5) ---- */

#define WORK2 6000                      /* the other working-state mirror */

/* a project saved whole to slot 0, then loaded from it as LOAD PROJECT does */
static struct ext *loaded(const struct ext_geo *g, unsigned id, unsigned count, unsigned n, unsigned seed)
{
    struct ext *x = fresh(g), *y;
    working(x, id, 0);
    fill(x, n, seed);
    mark(x, n);
    save(x, id, count);
    gone(x);
    y = fresh(g);
    if (ext_load(y, &io, SLOT, id, count) != EXT_LOADED)
        return y;
    working(y, id, count);
    mark(y, n);
    ext_scan_end(y);
    return y;
}

static void t_home_save(void)
{
    const char *name = "a home save writes the changed sectors, their map sector and one header copy";
    struct ext_geo g;
    struct ext *x, *y;
    long w;
    unsigned per;
    factory();
    geo(&g, 6, 3, 1, 1);
    per = g.per[XS_SOUND];
    x = loaded(&g, 7, 1, 200, 1);
    CHECK(x->mbase == SLOT && x->wover, "loaded over the slot (%u %u)", x->mbase, x->wover);
    sput(x, XS_SOUND, 1, 0, 32, 4242);
    sput(x, XS_SOUND, 1 + 2 * per, 0, 32, 4343);
    ext_scan_end(x);
    ext_cleanup(x);
    w = writes;
    CHECK(ext_save(x, &io, SLOT, 7, 1, 7, 2) == 0, "saved");
    CHECK(writes - w == 4 && x->wrote == 2, "two sectors, a map sector and a header copy (%ld, %u)", writes - w, x->wrote);
    w = writes;
    CHECK(ext_save(x, &io, SLOT, 7, 2, 7, 3) == 0 && writes - w == 1, "nothing changed: the header copy alone (%ld)",
          writes - w);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 7, 3) == EXT_LOADED && y->bad == 0 && sget(y, XS_SOUND, 1, 0, 32) == 4242 &&
          sget(y, XS_SOUND, 1 + 2 * per, 0, 32) == 4343 && sget(y, XS_SOUND, 2, 0, 32) == 1002, "new values");
    CHECK(ext_load(y, &io, SLOT, 7, 2) == EXT_LOADED && sget(y, XS_SOUND, 1, 0, 32) == 4242, "the copy before");
    CHECK(ext_load(y, &io, SLOT, 7, 1) == EXT_DEFAULTS, "two saves back: its header copy is reused");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* every write of a home save cut, torn or not, with a sector going back to
 * zeros and a record released by the cleanup: under the old stamp the slot
 * holds the old save whole, under the new one the new save (once complete) */
static void t_cut_home_save(void)
{
    const char *name = "a power cut at any write of a home save keeps the old save whole";
    struct ext_geo g;
    struct ext *x, *y;
    long total = 0, k;
    int t, r;
    unsigned h, per;
    geo(&g, 6, 3, 1, 1);
    per = g.per[XS_SOUND];
    for (t = 0; t < 2; t++)
        for (k = 0; k <= total || !total; k++) {
            factory();
            x = loaded(&g, 9, 1, 300, 3);
            for (h = 1; h <= 100; h++)
                sput(x, XS_SOUND, h, 0, 32, 4000 + h);
            mark(x, 300 - per);          /* the last sector's sounds named by nobody: released, zeroed */
            ext_scan_end(x);
            ext_cleanup(x);
            writes = 0;
            limit = total ? k : -1;
            tear = t;
            r = ext_save(x, &io, SLOT, 9, 1, 9, 2);
            limit = -1;
            if (!total) {
                total = writes;
                gone(x);
                k = -1;
                continue;
            }
            y = fresh(&g);
            CHECK(ext_load(y, &io, SLOT, 9, 1) == EXT_LOADED && y->bad == 0 && holds(y, 300, 3),
                  "old stamp after %ld of %ld writes (torn %d): bad %u", k, total, t, y->bad);
            r = ext_load(y, &io, SLOT, 9, 2);
            if (k < total || t)                  /* (torn at the last write: the header) */
                CHECK(r == EXT_DEFAULTS, "no new copy before its header (%ld)", k);
            else {
                CHECK(r == EXT_LOADED && y->bad == 0, "the new copy (%d, bad %u, k %ld, torn %d)", r, y->bad, k, t);
                for (h = 1; h <= 300; h++)
                    CHECK(sget(y, XS_SOUND, h, 0, 32) == (h <= 100 ? 4000 + h : h <= 300 - per ? 3000 + h : 0),
                          "sound %u", h);
            }
            gone(x);
            gone(y);
        }
    (void)r;
    printf("ok %s\n", name);
}

/* a save cut before stock wrote the project, the boot, and the save again:
 * the retry reuses what the cut one wrote and the old save stays whole */
static void t_save_again(void)
{
    const char *name = "after a cut save, the boot and the save again: old and new saves both whole";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned h;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = loaded(&g, 4, 1, 200, 1);
    for (h = 1; h <= 200; h++)
        sput(x, XS_SOUND, h, 0, 32, 5000 + h);
    drain(x);
    limit = 3;
    ext_save(x, &io, SLOT, 4, 1, 4, 2);
    limit = -1;
    gone(x);
    y = fresh(&g);                       /* the boot: stock's state still says count 1 */
    CHECK(ext_load(y, &io, WORK, 4, 1) == EXT_LOADED && y->bad == 0 && holds(y, 200, 5), "the working copy");
    CHECK(y->mbase == SLOT, "over the slot");
    ext_restage(y, &io, WORK2, 4, 1);
    while (ext_tick(y, &io, WORK2) == 1)
        ;
    mark(y, 200);
    CHECK(save(y, 4, 2) == 0, "saved again");
    x = fresh(&g);
    CHECK(ext_load(x, &io, SLOT, 4, 2) == EXT_LOADED && x->bad == 0 && holds(x, 200, 5), "the new save");
    CHECK(ext_load(x, &io, SLOT, 4, 1) == EXT_LOADED && x->bad == 0 && holds(x, 200, 1), "the old save");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_overlay(void)
{
    const char *name = "a load writes the working header alone; the boot reads the slot under the edits";
    struct ext_geo g;
    struct ext *x, *y;
    long w;
    unsigned per, n;
    factory();
    geo(&g, 6, 3, 1, 1);
    per = g.per[XS_SOUND];
    x = fresh(&g);
    working(x, 6, 0);
    fill(x, 400, 2);
    mark(x, 400);
    save(x, 6, 1);
    gone(x);
    x = fresh(&g);
    CHECK(ext_load(x, &io, SLOT, 6, 1) == EXT_LOADED, "load");
    w = writes;
    CHECK(ext_restage(x, &io, WORK, 6, 1) == 0 && writes - w == 1 && ext_tick(x, &io, WORK) == 0,
          "LOAD PROJECT: the header alone (%ld)", writes - w);
    sput(x, XS_SOUND, 5, 0, 32, 777);
    sput(x, XS_SOUND, 5 + 3 * per, 0, 32, 888);
    n = 0;
    while (ext_tick(x, &io, WORK) == 1)
        n++;
    CHECK(n == 4, "two sectors, each followed by the header with it in the map (%u)", n);
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 6, 1) == EXT_LOADED && y->bad == 0 && y->mbase == SLOT, "the boot's load");
    CHECK(sget(y, XS_SOUND, 5, 0, 32) == 777 && sget(y, XS_SOUND, 5 + 3 * per, 0, 32) == 888 &&
          sget(y, XS_SOUND, 6, 0, 32) == 2006 && sget(y, XS_SOUND, 400, 0, 32) == 2400, "slot and edits");
    w = writes;
    ext_restage(y, &io, WORK2, 6, 1);
    while (ext_tick(y, &io, WORK2) == 1)
        ;
    CHECK(writes - w == 4, "to the other working area: the two edited sectors and the header (%ld)", writes - w);
    gone(x);
    x = fresh(&g);
    CHECK(ext_load(x, &io, WORK2, 6, 1) == EXT_LOADED && sget(x, XS_SOUND, 5, 0, 32) == 777 &&
          sget(x, XS_SOUND, 7, 0, 32) == 2007, "the next boot");
    w = writes;
    mark(y, 400);
    ext_scan_end(y);
    ext_cleanup(y);
    CHECK(ext_save(y, &io, SLOT, 6, 1, 6, 2) == 0 && writes - w == 4, "the save: two sectors, map, header (%ld)",
          writes - w);
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_paste_over_home(void)
{
    const char *name = "a paste over the slot the working copy reads: the working copy takes it all first";
    struct ext_geo g;
    struct ext *x, *y, *z;
    factory();
    geo(&g, 6, 3, 1, 1);
    z = fresh(&g);                       /* another project in slot 1 */
    fill(z, 50, 8);
    ext_write_all(z, &io, SLOT2, 99, 1);
    x = loaded(&g, 3, 1, 100, 6);
    sput(x, XS_SOUND, 1, 0, 32, 1);
    drain(x);
    CHECK(ext_detach(x, &io, WORK, 3, 1) == 0 && ext_copy(x, &io, SLOT2, SLOT, 99, 1) == 0, "paste");
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 3, 1) == EXT_LOADED && y->bad == 0 && sget(y, XS_SOUND, 1, 0, 32) == 1 &&
          sget(y, XS_SOUND, 2, 0, 32) == 6002 && sget(y, XS_SOUND, 100, 0, 32) == 6100, "the live records");
    CHECK(ext_load(y, &io, SLOT, 99, 1) == EXT_LOADED && holds(y, 50, 8), "the pasted copy");
    gone(x);
    gone(y);
    gone(z);
    printf("ok %s\n", name);
}

static void t_many_saves(void)
{
    const char *name = "a hundred home saves: each loads back, each writes only its changes";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned i, h, v[NSOUND + 1];
    long w;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = loaded(&g, 2, 1, NSOUND, 1);
    for (h = 1; h <= NSOUND; h++)
        v[h] = 1000 + h;
    for (i = 2; i < 102; i++) {
        for (h = 1 + i * 37 % NSOUND; h <= NSOUND && h < 1 + i * 37 % NSOUND + 90; h++)
            sput(x, XS_SOUND, h, 0, 32, v[h] = i * 100000 + h);
        mark(x, NSOUND);
        w = writes;
        CHECK(save(x, 2, i) == 0, "save %u", i);
        CHECK(x->wrote <= 3, "save %u wrote %u sectors", i, x->wrote);
        CHECK(writes - w <= 10, "save %u: %ld writes", i, writes - w);
    }
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 2, 101) == EXT_LOADED && y->bad == 0, "load");
    for (h = 1; h <= NSOUND; h++)
        CHECK(sget(y, XS_SOUND, h, 0, 32) == v[h], "sound %u", h);
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_too_big(void)
{
    const char *name = "a change larger than the free sectors falls back to a whole save";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned sec, pay, i, ok = 1;
    unsigned char *r;
    factory();
    ext_geo_from(&g, 6 << 16 | 3, 2, 1400000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | EXT_MAXSEC);
    pay = g.at[XS_TRACK] + EXT_PAY * ((g.count[XS_TRACK] + g.per[XS_TRACK] - 1) / g.per[XS_TRACK]);
    sec = 1 + pay / EXT_PAY;
    ext_geo_from(&g, 6 << 16 | 3, 2, 1400000, 1 << 16 | 2, 1 << 24 | 1 << 16 | 1 << 8 | 1, 1 << 24 | 1 << 16 | sec);
    CHECK(g.sectors == sec && sec > EXT_MAXSEC / 2 && sec <= EXT_SLOTSEC, "geometry %u", sec);
    x = fresh(&g);
    r = ext_rec(x, XS_PROJECT, 1);
    for (i = 0; i < 1400000; i += 400)
        r[i] = 1, ext_touch(x, r + i, 1);
    calls = 0;
    CHECK(ext_write_all(x, &io, SLOT, 5, 1) == 0, "first save");
    CHECK(!io.write_n || calls == (long)(x->wrote + EXT_RUN - 1) / EXT_RUN + 3, "a whole save of %u sectors in %ld calls", x->wrote, calls);
    for (i = 0; i < 1400000; i += 400)
        r[i] = 2, ext_touch(x, r + i, 1);
    CHECK(ext_save(x, &io, SLOT, 5, 1, 5, 2) == 0 && x->wrote > EXT_MAXSEC / 2, "whole (%u)", x->wrote);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 5, 2) == EXT_LOADED && y->bad == 0, "load");
    r = ext_rec(y, XS_PROJECT, 1);
    for (i = 0; i < 1400000; i += 400)
        ok &= r[i] == 2;
    CHECK(ok, "values");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

static void t_runs(void)
{
    const char *name = "consecutive sectors go out in runs of EXT_RUN, one call each";
    struct ext_geo g;
    struct ext *x, *y;
    long c, w;
    unsigned d;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    fill(x, NSOUND, 4);
    d = (NSOUND + g.per[XS_SOUND] - 1) / g.per[XS_SOUND];
    c = calls;
    w = writes;
    CHECK(ext_write_all(x, &io, SLOT, 5, 1) == 0, "saved");
    CHECK(writes - w == (long)d + 4, "sectors %ld: two header copies zeroed, the data, a map sector, a header", writes - w);
    CHECK(!io.write_n || calls - c == (long)(d + EXT_RUN - 1) / EXT_RUN + 3, "calls %ld for %u data sectors: the header copies, the data runs, the map, the header", calls - c, d);
    c = calls;
    CHECK(ext_flush(x, &io, WORK) == 0 && (!io.write_n || calls - c == (long)(d + EXT_RUN - 1) / EXT_RUN), "a flush's calls %ld",
          calls - c);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 5, 1) == EXT_LOADED && y->bad == 0 && holds(y, NSOUND, 4), "loads");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* ext_due says yes exactly while ext_tick has work: the drain task's wake */
static void t_due(void)
{
    const char *name = "ext_due follows ext_tick's work: sectors, the map's header, restage's header";
    struct ext_geo g;
    struct ext *x;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    CHECK(!ext_due(x), "a fresh extension: nothing");
    CHECK(ext_restage(x, &io, WORK, 3, 0) == 0, "restaged");
    while (ext_due(x))
        CHECK(ext_tick(x, &io, WORK) == 1, "due: a tick writes");
    CHECK(ext_tick(x, &io, WORK) == 0, "not due: a tick writes nothing");
    sput(x, XS_SOUND, 1, 0, 32, 7);
    CHECK(ext_due(x), "a field set: due");
    CHECK(ext_tick(x, &io, WORK) == 1, "its sector");
    CHECK(ext_due(x), "the sector was new to the map: the header still due");
    CHECK(ext_tick(x, &io, WORK) == 1 && !ext_due(x), "the header, then nothing");
    sput(x, XS_SOUND, g.count[XS_SOUND], 0, 32, 9);   /* the last record: a high sector */
    CHECK(ext_due(x), "a high sector: due");
    drain(x);
    CHECK(!ext_due(x) && ext_tick(x, &io, WORK) == 0, "drained");
    gone(x);
    printf("ok %s\n", name);
}

/* the drain task's ext_drain: consecutive dirty sectors in one call a run */
static void t_drain_runs(void)
{
    const char *name = "ext_drain writes the working copy a run of EXT_RUN at a time";
    struct ext_geo g;
    struct ext *x, *y;
    long c;
    unsigned d, runs, n = 0;
    int r;
    factory();
    geo(&g, 200, 3, 1, 1);   /* about 1,300 sound sectors: several runs */
    x = fresh(&g);
    CHECK(ext_restage(x, &io, WORK, 3, 0) == 0, "restaged");
    while (ext_drain(x, &io, WORK) == 1)
        ;
    fill(x, NSOUND, 4);
    d = (NSOUND + g.per[XS_SOUND] - 1) / g.per[XS_SOUND];
    runs = (d + EXT_RUN - 1) / EXT_RUN;
    c = calls;
    while ((r = ext_drain(x, &io, WORK)) == 1)
        n++;
    CHECK(r == 0 && !ext_due(x) && runs > 1, "drained (%u runs)", runs);
    CHECK(!io.write_n || (calls - c == (long)n && n == runs + (runs - 1) / EXT_DRUNS + 1),
          "%u data sectors in %ld calls: %u runs, a header after each EXT_DRUNS and at the end", d, calls - c, runs);
    y = fresh(&g);
    CHECK(ext_load(y, &io, WORK, 3, 0) == EXT_LOADED && holds(y, NSOUND, 4), "the working copy loads");
    gone(y);
    gone(x);
    printf("ok %s\n", name);
}

/* where record r (from 0) of scope k sits on the card, as the layout before RAM packing had it in RAM too:
 * the payload sector and the byte in it */
static unsigned card_at(const struct ext_geo *g, unsigned k, unsigned r, unsigned b, unsigned *byte)
{
    unsigned o;
    if (g->per[k])
        o = g->at[k] + r / g->per[k] * EXT_PAY + r % g->per[k] * g->rec[k] + b;
    else
        o = g->at[k] + r * g->span[k] * EXT_PAY + b;
    *byte = o % EXT_PAY;
    return 1 + o / EXT_PAY;
}

/* RAM packed tight, the card as before: every record's bytes land where the
 * card layout puts them, the filler stays zeros, a touch marks the sector
 * the card holds the byte in and no other, and a load brings them back */
static void t_packed(void)
{
    const char *name = "records packed in RAM go to the card's padded layout and back";
    static const unsigned sz[][4] = {   /* sound, kit, project, track|pattern (track << 16 | pattern) */
        {300, 3, 5, 1 << 16 | 2}, {6, 1000, 70, 7 << 16 | 33}, {2, 505, 504, 250 << 16 | 1200}, {1, 1, 4000, 0}};
    unsigned c, k, h, b, s, by, i, v = 777, bad;
    for (c = 0; c < sizeof sz / sizeof sz[0]; c++) {
        struct ext_geo g, t;
        struct ext *x, *y;
        unsigned char sec[EXT_SECTOR];
        factory();
        ext_geo_from(&t, sz[c][0] << 16 | sz[c][1], 9, sz[c][2], sz[c][3], 1 << 24 | 1 << 16 | 1 << 8 | 1,
                     1 << 24 | 1 << 16 | EXT_MAXSEC);
        for (k = 0, s = 0; k < XS_N; k++)
            if (t.count[k])
                s = t.at[k] / EXT_PAY + (t.per[k] ? (t.count[k] + t.per[k] - 1) / t.per[k] : t.count[k] * t.span[k]);
        ext_geo_from(&g, sz[c][0] << 16 | sz[c][1], 9, sz[c][2], sz[c][3], 1 << 24 | 1 << 16 | 1 << 8 | 1,
                     1 << 24 | 1 << 16 | (1 + s));
        CHECK(g.sectors == 1 + s, "case %u: layout", c);
        for (k = 0, s = 0; k < XS_N; k++)
            s += g.rec[k] * g.count[k];
        CHECK(g.bytes == s && ext_ram_bytes(&g) == ((s + 15) & ~15u) + ((2 * g.sectors + 15) & ~15u),
              "case %u: RAM %u of %u", c, g.bytes, s);
        x = fresh(&g);
        /* a touch of one byte marks its card sector alone */
        for (k = 0; k < XS_N; k++)
            for (h = 1; h <= g.count[k]; h += 1 + h / 3) {
                unsigned char *r = ext_rec(x, k, h);
                b = (h * 131) % g.rec[k];
                memset(x->dirty, 0, sizeof x->dirty);
                ext_touch(x, r + b, 1);
                s = card_at(&g, k, h - 1, b, &by);
                for (i = 1, bad = 0; i < g.sectors; i++)
                    bad += (x->dirty[i >> 3] >> (i & 7) & 1) != (i == s);
                CHECK(!bad, "case %u: scope %u record %u byte %u marks sector %u alone", c, k, h, b, s);
            }
        /* every byte of every record: a value of its own, through ext_touch */
        for (k = 0; k < XS_N; k++)
            for (h = 1; h <= g.count[k]; h++) {
                unsigned char *r = ext_rec(x, k, h);
                for (b = 0; b < g.rec[k]; b++)
                    v = v * 1103515245u + 12345u, r[b] = (v >> 16) | 1;
                ext_touch(x, r, g.rec[k]);
            }
        memset(x->dirty, 0, sizeof x->dirty);
        for (s = 1; s < g.sectors; s++)
            x->dirty[s >> 3] |= 1 << (s & 7);
        CHECK(ext_flush(x, &io, WORK) == 0 && ext_write_header(x, &io, WORK, 9, 1) == 0, "case %u: written", c);
        /* the card: each record's bytes where the padded layout has them, zeros elsewhere in each payload */
        for (s = 1; s < g.sectors; s++) {
            static unsigned char want[EXT_PAY];
            memset(want, 0, sizeof want);
            for (k = 0; k < XS_N; k++)
                for (h = 1; h <= g.count[k]; h++)
                    for (b = 0; b < g.rec[k]; b++)
                        if (card_at(&g, k, h - 1, b, &by) == s)
                            want[by] = ext_rec(x, k, h)[b];
            rd(0, WORK + s, sec);
            CHECK(!memcmp(sec, want, EXT_PAY), "case %u: sector %u holds the padded layout", c, s);
        }
        y = fresh(&g);
        CHECK(ext_load(y, &io, WORK, 9, 1) == EXT_LOADED && !y->bad, "case %u: loaded", c);
        CHECK(!memcmp(x->pay, y->pay, g.bytes), "case %u: the records come back", c);
        gone(y);
        gone(x);
    }
    printf("ok %s\n", name);
}

/* reads in runs: a load reads a slot's pool and a working copy's sectors a
 * run at a time, a paste copies them a run at a time, and a sector the card
 * fails costs that sector alone */
static void t_read_runs(void)
{
    const char *name = "loads and pastes read in runs of EXT_RUN; a failed sector costs itself";
    struct ext_geo g;
    struct ext *x, *y;
    long c, rc, w;
    unsigned d, runs, maps, e;
    factory();
    geo(&g, 200, 3, 1, 1);
    x = fresh(&g);
    fill(x, NSOUND, 4);
    d = (NSOUND + g.per[XS_SOUND] - 1) / g.per[XS_SOUND];
    runs = (d + EXT_RUN - 1) / EXT_RUN;
    maps = (g.sectors + EXT_MAPE - 1) / EXT_MAPE;
    CHECK(runs > 1, "several runs (%u sectors)", d);
    CHECK(ext_write_all(x, &io, SLOT, 5, 1) == 0, "saved");
    y = fresh(&g);
    rc = rcalls;
    CHECK(ext_load(y, &io, SLOT, 5, 1) == EXT_LOADED && y->bad == 0 && holds(y, NSOUND, 4), "loads");
    /* two header copies, the map sectors, the data */
    CHECK(rcalls - rc == (long)(io.read_n ? EXT_HDRS + maps + runs : EXT_HDRS + maps + d),
          "a slot load's reads %ld: %u data sectors, %u map sectors", rcalls - rc, d, maps);
    /* the working copy */
    CHECK(ext_restage(x, &io, WORK, 5, 1) == 0, "restaged");
    while (ext_tick(x, &io, WORK) == 1)
        ;
    gone(y);
    y = fresh(&g);
    rc = rcalls;
    CHECK(ext_load(y, &io, WORK, 5, 1) == EXT_LOADED && y->bad == 0 && holds(y, NSOUND, 4), "the working copy loads");
    CHECK(!io.read_n || rcalls - rc <= (long)(EXT_HDRS + 1 + EXT_HDRS + maps + 2 * runs),
          "a working copy's load in %ld reads", rcalls - rc);
    /* a paste: the map, then the data a run at a time */
    rc = rcalls;
    c = calls;
    w = writes;
    CHECK(ext_copy(y, &io, SLOT, SLOT2, 5, 1) == 0, "pasted");
    CHECK(writes - w == (long)d + maps + 3, "a paste's writes %ld: two header copies, the maps, the data, a header",
          writes - w);
    CHECK(!io.read_n || calls - c == (long)(2 + maps + runs + 1), "a paste's write calls %ld", calls - c);
    CHECK(!io.read_n || rcalls - rc == (long)(EXT_HDRS + maps + runs + 1), "a paste's read calls %ld", rcalls - rc);
    gone(y);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT2, 5, 1) == EXT_LOADED && y->bad == 0 && holds(y, NSOUND, 4), "the paste loads");
    /* a sector the card fails in the middle of a run: the rest of the run still loads */
    e = SLOT + EXT_POOL + d / 2;
    badread = e;
    gone(y);
    y = fresh(&g);
    CHECK(ext_load(y, &io, SLOT, 5, 1) == EXT_LOADED && y->bad == 1, "one bad sector (%u)", y->bad);
    {
        unsigned h, lost = 0, per = g.per[XS_SOUND];
        for (h = 1; h <= NSOUND; h++)
            if (sget(y, XS_SOUND, h, 0, 32) != 4 * 1000 + h)
                lost++;
        CHECK(lost == per, "only the failed sector's %u records at defaults (%u)", per, lost);
    }
    CHECK(ext_copy(y, &io, SLOT, SLOT2, 5, 1) == -1, "a paste the card can't read fails");
    badread = ~0u;
    gone(y);
    gone(x);
    printf("ok %s\n", name);
}

/* a load after many changed-only saves (the pool no longer in order) reads the same as the slot holds */
static void t_read_fragmented(void)
{
    const char *name = "a load and a paste after many changed-only saves read every record back";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned h, i;
    static unsigned v[NSOUND + 1];
    factory();
    geo(&g, 200, 3, 1, 1);
    x = fresh(&g);
    for (h = 1; h <= NSOUND; h++)
        sput(x, XS_SOUND, h, 0, 32, v[h] = 7000 + h);
    CHECK(ext_write_all(x, &io, SLOT, 3, 1) == 0, "first save");
    for (i = 2; i < 40; i++) {
        for (h = 1 + i * 53 % NSOUND; h <= NSOUND && h < 1 + i * 53 % NSOUND + 300; h += 7)
            sput(x, XS_SOUND, h, 0, 32, v[h] = i * 100000 + h);
        CHECK(ext_save(x, &io, SLOT, 3, i - 1, 3, i) == 0, "save %u", i);
    }
    CHECK(ext_copy(x, &io, SLOT, SLOT2, 3, 39) == 0, "pasted");
    for (i = 0; i < 2; i++) {
        long rc = rcalls;
        y = fresh(&g);
        CHECK(ext_load(y, &io, i ? SLOT2 : SLOT, 3, 39) == EXT_LOADED && y->bad == 0, "load %u", i);
        /* the pool in rising order whatever the map's: about a call a window of EXT_RUN, not one a sector */
        CHECK(!io.read_n || rcalls - rc <= 64, "load %u: %ld reads for %u sectors", i, rcalls - rc, g.sectors);
        for (h = 1; h <= NSOUND; h++)
            CHECK(sget(y, XS_SOUND, h, 0, 32) == v[h], "%s: sound %u", i ? "the paste" : "the slot", h);
        gone(y);
    }
    gone(x);
    printf("ok %s\n", name);
}

/* (0.37) x->freed: what ev_ext's FREED tells */
static unsigned freed_seen[EXT_HMAX];
static void note_freed(struct ext *x, unsigned scope, unsigned h)
{
    (void)x;
    if (scope == XS_SOUND && h < EXT_HMAX)
        freed_seen[h]++;
}

static void t_freed(void)
{
    const char *name = "freed: settle and cleanup tell each record nobody names";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned h, n;
    factory();
    geo(&g, 6, 3, 1, 1);
    x = fresh(&g);
    fill(x, 10, 1);
    ext_write_all(x, &io, SLOT, 5, 3);
    y = fresh(&g);
    ext_load(y, &io, SLOT, 5, 3);
    y->freed = note_freed;
    memset(freed_seen, 0, sizeof freed_seen);
    ext_scan_begin(y);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_end(y);
    ext_settle(y);
    n = 0;
    for (h = 1; h <= 10; h++)
        n += freed_seen[h] == (h > 5);
    CHECK(n == 10, "settle: 6..10 zeroed and told, 1..5 not");
    memset(freed_seen, 0, sizeof freed_seen);
    ext_scan_begin(y);
    for (h = 1; h <= 5; h++)
        ext_scan_mark(y, XS_SOUND, h);
    ext_scan_end(y);
    ext_cleanup(y);
    n = 0;
    for (h = 1; h <= 10; h++)
        n += freed_seen[h] == (h > 5);
    CHECK(n == 10, "cleanup: the held ones free again and told");
    memset(freed_seen, 0, sizeof freed_seen);
    ext_cleanup(y);
    n = 0;
    for (h = 1; h <= 10; h++)
        n += freed_seen[h];
    CHECK(n == 0, "a second cleanup tells nothing");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* (0.37) handles with no field (ext_geo_handles, extio.c's setup with an
 * ev_ext subscriber): a layout of no record is its header sector alone, the
 * handles given, cloned, kept by a save and read back under the stamp, and
 * no record's bytes handed out */
static void t_bare(void)
{
    const char *name = "handles with no field: the header alone, handles given, saved and read back";
    struct ext_geo g;
    struct ext *x, *y;
    unsigned k, h[3], c, n;
    static const unsigned sc[3] = {XS_SOUND, XS_KIT, XS_PATTERN};
    factory();
    ext_geo_from(&g, 0, 0, 0, 0, 0, 0);
    CHECK(g.sectors == 0, "no field: no extension (%u)", g.sectors);
    ext_geo_handles(&g);
    CHECK(g.sectors == 1 && g.bytes == 0 && ext_ram_bytes(&g) == 16, "the header alone: %u sectors, %u bytes, ram %u",
          g.sectors, g.bytes, ext_ram_bytes(&g));
    for (k = 0; k < XS_N; k++)
        CHECK(g.at[k] == 0 && g.rec[k] == 0, "scope %u at %u", k, g.at[k]);
    x = calloc(1, sizeof *x);
    ext_setup(x, calloc(1, 16), &g);     /* extio.c's bare_ram; no run staging */
    x->run = 0;
    CHECK(ext_handles(x, XS_SOUND) == 2 * 128 * 12 + 128 + 2 * 12 && ext_handles(x, XS_KIT) == 2 * 128 + 2 &&
          ext_handles(x, XS_PATTERN) == 1 + 128 + 2 && ext_handles(x, XS_TRACK) == 0, "handle counts");
    CHECK(working(x, 41, 0) == 0, "restage");
    for (k = 0; k < 3; k++) {
        h[k] = ext_alloc(x, sc[k]);
        CHECK(h[k] == 1, "scope %u given %u", sc[k], h[k]);
        CHECK(!ext_rec(x, sc[k], h[k]), "scope %u: a 0-byte record hands out no pointer", sc[k]);
    }
    CHECK(!ext_track(x, h[2], 0), "no track record");
    ext_mark_shared(x, XS_SOUND, h[0]);
    c = ext_clone(x, XS_SOUND, h[0]);
    CHECK(c == 2, "clone %u", c);
    ext_scan_begin(x);
    ext_scan_mark(x, XS_SOUND, 1);
    ext_scan_mark(x, XS_KIT, 1);
    ext_scan_mark(x, XS_PATTERN, 1);
    memset(freed_seen, 0, sizeof freed_seen);
    x->freed = note_freed;
    CHECK(save(x, 41, 1) == 0, "save");
    CHECK(freed_seen[2] == 1 && freed_seen[1] == 0, "the save frees the clone nobody names");
    CHECK(ext_alloc(x, XS_SOUND) == 2, "and gives it again");
    n = writes;
    drain(x);
    CHECK(writes == n, "nothing to drain: %ld writes", writes - n);
    y = calloc(1, sizeof *y);
    ext_setup(y, calloc(1, 16), &g);
    CHECK(ext_load(y, &io, SLOT, 41, 1) == EXT_LOADED, "the slot reads back under the stamp");
    CHECK(ext_load(y, &io, WORK, 41, 1) == EXT_LOADED, "the working copy too");
    CHECK(ext_load(y, &io, SLOT, 41, 0) == EXT_DEFAULTS, "another stamp: defaults");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

/* (0.37) a layout with fields in some scopes: the handles in the others take
 * no byte of RAM or card, and records saved without them read back with them */
static void t_handles_added(void)
{
    const char *name = "handles added beside fields: same records, read back across the change";
    struct ext_geo a, b;
    struct ext *x, *y;
    unsigned k;
    factory();
    ext_geo_from(&a, 6 << 16, 0, 0, 0, 1 << 24, 0);
    ext_geo_from(&a, 6 << 16, 0, 0, 0, 1 << 24, 1 + a.at[XS_TRACK] / EXT_PAY);   /* sounds only */
    b = a;
    ext_geo_handles(&b);
    CHECK(a.sectors > 1 && b.sectors == a.sectors && b.bytes == a.bytes, "sectors %u %u bytes %u %u", a.sectors,
          b.sectors, a.bytes, b.bytes);
    for (k = 0; k < XS_N; k++)
        CHECK(a.at[k] == b.at[k] && a.ram[k] == b.ram[k], "scope %u moved", k);
    CHECK(a.count[XS_KIT] == 0 && b.count[XS_KIT] == 2 * 128 + 2 && b.count[XS_PATTERN] == 1 + 128 + 2 &&
          b.count[XS_SOUND] == a.count[XS_SOUND], "counts");
    x = fresh(&a);
    fill(x, 30, 4);
    ext_write_all(x, &io, SLOT, 7, 2);
    y = fresh(&b);
    CHECK(ext_load(y, &io, SLOT, 7, 2) == EXT_LOADED && holds(y, 30, 4), "the sounds read back with handles on");
    CHECK(ext_alloc(y, XS_KIT) == 1 && !ext_rec(y, XS_KIT, 1), "a kit handle, no bytes");
    mark(y, 30);
    CHECK(save(y, 7, 3) == 0, "save with handles");
    gone(x);
    x = fresh(&a);
    CHECK(ext_load(x, &io, SLOT, 7, 3) == EXT_LOADED && holds(x, 30, 4), "and back without them");
    gone(x);
    gone(y);
    printf("ok %s\n", name);
}

int main(int argc, char **argv)
{
    if (argc == 8 && !strcmp(argv[1], "geo")) {
        struct ext_geo g;
        unsigned k;
        ext_geo_from(&g, strtoul(argv[2], 0, 0), strtoul(argv[3], 0, 0), strtoul(argv[4], 0, 0),
                     strtoul(argv[5], 0, 0), strtoul(argv[6], 0, 0), strtoul(argv[7], 0, 0));
        for (k = 0; k < XS_N; k++)
            printf("%u %u %u\n", g.rec[k], g.count[k], g.at[k]);
        printf("%u\n", g.sectors);
        printf("%u\n", g.bytes);
        return 0;
    }
    t_crc();
    t_bits();
    t_tick_survives();
    t_save_then_reboot();
    t_cut_during_save();
    t_torn_tick();
    t_write_during_write();
    t_layout_grows();
    t_generation();
    t_stamps();
    t_handles();
    t_scan_due();
    t_due_flag();
    t_freed();
    t_bare();
    t_handles_added();
    t_fewer_records();
    t_copy();
    t_patterns();
    t_big_records();
    t_packed();
    t_wide();
    t_blob();
    t_junk();
    t_restage();
    t_map();
    t_home_save();
    t_cut_home_save();
    t_save_again();
    t_overlay();
    t_paste_over_home();
    t_many_saves();
    t_too_big();
    t_runs();
    t_due();
    t_drain_runs();
    t_read_runs();
    t_read_fragmented();
    if (argc == 1) {                    /* again, with sector-at-a-time calls */
        printf("-- without read_n and write_n\n");
        io.read_n = 0;
        io.write_n = 0;
        return main(2, argv) || fails != 0;
    }
    return fails != 0;
}
