/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's scene- and perf-scope fields (mods/core-ar2/scenekeep.c, 0.28)
 * on a computer: stock's six list routines and the host's list write played
 * by stand-ins that call the hooks as stock does (clear one inside clear
 * with undo, paste and undo), over two kits and a clipboard.
 * tests/test_core_ar2_scenekeep.py builds and runs it: "ok NAME" or
 * "FAIL NAME: why" for each scenario. */
#include <stdio.h>
#include <string.h>

static unsigned char clip[0x18];
static unsigned char *clip_p;
#define CLIPBOARD clip_p

#include "../mods/core-ar2/scenekeep.c"

/* the fields: two scene fields, one perf field, one plain kit array */
const unsigned core_ext_fields[] = {
    8u << 28 | 1u << 24 | SK_SCENE | 7, 0, 12,
    8u << 28 | 1u << 24 | 5, 100, 12,            /* a kit array, not a scene's */
    8u << 28 | 1u << 24 | SK_PERF | 3, 200, 12,
    8u << 28 | 1u << 24 | SK_SCENE | 32, 300, 12,
    0, 0, 0,
};

#define KITS 2
#define NF 4
static unsigned char kits[KITS][0x9e3];
static unsigned vals[KITS][NF][SK_ELEMS];
static int bad;

static int kit_no(void *kit)
{
    int k;
    for (k = 0; k < KITS; k++)
        if (kit == kits[k])
            return k;
    printf("FAIL kit pointer %p is no kit\n", kit);
    bad++;
    return 0;
}

unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem)
{
    (void)index;
    return elem < SK_ELEMS ? vals[kit_no(item)][field & 0xffff][elem] : 0;
}

void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    (void)index;
    if (elem < SK_ELEMS)
        vals[kit_no(item)][field & 0xffff][elem] = value;
}

/* a list object: its data pointer at +0x10 */
struct list { unsigned char pad[LIST_DATA]; unsigned char *data; };
static struct list scenes[KITS], perfs[KITS];

static int records;                              /* a new record's "address" */
static void *rec(int kind) { return (void *)(long)(0x1000 * kind + ++records); }
static void put(unsigned at, const void *r) { memcpy(clip + at, &r, sizeof r); }
static const void *got(unsigned at) { const void *r; memcpy(&r, clip + at, sizeof r); return r; }

/* stock's routines as their callers see them, the clear one inside going
 * through core's hook as stock's jsr does; each "record" is a fresh pointer */
static int is_scene(void *list) { return list == &scenes[0] || list == &scenes[1]; }
int core_sk_scene_copy_body(void *list, int i) { (void)list; if (i > 11) return 0; put(CLIP_COPY, rec(1)); return 1; }
int core_sk_perf_copy_body(void *list, int i) { (void)list; if (i > 11) return 0; put(CLIP_COPY, rec(2)); return 1; }
static int cut_body(void *list, int i, int undo)
{
    if (i > 11)
        return 0;
    is_scene(list) ? core_sk_scene_clear(list, i) : core_sk_perf_clear(list, i);
    if (undo & 255)
        put(CLIP_UNDO, rec(is_scene(list) ? 1 : 2));
    return 1;
}
int core_sk_scene_cut_body(void *list, int i, int undo) { return cut_body(list, i, undo); }
int core_sk_perf_cut_body(void *list, int i, int undo) { return cut_body(list, i, undo); }
static int paste_ok = 1;                          /* the copy slot holds this kind's record */
static int paste_body(void *list, int j, int undo)
{
    if (j > 11 || !paste_ok)
        return 0;
    is_scene(list) ? core_sk_scene_clear(list, j) : core_sk_perf_clear(list, j);
    if (undo & 255)
        put(CLIP_UNDO, rec(is_scene(list) ? 1 : 2));
    return 1;
}
int core_sk_scene_paste_body(void *list, int j, int undo) { return paste_body(list, j, undo); }
int core_sk_perf_paste_body(void *list, int j, int undo) { return paste_body(list, j, undo); }
static int undo_body(void *list, int j, int kind)
{
    (void)kind;
    if (j > 11 || !got(CLIP_UNDO))
        return 0;
    is_scene(list) ? core_sk_scene_clear(list, j) : core_sk_perf_clear(list, j);
    put(CLIP_UNDO, 0);                            /* the slot emptied after its use */
    return 1;
}
int core_sk_scene_undo_body(void *list, int j, int kind) { return undo_body(list, j, kind); }
int core_sk_perf_undo_body(void *list, int j, int kind) { return undo_body(list, j, kind); }
static int clears_all;
void core_sk_scene_clear_body(void *list, int i) { (void)list; (void)i; }
void core_sk_perf_clear_body(void *list, int i) { (void)list; (void)i; }
void core_sk_scene_clear_all_body(void *list) { (void)list; clears_all++; }
void core_sk_perf_clear_all_body(void *list) { (void)list; clears_all++; }

static void fill(void)
{
    int k, f, e;
    for (k = 0; k < KITS; k++)
        for (f = 0; f < NF; f++)
            for (e = 0; e < SK_ELEMS; e++)
                vals[k][f][e] = 1000 * k + 100 * f + e + 1;
    memset(clip, 0, sizeof clip);
    memset(K, 0, sizeof K);
    paste_ok = 1;
}

#define WANT(name, cond) do { if (cond) printf("ok %s\n", name); else { printf("FAIL %s\n", name); bad++; } } while (0)

static void entry(unsigned char *p, int value, int track, int code, int index)
{
    p[0] = (unsigned char)(value >> 8), p[1] = (unsigned char)value;
    p[2] = (unsigned char)track, p[3] = (unsigned char)code, p[4] = (unsigned char)index;
}

static void free_all(unsigned char *p)
{
    int n;
    for (n = 0; n < ENTRIES; n++)
        entry(p + ENTRY * n, 0, 0xff, 0xff, 0);
}

int main(void)
{
    unsigned char in[ENTRIES * ENTRY], *now;
    int k;
    clip_p = clip;
    for (k = 0; k < KITS; k++) {
        scenes[k].data = kits[k] + SCENE_LIST;
        perfs[k].data = kits[k] + PERF_LIST;
    }

    /* copy scene 2 of kit 0, paste into scene 5 of kit 1, undo the paste */
    fill();
    core_sk_scene_copy(&scenes[0], 2);
    vals[0][0][2] = 77;                           /* the source changes after the copy: the paste has the copy */
    core_sk_scene_paste(&scenes[1], 5, 1);
    WANT("paste takes the copy, from another kit", vals[1][0][5] == 3 && vals[1][3][5] == 303);
    WANT("paste leaves the plain kit array and the perf field", vals[1][1][5] == 1106 && vals[1][2][5] == 1206);
    core_sk_scene_undo(&scenes[1], 5, 2);
    WANT("undo of a paste gives the element back", vals[1][0][5] == 1006 && vals[1][3][5] == 1306);

    /* clear with undo, then undo */
    fill();
    core_sk_scene_cut(&scenes[0], 4, 1);
    WANT("clear with undo clears", vals[0][0][4] == 0 && vals[0][3][4] == 0 && vals[0][1][4] == 105);
    core_sk_scene_undo(&scenes[0], 4, 1);
    WANT("undo of a clear gives the element back", vals[0][0][4] == 5 && vals[0][3][4] == 305);

    /* an undo whose slot holds another record (a later clear outside core's view) restores nothing */
    fill();
    core_sk_scene_cut(&scenes[0], 4, 1);
    put(CLIP_UNDO, rec(1));
    core_sk_scene_undo(&scenes[0], 4, 1);
    WANT("undo of another record leaves the element cleared", vals[0][0][4] == 0);

    /* a paste whose copy slot changed since core's copy leaves the element cleared */
    fill();
    core_sk_scene_copy(&scenes[0], 1);
    put(CLIP_COPY, rec(1));
    core_sk_scene_paste(&scenes[0], 7, 0);
    WANT("paste of a record core did not copy clears the element", vals[0][0][7] == 0 && vals[0][3][7] == 0);

    /* a paste stock refuses (no scene record in the copy slot) changes nothing */
    fill();
    core_sk_scene_copy(&scenes[0], 1);
    paste_ok = 0;
    core_sk_scene_paste(&scenes[0], 7, 1);
    WANT("a refused paste changes nothing", vals[0][0][7] == 8 && vals[0][3][7] == 308);

    /* perf ops move only perf fields; scene ops only scene fields */
    fill();
    core_sk_perf_copy(&perfs[0], 3);
    core_sk_perf_paste(&perfs[0], 9, 0);
    WANT("perf paste moves the perf field alone", vals[0][2][9] == 204 && vals[0][0][9] == 10 && vals[0][3][9] == 310);
    core_sk_scene_paste(&scenes[0], 9, 0);        /* the copy slot holds a perf record: no scene copy tagged */
    WANT("scene paste of a perf record clears", vals[0][0][9] == 0 && vals[0][2][9] == 204);

    /* clear one, clear all */
    fill();
    core_sk_scene_clear(&scenes[1], 11);
    WANT("clear one", vals[1][0][11] == 0 && vals[1][3][11] == 0 && vals[1][0][10] == 1011);
    core_sk_scene_clear(&scenes[1], 12);
    WANT("clear one past 11 changes nothing", vals[1][0][10] == 1011);
    core_sk_perf_clear_all(&perfs[1]);
    WANT("perf clear all", vals[1][2][0] == 0 && vals[1][2][11] == 0 && vals[1][0][0] == 1001);

    /* the host's list write (option C) */
    fill();
    clears_all = 0;
    now = kits[0] + SCENE_LIST;
    free_all(now);
    free_all(in);
    entry(now + 0, 0x1234, 0, 5, 1), entry(now + 5, 0x2000, 3, 7, 1);         /* scene 1: two locks */
    entry(in + 40, 0x2000, 3, 7, 1), entry(in + 45, 0x1200, 0, 5, 1);         /* the same, reordered, low byte lost */
    entry(now + 10, 0x4000, 2, 50, 2), entry(in + 50, 0x4000, 2, 50, 2);       /* scene 2: a mod lock, unchanged */
    entry(now + 15, 0x4000, 2, 9, 3), entry(in + 55, 0x4100, 2, 9, 3);         /* scene 3: its value changed */
    entry(in + 60, 0x0100, 4, 1, 6);                                          /* scene 6: a lock added */
    entry(now + 20, 0x0100, 4, 1, 8);                                         /* scene 8: a lock removed */
    entry(now + 25, 0x0100, 5, 1, 10), entry(in + 65, 0x0100, 5, 1, 11);       /* moved from scene 10 to 11 */
    core_sk_scene_rx(&scenes[0], in);
    WANT("host write keeps scenes whose locks came back (order, low byte)", vals[0][0][1] == 2 && vals[0][3][1] == 302);
    WANT("host write keeps a mod lock that came back", vals[0][0][2] == 3);
    WANT("host write resets a scene whose value changed", vals[0][0][3] == 0 && vals[0][3][3] == 0);
    WANT("host write resets scenes with a lock added or removed", vals[0][0][6] == 0 && vals[0][0][8] == 0);
    WANT("host write resets both ends of a moved lock", vals[0][0][10] == 0 && vals[0][0][11] == 0);
    WANT("host write keeps untouched scenes and other fields", vals[0][0][0] == 1 && vals[0][0][9] == 10
         && vals[0][1][3] == 104 && vals[0][2][3] == 204);
    WANT("host write calls stock's clear all once", clears_all == 1);
    clears_all = 0;
    core_sk_scene_clear_all(&scenes[0]);
    WANT("clear all from the UI resets every scene and calls stock", vals[0][0][1] == 0 && vals[0][3][2] == 0
         && clears_all == 1);
    return bad != 0;
}
