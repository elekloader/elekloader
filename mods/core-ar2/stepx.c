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
