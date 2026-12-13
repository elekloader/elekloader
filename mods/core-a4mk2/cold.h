/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.15: cold blobs (cold.c), with no firmware address: byte blobs
 * marked "cold" stay on the eMMC, in an area of their own for each project
 * slot and for the working project. extio.c gives it the block device, the
 * region's first sector and the stamp. */
#ifndef CORE_A4MK2_COLD_H
#define CORE_A4MK2_COLD_H

#include "ext.h"                        /* struct ext_io, ext_crc32 (core-a4mk2's copy) */

#define COLD_SECTOR 512
#define COLD_PAY 500                    /* each data sector's bytes before its footer */
#define COLD_AREA 1288                  /* sectors an area: 2 header copies, the map, then the pool */
#define COLD_HDR 2
#define COLD_ENT 250                    /* map entries a map sector (2 bytes each) */
#define COLD_MAPS 6                     /* map sectors, each with two homes from sector COLD_HDR */
#define COLD_POOL (COLD_HDR + 2 * COLD_MAPS)    /* the pool's first sector; the pool runs to the area's end */
#define COLD_PSEC 1000                  /* the project's data sectors, from data sector 0 */
#define COLD_GSEC 64                    /* a global slot's data sectors, after the project's */
#define COLD_DATA (COLD_PSEC + 4 * COLD_GSEC)   /* logical data sectors (the pool holds 18 more) */
#define COLD_PMAX (COLD_PSEC * COLD_PAY)
#define COLD_GMAX (COLD_GSEC * COLD_PAY)
#define COLD_SLOTS 128                  /* areas 0..127 the slots', then the two working areas */
#define COLD_AREAS (COLD_SLOTS + 2)
#define COLD_NOBASE 0xffff
#define COLD_MAP ((COLD_DATA + 7) / 8)
#define COLD_FREE ((COLD_AREA + 7) / 8)

enum { CS_PROJECT, CS_GLOBAL, CS_N };

/* what the linked cold fields need: bytes of the project's record and of a
 * global slot's, and each scope's generation (a repack's data is not read) */
struct cold_layout {
    unsigned bytes[CS_N];
    unsigned char gen[CS_N];
};

struct cold {
    struct cold_layout l;
    unsigned first;                     /* the region's first sector */
    unsigned work;                      /* the working area (COLD_SLOTS or COLD_SLOTS + 1) */
    unsigned id, count;                 /* the stamp the working header carries */
    unsigned epoch;                     /* the working area's data sectors carry it */
    unsigned base;                      /* the slot clean sectors are read from, COLD_NOBASE none */
    unsigned bepoch;                    /* the base's data sectors carry it */
    unsigned char bpos;                 /* the base's committed header copy (0, 1) */
    unsigned short bhomes;              /* bit per map sector: its home in the base's committed copy */
    unsigned char ok;                   /* bit per scope: the base's sectors of it are this layout's */
    unsigned char live;                 /* the working header is written */
    unsigned seq;                       /* the working header's last copy */
    unsigned bad;                       /* sectors that failed their footer (stats) */
    unsigned copied;                    /* data sectors the last save wrote (stats) */
    unsigned char map[COLD_MAP];        /* data sectors changed since the load: in the working area */
    unsigned short bmap[COLD_DATA];     /* the base's committed map: data sector -> its sector, 0 zeros */
    unsigned char stage[COLD_SECTOR];
    unsigned char aux[COLD_SECTOR];     /* a save's free bitmap, a paste's map sector */
};

/* cold_load's and cold_boot's answers (ext.h's) */
/* EXT_LOADED: the slot or working header carries the stamp; EXT_DEFAULTS:
 * none does, every cold byte reads 0; EXT_FAILED: the device failed */

int cold_layout_from(struct cold_layout *l, unsigned w0, unsigned w1);
void cold_setup(struct cold *c, const struct cold_layout *l, unsigned first);
unsigned cold_where(const struct cold *c, unsigned scope, unsigned index, unsigned at, unsigned n);

int cold_new(struct cold *c, const struct ext_io *io, unsigned work, unsigned id, unsigned count, unsigned epoch);
int cold_load(struct cold *c, const struct ext_io *io, unsigned work, unsigned slot, unsigned id, unsigned count,
              unsigned epoch);
int cold_boot(struct cold *c, const struct ext_io *io, unsigned from, unsigned work, unsigned id, unsigned count);
int cold_save(struct cold *c, const struct ext_io *io, unsigned slot, unsigned id, unsigned count, unsigned epoch);
int cold_paste(struct cold *c, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count);
/* (core-a4mk2 0.15) cold_paste with the copy under the stamp (nid, ncount):
 * 1 copied, 0 from had none (to's area then has no header), -1 failed */
int cold_paste_as(struct cold *c, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count,
                  unsigned nid, unsigned ncount);
int cold_read(struct cold *c, const struct ext_io *io, unsigned off, unsigned char *buf, unsigned n);
int cold_write(struct cold *c, const struct ext_io *io, unsigned off, const unsigned char *buf, unsigned n);
int cold_clear(struct cold *c, const struct ext_io *io, unsigned a);
/* (core-a4mk2 0.15) the live base's sectors into the working area: 0 done, -1 failed */
int cold_detach(struct cold *c, const struct ext_io *io);

#endif
