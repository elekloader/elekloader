/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.28: the project's extension, the records the linked mods'
 * extension fields live in (docs/ADAPTING.md, "Extension storage"). No firmware
 * address here: extio.c gives it the RAM, the block device and the items'
 * handles, and tests/core_ar2_ext_host.c runs it on a computer against a
 * fake card that tears writes and loses power between any two.
 *
 * In RAM the payload is as on the card, EXT_PAY bytes a sector: the
 * project's record, the 4 global slots', the sounds', the kits', the
 * patterns' and their tracks' (13 a pattern, under its handle), each scope
 * from a sector of its own, as store.ext_geometry lays them out. A record
 * no larger than a sector's payload never crosses one (as many as fit go
 * to each sector), a larger one starts a sector, and the linker keeps every
 * field inside a sector, so no torn write leaves half a value. On the card
 * an extension is a header sector, then the payload sectors; each ends in a
 * footer (a magic, its number, a CRC-32 of the rest), so one torn write
 * costs the records in one sector. The header names the project (its ID and save
 * counter, which the project's own stamp repeats), the slot the records
 * were last saved to (home; a project paste copies it, so a pasted slot's
 * says the source's) and the layout the records were written in; a load reads them back only under the same
 * stamp, and moves them where the build's layout differs (a record grown,
 * a scope that gained records), dropping what a repack's generation left
 * behind. A bulk write invalidates the header first and writes it last.
 *
 * Handles: an item (a sound, a kit, a pattern) names its record by a
 * handle, 1..count, kept inline in its own bytes; 0 is none. A scope keeps
 * as many records as the live items can name at once (real_of). Copies of an
 * item share the handle until one of them is written (ext_shared, from the
 * last scan of the live items), when the writer gets a record of its own
 * (ext_clone). A record no item names any more is not given again before
 * the next save while another is free: the working state slot may still
 * name it after a power cut (ext_alloc). */
#include "ext.h"

#define MAGIC 0x58543237u               /* "XT27" */
#define FOOT 0x5853u                    /* "XS" */
#define FORMAT 3                        /* 3: a map of the sectors written; 2: a record's bytes in 32 bits; 1: 16 (2 and 1 still read, every sector written) */
#define MAPAT 96                        /* the map's first byte in the header */

static const unsigned bits_of[XS_N] = {0, 0, 12, 9, 8, 0};   /* store.py's handle_bits; none for the fixed scopes */
/* store.py's records: as many as the live items name at once (extio.c's scan): the 2 kit sets' 3072
 * sounds, the pool's 128 and 12 in each of the copy and undo; 256 kits and 2; the working pattern, the
 * 128 and 2 */
static const unsigned real_of[XS_N] = {0, 0, 2 * 128 * 12 + 128 + 2 * 12, 2 * 128 + 2, 1 + 128 + 2, 0};
static const unsigned hbase[XS_N] = {0, 0, EXT_HSOUND, EXT_HKIT, EXT_HPATTERN, 0};
static const unsigned gen_of[XS_N] = {XG_PROJECT, XG_GLOBAL, XG_SOUND, XG_KIT, XG_PATTERN, XG_TRACK};

static void put16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void put32(unsigned char *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static unsigned get16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static unsigned get32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void zero(unsigned char *p, unsigned n) { while (n--) *p++ = 0; }
static void copy(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static int bit(const unsigned char *m, unsigned b) { return m[b >> 3] >> (b & 7) & 1; }
static void set(unsigned char *m, unsigned b) { m[b >> 3] |= 1 << (b & 7); }
static void clr(unsigned char *m, unsigned b) { m[b >> 3] &= ~(1 << (b & 7)); }

unsigned ext_crc32(const unsigned char *p, unsigned n)
{
    static const unsigned t[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    unsigned c = 0xffffffffu;
    while (n--) {
        c ^= *p++;
        c = c >> 4 ^ t[c & 15];
        c = c >> 4 ^ t[c & 15];
    }
    return ~c;
}

static unsigned payload(const struct ext_geo *g)
{
    return g->sectors ? (g->sectors - 1) * EXT_PAY : 0;
}

/* how a scope's records go to sectors: per a sector, or span sectors each */
static void shape(struct ext_geo *g, unsigned k)
{
    g->per[k] = g->rec[k] && g->rec[k] <= EXT_PAY ? EXT_PAY / g->rec[k] : 0;
    g->span[k] = g->rec[k] > EXT_PAY ? (g->rec[k] + EXT_PAY - 1) / EXT_PAY : 0;
}

static unsigned scope_bytes(const struct ext_geo *g, unsigned k)
{
    if (!g->rec[k] || !g->count[k])
        return 0;
    return EXT_PAY * (g->per[k] ? (g->count[k] + g->per[k] - 1) / g->per[k] : g->count[k] * g->span[k]);
}

/* record r (from 0) of scope k: its first payload byte */
static unsigned rec_at(const struct ext_geo *g, unsigned k, unsigned r)
{
    if (g->per[k])
        return g->at[k] + r / g->per[k] * EXT_PAY + r % g->per[k] * g->rec[k];
    return g->at[k] + r * g->span[k] * EXT_PAY;
}

/* the handles a scope gives: a pattern's name its tracks' records too */
static unsigned handles_of(const struct ext_geo *g, unsigned k)
{
    if (!bits_of[k] || !g->sectors)
        return 0;
    if (k == XS_PATTERN)
        return g->count[XS_PATTERN] || g->count[XS_TRACK] ? real_of[k] : 0;
    return g->count[k];
}

/* the handles scope k gives (0: none, or not a scope of handles) */
unsigned ext_handles(const struct ext *x, unsigned k)
{
    return k < XS_N ? handles_of(&x->g, k) : 0;
}

/* the linker's __xsz1, __xszg, __xszp, __xsz3, __xgen1 and __xgen2 -> the layout (store.ext_geometry's) */
void ext_geo_from(struct ext_geo *g, unsigned xsz1, unsigned xszg, unsigned xszp, unsigned xsz3, unsigned xgen1,
                  unsigned xgen2)
{
    unsigned k, p = 0;
    g->rec[XS_PROJECT] = xszp;
    g->rec[XS_GLOBAL] = xszg;
    g->rec[XS_SOUND] = xsz1 >> 16;
    g->rec[XS_KIT] = xsz1 & 0xffff;
    g->rec[XS_PATTERN] = xsz3 & 0xffff;
    g->rec[XS_TRACK] = xsz3 >> 16;
    g->count[XS_PROJECT] = 1;
    g->count[XS_GLOBAL] = 4;
    for (k = XS_SOUND; k <= XS_PATTERN; k++)
        g->count[k] = real_of[k];
    g->count[XS_TRACK] = g->count[XS_PATTERN] * EXT_TRACKS;
    for (k = 0; k < XS_N; k++) {
        if (!g->rec[k])
            g->count[k] = 0;
        shape(g, k);
        g->at[k] = p;
        p += scope_bytes(g, k);
    }
    for (k = 0; k < 4; k++)
        g->gen[XG_SOUND + k] = xgen1 >> (24 - 8 * k);
    g->gen[XG_PATTERN] = xgen2 >> 24;
    g->gen[XG_PROJECT] = xgen2 >> 16;
    g->sectors = xgen2 & 0xffff;
    if (g->sectors > EXT_MAXSEC || (g->sectors && p > (g->sectors - 1) * EXT_PAY) || (!g->sectors && p))
        g->sectors = 0;                 /* a layout the linker can't give: keep no extension */
}

void ext_setup(struct ext *x, unsigned char *ram, const struct ext_geo *g)
{
    copy((unsigned char *)&x->g, (const unsigned char *)g, sizeof *g);   /* no struct copy: no memcpy to link */
    x->pay = ram;
    x->cursor = 1;
    x->dropped = 0;
    x->reused = 0;
    x->named = 0;
    x->bad = 0;
    x->home = EXT_NOHOME;
    ext_clear(x);
}

unsigned char *ext_rec(struct ext *x, unsigned scope, unsigned h)
{
    if (scope >= XS_N || !h || h > x->g.count[scope] || !x->g.sectors)
        return 0;
    return x->pay + rec_at(&x->g, scope, h - 1);
}

/* track t (0..12) of the pattern whose handle is h */
unsigned char *ext_track(struct ext *x, unsigned h, unsigned t)
{
    if (!h || t >= EXT_TRACKS)
        return 0;
    return ext_rec(x, XS_TRACK, (h - 1) * EXT_TRACKS + t + 1);
}

/* bytes of the payload changed: their sectors go to the working mirror */
void ext_touch(struct ext *x, const unsigned char *at, unsigned len)
{
    unsigned o = at - x->pay, s, e;
    if (!len || !x->g.sectors)
        return;
    for (s = o / EXT_PAY, e = (o + len - 1) / EXT_PAY; s <= e; s++)
        set(x->dirty, s + 1);
}

/* a field of a record: w bits from bit o, the first bit the top bit of the
 * record's first byte (as core_store_get reads the items' own bytes) */
unsigned ext_get(const unsigned char *rec, unsigned o, unsigned w)
{
    unsigned n = ((o & 7) + w + 7) >> 3, v = 0, i;
    if (n <= 4) {
        for (i = 0; i < n; i++)
            v = v << 8 | rec[(o >> 3) + i];
        v >>= 8 * n - (o & 7) - w;
        return w < 32 ? v & ((1u << w) - 1) : v;
    }
    for (i = 0; i < w; i++, o++)
        v = v << 1 | (rec[o >> 3] >> (7 - (o & 7)) & 1);
    return v;
}

void ext_put(unsigned char *rec, unsigned o, unsigned w, unsigned v)
{
    unsigned i;
    for (i = 0; i < w; i++, o++) {
        unsigned b = 0x80 >> (o & 7);
        if (v >> (w - 1 - i) & 1)
            rec[o >> 3] |= b;
        else
            rec[o >> 3] &= ~b;
    }
}

/* every record at defaults, nothing to write (CREATE NEW, a failed load) */
void ext_clear(struct ext *x)
{
    zero(x->pay, x->g.sectors ? payload(&x->g) : 0);
    zero(x->dirty, sizeof x->dirty);
    zero(x->used, sizeof x->used);
    zero(x->shared, sizeof x->shared);
    zero(x->held, sizeof x->held);
    zero(x->wmap, sizeof x->wmap);
    x->scanning = 0;
    x->pending = 0;
    x->wvalid = 0;
    x->wstale = 0;
}

/* A scan of the live items: begin, mark each item's handle, end; then the
 * marks say which records are named (used) and which twice (shared). The
 * marks go to maps of their own until the end, which swaps them in (the
 * caller keeps the audio interrupt out of the end), so a write meanwhile
 * still sees the last scan's; a record given meanwhile counts as named. */
void ext_scan_begin(struct ext *x)
{
    zero(x->sused, sizeof x->sused);
    zero(x->sshared, sizeof x->sshared);
    x->sjunk = 0;
    x->scanning = 1;
}

void ext_scan_end(struct ext *x)
{
    if (!x->scanning)
        return;
    copy(x->used, x->sused, sizeof x->used);
    copy(x->shared, x->sshared, sizeof x->shared);
    x->junk = x->sjunk;
    x->scanning = 0;
}

void ext_scan_mark(struct ext *x, unsigned scope, unsigned h)
{
    unsigned b;
    if (scope >= XS_N || !h)
        return;
    if (h > handles_of(&x->g, scope)) {  /* junk: garbage, or a handle from another layout or project */
        x->sjunk++;
        return;
    }
    b = hbase[scope] + h;
    if (bit(x->sused, b))
        set(x->sshared, b);
    set(x->sused, b);
    set(x->held, b);
}

/* (from x->named) a record a copy outside the scan names: not given again before a save */
void ext_keep(struct ext *x, unsigned scope, unsigned h)
{
    if (scope < XS_N && h && h <= handles_of(&x->g, scope))
        set(x->keep, hbase[scope] + h);
}

/* handle h of scope was just copied (stock's memcpy of an item): named
 * twice until a scan says otherwise, so the next write to either copy
 * makes a record of its own; a scan under way counts it too */
void ext_mark_shared(struct ext *x, unsigned scope, unsigned h)
{
    unsigned b;
    if (scope >= XS_N || !h || h > handles_of(&x->g, scope))
        return;
    b = hbase[scope] + h;
    set(x->shared, b);
    if (x->scanning)
        set(x->sshared, b);
}

int ext_shared(const struct ext *x, unsigned scope, unsigned h)
{
    if (scope >= XS_N || !h || h > handles_of(&x->g, scope))
        return 0;
    return bit(x->shared, hbase[scope] + h);
}

/* what handle h of scope k names: its record, and a pattern's 13 tracks';
 * op 0 zeroes them (1 if any was not blank), 1 copies them from handle f */
static int item(struct ext *x, unsigned k, unsigned h, int op, unsigned f)
{
    unsigned t, n, any = 0, i;
    unsigned char *d, *s;
    for (t = 0; t <= (k == XS_PATTERN ? EXT_TRACKS : 0); t++) {
        unsigned sc = t ? XS_TRACK : k;
        d = t ? ext_track(x, h, t - 1) : ext_rec(x, k, h);
        if (!d)
            continue;
        n = x->g.rec[sc];
        if (op) {
            s = t ? ext_track(x, f, t - 1) : ext_rec(x, k, f);
            if (s)
                copy(d, s, n);
        } else {
            for (i = 0; i < n; i++)
                any |= d[i];
            zero(d, n);
        }
        ext_touch(x, d, n);
    }
    return any != 0;
}

/* the first record of scope no item names and none is held for, or 0 */
static unsigned free_one(struct ext *x, unsigned scope, unsigned n)
{
    unsigned h, b;
    for (h = 1; h <= n; h++) {
        b = hbase[scope] + h;
        if (!bit(x->used, b) && !bit(x->held, b) && !(x->scanning && bit(x->sused, b)))
            return h;
    }
    return 0;
}

/* a record of its own for an item, at defaults; 0 when the scope has none
 * left (the write is dropped and counted) */
unsigned ext_alloc(struct ext *x, unsigned scope)
{
    unsigned h, b, n;
    if (scope >= XS_N || !(n = handles_of(&x->g, scope)))
        return 0;
    h = free_one(x, scope, n);
    if (!h) {
        /* none free (decided 2026-12-09): the records held since the last save
         * that no item named at the last scan, nor since, and no stored copy
         * names (x->named: the stored project a recall restores), are given
         * again (x->reused counts them). Only a project the working state slot
         * holds from before the edits (a power cut stock's own power-fail
         * write missed) can still name one, and reads its new values */
        zero(x->keep, sizeof x->keep);
        if (x->named)
            x->named(x);
        for (h = 1; h <= n; h++) {
            b = hbase[scope] + h;
            if (bit(x->held, b) && !bit(x->used, b) && !bit(x->keep, b) && !(x->scanning && bit(x->sused, b))) {
                clr(x->held, b);
                x->reused++;
            }
        }
        h = free_one(x, scope, n);
    }
    if (!h) {
        x->dropped++;
        return 0;
    }
    b = hbase[scope] + h;
    set(x->used, b);
    set(x->held, b);
    if (x->scanning)
        set(x->sused, b);
    item(x, scope, h, 0, 0);
    return h;
}

/* a copy of record h for the item about to write it (copy-on-write) */
unsigned ext_clone(struct ext *x, unsigned scope, unsigned h)
{
    unsigned n = ext_alloc(x, scope);
    if (n && h && h <= handles_of(&x->g, scope))
        item(x, scope, n, 1, h);
    return n;
}

static int blank_item(struct ext *x, unsigned k, unsigned h)
{
    unsigned t, i;
    const unsigned char *d;
    for (t = 0; t <= (k == XS_PATTERN ? EXT_TRACKS : 0); t++) {
        d = t ? ext_track(x, h, t - 1) : ext_rec(x, k, h);
        for (i = 0; d && i < x->g.rec[t ? XS_TRACK : k]; i++)
            if (d[i])
                return 0;
    }
    return 1;
}

/* release what no item names: at a save (keep) the released records are
 * free for the next build of values; after a load they stay held until the
 * next save, as the card may still hold their bytes */
static void release(struct ext *x, int keep)
{
    unsigned k, h, b, n;
    for (k = XS_SOUND; k <= XS_PATTERN; k++)
        for (h = 1, n = handles_of(&x->g, k); h <= n; h++) {
            b = hbase[k] + h;
            if (bit(x->used, b)) {
                set(x->held, b);
                continue;
            }
            if (!blank_item(x, k, h)) {
                item(x, k, h, 0, 0);
                if (keep)
                    set(x->held, b);
                else
                    clr(x->held, b);
            } else if (!keep)
                clr(x->held, b);
        }
}

/* after a load and a scan of the loaded items */
void ext_settle(struct ext *x)
{
    release(x, 1);
}

/* at a save, after a scan: records no item names are zeroed (the save
 * writes them so) and free again */
void ext_cleanup(struct ext *x)
{
    release(x, 0);
}

/* the header: the stamp, the layout the records are in, and map, the
 * sectors written (the others are all zero: every record in them at defaults) */
static void header(const struct ext *x, unsigned char *p, unsigned id, unsigned count, const unsigned char *map)
{
    unsigned k;
    zero(p, EXT_SECTOR);
    put32(p, MAGIC);
    put16(p + 4, FORMAT);
    put16(p + 6, x->g.sectors);
    put32(p + 8, id);
    put32(p + 12, count);
    for (k = 0; k < XG_N; k++)
        p[16 + k] = x->g.gen[k];
    put16(p + 22, x->home);
    for (k = 0; k < XS_N; k++) {
        put32(p + 24 + 12 * k, x->g.rec[k]);
        put16(p + 28 + 12 * k, x->g.count[k]);
        put32(p + 32 + 12 * k, x->g.at[k]);
    }
    copy(p + MAPAT, map, EXT_MAPN / 8);
    put32(p + 508, ext_crc32(p, 508));
}

/* whether sector s of a copy whose header is p holds data (format 3's map;
 * every sector of formats 1 and 2, and past the map) */
static int mapped(const unsigned char *map, unsigned s)
{
    return s >= EXT_MAPN || bit(map, s);
}

/* whether payload sector s holds anything but zeros */
static int holds(const struct ext *x, unsigned s)
{
    unsigned lo = (s - 1) * EXT_PAY, p = payload(&x->g), n, i;
    if (lo >= p)
        return 0;
    n = p - lo < EXT_PAY ? p - lo : EXT_PAY;
    for (i = 0; i < n; i++)
        if (x->pay[lo + i])
            return 1;
    return 0;
}

/* a read header's map into x->lmap (all set for formats 1 and 2) */
static void map_read(struct ext *x, const unsigned char *p)
{
    unsigned k;
    if (get16(p + 4) >= 3)
        copy(x->lmap, p + MAPAT, sizeof x->lmap);
    else
        for (k = 0; k < sizeof x->lmap; k++)
            x->lmap[k] = 0xff;
}

static int header_read(const unsigned char *p, struct ext_geo *g, unsigned id, unsigned count)
{
    unsigned k, end = 0, f = get16(p + 4);
    if (get32(p) != MAGIC || f < 1 || f > FORMAT || get32(p + 508) != ext_crc32(p, 508) ||
        get32(p + 8) != id || get32(p + 12) != count)
        return 0;
    g->sectors = get16(p + 6);
    for (k = 0; k < XG_N; k++)
        g->gen[k] = p[16 + k];
    for (k = 0; k < XS_N; k++) {
        if (f == 1) {
            g->rec[k] = get16(p + 24 + 8 * k);
            g->count[k] = get16(p + 26 + 8 * k);
            g->at[k] = get32(p + 28 + 8 * k);
        } else {
            g->rec[k] = get32(p + 24 + 12 * k);
            g->count[k] = get16(p + 28 + 12 * k);
            g->at[k] = get32(p + 32 + 12 * k);
        }
        shape(g, k);
        if (g->count[k] > EXT_MAXREC || g->at[k] < end || g->at[k] % EXT_PAY ||
            g->rec[k] > EXT_MAXSEC * EXT_PAY)
            return 0;
        end = g->at[k] + scope_bytes(g, k);
    }
    if (g->sectors < 1 || g->sectors > EXT_MAXSEC || end > (g->sectors - 1) * EXT_PAY)
        return 0;
    return 1;
}

static int same(const struct ext_geo *a, const struct ext_geo *b)
{
    unsigned k;
    for (k = 0; k < XS_N; k++)
        if (a->rec[k] != b->rec[k] || a->count[k] != b->count[k] || a->at[k] != b->at[k])
            return 0;
    for (k = 0; k < XG_N; k++)
        if (a->gen[k] != b->gen[k])
            return 0;
    return a->sectors == b->sectors;
}


/* one sector of a record layout the build's differs from: each record's
 * bytes to its place in the build's, where its scope's generation is the
 * same and the build's record still has room for them */
static void remap(struct ext *x, const struct ext_geo *o, unsigned lo, const unsigned char *src)
{
    const struct ext_geo *g = &x->g;
    unsigned k, rel, r, b, n, i;
    for (k = 0; k < XS_N; k++)
        if (o->rec[k] && lo >= o->at[k] && lo < o->at[k] + scope_bytes(o, k))
            break;
    if (k == XS_N || o->gen[gen_of[k]] != g->gen[gen_of[k]] || !g->rec[k])
        return;
    rel = lo - o->at[k];
    for (i = 0; i < EXT_PAY; i += n) {
        if (o->per[k]) {
            r = rel / EXT_PAY * o->per[k] + i / o->rec[k];
            b = i % o->rec[k];
            if (i / o->rec[k] >= o->per[k])
                return;
        } else {
            r = rel / (o->span[k] * EXT_PAY);
            b = rel % (o->span[k] * EXT_PAY) + i;
        }
        n = o->per[k] ? o->rec[k] - b : EXT_PAY - i;
        if (r >= o->count[k] || r >= g->count[k] || b >= o->rec[k])
            return;
        if (b + n > o->rec[k])
            n = o->rec[k] - b;
        if (b < g->rec[k])
            copy(x->pay + rec_at(g, k, r) + b, src + i, b + n > g->rec[k] ? g->rec[k] - b : n);
        if (!o->per[k])
            return;
    }
}

static int footer_ok(const unsigned char *p, unsigned s)
{
    return get16(p + 504) == FOOT && get16(p + 506) == (s & 0xffff) && get32(p + 508) == ext_crc32(p, 508);
}

/* Read the extension at sector base into RAM if its header carries the
 * project's stamp (id, count); otherwise every record is at defaults. A bad
 * sector leaves its records at defaults and counts in x->bad. Nothing is
 * dirty after it: the caller writes the RAM where it belongs. */
int ext_load(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    struct ext_geo o;
    unsigned s, lo, n, p = payload(&x->g), eq;
    ext_clear(x);
    x->bad = 0;
    x->cursor = 1;
    x->home = EXT_NOHOME;
    if (!x->g.sectors || !id)
        return EXT_DEFAULTS;
    if (io->read(io->ctx, base, x->stage))
        return EXT_FAILED;
    if (!header_read(x->stage, &o, id, count))
        return EXT_DEFAULTS;
    x->home = get16(x->stage + 22);
    map_read(x, x->stage);
    eq = same(&o, &x->g);
    for (s = 1; s < o.sectors; s++) {
        if (!mapped(x->lmap, s))         /* all zero: the records' defaults, already there */
            continue;
        if (io->read(io->ctx, base + s, x->stage) || !footer_ok(x->stage, s)) {
            x->bad++;
            continue;
        }
        lo = (s - 1) * EXT_PAY;
        if (eq) {
            n = p - lo < EXT_PAY ? p - lo : EXT_PAY;
            copy(x->pay + lo, x->stage, n);
        } else
            remap(x, &o, lo, x->stage);
    }
    return EXT_LOADED;
}

/* One payload sector, copied out with the interrupt kept out, then written.
 * With clean the sector's dirty bit is cleared before the copy, so a write
 * during the card's write marks it again; a failed write marks it again. */
/* ext_restage's header, once its sectors are out */
static int pend_header(struct ext *x, const struct ext_io *io, unsigned base)
{
    if (ext_write_header(x, io, base, x->pend_id, x->pend_count))
        return -1;
    x->pending = 0;
    return 1;
}

static int put_sector(struct ext *x, const struct ext_io *io, unsigned base, unsigned s, int clean)
{
    unsigned lo = (s - 1) * EXT_PAY, p = payload(&x->g), n = lo < p ? (p - lo < EXT_PAY ? p - lo : EXT_PAY) : 0, was;
    was = io->mask(io->ctx);
    if (clean) {
        clr(x->dirty, s);
        if (s < EXT_MAPN && !bit(x->wmap, s))
            set(x->wmap, s), x->wstale = 1;
    }
    copy(x->stage, x->pay + lo, n);
    io->unmask(io->ctx, was);
    zero(x->stage + n, EXT_PAY - n);
    put16(x->stage + 504, FOOT);
    put16(x->stage + 506, s);
    put32(x->stage + 508, ext_crc32(x->stage, 508));
    if (io->write(io->ctx, base + s, x->stage)) {
        if (clean) {
            was = io->mask(io->ctx);
            set(x->dirty, s);
            io->unmask(io->ctx, was);
        }
        return -1;
    }
    return 0;
}

/* the working copy's header at base, with the sectors written to it */
int ext_write_header(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned was;
    if (!x->g.sectors)
        return 0;
    was = io->mask(io->ctx);
    header(x, x->stage, id, count, x->wmap);
    io->unmask(io->ctx, was);
    if (io->write(io->ctx, base, x->stage)) {
        x->wvalid = 0;
        return -1;
    }
    x->wid = id;
    x->wcount = count;
    x->wvalid = 1;
    x->wstale = 0;
    return 0;
}

/* The whole extension to the working copy at base, a sector a UI tick
 * (ext_tick): only the sectors holding data, each marked dirty, its header
 * invalidated now and written under (id, count) by the tick that finds none
 * dirty left; with none to write, the header at once. A load ends with it,
 * so its cost follows the records the project holds, not the layout (each
 * sector is a blocking write of tens of ms). */
int ext_restage(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned s, was, any = 0;
    if (!x->g.sectors)
        return 0;
    was = io->mask(io->ctx);
    zero(x->wmap, sizeof x->wmap);
    for (s = 1; s < x->g.sectors; s++)
        if (s >= EXT_MAPN || holds(x, s))
            set(x->dirty, s), any = 1;
    io->unmask(io->ctx, was);
    if (!any) {
        x->pending = 0;
        return ext_write_header(x, io, base, id, count);
    }
    x->wvalid = 0;
    zero(x->stage, EXT_SECTOR);
    if (io->write(io->ctx, base, x->stage))
        return -1;
    was = io->mask(io->ctx);
    x->pend_id = id;
    x->pend_count = count;
    x->pending = 1;
    x->cursor = 1;
    io->unmask(io->ctx, was);
    return 0;
}

/* The whole extension to sector base under the stamp (id, count): the
 * header invalidated first and written last, so a cut in between leaves
 * no extension there rather than half of one. The working mirror's dirty
 * sectors stay dirty. */
int ext_write_all(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned s, was;
    if (!x->g.sectors)
        return 0;
    zero(x->stage, EXT_SECTOR);
    if (io->write(io->ctx, base, x->stage))
        return -1;
    zero(x->lmap, sizeof x->lmap);
    for (s = 1; s < x->g.sectors; s++) {
        was = io->mask(io->ctx);
        if (s < EXT_MAPN && !holds(x, s)) {   /* all zero: left out, the map says so */
            io->unmask(io->ctx, was);
            continue;
        }
        io->unmask(io->ctx, was);
        if (put_sector(x, io, base, s, 0))
            return -1;
        if (s < EXT_MAPN)
            set(x->lmap, s);
    }
    header(x, x->stage, id, count, x->lmap);
    return io->write(io->ctx, base, x->stage) ? -1 : 0;
}

/* The extension at sector from to sector to, sector for sector, when its
 * header carries the stamp (id, count): to's header invalidated first and
 * written last. Otherwise to's header is invalidated, so to has none (a
 * project paste whose source's extension is not the copied project's). */
int ext_copy(struct ext *x, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count)
{
    struct ext_geo o;
    unsigned s;
    if (io->read(io->ctx, from, x->stage))
        return -1;
    s = id && header_read(x->stage, &o, id, count);
    if (s)
        map_read(x, x->stage);           /* only the sectors it wrote are copied */
    zero(x->stage, EXT_SECTOR);
    if (io->write(io->ctx, to, x->stage))
        return -1;
    if (!s)
        return 0;
    for (s = 1; s < o.sectors; s++)
        if (mapped(x->lmap, s) && (io->read(io->ctx, from + s, x->stage) || io->write(io->ctx, to + s, x->stage)))
            return -1;
    if (io->read(io->ctx, from, x->stage))
        return -1;
    return io->write(io->ctx, to, x->stage) ? -1 : 0;
}

/* every dirty sector to the working mirror at base, now (a save, a load) */
int ext_flush(struct ext *x, const struct ext_io *io, unsigned base)
{
    unsigned s;
    for (s = 1; s < x->g.sectors; s++)
        if (bit(x->dirty, s) && put_sector(x, io, base, s, 1))
            return -1;
    return 0;
}

/* one dirty sector to the working mirror at base (a UI tick): 1 written,
 * 0 none dirty, -1 the write failed (the sector stays dirty) */
int ext_tick(struct ext *x, const struct ext_io *io, unsigned base)
{
    unsigned i, s;
    if (x->g.sectors < 2)
        return x->pending ? pend_header(x, io, base) : 0;
    if (x->wstale && x->wvalid && !x->pending)   /* the last tick's sector was new to the map */
        return ext_write_header(x, io, base, x->wid, x->wcount) ? -1 : 1;
    if (x->cursor < 1 || x->cursor >= x->g.sectors)
        x->cursor = 1;
    for (i = 0, s = x->cursor; i < x->g.sectors - 1; i++, s = s + 1 < x->g.sectors ? s + 1 : 1) {
        if (!bit(x->dirty, s))
            continue;
        x->cursor = s + 1 < x->g.sectors ? s + 1 : 1;
        return put_sector(x, io, base, s, 1) ? -1 : 1;
    }
    if (x->pending)                     /* ext_restage's sectors are all out: its header */
        return pend_header(x, io, base);
    return 0;
}
