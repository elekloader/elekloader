/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2: per-step fields, with no firmware address (stepx.h). A per-step
 * field is an xtrack field of 64 entries, one a step; core moves step s's
 * entry of every such field wherever stock moves step s (stepxio.c). A
 * step's entries travel together as a snapshot: the fields' bits back to
 * back in the table's order, the first bit the top bit of byte 0. */
#include "stepx.h"
#include "ext.h"


static void zero(unsigned char *p, unsigned n)
{
    while (n--)
        *p++ = 0;
}

static void copy(unsigned char *d, const unsigned char *s, unsigned n)
{
    while (n--)
        *d++ = *s++;
}

static void move(unsigned char *d, const unsigned char *s, unsigned n)
{
    if (d < s)
        copy(d, s, n);
    else
        while (n--)
            d[n] = s[n];
}

int stepx_setup(struct stepx *x, const unsigned *table)
{
    const unsigned *t;
    unsigned bits = 0;
    x->table = table;
    x->n = 0;
    x->dropped = 0;
    for (t = table; t && *t; t += 2)
        bits += t[0];
    if (bits > 8 * STEPX_MAX)
        bits = 0;
    x->bits = bits;
    x->bytes = (bits + 7) / 8;
    x->size = (4 + x->bytes + 3) & ~3u;
    x->cap = bits ? STEPX_POOL / x->size : 0;
    return bits != 0;
}

int stepx_take(const struct stepx *x, const unsigned char *rec, unsigned step, unsigned char *snap)
{
    const unsigned *t;
    unsigned o = 0, w, v, any = 0;
    zero(snap, x->bytes);
    if (!rec || step >= STEPX_STEPS)
        return 0;
    for (t = x->table; t && *t && x->bits; t += 2) {
        w = t[0];
        while (w) {                     /* in pieces of 32 bits: ext_get's widest */
            unsigned p = w > 32 ? 32 : w, at = t[1] + step * t[0] + (t[0] - w);
            v = ext_get(rec, at, p);
            any |= v;
            ext_put(snap, o, p, v);
            o += p;
            w -= p;
        }
    }
    return any != 0;
}

void stepx_give(const struct stepx *x, unsigned char *rec, unsigned step, const unsigned char *snap)
{
    const unsigned *t;
    unsigned o = 0, w;
    if (!rec || step >= STEPX_STEPS)
        return;
    for (t = x->table; t && *t && x->bits; t += 2) {
        w = t[0];
        while (w) {
            unsigned p = w > 32 ? 32 : w, at = t[1] + step * t[0] + (t[0] - w);
            ext_put(rec, at, p, ext_get(snap, o, p));
            o += p;
            w -= p;
        }
    }
}

void stepx_touch(const struct stepx *x, unsigned char *rec, unsigned step,
                 void (*touch)(const unsigned char *, unsigned))
{
    const unsigned *t;
    unsigned a;
    for (t = x->table; t && *t && x->bits; t += 2) {
        a = t[1] + step * t[0];
        touch(rec + a / 8, (a % 8 + t[0] + 7) / 8);
    }
}

int stepx_same(const struct stepx *x, const unsigned char *a, const unsigned char *b)
{
    unsigned i;
    for (i = 0; i < x->bytes; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

int stepx_zero(const struct stepx *x, const unsigned char *snap)
{
    unsigned i;
    for (i = 0; i < x->bytes; i++)
        if (snap[i])
            return 0;
    return 1;
}

/* ---- (0.38) the data gate's map ---- */

int stepx_any(const struct stepx *x, const unsigned char *rec)
{
    const unsigned *t;
    unsigned a, b;
    if (!rec)
        return 0;
    for (t = x->table; t && *t && x->bits; t += 2)
        for (a = t[1] / 8, b = (t[1] + STEPX_STEPS * t[0] + 7) / 8; a < b; a++)
            if (rec[a])
                return 1;
    return 0;
}

void stepx_map_set(struct stepx_map *m, unsigned i)
{
    unsigned w = 1u << (i & 31);
    if (i >= m->n || m->bits[i >> 5] & w)
        return;
    m->bits[i >> 5] |= w;
    m->count++;
}

int stepx_map_has(const struct stepx_map *m, unsigned i)
{
    return i < m->n && m->bits[i >> 5] >> (i & 31) & 1;
}

void stepx_map_dirty(struct stepx_map *m, unsigned i)
{
    if (stepx_map_has(m, i))
        m->dirty[i >> 5] |= 1u << (i & 31);
}

void stepx_map_check(struct stepx_map *m, const struct stepx *x, unsigned i, const unsigned char *rec)
{
    unsigned w = 1u << (i & 31);
    if (i >= m->n)
        return;
    m->dirty[i >> 5] &= ~w;
    if (stepx_any(x, rec))
        stepx_map_set(m, i);
    else if (m->bits[i >> 5] & w) {
        m->bits[i >> 5] &= ~w;
        m->count--;
    }
}

void stepx_map_settle(struct stepx_map *m, const struct stepx *x, const unsigned char *(*rec_of)(unsigned))
{
    unsigned k, b, d;
    for (k = 0; k < (m->n + 31) / 32; k++)
        for (d = m->dirty[k]; d; d &= d - 1) {
            b = (unsigned)__builtin_ctz(d);
            stepx_map_check(m, x, 32 * k + b, rec_of(32 * k + b));
        }
}

/* ---- the side store: entries {key, snapshot} sorted by key ---- */

static unsigned char *ent(const struct stepx *x, unsigned i)
{
    return (unsigned char *)x->pool + i * x->size;
}

static unsigned key_of(const struct stepx *x, unsigned i)
{
    const unsigned char *e = ent(x, i);
    return (unsigned)e[0] << 24 | (unsigned)e[1] << 16 | (unsigned)e[2] << 8 | e[3];
}

/* the first entry whose key is at or past key */
static unsigned lower(const struct stepx *x, unsigned key)
{
    unsigned lo = 0, hi = x->n, m;
    while (lo < hi) {
        m = (lo + hi) / 2;
        if (key_of(x, m) < key)
            lo = m + 1;
        else
            hi = m;
    }
    return lo;
}

int stepx_side_get(const struct stepx *x, unsigned key, unsigned char *snap)
{
    unsigned i = lower(x, key);
    if (i < x->n && key_of(x, i) == key) {
        copy(snap, ent(x, i) + 4, x->bytes);
        return 1;
    }
    zero(snap, x->bytes);
    return 0;
}

void stepx_side_put(struct stepx *x, unsigned key, const unsigned char *snap)
{
    unsigned i = lower(x, key);
    unsigned char *e;
    int held = i < x->n && key_of(x, i) == key;
    if (!x->bits)
        return;
    if (stepx_zero(x, snap)) {
        if (held) {
            move(ent(x, i), ent(x, i + 1), (x->n - i - 1) * x->size);
            x->n--;
        }
        return;
    }
    if (!held) {
        if (x->n >= x->cap) {
            x->dropped++;
            return;
        }
        move(ent(x, i + 1), ent(x, i), (x->n - i) * x->size);
        x->n++;
    }
    e = ent(x, i);
    e[0] = key >> 24, e[1] = key >> 16, e[2] = key >> 8, e[3] = key;
    copy(e + 4, snap, x->bytes);
}

/* does the side store hold an entry under key? */
static int side_has(const struct stepx *x, unsigned key)
{
    unsigned i;
    if (!x->n)
        return 0;
    i = lower(x, key);
    return i < x->n && key_of(x, i) == key;
}

void stepx_side_drop(struct stepx *x, unsigned a, unsigned b)
{
    unsigned i, j;
    if (b <= a || !x->n)
        return;
    i = lower(x, a);
    j = lower(x, b);
    if (j > i) {
        move(ent(x, i), ent(x, j), (x->n - j) * x->size);
        x->n -= j - i;
    }
}

/* after a copy of n bytes from src to dst (memmove's meaning, so overlap
 * too): dst's entries are src's, moved; src's outside dst stay. The moved
 * ones go through tmp first. rec: a step record's bytes (an entry moves only
 * with its record copied whole) */
void stepx_side_copy(struct stepx *x, unsigned dst, unsigned src, unsigned n, unsigned rec)
{
    unsigned i, lo, hi, k, m = 0;
    unsigned char *e;
    if (!x->bits || dst == src || !n)
        return;
    lo = lower(x, src);
    hi = lower(x, src + n);
    for (i = lo; i < hi; i++) {
        k = key_of(x, i);
        if (k + rec > src + n)
            continue;
        e = x->tmp + m * x->size;
        k += dst - src;
        copy(e, ent(x, i), x->size);
        e[0] = k >> 24, e[1] = k >> 16, e[2] = k >> 8, e[3] = k;
        m++;
    }
    stepx_side_drop(x, dst, dst + n);
    for (i = 0; i < m; i++) {
        e = x->tmp + i * x->size;
        stepx_side_put(x, (unsigned)e[0] << 24 | (unsigned)e[1] << 16 | (unsigned)e[2] << 8 | e[3], e + 4);
    }
}

/* ---- the walk over stock's moves ---- */

/* the side store's keys in [a, b) of the live range go */
static void side_unlive(struct stepx *x, const struct stepx_env *e, unsigned a, unsigned b)
{
    unsigned was;
    if (a < e->lo)
        a = e->lo;
    if (b > e->hi)
        b = e->hi;
    if (a < b) {
        was = e->mask();
        stepx_side_drop(x, a, b);
        e->unmask(was);
    }
}

void stepx_copy(struct stepx *x, const struct stepx_env *e, unsigned dst, unsigned src, unsigned n)
{
    unsigned char snap[STEPX_MAX];
    unsigned at, from, delta = dst - src, was;
    int g, gs, g0, g1, step;
    if (!x->bits || dst == src || n < e->rec)
        return;
    /* places outside the live range: the side store's own entries move */
    was = e->mask();
    stepx_side_copy(x, dst, src, n, e->rec);
    e->unmask(was);
    side_unlive(x, e, dst, dst + n);
    /* live steps copied whole to places outside: their snapshots there */
    if (e->span(src, src + n, &g0, &g1))
        for (g = g0; g < g1; g++) {
            if (e->carries(g, src, n)) {        /* the whole object: its handle takes its records */
                e->named(g);
                g = (g / e->object + 1) * e->object - 1;
                continue;
            }
            at = e->addr(g);
            if (at + e->rec > src + n)
                break;
            if (e->none(g)) {                   /* an empty object: nothing to keep from it */
                g = (g / e->object + 1) * e->object - 1;
                continue;
            }
            if (e->live(at + delta) >= 0)
                continue;
            was = e->mask();
            if (e->take(g, snap))
                stepx_side_put(x, at + delta, snap);
            e->unmask(was);
        }
    /* live steps a whole record landed on, in the copy's direction, so an
     * overlapping copy reads each step before it is written */
    if (e->span(dst, dst + n, &g0, &g1)) {
        step = dst > src ? -1 : 1;
        for (g = step > 0 ? g0 : g1 - 1; step > 0 ? g < g1 : g >= g0; g += step) {
            if (e->carries(g, dst, n)) {
                if (g % e->object == 0 || g == g1 - 1)
                    e->named(g);                /* the handle that landed is shared with its source */
                continue;
            }
            at = e->addr(g);
            if (at + e->rec > dst + n)
                continue;
            from = at - delta;
            if (e->none(g)) {                   /* an empty target takes nothing from an empty source */
                gs = e->live(from);
                if (gs >= 0 ? e->none(gs) : !side_has(x, from))
                    continue;
            }
            was = e->mask();
            if ((gs = e->live(from)) >= 0)
                e->take(gs, snap);
            else
                stepx_side_get(x, from, snap);
            if (!e->give(g, snap))
                x->dropped++;
            e->unmask(was);
        }
    }
}

void stepx_drop(struct stepx *x, const struct stepx_env *e, unsigned a, unsigned n)
{
    unsigned char zero[STEPX_MAX];
    unsigned was;
    int g, g0, g1, i;
    if (!x->bits || !n)
        return;
    for (i = 0; i < STEPX_MAX; i++)
        zero[i] = 0;
    was = e->mask();
    stepx_side_drop(x, a, a + n);
    e->unmask(was);
    if (e->span(a, a + n, &g0, &g1))
        for (g = g0; g < g1; g++) {
            if (e->carries(g, a, n)) {
                g = (g / e->object + 1) * e->object - 1;
                continue;
            }
            if (e->addr(g) + e->rec > a + n)
                break;
            if (e->none(g)) {                   /* an empty object: its entries are 0 already */
                g = (g / e->object + 1) * e->object - 1;
                continue;
            }
            was = e->mask();
            if (!e->give(g, zero))
                x->dropped++;
            e->unmask(was);
        }
}
