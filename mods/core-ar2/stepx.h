/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2: per-step fields (stepx.c), with no firmware address: a step's
 * values of every per-step field packed into a snapshot, and the side store
 * that keeps the snapshots of steps outside the live patterns (the
 * clipboards, the undo buffers, a trig shift's temporaries, a trig copy's
 * list). The glue (stepxio.c) gives it the track records and the sites. */
#ifndef CORE_AR2_STEPX_H
#define CORE_AR2_STEPX_H

#define STEPX_STEPS 64
#define STEPX_MAX 20                    /* a snapshot's bytes at most: 2 MiB / (1703 x 64) is 19.2 */
#define STEPX_POOL 16384                /* the side store's bytes */

/* the linker's table: {bits, offset} for each per-step field, offset the bit
 * of step 0's entry in the track record, step s's at offset + s x bits;
 * ended by bits 0 */
struct stepx {
    const unsigned *table;
    unsigned bits;                      /* a snapshot's bits, all fields; 0: no per-step field */
    unsigned bytes;                     /* its bytes */
    unsigned size;                      /* a side entry's bytes: key and snapshot, rounded to 4 */
    unsigned cap;                       /* side entries at most */
    unsigned n;                         /* side entries held, sorted by key */
    unsigned dropped;                   /* snapshots a full side store lost */
    unsigned char pool[STEPX_POOL];
    unsigned char tmp[STEPX_POOL];      /* a copy's moved entries */
};

/* 0: the table is past STEPX_MAX (the build refuses it): no per-step field */
int stepx_setup(struct stepx *x, const unsigned *table);

/* a step's values: from a track record (0: none, all zero) into a snapshot,
 * and from a snapshot into a track record; nonzero when any bit is set */
int stepx_take(const struct stepx *x, const unsigned char *rec, unsigned step, unsigned char *snap);
void stepx_give(const struct stepx *x, unsigned char *rec, unsigned step, const unsigned char *snap);
/* each field's bytes of step s in rec, to touch (the sectors to write) */
void stepx_touch(const struct stepx *x, unsigned char *rec, unsigned step,
                 void (*touch)(const unsigned char *, unsigned));
int stepx_same(const struct stepx *x, const unsigned char *a, const unsigned char *b);
int stepx_zero(const struct stepx *x, const unsigned char *snap);

/* the side store, keyed by a step record's address (or a trig copy's key):
 * get gives 0 and a zero snapshot for a key it holds none for; put of a
 * zero snapshot removes the key; a put with no room is dropped and counted */
int stepx_side_get(const struct stepx *x, unsigned key, unsigned char *snap);
void stepx_side_put(struct stepx *x, unsigned key, const unsigned char *snap);
void stepx_side_drop(struct stepx *x, unsigned a, unsigned b);       /* keys in [a, b) */
/* the entries whose key k is in [src, src + n) with k + 88 <= src + n (a step
 * record copied whole) as keys k + dst - src, replacing [dst, dst + n)'s */
void stepx_side_copy(struct stepx *x, unsigned dst, unsigned src, unsigned n, unsigned rec);

/* (0.38) does a track record hold any per-step field's bit? Tests every
 * byte the fields' entries touch (a byte a field shares with its neighbour
 * counts too, so it may say yes for a record with no step data, never no
 * for one with some); 0 for no record */
int stepx_any(const struct stepx *x, const unsigned char *rec);

/* (0.38) the data gate's map: a bit per track record that may hold step
 * data, set before such data is written and cleared only by a check that
 * finds none (stepx_any); count the bits set. n records, words of
 * (n + 31) / 32 in bits and dirty */
struct stepx_map {
    unsigned *bits;                     /* may hold data */
    unsigned *dirty;                    /* may have lost it since: check again */
    unsigned n, count;
};
void stepx_map_set(struct stepx_map *m, unsigned i);
int stepx_map_has(const struct stepx_map *m, unsigned i);
void stepx_map_dirty(struct stepx_map *m, unsigned i);
/* record i is rec: set its bit if it holds data, clear it if not */
void stepx_map_check(struct stepx_map *m, const struct stepx *x, unsigned i, const unsigned char *rec);
/* check every dirty record (rec_of gives record i's bytes) */
void stepx_map_settle(struct stepx_map *m, const struct stepx *x, const unsigned char *(*rec_of)(unsigned));

/* the walk over stock's moves (stepxio.c gives the Rytm's side; the host
 * test a model's): steps are numbered g, a live step's record at addr(g)
 * and rec bytes long; span gives the live steps whose records start in
 * [a, b); carries says a copy or clear of [a, a + n) takes step g's whole
 * pattern object, handle and all (its records go by the handle); take and
 * give read and set a live step's entries (give 0: dropped, no record
 * left); mask and unmask keep the audio interrupt out of each piece. The
 * live steps' records lie in [lo, hi), where the side store keeps none. */
struct stepx_env {
    int (*span)(unsigned a, unsigned b, int *g0, int *g1);
    int (*live)(unsigned addr);
    unsigned (*addr)(int g);
    int (*carries)(int g, unsigned a, unsigned n);
    int (*take)(int g, unsigned char *snap);
    int (*give)(int g, const unsigned char *snap);
    void (*named)(int g);               /* step g's object was copied whole: its records are shared now */
    int (*none)(int g);                 /* step g's object has no records (all its entries 0): cheap,
                                         * so that clears and copies of empty patterns skip their steps */
    unsigned (*mask)(void);
    void (*unmask)(unsigned was);
    unsigned rec, object, lo, hi;       /* a step record's bytes, steps an object, the live range */
};

/* memcpy (dst, src, n), after the copy (memmove's meaning) */
void stepx_copy(struct stepx *x, const struct stepx_env *e, unsigned dst, unsigned src, unsigned n);
/* memset, a block given out, a track's or a step's clear: [a, a + n)'s entries go */
void stepx_drop(struct stepx *x, const struct stepx_env *e, unsigned a, unsigned n);

#endif
