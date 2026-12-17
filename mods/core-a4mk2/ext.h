/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.28 (and core-a4mk2 0.14, built from this source with its own
 * EXT_ widths): the project's extension (ext.c), with no firmware address:
 * the records, their handles, and the sectors they go to the eMMC in. The
 * glue (extio.c) gives it the RAM, the block device and the items' handles. */
#ifndef CORE_AR2_EXT_H
#define CORE_AR2_EXT_H

enum { XS_PROJECT, XS_GLOBAL, XS_SOUND, XS_KIT, XS_PATTERN, XS_TRACK, XS_N };
enum { XG_SOUND, XG_KIT, XG_GLOBAL, XG_TRACK, XG_PATTERN, XG_PROJECT, XG_N };   /* __xgen1, __xgen2 order */

#define EXT_SECTOR 512
#define EXT_PAY 504                     /* each payload sector's bytes before its footer */
#define EXT_MAXSEC 4096                 /* 2 MiB */
#define EXT_MAPN 3296                   /* sectors a working header's map covers (412 bytes); past it every one is written */
#define EXT_HDRS 2                      /* a slot: header copies at sectors 0 and 1 */
#define EXT_MAPE 252                    /* a slot's map entries a map sector holds (2 bytes each) */
#define EXT_MAPS 17                     /* map sectors: 17 x 252 entries cover EXT_MAXSEC */
#define EXT_POOL (EXT_HDRS + 2 * EXT_MAPS)   /* a slot's first data sector (each map sector has two homes) */
#define EXT_SLOTSEC (1 + EXT_MAXSEC - EXT_POOL)  /* the most sectors (header and payload) a slot holds: 4061 */
#define EXT_DRUNS 8                     /* ext_drain: a header after at most this many runs naming new sectors */
#define EXT_RGAP 8                      /* a read run takes up to this many unasked sectors between two it needs */
#define EXT_RUN 128                     /* sectors one write_n or read_n call takes: 64 KiB, the block driver's one transfer (store.py's EXT_RUN; the RAM after the clip) */
/* the device's: a pattern's tracks and each scope's handle width (store.py's
 * "ext" "tracks" and "handle_bits"); the Rytm's unless the core's cflags say
 * others (core-a4mk2 0.14: 6 tracks, sound 11 bits) */
#ifndef EXT_TRACKS
#define EXT_TRACKS 13
#endif
#ifndef EXT_BITS_SOUND
#define EXT_BITS_SOUND 12
#endif
#ifndef EXT_BITS_KIT
#define EXT_BITS_KIT 9
#endif
#ifndef EXT_BITS_PATTERN
#define EXT_BITS_PATTERN 8
#endif
/* the records each handle scope keeps (store.py's "records"): as many as a
 * project's items name at once; the Rytm's 12 sounds a kit unless the core's
 * cflags say others (core-a4mk2 0.14: 4) */
#ifndef EXT_RECORDS_SOUND
#define EXT_RECORDS_SOUND (2 * 128 * 12 + 128 + 2 * 12)
#endif
#ifndef EXT_RECORDS_KIT
#define EXT_RECORDS_KIT (2 * 128 + 2)
#endif
#ifndef EXT_RECORDS_PATTERN
#define EXT_RECORDS_PATTERN (1 + 128 + 2)
#endif
#define EXT_HSOUND 0                    /* bit of handle h in the handle maps: base + h */
#define EXT_HKIT (EXT_HSOUND + (1 << EXT_BITS_SOUND))
#define EXT_HPATTERN (EXT_HKIT + (1 << EXT_BITS_KIT))
#define EXT_HMAX (EXT_HPATTERN + (1 << EXT_BITS_PATTERN))
#define EXT_MAXREC 4095                 /* records a scope may have in a header */
#define EXT_NOHOME 0xffff               /* struct ext's home: records saved to no slot */

/* what the linked fields need (store.ext_geometry): bytes a record, records,
 * first payload byte on the card, per XS_ scope; records to a sector's
 * payload (0: a record takes span sectors). In RAM each scope's records run
 * back to back from ram, no filler (store.ext_geometry's 'packed'). A
 * pattern's 13 tracks have records of their own under its handle:
 * XS_TRACK's (h - 1) * 13 + t + 1 */
struct ext_geo {
    unsigned rec[XS_N], count[XS_N], at[XS_N], per[XS_N], span[XS_N], ram[XS_N];
    unsigned char gen[XG_N];
    unsigned sectors;                   /* the header and the payload's; 0: no extension */
    unsigned bytes;                     /* the records' bytes in RAM */
};

/* the block device; read and write return 0 when done. mask and unmask
 * keep the audio interrupt out while a sector is copied */
struct ext_io {
    int (*read)(void *ctx, unsigned sector, unsigned char *buf);
    int (*write)(void *ctx, unsigned sector, const unsigned char *buf);
    unsigned (*mask)(void *ctx);
    void (*unmask)(void *ctx, unsigned was);
    void *ctx;
    unsigned (*slot)(void *ctx, unsigned n);   /* project slot n's first sector, 0 none (a working copy's home) */
    /* n consecutive sectors from buf in one call (0: write's, a sector at a time) */
    int (*write_n)(void *ctx, unsigned sector, unsigned n, const unsigned char *buf);
    /* n consecutive sectors into buf in one call (0: read's, a sector at a time) */
    int (*read_n)(void *ctx, unsigned sector, unsigned n, unsigned char *buf);
};

struct ext {
    struct ext_geo g;
    unsigned char *pay;                 /* the records in RAM, back to back (g.ram) */
    unsigned cursor;                    /* the next sector ext_tick looks at */
    unsigned dropped;                   /* writes a full scope dropped */
    unsigned reused;                    /* held records a full scope gave again before a save */
    unsigned bad;                       /* sectors the last load found bad */
    unsigned junk, sjunk;               /* items the last scan saw naming no record of this layout; a scan's count */
    unsigned home;                      /* the slot the records were saved to (the header's), EXT_NOHOME none */
    unsigned char dirty[EXT_MAXSEC / 8];
    unsigned char used[EXT_HMAX / 8];   /* named by an item (the last scan, and records given since) */
    unsigned char shared[EXT_HMAX / 8]; /* named twice in the last scan */
    unsigned char held[EXT_HMAX / 8];   /* not to be given before the next save */
    unsigned char sused[EXT_HMAX / 8];  /* a scan's marks until ext_scan_end */
    unsigned char sshared[EXT_HMAX / 8];
    unsigned char keep[EXT_HMAX / 8];   /* named by a stored copy the scan does not see (named) */
    unsigned char scanning;             /* a scan is between its begin and its end */
    unsigned char pending;              /* ext_restage: the header waits until every sector is written */
    unsigned pend_id, pend_count;       /* the stamp it will carry */
    unsigned char wvalid;               /* the working header on the device is ours, under (wid, wcount) */
    unsigned char wstale;               /* a sector its map leaves out was written: the header again */
    unsigned char druns;                /* ext_drain's runs since a sector new to the map: its header at EXT_DRUNS */
    unsigned wid, wcount;
    unsigned char wmap[EXT_MAPN / 8];   /* sectors written to the working copy since the last clear or restage */
    unsigned char lmap[EXT_MAPN / 8];   /* a header's map being read or built */
    unsigned char stage[EXT_SECTOR];
    unsigned char stage2[EXT_SECTOR];   /* a slot's map sector being read or copied */
    unsigned char wover;                /* the working header is format 5: what its map leaves out is the home slot's */
    /* the home slot's copy the records were last loaded from or saved as (mbase its first sector, 0 none): its
     * stamp, its header copy's position and sequence, which home each map sector is in, and its map (smap: 2
     * bytes a payload sector, big-endian, in the RAM after the payload); sdirty, the sectors that may differ
     * from it */
    unsigned mbase, mid, mcount, mpos, mseq, mhome;
    unsigned char *smap;
    unsigned char sdirty[EXT_MAXSEC / 8];
    unsigned char sfree[EXT_MAXSEC / 8];   /* a save's free data sectors; a copy's pool sectors to copy */
    unsigned wrote;                     /* data sectors the last slot save wrote (stats) */
    /* a run of consecutive sectors waiting for one write_n: their bytes in run (EXT_RUN sectors, 0 none:
     * each goes out alone), the first's number, how many, each one's payload number and dirty map */
    unsigned char *run;
    unsigned run_at, run_n, run_work;
    unsigned short run_s[EXT_RUN];
    /* a full scope's retry: marks with ext_keep each record a copy outside the
     * scan names (the stored project a recall restores), or 0 */
    void (*named)(struct ext *x);
};

/* ext_load's answers */
#define EXT_LOADED 0                    /* the stamp matches: the records are back */
#define EXT_DEFAULTS 1                  /* no extension, or another project's: every record at defaults */
#define EXT_FAILED 2                    /* the device failed: every record at defaults */

void ext_geo_from(struct ext_geo *g, unsigned xsz1, unsigned xszg, unsigned xszp, unsigned xsz3, unsigned xgen1,
                  unsigned xgen2);
void ext_setup(struct ext *x, unsigned char *ram, const struct ext_geo *g);
unsigned ext_ram_bytes(const struct ext_geo *g);
unsigned char *ext_rec(struct ext *x, unsigned scope, unsigned h);
unsigned char *ext_track(struct ext *x, unsigned h, unsigned t);
unsigned ext_handles(const struct ext *x, unsigned scope);
void ext_touch(struct ext *x, const unsigned char *at, unsigned len);
unsigned ext_get(const unsigned char *rec, unsigned o, unsigned w);
void ext_put(unsigned char *rec, unsigned o, unsigned w, unsigned v);

void ext_clear(struct ext *x);
void ext_scan_begin(struct ext *x);
void ext_scan_mark(struct ext *x, unsigned scope, unsigned h);
void ext_scan_end(struct ext *x);
int ext_shared(const struct ext *x, unsigned scope, unsigned h);
void ext_mark_shared(struct ext *x, unsigned scope, unsigned h);
void ext_keep(struct ext *x, unsigned scope, unsigned h);
unsigned ext_alloc(struct ext *x, unsigned scope);
unsigned ext_clone(struct ext *x, unsigned scope, unsigned h);
void ext_settle(struct ext *x);
void ext_cleanup(struct ext *x);

int ext_load(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count);
int ext_write_all(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count);
int ext_write_header(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count);
int ext_flush(struct ext *x, const struct ext_io *io, unsigned base);
int ext_save(struct ext *x, const struct ext_io *io, unsigned base, unsigned oid, unsigned ocount, unsigned id,
             unsigned count);
int ext_rebase(struct ext *x, const struct ext_io *io, unsigned wbase, unsigned id, unsigned count);
int ext_detach(struct ext *x, const struct ext_io *io, unsigned wbase, unsigned id, unsigned count);
int ext_copy(struct ext *x, const struct ext_io *io, unsigned from, unsigned to, unsigned id, unsigned count);
int ext_tick(struct ext *x, const struct ext_io *io, unsigned base);
int ext_due(const struct ext *x);
int ext_drain(struct ext *x, const struct ext_io *io, unsigned base);
int ext_restage(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count);
#ifdef EXT_RESTAMP
int ext_restamp(struct ext *x, const struct ext_io *io, unsigned base, unsigned id, unsigned count, unsigned nid,
                unsigned ncount, unsigned home);
#endif
unsigned ext_crc32(const unsigned char *p, unsigned n);

#endif
