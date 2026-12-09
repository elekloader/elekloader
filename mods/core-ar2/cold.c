/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.29: cold blobs (docs/ADAPTING.md, "Cold blobs"). A byte blob
 * marked "cold" is not held in RAM: it stays in an eMMC area of its own,
 * one for each project slot and one beside each working-state slot, and a
 * mod's core_store_read / core_store_write go to the card from its task. No
 * firmware address here: extio.c gives the block device, the region's first
 * sector and the stamp, and tests/core_ar2_ext_host.c runs it against a fake
 * card that tears writes and loses power between any two.
 *
 * An area: two header sectors, copies written in turn (each with a sequence
 * number and a CRC; a read takes the valid one written last, so a torn
 * header write keeps the copy before it), then COLD_DATA data sectors of
 * COLD_PAY bytes and a footer (the area's epoch, the sector's number, a
 * CRC). A data sector whose footer does not carry its area's epoch reads as
 * zeros: bytes another project, an older layout or a torn write left there.
 * The project's record runs from data sector 0, global slot i's from
 * COLD_PSEC + i x COLD_GSEC, so a field added to one never moves another.
 *
 * The overlay: a load copies nothing. The working area's header names the
 * base (the slot loaded) and keeps a map of the data sectors written since;
 * a read takes a mapped sector from the working area, any other from the
 * base. A write puts its sector in the working area first and then sets its
 * bit in a new header copy, so a cut between them reads the old value. A
 * save to the base copies only the mapped sectors; a save to another slot
 * (SAVE PROJECT AS, a new project's first save) and a project paste copy
 * every sector the layout uses. A paste over the base itself first moves
 * the base's sectors into the working area. */
#include "cold.h"

#define MAGIC 0x58433239u               /* "XC29" */
#define FOOT 0x5843u                    /* "XC" */
#define FORMAT 1

static void put16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void put32(unsigned char *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static unsigned get16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static unsigned get32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void zero(unsigned char *p, unsigned n) { while (n--) *p++ = 0; }
static void copy(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static int bit(const unsigned char *m, unsigned b) { return m[b >> 3] >> (b & 7) & 1; }
static void set(unsigned char *m, unsigned b) { m[b >> 3] |= 1 << (b & 7); }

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
    c->ok = 0;
    c->live = 0;
    c->seq = 0;
    c->bad = 0;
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

/* ---- headers ---- */

struct head {
    unsigned seq, id, count, epoch, base, bepoch;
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
    put32(p + 32, h->bepoch);
    if (map)
        copy(p + 36, map, COLD_MAP);
    put32(p + 508, ext_crc32(p, 508));
}

static int head_ok(const unsigned char *p)
{
    return get32(p) == MAGIC && get16(p + 4) == FORMAT && get32(p + 508) == ext_crc32(p, 508);
}

/* area a's header written last -> h (and its map into map, if given): 1,
 * 0 none valid, -1 the device failed */
static int head_read(struct cold *c, const struct ext_io *io, unsigned a, struct head *h, unsigned char *map)
{
    unsigned k, s0 = 0, best = 2;
    for (k = 0; k < 2; k++) {
        if (io->read(io->ctx, area_at(c, a) + k, c->stage))
            return -1;
        if (head_ok(c->stage) && (best == 2 || (int)(get32(c->stage + 8) - s0) > 0))
            best = k, s0 = get32(c->stage + 8);
    }
    if (best == 2)
        return 0;
    if (best != 1 && io->read(io->ctx, area_at(c, a) + best, c->stage))
        return -1;
    h->seq = get32(c->stage + 8);
    h->id = get32(c->stage + 12);
    h->count = get32(c->stage + 16);
    h->epoch = get32(c->stage + 20);
    h->base = get16(c->stage + 24);
    h->ok = c->stage[26];
    h->gen[CS_PROJECT] = c->stage[27];
    h->gen[CS_GLOBAL] = c->stage[28];
    h->bepoch = get32(c->stage + 32);
    if (map)
        copy(map, c->stage + 36, COLD_MAP);
    return 1;
}

/* a header to area a: copy seq & 1, so the copy before it stays */
static int head_write(struct cold *c, const struct ext_io *io, unsigned a, const struct head *h,
                      const unsigned char *map)
{
    head_put(c->stage, h, map);
    return io->write(io->ctx, area_at(c, a) + (h->seq & 1), c->stage) ? -1 : 0;
}

/* both copies zeroed: area a has no header */
static int head_kill(struct cold *c, const struct ext_io *io, unsigned a)
{
    zero(c->stage, COLD_SECTOR);
    return io->write(io->ctx, area_at(c, a), c->stage) || io->write(io->ctx, area_at(c, a) + 1, c->stage) ? -1 : 0;
}

/* the working header from c, as the next copy */
static int work_write(struct cold *c, const struct ext_io *io)
{
    struct head h;
    h.seq = ++c->seq;
    h.id = c->id;
    h.count = c->count;
    h.epoch = c->epoch;
    h.base = c->base;
    h.bepoch = c->bepoch;
    h.ok = c->ok;
    h.gen[CS_PROJECT] = c->l.gen[CS_PROJECT];
    h.gen[CS_GLOBAL] = c->l.gen[CS_GLOBAL];
    if (head_write(c, io, c->work, &h, c->map))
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

/* ---- data sectors ---- */

static int foot_ok(const unsigned char *p, unsigned d, unsigned epoch)
{
    return get16(p + 500) == FOOT && get16(p + 502) == d && get32(p + 504) == epoch &&
           get32(p + 508) == ext_crc32(p, 508);
}

static void foot_put(unsigned char *p, unsigned d, unsigned epoch)
{
    put16(p + 500, FOOT);
    put16(p + 502, d);
    put32(p + 504, epoch);
    put32(p + 508, ext_crc32(p, 508));
}

/* data sector d of area a under epoch into c->stage: 0, or zeros when its
 * footer fails (counted); -1 the device failed */
static int data_read(struct cold *c, const struct ext_io *io, unsigned a, unsigned d, unsigned epoch)
{
    if (io->read(io->ctx, area_at(c, a) + COLD_HDR + d, c->stage))
        return -1;
    if (!foot_ok(c->stage, d, epoch)) {
        c->bad++;
        zero(c->stage, COLD_PAY);
    }
    return 0;
}

static int data_write(struct cold *c, const struct ext_io *io, unsigned a, unsigned d, unsigned epoch)
{
    foot_put(c->stage, d, epoch);
    return io->write(io->ctx, area_at(c, a) + COLD_HDR + d, c->stage) ? -1 : 0;
}

/* data sector d as the live project sees it, into c->stage */
static int live_read(struct cold *c, const struct ext_io *io, unsigned d)
{
    if (bit(c->map, d))
        return data_read(c, io, c->work, d, c->epoch);
    if (c->base != COLD_NOBASE && c->ok >> scope_of(d) & 1)
        return data_read(c, io, c->base, d, c->bepoch);
    zero(c->stage, COLD_PAY);
    return 0;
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
 * slot is the base when its header carries the stamp, nothing is copied.
 * A scope whose generation the slot's header does not share reads 0 */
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
        r = head_read(c, io, slot, &h, 0);
    if (r > 0 && h.id == id && h.count == count) {
        c->base = slot;
        c->bepoch = h.epoch;
        for (k = 0; k < CS_N; k++)
            if (h.gen[k] == c->l.gen[k])
                c->ok |= 1 << k;
    }
    if (work_begin(c, io) || r < 0)
        return EXT_FAILED;
    return c->base != COLD_NOBASE ? EXT_LOADED : EXT_DEFAULTS;
}

/* The boot: the working area beside the state slot stock loaded (from)
 * when its header carries the stamp; its mapped sectors go to the working
 * area of this power-on (work), then its header, the base kept while the
 * base's header still carries the stamp. EXT_DEFAULTS when from has no such
 * header: the caller tries the other, then cold_new or cold_load */
int cold_boot(struct cold *c, const struct ext_io *io, unsigned from, unsigned work, unsigned id, unsigned count)
{
    struct head h, b;
    unsigned d, k, drop = 0;
    int r;
    if (!id)
        return EXT_DEFAULTS;
    r = head_read(c, io, from, &h, c->map);
    if (r < 0)
        return EXT_FAILED;
    if (!r || h.id != id || h.count != count) {
        zero(c->map, sizeof c->map);
        return EXT_DEFAULTS;
    }
    c->id = id;
    c->count = count;
    c->epoch = h.epoch;
    c->base = h.base;
    c->bepoch = h.bepoch;
    c->ok = h.ok;
    for (k = 0; k < CS_N; k++)
        if (h.gen[k] != c->l.gen[k])
            drop |= 1 << k, c->ok &= ~(1 << k);   /* a repack since: that scope at defaults */
    if (c->base != COLD_NOBASE) {
        r = c->base < COLD_SLOTS ? head_read(c, io, c->base, &b, 0) : 0;
        if (r < 0)
            return EXT_FAILED;
        if (!r || b.id != id || b.count != count || b.epoch != c->bepoch)
            c->base = COLD_NOBASE, c->ok = 0;
    }
    for (d = 0; d < COLD_DATA; d++)
        if (bit(c->map, d) && (drop >> scope_of(d) & 1 || !used(c, d)))
            c->map[d >> 3] &= ~(1 << (d & 7));
    c->work = work;
    if (from != work) {
        if (head_kill(c, io, work))
            return EXT_FAILED;
        for (d = 0; d < COLD_DATA; d++) {
            if (!bit(c->map, d))
                continue;
            if (io->read(io->ctx, area_at(c, from) + COLD_HDR + d, c->stage) ||
                io->write(io->ctx, area_at(c, work) + COLD_HDR + d, c->stage))
                return EXT_FAILED;
        }
    }
    return work_begin(c, io) ? EXT_FAILED : EXT_LOADED;
}

/* A save of the live project into slot under the stamp (id, count) it gets.
 * Into the base: the mapped sectors (and a scope's every sector when the
 * base's is another layout's) over the base's, then the slot's header.
 * Elsewhere: the slot's header zeroed, every sector the layout uses
 * written under a new epoch, then its header, and the slot becomes the
 * base. Then nothing is mapped. A failure leaves the working area as it
 * was (the slot may then hold no cold data). */
int cold_save(struct cold *c, const struct ext_io *io, unsigned slot, unsigned id, unsigned count, unsigned epoch)
{
    struct head h;
    unsigned d, home = slot == c->base, ep = home ? c->bepoch : epoch;
    c->copied = 0;
    if (slot >= COLD_SLOTS)
        return -1;
    if (!home && head_kill(c, io, slot))
        return -1;
    for (d = 0; d < COLD_DATA; d++) {
        if (!used(c, d) || (home && !bit(c->map, d) && c->ok >> scope_of(d) & 1))
            continue;
        if (live_read(c, io, d) || data_write(c, io, slot, d, ep))
            return -1;
        c->copied++;
    }
    h.seq = 0;
    if (home && head_read(c, io, slot, &h, 0) < 0)
        return -1;
    h.seq++;
    h.id = id;
    h.count = count;
    h.epoch = ep;
    h.base = COLD_NOBASE;
    h.bepoch = 0;
    h.ok = 0;
    h.gen[CS_PROJECT] = c->l.gen[CS_PROJECT];
    h.gen[CS_GLOBAL] = c->l.gen[CS_GLOBAL];
    if (head_write(c, io, slot, &h, 0))
        return -1;
    c->id = id;
    c->count = count;
    c->base = slot;
    c->bepoch = ep;
    c->ok = (1 << CS_N) - 1;
    zero(c->map, sizeof c->map);
    return work_write(c, io);
}

/* PASTE PROJECT: slot from's cold data to slot to when from's header
 * carries the copied image's stamp (id, count), every sector the layout
 * uses, to's header zeroed first and written last; otherwise to has none.
 * When to is the live project's base, its sectors move into the working
 * area first (each mapped), so the live project keeps reading them */
int cold_paste(struct cold *c, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count)
{
    struct head h;
    unsigned d;
    int r = 0;
    if (to >= COLD_SLOTS)
        return -1;
    if (c->live && to == c->base) {
        for (d = 0; d < COLD_DATA; d++) {
            if (!used(c, d) || bit(c->map, d))
                continue;
            if (live_read(c, io, d) || data_write(c, io, c->work, d, c->epoch))
                return -1;
            set(c->map, d);
        }
        c->base = COLD_NOBASE;
        c->ok = 0;
        if (work_write(c, io))
            return -1;
    }
    if (from < COLD_SLOTS && from != to && id)
        r = head_read(c, io, from, &h, 0);
    if (r < 0 || (from != to && head_kill(c, io, to)))
        return -1;
    if (r == 0 || h.id != id || h.count != count)
        return 0;
    for (d = 0; d < COLD_DATA; d++)
        if (used(c, d) && (io->read(io->ctx, area_at(c, from) + COLD_HDR + d, c->stage) ||
                           io->write(io->ctx, area_at(c, to) + COLD_HDR + d, c->stage)))
            return -1;
    h.seq = 0;
    return head_write(c, io, to, &h, 0);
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
        if (data_write(c, io, c->work, d, c->epoch))
            break;
        if (!bit(c->map, d)) {
            set(c->map, d);
            if (work_write(c, io)) {
                c->map[d >> 3] &= ~(1 << (d & 7));
                break;
            }
        }
        i += k;
    }
    return (int)i;
}

/* Area a (0..COLD_AREAS - 1) zeroed, its headers first, then every data
 * sector (a test's cleanup: nothing reads it as a project's again). The
 * live project's base or working area cleared: it reads and writes no
 * cold data until the next load */
int cold_clear(struct cold *c, const struct ext_io *io, unsigned a)
{
    unsigned d;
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
    for (d = 0; d < COLD_DATA; d++)                     /* c->stage is zeros from head_kill */
        if (io->write(io->ctx, area_at(c, a) + COLD_HDR + d, c->stage))
            return -1;
    return 0;
}
