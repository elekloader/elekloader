/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* sample-mute-check: a test for core-ar2 0.23's ev_sample_intake and
 * core_sample_mute (mods/core-ar2/SKIPS.md, "The sample-layer mute (0.23)").
 * Every slot's sample-layer starts drive it, whatever their source (the
 * sequencer, pads, MIDI, a shared voice's other track). Per slot it
 * alternates two kinds of mute window:
 *
 *   A  opens in the block of a start (the trig in the first muted block) and
 *      lasts A_BLOCKS blocks;
 *   B  opens B_WAIT blocks after a start and lasts up to and including the
 *      block of the next start (the trig in the last muted block).
 *
 * At each intake it checks the block before: a muted slot must have +0x28
 * and +0x29 at 0 and an output of zeros (a violation otherwise); the block
 * after a B window's last must have +0x28 at 1 (the trig sounds from the
 * first unmuted block). Outside windows it counts blocks with sound, which
 * proves the samples play at all. Results in smc, from dump. */

#include <stdint.h>
#include "analog-rytm-mk2/voice.h"

#define SLOTS 8
#define SLOT(v) ((const volatile uint8_t *)(0x80005b30 + 0x5c * (v)))
#define OUT(v) ((const volatile int32_t *)(0x800067f8 + 0x80 * (v)))
#define A_BLOCKS 32
#define B_WAIT 16

enum { IDLE, A_OPEN, B_WAITING, B_OPEN, B_CHECK };

struct smc_slot {
    uint32_t starts;        /* start bits seen */
    uint32_t a_windows, b_windows;
    uint32_t muted_blocks;  /* blocks this mod stored 1 for */
    uint32_t bad_muted;     /* a muted block with +0x28, +0x29 or sound */
    uint32_t b_resumed;     /* B windows whose trig sounded next block */
    uint32_t b_missed;      /* ... and those whose did not */
    uint32_t loud_blocks;   /* unmuted blocks with sound (the precondition) */
    uint32_t last_bad;      /* the last violation: +0x28 << 16 | +0x29 << 8 | sound */
};

struct smc {
    uint32_t magic;         /* 'SMC1' */
    uint32_t blocks;
    uint32_t mutes_at_start; /* core_sample_mutes at the first block */
    uint32_t mutes_now;      /* and at this block's start: the difference is the sum
                              * of muted_blocks less muted_now */
    uint32_t muted_now;      /* the slots this block's call muted */
    struct smc_slot slot[SLOTS];
};

struct smc smc = {0x534d4331};

static uint8_t state[SLOTS], muted_last[SLOTS];
static uint32_t count[SLOTS];
static uint8_t kind_b[SLOTS];   /* the next window is B */

static int sounding(int v)
{
    const volatile int32_t *o = OUT(v);
    int i;
    for (i = 0; i < 32; i++)
        if (o[i])
            return 1;
    return 0;
}

void smc_intake(uint32_t *masks)
{
    uint32_t starts = masks[CORE_INTAKE_START];
    int v;
    if (!smc.blocks++)
        smc.mutes_at_start = core_sample_mutes;
    smc.mutes_now = core_sample_mutes;
    smc.muted_now = 0;
    for (v = 0; v < SLOTS; v++) {
        struct smc_slot *r = &smc.slot[v];
        int start = (starts >> v) & 1, mute = 0, snd = sounding(v);
        /* the block before */
        if (muted_last[v]) {
            if (SLOT(v)[0x28] || SLOT(v)[0x29] || snd) {
                r->bad_muted++;
                r->last_bad = (uint32_t)SLOT(v)[0x28] << 16 | (uint32_t)SLOT(v)[0x29] << 8 | (uint32_t)snd;
            }
        } else if (snd)
            r->loud_blocks++;
        if (state[v] == B_CHECK) {
            if (count[v]++ == 1) {  /* the first unmuted block has run its setup */
                if (SLOT(v)[0x28])
                    r->b_resumed++;
                else
                    r->b_missed++;
                state[v] = IDLE;
            }
        }
        if (start)
            r->starts++;
        /* this block */
        switch (state[v]) {
        case IDLE:
            if (!start)
                break;
            if (kind_b[v]) {
                state[v] = B_WAITING;
                count[v] = 0;
            } else {
                state[v] = A_OPEN;
                count[v] = 0;
                r->a_windows++;
            }
            kind_b[v] ^= 1;
            break;
        case A_OPEN:
            break;
        case B_WAITING:
            if (start)          /* too soon for a B window: start over */
                count[v] = 0;
            else if (++count[v] >= B_WAIT) {
                state[v] = B_OPEN;
                r->b_windows++;
            }
            break;
        default:
            break;
        }
        if (state[v] == A_OPEN) {
            mute = 1;
            if (++count[v] >= A_BLOCKS)
                state[v] = IDLE;
        } else if (state[v] == B_OPEN) {
            mute = 1;
            if (start) {        /* the trig in the last muted block */
                state[v] = B_CHECK;
                count[v] = 0;
            }
        }
        if (mute) {
            core_sample_mute[v] = 1;
            r->muted_blocks++;
            smc.muted_now++;
        }
        muted_last[v] = (uint8_t)mute;
    }
}
