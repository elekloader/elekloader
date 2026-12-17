/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's perf-scope fields (mods/core-a4mk2/perfkeep.c, 0.14) on a
 * computer: stock's PerfSetup and PerfParam copy, paste and clear and the
 * host's write of one entry, played by stand-ins over two kits and a
 * clipboard. Run by tests/test_core_a4mk2_keep.py: "ok NAME" or "FAIL NAME:
 * why". */
#include <stdio.h>
#include <string.h>

#define STOCK
static unsigned char clip[0x18];
static unsigned char *clip_p = clip;
#define CLIPBOARD clip_p

#include "../mods/core-a4mk2/perfkeep.c"

const unsigned core_ext_fields[] = {
    8u << 28 | 1u << 24 | PK_PERF | 7, 0, 12,
    8u << 28 | 1u << 24 | 5, 100, 12,            /* a kit array, not a perf one */
    8u << 28 | 1u << 24 | PK_PERF | 16, 200, 12,
    0, 0, 0,
};
#define NF 3
#define KITS 2
static unsigned char kits[KITS][0x960];
static unsigned vals[KITS][NF][ELEMS];
static int bad;

static int kit_no(void *kit)
{
    int k;
    for (k = 0; k < KITS; k++)
        if (kit == kits[k])
            return k;
    printf("FAIL kit pointer is no kit\n");
    bad++;
    return 0;
}

unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem)
{
    (void)index;
    return elem < ELEMS ? vals[kit_no(item)][field & 0xffff][elem] : 0;
}

void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    (void)index;
    if (elem < ELEMS)
        vals[kit_no(item)][field & 0xffff][elem] = value;
}

/* the kit object (vtable +0x34: its live kit) and the 12 PerfParam objects
 * (vtable +0x28: the live entry; +0x98 the index) of each kit */
struct kobj { void **vt; int k; };
struct pobj { void **vt; unsigned char pad[PARAM_INDEX - sizeof(void **)]; unsigned i; int k; };
static struct kobj kobjs[KITS];
static struct pobj pobjs[KITS][ELEMS];
static void *kit_live(void *o) { return kits[((struct kobj *)o)->k]; }
static void *entry_live(void *o) { struct pobj *p = o; return kits[p->k] + PERF_AT + ENTRY * p->i; }
static void *kvt[16], *pvt[16];

static unsigned char recs[16][0x1d0];
static int nrec;
static void wr(unsigned char *p, unsigned v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }
static unsigned rd(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static unsigned char *mkrec(unsigned v) { unsigned char *r = recs[nrec++ % 16]; wr(r, v); return r; }
static unsigned char *slot0(void) { unsigned char *r; memcpy(&r, clip + CLIP_COPY, sizeof r); return r; }
static void set0(unsigned char *r) { memcpy(clip + CLIP_COPY, &r, sizeof r); }

/* the model: field k of kit j's entry i is model[j][i] + k (0: default) */
static unsigned model[KITS][ELEMS], saved[ELEMS], saved_one;

int core_pk_setup_copy_body(void *k) { memcpy(saved, model[((struct kobj *)k)->k], sizeof saved); set0(mkrec(VT_SETUP_COPY)); return 1; }
int core_pk_setup_paste_body(void *k)
{
    if (!slot0() || rd(slot0()) != VT_SETUP_COPY)
        return 0;
    memcpy(model[((struct kobj *)k)->k], saved, sizeof saved);
    return 1;
}
int core_pk_setup_clear_body(void *k, int undo) { (void)undo; memset(model[((struct kobj *)k)->k], 0, sizeof saved); return 1; }
int core_pk_param_copy_body(void *p) { struct pobj *o = p; saved_one = model[o->k][o->i]; set0(mkrec(VT_PARAM_COPY)); return 1; }
int core_pk_param_paste_body(void *p)
{
    struct pobj *o = p;
    if (!slot0() || rd(slot0()) != VT_PARAM_COPY)
        return 0;
    model[o->k][o->i] = saved_one;
    return 1;
}
int core_pk_param_clear_body(void *p, int undo) { struct pobj *o = p; (void)undo; model[o->k][o->i] = 0; return 1; }

static void fill(void)
{
    int j, i, k;
    for (j = 0; j < KITS; j++)
        for (i = 0; i < ELEMS; i++) {
            model[j][i] = 100 * j + i + 1;
            for (k = 0; k < NF; k++)
                vals[j][k][i] = k == 1 ? 9 : model[j][i] + k;
        }
}

static void check(const char *name)
{
    int j, i, k, ok = 1;
    for (j = 0; j < KITS; j++)
        for (i = 0; i < ELEMS; i++)
            for (k = 0; k < NF; k++) {
                unsigned want = k == 1 ? 9 : model[j][i] ? model[j][i] + k : 0;
                if (vals[j][k][i] != want && ok) {
                    printf("FAIL %s: kit %d entry %d field %d is %u, not %u\n", name, j, i, k, vals[j][k][i], want);
                    ok = 0, bad++;
                }
            }
    if (ok)
        printf("ok %s\n", name);
}

int main(void)
{
    int j, i;
    unsigned char in[ENTRY];
    kvt[KIT_LIVE_VT / 4] = (void *)kit_live;
    pvt[PARAM_ENTRY_VT / 4] = (void *)entry_live;
    for (j = 0; j < KITS; j++) {
        kobjs[j] = (struct kobj){kvt, j};
        for (i = 0; i < ELEMS; i++)
            pobjs[j][i] = (struct pobj){pvt, {0}, (unsigned)i, j};
    }

    fill();
    core_pk_setup_copy(&kobjs[0]);
    core_pk_setup_paste(&kobjs[1]);
    check("all 12 copied from one kit, pasted into another");
    core_pk_setup_clear(&kobjs[0], 0);
    check("all 12 cleared");

    fill();
    core_pk_param_copy(&pobjs[0][3]);
    core_pk_param_paste(&pobjs[1][10]);
    check("macro D copied, pasted on CONTROL IN 1 of another kit");
    core_pk_param_clear(&pobjs[1][2], 0);
    check("one entry cleared");

    fill();
    core_pk_param_copy(&pobjs[0][3]);
    core_pk_setup_copy(&kobjs[1]);              /* a PerfSetupCopy replaced it */
    core_pk_param_paste(&pobjs[0][5]);          /* stock refuses */
    check("a one-entry paste after an all-12 copy pastes nothing");
    core_pk_setup_paste(&kobjs[0]);
    check("the all-12 copy pastes");

    fill();
    memcpy(in, kits[1] + PERF_AT + ENTRY * 4, ENTRY);
    in[0] = 'X', in[ENTRY_VALUE] = 99;          /* a new name and value: the targets as they were */
    core_pk_rx(&pobjs[1][4], in);
    check("a host write of a name and value keeps the entry's data");
    in[ENTRY_TARGETS + 2] ^= 1;                 /* another target */
    core_pk_rx(&pobjs[1][4], in);
    model[1][4] = 0;
    check("a host write with another target resets the entry's data");

    printf(bad ? "%d failed\n" : "", bad);
    return bad != 0;
}
