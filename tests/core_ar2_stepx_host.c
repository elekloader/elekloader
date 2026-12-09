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

int main(void)
{
    stepx_setup(&X, table);
    snapshots();
    side();
    full();
    too_wide();
    return fails != 0;
}
