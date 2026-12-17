/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's per-step fields (mods/core-ar2/stepx.c) on a computer: a step's
 * snapshot taken from and given to a track record, for fields of several
 * widths (1 to 63 bits); the side store's put, get, drop and copy, against
 * a model of what a memmove of step records does to them, apart and
 * overlapping, both ways; a full store dropping and counting.
 * tests/test_core_ar2_stepx.py builds and runs it: "ok NAME" or
 * "FAIL NAME: why" each. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../mods/core-ar2/stepx.h"
#include "../mods/core-ar2/ext.h"

static int fails;

static void check(int ok, const char *name, const char *why)
{
    if (ok)
        printf("ok %s\n", name);
    else {
        printf("FAIL %s: %s\n", name, why);
        fails++;
    }
}

static struct stepx X;

/* fields: 3 bits at 0, 63 bits after, 8 bits after that, 1 bit last */
static const unsigned table[] = {3, 5, 63, 5 + 3 * 64, 8, 5 + 3 * 64 + 63 * 64, 1, 5 + 3 * 64 + 63 * 64 + 8 * 64, 0};

static unsigned long long val(unsigned f, unsigned s)
{
    unsigned long long v = (unsigned long long)(s * 2654435761u + f * 40503u) * 0x9e3779b97f4a7c15ull;
    unsigned w = table[2 * f];
    return w == 64 ? v : v & ((1ull << w) - 1);
}

static void put_field(unsigned char *rec, unsigned f, unsigned s, unsigned long long v)
{
    unsigned w = table[2 * f], o = table[2 * f + 1] + s * w;
    if (w > 32) {
        ext_put(rec, o, w - 32, (unsigned)(v >> 32));
        ext_put(rec, o + w - 32, 32, (unsigned)v);
    } else
        ext_put(rec, o, w, (unsigned)v);
}

static unsigned long long get_field(const unsigned char *rec, unsigned f, unsigned s)
{
    unsigned w = table[2 * f], o = table[2 * f + 1] + s * w;
    if (w > 32)
        return (unsigned long long)ext_get(rec, o, w - 32) << 32 | ext_get(rec, o + w - 32, 32);
    return ext_get(rec, o, w);
}

static void snapshots(void)
{
    unsigned char a[2000], b[2000], snap[STEPX_MAX];
    unsigned f, s, ok = 1;
    memset(a, 0, sizeof a);
    memset(b, 0xa5, sizeof b);
    for (s = 0; s < 64; s++)
        for (f = 0; f < 4; f++)
            put_field(a, f, s, val(f, s));
    check(X.bits == 75 && X.bytes == 10, "setup", "75 bits, 10 bytes");
    /* each step's snapshot into b at step 63 - s: every field moved, the bits around kept */
    for (s = 0; s < 64; s++) {
        stepx_take(&X, a, s, snap);
        stepx_give(&X, b, 63 - s, snap);
    }
    for (s = 0; s < 64; s++)
        for (f = 0; f < 4; f++)
            if (get_field(b, f, 63 - s) != val(f, s))
                ok = 0;
    check(ok, "take-give", "every field's entry moved to the mirrored step");
    check(ext_get(b, 0, 5) == ext_get((unsigned char[]){0xa5}, 0, 5), "bits-kept", "bits before the first field");
    check(stepx_take(&X, 0, 3, snap) == 0 && stepx_zero(&X, snap), "no-record", "a missing record reads zero");
    memset(a, 0, sizeof a);
    check(stepx_take(&X, a, 7, snap) == 0, "zero-step", "an empty step says none");
    put_field(a, 3, 7, 1);
    check(stepx_take(&X, a, 7, snap) == 1, "one-bit", "the last field's one bit counts");
}

/* the model: keys (step record addresses) -> snapshot byte 0 */
#define SPACE 4000
static int model[SPACE];

static void side_load(void)
{
    unsigned char snap[STEPX_MAX];
    unsigned k;
    stepx_side_drop(&X, 0, 0xffffffffu);
    memset(model, 0, sizeof model);
    for (k = 0; k < SPACE; k += 88)
        if (k / 88 % 3) {
            memset(snap, 0, sizeof snap);
            snap[0] = (unsigned char)(k / 88 + 1);
            snap[9] = 0x5a;
            stepx_side_put(&X, 1000000 + k, snap);
            model[k] = snap[0];
        }
}

static int side_matches(void)
{
    unsigned char snap[STEPX_MAX];
    unsigned k;
    for (k = 0; k < SPACE; k++) {
        int got = stepx_side_get(&X, 1000000 + k, snap) ? snap[0] : 0;
        if (got != model[k] || (got && snap[9] != 0x5a))
            return 0;
    }
    return 1;
}

static void model_copy(unsigned dst, unsigned src, unsigned n)
{
    int tmp[SPACE];
    unsigned k;
    memset(tmp, 0, sizeof tmp);
    for (k = src; k < src + n && k < SPACE; k++)
        if (k + 88 <= src + n)
            tmp[k - src] = model[k];
    for (k = dst; k < dst + n && k < SPACE; k++)
        model[k] = tmp[k - dst];
}

static void side(void)
{
    static const unsigned cases[][3] = {
        {2200, 0, 880},       /* apart, forward */
        {0, 2200, 880},       /* apart, back */
        {88, 0, 1760},        /* overlapping, one record forward (a trig shift) */
        {0, 88, 1760},        /* overlapping, one record back */
        {440, 0, 1760},       /* overlapping, five records */
        {44, 0, 880},         /* not on a record's boundary: dst's keys are src's shifted */
        {0, 44, 900},         /* a record cut at the end: it does not move */
        {1000, 1000, 500},    /* onto itself: nothing */
    };
    char name[64];
    unsigned i;
    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        side_load();
        stepx_side_copy(&X, 1000000 + cases[i][0], 1000000 + cases[i][1], cases[i][2], 88);
        if (cases[i][0] != cases[i][1])
            model_copy(cases[i][0], cases[i][1], cases[i][2]);
        snprintf(name, sizeof name, "side-copy-%u-%u-%u", cases[i][0], cases[i][1], cases[i][2]);
        check(side_matches(), name, "the store's entries differ from a memmove's");
    }
    side_load();
    stepx_side_drop(&X, 1000000 + 100, 1000000 + 1000);
    {
        unsigned k;
        for (k = 100; k < 1000; k++)
            model[k] = 0;
    }
    check(side_matches(), "side-drop", "drop [100, 1000)");
    side_load();
    {
        unsigned char z[STEPX_MAX];
        memset(z, 0, sizeof z);
        stepx_side_put(&X, 1000000 + 88, z);
        model[88] = 0;
    }
    check(side_matches(), "side-put-zero", "a zero snapshot removes its key");
}

static void full(void)
{
    unsigned char snap[STEPX_MAX];
    unsigned k, cap = X.cap;
    stepx_side_drop(&X, 0, 0xffffffffu);
    X.dropped = 0;
    memset(snap, 0, sizeof snap);
    snap[1] = 1;
    for (k = 0; k < cap + 5; k++)
        stepx_side_put(&X, k * 88, snap);
    check(X.n == cap && X.dropped == 5, "side-full", "a full store drops and counts");
    stepx_side_put(&X, 0, snap);
    check(X.dropped == 5, "side-full-replace", "a held key is replaced without room");
}

static void too_wide(void)
{
    static const unsigned wide[] = {63, 0, 63, 4032, 63, 8064, 0};
    struct stepx *y = malloc(sizeof *y);
    check(stepx_setup(y, wide) == 0 && y->cap == 0, "too-wide", "past STEPX_MAX bits: no per-step field");
    free(y);
}


/* ---- the walk, on a model of the Rytm's pattern objects ----
 * Memory M holds 3 live pattern objects (2 tracks x 64 step records of 88
 * bytes, then the handle), a heap area of step records (a clipboard, an
 * undo buffer) and one object-shaped slot (a pattern copied whole). Each
 * step record's first 4 bytes are an id; the truth is the snapshot each id
 * was given. Records live in a pool under handles, shared until written,
 * as extio.c's are. After each memmove or memset of M (and stepx_copy or
 * stepx_drop), every live step must read its id's snapshot, and every heap
 * record the side store's. */
#define OBJ_STEPS 128
#define OBJ_SIZE (OBJ_STEPS * 88 + 8)
#define HOME (OBJ_STEPS * 88)
#define LIVE 0x10000u
#define NOBJ 3
#define HEAP 0x40000u                           /* step records */
#define HEAP_RECS 200
#define SLOT 0x60000u                           /* one object */
#define MSIZE 0x70000u
#define HANDLES 6000
#define RECB 1200

static unsigned char M[MSIZE];
static unsigned char pool[HANDLES][2][RECB];
static unsigned char truth[4000][STEPX_MAX];
static unsigned ids = 1, handles = 1;
static unsigned char mshared[HANDLES];          /* as of the last scan, and marks since (extio.c's) */

static unsigned rd32(unsigned a)
{
    return (unsigned)M[a] << 24 | (unsigned)M[a + 1] << 16 | (unsigned)M[a + 2] << 8 | M[a + 3];
}

static void wr32(unsigned a, unsigned v)
{
    M[a] = v >> 24, M[a + 1] = v >> 16, M[a + 2] = v >> 8, M[a + 3] = v;
}

static unsigned m_addr(int g)
{
    return LIVE + OBJ_SIZE * (unsigned)(g / OBJ_STEPS) + 88 * (unsigned)(g % OBJ_STEPS);
}

static int m_live(unsigned a)
{
    unsigned o;
    if (a < LIVE || a >= LIVE + OBJ_SIZE * NOBJ)
        return -1;
    o = (a - LIVE) % OBJ_SIZE;
    if (o >= HOME || o % 88)
        return -1;
    return (int)((a - LIVE) / OBJ_SIZE * OBJ_STEPS + o / 88);
}

static int m_span(unsigned a, unsigned b, int *g0, int *g1)
{
    int g;
    *g0 = *g1 = -1;
    for (g = 0; g < NOBJ * OBJ_STEPS; g++)
        if (m_addr(g) >= a && m_addr(g) < b) {
            if (*g0 < 0)
                *g0 = g;
            *g1 = g + 1;
        }
    return *g0 >= 0;
}

static unsigned home_of(int g)
{
    return LIVE + OBJ_SIZE * (unsigned)(g / OBJ_STEPS) + HOME;
}

static int m_carries(int g, unsigned a, unsigned n)
{
    return home_of(g) >= a && home_of(g) < a + n;
}

static int named(unsigned h)
{
    int k, c = 0;
    for (k = 0; k < NOBJ; k++)
        c += rd32(LIVE + OBJ_SIZE * k + HOME) == h;
    return c + (rd32(SLOT + HOME) == h);
}

static int m_take(int g, unsigned char *snap)
{
    unsigned h = rd32(home_of(g));
    return stepx_take(&X, h ? pool[h][g % OBJ_STEPS / 64] : 0, g % 64, snap);
}

static int m_give(int g, const unsigned char *snap)
{
    unsigned char cur[STEPX_MAX];
    unsigned h = rd32(home_of(g)), n;
    m_take(g, cur);
    if (stepx_same(&X, cur, snap))
        return 1;
    if (!h || mshared[h]) {                     /* copy on write */
        if (handles >= HANDLES)
            return 0;
        n = handles++;
        if (h)
            memcpy(pool[n], pool[h], sizeof pool[n]);
        wr32(home_of(g), n);
        h = n;
    }
    stepx_give(&X, pool[h][g % OBJ_STEPS / 64], g % 64, snap);
    return 1;
}

/* the scan (extio.c's, on a UI tick): which handles are named twice */
static void m_scan(void)
{
    unsigned h;
    for (h = 1; h < handles; h++)
        mshared[h] = named(h) > 1;
}

static void m_named(int g)
{
    mshared[rd32(home_of(g))] = 1;
}

/* stepxio.c's none: no handle, so every entry is 0 */
static int m_none(int g)
{
    return !rd32(home_of(g));
}

static unsigned m_mask(void) { return 0; }
static void m_unmask(unsigned was) { (void)was; }

static const struct stepx_env MENV = {
    m_span, m_live, m_addr, m_carries, m_take, m_give, m_named, m_none, m_mask, m_unmask, 88, OBJ_STEPS, LIVE, LIVE + OBJ_SIZE * NOBJ,
};

static unsigned rnd_state = 12345;
static unsigned rnd(unsigned n)
{
    rnd_state = rnd_state * 1103515245u + 12345u;
    return (rnd_state >> 8) % n;
}

/* a mod sets live step g to a fresh value */
static void m_set(int g)
{
    unsigned id = ids++, i;
    for (i = 0; i < X.bytes; i++)
        truth[id][i] = (unsigned char)rnd(256);
    truth[id][X.bytes - 1] &= (unsigned char)(0xff << (8 * X.bytes - X.bits));
    if (rnd(5) == 0)
        memset(truth[id], 0, X.bytes);
    wr32(m_addr(g), id);
    if (!m_give(g, truth[id]))
        printf("FAIL walk: the model ran out of handles\n");
}

static int m_check(const char *what, int op)
{
    unsigned char snap[STEPX_MAX], z[STEPX_MAX];
    unsigned a;
    int g;
    memset(z, 0, sizeof z);
    for (g = 0; g < NOBJ * OBJ_STEPS; g++) {
        unsigned id = rd32(m_addr(g));
        m_take(g, snap);
        if (!stepx_same(&X, snap, id ? truth[id] : z)) {
            printf("FAIL walk: op %d (%s): live step %d (id %u) reads another value\n", op, what, g, id);
            return 0;
        }
    }
    for (a = HEAP; a < HEAP + 88 * HEAP_RECS; a += 88) {
        unsigned id = rd32(a);
        stepx_side_get(&X, a, snap);
        if (!stepx_same(&X, snap, id ? truth[id] : z)) {
            printf("FAIL walk: op %d (%s): heap record %u (id %u) has another value in the side store\n", op, what,
                   (a - HEAP) / 88, id);
            return 0;
        }
    }
    return 1;
}

static void m_copy(unsigned dst, unsigned src, unsigned n)
{
    memmove(M + dst, M + src, n);
    stepx_copy(&X, &MENV, dst, src, n);
}

static void m_drop(unsigned a, unsigned n)
{
    memset(M + a, 0, n);
    stepx_drop(&X, &MENV, a, n);
}

static unsigned track_at(int k, int t, int s)
{
    return LIVE + OBJ_SIZE * k + 88 * (64 * t + s);
}

static void walk(void)
{
    int g, op, ok = 1;
    const char *what = "";
    stepx_side_drop(&X, 0, 0xffffffffu);
    X.dropped = 0;
    memset(M, 0, sizeof M);
    for (g = 0; g < NOBJ * OBJ_STEPS; g++)
        if (rnd(3))
            m_set(g);
    for (op = 0; op < 3000 && ok; op++) {
        int k = rnd(NOBJ), k2 = rnd(NOBJ), t = rnd(2), t2 = rnd(2), s = rnd(64), s2 = rnd(64);
        int len = 1 + rnd(64 - (s > s2 ? s : s2));
        unsigned h = rnd(HEAP_RECS - 64), h2 = rnd(HEAP_RECS - 64);
        if (rnd(8) == 0)
            m_scan();
        switch (rnd(14)) {
        case 0:
            what = "steps live to live";
            m_copy(track_at(k2, t2, s2), track_at(k, t, s), 88 * len);
            break;
        case 1:
            what = "steps to the heap";
            m_copy(HEAP + 88 * h, track_at(k, t, s), 88 * len);
            break;
        case 2:
            what = "steps from the heap";
            m_copy(track_at(k, t, s), HEAP + 88 * h, 88 * len);
            break;
        case 3:
            what = "heap to heap, maybe overlapping";
            m_copy(HEAP + 88 * h2, HEAP + 88 * h, 88 * (1 + rnd(64)));
            break;
        case 4: {                               /* a trig shift: step 0 out, the rest down one, step 0 back at 63 */
            unsigned tmp = HEAP + 88 * (HEAP_RECS - 1);
            what = "trig shift";
            m_copy(tmp, track_at(k, t, 0), 88);
            m_copy(track_at(k, t, 0), track_at(k, t, 1), 88 * 63);
            m_copy(track_at(k, t, 63), tmp, 88);
            break;
        }
        case 5:
            what = "steps shifted in a track (overlap)";
            m_copy(track_at(k, t, s2 > s ? s : s2), track_at(k, t, s2 > s ? s2 : s), 88 * len);
            break;
        case 6:
            what = "pattern copied whole";
            if (k != k2)
                m_copy(LIVE + OBJ_SIZE * k2, LIVE + OBJ_SIZE * k, OBJ_SIZE);
            break;
        case 7:
            what = "pattern to the slot";
            m_copy(SLOT, LIVE + OBJ_SIZE * k, OBJ_SIZE);
            break;
        case 8:
            what = "pattern back from the slot";
            if (rd32(SLOT + HOME) || rnd(4) == 0)
                m_copy(LIVE + OBJ_SIZE * k, SLOT, OBJ_SIZE);
            break;
        case 12:                                /* CLEAR PATTERN: to undo, its steps cleared, its handle gone */
            what = "pattern cleared after its undo copy";
            m_copy(SLOT, LIVE + OBJ_SIZE * k, OBJ_SIZE);
            m_drop(LIVE + OBJ_SIZE * k, HOME);
            wr32(LIVE + OBJ_SIZE * k + HOME, 0);
            m_drop(LIVE + OBJ_SIZE * k, HOME);
            break;
        case 9:
            what = "steps cleared";
            m_drop(track_at(k, t, s), 88 * len);
            break;
        case 10:
            what = "heap cleared";
            m_drop(HEAP + 88 * h, 88 * (1 + rnd(64)));
            break;
        default:
            what = "a mod sets steps";
            for (g = 0; g < 4; g++)
                m_set(rnd(NOBJ * OBJ_STEPS));
            break;
        }
        ok = m_check(what, op);
    }
    if (ok)
        printf("ok walk: 3000 random moves, copies, clears and sets\n");
    else
        fails++;
    check(X.dropped == 0, "walk-dropped", "nothing dropped while there was room");
}

int main(void)
{
    stepx_setup(&X, table);
    snapshots();
    side();
    full();
    too_wide();
    stepx_setup(&X, table);
    walk();
    return fails != 0;
}
