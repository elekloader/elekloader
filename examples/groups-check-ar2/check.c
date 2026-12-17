/* SPDX-License-Identifier: GPL-2.0-or-later */
/* groups-check: smpl-machines' groups, icons and dividers (mod.json's
 * description has the expected list). The ids go GRP A1 0, GRP B1 1,
 * GRP A2 2, GRP NONE 3, so the list's order is by group, not by id. */
#include <stdint.h>
#include "analog-rytm-mk2/smpl.h"

SMPL_MACHINES;

#define KNOBS {{"TUN", 0, 0, 0, 0, 0, 0}, {"FIN", 0, 0, 0, 0, 0, 0}, {"SMP", 0, 0, 0, 0, 0, 0}, \
               {"BR", 0, 0, 0, 0, 0, 0}, {"STA", 0, 0, 0, 0, 0, 0}, {"END", 0, 0, 0, 0, 0, 0}, \
               {"LOP", 0, 0, 0, 0, 0, 0}, {"LEV", 0, 0, 0, 0, 0, 0}}
#define MACHINE(i, name, group) {SMPL_MACHINE(i), name, "GRP", 0xff, SMPL_FREE, SMPL_WAVEFORM, 0, 0, KNOBS, group}

const struct smpl_machine gc_a1 = MACHINE(0, "GRP A1", "TEST A");
const struct smpl_machine gc_b1 = MACHINE(1, "GRP B1", "TEST B");
const struct smpl_machine gc_a2 = MACHINE(2, "GRP A2", "TEST A");
const struct smpl_machine gc_none = MACHINE(3, "GRP NONE", 0);

/* 13 x 9: an outline (bit 31 the bottom row, bit 23 the top) */
#define EDGE 0xff800000u
#define RIM 0x80800000u
static const uint32_t outline[13] = {EDGE, RIM, RIM, RIM, RIM, RIM, RIM, RIM, RIM, RIM, RIM, RIM, EDGE};
/* 13 x 12: a checkerboard */
#define C0 0xaaa00000u
#define C1 0x55500000u
static const uint32_t checker[13] = {C0, C1, C0, C1, C0, C1, C0, C1, C0, C1, C0, C1, C0};
/* 13 x 9 solid: the losing declaration of TEST A */
static const uint32_t solid[13] = {EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE, EDGE};

static const struct smpl_art art_a = {13, 9, outline}, art_b = {13, 12, checker}, art_lose = {13, 9, solid};
const struct smpl_group gc_group_a = {"TEST A", &art_a};
const struct smpl_group gc_group_b = {"TEST B", &art_b};
const struct smpl_group gc_group_a_lose = {"TEST A", &art_lose};
