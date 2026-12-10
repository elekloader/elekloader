/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.15: cold blobs (docs/ADAPTING.md, "Cold blobs"), in the
 * design of the extension (ext.c), with cold_paste_as and cold_detach for
 * the A4's PASTE PROJECT and FORMAT +DRIVE. A byte blob
 * marked "cold" is not held in RAM: it stays in an eMMC area of its own,
 * one for each project slot and one beside each working-state slot, and a
 * mod's core_store_read / core_store_write go to the card from its task. No
 * firmware address here: extio.c gives the block device, the region's first
 * sector and the stamp, and tests/core_a4mk2_cold_host.c runs it against a fake
 * card that tears writes and loses power between any two.
 *
 * An area: two header copies, then COLD_MAPS map sectors with two homes
 * each, then the pool to the area's end. Each sector past the headers holds
 * COLD_PAY bytes and a footer (a tag, its number, the area's epoch, a CRC);
 * one whose footer is not what its reader expects reads as zeros: bytes
 * another project, an older layout or a torn write left there. A slot's map
 * gives each data sector the pool sector holding it (0: zeros, not written);
 * its header copy names its stamp and each map sector's home, and a load
 * takes the copy carrying the project's stamp, which stock writes with the
 * project. A working area keeps data sector d at pool sector d, its header
 * copies written in turn, the valid one written last read. The project's
 * record runs from data sector 0, global slot i's from COLD_PSEC + i x
 * COLD_GSEC, so a field added to one never moves another.
 *
 * The overlay: a load copies nothing. The working area's header names the
 * base (the slot loaded) and keeps a map of the data sectors written since;
 * a read takes a mapped sector from the working area, any other from the
 * base. A write puts its sector in the working area first and then sets its
 * bit in a new header copy, so a cut between them reads the old value. A
 * save into the base writes only the mapped sectors, into pool sectors its
 * committed copy does not name, then the changed map sectors into their
 * other homes, then a copy under the new stamp into the other position, so
 * the slot stays whole under the old stamp until stock writes the new one.
 * A save to another slot (SAVE PROJECT AS, a new project's first save) and
 * a project paste copy every sector the layout uses. A paste over the base
 * itself first moves the base's sectors into the working area. */
#include "cold.h"

#define MAGIC 0x58433239u               /* "XC29" */
#define FOOT 0x5843u                    /* "XC": a data sector */
#define MFOOT 0x584du                   /* "XM": a map sector */
#define FORMAT 2

static void put16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void put32(unsigned char *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static unsigned get16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static unsigned get32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void zero(unsigned char *p, unsigned n) { while (n--) *p++ = 0; }
static void copy(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static int bit(const unsigned char *m, unsigned b) { return m[b >> 3] >> (b & 7) & 1; }
static void set(unsigned char *m, unsigned b) { m[b >> 3] |= 1 << (b & 7); }
static void clr(unsigned char *m, unsigned b) { m[b >> 3] &= ~(1 << (b & 7)); }
static int zeros(const unsigned char *p, unsigned n) { while (n--) if (*p++) return 0; return 1; }

/* the linker's __xcold1 (the project's bytes) and __xcold2 (generations,
 * a global slot's bytes) -> the layout; 0 when it keeps no cold field or
 * more than an area holds */
int cold_layout_from(struct cold_layout *l, unsigned w0, unsigned w1)
{
    l->bytes[CS_PROJECT] = w0;
    l->bytes[CS_GLOBAL] = w1 & 0xffff;
    l->gen[CS_PROJECT] = w1 >> 24;
    l->gen[CS_GLOBAL] = w1 >> 16;
    if (l->bytes[CS_PROJECT] > COLD_PMAX || l->bytes[CS_GLOBAL] > COLD_GMAX)
        l->bytes[CS_PROJECT] = l->bytes[CS_GLOBAL] = 0;
    return l->bytes[CS_PROJECT] || l->bytes[CS_GLOBAL];
}

void cold_setup(struct cold *c, const struct cold_layout *l, unsigned first)
{
    copy((unsigned char *)&c->l, (const unsigned char *)l, sizeof *l);
    c->first = first;
    c->work = COLD_SLOTS;
    c->id = c->count = c->epoch = c->bepoch = 0;
    c->base = COLD_NOBASE;
    c->bpos = 0;
    c->bhomes = 0;
    c->ok = 0;
    c->live = 0;
    c->seq = 0;
    c->bad = 0;
    c->copied = 0;
    zero(c->map, sizeof c->map);
}

/* n bytes from byte at of a cold record (scope, global slot index) -> the
 * first data byte of the area, or ~0 past the layout */
unsigned cold_where(const struct cold *c, unsigned scope, unsigned index, unsigned at, unsigned n)
{
    if (scope >= CS_N || at > c->l.bytes[scope] || n > c->l.bytes[scope] - at || (scope == CS_GLOBAL && index >= 4))
        return ~0u;
    return scope == CS_PROJECT ? at : COLD_PMAX + index * COLD_GMAX + at;
}

static unsigned scope_of(unsigned d)
{
    return d < COLD_PSEC ? CS_PROJECT : CS_GLOBAL;
}

/* does the layout use data sector d? */
static int used(const struct cold *c, unsigned d)
{
    if (d < COLD_PSEC)
        return d * COLD_PAY < c->l.bytes[CS_PROJECT];
    return (d - COLD_PSEC) % COLD_GSEC * COLD_PAY < c->l.bytes[CS_GLOBAL];
}

static unsigned area_at(const struct cold *c, unsigned a)
{
    return c->first + a * COLD_AREA;
}

/* a working area keeps data sector d at pool sector d */
static unsigned wsec(const struct cold *c, unsigned a, unsigned d)
{
    return area_at(c, a) + COLD_POOL + d;
}

/* map sector i's home k (0, 1) in area a */
static unsigned msec(const struct cold *c, unsigned a, unsigned i, unsigned k)
{
    return area_at(c, a) + COLD_HDR + 2 * i + k;
}

/* ---- sectors: 500 bytes, then a footer (tag, number, epoch, CRC) ---- */

static int foot_ok(const unsigned char *p, unsigned tag, unsigned num, unsigned epoch)
{
    return get16(p + 500) == tag && get16(p + 502) == num && get32(p + 504) == epoch &&
           get32(p + 508) == ext_crc32(p, 508);
}

static void foot_put(unsigned char *p, unsigned tag, unsigned num, unsigned epoch)
{
    put16(p + 500, tag);
    put16(p + 502, num);
    put32(p + 504, epoch);
    put32(p + 508, ext_crc32(p, 508));
}

/* sector s into c->stage: 0, or zeros when its footer is not (tag, num,
 * epoch) (counted); -1 the device failed */
static int sec_read(struct cold *c, const struct ext_io *io, unsigned s, unsigned tag, unsigned num, unsigned epoch)
{
    if (io->read(io->ctx, s, c->stage))
        return -1;
    if (!foot_ok(c->stage, tag, num, epoch)) {
        c->bad++;
        zero(c->stage, COLD_PAY);
    }
    return 0;
}

static int sec_write(struct cold *c, const struct ext_io *io, unsigned s, unsigned char *p, unsigned tag, unsigned num,
                     unsigned epoch)
{
    foot_put(p, tag, num, epoch);
    return io->write(io->ctx, s, p) ? -1 : 0;
}

/* ---- headers ---- */

struct head {
    unsigned seq, id, count, epoch, base, bepoch, homes;
    unsigned char ok, gen[CS_N];
};

static void head_put(unsigned char *p, const struct head *h, const unsigned char *map)
{
    zero(p, COLD_SECTOR);
    put32(p, MAGIC);
    put16(p + 4, FORMAT);
    put32(p + 8, h->seq);
    put32(p + 12, h->id);
    put32(p + 16, h->count);
    put32(p + 20, h->epoch);
    put16(p + 24, h->base);
    p[26] = h->ok;
    p[27] = h->gen[CS_PROJECT];
    p[28] = h->gen[CS_GLOBAL];
    put16(p + 30, h->homes);
    put32(p + 32, h->bepoch);
    if (map)
        copy(p + 36, map, COLD_MAP);
    put32(p + 508, ext_crc32(p, 508));
}

static void head_get(const unsigned char *p, struct head *h, unsigned char *map)
{
    h->seq = get32(p + 8);
    h->id = get32(p + 12);
    h->count = get32(p + 16);
    h->epoch = get32(p + 20);
    h->base = get16(p + 24);
    h->ok = p[26];
    h->gen[CS_PROJECT] = p[27];
    h->gen[CS_GLOBAL] = p[28];
    h->homes = get16(p + 30);
    h->bepoch = get32(p + 32);
    if (map)
        copy(map, p + 36, COLD_MAP);
}

static int head_ok(const unsigned char *p)
{
    return get32(p) == MAGIC && get16(p + 4) == FORMAT && get32(p + 508) == ext_crc32(p, 508);
}

/* area a's valid header copy written last, among those carrying the stamp
 * (id, count) when match -> h (its map into map, if given), its position in
 * *pos: 1, 0 none, -1 the device failed */
static int head_pick(struct cold *c, const struct ext_io *io, unsigned a, int match, unsigned id, unsigned count,
                     struct head *h, unsigned char *map, unsigned *pos)
{
    unsigned k, found = 0;
    for (k = 0; k < 2; k++) {
        if (io->read(io->ctx, area_at(c, a) + k, c->stage))
            return -1;
        if (!head_ok(c->stage) || (match && (get32(c->stage + 12) != id || get32(c->stage + 16) != count)))
            continue;
        if (found && (int)(get32(c->stage + 8) - h->seq) <= 0)
            continue;
        head_get(c->stage, h, map);
        found = 1;
        if (pos)
            *pos = k;
    }
    return (int)found;
}

/* a header to area a at position pos (0, 1) */
static int head_write(struct cold *c, const struct ext_io *io, unsigned a, unsigned pos, const struct head *h,
                      const unsigned char *map)
{
    head_put(c->stage, h, map);
    return io->write(io->ctx, area_at(c, a) + pos, c->stage) ? -1 : 0;
}

/* both copies zeroed: area a has no header */
static int head_kill(struct cold *c, const struct ext_io *io, unsigned a)
{
    zero(c->stage, COLD_SECTOR);
    return io->write(io->ctx, area_at(c, a), c->stage) || io->write(io->ctx, area_at(c, a) + 1, c->stage) ? -1 : 0;
}

/* the working header from c, as the next copy (copy seq & 1, so the copy
 * before it stays) */
static int work_write(struct cold *c, const struct ext_io *io)
{
    struct head h;
    h.seq = ++c->seq;
    h.id = c->id;
    h.count = c->count;
    h.epoch = c->epoch;
    h.base = c->base;
    h.bepoch = c->bepoch;
    h.homes = 0;
    h.ok = c->ok;
    h.gen[CS_PROJECT] = c->l.gen[CS_PROJECT];
    h.gen[CS_GLOBAL] = c->l.gen[CS_GLOBAL];
    if (head_write(c, io, c->work, h.seq & 1, &h, c->map))
        return -1;
    c->live = 1;
    return 0;
}

/* a working header begun again (a load, CREATE NEW, the boot): the other
 * copy zeroed first, so an older copy with a higher number never wins */
static int work_begin(struct cold *c, const struct ext_io *io)
{
    zero(c->stage, COLD_SECTOR);
    if (io->write(io->ctx, area_at(c, c->work) + 1, c->stage))
        return -1;
    c->seq = (unsigned)-1;              /* the next copy is 0 */
    return work_write(c, io);
}

/* ---- a slot's map ---- */

/* map sector i from bmap into p */
static void map_put(const struct cold *c, unsigned char *p, unsigned i)
{
    unsigned j, d;
    zero(p, COLD_PAY);
    for (j = 0; j < COLD_ENT; j++) {
        d = i * COLD_ENT + j;
        if (d < COLD_DATA)
            put16(p + 2 * j, c->bmap[d]);
    }
}

/* slot's header copy carrying the stamp (id, count) and its map into bmap:
 * the slot is the base (its epoch, copy and homes kept), 1; 0 no copy
 * carries it, -1 the device failed (neither changes c->base). A map sector
 * whose footer fails reads as zeros: its sectors read zeros (counted) */
static int base_open(struct cold *c, const struct ext_io *io, unsigned slot, unsigned id, unsigned count, struct head *h)
{
    unsigned i, j, d, e, pos = 0;
    int r = head_pick(c, io, slot, 1, id, count, h, 0, &pos);
    if (r <= 0)
        return r;
    for (i = 0; i < COLD_MAPS; i++) {
        if (sec_read(c, io, msec(c, slot, i, h->homes >> i & 1), MFOOT, i, h->epoch))
            return -1;
        for (j = 0; j < COLD_ENT; j++) {
            d = i * COLD_ENT + j;
            e = get16(c->stage + 2 * j);
            if (d >= COLD_DATA)
                break;
            if (e && (e < COLD_POOL || e >= COLD_AREA)) {
                c->bad++;
                e = 0;
            }
            c->bmap[d] = (unsigned short)e;
        }
    }
    c->base = slot;
    c->bepoch = h->epoch;
    c->bpos = (unsigned char)pos;
    c->bhomes = (unsigned short)h->homes;
    return 1;
}

/* data sector d as the live project sees it, into c->stage */
static int live_read(struct cold *c, const struct ext_io *io, unsigned d)
{
    if (bit(c->map, d))
        return sec_read(c, io, wsec(c, c->work, d), FOOT, d, c->epoch);
    if (c->base != COLD_NOBASE && c->ok >> scope_of(d) & 1 && c->bmap[d])
        return sec_read(c, io, area_at(c, c->base) + c->bmap[d], FOOT, d, c->bepoch);
    zero(c->stage, COLD_PAY);
    return 0;
}

/* the base's sectors the working area does not hold moved into it (each
 * mapped), then no base: the slot may be overwritten */
static int unbase(struct cold *c, const struct ext_io *io)
{
    unsigned d;
    for (d = 0; d < COLD_DATA; d++) {
        if (!used(c, d) || bit(c->map, d))
            continue;
        if (live_read(c, io, d) || sec_write(c, io, wsec(c, c->work, d), c->stage, FOOT, d, c->epoch))
            return -1;
        set(c->map, d);
    }
    c->base = COLD_NOBASE;
    c->ok = 0;
    return work_write(c, io);
}

/* (core-a4mk2 0.15) before every slot's area is trimmed (FORMAT +DRIVE):
 * the live project's base sectors into the working area, so it keeps
 * reading them. 0 done (or no live base), -1 the device failed */
int cold_detach(struct cold *c, const struct ext_io *io)
{
    return c->live && c->base < COLD_SLOTS ? unbase(c, io) : 0;
}

/* ---- the project's lifecycle (extio.c, under core's mutex) ---- */

/* CREATE NEW: no base, nothing mapped, under a new stamp and epoch */
int cold_new(struct cold *c, const struct ext_io *io, unsigned work, unsigned id, unsigned count, unsigned epoch)
{
    c->work = work;
    c->id = id;
    c->count = count;
    c->epoch = epoch;
    c->base = COLD_NOBASE;
    c->bepoch = 0;
    c->ok = 0;
    zero(c->map, sizeof c->map);
    return work_begin(c, io);
}

/* LOAD PROJECT of slot (0..127; COLD_NOBASE: a load from elsewhere): the
 * slot is the base when a header copy carries the stamp, nothing is copied.
 * A scope whose generation that copy does not share reads 0 */
int cold_load(struct cold *c, const struct ext_io *io, unsigned work, unsigned slot, unsigned id, unsigned count,
              unsigned epoch)
{
    struct head h;
    int r = 0, k;
    c->work = work;
    c->id = id;
    c->count = count;
    c->epoch = epoch;
    c->base = COLD_NOBASE;
    c->bepoch = 0;
    c->ok = 0;
    zero(c->map, sizeof c->map);
    if (slot < COLD_SLOTS && id)
        r = base_open(c, io, slot, id, count, &h);
    if (r > 0)
        for (k = 0; k < CS_N; k++)
            if (h.gen[k] == c->l.gen[k])
                c->ok |= 1 << k;
    if (work_begin(c, io) || r < 0)
        return EXT_FAILED;
    return c->base != COLD_NOBASE ? EXT_LOADED : EXT_DEFAULTS;
}

/* The boot: the working area beside the state slot stock loaded (from)
 * when a header copy carries the stamp (the newest such: after a save whose
 * stamp stock did not write, the copy before the save, whose map still
 * names the changes); its mapped sectors go to the working
 * area of this power-on (work), then its header, the base kept while a
 * copy of the base's header still carries the stamp and its epoch.
 * EXT_DEFAULTS when from has no such header: the caller tries the other,
 * then cold_new or cold_load */
int cold_boot(struct cold *c, const struct ext_io *io, unsigned from, unsigned work, unsigned id, unsigned count)
{
    struct head h, b;
    unsigned d, k, base, drop = 0;
    int r;
    if (!id)
        return EXT_DEFAULTS;
    r = head_pick(c, io, from, 1, id, count, &h, c->map, 0);
    if (r < 0)
        return EXT_FAILED;
    if (!r) {
        zero(c->map, sizeof c->map);
        return EXT_DEFAULTS;
    }
    c->id = id;
    c->count = count;
    c->epoch = h.epoch;
    c->base = COLD_NOBASE;
    c->ok = h.ok;
    for (k = 0; k < CS_N; k++)
        if (h.gen[k] != c->l.gen[k])
            drop |= 1 << k, c->ok &= ~(1 << k);   /* a repack since: that scope at defaults */
    base = h.base;
    if (base < COLD_SLOTS) {
        r = base_open(c, io, base, id, count, &b);
        if (r < 0)
            return EXT_FAILED;
        if (r > 0 && b.epoch != h.bepoch)
            c->base = COLD_NOBASE;
    }
    if (c->base == COLD_NOBASE)
        c->ok = 0, c->bepoch = 0;
    for (d = 0; d < COLD_DATA; d++)
        if (bit(c->map, d) && (drop >> scope_of(d) & 1 || !used(c, d)))
            clr(c->map, d);
    c->work = work;
    if (from != work) {
        if (head_kill(c, io, work))
            return EXT_FAILED;
        for (d = 0; d < COLD_DATA; d++) {
            if (!bit(c->map, d))
                continue;
            if (io->read(io->ctx, wsec(c, from, d), c->stage) || io->write(io->ctx, wsec(c, work, d), c->stage))
                return EXT_FAILED;
        }
    }
    return work_begin(c, io) ? EXT_FAILED : EXT_LOADED;
}

/* A save into the base (docs/ADAPTING.md, "Cold blobs"): each changed
 * sector (mapped, or of a scope the base keeps under another layout) into
 * a pool sector the committed copy does not name, each map sector holding
 * a changed entry into its other home, then a header copy under the new
 * stamp into the other position. Nothing the committed copy names is
 * written, so a cut anywhere leaves the slot whole under the old stamp,
 * and stock's project write (which carries the stamp) commits it. 1 done,
 * 0 the change does not fit the free pool (a full save instead), -1 the
 * device failed (bmap read again from the committed copy) */
static int home_save(struct cold *c, const struct ext_io *io, unsigned id, unsigned count)
{
    struct head h;
    unsigned d, i, e, s, pos = 0, need = 0, nfree = 0, dirty = 0, slot = c->base, f = COLD_POOL;
    int r = head_pick(c, io, slot, 1, c->id, c->count, &h, 0, &pos);
    if (r <= 0)
        return r;
    zero(c->aux, COLD_FREE);
    for (s = COLD_POOL; s < COLD_AREA; s++)
        set(c->aux, s);
    for (d = 0; d < COLD_DATA; d++)
        if (c->bmap[d] && bit(c->aux, c->bmap[d]))
            clr(c->aux, c->bmap[d]);
    for (s = COLD_POOL; s < COLD_AREA; s++)
        nfree += bit(c->aux, s);
    for (d = 0; d < COLD_DATA; d++)
        if (used(c, d) && (bit(c->map, d) || !(c->ok >> scope_of(d) & 1)))
            need++;
    if (need > nfree)
        return 0;
    for (i = 0; i < COLD_MAPS; i++) {
        for (d = i * COLD_ENT; d < (i + 1) * COLD_ENT && d < COLD_DATA; d++) {
            if (!used(c, d) || (!bit(c->map, d) && c->ok >> scope_of(d) & 1))
                continue;
            if (live_read(c, io, d))
                goto fail;
            e = 0;
            if (!zeros(c->stage, COLD_PAY)) {
                while (!bit(c->aux, f))
                    f++;
                clr(c->aux, f);
                if (sec_write(c, io, area_at(c, slot) + f, c->stage, FOOT, d, c->bepoch))
                    goto fail;
                c->copied++;
                e = f;
            }
            if (e != c->bmap[d])
                c->bmap[d] = (unsigned short)e, dirty |= 1u << i;
        }
        if (dirty >> i & 1) {
            map_put(c, c->stage, i);
            if (sec_write(c, io, msec(c, slot, i, !(c->bhomes >> i & 1)), c->stage, MFOOT, i, c->bepoch))
                goto fail;
        }
    }
    h.seq++;
    h.id = id;
    h.count = count;
    h.homes = c->bhomes ^ dirty;
    h.ok = 0;
    h.gen[CS_PROJECT] = c->l.gen[CS_PROJECT];
    h.gen[CS_GLOBAL] = c->l.gen[CS_GLOBAL];
    if (head_write(c, io, slot, pos ^ 1, &h, 0))
        goto fail;
    c->bpos = (unsigned char)(pos ^ 1);
    c->bhomes = (unsigned short)h.homes;
    return 1;
fail:
    if (base_open(c, io, slot, c->id, c->count, &h) <= 0)
        c->base = COLD_NOBASE, c->ok = 0;
    return -1;
}

/* A save into another slot than the base: its header zeroed, every
 * non-zero sector the layout uses written into the pool in order under a
 * new epoch, every map sector to home 0, then header copy 0; the slot
 * becomes the base */
static int full_save(struct cold *c, const struct ext_io *io, unsigned slot, unsigned id, unsigned count,
                     unsigned epoch)
{
    struct head h;
    unsigned d, i, f = COLD_POOL, old = c->base;
    if (head_kill(c, io, slot))
        return -1;
    for (i = 0; i < COLD_MAPS; i++) {
        zero(c->aux, COLD_PAY);
        for (d = i * COLD_ENT; d < (i + 1) * COLD_ENT && d < COLD_DATA; d++) {
            if (!used(c, d))
                continue;
            if (live_read(c, io, d))
                return -1;
            if (zeros(c->stage, COLD_PAY))
                continue;
            if (sec_write(c, io, area_at(c, slot) + f, c->stage, FOOT, d, epoch))
                return -1;
            c->copied++;
            put16(c->aux + 2 * (d - i * COLD_ENT), f++);
        }
        if (sec_write(c, io, msec(c, slot, i, 0), c->aux, MFOOT, i, epoch))
            return -1;
    }
    h.seq = 0;
    h.id = id;
    h.count = count;
    h.epoch = epoch;
    h.base = COLD_NOBASE;
    h.bepoch = 0;
    h.homes = 0;
    h.ok = 0;
    h.gen[CS_PROJECT] = c->l.gen[CS_PROJECT];
    h.gen[CS_GLOBAL] = c->l.gen[CS_GLOBAL];
    if (head_write(c, io, slot, 0, &h, 0))
        return -1;
    if (base_open(c, io, slot, id, count, &h) > 0)
        return 0;
    /* the new map unread: the old base's read again, so the live project reads what it read */
    if (old == COLD_NOBASE || base_open(c, io, old, c->id, c->count, &h) <= 0)
        c->base = COLD_NOBASE, c->ok = 0;
    return -1;
}

/* A save of the live project into slot under the stamp (id, count) it gets:
 * into the base, home_save; elsewhere, or when the change does not fit the
 * base's free pool (the base's sectors first moved into the working area),
 * full_save. Then nothing is mapped. A failure leaves the live project
 * reading what it read (a failed full save may leave the slot no cold data) */
int cold_save(struct cold *c, const struct ext_io *io, unsigned slot, unsigned id, unsigned count, unsigned epoch)
{
    int r = 0;
    c->copied = 0;
    if (slot >= COLD_SLOTS)
        return -1;
    if (slot == c->base) {
        r = home_save(c, io, id, count);
        if (r < 0 || (r == 0 && unbase(c, io)))
            return -1;
    }
    if (r == 0 && full_save(c, io, slot, id, count, epoch))
        return -1;
    c->id = id;
    c->count = count;
    c->ok = (1 << CS_N) - 1;
    zero(c->map, sizeof c->map);
    return work_write(c, io);
}

/* PASTE PROJECT: slot from's cold data to slot to when a copy of from's
 * header carries the copied image's stamp (id, count): to's header zeroed
 * first, then from's map sectors and every sector they name to the same
 * places in to, then that header as to's copy 0; otherwise to has none.
 * When to is the live project's base, its sectors move into the working
 * area first (each mapped), so the live project keeps reading them */
int cold_paste_as(struct cold *c, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count,
                  unsigned nid, unsigned ncount)
{
    struct head h;
    unsigned i, j, e, s;
    int r = 0;
    if (to >= COLD_SLOTS)
        return -1;
    if (c->live && to == c->base && unbase(c, io))
        return -1;
    if (from < COLD_SLOTS && from != to && id)
        r = head_pick(c, io, from, 1, id, count, &h, 0, 0);
    if (r < 0 || (from != to && head_kill(c, io, to)))
        return -1;
    if (r == 0)
        return 0;
    for (i = 0; i < COLD_MAPS; i++) {
        s = h.homes >> i & 1;
        if (io->read(io->ctx, msec(c, from, i, s), c->aux))
            return -1;
        if (!foot_ok(c->aux, MFOOT, i, h.epoch)) {      /* a map sector that failed: zeros in to too */
            c->bad++;
            zero(c->aux, COLD_PAY);
            foot_put(c->aux, MFOOT, i, h.epoch);
        }
        if (io->write(io->ctx, msec(c, to, i, s), c->aux))
            return -1;
        for (j = 0; j < COLD_ENT; j++) {
            e = get16(c->aux + 2 * j);
            if (!e || e < COLD_POOL || e >= COLD_AREA || i * COLD_ENT + j >= COLD_DATA)
                continue;
            if (io->read(io->ctx, area_at(c, from) + e, c->stage) || io->write(io->ctx, area_at(c, to) + e, c->stage))
                return -1;
        }
    }
    h.seq = 0;
    h.id = nid;
    h.count = ncount;
    return head_write(c, io, to, 0, &h, 0) ? -1 : 1;
}

int cold_paste(struct cold *c, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count)
{
    return cold_paste_as(c, io, from, to, id, count, id, count) < 0 ? -1 : 0;
}

/* ---- the fields' bytes (a mod's task, under core's mutex) ---- */

/* n bytes from area byte off into buf -> the bytes read */
int cold_read(struct cold *c, const struct ext_io *io, unsigned off, unsigned char *buf, unsigned n)
{
    unsigned i = 0, d, o, k;
    while (i < n) {
        d = (off + i) / COLD_PAY;
        o = (off + i) % COLD_PAY;
        k = COLD_PAY - o < n - i ? COLD_PAY - o : n - i;
        if (d >= COLD_DATA || live_read(c, io, d))
            break;
        copy(buf + i, c->stage + o, k);
        i += k;
    }
    return (int)i;
}

/* n bytes from buf to area byte off -> the bytes written: each sector to
 * the working area, then its bit in a new header copy */
int cold_write(struct cold *c, const struct ext_io *io, unsigned off, const unsigned char *buf, unsigned n)
{
    unsigned i = 0, d, o, k;
    if (!c->live)
        return 0;
    while (i < n) {
        d = (off + i) / COLD_PAY;
        o = (off + i) % COLD_PAY;
        k = COLD_PAY - o < n - i ? COLD_PAY - o : n - i;
        if (d >= COLD_DATA)
            break;
        if (k < COLD_PAY && live_read(c, io, d))
            break;
        copy(c->stage + o, buf + i, k);
        if (sec_write(c, io, wsec(c, c->work, d), c->stage, FOOT, d, c->epoch))
            break;
        if (!bit(c->map, d)) {
            set(c->map, d);
            if (work_write(c, io)) {
                clr(c->map, d);
                break;
            }
        }
        i += k;
    }
    return (int)i;
}

/* Area a (0..COLD_AREAS - 1) zeroed, its headers first, then every other
 * sector (a test's cleanup: nothing reads it as a project's again). The
 * live project's base or working area cleared: it reads and writes no
 * cold data until the next load */
int cold_clear(struct cold *c, const struct ext_io *io, unsigned a)
{
    unsigned s;
    if (a >= COLD_AREAS)
        return -1;
    if (a == c->base) {
        c->base = COLD_NOBASE;
        c->ok = 0;
    }
    if (a == c->work) {
        c->live = 0;
        zero(c->map, sizeof c->map);
    }
    if (head_kill(c, io, a))
        return -1;
    for (s = COLD_HDR; s < COLD_AREA; s++)              /* c->stage is zeros from head_kill */
        if (io->write(io->ctx, area_at(c, a) + s, c->stage))
            return -1;
    return 0;
}
