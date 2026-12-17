/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drive Loader, boot side: links the +Drive mods chosen in /mods/active into
 * the +Drive mods' area at boot (docs/FORMAT.md, "+Drive mods").
 *
 * The linker itself (json.c, dlink.c) touches memory only through DL_MEM and
 * files only through dl_read_file, so tests/drive_link_host.c runs the same
 * code on the computer against the host twin. boot.c is the unit's side. */
#ifndef DL_H
#define DL_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

#define DL_MAX_MODS 256                      /* lines of /mods/active a boot links */
#define DL_ID_MAX 28                     /* a mod id, NUL included, as the status keeps it */
#define DL_LINE_NAME_MAX 128                  /* a path below /mods in /mods/active (folders
                                             * included: "a/b/c/x.elemod"), NUL included */
#define DL_VER_MAX 12                        /* a version as dl_check reports it, NUL included */

/* Payloads on the +Drive (docs/DRIVE.md, "Payloads on the +Drive"; drive-loader 0.8, from the
 * A4's skip.c and payload.c): the boot stages a file without its .payload's hex (skip.h), the linker
 * takes a .payload left as one empty hex part and refuses relocations into it, and the loaded mods'
 * payloads go into drive_payloads for sidecar-core. route.s exports drive_payload_skip. */
#define DL_PAYLOAD_SKIP 1
/* The Drive payload table's entries (skip.h, drive_payloads). The checks refuse a mod with a payload
 * past them (DL_R_PAYLOADS), the last living one in id order first, as a full table's adder, so a
 * mod that loads always has its payload in the table (decided 2026-11-30: no lost payloads). */
#define DL_PAYLOADS 64

/* +Drive collections (docs/DRIVE.md, "+Drive collections"; drive-loader 0.8, from the A4's
 * dlink.c): a +Drive mod may declare tables, which other +Drive mods add to; the layout places
 * each after every .bss. route.s exports drive_collections, so the descriptor says so. */
#define DL_COLLECTIONS 1

/* Knob ids on the +Drive (docs/DRIVE.md, "Knob ids on the +Drive"; drive-loader 0.8, from the
 * A4's dlink.c): a +Drive mod may declare "knobs": n and gets a run of n ids from DL_KNOB_LO up,
 * kept from boot to boot in /mods/.store (format 4); its entries' own ids follow link.py's rules
 * (id_problems). The Rytm profile's param_ids and drive_knobs
 * (elekloader/devices/analog_rytm_mk2.py): stock's records are 0..468, core-ar2's lockable
 * parameters 469..554, a mod's own ids from 555 (pages.h CORE_PARAM_LOCK_FIRST), and the +Drive
 * runs 0x4000..0x7FFF, far past any flashed build's runs (as the A4's). */
/* Id pools on the +Drive (docs/DRIVE-POOLS.md; decided 2026-12-06): a +Drive
 * mod may declare "id_pools" and ask ids of a pool with "pool_ids", as a flashed mod does; it gets
 * ids the flashed modules don't hold (the descriptor's claims of kind 6), from the pool's top down,
 * kept from boot to boot in /mods/.store. route.s exports drive_id_pools, so the descriptor says so. */
#define DL_POOLS 1
#define DL_POOL_IDS_MAX 4096             /* a pool's size, and a mod's "pool_ids" from one (link.MAX_POOL_IDS) */
/* Machine slots on the +Drive (docs/DRIVE-MACHINES.md; drive-loader 0.22): a +Drive mod may declare
 * "machine_knobs" and gets a hidden machine slot for each machine, of the slots the flashed build leaves
 * (the descriptor's claims of kind 7, each with the knobs it has records for), kept from boot to boot in
 * /mods/.store (flags bit 1) by store.machines' rules. route.s exports drive_machines, so the descriptor
 * says so. */
#define DL_MACHINES 1
#define DL_MACHINE_KNOBS_MAX 16          /* a machine's knobs (link.MAX_MACHINE_KNOBS) */
#define DL_MACHINES_MOD_MAX 64           /* a mod's machines (link.MAX_MACHINES) */
#define DL_KNOBS 1
#define DL_KNOB_LO 0x4000                /* the +Drive mods' runs: DL_KNOB_LO..DL_KNOB_HI */
#define DL_KNOB_HI 0x7FFF
#define DL_KNOB_OWN 555                  /* a mod's own ids start here */
#define DL_KNOB_CORE_LO 469              /* the core's ids, which no entry may take */
#define DL_KNOB_CORE_HI 554
#define DL_KNOBS_MAX 1024                /* a mod's "knobs" (link.MAX_KNOBS) */
/* the tables whose entries name ids (the profile's param_ids): {table, own ids only} */
#define DL_KNOB_TABLES {{"core_params", 0}, {"core_param_locks", 1}, {"core_knob_looks", 1}, {"core_knob_flags", 1}}

/* ---- status records: /mods/.status and the MODS page (32 bytes per /mods/active line) -- */
struct dl_status {
    u8 state;                            /* DL_ST_* */
    u8 code;                             /* DL_R_* when refused */
    u16 arg;                             /* a number: bytes over in KB, a table's index... */
    char id[DL_ID_MAX];                  /* the mod's id, or its file name before it is known */
};
enum { DL_ST_NONE, DL_ST_LOADED, DL_ST_REFUSED, DL_ST_DROPPED };

/* Refusal codes. The numbers are shared with the host twin and the MODS page
 * (docs/FORMAT.md, "+Drive refusal codes"). */
enum {
    DL_R_OK = 0,
    DL_R_MISSING = 1,                    /* the file named in /mods/active is not there */
    DL_R_CHANGED = 2,                    /* its CRC-32 is not the one /mods/active has */
    DL_R_TOO_BIG = 3,                    /* larger than the staging buffer */
    DL_R_JSON = 4,                       /* not a JSON object the reader can read */
    DL_R_FORMAT = 5,                     /* not format 2 */
    DL_R_TARGET = 6,                     /* made for another device or OS */
    DL_R_FEATURE = 7,                    /* a field +Drive mods can't use (detail: its name) */
    DL_R_DUPLICATE = 8,                  /* the id of a flashed mod, or of another in the set */
    DL_R_CORE = 9,                       /* needs a newer core (detail: the version) */
    DL_R_REQUIRES = 10,                  /* a required mod is missing (detail: its id) */
    DL_R_CONFLICTS = 11,                 /* conflicts with a mod present (detail: its id) */
    DL_R_EXPORT = 12,                    /* exports a name already exported (detail: it) */
    DL_R_CLAIM = 13,                     /* claims a resource already claimed (detail: it) */
    DL_R_IMPORT = 14,                    /* imports a name nothing defines (detail: it) */
    DL_R_TABLE = 15,                     /* adds to a table +Drive mods can't use (detail) */
    DL_R_FULL = 16,                      /* a table has no spare entry left (detail: it) */
    DL_R_ROOM = 17,                      /* the area is full (arg: KB over) */
    DL_R_RANGE = 18,                     /* a pc16 or abs16 reference out of range */
    DL_R_LIMIT = 19,                     /* past the loader's own limits (symbols, entries) */
    DL_R_COUNT = 20,                     /* more than DL_MAX_MODS lines in /mods/active */
    /* the Octatrack's TELOS (DL_SITES): mods that write sites */
    DL_R_SITE = 21,                      /* a site overlaps another mod's (detail: its id) */
    DL_R_FLASHED = 22,                   /* a site overlaps a range the flashed build wrote (detail: where) */
    DL_R_EARLY = 23,                     /* a site lies in code or data the OS used before the link and won't
                                          * again before it matters (DL_EARLY; detail: where) */
    DL_R_STOCK = 24,                     /* a site's bytes are not stock's on the unit (detail: where) */
    DL_R_BUSY = 26,                      /* no quiet moment to write the sites in */
    /* DL_REGIONS (TELOS on the Digitone mk1, POC): mods that claim regions of the bulk area */
    DL_R_REGION = 27,                    /* a region overlaps one the flashed build or an earlier mod
                                          * claims (detail: the other's name) */
    DL_R_OUTSIDE = 28,                   /* a region is not inside one of the device's free areas, as a
                                          * flashed mod's must be (detail: its start) */
    /* +Drive storage and the boot-linked sites (without DL_SITES) */
    DL_R_STORE = 29,                     /* +Drive storage room is short (detail: "WHAT NEED HAVE") */
    DL_R_CLASH = 30,                     /* a site or copied block clashes (arg: kind << 8 | line; detail: address) */
    DL_R_STD = 31,                       /* subscribes to a standard event the core does not map (detail: it) */
    DL_R_IDS = 32,                       /* knob ids its entries name are taken, or no run is left (detail) */
    DL_R_PAYLOADS = 33,                  /* the payload table is full: more than DL_PAYLOADS mods with a
                                          * skipped .payload (arg: DL_PAYLOADS) */
    DL_R_POOL = 34,                      /* an id pool declared twice, declared by nothing, or with no id
                                          * left (DL_POOLS; detail: "NAME taken", "undeclared", "full") */
    DL_R_MACHINES = 35,                  /* no machine slot left with the knobs a machine needs
                                          * (DL_MACHINES; detail: "N knobs: none free") */
};
enum { DL_SITE_CORE = 1, DL_SITE_MOD, DL_SITE_PRELINK, DL_SITE_STOCK };   /* DL_R_CLASH's kind */

/* Why nothing was linked (dl_skip_reason). */
enum { DL_SKIP_NONE, DL_SKIP_KEY, DL_SKIP_ARMED, DL_SKIP_DRIVE, DL_SKIP_ABI, DL_SKIP_UNSTABLE, DL_SKIP_COUNT,
       DL_SKIP_MEMORY, DL_SKIP_BUSY };

/* dl_link's records, one per line of the set it was given (dl_status_n), taken from the heap
 * by dl_link and kept until the next dl_link (0 before the first). */
extern struct dl_status *dl_status;
extern char (*dl_detail)[32];            /* the refusal's name argument, NUL-terminated */
extern u32 dl_status_n;
extern u8 dl_skip_reason;

/* ---- boot time (/mods/.status "boot:") ------------------------------------------------ */
/* DTIM0's count (0xfc07000c) runs free from the 132 MHz bus clock: the bootstrap sets its
 * DTMR to 0x0b and stock's own 64-bit clock (0x401006bc) reads it. 32 bits wrap after 32 s,
 * far past a boot, so one unsigned difference is enough. */
#define DL_BUS_PER_US 132u
static inline u32 dl_bus_us(u32 from, u32 to) { return (to - from) / DL_BUS_PER_US; }
enum { DL_T_ALL, DL_T_CHECKS, DL_T_LINK, DL_T_INIT };   /* dl_boot_us[]: the whole, then its parts */
extern u32 dl_boot_us[4];

/* ---- memory ------------------------------------------------------------------------ */
#ifdef DL_HOST
u8 *dl_host_mem(u32 addr);
#define DL_MEM(a) dl_host_mem((u32)(a))
#else
#define DL_MEM(a) ((u8 *)(a))
#endif

static inline u32 dl_rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static inline u16 dl_rd16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
static inline void dl_wr32(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static inline void dl_wr16(u8 *p, u32 v) { p[0] = v >> 8; p[1] = v; }

/* Heap memory (the unit: stock's operator new and delete; the host: calloc and free).
 * dl_alloc zeroes what it gives, and gives 0 when there is none; dl_free(0) does nothing. */
void *dl_alloc(u32 n);
void dl_free(void *p);

/* Long work (a file's CRC, the scans of its long strings) calls dl_breathe with each 32 KB it
 * has done: on the unit it sleeps 1 ms, so lower tasks (USB, the Data router, analoghealth's
 * RPC) run while the UI task checks the MODS page's files (found 2026-11-08: one 482 KB file's
 * check held them for seconds in the emulator); on the host it does nothing. */
#define DL_BREATHE 0x8000u
void dl_breathe(void);

void dl_memcpy(void *d, const void *s, u32 n);
void dl_memset(void *d, int c, u32 n);
int dl_strcmp(const char *a, const char *b);
u32 dl_strlen(const char *s);
u32 dl_crc32(const u8 *p, u32 n);
u32 dl_crc32_add(u32 c, const u8 *p, u32 n);   /* the register carried on: ~0 to start, ~ at the end */
u32 dl_hash(const char *s, u32 n);       /* FNV-1a, 32 bits */
void dl_sha256(const u8 *p, u32 n, u8 out[32]);   /* FIPS 180-4 (sha256.c) */

/* ---- what the linker asks of its host ------------------------------------------------ */
/* Read /mods/<name> into buf (at most max bytes). -> its length, -1 missing, -2 larger
 * than max, -3 a read error. */
s32 dl_read_file(const char *name, u8 *buf, u32 max);

#ifdef DL_REGIONS
int dl_region_ok(u32 lo, u32 hi);       /* [lo, hi) inside one of the device's free areas (the host's) */
#endif

#ifdef DL_SITES
/* ---- sites (the Octatrack's TELOS) -----------------------------------------------------
 * With DL_SITES the linker also takes a mod's "sites": each one's bytes on the unit must be
 * stock's (sha256 against the running OS; the descriptor's shadow gives stock's bytes for a
 * stock part the flashed build changed), no two mods' may overlap, and they are written with
 * the tables' merge between dl_commit_begin and dl_commit_end, which the host provides:
 * begin returns 1 with interrupts masked once no task is stopped inside a site (dl_site_live
 * lists them), else 0 and nothing is written; end flushes the caches and unmasks. */
#define DL_SITES_MAX 2048
#define DL_SDATA_MAX 0x8000u
int dl_site_ok(u32 addr, u32 len);       /* a range a mod may write: the OS image's code and data */
#ifdef DL_EARLY
int dl_site_early(u32 addr, u32 len);    /* -> 1: the OS used it before the link, once (the host's list) */
#endif
void dl_stock_read(u8 *dst, u32 addr, u32 n);  /* the OS image's bytes as they were before the OS ran */
void dl_site_saving(u32 addr, u32 len);  /* the commit is about to write a site: keep what it replaces */
int dl_commit_begin(void);
void dl_commit_end(void);
int dl_site_live(u32 i, u32 *addr, u32 *len);   /* -> 1 for a site of a mod still in the link */
u32 dl_sites_n(void);
#endif

/* ---- the linker (dlink.c) ------------------------------------------------------------ */
struct dl_choice {
    char name[DL_LINE_NAME_MAX];
    u32 crc;
};
/* Link the chosen files (in /mods/active order, n <= DL_MAX_MODS) against the build
 * descriptor at `desc`, using `buf` (max bytes) to hold one file at a time. Fills the status
 * records (n of them, from the heap). Writes the area and the tables. -> the number of mods
 * loaded. Its working memory (the mods, the pools, the symbol buckets) comes from the heap
 * for the call and goes back after it: DL_SKIP_MEMORY when there is none. */
int dl_link(u32 desc, const struct dl_choice *choice, int n, u8 *buf, u32 max);

/* After dl_link: each loaded mod's drive_init (0 if it has none), in id order, and the
 * range the linker wrote, for the cache flush. */
extern u32 *dl_inits;                    /* dl_status_n of them, from the heap */
extern u32 dl_inits_n;
extern u32 dl_used_lo, dl_used_hi;
extern u32 dl_ext_lo;                    /* core-ar2 0.28: where the extension RAM the link grew starts (zeroed,
                                          * up to dl_used_lo), 0 when it grew none */

/* Top-staging (decided 2026-11-11; dl_boot sets it, the host tests choose): with it set,
 * dl_link given no buffer reads each file into the +Drive area itself, pass 1 from its
 * start and pass 2 at its top, and the layout places the mods by file length, the longest
 * first, so that each file fits above the code placed before it (docs/DRIVE.md, "The boot
 * link"). dl_check keeps its own buffer (the live stage) for pass 1 but lays out the same
 * way, so the MODS page's verdict stays the boot's. The build descriptor's flags bit 0 (ABI
 * 1.3) tells host tools, whose twin is elekloader/drive.py's Build.stage_top. */
extern u8 dl_stage_top;
/* The +Drive area [*lo, *hi) the descriptor names. -> 0, or -1 for a descriptor the loader
 * doesn't read. The boot gives the live stage its free tail, from dl_used_hi (fs.h,
 * dl_stage_tail), and the MODS page takes a file over the stage that fits the area as one
 * the next boot checks. */
int dl_area(u32 desc, u32 *lo, u32 *hi);

/* ---- +Drive sites (docs/DRIVE.md, "Sites"; a loader built with DL_SITES takes TELOS's instead) */
/* The main OS a site may change runs from DL_MAIN_LO (the Rytm's main_load) to the build's boot
 * copier, the first byte the flashed build appends (its site map's kind 4). */
#define DL_MAIN_LO 0x40000400u
/* The sites the boot applied, in id order and each mod's own order: dl_applied_n of them, with
 * their stock bytes from dl_site_orig + orig, kept from the boot on (the heap). A later check
 * reads a site's stock bytes through them, and /mods/.status lists them. */
struct dl_site {
    u32 addr;
    u16 len;
    u16 line;                            /* its mod's line in /mods/active (dl_status[line]) */
    u32 orig;                            /* offset of its stock bytes in dl_site_orig */
};
extern struct dl_site *dl_sites;
extern u8 *dl_site_orig;
extern u32 dl_applied_n;
/* Write one site's bytes: interrupts masked (SR 0x2700), then the data cache's lines over it
 * pushed (flush.s). dl_flush after the last one invalidates the instruction cache. */
void dl_apply_site(u32 addr, const u8 *src, u32 len);

/* The MODS page's check of a set (design steps 4 to 6: pass 1, the checks, the layout),
 * which writes nothing but its own records: st and det (n each, n <= DL_MAX_MODS) as
 * dl_status and dl_detail, with DL_ST_LOADED for a mod that would load, and each file's
 * version (ver may be 0). Pass 2's own refusals aren't seen. -> how many would load, -1 when
 * the descriptor isn't one the loader reads or the heap has no room for the check. */
int dl_check(u32 desc, const struct dl_choice *choice, int n, u8 *buf, u32 max,
             struct dl_status *st, char (*det)[32], char (*ver)[DL_VER_MAX]);

/* dl_check in steps, so a caller can read one file at a time and let other tasks in between
 * (the MODS page's save: one file a tick). dl_check_start takes the memory and the flashed
 * build's names (-> 0, or -1 as dl_check); dl_check_step reads line i's file (lines in order,
 * each once, the buffer and descriptor as given to start) and gives how many lines are left;
 * dl_check_finish gives what dl_check gives; dl_check_cancel gives the memory back. The steps
 * use the same link state as dl_check and dl_link: nothing else may check or link between
 * start and finish. */
int dl_check_start(u32 desc, int n, u8 *buf, u32 max, struct dl_status *st, char (*det)[32],
                   char (*ver)[DL_VER_MAX]);
int dl_check_step(const struct dl_choice *ch);
/* dl_check_step of line i's file the caller has already read into the buffer (len bytes, or
 * -1 missing, -2 larger than the buffer, -3 a read error), crc its CRC-32: the page reads a file
 * a stretch a tick, so no one tick holds the UI task for the whole file */
int dl_check_step_buf(const struct dl_choice *ch, s32 len, u32 crc);
int dl_check_finish(void);
void dl_check_cancel(void);
/* dl_check of one file the caller has already read into buf (len bytes; its CRC is taken as
 * the caller's): pass 1, checks and layout without a second read. */
int dl_check_buf(u32 desc, const struct dl_choice *ch, s32 len, u8 *buf, u32 max,
                 struct dl_status *st, char (*det)[32], char (*ver)[DL_VER_MAX]);

/* The set the boot linked, in /mods/active order: dl_status[i] is dl_boot_choice[i]'s
 * (dl_status_n of them, from the heap; 0 when the boot linked nothing). */
extern struct dl_choice *dl_boot_choice;

/* /mods/active -> choices (out == 0: only count them). -> the count, or -1 past DL_MAX_MODS
 * lines. */
int dl_parse_active(const char *text, u32 len, struct dl_choice *out);

/* The linker's pools, sized to the +Drive area (docs/FORMAT.md, "+Drive mods"): per started
 * MB of the area (at least 1), each capped where its 16-bit index ends. The host twin
 * (elekloader/drive.py, pools()) has the same table. */
#define DL_POOL_ARENA 12288                  /* name bytes: ids, requires, imports... */
#define DL_POOL_LISTS 1024                   /* names in lists */
#define DL_POOL_SYMS 1024                    /* +Drive exports (past the flashed build's names) */
#define DL_POOL_LOCALS 1024                  /* one file's own symbols, in pass 2 */
#define DL_POOL_CONTRIBS 256                 /* +Drive table contributions */
#define DL_POOL_EDATA 2048                   /* their bytes */
#define DL_POOL_ERELOCS 256                  /* their relocations */
#define DL_POOL_SITES 256                    /* +Drive sites and copied blocks */
#define DL_POOL_SDATA 4096                   /* the sites' bytes */
#define DL_POOL_COLLS 64                     /* +Drive tables (DL_COLLECTIONS) */
#define DL_POOL_IDPOOLS 64                   /* id pools declared and asked of (DL_POOLS) */
#define DL_POOL_CAP 0xFFF0                   /* every pool's most */

#endif
