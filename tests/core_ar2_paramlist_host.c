/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's scene and performance lists by track (mods/core-ar2/paramlist.h),
 * run on the computer: random lists, every track and code asked, against the
 * search of the whole list scenes.c makes for one value. Prints the reads
 * compared and how many had an answer; exits 1 at the first difference. */
#include <stdio.h>
#include <string.h>
#include "paramlist.h"

static unsigned seed = 1;
static unsigned rnd(unsigned n) { return (seed = seed * 1103515245u + 12345u) / 65536 % 32768 % n; }

/* scenes.c core_scene_value_in and core_perf_offset_in, without the shift */
static int scene_all(const unsigned char *e, int scene, int track, int code)
{
    int i;
    for (i = 0; i < PL_ENTRIES; i++, e += PL_ENTRY)
        if ((signed char)e[4] == scene && e[2] == track && e[3] == code)
            return e[0];
    return -1;
}

static int perf_all(const unsigned char *e, const int16_t *p, int track, int code)
{
    int i, sum = 0;
    for (i = 0; i < PL_ENTRIES; i++, e += PL_ENTRY)
        if (e[2] == track && e[3] == code && e[4] < 12)
            sum += (int16_t)(e[0] << 8 | e[1]) * p[e[4]] >> 15;
    return sum;
}

int main(void)
{
    static struct param_list sl, pl;      /* kept from round to round: an old chain must not show */
    static unsigned char list[PL_ENTRIES * PL_ENTRY];
    int16_t pressure[12];
    unsigned round, i, j, codes, tracks, hits = 0, asked = 0;
    int t, c, scene, a, b;
    for (round = 0; round < 4000; round++) {
        codes = 1 + rnd(86);              /* few codes and tracks: many entries of one parameter */
        tracks = 1 + rnd(13);
        for (i = 0; i < PL_ENTRIES; i++) {
            unsigned char *e = list + PL_ENTRY * i;
            e[0] = rnd(256), e[1] = rnd(256), e[2] = rnd(tracks), e[3] = 42 + rnd(codes), e[4] = rnd(3);
            switch (rnd(8)) {
            case 0: e[0] = e[1] = e[4] = 0, e[2] = e[3] = 0xff; break;   /* stock's empty entry */
            case 1: e[3] = rnd(42); break;                               /* a stock parameter's */
            case 2: e[2] = rnd(256), e[3] = rnd(256), e[4] = rnd(256); break;
            }
        }
        for (i = 0; i < 12; i++)
            pressure[i] = rnd(3) ? (int16_t)(rnd(256) << 8 | rnd(256)) : 0;
        scene = rnd(4) ? rnd(3) : rnd(128);
        pl_scene(&sl, list, scene);
        pl_perf(&pl, list, pressure);
        for (t = 0; t < 13; t++)
            for (c = 42; c < 128; c++) {
                a = sl.head[t] ? pl_scene_value(&sl, list, sl.head[t], c) : -1;
                b = scene_all(list, scene, t, c);
                hits += b >= 0;
                if (a != b)
                    return printf("round %u scene %d track %d code %d: %d, want %d\n", round, scene, t, c, a, b), 1;
                a = pl.head[t] ? pl_perf_sum(&pl, list, pl.head[t], c, pressure) : 0;
                b = perf_all(list, pressure, t, c);
                hits += b != 0;
                if (a != b)
                    return printf("round %u perf track %d code %d: %d, want %d\n", round, t, c, a, b), 1;
                asked += 2;
            }
        for (j = PL_TRACKS; j < 16; j++)
            if (sl.head[j] || pl.head[j])
                return printf("round %u: a head past the tracks\n", round), 1;
    }
    pl_empty(&sl);
    for (j = 0; j < 16; j++)
        if (sl.head[j])
            return printf("not emptied\n"), 1;
    printf("%u reads compared, %u with an answer\n", asked, hits);
    return 0;
}
