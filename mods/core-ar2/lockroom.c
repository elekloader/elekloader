/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2 0.34: core_lock_room, the lock rows a pattern has left
 * for a stock parameter's lock, asked before anything is written (README,
 * "Lock room"). Every address is OS 1.74's (print-steps trace, 2026-12-06).
 *
 * Stock never asks first: it writes the live lock store and finds out in
 * its mirror job, with LOCK MEM FULL! (a partial update, 0x4000940c) or a
 * lock dropped without a word (a full rebuild, 0x40009216). Its pool holds
 * 71 rows; a (code, track) pair with any lock takes one, two when its fine
 * byte is set (the fine row after the main one). Core's mod rows are left
 * out of the count: stock's locks win, and a mod row gives way at the next
 * rebuild (rows.c).
 *
 * The store: base via track 0's record +0x2c (vtable +0x28); a (code,
 * track, step) word at 2 * (code + 0xb15 * t + 0x2c * step), the pair's
 * fine byte at 0x162a * t + 0x1600 + code. The parameter's code and fine
 * flag come from its record (0x40006ea8, 0x400071a6), fine off for STA/END
 * while 0x405c8e83 is set, as 0x400a9926 passes them.
 *
 * The count comes from the live store, not the stored rows (the mirror lags
 * the store while its jobs are queued). The live store sits at an odd
 * address: bytes only.
 */

#include <stdint.h>

#define APP ((unsigned (*)(void))0x4017fa0a)
#define CURRENT_PATTERN ((unsigned (*)(unsigned))0x400af0ac)
#define TRACK_REC ((unsigned (*)(unsigned, int))0x400ab29e)
#define PARAM_CODE ((int (*)(int))0x40006ea8)       /* a parameter record's store code */
#define PARAM_FINE ((int (*)(int))0x400071a6)       /* its fine flag */
#define COARSE_STA_END (*(volatile unsigned char *)0x405c8e83)  /* 0x400a9926 drops STA/END's
                                                                 * fine byte while set */
#define ID_STA 0x2b
#define ID_END 0x2c
#define TRACKS 13
#define STEPS 64
#define CODES 42                                    /* stock's store codes 0..41 */
#define TRACK_LOCKS 0x162a
#define STEP_LOCKS 0x58
#define FINE_BYTES 0x1600                           /* + code: a track's fine bytes */
#define MAX_USED 71

/* the live lock store of the current pattern, through track 0's record
 * (+0x2c the store's object, its vtable +0x28 the store) */
static unsigned live_store(void)
{
    unsigned rec = TRACK_REC(CURRENT_PATTERN(APP()), 0), obj;
    if (!rec)
        return 0;
    obj = *(unsigned *)(rec + 0x2c);
    return obj ? (*(unsigned (**)(unsigned))(*(unsigned *)obj + 0x28))(obj) : 0;
}

/* does track t hold a lock of code on a step in from..63? (a word's high
 * byte with bit 7 clear: value >= 0) */
static int has(unsigned L, int t, int code, int from)
{
    const volatile unsigned char *w = (const volatile unsigned char *)(L + TRACK_LOCKS * (unsigned)t +
                                                                       STEP_LOCKS * (unsigned)from + 2 * (unsigned)code);
    int s;
    for (s = from; s < STEPS; s++, w += STEP_LOCKS)
        if (!(w[0] & 0x80))
            return 1;
    return 0;
}

static int fine_of(unsigned L, int t, int code)
{
    return *(const volatile unsigned char *)(L + TRACK_LOCKS * (unsigned)t + FINE_BYTES + (unsigned)code) != 0;
}

/* The rows the current pattern's pool would have left after a lock of the
 * stock parameter record id on track, with track's steps 1..cleared (0..64)
 * emptied first: >= 0 it fits (that many to spare), < 0 it does not.
 * -1000 for a bad argument or no pattern. */
int core_lock_room(int track, int id, int cleared)
{
    unsigned L;
    int t, c, rows = 0, code, fine;
    if ((unsigned)track >= TRACKS || (unsigned)cleared > STEPS)
        return -1000;
    code = PARAM_CODE(id);
    if ((unsigned)code >= CODES)
        return -1000;
    fine = PARAM_FINE(id) != 0 && !(COARSE_STA_END && (id == ID_STA || id == ID_END));
    L = live_store();
    if (!L)
        return -1000;
    for (t = 0; t < TRACKS; t++)
        for (c = 0; c < CODES; c++)
            if (has(L, t, c, t == track ? cleared : 0))
                rows += 1 + fine_of(L, t, c);
            else if (t == track && c == code)
                rows += 1 + fine;
    return MAX_USED - rows;
}
