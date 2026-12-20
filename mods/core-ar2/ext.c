/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.28: the project's extension, the records the linked mods'
 * extension fields live in (docs/ADAPTING.md, "Extension storage"). No firmware
 * address here: extio.c gives it the RAM, the block device and the items'
 * handles, and tests/core_ar2_ext_host.c runs it on a computer against a
 * fake card that tears writes and loses power between any two.
 *
 On the card the payload is EXT_PAY bytes a sector: the project's record,
 * the 4 global slots', the sounds', the kits', the patterns' and their
 * tracks' (13 a pattern, under its handle), each scope from a sector of its
 * own, as store.ext_geometry lays them out. A record no larger than a
 * sector's payload never crosses one (as many as fit go to each sector,
 * from its first byte), a larger one starts a sector, and the linker keeps
 * every field inside a sector, so no torn write leaves half a value. In RAM
 * the records run back to back, each scope's after the last's, with none of
 * the card's filler (g.ram): a sector's records are one run of RAM there
 * too, so a sector goes out or comes in as one copy (sec_ram), and a write
 * marks the sectors its bytes are in (ext_touch, ram_sec). Each sector
 * on the card ends in a footer (a magic, its number, a CRC-32 of the rest),
 * so one torn write costs the records in one sector. A header names the
 * project (its ID and save counter, which the project's own stamp repeats),
 * the slot the records were last saved to (home; a project paste copies it,
 * so a pasted slot's says the source's) and the layout the records were
 * written in; a load reads them back only under the same stamp, and moves
 * them where the build's layout differs (a record grown, a scope that gained
 * records), dropping what a repack's generation left behind.
 *
 * A slot's copy (format 4): two header copies (sectors 0 and 1), 17 map
 * sectors with two homes each, and the pool. The map gives each payload
 * sector the pool sector holding it (0: all zeros). A save to the home slot
 * (ext_save) writes the sectors changed since its last copy into pool
 * sectors that copy does not use, the map sectors naming them into their
 * other homes, then the header copy the old one is not in: the old copy
 * stays whole until stock writes the new stamp with the project, and a load
 * takes the header copy carrying the project's stamp. Any other save
 * (ext_write_all) invalidates both header copies first and writes copy 0
 * last. The working copy beside the state slot (format 5) is a header with
 * a map of the sectors it holds, then the sectors in place; what its map
 * leaves out is its home slot's copy under the same stamp (format 3, an
 * older one: zeros).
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
#define FOOT 0x5853u                    /* "XS": a payload sector's footer */
#define FOOTM 0x584du                   /* "XM": a slot's map sector's */
/* formats: 5 a working copy over its home slot's copy; 4 a slot's copy (two
 * header copies, a map, a pool); 3 a working or slot copy with a map of the
 * sectors written; 2 a record's bytes in 32 bits; 1 in 16 (1 to 3 still
 * read, every sector of 1 and 2) */
#define F_OLDWORK 3
#define F_SLOT 4
#define F_WORK 5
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
/* zero, copy and the all-zero test a long at a time (the ColdFire V4e takes
 * misaligned long accesses), then the tail by byte: a full extension's save
 * runs them over every sector of the 2 MiB */
typedef unsigned __attribute__((may_alias)) ulong_a;
static void zero(unsigned char *p, unsigned n)
{
    for (; n >= 4; n -= 4, p += 4)
        *(ulong_a *)p = 0;
    while (n--)
        *p++ = 0;
}
static void copy(unsigned char *d, const unsigned char *s, unsigned n)
{
    for (; n >= 4; n -= 4, d += 4, s += 4)
        *(ulong_a *)d = *(const ulong_a *)s;
    while (n--)
        *d++ = *s++;
}
static int any(const unsigned char *p, unsigned n)
{
    for (; n >= 4; n -= 4, p += 4)
        if (*(const ulong_a *)p)
            return 1;
    while (n--)
        if (*p++)
            return 1;
    return 0;
}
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

/* record r (from 0) of scope k: its first byte in RAM */
static unsigned rec_at(const struct ext_geo *g, unsigned k, unsigned r)
{
    return g->ram[k] + r * g->rec[k];
}

/* where each scope's records go in RAM: back to back, in scope order */
static void place(struct ext_geo *g)
{
    unsigned k, p = 0;
    for (k = 0; k < XS_N; k++) {
        g->ram[k] = p;
        p += g->rec[k] * g->count[k];
    }
    g->bytes = p;
}

/* the RAM ext_setup takes: the records, then smap (2 bytes a sector), each
 * from a 16-byte boundary; the clip and the runs' staging follow it
 * (store.ext_geometry's 'ram') */
unsigned ext_ram_bytes(const struct ext_geo *g)
{
    return g->sectors ? ((g->bytes + 15) & ~15u) + ((2 * g->sectors + 15) & ~15u) : 0;
}

/* payload sector s's records in RAM: their first byte (*lo) and their bytes
 * (0: none). On the card they are the sector's first bytes, in the same
 * order, and the rest of its payload is zeros */
static unsigned sec_ram(const struct ext_geo *g, unsigned s, unsigned *lo)
{
    unsigned k, i = (s - 1) * EXT_PAY, r, n;
    if (!s)
        return 0;
    for (k = 0; k < XS_N; k++)
        if (g->count[k] && i >= g->at[k] && i < g->at[k] + scope_bytes(g, k))
            break;
    if (k == XS_N)
        return 0;
    i = (i - g->at[k]) / EXT_PAY;       /* the scope's sector */
    if (g->per[k]) {
        r = i * g->per[k];
        n = g->count[k] - r < g->per[k] ? g->count[k] - r : g->per[k];
        *lo = g->ram[k] + r * g->rec[k];
        return n * g->rec[k];
    }
    r = i / g->span[k];
    i = i % g->span[k] * EXT_PAY;       /* the record's bytes before this sector */
    *lo = g->ram[k] + r * g->rec[k] + i;
    n = g->rec[k] - i;
    return n < EXT_PAY ? n : EXT_PAY;
}

/* the payload sector RAM byte o (< g->bytes) goes to on the card */
static unsigned ram_sec(const struct ext_geo *g, unsigned o)
{
    unsigned k = XS_N, r;
    while (k-- > 1 && (!g->count[k] || !g->rec[k] || o < g->ram[k]))
        ;
    o -= g->ram[k];
    r = o / g->rec[k];
    if (g->per[k])
        return 1 + g->at[k] / EXT_PAY + r / g->per[k];
    return 1 + g->at[k] / EXT_PAY + r * g->span[k] + (o - r * g->rec[k]) / EXT_PAY;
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
    place(g);
}

/* (0.37) every sound, kit and pattern a handle, with or without a field in
 * its scope (core_ext_handle, ev_ext): a scope with no record keeps its
 * count at 0-byte records, which take no RAM and no sector, and a layout
 * with no record at all is its header sector alone (ext_ram_bytes: 16 bytes
 * for smap) */
void ext_geo_handles(struct ext_geo *g)
{
    unsigned k;
    if (!g->sectors) {
        for (k = 0; k < XS_N; k++)
            if (g->rec[k])
                return;                 /* a layout the linker can't give stays none */
        g->sectors = 1;
    }
    for (k = XS_SOUND; k <= XS_PATTERN; k++)
        if (!g->rec[k])
            g->count[k] = real_of[k];
    place(g);
}

void ext_setup(struct ext *x, unsigned char *ram, const struct ext_geo *g)
{
    copy((unsigned char *)&x->g, (const unsigned char *)g, sizeof *g);   /* no struct copy: no memcpy to link */
    x->pay = ram;
    x->smap = ram + ((g->bytes + 15) & ~15u);   /* after the records (ext_ram_bytes) */
    x->cursor = 1;
    x->dropped = 0;
    x->reused = 0;
    x->named = 0;
    x->freed = 0;
    x->bad = 0;
    x->home = EXT_NOHOME;
    ext_clear(x);
}

unsigned char *ext_rec(struct ext *x, unsigned scope, unsigned h)
{
    if (scope >= XS_N || !h || h > x->g.count[scope] || !x->g.sectors || !x->g.rec[scope])
        return 0;                       /* (0.37) a 0-byte record (ext_geo_handles) has no bytes to give */
    return x->pay + rec_at(&x->g, scope, h - 1);
}

/* track t (0..12) of the pattern whose handle is h */
unsigned char *ext_track(struct ext *x, unsigned h, unsigned t)
{
    if (!h || t >= EXT_TRACKS)
        return 0;
    return ext_rec(x, XS_TRACK, (h - 1) * EXT_TRACKS + t + 1);
}

/* bytes of the records changed: their sectors go to the working mirror (the
 * RAM keeps the card's order, so the sectors from the first byte's to the
 * last's) */
void ext_touch(struct ext *x, const unsigned char *at, unsigned len)
{
    unsigned o = at - x->pay, s, e;
    if (!len || !x->g.sectors || o >= x->g.bytes)
        return;
    if (len > x->g.bytes - o)
        len = x->g.bytes - o;
    for (s = ram_sec(&x->g, o), e = ram_sec(&x->g, o + len - 1); s <= e; s++) {
        set(x->dirty, s);
        set(x->sdirty, s);
        x->dany = 1;
    }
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
    unsigned i;
    zero(x->pay, x->g.sectors ? x->g.bytes : 0);
    zero(x->dirty, sizeof x->dirty);
    zero(x->used, sizeof x->used);
    zero(x->shared, sizeof x->shared);
    zero(x->held, sizeof x->held);
    zero(x->wmap, sizeof x->wmap);
    for (i = 0; i < sizeof x->sdirty; i++)
        x->sdirty[i] = 0xff;
    x->mbase = 0;
    x->wover = 0;
    x->scanning = 0;
    x->scan_due = 1;
    x->pending = 0;
    x->wvalid = 0;
    x->wstale = 0;
    x->druns = 0;
}

/* A scan of the live items: begin, mark each item's handle, end; then the
 * marks say which records are named (used) and which twice (shared). The
 * marks go to maps of their own until the end, which swaps them in (the
 * caller keeps the audio interrupt out of the end), so a write meanwhile
 * still sees the last scan's; a record given meanwhile counts as named. */
void ext_scan_begin(struct ext *x)
{
    x->scan_due = 0;                    /* a change from here on asks for another */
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
    x->scan_due = 1;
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
                if (x->freed)
                    x->freed(x, scope, h);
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
    x->scan_due = 1;                    /* (0.38) a new name: the tick scans again */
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
                if (x->freed)
                    x->freed(x, k, h);
            } else if (!keep && bit(x->held, b)) {
                clr(x->held, b);
                if (x->freed)
                    x->freed(x, k, h);
            }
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

/* a header sector: the stamp, the layout the records are in, the home slot;
 * a working copy's (formats 3 and 5) adds map, the sectors written (the
 * others all zero under format 3, the home slot's under format 5); a slot's
 * header copy (format 4) adds its sequence and which home each map sector
 * is in, and its map sectors say where each payload sector is */
static void header(const struct ext *x, unsigned char *p, unsigned f, unsigned id, unsigned count,
                   const unsigned char *map, unsigned seq, unsigned homes)
{
    unsigned k;
    zero(p, EXT_SECTOR);
    put32(p, MAGIC);
    put16(p + 4, f);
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
    if (f == F_SLOT) {
        put32(p + 96, seq);
        put32(p + 100, homes);
    } else
        copy(p + MAPAT, map, EXT_MAPN / 8);
    put32(p + 508, ext_crc32(p, 508));
}

/* whether sector s of a working copy is in its map (format 3 and 5's; every
 * sector of formats 1 and 2, and past the map) */
static int mapped(const unsigned char *map, unsigned s)
{
    return s >= EXT_MAPN || bit(map, s);
}

/* whether payload sector s holds anything but zeros */
static int holds(const struct ext *x, unsigned s)
{
    unsigned lo = 0, n = sec_ram(&x->g, s, &lo);
    return any(x->pay + lo, n);
}

/* a read working header's map into x->lmap (all set for formats 1 and 2) */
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
    if (get32(p) != MAGIC || f < 1 || f > F_WORK || get32(p + 508) != ext_crc32(p, 508) ||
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
    if (g->sectors < 1 || g->sectors > EXT_MAXSEC || end > (g->sectors - 1) * EXT_PAY ||
        (f == F_SLOT && g->sectors > EXT_SLOTSEC))
        return 0;
    place(g);                           /* bounded by the card's: no record past its sectors */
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

static void footer_put(unsigned char *p, unsigned foot, unsigned s)
{
    put16(p + 504, foot);
    put16(p + 506, s);
    put32(p + 508, ext_crc32(p, 508));
}

/* payload sector s, read in a layout o, into the RAM */
static void take(struct ext *x, const struct ext_geo *o, int eq, unsigned s, const unsigned char *src)
{
    unsigned lo = 0, n;
    if (eq) {
        n = sec_ram(&x->g, s, &lo);
        copy(x->pay + lo, src, n);
    } else
        remap(x, o, (s - 1) * EXT_PAY, src);
}

static void setall(unsigned char *m, unsigned n)
{
    while (n--)
        *m++ = 0xff;
}

/* ---- reads in runs: the sectors a load or a copy asks for, in rising
 * order, gathered into runs of up to EXT_RUN sectors (EXT_RGAP unasked ones
 * between two asked are read too, being cheaper than another command), each
 * run in one read_n into x->run. Where the device has no read_n, or a run's
 * read fails, each asked sector is read alone into x->stage, so a bad
 * sector still costs only itself. ---- */
static int put_n(const struct ext_io *io, unsigned at, unsigned n, const unsigned char *buf);

struct gather {
    struct ext *x;
    const struct ext_io *io;
    const struct ext_geo *o;            /* a load's: the layout read, and whether it is the build's */
    int eq;
    unsigned char *mark;                /* a load's: where a bad sector is marked, or 0 */
    int copy;                           /* a copy's: sector s goes to sector to + s - from */
    unsigned from, to;
    unsigned at, n, k;                  /* the run: its first sector, its length, the sectors asked */
    unsigned short off[EXT_RUN], tag[EXT_RUN];   /* each asked sector's place in the run, its payload sector */
};

/* a load's: payload sector s read (b) or not (0) */
static void got(struct gather *r, unsigned s, const unsigned char *b)
{
    struct ext *x = r->x;
    if (!b || !footer_ok(b, s)) {
        x->bad++;
        if (r->mark)
            set(r->mark, s);
        return;
    }
    take(x, r->o, r->eq, s, b);
}

/* the run: read, then each asked sector taken (a load) or written (a copy:
 * consecutive asked sectors in one call) */
static int gather_out(struct gather *r)
{
    struct ext *x = r->x;
    const struct ext_io *io = r->io;
    unsigned i, j, k = r->k;
    unsigned char *b = x->run;
    r->k = 0;
    if (!k)
        return 0;
    if (k > 1 && io->read_n && b && !x->run_n && !io->read_n(io->ctx, r->at, r->n, b)) {
        for (i = 0; i < k; i = j) {
            for (j = i + 1; j < k && r->off[j] == r->off[j - 1] + 1; j++)
                ;
            if (r->copy) {
                if (put_n(io, r->to + r->at + r->off[i] - r->from, j - i, b + EXT_SECTOR * r->off[i]))
                    return -1;
            } else
                while (i < j) {
                    got(r, r->tag[i], b + EXT_SECTOR * r->off[i]);
                    i++;
                }
        }
        return 0;
    }
    for (i = 0; i < k; i++) {
        unsigned s = r->at + r->off[i];
        int bad = io->read(io->ctx, s, x->stage);
        if (r->copy) {
            if (bad || io->write(io->ctx, r->to + s - r->from, x->stage))
                return -1;
        } else
            got(r, r->tag[i], bad ? 0 : x->stage);
    }
    return 0;
}

/* one gather at a time (the extension's users hold core's mutex), kept off
 * the stack of the task that loads */
static struct gather gat;
static unsigned short who[EXT_RUN];     /* slot_load's: the payload sector each pool sector of a window holds */

static struct gather *gather_init(struct ext *x, const struct ext_io *io)
{
    struct gather *r = &gat;
    r->x = x;
    r->io = io;
    r->o = &x->g;
    r->eq = 1;
    r->mark = 0;
    r->copy = 0;
    r->from = r->to = 0;
    r->k = 0;
    return r;
}

/* ask for sector s (a load: payload sector tag), after any asked before it */
static int gather_add(struct gather *r, unsigned s, unsigned tag)
{
    if (r->k && (s < r->at + r->n || s - (r->at + r->n) > EXT_RGAP || s - r->at >= EXT_RUN) && gather_out(r))
        return -1;
    if (!r->k)
        r->at = s, r->n = 0;
    r->off[r->k] = s - r->at;
    r->tag[r->k++] = tag;
    r->n = s - r->at + 1;
    return 0;
}

/* ---- a slot's copy (format 4): two header copies, the map, the pool ---- */

static unsigned nmaps(unsigned sectors)
{
    return (sectors + EXT_MAPE - 1) / EXT_MAPE;
}

/* map sector j's home b: the first homes 2..18, the second 19..35, so a whole
 * save writes the map in one call */
static unsigned map_home(unsigned j, unsigned b)
{
    return EXT_HDRS + b * EXT_MAPS + j;
}

/* the slot copy at base under the stamp (id, count): F_SLOT with the newest
 * header copy carrying it (its layout, position, sequence, map homes and
 * home slot), an older format's single header (format 1..3 at sector 0), 0
 * none, -1 the device failed */
struct pick {
    struct ext_geo o;
    unsigned f, pos, seq, homes, home;
};

static int slot_pick(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count,
                     struct pick *k)
{
    struct ext_geo t;
    unsigned i, f, best = 2, s;
    k->f = 0;
    if (!id)
        return 0;
    for (i = 0; i < EXT_HDRS; i++) {
        if (io->read(io->ctx, base + i, x->stage))
            return -1;
        if (!header_read(x->stage, &t, id, count))
            continue;
        f = get16(x->stage + 4);
        s = get32(x->stage + 96);
        if (f == F_SLOT && (best == 2 || (int)(s - k->seq) > 0)) {
            best = i;
            copy((unsigned char *)&k->o, (const unsigned char *)&t, sizeof t);
            k->f = F_SLOT;
            k->pos = i;
            k->seq = s;
            k->homes = get32(x->stage + 100);
            k->home = get16(x->stage + 22);
        } else if (!i && f <= 3) {
            copy((unsigned char *)&k->o, (const unsigned char *)&t, sizeof t);
            k->f = f;
            k->home = get16(x->stage + 22);
        }
    }
    if (best == 2 && k->f && io->read(io->ctx, base, x->stage))   /* an older format: its header in the stage */
        return -1;
    return k->f;
}

/* the records of the slot copy k at base into the RAM, through its map; in
 * the build's layout the map is kept as smap, and the copy as the one smap
 * is of when every map sector read back. A bad sector leaves its records at
 * defaults and counts in x->bad (a payload sector also stays in sdirty).
 * The pool is read in rising order, in runs, whatever order changed-only
 * saves left it in: in the build's layout from smap, EXT_RUN pool sectors at
 * a time (each window a pass over smap naming the payload sector each
 * holds); in another, as each map sector names them */
static void slot_load(struct ext *x, const struct ext_io *io, unsigned base, const struct pick *k, unsigned id,
                      unsigned count)
{
    struct gather *r = gather_init(x, io);
    unsigned j, i, s, e, n, w, ok = 1, eq = same(&k->o, &x->g);
    r->o = &k->o;
    r->eq = eq;
    r->mark = eq ? x->sdirty : 0;
    if (eq)
        zero(x->sdirty, sizeof x->sdirty);
    for (j = 0; j < nmaps(k->o.sectors); j++) {
        n = 2 * k->o.sectors - EXT_PAY * j;
        if (n > EXT_PAY)
            n = EXT_PAY;
        if (io->read(io->ctx, base + map_home(j, k->homes >> j & 1), x->stage2) ||
            get16(x->stage2 + 504) != FOOTM || get16(x->stage2 + 506) != j ||
            get32(x->stage2 + 508) != ext_crc32(x->stage2, 508)) {
            x->bad++;
            ok = 0;
            if (eq)
                zero(x->smap + EXT_PAY * j, n);   /* its sectors stay at defaults */
            continue;
        }
        if (eq)
            copy(x->smap + EXT_PAY * j, x->stage2, n);
        for (i = 0; i < EXT_MAPE; i++) {
            s = j * EXT_MAPE + i;
            if (s >= k->o.sectors)
                break;
            if (!s || !(e = get16(x->stage2 + 2 * i)))
                continue;
            if (e < EXT_POOL || e >= EXT_MAXSEC) {
                x->bad++;
                if (eq)
                    set(x->sdirty, s);
                continue;
            }
            if (!eq)
                gather_add(r, base + e, s);     /* a load's never fails: a bad read is counted */
        }
    }
    if (eq)
        for (w = EXT_POOL; w < EXT_MAXSEC; w += EXT_RUN) {
            for (i = 0; i < EXT_RUN; i++)
                who[i] = 0;
            for (s = 1; s < k->o.sectors; s++)
                if ((e = get16(x->smap + 2 * s)) >= w && e < w + EXT_RUN && e < EXT_MAXSEC)
                    who[e - w] = s;
            for (i = 0; i < EXT_RUN; i++)
                if (who[i])
                    gather_add(r, base + w + i, who[i]);
        }
    gather_out(r);
    if (eq && ok) {
        x->mbase = base;
        x->mid = id;
        x->mcount = count;
        x->mpos = k->pos;
        x->mseq = k->seq;
        x->mhome = k->homes;
    } else
        setall(x->sdirty, sizeof x->sdirty);
}

/* Read the extension at sector base into RAM if a header there carries the
 * project's stamp (id, count); otherwise every record is at defaults. base
 * is a slot's copy (format 4, or an older one) or a working copy (formats 3
 * and 5; under 5 what its map leaves out comes from its home slot's copy
 * under the same stamp, if there is one, else stays at defaults). A bad
 * sector leaves its records at defaults and counts in x->bad. Nothing is
 * dirty after it: the caller writes the RAM where it belongs. sdirty says
 * which sectors may differ from the home slot's copy (all, when none was
 * read). */
int ext_load(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    struct pick k, h;
    struct gather *g;
    unsigned s, sb;
    int r, eq;
    ext_clear(x);
    x->bad = 0;
    x->cursor = 1;
    x->home = EXT_NOHOME;
    if (!x->g.sectors || !id)
        return EXT_DEFAULTS;
    r = slot_pick(x, io, base, id, count, &k);
    if (r < 0)
        return EXT_FAILED;
    if (!r) {
        /* a working copy's header (formats 3 and 5) at sector 0 */
        if (io->read(io->ctx, base, x->stage))
            return EXT_FAILED;
        if (!header_read(x->stage, &k.o, id, count) || get16(x->stage + 4) != F_WORK)
            return EXT_DEFAULTS;
        k.f = F_WORK;
        k.home = get16(x->stage + 22);
    }
    x->home = k.home;
    if (k.f == F_SLOT) {
        slot_load(x, io, base, &k, id, count);
        return EXT_LOADED;
    }
    map_read(x, x->stage);
    if (k.f == F_WORK && k.home != EXT_NOHOME && io->slot && (sb = io->slot(io->ctx, k.home)) != 0) {
        r = slot_pick(x, io, sb, id, count, &h);
        if (r < 0)
            return EXT_FAILED;
        if (r == F_SLOT)
            slot_load(x, io, sb, &h, id, count);
    }
    eq = same(&k.o, &x->g);
    g = gather_init(x, io);
    g->o = &k.o;
    g->eq = eq;
    for (s = 1; s < k.o.sectors; s++) {
        if (!mapped(x->lmap, s))         /* format 3: zeros, the records' defaults; format 5: the slot's */
            continue;
        if (x->mbase)
            set(x->sdirty, s);
        gather_add(g, base + s, s);
    }
    gather_out(g);
    if (!x->mbase || !eq) {
        x->mbase = 0;
        setall(x->sdirty, sizeof x->sdirty);
    }
    return EXT_LOADED;
}

/* ext_restage's header, once its sectors are out */
static int pend_header(struct ext *x, const struct ext_io *io, unsigned base)
{
    if (ext_write_header(x, io, base, x->pend_id, x->pend_count))
        return -1;
    x->pending = 0;
    return 1;
}

static int put_n(const struct ext_io *io, unsigned at, unsigned n, const unsigned char *buf);

/* the run's sectors in one call; a failed write marks each dirty again */
static int run_out(struct ext *x, const struct ext_io *io)
{
    unsigned i, was, n = x->run_n;
    int r;
    if (!n)
        return 0;
    x->run_n = 0;
    r = put_n(io, x->run_at, n, x->run);
    if (!r)
        return 0;
    was = io->mask(io->ctx);
    for (i = 0; i < n; i++)
        set(x->run_work ? x->dirty : x->sdirty, x->run_s[i]);
    x->dany = 1;
    io->unmask(io->ctx, was);
    return -1;
}

/* One payload sector s, copied out with the interrupt kept out, then written
 * to sector at with its footer: added to the run when there is one (the
 * run goes out first if at does not follow it, and when full; run_out
 * sends the rest), else at once. A working copy's (work): its dirty bit
 * cleared before the copy, so a write during the card's write marks it
 * again, and a failed write marks it again. A slot's: the same with sdirty. */
static int put_at(struct ext *x, const struct ext_io *io, unsigned at, unsigned s, int work)
{
    unsigned lo = 0, n = sec_ram(&x->g, s, &lo), was;
    unsigned char *m = work ? x->dirty : x->sdirty, *b = x->stage;
    if (x->run) {
        if (x->run_n && (at != x->run_at + x->run_n || x->run_n == EXT_RUN || x->run_work != (unsigned)work) &&
            run_out(x, io))
            return -1;
        if (!x->run_n)
            x->run_at = at, x->run_work = work;
        b = x->run + EXT_SECTOR * x->run_n;
    }
    was = io->mask(io->ctx);
    clr(m, s);
    if (work && s < EXT_MAPN && !bit(x->wmap, s))
        set(x->wmap, s), x->wstale = 1;
    copy(b, x->pay + lo, n);
    io->unmask(io->ctx, was);
    zero(b + n, EXT_PAY - n);
    footer_put(b, FOOT, s);
    if (x->run) {
        x->run_s[x->run_n++] = s;
        return 0;
    }
    if (io->write(io->ctx, at, b)) {
        was = io->mask(io->ctx);
        set(m, s);
        x->dany = 1;
        io->unmask(io->ctx, was);
        return -1;
    }
    return 0;
}

static int put_sector(struct ext *x, const struct ext_io *io, unsigned base, unsigned s)
{
    return put_at(x, io, base + s, s, 1);
}

/* the working copy's header at base, with the sectors written to it */
int ext_write_header(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned was;
    if (!x->g.sectors)
        return 0;
    was = io->mask(io->ctx);
    header(x, x->stage, x->wover ? F_WORK : F_OLDWORK, id, count, x->wmap, 0, 0);
    io->unmask(io->ctx, was);
    if (io->write(io->ctx, base, x->stage)) {
        x->wvalid = 0;
        return -1;
    }
    x->wid = id;
    x->wcount = count;
    x->wvalid = 1;
    x->wstale = 0;
    x->druns = 0;
    return 0;
}

/* whether the working copy can leave out what the home slot's copy holds:
 * the RAM was loaded from or saved as the home slot's copy under (id, count) */
static int over(struct ext *x, const struct ext_io *io, unsigned id, unsigned count)
{
    return x->home != EXT_NOHOME && x->mbase && io->slot && x->mbase == io->slot(io->ctx, x->home) &&
           x->mid == id && x->mcount == count;
}

/* The extension to the working copy at base, a sector a UI tick (ext_tick),
 * its header invalidated now and written under (id, count) by the tick that
 * finds none dirty left; with none to write, the header at once. Over the
 * home slot's copy (format 5) only the sectors that may differ from it (a
 * load from the slot: none; the boot: its working copy's); otherwise the
 * sectors holding data (format 3). A load and CREATE NEW end with it. */
int ext_restage(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned s, was, any = 0;
    if (!x->g.sectors)
        return 0;
    x->wover = over(x, io, id, count);
    zero(x->wmap, sizeof x->wmap);
    for (s = 1; s < x->g.sectors; s++) {      /* the interrupt kept out a sector at a time */
        was = io->mask(io->ctx);
        if (s >= EXT_MAPN || (x->wover ? bit(x->sdirty, s) : holds(x, s)))
            set(x->dirty, s), any = 1, x->dany = 1;
        io->unmask(io->ctx, was);
    }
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

/* map sector j of smap into b, with its footer */
static void map_sector(struct ext *x, unsigned char *b, unsigned j)
{
    unsigned n = 2 * x->g.sectors - EXT_PAY * j;
    if (n > EXT_PAY)
        n = EXT_PAY;
    zero(b, EXT_SECTOR);
    copy(b, x->smap + EXT_PAY * j, n);
    footer_put(b, FOOTM, j);
}

/* map sector j of smap to sector at */
static int put_map(struct ext *x, const struct ext_io *io, unsigned at, unsigned j)
{
    map_sector(x, x->stage2, j);
    return io->write(io->ctx, at, x->stage2);
}

/* n sectors from buf at sector at: one call where the device takes runs */
static int put_n(const struct ext_io *io, unsigned at, unsigned n, const unsigned char *buf)
{
    unsigned i;
    if (io->write_n)
        return io->write_n(io->ctx, at, n, buf);
    for (i = 0; i < n; i++)
        if (io->write(io->ctx, at + i, buf + EXT_SECTOR * i))
            return -1;
    return 0;
}

/* the slot copy's header, at position pos */
static int put_head(struct ext *x, const struct ext_io *io, unsigned base, unsigned pos, unsigned seq,
                    unsigned homes, unsigned id, unsigned count)
{
    header(x, x->stage, F_SLOT, id, count, 0, seq, homes);
    return io->write(io->ctx, base + pos, x->stage);
}

/* The whole extension to the slot at base under the stamp (id, count)
 * (format 4): both header copies invalidated first, the sectors holding data
 * into the pool in order, every map sector to its first home, header copy 0
 * last, so a cut in between leaves no extension there rather than half of
 * one. The working copy's dirty sectors stay dirty. */
int ext_write_all(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count)
{
    unsigned s, j, p = EXT_POOL, was, h;
    if (!x->g.sectors)
        return 0;
    if (x->g.sectors > EXT_SLOTSEC)
        return -1;
    x->mbase = 0;
    x->wrote = 0;
    setall(x->sdirty, sizeof x->sdirty);
    if (x->run) {
        zero(x->run, EXT_HDRS * EXT_SECTOR);
        if (put_n(io, base, EXT_HDRS, x->run))
            return -1;
    } else {
        zero(x->stage, EXT_SECTOR);
        if (io->write(io->ctx, base, x->stage) || io->write(io->ctx, base + 1, x->stage))
            return -1;
    }
    zero(x->smap, 2 * x->g.sectors);
    for (s = 1; s < x->g.sectors; s++) {
        was = io->mask(io->ctx);
        h = holds(x, s);
        if (!h)
            clr(x->sdirty, s);           /* all zero: map entry 0, nothing written */
        io->unmask(io->ctx, was);
        if (!h)
            continue;
        if (put_at(x, io, base + p, s, 0))
            return -1;
        put16(x->smap + 2 * s, p++);
        x->wrote++;
    }
    if (run_out(x, io))
        return -1;
    if (x->run) {                        /* the map's first homes are consecutive: one call */
        for (j = 0; j < nmaps(x->g.sectors); j++)
            map_sector(x, x->run + EXT_SECTOR * j, j);
        if (put_n(io, base + map_home(0, 0), nmaps(x->g.sectors), x->run))
            return -1;
    } else
        for (j = 0; j < nmaps(x->g.sectors); j++)
            if (put_map(x, io, base + map_home(j, 0), j))
                return -1;
    if (put_head(x, io, base, 0, 1, 0, id, count))
        return -1;
    x->mbase = base;
    x->mid = id;
    x->mcount = count;
    x->mpos = 0;
    x->mseq = 1;
    x->mhome = 0;
    return 0;
}

/* A save to the slot at base, whose copy under (oid, ocount) the RAM was
 * loaded from or last saved as, now under (id, count): only the sectors that
 * may differ from it (sdirty), each into a data sector that copy does not
 * use, then each map sector naming one into its other home, then the header
 * copy the old one is not in. Nothing the old copy uses is written, so a cut
 * anywhere leaves it whole: the slot loads the old records under the old
 * stamp and the new ones only once stock has written the new stamp with the
 * project. When the old copy is not there in this layout, or the change
 * outgrows the free sectors, the whole extension (ext_write_all). */
int ext_save(struct ext *x, const struct ext_io *io, unsigned base, unsigned oid, unsigned ocount, unsigned id,
             unsigned count)
{
    struct pick k;
    unsigned s, j, q, e, was, h, need = 0, room = 0, maps = 0, homes;
    int r;
    if (!x->g.sectors)
        return 0;
    if (x->mbase != base || x->mid != oid || x->mcount != ocount)
        return ext_write_all(x, io, base, id, count);
    r = slot_pick(x, io, base, oid, ocount, &k);
    if (r < 0)
        return -1;
    if (r != F_SLOT || k.pos != x->mpos || k.seq != x->mseq || k.homes != x->mhome || !same(&k.o, &x->g))
        return ext_write_all(x, io, base, id, count);
    /* the free data sectors: the pool less what the old copy's map names */
    zero(x->sfree, sizeof x->sfree);
    for (q = EXT_POOL; q < EXT_MAXSEC; q++)
        set(x->sfree, q);
    for (s = 1; s < x->g.sectors; s++)
        if ((e = get16(x->smap + 2 * s)) >= EXT_POOL && e < EXT_MAXSEC)
            clr(x->sfree, e);
    for (q = EXT_POOL; q < EXT_MAXSEC; q++)
        room += bit(x->sfree, q);
    for (s = 1; s < x->g.sectors; s++) {
        was = io->mask(io->ctx);
        need += bit(x->sdirty, s) && holds(x, s);
        io->unmask(io->ctx, was);
    }
    if (need > room)
        return ext_write_all(x, io, base, id, count);
    x->wrote = 0;
    for (s = 1, q = EXT_POOL; s < x->g.sectors; s++) {
        if (!bit(x->sdirty, s))
            continue;
        was = io->mask(io->ctx);
        h = holds(x, s);
        if (!h)
            clr(x->sdirty, s);
        io->unmask(io->ctx, was);
        if (!h) {
            if (get16(x->smap + 2 * s)) {    /* all zero now: entry 0, nothing written */
                put16(x->smap + 2 * s, 0);
                maps |= 1u << s / EXT_MAPE;
            }
            continue;
        }
        while (q < EXT_MAXSEC && !bit(x->sfree, q))
            q++;
        if (q >= EXT_MAXSEC) {               /* a field made a sector hold data since the count */
            set(x->sdirty, s);
            if (run_out(x, io))
                return -1;
            return ext_write_all(x, io, base, id, count);
        }
        if (put_at(x, io, base + q, s, 0)) {
            x->mbase = 0;                    /* smap is no copy's now */
            setall(x->sdirty, sizeof x->sdirty);
            return -1;
        }
        clr(x->sfree, q);
        put16(x->smap + 2 * s, q);
        maps |= 1u << s / EXT_MAPE;
        x->wrote++;
    }
    if (run_out(x, io)) {
        x->mbase = 0;
        setall(x->sdirty, sizeof x->sdirty);
        return -1;
    }
    homes = x->mhome;
    for (j = 0; j < nmaps(x->g.sectors); j++) {
        if (!(maps >> j & 1))
            continue;
        homes ^= 1u << j;
        if (put_map(x, io, base + map_home(j, homes >> j & 1), j)) {
            x->mbase = 0;
            setall(x->sdirty, sizeof x->sdirty);
            return -1;
        }
    }
    if (put_head(x, io, base, !x->mpos, x->mseq + 1, homes, id, count)) {
        x->mbase = 0;
        setall(x->sdirty, sizeof x->sdirty);
        return -1;
    }
    x->mid = id;
    x->mcount = count;
    x->mpos = !x->mpos;
    x->mseq++;
    x->mhome = homes;
    return 0;
}

/* After a slot save (ext_write_all, ext_save) to the home slot under (id,
 * count): the working copy at wbase over it (format 5). What the save wrote
 * and no write changed since leaves the working copy's dirty set and map;
 * the rest goes out now, then the header. */
int ext_rebase(struct ext *x, const struct ext_io *io, unsigned wbase, unsigned id, unsigned count)
{
    unsigned s, was;
    if (!x->g.sectors)
        return 0;
    x->wover = over(x, io, id, count);
    for (s = 1; s < x->g.sectors; s++) {
        was = io->mask(io->ctx);
        if (x->wover && s < EXT_MAPN && !bit(x->sdirty, s))
            clr(x->dirty, s);
        else if (!x->wover && (s >= EXT_MAPN || holds(x, s)))
            set(x->dirty, s), x->dany = 1;
        io->unmask(io->ctx, was);
    }
    if (x->wover)
        zero(x->wmap, sizeof x->wmap);
    x->pending = 0;
    if (ext_flush(x, io, wbase))
        return -1;
    return ext_write_header(x, io, wbase, id, count);
}

/* The home slot's copy is about to be replaced (a project paste over it):
 * the working copy at wbase takes every sector holding data now, and then a
 * header (format 3) that no longer reads the slot. */
int ext_detach(struct ext *x, const struct ext_io *io, unsigned wbase, unsigned id, unsigned count)
{
    unsigned s, was;
    if (!x->g.sectors)
        return 0;
    x->mbase = 0;
    x->wover = 0;
    x->pending = 0;
    setall(x->sdirty, sizeof x->sdirty);
    for (s = 1; s < x->g.sectors; s++) {
        was = io->mask(io->ctx);
        if (s >= EXT_MAPN || holds(x, s))
            set(x->dirty, s), x->dany = 1;
        io->unmask(io->ctx, was);
    }
    if (ext_flush(x, io, wbase))
        return -1;
    return ext_write_header(x, io, wbase, id, count);
}

/* The slot copy at sector from to sector to, sector for sector, when a
 * header there carries the stamp (id, count): to's header copies
 * invalidated first and the header written last. Otherwise to's headers are
 * invalidated, so to has none (a project paste whose source's extension is
 * not the copied project's). The map sectors first, then the pool sectors
 * they name in rising order, in runs (x->sfree the scratch for which). */
int ext_copy(struct ext *x, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count)
{
    struct pick k;
    struct gather *g;
    unsigned s, j, i, e;
    int r = slot_pick(x, io, from, id, count, &k);
    if (r < 0)
        return -1;
    if (r && r != F_SLOT)
        map_read(x, x->stage);           /* an older copy: only the sectors it wrote are copied */
    if (to == x->mbase) {
        x->mbase = 0;
        setall(x->sdirty, sizeof x->sdirty);
    }
    zero(x->stage, EXT_SECTOR);
    if (io->write(io->ctx, to, x->stage) || io->write(io->ctx, to + 1, x->stage))
        return -1;
    if (!r)
        return 0;
    g = gather_init(x, io);
    g->copy = 1;
    g->from = from;
    g->to = to;
    if (r != F_SLOT) {
        for (s = 1; s < k.o.sectors; s++)
            if (mapped(x->lmap, s) && gather_add(g, from + s, s))
                return -1;
        if (gather_out(g))
            return -1;
        return io->read(io->ctx, from, x->stage) || io->write(io->ctx, to, x->stage) ? -1 : 0;
    }
    zero(x->sfree, sizeof x->sfree);
    for (j = 0; j < nmaps(k.o.sectors); j++) {
        unsigned at = map_home(j, k.homes >> j & 1);
        if (io->read(io->ctx, from + at, x->stage2) || io->write(io->ctx, to + at, x->stage2))
            return -1;
        for (i = 0; i < EXT_MAPE; i++) {
            s = j * EXT_MAPE + i;
            if (s >= k.o.sectors)
                break;
            e = get16(x->stage2 + 2 * i);
            if (s && e >= EXT_POOL && e < EXT_MAXSEC)
                set(x->sfree, e);
        }
    }
    for (e = EXT_POOL; e < EXT_MAXSEC; e++)
        if (bit(x->sfree, e) && gather_add(g, from + e, 0))
            return -1;
    if (gather_out(g))
        return -1;
    return io->read(io->ctx, from + k.pos, x->stage) || io->write(io->ctx, to + k.pos, x->stage) ? -1 : 0;
}

/* every dirty sector to the working copy at base, now (a save, a load) */
int ext_flush(struct ext *x, const struct ext_io *io, unsigned base)
{
    unsigned s;
    for (s = 1; s < x->g.sectors; s++)
        if (bit(x->dirty, s) && put_sector(x, io, base, s))
            return -1;
    return run_out(x, io);
}

/* As ext_tick, a run at a time (core's drain task): the consecutive dirty
 * sectors from the cursor, up to EXT_RUN, in one write_n; 1 written, 0
 * nothing due, -1 the write failed (its sectors stay dirty). Sectors new to
 * the map get one header once no sector is dirty, or after EXT_DRUNS runs
 * while edits keep coming, not one after each run: until then a power cut
 * boots them as the home slot's copy or defaults, as it would have before
 * their run. */
int ext_drain(struct ext *x, const struct ext_io *io, unsigned base)
{
    unsigned i, s;
    if (!x->run)
        return ext_tick(x, io, base);
    if (x->g.sectors < 2)
        return x->pending ? pend_header(x, io, base) : 0;
    if (x->wstale && x->wvalid && !x->pending && x->druns >= EXT_DRUNS)
        goto head;                      /* a stream of edits: the map catches up every EXT_DRUNS runs */
    if (x->cursor < 1 || x->cursor >= x->g.sectors)
        x->cursor = 1;
    for (i = 0, s = x->cursor; i < x->g.sectors - 1; i++, s = s + 1 < x->g.sectors ? s + 1 : 1) {
        if (!bit(x->dirty, s))
            continue;
        if (run_out(x, io))             /* a run another path left (none expected): out first */
            return -1;
        while (s < x->g.sectors && bit(x->dirty, s) && x->run_n < EXT_RUN)
            if (put_sector(x, io, base, s++))
                return -1;
        x->cursor = s < x->g.sectors ? s : 1;
        if (run_out(x, io))
            return -1;
        if (x->wstale)
            x->druns++;
        return 1;
    }
    if (x->wstale && x->wvalid && !x->pending) {   /* the runs named sectors new to the map: one header after them */
head:
        x->druns = 0;
        return ext_write_header(x, io, base, x->wid, x->wcount) ? -1 : 1;
    }
    if (x->pending)
        return pend_header(x, io, base);
    return 0;
}

/* whether ext_tick has work: a dirty sector, a header the map needs, or
 * ext_restage's header (core's drain task is woken on it) */
int ext_due(struct ext *x)
{
    unsigned i, n;
    if (x->pending || (x->wstale && x->wvalid))
        return 1;
    if (x->g.sectors < 2 || !x->dany)    /* (0.38) no dirty bit set since the last walk found none */
        return 0;
    x->dany = 0;                         /* taken before the walk: a bit set meanwhile sets it again */
    n = x->g.sectors / 8;                /* whole bytes, sector 0 (the header) left out */
    for (i = 0; i < n; i++)
        if (x->dirty[i] & (i ? 0xff : 0xfe))
            return x->dany = 1;
    for (i = n * 8 > 1 ? n * 8 : 1; i < x->g.sectors; i++)
        if (bit(x->dirty, i))
            return x->dany = 1;
    return 0;
}

/* one dirty sector to the working copy at base (a UI tick): 1 written,
 * 0 none dirty, -1 the write failed (the sector stays dirty) */
int ext_tick(struct ext *x, const struct ext_io *io, unsigned base)
{
    unsigned i, s;
    if (x->g.sectors < 2)
        return x->pending ? pend_header(x, io, base) : 0;
    if (x->wstale && x->wvalid && !x->pending)   /* the last tick's sector was new to the map */
        return ext_write_header(x, io, base, x->wid, x->wcount) ? -1 : 1;
    if (!x->dany && !x->pending)        /* (0.38) nothing dirty: ext_due's walk found none since */
        return 0;
    if (x->cursor < 1 || x->cursor >= x->g.sectors)
        x->cursor = 1;
    for (i = 0, s = x->cursor; i < x->g.sectors - 1; i++, s = s + 1 < x->g.sectors ? s + 1 : 1) {
        if (!bit(x->dirty, s))
            continue;
        x->cursor = s + 1 < x->g.sectors ? s + 1 : 1;
        return put_sector(x, io, base, s) || run_out(x, io) ? -1 : 1;
    }
    if (x->pending)                     /* ext_restage's sectors are all out: its header */
        return pend_header(x, io, base);
    return 0;
}
