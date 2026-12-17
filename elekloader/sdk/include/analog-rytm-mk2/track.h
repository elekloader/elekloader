/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: a track of the current pattern edited in one go
 * (docs/ADAPTING.md, "Track edits (core-ar2 0.34,
 * Analog Rytm MKII)"). Stock's per-step setters (trig,
 * micro timing, lock) each send the track's or the lock store's change
 * notice: about seven a printed step, each a BgWorker job and a re-prepare
 * of the playing trigs (all 13 tracks' for tracks 7..13), so a 64-step
 * write starved the pattern while it played. Here the track's data and
 * its lock block are copied out, edited there with plain writes, and
 * copied back with the two notices stock's CLEAR TRACK sends: one to the
 * track, one to the lock store (a full lock-row rebuild).
 *
 *     struct core_track_edit e;
 *     if (core_track_edit(track, &e) == 0) {
 *         core_track_edit_clear_step(&e, s);
 *         core_track_edit_trig(&e, s, 0);
 *         core_track_edit_lock(&e, s, 0x2b, 3 << 8);
 *         core_track_edit_done(&e, 1);
 *     }
 *
 * UI task only, one edit at a time; it runs while the pattern plays (the
 * sequencer reads the working pattern live and re-syncs the track at the
 * notice). The copy holds every step, past the track's length too.
 * Lock room is the caller's (core_lock_room, lock.h): the rebuild drops
 * pairs past stock's 71 rows without a word.
 */
#ifndef ELEKLOADER_AR2_TRACK_H
#define ELEKLOADER_AR2_TRACK_H

#include <stdint.h>

#define CORE_TRACK_DATA 0x395           /* the track data: trig words at +2 * step (big-endian),
                                         * micro timing at +0x140 + step (signed, -23..+23),
                                         * the length at +0x2c5 */
#define CORE_TRACK_LOCKS 0x162a         /* the lock block: 64 step records of 0x58 bytes (42
                                         * big-endian words, value << 8 | fine, 0xffff none;
                                         * the count at +0x54), then 42 fine bytes at +0x1600 */

struct core_track_edit {
    unsigned char *data;                /* CORE_TRACK_DATA bytes */
    unsigned char *locks;               /* CORE_TRACK_LOCKS bytes */
    int track;                          /* 0..12 */
    uint32_t pattern;                   /* core's, to check the pattern is still the one */
};

/* starts an edit of track (0..12) of the current pattern: 0, or -1 (no
 * pattern, a bad track, an edit already open) */
int core_track_edit(int track, struct core_track_edit *e);

/* step (0..63) as stock's track clear leaves it: no trig (0x0010 on odd
 * steps), stock's per-step defaults, no locks; mod locks and step tags on
 * it go too */
void core_track_edit_clear_step(struct core_track_edit *e, int step);

/* a note trig on step as stock's trig key sets one (0x400c2620): the track's
 * trig defaults; on a step without a trig its locks and per-step values
 * reset first, as stock's do; micro timing -23..+23 */
void core_track_edit_trig(struct core_track_edit *e, int step, int micro);

/* a lock of stock parameter id (a record id, as core_lock_room's) on step,
 * value 8.8, with the code and fine flag stock's lock set (0x400a9926)
 * passes: 0, or -1 (not a stock lockable id) */
int core_track_edit_lock(struct core_track_edit *e, int step, int id, int value);

/* commit (1): the step counts made right, the copy written back, the two
 * notices, the kit link stock's trig makes (a pattern with no kit takes the
 * current one) and the step map remade if the length changed; 0, or -1
 * (the pattern changed since: nothing written). commit 0 drops the edit. */
int core_track_edit_done(struct core_track_edit *e, int commit);

#endif
