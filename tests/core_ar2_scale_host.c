/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's dial scale (mods/core-ar2/scale.c), run on the computer:
 * tests/test_core_ar2_scale.py builds it with scale.c and asks it, a line
 * of words on stdin each, and it answers a number a line:
 *
 *   turn P V DELTA UNIT    core_scale_turn
 *   unshow P DIAL          core_scale_unshow
 *   show P V               core_scale_show
 *   custom P               core_scale_custom
 *   scene P V DELTA SH     a held scene's turn, as scenes.c core_scene_turn
 *                          makes it: V in scene units (the field >> SH)
 *
 * P names one of the parameters below. Z's unshow indexes a table and
 * exits 3 when asked past its end, as a mod's table read would go wrong. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

struct core_lock_param { int id, min, max; };
int core_lock_min(const struct core_lock_param *p) { return p->min; }
int core_lock_max(const struct core_lock_param *p) { return p->max; }
int core_lock_id(const struct core_lock_param *p) { return p->id; }

struct core_param_scale {
    int32_t first, last;
    int32_t (*show)(int32_t id, int32_t value);
    int32_t (*unshow)(int32_t id, int32_t dial);
    uint32_t flags;
};

int core_scale_show(const struct core_lock_param *p, int v);
int core_scale_unshow(const struct core_lock_param *p, int dial);
int core_scale_custom(const struct core_lock_param *p);
int core_scale_turn(const struct core_lock_param *p, int v, int delta, int unit);

/* Z: a stepped knob of 7 zones, as issue 449's (Sidecar's SEND FX P2..P5):
 * show = the zone's index, unshow = the zone's lowest value */
static const int zone_lo[7] = {0, 18, 36, 54, 73, 91, 109};
static int32_t z_show(int32_t id, int32_t v)
{
    int z = 6;
    (void)id;
    while (z > 0 && v < zone_lo[z])
        z--;
    return z << 8;
}
static int32_t z_unshow(int32_t id, int32_t dial)
{
    int z = dial >> 8;
    (void)id;
    if (z < 0 || z > 6)
        exit(3);
    return zone_lo[z];
}

/* F: a show finer than a field step, 0..15 at 8 dial steps a value */
static int32_t f_show(int32_t id, int32_t v) { (void)id; return v * 8 << 8; }
static int32_t f_unshow(int32_t id, int32_t dial) { (void)id; return (dial + 4 * 256) / (8 * 256); }

/* M: show of its own, unshow 0 (core's linear unshow): not custom */
static int32_t m_show(int32_t id, int32_t v) { (void)id; return v << 8; }

/* W: a field wider than 7 bits, 0..255 (a scene's shift 1), one dial step
 * a value below 64 and one per three values above */
static int32_t w_show(int32_t id, int32_t v)
{
    (void)id;
    return (v < 64 ? v : 64 + (v - 64) / 3) << 8;
}
static int32_t w_unshow(int32_t id, int32_t dial)
{
    int d = dial >> 8;
    (void)id;
    return d < 64 ? d : 64 + (d - 64) * 3;
}

static const struct core_param_scale s_z = {10, 10, z_show, z_unshow, 0};
static const struct core_param_scale s_f = {11, 11, f_show, f_unshow, 0};
static const struct core_param_scale s_m = {12, 12, m_show, 0, 0};
static const struct core_param_scale s_b = {13, 13, 0, 0, 0};    /* lock-check's B, core's linear map */
static const struct core_param_scale s_w = {15, 15, w_show, w_unshow, 0};
const struct core_param_scale *const core_param_scales[] = {&s_z, &s_f, &s_m, &s_b, &s_w, 0};

static const struct core_lock_param P_Z = {10, 0, 127}, P_F = {11, 0, 15}, P_M = {12, 0, 15},
                                     P_B = {13, 0, 15}, P_X = {14, 0, 127}, P_W = {15, 0, 255};

static const struct core_lock_param *param(const char *n)
{
    switch (n[0]) {
    case 'Z': return &P_Z;
    case 'F': return &P_F;
    case 'M': return &P_M;
    case 'B': return &P_B;
    case 'X': return &P_X;
    case 'W': return &P_W;
    }
    exit(2);
}

int main(void)
{
    char op[16], name[8];
    int a, b, c;
    while (scanf("%15s %7s", op, name) == 2) {
        const struct core_lock_param *p = param(name);
        if (!strcmp(op, "turn") && scanf("%d %d %d", &a, &b, &c) == 3)
            printf("%d\n", core_scale_turn(p, a, b, c));
        else if (!strcmp(op, "unshow") && scanf("%d", &a) == 1)
            printf("%d\n", core_scale_unshow(p, a));
        else if (!strcmp(op, "show") && scanf("%d", &a) == 1)
            printf("%d\n", core_scale_show(p, a));
        else if (!strcmp(op, "scene") && scanf("%d %d %d", &a, &b, &c) == 3)
            printf("%d\n", core_scale_turn(p, a << c, b, 1 << c) >> c);   /* scenes.c's call */
        else if (!strcmp(op, "custom"))
            printf("%d\n", core_scale_custom(p));
        else
            return 2;
    }
    return 0;
}
