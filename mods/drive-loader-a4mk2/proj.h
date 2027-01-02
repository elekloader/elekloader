/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3: per-project mods and storage (PROJECTS.md; TELOS parity step 3, design
 * signed off 2026-12-01; drive-loader-ar2 0.15's, ported). Each project slot has an entry in DL_DIR "/" PJ_DIR naming its mod list
 * and its own layout; loading a project whose list or layout isn't the running one asks LOAD
 * PROJECT MODS AND RESTART?, a sound or kit of another known layout converts into the live one, and the CCs and
 * knob runs stay unit-wide in /mods/.units (dstore.h).
 *
 * The first half is pure (bytes in, bytes out, the heap through dl_alloc): the entry, the known
 * index, the move lists, the converter and the prompt's list, which tests/drive_proj_host.c runs
 * against tests/drive_projects_model.py. The second half is the unit's: files, events, the prompt. */
#ifndef DL_PROJ_H
#define DL_PROJ_H

#include "dl.h"
#include "dstore.h"
#include "fs.h"                          /* DL_UNITS */

#define PJ_DIR ".projects"               /* in DL_DIR: the entries, the layouts, the index */
#define PJ_KNOWN "known"                 /* the conversion index */
#define PJ_LEGACY "legacy"               /* the layout every project from before the update was saved under */
#define PJ_AFTER "after"                 /* the slot a YES restarted for (what's still missing is said once) */
#define PJ_SLOTS 128
#define PJ_FORMAT 1
/* the mod bytes the converter moves, by scope (core-a4mk2 store.c: a sound keeps 32 bits, a kit 128) */
#define PJ_SOUND_BYTES 4
#define PJ_KIT_BYTES 16
#define PJ_BYTES(scope) ((scope) == 1 ? PJ_SOUND_BYTES : PJ_KIT_BYTES)

/* ---- the entry: DL_DIR/.projects/sNNN ------------------------------------------------------
 * +0 "DLPJ", u16 format 1, u8 slot, u8 flags, +8 u32 the layout ID, +12 u32 CRC-32 of the file with
 * this word 0, +16 the list: /mods/active's lines ("<name> <crc>\n"). PJ_IMAGE: no list, only the
 * layout the slot's image carries, kept so the sweep leaves its file. */
#define PJ_IMAGE 1
struct pj_entry {
    u8 slot;
    u8 flags;
    u32 layout;
    int n;                               /* lines */
    struct dl_choice *list;              /* from the heap (pj_entry_free) */
};
/* -> the file's bytes from the heap (*len), or 0 for no memory */
u8 *pj_entry_encode(const struct pj_entry *e, u32 *len);
/* -> 0 with e filled, or -1 for a file that isn't one (magic, format, size, CRC, a line too many) */
int pj_entry_decode(const u8 *p, u32 len, struct pj_entry *e);
void pj_entry_free(struct pj_entry *e);
/* the entry file's name below DL_DIR ("PJ_DIR/sNNN", 16 bytes) */
void pj_entry_name(char *out, int slot);
/* a layout file's ("PJ_DIR/Lxxxxxxxx", 20 bytes) */
void pj_layout_name(char *out, u32 id);

/* ---- the known index: DL_DIR/.projects/known ------------------------------------------------
 * +0 "DLKN", u16 format 1, u16 layouts, +8 u32 size, +12 u32 CRC-32 (this word 0), then per layout:
 * u32 ID, u32 flashed ID, u8 ancestors, u8 sound generation, u8 kit generation, u8 0, u16 fields,
 * u8 and u8 the flashed
 * build's sound and kit generations (0 from a loader before 0.13), the ancestors (u32 each), then its sound and kit fields, live then parked, as .store's field
 * records (u8 scope, u8 bits, u16 offset, u32 init, u8 and u8 the names' lengths, u16 0, the names,
 * zeros to 4). An empty index is 16 bytes. */
/* index + the layout whose .store bytes are lay (its record replacing one of its ID) -> a new index
 * from the heap (*len); index may be 0 (none yet). 0 for a bad layout or no memory. */
u8 *pj_known_add(const u8 *index, u32 nindex, const u8 *lay, u32 nlay, u32 *len);
/* index without the layout id -> a new index from the heap (*len), 0 for a bad index or no memory */
u8 *pj_known_drop(const u8 *index, u32 nindex, u32 id, u32 *len);
/* -> how many layouts, or -1 for a bad index */
int pj_known_count(const u8 *index, u32 nindex);

/* ---- the converter's table (built at boot against the live layout) -------------------------- */
#define PJ_MASK 16                       /* an item's mod bits, at most */
struct pj_move {
    u16 src, dst;                        /* bit offsets, most significant first */
    u8 bits;
};
struct pj_layout {
    u32 id, flashed;
    u32 anc[DS_MAX_IDS];
    u8 nanc, gen[2];                     /* [0] sound, [1] kit */
    u8 moved;                            /* the loader had repacked one: same_places (proj.c) needs the record */
    u16 nmv[2];
    struct pj_move *mv[2];
    u8 keep[2][PJ_MASK];                 /* the flashed build's bits that stay where they are */
};
struct pj_table {
    u32 n;
    struct pj_layout *l;                 /* from the heap */
};
/* the index's layouts, each field matched against the live layout's (live is its .store bytes:
 * fields or parked, by scope, mod id, symbol, bits and init; else a place the flashed build lists) -> 0, or -1 (a
 * bad file, no memory). fl: dl_store_flashed. */
int pj_table_build(struct pj_table *t, const u8 *index, u32 nindex, const u8 *live, u32 nlive,
                   const struct ds_flashed *fl);
void pj_table_free(struct pj_table *t);
/* the layout an item of (id, gen) in scope (STORE_SOUND 1, STORE_KIT 2) was written by: one whose ID
 * or an ancestor's is id, with that generation. -> its index, or -1 */
int pj_table_find(const struct pj_table *t, int scope, u32 id, u32 gen);
/* the converter (ev_store_adopt): bits (sound PJ_SOUND_BYTES, kit PJ_KIT_BYTES, most significant bit first) moved to
 * the live layout's places in place, the flashed build's bits kept when the flashed IDs match
 * (or its layout record lists them and the layout's flashed ID is an ancestor of the live one, not repacked since),
 * everything else zeroed; mask (or 0) gets a 1 for each live bit the conversion wrote, so the
 * adopt handler sets only those. -> 1 converted, 0 not known (bits unchanged). RAM only. */
int pj_convert(const struct pj_table *t, int scope, u32 id, u32 gen, u8 *bits, u8 *mask);

/* ---- the prompt's list (TELOS's symbols) ----------------------------------------------------- */
enum { PJ_ON = '+', PJ_OFF = '-', PJ_VER = '~', PJ_GONE = '?', PJ_OTHER = '!' };
struct pj_line {
    char sym;                            /* PJ_* */
    char name[DL_LINE_NAME_MAX];         /* the line's file name, without ".lib/" */
};
/* The entry against the running set (the report after a YES counts its ? and ! lines): the entry's lines the running set lacks (+, or ~ for a name it runs
 * in another version, ? not in the library, ! in it but another version), then the running lines the
 * entry lacks (-). have(name) gives the library entry's CRC-32 as /mods/active would name it, or -1
 * when there is none. out may be 0 (count only). -> how many */
typedef s32 (*pj_have_fn)(const char *name, u32 *crc);
int pj_diff(const struct dl_choice *want, int nwant, const struct dl_choice *run, int nrun,
            pj_have_fn have, struct pj_line *out, int max);
/* the same set: every line of one is a line of the other (names and CRCs, in any order) */
int pj_same_list(const struct dl_choice *a, int na, const struct dl_choice *b, int nb);
/* the line of v named name, -1 none */
int pj_find_line(const struct dl_choice *v, int n, const char *name);

/* FORGET DATA in per-project mode: the forgotten layout (.store bytes) under a new ID, its old one its
 * first ancestor, so the project's saved items still read and no other project's layout file changes.
 * -> new bytes from the heap (*len), 0 for a bad file or no memory */
u8 *pj_rekey(const u8 *lay, u32 nlay, u32 *len);

/* ---- the unit's side (proj.c, below the pure part) ------------------------------------------- */
extern u8 pj_mode;                       /* per-project mode: the core has the hooks and the boot placed storage */
extern u8 pj_not_loaded;                 /* NO was answered: the MODS page shows PROJECT MODS NOT LOADED */
extern u32 pj_stats[4];                  /* .status: known layouts, entries, migrated (0/1), writes failed */
void pj_boot(void);                      /* boot.c, after the store's write */
void pj_tick(void *ctrl);                /* dl_tick */
int pj_key(void *ev);                    /* dl_key: 1 from a YES to the restart (stock's window has the prompt's keys) */
int pj_enc(void *ev);
int pj_guarded(void);                    /* the project is kept (guarded, or NO): FORGET DATA refused */
/* page.c's FORGET DATA: the rewritten .store (*p, *len) under a new ID, before it is written (*p
 * replaced, the old one freed), and once it is written the live project's entry follows. */
void pj_forget_rekey(u8 **p, s32 *len);
void pj_forgot(const u8 *lay, u32 len);
int pj_prompt_up(void);

#endif
