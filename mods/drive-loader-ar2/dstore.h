/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drive Loader: +Drive storage, the boot allocator and /mods/.store (docs/DRIVE.md, "+Drive
 * storage"). A port of elekloader/drive_store.py, rule for rule: the same inputs give the same
 * placements, table entries and .store bytes (tests/drive_store_host.c replays
 * js/test/drivestore-vectors.json). Pure: memory only through dl_alloc and dl_free, no files.
 *
 * The notes drive_store.py writes for a person are not made here; .status gives counts. */
#ifndef DSTORE_H
#define DSTORE_H
#include "dl.h"

#define DS_SCOPES 6                      /* sound, kit, global, track, pattern, project (1..6) */
#define DS_ALL 14                        /* and their extension scopes, xsound .. xproject (7..12; core-ar2 0.28),
                                          * and the cold scopes (core-ar2 0.29): */
#define DS_CPROJECT 13                   /* cproject and cglobal here, 14 and 15 in .store and the layout ID */
#define DS_CGLOBAL 14                    /* (store.py SCOPE_NUM; 13 is SC_TABLE) */
#define DS_FIRST_CODE 42                 /* the Analog Rytm MKII's lock codes, 42..127 */
#define DS_LAST_CODE 127
#define DS_MAX_IDS 15                    /* ancestors kept */
#define DS_MAX_INITS 63                  /* core_field_inits' slots 1..63 */
#define DS_MAX_BITS 32
#define DS_PINS 1                        /* a field's "offset" is placed (struct ds_want's pinned, pin) */
#define DS_NAME_MAX 255                  /* a mod id or a symbol in .store, in bytes */
/* the loader's own room for a .store it reads (a file past it reads as none: a fresh placement) */
#define DS_MAX_FIELDS 512                /* fields, and again parked fields */
#define DS_MAX_TAGS 256                  /* codes, freed codes, CCs, freed CCs: each */
#define DS_MAX_FILE 0x10000              /* /mods/.store's most bytes */
#define DS_FORMAT 1
#define DS_FORMAT_EXT 5                  /* format 4 with the extension scopes (written when the build keeps them) */
#define DS_FORMAT_COLD 6                 /* format 5 with the cold scopes (written when the build keeps them) */
#define DS_FORMAT_KNOBS 4                /* format 1 and the +Drive mods' knob runs (written only when it has
                                          * any): the Rytm's, as format 3 is the A4's format 2 with them */
#define DS_MAX_KNOBS 512                 /* knob runs, and again freed runs, a .store keeps */
#define DS_KNOB_TOP 0xFFFF               /* store.KNOB_TOP */
#define DS_FLAG_POOLS 1                 /* the header's flags (+6) bit 0: the +Drive mods' pool ids follow the
                                          * knob runs (format 4 or later; written only when it has any) */
#define DS_MAX_POOL_IDS 512              /* pool ids, and again freed ones, a .store keeps */
#define DS_FLAG_MACHINES 2               /* the header's flags (+6) bit 1: the +Drive mods' machine slots follow the
                                          * pool ids (format 4 or later; written only when it has any) */
#define DS_MAX_MACHINES 64               /* machine slots, and again freed ones, a .store keeps */

/* core_lock_codes' flags */
#define DS_LFO_FLAG 0x100
#define DS_SMOOTH_OFF 0x200
#define DS_ROUTE_FLAG 0x400
#define DS_LFO_DST_BITS 7                /* the core's LFO destination fields (store.py lock_dst) */

/* a declared field's flags (mod.json "storage") */
enum { DS_LOCK = 1, DS_CC = 2, DS_LFO = 4, DS_ROUGH = 8, DS_ROUTE = 16, DS_HANDLE = 32,
       DS_COLD = 64 };                   /* a cold blob ("cold": true, core-ar2 0.29) */

/* the extension (store.py: EXT_PAYLOAD, EXT_SECTORS, WIDE, SC_TABLE, MAX_BLOB, MAX_COUNT, FIELDS_TABLE's kinds) */
#define DS_EXT_PAYLOAD 504               /* a sector's bytes before its footer */
#define DS_EXT_SECTORS 4061              /* a slot's 2 MiB less its 2 header copies and 34 map sectors (ext.h EXT_SLOTSEC) */
#define DS_EXT_RUN 128                   /* sectors core-ar2 writes in one call: their staging after the clip (ext.h EXT_RUN) */
#define DS_PAGE (8 * DS_EXT_PAYLOAD)     /* the bits no extension field but a blob crosses */
#define DS_EXT_ROOM ((DS_EXT_SECTORS - 1) * DS_PAGE)   /* an extension scope's room in bits */
#define DS_WIDE 0x10000                  /* an extension field from this bit on takes a core_ext_fields entry */
#define DS_SC_TABLE 13                   /* a descriptor's scope for one: bits 0..15 index core_ext_fields */
#define DS_MAX_BLOB (1u << 21)
#define DS_MAX_COUNT (1u << 16)
enum { DS_KIND_FIELD, DS_KIND_ARRAY, DS_KIND_BLOB, DS_KIND_COLD };
/* the cold area's parts (core-ar2 0.29, cold.h COLD_PMAX, COLD_GMAX), in bits */
#define DS_COLD_PAY 500
#define DS_COLD_PROOM (1000 * DS_COLD_PAY * 8)
#define DS_COLD_GROOM (64 * DS_COLD_PAY * 8)
/* a field's "inline" (store.parse_inline): the default "prefer", true, false */
enum { DS_PREFER, DS_INLINE, DS_OUTLINE };
/* a keyed field's key (drive_store.KEYS): one value per scene, performance, sample slot or step, laid out as
 * the array (a sample's: or blob) it stands for; .store's number in a field record's fourth byte, its
 * core_ext_fields flag (store.py's SCENE_FLAG, PERF_FLAG, SAMPLE_FLAG, STEP_FLAG) */
enum { DS_KEY_NONE, DS_KEY_SCENE, DS_KEY_PERF, DS_KEY_SAMPLE, DS_KEY_STEP, DS_KEYS };
#define DS_KEY_FLAGS {0, 1u << 22, 1u << 21, 1u << 23, 1u << 20}
#define DS_MAX_KEYED 32                  /* scene, perf and step fields a core keeps, each (scenekeep.c SK_MAX) */
#define DS_SAMPLE_IDS "core_sample_ids"  /* the core's sample identities (store.SAMPLE_IDS): a project blob */
#define DS_SAMPLE_IDS_BYTES (16 * 128)

/* what fit() finds short, in the order it checks them */
enum { DS_W_SOUND, DS_W_KIT, DS_W_GLOBAL, DS_W_TRACK, DS_W_PATTERN, DS_W_PROJECT, DS_W_EXT, DS_W_CPROJECT,
       DS_W_CGLOBAL, DS_W_FIELDS_TABLE, DS_W_SCENE, DS_W_PERF, DS_W_STEP, DS_W_CODES, DS_W_CODES_TABLE,
       DS_W_INITS_TABLE, DS_W_HANDLES_TABLE, DS_W_SAMPLE, DS_W_OFFSET, DS_W_N };
extern const char *const ds_what[DS_W_N];   /* "sound" ... "extension", "cproject", "cglobal", "core_ext_fields",
                                             * "scene-fields", "perf-fields", "step-fields", "codes",
                                             * "core_lock_codes" ..., "sample-fields" (a core that keeps none),
                                             * "offset" (a field's "offset" not all there: before it in fit) */

struct ds_field;
struct ds_tag;
#define DS_MAX_LISTED 1024               /* the fields a build's layout record lists at most (link.py) */

/* The flashed build, as the boot sees it (drive_store.Base). */
struct ds_base {
    u32 room[DS_SCOPES], used[DS_SCOPES], gen[DS_SCOPES];   /* the descriptor's storage record */
    u32 flashed_id;                      /* core_store_ids[0] as flashed */
    const u32 *anc;                      /* its ancestors (core_store_ids[1..]) */
    u32 nanc;
    const u8 *codes;                     /* core_lock_codes' flashed entries: {descriptor, code | flags} */
    u32 ncodes;
    const u8 *ccs;                       /* core_lock_ccs' flashed entries: {descriptor, CC} */
    u32 nccs;
    u32 inits;                           /* core_field_inits' flashed entries */
    s32 spare[5];                        /* spare entries: codes, CCs, inits, handles, core_ext_fields; -1 no table */
    u32 live_dst;                        /* the core keeps its LFO destinations live (core_lfo_dsts) */
    const char *core;                    /* the core's id: its LFO destination fields' mod */
    /* core-ar2 0.28: the descriptor's extension record, has_ext 0 without one */
    u32 has_ext;
    u32 xused[DS_SCOPES], xgen[DS_SCOPES];   /* each extension scope's flashed bits and generation */
    u32 xsectors;                        /* a project's extension: the budget */
    u32 nfields;                         /* core_ext_fields' flashed entries */
    /* core-ar2 0.29: the record's cold rows (with core_ext_cold), has_cold 0 without them; only with has_ext */
    u32 has_cold;
    u32 cused[2], cgen[2];               /* cproject's and cglobal's flashed bits and generation */
    /* keyed fields: the keys the core keeps for loaded mods too (bit k for DS_KEY_*, from its exports
     * core_scene_moved, core_perf_moved, core_step_moved, core_sample_field), and the flashed core_ext_fields
     * entries of each key */
    u32 keeps;
    u32 fkeys[DS_KEYS];
    /* the descriptor's layout record (ABI 1.5; Base.layout), has_lay 0 without one: the lockfile's fields, home 1
     * for a freed one (a loaded field may take its place back; an empty mod: bits given out since forgotten), and
     * its freed lock codes */
    u32 has_lay;
    const struct ds_field *lf;
    u32 nlf;
    const struct ds_tag *lc;
    u32 nlc;
};
enum { DS_T_CODES, DS_T_CCS, DS_T_INITS, DS_T_HANDLES, DS_T_FIELDS };

/* One declared field of a chosen mod. A set is given in mod id order (byte order), each mod's
 * fields in its declaration order; names are NUL-terminated and live as long as the call. */
struct ds_want {
    const char *mod, *sym;
    u8 scope;                            /* 1..6 */
    u8 bits;                             /* 1..32 */
    u8 flags;                            /* DS_* */
    u8 where;                            /* DS_PREFER, DS_INLINE, DS_OUTLINE */
    u32 init;
    u32 count, bytes;                    /* an array's elements, a blob's bytes (bits 8); else 0 */
    u8 key;                              /* DS_KEY_*: the scope it was declared in, expanded (dlink.c) */
    u8 pinned;                           /* an "offset": the field's first bit is pin, wherever it goes */
    u32 pin;
};

/* fit(), one refusal at a time: the first short resource of the set (the entries with off[i]
 * zero; off may be 0 for all), and the last mod in id order that uses it. -> 1 with *s filled,
 * 0 when the set fits. */
struct ds_short {
    u32 victim;                          /* a want index of the mod to refuse */
    u32 what;                            /* DS_W_* */
    s32 need, have;
};
int ds_fit_one(const struct ds_base *b, const struct ds_want *w, u32 n, const u8 *off, struct ds_short *s);

/* /mods/.store, decoded (drive_store's state). */
struct ds_field {
    const char *mod, *sym;
    u8 scope, bits;                      /* scope 1..14 (DS_CPROJECT, DS_CGLOBAL) */
    u8 kind;                             /* DS_KIND_*: DS_KIND_COLD in a cold scope */
    u8 placed;                           /* the allocator's own: off holds a place */
    u8 home;                             /* on the place the flashed build keeps for it: not in .store */
    u8 key;                              /* DS_KEY_* (.store's fourth byte of a format 5 or 6 record) */
    u32 off;
    u32 init;
    u32 more;                            /* an array's elements, a blob's bytes */
};
struct ds_tag {                          /* a code or a CC and its field */
    const char *mod, *sym;
    u8 v;
};
struct ds_knob {                         /* a mod's run of knob ids (store.knobs) */
    const char *mod;
    u32 first, count;
};
struct ds_pid {                          /* an id a mod holds in an id pool (store.pool_ids) */
    const char *pool, *mod;
    u16 id, index;
};
struct ds_mach {                         /* a hidden machine slot a mod's machine holds (store.machines) */
    const char *mod;
    u8 slot, index, knobs, pad;
};
struct ds_state {
    u32 flashed_id, id;
    u8 next_code;
    u8 ext;                              /* format 5: the extension scopes are there */
    u8 cold;                             /* format 6: and the cold scopes */
    u8 fgen[DS_ALL], gen[DS_ALL];
    u32 low[DS_ALL];                     /* an extension scope's: its end, the highest bit given out */
    u16 listed[DS_ALL];                  /* an item scope's bits from its low mark up the build lists, by .store */
    u32 nids;
    u32 ids[255];
    u32 nf, npk, ncd, nfcd, ncc, nfcc;
    struct ds_field f[DS_MAX_FIELDS], pk[DS_MAX_FIELDS];
    struct ds_tag cd[DS_MAX_TAGS], fcd[DS_MAX_TAGS], cc[DS_MAX_TAGS], fcc[DS_MAX_TAGS];
    u32 nkn, nfkn, next_knob;            /* format 4: the knob runs, the freed runs, the next id */
    struct ds_knob kn[DS_MAX_KNOBS], fkn[DS_MAX_KNOBS];
    u32 npid, nfpid;                     /* flags bit 0: the pool ids, the freed ones */
    struct ds_pid pid[DS_MAX_POOL_IDS], fpid[DS_MAX_POOL_IDS];
    u32 nmach, nfmach;                   /* flags bit 1: the machine slots, the freed ones */
    struct ds_mach mach[DS_MAX_MACHINES], fmach[DS_MAX_MACHINES];
    char *names;                         /* the decoded names (dl_alloc), 0 for none */
};

/* The knob runs the boot link gives (dlink.c knob_runs): ds_allocate writes them into the new
 * .store in place of the old one's; 0 keeps the old one's (a link that loads nothing). */
struct ds_knobset {
    u32 n, nf, next;
    const struct ds_knob *kn, *fkn;
};
extern const struct ds_knobset *ds_knobs_in;
/* The pool ids the boot link gives (dlink.c pool_alloc): ds_allocate writes them into the new .store in
 * place of the old one's; 0 keeps the old one's. */
struct ds_poolset {
    u32 n, nf;
    const struct ds_pid *pid, *fpid;
};
extern const struct ds_poolset *ds_pools_in;
/* The machine slots the boot link gives (dlink.c mach_alloc), likewise. */
struct ds_machset {
    u32 n, nf;
    const struct ds_mach *mach, *fmach;
};
extern const struct ds_machset *ds_machines_in;

/* .store bytes -> a state from the heap, 0 for a file the allocator does not take (missing, cut
 * short, another format, a wrong CRC, a bad record, past the loader's room) or no memory. */
struct ds_state *ds_decode(const u8 *p, u32 n);
/* A state -> its .store bytes, from the heap (*n their count), 0 when no memory. */
u8 *ds_encode(const struct ds_state *st, u32 *n);
void ds_state_free(struct ds_state *st);
/* FORGET DATA: drop mod's parked fields, freed codes and freed CCs. -> 1 when it changed. */
int ds_forget(struct ds_state *st, const char *mod);

/* /mods/.units (drive_store.split_units, merge_units; drive-loader-ar2/PROJECTS.md, "The files"): the
 * unit-wide CCs, freed CCs and knob runs, kept apart from the layout so a project's copy of .store
 * never carries them. split: a whole state's bytes -> the layout (no CCs, no runs) and the units (the
 * same header, only the CCs and runs), each from the heap; -> 0, or -1 (a bad file, no memory). merge:
 * the two back into the allocator's input, from the heap (*n its size): a missing or bad units gives
 * the layout as it is (a .store from before the split), a missing or bad layout the units as they are;
 * 0 for neither or no memory. */
int ds_units_split(const u8 *p, u32 n, u8 **lay, u32 *nlay, u8 **units, u32 *nunits);
u8 *ds_units_merge(const u8 *lay, u32 nlay, const u8 *units, u32 nunits, u32 *n);

/* allocate()'s result (drive_store.Placed). Every pointer is from the heap: ds_out_free. */
struct ds_out {
    u32 id;
    u32 anc[DS_MAX_IDS];
    u32 nanc;
    u8 gen[DS_ALL];
    u32 *desc;                           /* each want entry's field descriptor */
    u32 *pdesc;                          /* each parked field's (no init slot), in .store's order */
    u8 *codes;                           /* core_lock_codes' new entries, 8 bytes each */
    u32 ncodes;
    u8 *ccs;                             /* core_lock_ccs' */
    u32 nccs;
    u32 *inits;                          /* core_field_inits' */
    u32 ninits;
    u32 *handles;                        /* core_handles' */
    u32 nhandles;
    u32 lfo_dst[2];                      /* the core's LFO destination fields the +Drive placed, by
                                          * scope (sound, kit): core_lfo_dsts' words; 0 none */
    u32 nfields;                         /* placed fields after it */
    u32 nparked;                         /* parked fields after it */
    /* core-ar2 0.28, with has_ext: core_ext_fields' entries after the flashed build's (12 bytes each), the
     * layout words (core_ext_layout) and the RAM the extension takes from __ext_ram */
    u32 has_ext;
    u8 *fents;
    u32 nfents;
    u32 ext_layout[6];
    u32 ext_ram;
    /* core-ar2 0.29, with has_cold: the cold layout words (core_ext_cold) */
    u32 has_cold;
    u32 cold_layout[2];
    /* core-ar2 0.30: the core's sample identities the +Drive placed, for core_sample_field; 0 none */
    u32 sample_ids;
    u8 *bytes;                           /* the new /mods/.store */
    u32 nbytes;
};
/* Place a set that fits (ds_fit_one finds nothing) from the .store bytes prev (0 or a file
 * ds_decode refuses: a fresh placement). -> 0, or -1 no memory, -2 a set that does not fit. */
int ds_allocate(const struct ds_base *b, const u8 *prev, u32 nprev, const struct ds_want *w, u32 n,
                struct ds_out *out);
void ds_out_free(struct ds_out *o);

/* The boot link's +Drive storage (dlink.c): dl_link places the living mods' fields from
 * dl_store_prev (/mods/.store as the boot read it, or 0) and leaves the result in dl_store_out
 * (its bytes 0 when the build keeps no +Drive storage or the heap had no room). */
extern const u8 *dl_store_prev;
extern u32 dl_store_prev_n;
extern struct ds_out dl_store_out;
/* the flashed build's sound [0] and kit [1] bits, as the last link read them (0 before it, or on a build
 * without +Drive storage): the converter keeps an item's flashed fields there (proj.c) */
extern struct ds_flashed {
    u32 used[2];                         /* its used bits */
    u8 gen[2];
    u8 has_lay;                          /* it has a layout record: its sound and kit fields, home 1 for a freed one */
    struct ds_field *f;
    u32 nf;
    u32 ids[1 + DS_MAX_IDS], nids;       /* its layout ID and its ancestors' */
} dl_store_flashed;

#endif
