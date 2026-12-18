/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: ev_euclid_bake, before and after stock's FREEZE
 * TRACK bakes a track's euclidean sequence into trigs (seq.h). OS 1.74:
 * FUNC + EUC off on the TRIG page (0x400d1c7c) calls the bake 0x400c3c7a
 * (its only caller, at 0x400d1d48) with the track's record. The bake walks
 * the steps from the length down: a step that is a sounding hit (the map
 * 0x400c12ae gives the data step k <= s) gets a full copy of step k (trig,
 * note, velocity, length, the flag bits, k's swing bit included, micro
 * timing, condition, the 42 lock codes with their fine flags, the sound
 * lock); any other step is cleared. Then one notice to the track (+0x10).
 * EUC itself is turned off by the caller after. Mod locks move with the
 * steps through core_euclid_list (rows.s, inside the bake).
 *
 * f(track, after): after 0 just before the bake, while the euclidean map
 * still answers (core_euclid_data_step), 1 just after it. UI task. */
#include <stdint.h>

#define APP ((unsigned (*)(void))0x4017fa0a)
#define CURRENT_PATTERN ((unsigned (*)(unsigned))0x400af0ac)
#define TRACK_REC ((unsigned (*)(unsigned, int))0x400ab29e)
#define BAKE ((void (*)(unsigned))0x400c3c7a)
#define DATA_STEP ((signed char (*)(unsigned, int))0x400c12ae)
#define TRACK_LENGTH ((int (*)(unsigned))0x400c0524)
#define TRACKS 13

typedef void (*ev_euclid_bake_t)(int track, int after);
extern const ev_euclid_bake_t ev_euclid_bake[];

static int track_of(unsigned rec)
{
    unsigned pat = CURRENT_PATTERN(APP());
    int t;
    for (t = 0; t < TRACKS; t++)
        if (TRACK_REC(pat, t) == rec)
            return t;
    return -1;
}

void core_euclid_bake(unsigned rec)
{
    const ev_euclid_bake_t *f;
    int t = ev_euclid_bake[0] ? track_of(rec) : -1;
    if (t >= 0)
        for (f = ev_euclid_bake; *f; f++)
            (*f)(t, 0);
    BAKE(rec);
    if (t >= 0)
        for (f = ev_euclid_bake; *f; f++)
            (*f)(t, 1);
}

int core_euclid_data_step(int track, int step)
{
    unsigned rec;
    if (track < 0 || track >= TRACKS || step < 0 || step >= 64)
        return -1;
    rec = TRACK_REC(CURRENT_PATTERN(APP()), track);
    if (!rec || step >= TRACK_LENGTH(rec))
        return -1;
    return DATA_STEP(rec, step);
}
