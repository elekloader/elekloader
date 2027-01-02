/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.1: mod storage on the Analog Four MKII, OS 1.56. core-ar2 0.3's
 * design (mods/core-ar2/store.c) with the A4's objects; every address is
 * 1.56's.
 *
 * Mods declare fields in their mod.json ("storage"); elekloader places them
 * at build time from the build's lockfile (docs/ADAPTING.md, "Mod storage")
 * and gives each one an absolute symbol, its descriptor, which a mod passes to
 * core_store_get and core_store_set. Zero bits always mean the mod's default:
 * 0, or from 0.6 the field's "init" (field_init below).
 *
 * Each item keeps its fields in a live home inside stock's own objects, so
 * copy, paste, undo and pattern switch carry them with no hooks:
 *
 *   scope     live home                         persisted in
 *   sound     live sound +0xd4, +0xd5, +0xe0,   stored sound +0xdc, +0xdd, +0xe8,
 *             +0xe1 (4 B)                       +0xe9 (stock's raw copy writes them),
 *                                               the layout ID at +0xea, +0xeb,
 *                                               +0xf1, +0xf2 and the generation +0xf3
 *   kit       live kit +0x950..+0x95f (16 B)    stored kit +0x5b0..+0x5bf (its FX
 *                                               block +0x18), the ID +0x5c0, the
 *                                               generation +0x5c4
 *   global    core_store_globals (8 B a slot)   stored slot: bytes +3..+7 of its
 *                                               first three 16-B entries (+0xd1),
 *                                               the ID and generation after the data
 *   track     live track +0x371.. (64 B)        the tagged store: the first T B
 *   pattern   live pattern +0x16eda.. (64 B)    the tagged store: the first P B
 *   project   the tagged store itself           (it is the store)
 *
 * Every byte is one stock never reads, and every stored byte one stock never
 * writes or only ever writes as a copy of the live home or as 0:
 *   - sound: the load never writes the live bytes; the save copies live
 *     +0x14..+0xe3 raw into stored +0x1c..+0xeb and the load never reads
 *     +0xdc..+0xdd or +0xe8..+0xeb; it neither writes nor reads +0xf1..+0xf3.
 *     The voice push (0x40100a04) sends live +0x14..+0xf3 to the engine
 *     through a map that gives these words the slot every unused word goes to;
 *   - kit: the load and save never touch live +0x950..+0x95f; the FX block's
 *     +0x18..+0x37 is neither saved nor loaded (and the FX push maps it to the
 *     same unused slot);
 *   - global: the save writes 0 to bytes +3..+7 of each of a slot's 128
 *     entries and the load never reads them (it zeroes the live ones);
 *   - track, pattern: neither saved nor loaded; pattern init writes the 4
 *     bytes before the pattern home (+0x16ed6), not the home. The track
 *     home is +0x371..+0x3b0, the one run of a track no stock code reads or
 *     writes by offset (from 0.14; before, +0x2ea, which is stock's LOOP
 *     PAGES step list, +0x2e9 its count: the sequencer plays the step each
 *     byte names while a loop is on, so the home moved; KB
 *     storage-scope-trace, "Build inputs").
 *
 * The tagged store is byte +0 of all 256 four-byte entries of the 17 songs in
 * a whole project image (4,352 B), which the song save and load never touch
 * (they use bytes +1..+3). It holds a header (the layout ID, then one
 * generation per scope: sound, kit, global, track, pattern, project), then T B
 * for each of the 129 x 6 pattern tracks, then P B for each of the 129
 * patterns, then the project's bytes. The stored project (the working copy at
 * 0x4045c974, which the OS keeps across power cycles) carries the build's own
 * store; a project file and the like carry theirs.
 *
 * What differs from core-ar2 0.3 (the Analog Rytm MKII):
 *   - the sound keeps 32 bits and needs no velocity routes (no route.s);
 *   - the kit keeps 128 bits, and a kit init hook clears them (stock's kit
 *     init leaves live +0x950 as it was);
 *   - a global slot carries its own copy of the layout ID and generation, as
 *     sounds and kits do, so a global slot sent and received as SysEx keeps
 *     its mod data in the same layout (the Rytm's has no room for an ID);
 *   - six tracks a pattern, and the pattern-track scope is 129 x 6 items;
 *   - stock's own pattern record of the working pattern (stored +0x18) is
 *     index 0, the 128 patterns 1..128, as on the Rytm;
 *   - stock writes each of its edits straight into the stored project, so
 *     core_store_set writes a field through to its item's stored copy too,
 *     in every scope from 0.17 (field_through; before, only the current
 *     kit and its sounds);
 *   - SAVE PROJECT AS writes only the project's name into the stored
 *     project (stock's data is already there, edit by edit), so after a
 *     whole save of the live project into another image core copies its own
 *     bytes from that image into the stored project (st_file_save): a power
 *     cycle straight after the save keeps the mods' fields as it keeps
 *     stock's.
 *
 * The SysEx project commands that copy, swap or write whole stored songs go
 * through st_song_copy, which leaves the target's store bytes, and those for
 * whole stored patterns through st_pattern_copy, which clears the target
 * slot's fields (three sites each).
 *
 * Stock saves an edited pattern track, a pattern's settings and its
 * parameter locks into the stored project one part at a time, not through
 * the pattern serializer, so each of those saves also writes the pattern's
 * track and pattern fields.
 *
 * Data is used only when it was written by this layout or one of its
 * ancestors (core_store_ids) and its scope's generation is this build's:
 * sounds, kits and global slots by their own copy of the ID, everything else
 * by the header of the image it is read from. Anything else loads as zeros.
 */

#define S ((unsigned char *)0x4045c974)         /* the stored project */
#define IMAGE_SIZE 0x1f72d6
#define IMAGE_VERSION 0x17
#define B(p) (*(volatile unsigned char *)(p))

#define SC_SOUND 1
#define SC_KIT 2
#define SC_GLOBAL 3
#define SC_TRACK 4
#define SC_PATTERN 5
#define SC_PROJECT 6
#define SC_XSOUND 7                             /* (0.14) the extension's scopes: xsound .. xproject */

#define SOUND_BYTES 4
#define SOUND_STORED 8                          /* the stored sound's copy of live +x is at +x + 8 */
#define KIT_HOME 0x950
#define KIT_SPARE 0x5b0
#define KIT_BYTES 16
#define GLOBAL_BYTES 8
#define GLOBALS_AT 0x1f4f3e                     /* the four stored slots in an image */
#define GLOBAL_STORED 0x8e5
#define GLOBAL_LIVE ((unsigned char *)0x412aa6de) /* live global slot 0; slots are 0x9b0 apart */
#define GLOBAL_LIVE_SIZE 0x9b0
#define TRACKS_A_PATTERN 6
#define TRACK_HOME 0x371                        /* (0.14) was 0x2ea, stock's LOOP PAGES list */
#define PATTERN_HOME 0x16eda
#define HOME_BYTES 64

#define STORE_BYTES 4352
#define HEADER 10
#define TRACKS (129 * TRACKS_A_PATTERN)
#define SONGS_AT 0x1e4834                       /* the working song, then the 16 songs */
#define SONG_SIZE 0x518
#define SONG_ENTRIES 0x114

/* the stored copy of the current kit, which stock writes each parameter edit
 * into, and where the kits are */
#define WORKING_KIT (S + 0x1989c6)
#define WORKING_KIT_INDEX (S + 0x199330)
#define LIVE_KITS ((unsigned char *)0x411e9936)  /* the live project +0xb95cea: the kits as edited */
#define LIVE_KIT_SIZE 0x960
#define KIT_SOUNDS 0x1c                         /* a live kit's 4 sounds, 0x152 B each */
#define STORED_KIT_SOUNDS 0x20                  /* a stored kit's, 0x15e B each */

/* From the linker, out of the lockfile: the IDs this build reads (its own
 * first, then its ancestors', zero-terminated), the generations (sound, kit,
 * global and track in __store_gen; pattern and project, then T and P, in
 * __store_gen2). */
extern const unsigned core_store_ids[];
extern char __store_gen[], __store_gen2[];

typedef int (*psave_t)(void *dst, void *live, int flags, void *progress);
typedef int (*pload_t)(void *live, void *src, void *progress);
#define PROJECT_SAVE ((psave_t)0x4001141e)
#define PROJECT_LOAD ((pload_t)0x40011054)

/* the pattern serializer's parts that stock also calls on their own, each
 * (stored part, live part, ...) -> nonzero when done */
typedef int (*part_t)(unsigned char *dst, unsigned char *live, int a, int b);
#define TRACK_SAVE ((part_t)0x40009b9c)         /* stored track (0x2ef B), live track (0x3b1 B), steps */
#define SETTINGS_SAVE ((part_t)0x40009834)      /* pattern +0x329e, live pattern +0x16ec6 */
#define LOCK_SAVE ((part_t)0x4000a1e6)          /* pattern +0x119e, live +0x1626, track, parameter */
#define LOCKS_SAVE ((part_t)0x4000a02c)         /* pattern +0x119e, live +0x1626 */
#define REC_PATTERN 0x32ae
#define REC_TRACKS 4                            /* the stored pattern's first track */
#define REC_TRACK 0x2ef
#define REC_LOCKS 0x119e
#define REC_SETTINGS 0x329e
#define LIVE_TRACK 0x3b1
#define LIVE_LOCKS 0x1626
#define LIVE_SETTINGS 0x16ec6
#define PATTERN_AT 0x18                         /* the working pattern's record */
#define PATTERNS_REC_AT 0x32c6                  /* the 128 patterns' records */

/* store.s: each routine's displaced first instructions, then a jump back */
extern int st_sound_save_body(void *dst, void *live);
extern int st_sound_load_body(void *live, void *src);
extern int st_pat_save_body(void *dst, void *live);
extern int st_pat_load_body(void *live, void *src);
extern int st_kit_save_body(void *dst, void *live);
extern int st_kit_load_body(void *live, void *src);
extern int st_glob_save_body(void *dst, void *live);
extern int st_glob_load_body(void *live, void *src);
extern int st_pat_init_body(void *pattern, int a);
extern int st_track_init_body(void *track, int a);
extern int st_sound_init_body(void *sound);
extern int st_kit_init_body(void *kit);
extern int st_proj_init_body(void *project);
extern int st_proj_load_body(void *live, void *src, void *progress);

/* ev_project: f(how, dropped) after CREATE NEW (how 0) and after every project
 * load (how 1), with the stored project in place; dropped has bit 1 << scope
 * set for each of global, track, pattern and project whose data the project
 * had none of for this layout, now zeros */
typedef void (*ev_project_t)(int how, unsigned dropped);
extern const ev_project_t ev_project[];

static void project_event(int how, unsigned dropped)
{
    const ev_project_t *f;
    for (f = ev_project; *f; f++)
        (*f)(how, dropped);
}

/* the live homes of the four global slots: stock's live records have no spare */
volatile unsigned char core_store_globals[4][GLOBAL_BYTES];

/* the image a project file is being saved from or loaded into (the file
 * hooks set it), else the stored project; 0 while a file of another project
 * version loads */
static unsigned char *st_image = S;
extern unsigned core_follow_img;     /* (0.14) extio.c */
volatile unsigned core_ser_ms;               /* (0.14, stats) the last st_file_save's serialize (PROJECT_SAVE) time, in ms */
#define SER_DTCN0 (*(volatile unsigned *)0xfc07000c)   /* DMA timer 0, the 132 MHz bus clock */

/* the live generations, one byte a scope (sound .. project): this
 * build's from .boot, which the Drive Loader may change in ev_boot_drive to
 * the live +Drive layout's, with the layout ID and its ancestors in
 * core_store_ids; the T and P split stays the build's */
unsigned char core_store_gens[6];

/* (0.12) per-project state (analog-four-mk2/store.h; core-ar2 0.24's).
 * proj_slot: the slot the live project was loaded from or last saved to, -1
 * for none (core_project_slot); slot_next: the slot a load in progress
 * reads, which the load's end takes. Stock makes the slot active (the byte
 * 0x4045c8c1 of the settings block, through 0x400a5b74) only after its load
 * finished (0x400aa196), so ev_project can't read it there.
 * loaded_id: the layout ID the last loaded image carried
 * (core_project_layout_id). guard: the live project's saved mod data is
 * another layout's and is kept as saved (core_store_guard); guard_auto: a
 * project load whose layout this build can't read turns the guard on
 * (core_store_guard_auto, the Drive Loader's per-project mode).
 * Per-project layouts' facts (OS 1.56): LOAD PROJECT's job (0x4003daf0)
 * loads a slot through 0x400aa196(model, slot, progress) alone, which reads
 * the slot's image through 0x4002094e and the project load (st_proj_load);
 * CREATE NEW is 0x400a9f1e(model, -1), through the project init. */
static volatile int proj_slot = -1, slot_next = -1;
#define ACTIVE_BYTE (*(volatile signed char *)0x4045c8c1)   /* stock's active slot, -1 none */
static unsigned loaded_id;
static volatile unsigned char guard, guard_auto;
static int load_boot;                   /* the last finished load was the boot's (core_store_guard) */

static unsigned gen(int scope)
{
    return core_store_gens[scope - 1];
}

static unsigned built_gen(int scope)
{
    unsigned g = scope <= SC_TRACK ? (unsigned)__store_gen : (unsigned)__store_gen2;
    return g >> (24 - 8 * ((scope - 1) & 3)) & 255;
}

void core_ext_boot_init(void);          /* (0.14) extio.c */
unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);

/* .boot (core_boot_init): this build's generations */
void core_store_boot_init(void)
{
    int s;
    for (s = SC_SOUND; s <= SC_PROJECT; s++)
        core_store_gens[s - 1] = built_gen(s);
    core_ext_boot_init();               /* (0.14) */
}

#define SPLIT_T ((unsigned)__store_gen2 >> 8 & 255)
#define SPLIT_P ((unsigned)__store_gen2 & 255)
#define PATTERNS_AT (HEADER + TRACKS * SPLIT_T)
#define PROJECT_AT (PATTERNS_AT + 129 * SPLIT_P)

static volatile unsigned char *store_byte(unsigned char *img, unsigned k)
{
    return img + SONGS_AT + SONG_SIZE * (k >> 8) + SONG_ENTRIES + 4 * (k & 255);
}

/* sound byte k (0..3): live +0xd4, +0xd5, +0xe0, +0xe1 */
static unsigned sound_at(unsigned k)
{
    return k < 2 ? 0xd4 + k : 0xde + k;
}

/* the stored sound's ID bytes (+0xea, +0xeb, +0xf1, +0xf2) and generation */
static const unsigned char sound_id_at[4] = {0xea, 0xeb, 0xf1, 0xf2};
#define SOUND_GEN 0xf3

/* stored global slot byte k (0..12): bytes +3..+7 of entries 0, 1, 2 */
static unsigned global_at(unsigned k)
{
    return 0xd1 + 16 * (k / 5) + 3 + k % 5;
}
#define GLOBAL_ID GLOBAL_BYTES                  /* k of the ID's first byte; the generation follows */

static unsigned rd32(const volatile unsigned char *p)
{
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static void wr32(volatile unsigned char *p, unsigned v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

static int known_id(unsigned id)
{
    const unsigned *p;
    if (!id)
        return 0;
    for (p = core_store_ids; *p; p++)
        if (*p == id)
            return 1;
    return 0;
}

/* the image's store's layout ID */
static unsigned store_id(unsigned char *img)
{
    return (unsigned)B(store_byte(img, 0)) << 24 | (unsigned)B(store_byte(img, 1)) << 16 |
           (unsigned)B(store_byte(img, 2)) << 8 | B(store_byte(img, 3));
}

/* does the image's store hold this scope's data in this layout? */
static int store_ok(unsigned char *img, int scope)
{
    if (!img)
        return 0;
    return known_id(store_id(img)) && B(store_byte(img, 3 + scope)) == gen(scope);
}

static void store_header(unsigned char *img)
{
    int s;
    B(store_byte(img, 0)) = core_store_ids[0] >> 24;
    B(store_byte(img, 1)) = core_store_ids[0] >> 16;
    B(store_byte(img, 2)) = core_store_ids[0] >> 8;
    B(store_byte(img, 3)) = core_store_ids[0];
    for (s = SC_SOUND; s <= SC_PROJECT; s++)
        B(store_byte(img, 3 + s)) = gen(s);
}

static void store_clear(unsigned char *img, unsigned from, unsigned to)
{
    for (; from < to; from++)
        B(store_byte(img, from)) = 0;
}

static void store_copy(unsigned char *to, unsigned char *from, unsigned k, unsigned end)
{
    for (; k < end; k++)
        B(store_byte(to, k)) = B(store_byte(from, k));
}

static int in_image(const unsigned char *img, const unsigned char *p)
{
    return img && p >= img && p < img + IMAGE_SIZE;
}

/* (0.12) a save into the live project's saved copy while the guard is on:
 * the stored project, or the image a whole save of the live project writes
 * (st_file_save). Other targets (the +Drive sound library, SysEx dumps, the
 * SysEx commands' other stored projects) get the live bits and ID as ever. */
static int guarded_at(const unsigned char *p)
{
    return guard && (in_image(S, p) || (st_image && st_image != S && in_image(st_image, p)));
}

static int is_image(const unsigned char *b)
{
    return (unsigned)b >= 0x40000000u && (unsigned)b + IMAGE_SIZE <= 0x48000000u &&
           rd32(b) == 0xbeefbaba && rd32(b + 4) == IMAGE_VERSION && rd32(b + IMAGE_SIZE - 4) == 0xbabeface;
}

/* the whole project image a pattern record sits in: the current image, or
 * any other buffer that holds one */
static unsigned char *pattern_image(unsigned char *p)
{
    unsigned n;
    if (in_image(st_image, p))
        return st_image;
    if (is_image(p - PATTERN_AT))
        return p - PATTERN_AT;
    for (n = 0; n < 128; n++)
        if (is_image(p - PATTERNS_REC_AT - REC_PATTERN * n))
            return p - PATTERNS_REC_AT - REC_PATTERN * n;
    return 0;
}

/* the pattern's index in the store (0 = the working pattern, 1..128), or -1 */
static int pattern_index(unsigned char *img, unsigned char *p)
{
    unsigned o;
    if (!in_image(img, p))
        return -1;
    o = p - img;
    if (o == PATTERN_AT)
        return 0;
    if (o >= PATTERNS_REC_AT && (o - PATTERNS_REC_AT) % REC_PATTERN == 0 &&
        (o - PATTERNS_REC_AT) / REC_PATTERN < 128)
        return 1 + (o - PATTERNS_REC_AT) / REC_PATTERN;
    return -1;
}

static int global_slot(const unsigned char *live)
{
    unsigned o = live - GLOBAL_LIVE;
    return live >= GLOBAL_LIVE && o % GLOBAL_LIVE_SIZE == 0 && o / GLOBAL_LIVE_SIZE < 4 ?
           (int)(o / GLOBAL_LIVE_SIZE) : -1;
}

/* is a stored global slot's mod data this layout's? */
static int global_ok(const unsigned char *slot)
{
    unsigned id = 0, k;
    for (k = 0; k < 4; k++)
        id = id << 8 | slot[global_at(GLOBAL_ID + k)];
    return known_id(id) && slot[global_at(GLOBAL_ID + 4)] == gen(SC_GLOBAL);
}

static void convert(unsigned scope, unsigned gen, unsigned char *src, int n, int t, void *item, int index);

/* ---- the pattern serializers: pattern-track, pattern and project data ---- */

/* a live pattern's track and pattern fields into pattern n of an image's store */
static void pattern_out(unsigned char *img, int n, const unsigned char *live, int tracks, int pattern)
{
    unsigned t, j, T = SPLIT_T, P = SPLIT_P;
    if (tracks)
        for (t = 0; t < TRACKS_A_PATTERN; t++)
            for (j = 0; j < T; j++)
                B(store_byte(img, HEADER + (TRACKS_A_PATTERN * n + t) * T + j)) =
                    live[LIVE_TRACK * t + TRACK_HOME + j];
    if (pattern)
        for (j = 0; j < P; j++)
            B(store_byte(img, PATTERNS_AT + P * n + j)) = live[PATTERN_HOME + j];
}

int st_pat_save(unsigned char *dst, unsigned char *live)
{
    unsigned char *img = pattern_image(dst);
    int r = st_pat_save_body(dst, live), n = pattern_index(img, dst);
    if (n < 0 || !live)
        return r;
    if (!guarded_at(dst))               /* (0.12) the guard keeps the saved copy's */
        pattern_out(img, n, live, 1, 1);
    if (n == 0 && img != S) {           /* a whole project leaves: its header and project data */
        store_copy(img, S, 0, HEADER);
        store_copy(img, S, PROJECT_AT, STORE_BYTES);
    }
    return r;
}

int st_pat_load(unsigned char *live, unsigned char *src)
{
    unsigned char *img = pattern_image(src);
    int r = st_pat_load_body(live, src), n = pattern_index(img, src);
    int tok = n >= 0 && store_ok(img, SC_TRACK), pok = n >= 0 && store_ok(img, SC_PATTERN);
    unsigned t, j, T = SPLIT_T, P = SPLIT_P;
    if (!live)
        return r;
    for (t = 0; t < TRACKS_A_PATTERN; t++)
        for (j = 0; j < HOME_BYTES; j++)
            live[LIVE_TRACK * t + TRACK_HOME + j] =
                tok && j < T ? B(store_byte(img, HEADER + (TRACKS_A_PATTERN * n + t) * T + j)) : 0;
    for (j = 0; j < HOME_BYTES; j++)
        live[PATTERN_HOME + j] = pok && j < P ? B(store_byte(img, PATTERNS_AT + P * n + j)) : 0;
    if (n >= 0 && known_id(store_id(img))) {    /* (0.14) fields moved since it was saved */
        if (!tok)
            for (t = 0; t < TRACKS_A_PATTERN; t++)
                convert(SC_TRACK, B(store_byte(img, 3 + SC_TRACK)), img, n, t, live, t);
        if (!pok)
            convert(SC_PATTERN, B(store_byte(img, 3 + SC_PATTERN)), img, n, 0, live, 0);
    }
    if (n == 0 && img != S) {           /* a whole project arrives: take its project data */
        if (store_ok(img, SC_PROJECT))
            store_copy(S, img, PROJECT_AT, STORE_BYTES);
        else
            store_clear(S, PROJECT_AT, STORE_BYTES);
    }
    return r;
}

/* ---- the parts of a pattern stock saves on their own ----
 * Stock saves an edited track (st_track_save), a pattern's settings
 * (st_settings_save) and its parameter locks (st_lock_save, st_locks_save)
 * into the stored project, each by itself. Each of those saves also writes
 * the whole pattern's track and pattern fields: their live homes are what a
 * mod last set, and they have no edit marks of their own. Only into an image
 * whose header is this layout's (the stored project's always is, from the
 * first project load at boot). No stock routine loads one of these parts by
 * itself: a pattern comes back whole, through st_pat_load. */

static void part_out(unsigned char *rec, unsigned char *live)
{
    unsigned char *img = pattern_image(rec);
    int n = pattern_index(img, rec);
    if (n < 0 || !live || guarded_at(rec))   /* (0.12) the guard */
        return;
    pattern_out(img, n, live, store_ok(img, SC_TRACK), store_ok(img, SC_PATTERN));
}

/* 0x400b40ee's call: (stored track, live track, steps a, steps b); the track
 * is found from where its record sits */
int st_track_save(unsigned char *dst, unsigned char *live, int a, int b)
{
    int r = TRACK_SAVE(dst, live, a, b), t;
    unsigned char *rec;
    if (!dst || !live)
        return r;
    for (t = 0; t < TRACKS_A_PATTERN; t++) {
        rec = dst - REC_TRACKS - REC_TRACK * t;
        if (pattern_index(pattern_image(rec), rec) >= 0) {
            part_out(rec, live - LIVE_TRACK * t);
            break;
        }
    }
    return r;
}

/* 0x400a19f6's call: (stored pattern +0x329e, live pattern +0x16ec6) */
int st_settings_save(unsigned char *dst, unsigned char *live)
{
    int r = SETTINGS_SAVE(dst, live, 0, 0);
    if (dst && live)
        part_out(dst - REC_SETTINGS, live - LIVE_SETTINGS);
    return r;
}

/* 0x400a2fda's call: one parameter's locks on one track */
int st_lock_save(unsigned char *dst, unsigned char *live, int a, int b)
{
    int r = LOCK_SAVE(dst, live, a, b);
    if (dst && live)
        part_out(dst - REC_LOCKS, live - LIVE_LOCKS);
    return r;
}

/* 0x400a2ff6's call: all of a pattern's locks */
int st_locks_save(unsigned char *dst, unsigned char *live)
{
    int r = LOCKS_SAVE(dst, live, 0, 0);
    if (dst && live)
        part_out(dst - REC_LOCKS, live - LIVE_LOCKS);
    return r;
}

/* ---- sounds, kits and global slots: their own bytes, with their own copy of the ID ---- */

static void sound_bytes(unsigned char *to, const unsigned char *from);
static void kit_bytes(unsigned char *to, const unsigned char *from);

int st_sound_save(unsigned char *dst, unsigned char *live)
{
    int kept = dst && guarded_at(dst), r, j;
    unsigned char was[0x100];
    if (kept)                           /* (0.12) the guard: the saved copy's mod bytes stay */
        sound_bytes(was, dst);
    r = st_sound_save_body(dst, live);
    if (kept)
        sound_bytes(dst, was);
    else if (dst && live) {
        for (j = 0; j < SOUND_BYTES; j++)
            dst[sound_at(j) + SOUND_STORED] = live[sound_at(j)];
        for (j = 0; j < 4; j++)
            dst[sound_id_at[j]] = core_store_ids[0] >> (24 - 8 * j);
        dst[SOUND_GEN] = gen(SC_SOUND);
    }
    return r;
}

/* ---- (0.12) ev_store_adopt (core-ar2 0.20's): an item of a layout this build can't read ----
 * When a sound or kit loads whose stored layout ID or generation this build
 * does not read, after core zeroed its fields and before anything reads
 * them, core calls each ev_store_adopt handler f(scope, live, src, id):
 * scope STORE_SOUND or STORE_KIT, live the live item, src the stored one
 * (read only), id the layout ID src carries (0 for none). A handler that
 * knows src's layout (the Drive Loader's per-project converter) sets the
 * fields in live with core_store_set; core then leaves the item's stored
 * copy as it is (no write-through), and the fields reach storage with the
 * item's next save, which writes this build's ID. From the task doing the
 * load, on every path: short, no load or save. */
typedef void (*ev_store_adopt_t)(unsigned scope, void *live, const unsigned char *src, unsigned id);
extern const ev_store_adopt_t ev_store_adopt[];

/* the live item being adopted: core_store_set leaves its stored copy as is */
static unsigned char *volatile adopting;

static void adopt(unsigned scope, unsigned char *live, const unsigned char *src, unsigned id)
{
    const ev_store_adopt_t *f;
    if (!*ev_store_adopt)
        return;
    adopting = live;
    for (f = ev_store_adopt; *f; f++)
        (*f)(scope, live, src, id);
    adopting = 0;
}

/* (0.14) extio.c: the extension's fields and its project lifecycle */
unsigned core_ext_get(unsigned field, void *item, int index);
void core_ext_set(unsigned field, void *item, int index, unsigned value);
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem);
void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);
int core_ext_blob(unsigned field, void *item, int index, unsigned char *buf, unsigned at, unsigned n, int write);
void core_ext_new(void);
int core_ext_relayout(void);
int core_ext_cold_relayout(void);
void core_ext_finish(int boot, int slot);
void core_ext_unguard(int boot, int slot);
void core_ext_load_failed(void);
void core_ext_load_begin(void);
int core_ext_loading(void);
void core_ext_save(int slot);
void core_ext_format(void);
void core_ext_paste(int from, int to, unsigned id, unsigned count, unsigned *nid);
int core_ext_clip_item(const unsigned char *src);
extern char core_xh_sound[], core_xh_kit[], core_x_id[], core_x_count[];
static int ext_boot;                    /* (0.14) the next project load is the boot's */

/* (0.14) is src, a sound or kit being loaded, from the live project (its
 * stored copy, the image being loaded, the clipboard)? Its handle names one
 * of this project's records; one from anywhere else (the +Drive library, a
 * SysEx dump) names another project's, so it loads with none. */
static int own_item(const unsigned char *src)
{
    return in_image(S, src) || in_image(st_image, src) || core_ext_clip_item(src);
}

/* ---- (0.14) fields the linker moved: core_ext_moves (core-ar2 0.28's) ----
 * A field the build moved (into its scope's extension, or to other bits
 * when its scope was repacked) keeps where it was in the lockfile: its old
 * scope, width and offset, that scope's generation then and the store's
 * split then, and its descriptor now. An item that generation saved, under
 * a layout ID the build knows, gets the field's old bits as its value now,
 * before ev_store_adopt's handlers run. Each entry is 3 words; 0 ends them. */
extern const unsigned core_ext_moves[];
static unsigned field_init(unsigned field);

#define MOVES_MAX 256                    /* store.MAX_MOVES */
struct moved { unsigned field, value; };

static const unsigned char *staged_src;  /* (below) a staged item's old bytes, when set */
static unsigned staged_len;

/* byte k of an old scope's bytes in src: a stored sound, kit or global
 * slot, or an image's store (pattern n's track t, pattern n, the project)
 * under the split (at bits 8..15 and 0..7) that generation had */
static unsigned old_byte(unsigned scope, unsigned char *src, int n, int t, unsigned at, unsigned k)
{
    unsigned T = at >> 8 & 255, P = at & 255, o;
    if (staged_src)
        return k < staged_len ? staged_src[k] : 0;
    switch (scope) {
    case SC_SOUND:
        return k < SOUND_BYTES ? src[sound_at(k) + SOUND_STORED] : 0;
    case SC_KIT:
        return k < KIT_BYTES ? src[KIT_SPARE + k] : 0;
    case SC_GLOBAL:
        return k < GLOBAL_BYTES ? src[global_at(k)] : 0;
    case SC_TRACK:
        return k < T ? B(store_byte(src, HEADER + (TRACKS_A_PATTERN * n + t) * T + k)) : 0;
    case SC_PATTERN:
        return k < P ? B(store_byte(src, HEADER + TRACKS * T + P * n + k)) : 0;
    case SC_PROJECT:
        o = HEADER + TRACKS * T + 129 * P + k;
        return o < STORE_BYTES ? B(store_byte(src, o)) : 0;
    }
    return 0;
}

/* the moved fields' values an item of scope, saved under generation gen,
 * holds in src: each to set(field, value), or into out (at most max).
 * which: MV_ALL, MV_INLINE (moves into inline storage) or MV_EXT (into
 * the extension) */
#define MV_ALL 0
#define MV_INLINE 1
#define MV_EXT 2
#define MV_X(m) ((m)[2] >> 28 >= SC_XSOUND)

static int moved_from(unsigned scope, unsigned gen, unsigned char *src, int n, int t, struct moved *out, int max,
                      void *item, int index, int which)
{
    const unsigned *m;
    unsigned o, w, i, k, v;
    unsigned char *was = adopting;
    int c = 0;
    adopting = item;                     /* its stored copy keeps its own bytes, as in ev_store_adopt */
    for (m = core_ext_moves; *m; m += 3) {
        if (m[0] >> 28 != scope || m[1] >> 24 != gen || (which == MV_INLINE && MV_X(m)) ||
            (which == MV_EXT && !MV_X(m)))
            continue;
        o = m[0] & 0xffff;
        w = m[0] >> 22 & 63;
        for (v = i = 0; i < w; i++) {
            k = o + i;
            v = v << 1 | (old_byte(scope, src, n, t, m[1], k >> 3) >> (7 - (k & 7)) & 1);
        }
        v ^= field_init(m[2]);           /* the stored bits are value ^ init, init unchanged */
        if (!out)
            core_store_set(m[2], item, index, v);
        else if (c < max) {
            out[c].field = m[2];
            out[c++].value = v;
        }
    }
    adopting = was;
    return c;
}

/* the values into item (index): its live fields, or its records */
static void moved_set(const struct moved *mv, int c, void *item, int index)
{
    unsigned char *was = adopting;
    int i;
    adopting = item;
    for (i = 0; i < c; i++)
        core_store_set(mv[i].field, item, index, mv[i].value);
    adopting = was;
}

/* ---- (0.14) a project load's conversions into the extension ----
 * While a project loads, the extension still holds the previous project's
 * records (extio.c), so a move into the extension can't be written yet.
 * Each item that needs one is staged instead: the item, its scope and
 * generation, and the old bytes the moves read (only up to the last bit
 * any of them reads). core_ext_finish replays the stage into the loaded
 * project's records (core_store_stage_replay, below), before the writes
 * ev_store_adopt's handlers made then (extio.c's log), so a handler's value
 * wins. One entry an item, so a whole project fits whatever the fields: 6
 * tracks and a pattern for each of 129, 4 sounds for each of 128 kits twice
 * (the twin kits load apart) and of the working kit, the pool's 128 and 257
 * kits, 4 global slots. A stage that is full counts the item in
 * core_ext_dropped. Moves into inline storage are written at once. */
static unsigned short irq_mask(void);
static void irq_restore(unsigned short sr);
#define STAGE_N 2560
#define STAGE_BYTES 16384
struct staged { void *item; unsigned short off; unsigned char scope, gen, index, len; };
static struct staged stage_e[STAGE_N];
static unsigned char stage_b[STAGE_BYTES];
static unsigned stage_n, stage_used;
unsigned core_store_stage_dropped;

static void stage(unsigned scope, unsigned gen, unsigned char *src, int n, int t, void *item, int index)
{
    const unsigned *m, *first = 0;
    unsigned len = 0, e, k;
    unsigned char *b;
    unsigned short sr;
    for (m = core_ext_moves; *m; m += 3)
        if (m[0] >> 28 == scope && m[1] >> 24 == gen && MV_X(m)) {
            e = ((m[0] & 0xffff) + (m[0] >> 22 & 63) + 7) >> 3;
            if (e > len)
                len = e;
            if (!first)
                first = m;
        }
    if (!first)
        return;
    sr = irq_mask();
    if (stage_n >= STAGE_N || stage_used + len > STAGE_BYTES) {
        core_store_stage_dropped++;
        irq_restore(sr);
        return;
    }
    b = stage_b + stage_used;
    for (k = 0; k < len; k++)
        b[k] = (unsigned char)old_byte(scope, src, n, t, first[1], k);
    stage_e[stage_n].item = item;
    stage_e[stage_n].off = (unsigned short)stage_used;
    stage_e[stage_n].scope = (unsigned char)scope;
    stage_e[stage_n].gen = (unsigned char)gen;
    stage_e[stage_n].index = (unsigned char)index;
    stage_e[stage_n++].len = (unsigned char)len;
    stage_used += len;
    irq_restore(sr);
}

/* st_proj_load, with core_ext_load_begin */
static void stage_reset(void)
{
    stage_n = stage_used = 0;
}

/* extio.c's core_ext_get while a project loads, for a field its log has no
 * write for: the value a staged conversion gives it (the item being
 * adopted is the stage's last), its stored bits in *raw; 0 if none */
int core_store_stage_get(unsigned field, void *item, int index, unsigned *raw)
{
    const unsigned *m;
    unsigned i, o, w, j, k, v;
    for (i = stage_n; i-- && stage_e[i].item == item; ) {
        if (stage_e[i].index != (unsigned)index)
            continue;
        for (m = core_ext_moves; *m; m += 3) {
            if (m[2] != field || m[0] >> 28 != stage_e[i].scope || m[1] >> 24 != stage_e[i].gen)
                continue;
            o = m[0] & 0xffff;
            w = m[0] >> 22 & 63;
            for (v = j = 0; j < w; j++) {
                k = o + j;
                v = v << 1 | (((k >> 3) < stage_e[i].len ? stage_b[stage_e[i].off + (k >> 3)] : 0) >> (7 - (k & 7)) & 1);
            }
            *raw = v;
            return 1;
        }
    }
    return 0;
}

static void convert(unsigned scope, unsigned gen, unsigned char *src, int n, int t, void *item, int index)
{
    int loading = core_ext_loading();
    moved_from(scope, gen, src, n, t, 0, 0, item, index, loading ? MV_INLINE : MV_ALL);
    if (loading)
        stage(scope, gen, src, n, t, item, index);
}

void core_dst_clean_sound(unsigned char *sound, int foreign);
void core_dst_clean_kit(unsigned char *kit, int foreign);
void core_dst_keep_sound(unsigned char *live, const unsigned char *src);
void core_dst_keep_kit(unsigned char *live, const unsigned char *src);

int st_sound_load(unsigned char *live, unsigned char *src)
{
    int r = st_sound_load_body(live, src), j;
    if (live && src) {
        unsigned id = 0;
        int ok;
        for (j = 0; j < 4; j++)
            id = id << 8 | src[sound_id_at[j]];
        ok = st_image && known_id(id) && src[SOUND_GEN] == gen(SC_SOUND);
        for (j = 0; j < SOUND_BYTES; j++)
            live[sound_at(j)] = ok ? src[sound_at(j) + SOUND_STORED] : 0;
        live[0xe2] = live[0xe3] = 0;    /* where the save's raw copy goes under the ID */
        core_dst_keep_sound(live, src);  /* gap 7: stock's load wrote 0 over a mod target */
        core_dst_clean_sound(live, !ok); /* 0.5: a code of another layout, or with no "mod" parameter here, is None */
        if (!ok && st_image && known_id(id))   /* (0.14) */
            convert(SC_SOUND, src[SOUND_GEN], src, 0, 0, live, 0);
        if (!ok && st_image)
            adopt(SC_SOUND, live, src, id);   /* (0.12) */
        else if (ok && !own_item(src))  /* (0.14) another project's record */
            core_store_set((unsigned)core_xh_sound, live, 0, 0);
    }
    return r;
}

int st_kit_save(unsigned char *dst, unsigned char *live)
{
    int kept = dst && guarded_at(dst), r, j;
    unsigned char was[KIT_BYTES + 5];
    if (kept)                           /* (0.12) the guard; its sounds are kept by st_sound_save */
        for (j = 0; j < KIT_BYTES + 5; j++)
            was[j] = dst[KIT_SPARE + j];
    r = st_kit_save_body(dst, live);    /* its 4 sounds go through st_sound_save */
    if (kept)
        for (j = 0; j < KIT_BYTES + 5; j++)
            dst[KIT_SPARE + j] = was[j];
    else if (dst && live) {
        for (j = 0; j < KIT_BYTES; j++)
            dst[KIT_SPARE + j] = live[KIT_HOME + j];
        wr32(dst + KIT_SPARE + KIT_BYTES, core_store_ids[0]);
        dst[KIT_SPARE + KIT_BYTES + 4] = gen(SC_KIT);
    }
    return r;
}

void core_rows_now_reset(void);
void core_rows_forget(void);

void core_lock_cancel(unsigned field, void *item);

/* a kit load is a kit change: no trig of the new kit has played yet, so no
 * voice keeps a mod p-lock (rows.c, 0.5) */
int st_kit_load(unsigned char *live, unsigned char *src)
{
    int r = st_kit_load_body(live, src), j;
    core_rows_now_reset();
    if (live && src) {
        int ok = st_image && known_id(rd32(src + KIT_SPARE + KIT_BYTES)) &&
                 src[KIT_SPARE + KIT_BYTES + 4] == gen(SC_KIT);
        for (j = 0; j < KIT_BYTES; j++)
            live[KIT_HOME + j] = ok ? src[KIT_SPARE + j] : 0;
        core_dst_keep_kit(live, src);    /* gap 7: stock's load wrote 0 over a mod target */
        core_dst_clean_kit(live, !ok);  /* 0.5: macro targets and FX and CV Dests, as the sounds' */
        if (!ok && st_image && known_id(rd32(src + KIT_SPARE + KIT_BYTES)))   /* (0.14) */
            convert(SC_KIT, src[KIT_SPARE + KIT_BYTES + 4], src, 0, 0, live, 0);
        if (!ok && st_image)
            adopt(SC_KIT, live, src, rd32(src + KIT_SPARE + KIT_BYTES));   /* (0.12) */
        else if (ok && !own_item(src))  /* (0.14) another project's record */
            core_store_set((unsigned)core_xh_kit, live, 0, 0);
    }
    return r;
}

int st_glob_save(unsigned char *dst, unsigned char *live)
{
    int kept = dst && guarded_at(dst), r, g = global_slot(live), j;
    unsigned char was[GLOBAL_ID + 5];
    if (kept)                           /* (0.12) the guard */
        for (j = 0; j < GLOBAL_ID + 5; j++)
            was[j] = dst[global_at(j)];
    r = st_glob_save_body(dst, live);
    if (kept)
        for (j = 0; j < GLOBAL_ID + 5; j++)
            dst[global_at(j)] = was[j];
    else if (dst) {
        for (j = 0; j < GLOBAL_BYTES; j++)
            dst[global_at(j)] = g >= 0 ? core_store_globals[g][j] : 0;
        for (j = 0; j < 4; j++)
            dst[global_at(GLOBAL_ID + j)] = core_store_ids[0] >> (24 - 8 * j);
        dst[global_at(GLOBAL_ID + 4)] = gen(SC_GLOBAL);
    }
    return r;
}

int st_glob_load(unsigned char *live, unsigned char *src)
{
    int r = st_glob_load_body(live, src), g = global_slot(live), j;
    if (src && g >= 0) {
        int ok = st_image && global_ok(src);
        unsigned id = 0;
        for (j = 0; j < GLOBAL_BYTES; j++)
            core_store_globals[g][j] = ok ? src[global_at(j)] : 0;
        for (j = 0; j < 4; j++)
            id = id << 8 | src[global_at(GLOBAL_ID + j)];
        if (!ok && st_image && known_id(id))   /* (0.14) */
            convert(SC_GLOBAL, src[global_at(GLOBAL_ID + 4)], src, 0, 0, live, g);
    }
    return r;
}

/* ---- inits: stock leaves the spare bytes as they were ---- */

int st_pat_init(unsigned char *pattern, int a)
{
    int r = st_pat_init_body(pattern, a), j;   /* its track inits go through st_track_init */
    if (pattern)
        for (j = 0; j < HOME_BYTES; j++)
            pattern[PATTERN_HOME + j] = 0;
    return r;
}

int st_track_init(unsigned char *track, int a)
{
    int r = st_track_init_body(track, a), j;
    if (track)
        for (j = 0; j < HOME_BYTES; j++)
            track[TRACK_HOME + j] = 0;
    return r;
}

int st_sound_init(unsigned char *sound)
{
    int r = st_sound_init_body(sound), j;
    if (sound)
        for (j = 0; j < SOUND_BYTES; j++)
            sound[sound_at(j)] = 0;
    return r;
}

int st_kit_init(unsigned char *kit)
{
    int r = st_kit_init_body(kit), j;         /* its 4 sounds go through st_sound_init */
    if (kit)
        for (j = 0; j < KIT_BYTES; j++)
            kit[KIT_HOME + j] = 0;
    return r;
}

/* CREATE NEW and the project reset: a fresh store, and no global data */
int st_proj_init(void *project)
{
    int r = st_proj_init_body(project), g, j;
    proj_slot = -1;                            /* (0.12) a new project has no slot until its save */
    loaded_id = 0;
    guard = 0;
    core_rows_now_reset();                     /* no playing mod p-locks (rows.c, 0.5) */
    store_clear(S, 0, STORE_BYTES);
    store_header(S);
    for (g = 0; g < 4; g++)
        for (j = 0; j < GLOBAL_BYTES; j++)
            core_store_globals[g][j] = 0;
    ext_boot = 0;
    core_ext_new();                            /* (0.14) a new ID, its records at defaults */
    project_event(0, 0);
    return r;
}

/* After any project load: the stored project's store drops what this layout
 * can't read, then takes this build's header, and the mods hear of it, with
 * the scopes the loaded image (a file's buffer, else the stored project) had
 * nothing for. A file of another project version (st_image 0) brings no
 * project data. The global slots were checked one by one as they loaded. */
static void guard_take(const unsigned char *img);
static void stored_clear(void);

static struct moved pmv[MOVES_MAX];

int st_proj_load(void *live, unsigned char *src, void *progress)
{
    int r, s, nmv = 0;
    unsigned char *from;
    unsigned dropped = 0;
    core_ext_load_begin();              /* (0.14) the load's field writes wait for core_ext_finish */
    stage_reset();
    r = st_proj_load_body(live, src, progress);
    from = is_image(src) ? src : st_image;
    /* (0.12) the load's slot and the layout its image carried; a layout this
     * build can't read turns the guard on in per-project mode, and the
     * stored project then keeps the image's mod data as it is */
    proj_slot = slot_next;
    slot_next = -1;
    loaded_id = from && st_image ? store_id(from) : 0;
    guard = guard_auto && loaded_id && !known_id(loaded_id);
    /* its mod p-locks' codes are its layout's (rows.c, 0.5); no trig of it
     * has played yet */
    if (!from || !known_id(store_id(from)))
        core_rows_forget();
    core_rows_now_reset();
    if (!from || !st_image || !global_ok(from + GLOBALS_AT))
        dropped |= 1 << SC_GLOBAL;
    for (s = SC_TRACK; s <= SC_PROJECT; s++)
        if (!store_ok(from, s))
            dropped |= 1 << s;
    /* (0.14) project fields moved since it was saved: read before the clear */
    if ((r & 255) && !guard && from && st_image && known_id(store_id(from)) && !store_ok(from, SC_PROJECT))
        nmv = moved_from(SC_PROJECT, B(store_byte(from, 3 + SC_PROJECT)), from, 0, 0, pmv, MOVES_MAX, 0, 0, MV_ALL);
    if (guard) {
        if (from != S)
            guard_take(from);
    } else
        stored_clear();
    /* (0.14) the loaded project's extension; a load that failed (stock
     * checked the image before it wrote anything) keeps the records */
    if (r & 255) {
        moved_set(pmv, nmv, 0, 0);
        load_boot = ext_boot;                /* the guard's lift starts the extension as this load would */
        core_ext_finish(ext_boot, proj_slot);
    } else
        core_ext_load_failed();
    ext_boot = 0;
    project_event(1, dropped);
    return r;
}

/* the stored project's store drops what this layout can't read, then takes
 * this build's header (the global slots were checked one by one as they
 * loaded) */
static void stored_clear(void)
{
    if (!store_ok(S, SC_TRACK))
        store_clear(S, HEADER, PATTERNS_AT);
    if (!store_ok(S, SC_PATTERN))
        store_clear(S, PATTERNS_AT, PROJECT_AT);
    if (!st_image || !store_ok(S, SC_PROJECT))
        store_clear(S, PROJECT_AT, STORE_BYTES);
    store_header(S);
}

/* ---- the project file calls: the serializers work on the file's buffer ---- */

/* 0x40020772 (the buffer save), 0x400a77e4 (the file save) and 0x400a503c
 * (the background save): (image, live project, parts, progress) */
/* A whole save of the live project into another image (SAVE PROJECT AS's
 * file, a buffer) leaves the stored project as it was: stock writes only the
 * project's name there, its own data having reached it edit by edit. A mod's
 * fields reach it only through stock's saves, so after such a save core
 * copies the bytes it owns from the image the save just wrote into the
 * stored project, part by part as the save wrote them (flags: 2 the global
 * slots, 4 the kits and their sounds, 8 the patterns, 0x20 the sound pool).
 * Then a power cycle straight after the save keeps the mods' fields, as it
 * keeps stock's own edits. Only core's bytes are copied. */
#define LIVE_PROJECT ((void *)0x40653c4c)
#define KITS_AT 0x199334                        /* an image's 128 kits, then */
#define KIT_STORED 0x96a
#define POOL_AT 0x1e9ed0                        /* its 128 pool sounds */
#define SOUND_STORED_SIZE 0x15e

static void sound_bytes(unsigned char *to, const unsigned char *from)
{
    unsigned j;
    for (j = 0; j < SOUND_BYTES; j++)
        to[sound_at(j) + SOUND_STORED] = from[sound_at(j) + SOUND_STORED];
    for (j = 0; j < 4; j++)
        to[sound_id_at[j]] = from[sound_id_at[j]];
    to[SOUND_GEN] = from[SOUND_GEN];
}

static void kit_bytes(unsigned char *to, const unsigned char *from)
{
    unsigned j;
    for (j = 0; j < KIT_BYTES + 5; j++)         /* the data, the ID and the generation */
        to[KIT_SPARE + j] = from[KIT_SPARE + j];
    for (j = 0; j < 4; j++)
        sound_bytes(to + STORED_KIT_SOUNDS + SOUND_STORED_SIZE * j,
                    from + STORED_KIT_SOUNDS + SOUND_STORED_SIZE * j);
}

static void to_stored(const unsigned char *img, int flags)
{
    unsigned i, j;
    if (flags & 2)
        for (i = 0; i < 4; i++)
            for (j = 0; j < GLOBAL_ID + 5; j++)
                S[GLOBALS_AT + GLOBAL_STORED * i + global_at(j)] = img[GLOBALS_AT + GLOBAL_STORED * i + global_at(j)];
    if (flags & 4) {
        for (i = 0; i < 128; i++)
            kit_bytes(S + KITS_AT + KIT_STORED * i, img + KITS_AT + KIT_STORED * i);
        if (rd32(img + (WORKING_KIT_INDEX - S)) == rd32(WORKING_KIT_INDEX))   /* the same kit's copy */
            kit_bytes(WORKING_KIT, img + (WORKING_KIT - S));
    }
    if (flags & 0x20)
        for (i = 0; i < 128; i++)
            sound_bytes(S + POOL_AT + SOUND_STORED_SIZE * i, img + POOL_AT + SOUND_STORED_SIZE * i);
    if (flags & 8)
        store_copy(S, (unsigned char *)img, 0, STORE_BYTES);
}

/* (0.12) the guard's copies. guard_take: a guarded load's image gives its
 * mod bytes to the stored project as they are (the kits, their sounds and
 * the working kit, the pool, the global slots, the tagged store with its
 * header), so the stored project is the loaded project's saved copy, which
 * the guard then keeps. from_stored: a guarded whole save of the live
 * project into another image (SAVE PROJECT, SAVE PROJECT AS) gives it the
 * stored project's mod bytes by the parts it wrote, the reverse of
 * to_stored: the saved copy keeps the loaded project's mod data, and SAVE
 * PROJECT AS's copy has its source's. */
static void copy_kits(unsigned char *to, const unsigned char *from)
{
    unsigned i;
    for (i = 0; i < 128; i++)
        kit_bytes(to + KITS_AT + KIT_STORED * i, from + KITS_AT + KIT_STORED * i);
    kit_bytes(to + (WORKING_KIT - S), from + (WORKING_KIT - S));
}

static void guard_take(const unsigned char *img)
{
    to_stored(img, 2 | 8 | 0x20);
    copy_kits(S, img);
}

static void from_stored(unsigned char *img, int flags)
{
    unsigned i, j;
    if (flags & 2)
        for (i = 0; i < 4; i++)
            for (j = 0; j < GLOBAL_ID + 5; j++)
                img[GLOBALS_AT + GLOBAL_STORED * i + global_at(j)] = S[GLOBALS_AT + GLOBAL_STORED * i + global_at(j)];
    if (flags & 4)
        copy_kits(img, S);
    if (flags & 0x20)
        for (i = 0; i < 128; i++)
            sound_bytes(img + POOL_AT + SOUND_STORED_SIZE * i, S + POOL_AT + SOUND_STORED_SIZE * i);
    if (flags & 8)
        store_copy(img, S, 0, STORE_BYTES);
}

int st_file_save(unsigned char *dst, void *live, int flags, void *progress)
{
    int r;
    unsigned t0;
    st_image = dst;
    core_follow_img = dst != S ? (unsigned)dst : 0;   /* (0.14) its copies carry no handle (extio.c) */
    t0 = SER_DTCN0;
    r = PROJECT_SAVE(dst, live, flags, progress);
    core_ser_ms = (SER_DTCN0 - t0) / 132000u;
    core_follow_img = 0;
    st_image = S;
    if (r && dst != S && live == LIVE_PROJECT && is_image(dst)) {
        if (guard)
            from_stored(dst, flags);
        else
            to_stored(dst, flags);
    }
    return r;
}

/* 0x400209ec: (live project, image, progress) */
int st_file_load(void *live, unsigned char *src, void *progress)
{
    int r;
    st_image = src && rd32(src) == 0xbeefbaba && rd32(src + 4) == IMAGE_VERSION ? src : 0;
    r = PROJECT_LOAD(live, src, progress);   /* through st_proj_load */
    st_image = S;
    return r;
}

/* ---- the SysEx project commands: whole stored songs ----
 * The SysEx handler copies, swaps and writes stored song records (0x518 B,
 * the working song and songs 1..16 of a project image) with memcpy. Byte +0
 * of each of a record's 256 entries is the tagged store, which belongs to the
 * image, not the song: copy everything else and leave the target's store
 * bytes. In a swap the temporary buffer keeps its own (garbage) bytes, so
 * both slots end with their own. Any other length is a plain copy. */

void *st_song_copy(unsigned char *dst, const unsigned char *src, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++)
        if (n != SONG_SIZE || i < SONG_ENTRIES || i >= SONG_ENTRIES + 4 * 256 ||
            ((i - SONG_ENTRIES) & 3))
            dst[i] = src[i];
    return dst;
}

/* The same commands copy, write and swap whole stored patterns (0x32ae B)
 * with memcpy. A pattern's track and pattern fields are kept by slot in the
 * image's store, so they can't follow it: clear the target slot's, so the
 * pattern loads with its mods' defaults instead of the slot's old values.
 * Only a scope this layout reads there is cleared. A swap's temporary buffer
 * is in no image and is left alone. */

void *st_pattern_copy(unsigned char *dst, const unsigned char *src, unsigned n)
{
    unsigned char *img;
    unsigned i, t, j, T = SPLIT_T, P = SPLIT_P;
    int k;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
    if (n != REC_PATTERN || !(img = pattern_image(dst)) || (k = pattern_index(img, dst)) < 0)
        return dst;
    if (store_ok(img, SC_TRACK))
        for (t = 0; t < TRACKS_A_PATTERN; t++)
            for (j = 0; j < T; j++)
                B(store_byte(img, HEADER + (TRACKS_A_PATTERN * k + t) * T + j)) = 0;
    if (store_ok(img, SC_PATTERN))
        for (j = 0; j < P; j++)
            B(store_byte(img, PATTERNS_AT + P * k + j)) = 0;
    return dst;
}

/* ---- for mods: a field's value in an item ----
 * field: the descriptor elekloader gives the field's symbol: the scope in
 * bits 28..31, the width (1..32) in bits 22..27 and the bit offset in the
 * scope's bytes in bits 0..21, most significant bit first.
 * item and index, by scope: a sound, the live sound; a kit, the live kit; a
 * global slot, index 0..3; a pattern track, the live pattern and index 0..5
 * (the track); a pattern, the live pattern; the project, neither.
 *
 * One byte can hold fields of several mods, and mods use them from the UI
 * and from the audio interrupt, so a field is read and written with
 * interrupts masked: no write is lost to another's, and no reader sees half
 * a value. */

static unsigned short irq_mask(void)
{
    unsigned short sr;
    __asm__ volatile("move.w %%sr,%0\n\tmove.w #0x2700,%%sr" : "=d"(sr) : : "memory");
    return sr;
}

static void irq_restore(unsigned short sr)
{
    __asm__ volatile("move.w %0,%%sr" : : "d"(sr) : "memory");
}

static volatile unsigned char *field_base(unsigned scope, unsigned char *item, int index)
{
    switch (scope) {
    case SC_SOUND:
        return item;
    case SC_KIT:
        return item ? item + KIT_HOME : 0;
    case SC_GLOBAL:
        return (unsigned)index < 4 ? core_store_globals[index] : 0;
    case SC_TRACK:
        return item && (unsigned)index < TRACKS_A_PATTERN ? item + LIVE_TRACK * index + TRACK_HOME : 0;
    case SC_PATTERN:
        return item ? item + PATTERN_HOME : 0;
    }
    return 0;
}

static volatile unsigned char *field_byte(unsigned scope, volatile unsigned char *base, unsigned k)
{
    if (scope == SC_SOUND)
        return base + sound_at(k);
    return scope == SC_PROJECT ? store_byte(S, PROJECT_AT + k) : base + k;
}

/* ---- (0.14) the stage replayed (core-ar2 0.28's, with the A4's copies) ----
 * extio.c's core_ext_finish (under its lock, loading over): the stage into
 * the loaded project's records, or (keep 0) nowhere. The stored project's
 * copy of each item then takes the item as converted (its handle, this
 * layout's ID and generation), as an edit's would: else a power cycle
 * before a save reloads the old copy, which converts again into new records
 * while the first ones are still held, and a full project runs out of them.
 * Its copy: a kit as last saved (the live project's second set) goes to the
 * stored kit of its number, the current kit as edited (the first set) to
 * the working kit's copy, and their sounds the same way; other kits as
 * edited have no copy of their own (stock's kit save writes them); a pool
 * sound to the stored pool; a global slot to its stored slot; a pattern's
 * tracks and pattern (whose bytes hold the tracks' handle) to its place in
 * the stored project's store (the working pattern is index 0). */
#define X_LIVE_POOL ((unsigned char *)0x4129f99a)      /* the live project +0xc4bd4e: the 128 pool sounds */
#define X_LIVE_SOUND 0x152
#define X_LIVE_WPATTERN ((unsigned char *)0x40653c5c)  /* the working pattern, then the 128 */
#define X_LIVE_PATTERN 0x16fda

static void sound_out(unsigned char *dst, const unsigned char *live)
{
    unsigned j;
    for (j = 0; j < SOUND_BYTES; j++)
        dst[sound_at(j) + SOUND_STORED] = live[sound_at(j)];
    for (j = 0; j < 4; j++)
        dst[sound_id_at[j]] = core_store_ids[0] >> (24 - 8 * j);
    dst[SOUND_GEN] = gen(SC_SOUND);
}

static void kit_out(unsigned char *dst, const unsigned char *live)
{
    unsigned j;
    for (j = 0; j < KIT_BYTES; j++)
        dst[KIT_SPARE + j] = live[KIT_HOME + j];
    wr32(dst + KIT_SPARE + KIT_BYTES, core_store_ids[0]);
    dst[KIT_SPARE + KIT_BYTES + 4] = gen(SC_KIT);
}

static void stage_through(unsigned scope, unsigned char *item, int index)
{
    unsigned off, k, t, cur = rd32(WORKING_KIT_INDEX), j;
    if (guard || (!item && scope != SC_GLOBAL))   /* (0.17) a global slot is named by index alone */
        return;
    switch (scope) {
    case SC_KIT:
    case SC_SOUND:
        off = (unsigned)(item - LIVE_KITS);
        if (item >= LIVE_KITS && off < 2 * LIVE_KIT_SIZE * 128) {
            int saved = off >= LIVE_KIT_SIZE * 128;
            unsigned char *dst;
            k = off / LIVE_KIT_SIZE % 128;
            off %= LIVE_KIT_SIZE;
            if (!saved && k != cur)
                return;
            dst = saved ? S + KITS_AT + KIT_STORED * k : WORKING_KIT;
            if (scope == SC_KIT && !off)
                kit_out(dst, item);
            else if (scope == SC_SOUND && off >= KIT_SOUNDS && (off - KIT_SOUNDS) % X_LIVE_SOUND == 0 &&
                     (t = (off - KIT_SOUNDS) / X_LIVE_SOUND) < 4)
                sound_out(dst + STORED_KIT_SOUNDS + SOUND_STORED_SIZE * t, item);
            return;
        }
        off = (unsigned)(item - X_LIVE_POOL);
        if (scope == SC_SOUND && item >= X_LIVE_POOL && off % X_LIVE_SOUND == 0 && off / X_LIVE_SOUND < 128)
            sound_out(S + POOL_AT + SOUND_STORED_SIZE * (off / X_LIVE_SOUND), item);
        return;
    case SC_GLOBAL:
        if ((unsigned)index >= 4)
            return;
        for (j = 0; j < GLOBAL_BYTES; j++)
            S[GLOBALS_AT + GLOBAL_STORED * index + global_at(j)] = core_store_globals[index][j];
        for (j = 0; j < 4; j++)
            S[GLOBALS_AT + GLOBAL_STORED * index + global_at(GLOBAL_ID + j)] = core_store_ids[0] >> (24 - 8 * j);
        S[GLOBALS_AT + GLOBAL_STORED * index + global_at(GLOBAL_ID + 4)] = gen(SC_GLOBAL);
        return;
    case SC_TRACK:
    case SC_PATTERN:
        off = (unsigned)(item - X_LIVE_WPATTERN);
        if (item < X_LIVE_WPATTERN || off % X_LIVE_PATTERN || off / X_LIVE_PATTERN > 128)
            return;
        pattern_out(S, (int)(off / X_LIVE_PATTERN), item, store_ok(S, SC_TRACK), store_ok(S, SC_PATTERN));
        return;
    }
}

/* (0.17) Stock writes each edit of its own into the stored project as it
 * happens (the current kit's parameters into the working kit's copy, a
 * pattern's trigs and length, a pool sound, a global slot, the tempo), so a
 * power cycle with no save keeps them: its power-fail handler writes only the
 * stored project. A field set with core_store_set is written through the same
 * way, in every scope, as core-ar2's since 0.7: a kit or sound of the current
 * kit as edited (to the working kit), a kit as last saved (to its stored
 * kit), a pool sound, a global slot (each small enough to copy whole, with its
 * layout ID and generation, as stage_through does), and a track or pattern of
 * the working pattern or of the 128, where only the bytes the field spans go
 * to its slot in the stored project's store, when that store is this
 * layout's (as it is after every load core doesn't guard). Other items (a
 * kit as edited that isn't the current one, a buffer outside the live
 * project) reach the stored project by stock's saves, as their stock data
 * does. Not while the guard is on, nor for an item ev_store_adopt sets.
 * Called with interrupts masked. */
static void field_through(unsigned scope, unsigned char *item, int index, unsigned o, unsigned w)
{
    unsigned off, n, k, T = SPLIT_T, P = SPLIT_P;
    if (guard || (item && item == adopting))
        return;
    if (scope != SC_TRACK && scope != SC_PATTERN) {
        if (scope != SC_PROJECT)                    /* the project's fields are in the stored project */
            stage_through(scope, item, index);
        return;
    }
    off = (unsigned)(item - X_LIVE_WPATTERN);
    if (!item || item < X_LIVE_WPATTERN || off % X_LIVE_PATTERN || (n = off / X_LIVE_PATTERN) > 128 ||
        (scope == SC_TRACK && (unsigned)index >= TRACKS_A_PATTERN) || !store_ok(S, scope))
        return;
    for (k = o >> 3; k <= (o + w - 1) >> 3; k++)
        if (scope == SC_PATTERN) {
            if (k < P)
                B(store_byte(S, PATTERNS_AT + P * n + k)) = item[PATTERN_HOME + k];
        } else if (k < T)
            B(store_byte(S, HEADER + (TRACKS_A_PATTERN * n + index) * T + k)) =
                item[LIVE_TRACK * index + TRACK_HOME + k];
}

void core_store_stage_replay(int keep)
{
    unsigned i;
    unsigned short sr;
    for (i = 0; keep && i < stage_n; i++) {
        staged_src = stage_b + stage_e[i].off;
        staged_len = stage_e[i].len;
        moved_from(stage_e[i].scope, stage_e[i].gen, 0, 0, 0, 0, 0, stage_e[i].item, stage_e[i].index, MV_EXT);
        sr = irq_mask();
        stage_through(stage_e[i].scope, stage_e[i].item, stage_e[i].index);
        irq_restore(sr);
    }
    staged_src = 0;
    stage_reset();
}

/* 0.6: a field's init (core-ar2 0.10's). Its descriptor carries the field's
 * slot in the table core_field_inits (1..63) in bits 16..21, 0 for a field
 * without one; no scope keeps 2^16 bits (the largest, the project's, keeps
 * 34,736), so the offset is bits 0..15. The field's bits keep value ^ init:
 * cleared bits (a new project, an init, another layout's data) read the
 * init, and every value goes through unchanged. Every core read and write
 * of a field comes here (rows.c, midi.c, value.c's slow read; value.c's fast
 * read XORs the same init), so p-locks, MIDI and the value read see the
 * value; the saves, loads, SysEx and the write-through copy the bits. */
extern const unsigned core_field_inits[];

static unsigned field_init(unsigned field)
{
    unsigned k = field >> 16 & 63;
    return k ? core_field_inits[k - 1] : 0;
}

/* (0.14) a byte-aligned 32-bit project field (the extension's stamp) in an
 * image's tagged store; 0 when the image's store is not this layout's */
unsigned core_store_image_word(const unsigned char *img, unsigned field)
{
    unsigned k = (field & 0xffff) >> 3, v = 0, i;
    if (!field || !img || !store_ok((unsigned char *)img, SC_PROJECT))
        return 0;
    for (i = 0; i < 4; i++)
        v = v << 8 | B(store_byte((unsigned char *)img, PROJECT_AT + k + i));
    return v;
}

static void image_word_set(unsigned char *img, unsigned field, unsigned v)
{
    unsigned k = (field & 0xffff) >> 3, i;
    for (i = 0; i < 4; i++)
        B(store_byte(img, PROJECT_AT + k + i)) = v >> (24 - 8 * i);
}

/* (0.14) PASTE PROJECT's slot write: extio.s's stub at 0x40020c30, in the
 * paste job (0x40020bbe), after stock copied the clipboard's image into
 * slot's cache entry and before 0x40020884(store, slot, progress) writes
 * it. The slot's extension comes from the copied one's when its header
 * carries the image's stamp, and both then take a new ID (extio.c's
 * core_ext_paste); the cache entry is 0x40020330(store, slot), a lookup
 * (0 for none), its image at +0xc. */
#define CACHE_ENTRY ((unsigned (*)(void *, int))0x40020330)
#define SLOT_WRITE ((int (*)(void *, int, void *))0x40020884)
int core_clip_project_from(void);

int core_paste_write(void *store, int slot, void *progress)
{
    unsigned e = CACHE_ENTRY(store, slot), id, count, nid = 0;
    unsigned char *img = e ? (unsigned char *)e + 0xc : 0;
    if (img && (unsigned)slot < 128) {
        id = core_store_image_word(img, (unsigned)core_x_id);
        count = core_store_image_word(img, (unsigned)core_x_count);
        core_ext_paste(core_clip_project_from(), slot, id, count, &nid);
        if (nid) {
            image_word_set(img, (unsigned)core_x_id, nid);
            image_word_set(img, (unsigned)core_x_count, 1);
        }
    }
    return SLOT_WRITE(store, slot, progress);
}

/* (0.14) field (at most 32 bits, in the first n bytes) out of an item's home
 * bytes as stored, b */
static unsigned home_bits(unsigned field, const unsigned char *b, unsigned n)
{
    unsigned w = field >> 22 & 63, o = field & 0xffff, v = 0, i;
    if (!field || o + w > 8 * n)
        return 0;
    for (i = 0; i < w; i++, o++)
        v = v << 1 | (b[o >> 3] >> (7 - (o & 7)) & 1);
    return v ^ field_init(field);
}

/* a stored sound's handle (p its stored bytes: live +x at +x + SOUND_STORED) */
static unsigned stored_sound_handle(unsigned fs, const unsigned char *p)
{
    unsigned char b[SOUND_BYTES];
    unsigned j, id = 0;
    for (j = 0; j < 4; j++)
        id = id << 8 | p[sound_id_at[j]];
    if (!known_id(id))
        return 0;
    for (j = 0; j < SOUND_BYTES; j++)
        b[j] = p[sound_at(j) + SOUND_STORED];
    return home_bits(fs, b, SOUND_BYTES);
}

static void stored_kit_handles(unsigned fs, unsigned fk, const unsigned char *p, void (*f)(int what, unsigned h))
{
    unsigned t;
    if (fk && known_id(rd32(p + KIT_SPARE + KIT_BYTES)))
        f(1, home_bits(fk, p + KIT_SPARE, KIT_BYTES));
    if (fs)
        for (t = 0; t < 4; t++)
            f(0, stored_sound_handle(fs, p + STORED_KIT_SOUNDS + SOUND_STORED_SIZE * t));
}

/* (0.14, extio.c's full-scope retry) the handles the stored project's copies
 * carry (the working kit, the 128 kits and their sounds, the pool, the
 * working pattern and the 128): a recall brings them back, and the scan of
 * the live items never sees them. f(0 sound, 1 kit, 2 pattern, handle); a
 * field of 0 skips its scope */
void core_store_stored_handles(unsigned fs, unsigned fk, unsigned fp, void (*f)(int what, unsigned h))
{
    unsigned char b[HOME_BYTES];
    unsigned k, j;
    stored_kit_handles(fs, fk, WORKING_KIT, f);
    for (k = 0; k < 128; k++)
        stored_kit_handles(fs, fk, S + KITS_AT + KIT_STORED * k, f);
    if (fs)
        for (k = 0; k < 128; k++)
            f(0, stored_sound_handle(fs, S + POOL_AT + SOUND_STORED_SIZE * k));
    if (fp && store_ok(S, SC_PATTERN) && SPLIT_P <= HOME_BYTES)
        for (k = 0; k < 129; k++) {
            for (j = 0; j < SPLIT_P; j++)
                b[j] = B(store_byte(S, PATTERNS_AT + SPLIT_P * k + j));
            f(2, home_bits(fp, b, SPLIT_P));
        }
}

/* (0.14, extio.c's copies) does [a, a + n) hold every byte of an inline
 * field (a handle) of the live item? */
int core_store_field_in(unsigned field, void *item, unsigned a, unsigned n)
{
    unsigned scope = field >> 28, w = field >> 22 & 63, o = field & 0xffff, k;
    volatile unsigned char *base = field_base(scope, item, 0);
    unsigned p;
    if (!field || scope >= SC_XSOUND || !base)
        return 0;
    for (k = o >> 3; k <= (o + w - 1) >> 3; k++) {
        p = (unsigned)field_byte(scope, base, k);
        if (p < a || p >= a + n)
            return 0;
    }
    return 1;
}

/* (0.14) element elem of an array field ("count"), in its item's extension
 * record; any other field reads as with core_store_get at element 0 and as
 * its default past it, and an element past the array's count reads its
 * default and takes no write */
unsigned core_store_get_at(unsigned field, void *item, int index, unsigned elem)
{
    unsigned v;
    unsigned short sr;
    if (field >> 28 < SC_XSOUND)
        return elem ? field_init(field) : core_store_get(field, item, index);
    sr = irq_mask();
    v = core_ext_get_at(field, item, index, elem);
    irq_restore(sr);
    return v ^ field_init(field);
}

void core_store_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    unsigned short sr;
    if (field >> 28 < SC_XSOUND) {
        if (!elem)
            core_store_set(field, item, index, value);
        return;
    }
    sr = irq_mask();
    core_ext_set_at(field, item, index, elem, value ^ field_init(field));
    irq_restore(sr);
}

/* (0.14) a byte blob ("bytes"): n bytes from byte at, out of the item's
 * extension record or into it. -> the bytes copied (0 past the blob or
 * during a project load) */
int core_store_read(unsigned field, void *item, int index, void *buf, unsigned at, unsigned n)
{
    return core_ext_blob(field, item, index, buf, at, n, 0);
}

int core_store_write(unsigned field, void *item, int index, const void *buf, unsigned at, unsigned n)
{
    return core_ext_blob(field, item, index, (unsigned char *)buf, at, n, 1);
}

unsigned core_store_get(unsigned field, void *item, int index)
{
    unsigned scope = field >> 28, w = field >> 22 & 63, o = field & 0xffff, v = 0, i, k, n;
    volatile unsigned char *base = field_base(scope, item, index);
    unsigned short sr;
    if (scope >= SC_XSOUND) {                 /* (0.14) a field in its item's extension record */
        sr = irq_mask();
        v = core_ext_get(field, item, index);
        irq_restore(sr);
        return v ^ field_init(field);
    }
    if (scope != SC_PROJECT && !base)
        return 0;
    n = ((o & 7) + w + 7) >> 3;               /* the bytes it spans */
    sr = irq_mask();
    if (n <= 4) {                             /* (0.5) a byte at a time: every field but a 26..32-bit one off its byte */
        for (k = o >> 3, i = 0; i < n; i++, k++)
            v = v << 8 | B(field_byte(scope, base, k));
        v >>= 8 * n - (o & 7) - w;
        if (w < 32)
            v &= (1u << w) - 1;
    } else
        for (i = 0; i < w; i++, o++)
            v = v << 1 | (B(field_byte(scope, base, o >> 3)) >> (7 - (o & 7)) & 1);
    irq_restore(sr);
    return v ^ field_init(field);
}

void core_store_set(unsigned field, void *item, int index, unsigned value)
{
    unsigned scope = field >> 28, w = field >> 22 & 63, o = field & 0xffff, i;
    volatile unsigned char *base = field_base(scope, item, index), *p;
    unsigned short sr;
    if (scope >= SC_XSOUND) {                 /* (0.14) into its item's extension record */
        sr = irq_mask();
        core_ext_set(field, item, index, value ^ field_init(field));
        irq_restore(sr);
        return;
    }
    if (scope != SC_PROJECT && !base)
        return;
    value ^= field_init(field);
    sr = irq_mask();
    for (i = 0; i < w; i++, o++) {
        unsigned bit = 0x80 >> (o & 7);
        p = field_byte(scope, base, o >> 3);
        if (value >> (w - 1 - i) & 1)
            *p |= bit;
        else
            *p &= ~bit;
    }
    field_through(scope, item, index, field & 0xffff, w);   /* (0.17) every scope, as stock's own edits */
    irq_restore(sr);
    if (scope == SC_SOUND || scope == SC_KIT)
        core_lock_cancel(field, item);         /* no slide of it now (rows.c, 0.5) */
}

/* ---- handles (core-ar2 0.11's): every handle field's value in the live project ----
 * The linker gives core_handles, the descriptor of each field a mod declared
 * "handle": true (zero-terminated). core_handle_fields calls fn(field, item,
 * index, value) for each item of the live project whose handle is not 0,
 * with the item and index core_store_get takes: the 128 kits as edited, then
 * as last saved (the live project +0xbe0cea, what a project save writes),
 * each followed by its 4 sounds; the 4 global slots; the 128 patterns and
 * their 6 tracks; the project. The working pattern (the live project +0x10,
 * a copy of one of the 128) is left out. The A4 has no sound pool in the
 * live project. UI task. */
extern const unsigned core_handles[];

typedef void (*core_handle_fn)(unsigned field, void *item, int index, unsigned value);

#define LIVE_KITS_SAVED 0x4b000                 /* the kits as last saved, after the 128 as edited */
#define LIVE_PATTERN_0 ((unsigned char *)0x40653c5c + 0x16fda)  /* live pattern 0, after the working one */
#define LIVE_PATTERN_SIZE 0x16fda

static void handle_at(core_handle_fn fn, unsigned field, void *item, int index)
{
    unsigned v = core_store_get(field, item, index);
    if (v)
        fn(field, item, index, v);
}

void core_handle_fields(core_handle_fn fn)
{
    const unsigned *h;
    unsigned char *kit, *p;
    int k, t, s;
    if (!fn)
        return;
    for (h = core_handles; *h; h++)
        switch (*h >> 28) {
        case SC_SOUND:
        case SC_KIT:
            for (s = 0; s < 2; s++)
                for (k = 0; k < 128; k++) {
                    kit = LIVE_KITS + (s ? LIVE_KITS_SAVED : 0) + LIVE_KIT_SIZE * k;
                    if (*h >> 28 == SC_KIT)
                        handle_at(fn, *h, kit, 0);
                    else
                        for (t = 0; t < 4; t++)
                            handle_at(fn, *h, kit + KIT_SOUNDS + 0x152 * t, 0);
                }
            break;
        case SC_GLOBAL:
            for (k = 0; k < 4; k++)
                handle_at(fn, *h, 0, k);
            break;
        case SC_TRACK:
        case SC_PATTERN:
            for (k = 0; k < 128; k++) {
                p = LIVE_PATTERN_0 + LIVE_PATTERN_SIZE * k;
                if (*h >> 28 == SC_PATTERN)
                    handle_at(fn, *h, p, 0);
                else
                    for (t = 0; t < TRACKS_A_PATTERN; t++)
                        handle_at(fn, *h, p, t);
            }
            break;
        case SC_PROJECT:
            handle_at(fn, *h, 0, 0);
            break;
        }
}

/* 0.6: the modified mark (core-ar2 0.8's). After an edit of the live
 * project, a project load asks first; stock marks the project modified
 * (SET_MODIFIED(model, 1)) from the UI task on the project's change signal,
 * and an edit of only mod fields sends none (the page edits' mark is
 * 0x400befce's call). The mark is the byte 0x4045c8c2 of the settings
 * block, which the load reads (0x4003df98, through 0x400a5bea): ANY CHANGES
 * WILL BE LOST for the active slot, SAVE ... BEFORE LOADING for another.
 * core_project_edited asks for the mark from any task or the audio
 * interrupt; core_edit_tick (ev_tick, the UI task) makes it, with the
 * project model in the shared_ptr at 0x418717c8 (written only by its
 * get-or-create, 0x401494de). Core calls it for its own edits (a mod page's knob, a
 * lockable parameter's CC or NRPN); a mod calls it after its own keys or
 * settings change a field. */
#define PROJECT_MODEL (*(void *volatile *)0x418717c8)   /* a shared_ptr: the model, its count at +4 */
#define SET_MODIFIED ((int (*)(void *, int))0x400a5bba)  /* 0 when no project is loaded */

static volatile unsigned char edited;

void core_project_edited(void)
{
    edited = 1;
}

void core_edit_tick(void *ctrl)
{
    void *model = PROJECT_MODEL;
    (void)ctrl;
    if (!edited || !model)
        return;
    edited = 0;
    SET_MODIFIED(model, 1);
}

/* ---- ev_project_save (0.6, core-ar2 0.10's): a whole save of the live project ----
 * Every front-panel save of the project ends in one routine,
 * 0x400a771a(project model, slot, progress), which holds the file save site
 * 0x400a77e4 (st_file_save): it serializes the live project into the slot's
 * image, writes it to the +Drive and, when that worked, makes the slot the
 * active one (0x400a5b74) and clears the modified mark; it returns a byte, 0
 * when the save failed. Two jobs call it: the save job (0x4003da46, built by
 * 0x4003d448 with its SAVING box, which 0x4003ecbe queues after its
 * OVERWRITE and WRITE PROTECTED asks), and the load job (0x4003daf0) for
 * LOAD of an empty slot, after CREATE NEW (0x400a9f1e(model, -1), so
 * ev_project 0 first), returning to 0x4003dc26. No other whole save writes
 * a slot: the other calls of the file save (0x4001141e) copy the project
 * into RAM. Core calls the mods' ev_project_save handlers f(pre, how) around
 * it as core-ar2 does (store.h): how's kind in bits 0..7 (1 the active
 * slot, 2 another, 3 the empty slot's LOAD), the slot in bits 8..15 (255:
 * none) and, in the call after, bit 16 when the save failed. */
typedef void (*ev_project_save_t)(unsigned pre, unsigned how);
extern const ev_project_save_t ev_project_save[];
extern int st_proj_save_body(void *model, int slot, void *progress);

#define ACTIVE_SLOT ((int (*)(void *))0x400a5b9c)     /* -1: none */
#define SAVE_NEW_RET 0x4003dc26u                        /* the empty slot's LOAD: the call's return */
#define SAVE_SAME 1
#define SAVE_OTHER 2
#define SAVE_NEW 3
#define SAVE_FAILED 0x10000

static void save_event(unsigned pre, unsigned how)
{
    const ev_project_save_t *f;
    for (f = ev_project_save; *f; f++)
        (*f)(pre, how);
}

int st_proj_save(void *model, int slot, void *progress)
{
    int active = ACTIVE_SLOT(model), to = slot < 0 ? active : slot, r;
    unsigned how;
    if ((unsigned)__builtin_return_address(0) == SAVE_NEW_RET)
        how = SAVE_NEW;
    else
        how = to >= 0 && to == active ? SAVE_SAME : SAVE_OTHER;
    how |= ((unsigned)to < 128 ? (unsigned)to : 255) << 8;
    save_event(1, how);
    core_ext_save(to);                  /* (0.14) the extension, then the stamp stock saves */
    r = st_proj_save_body(model, slot, progress);
    if ((r & 255) && (unsigned)to < 128)
        proj_slot = to;                 /* (0.12) stock makes it the active slot */
    save_event(0, (r & 255) ? how : how | SAVE_FAILED);
    return r;
}

/* ---- (0.12) per-project state: the API (analog-four-mk2/store.h) ---- */

/* the site 0x400aa196: LOAD PROJECT's slot load (model, slot, progress),
 * which reads the slot's image through the project load (st_proj_load) and
 * makes the slot active once it worked; its result byte is 0 when the load
 * failed */
int core_slot_load_body(void *model, int slot, void *progress);

int core_slot_load(void *model, int slot, void *progress)
{
    int was = proj_slot, r;
    slot_next = (unsigned)slot < 128 ? slot : -1;
    r = core_slot_load_body(model, slot, progress);
    slot_next = -1;
    if (!(r & 255))
        proj_slot = was;                /* stock keeps its active slot too */
    return r;
}

/* the live project's slot, 0..127, or -1: the slot it was loaded from (set
 * before ev_project), saved to last, or none (CREATE NEW, a project from
 * SysEx or Overbridge). At boot, stock's own. Any task. */
int core_project_slot(void)
{
    return proj_slot;
}

/* the layout ID the last loaded project image carried, read before core
 * gives the stored project this build's header; 0 for none */
unsigned core_project_layout_id(void)
{
    return loaded_id;
}

/* The guard. On, the live project's saved mod data is left as saved:
 * core_store_set writes no further than the live item, and the stored
 * project and a whole save's image keep their mod bytes (sounds, kits,
 * global slots, the tagged store with its header); the save into any other
 * target is as ever. Off, from on: the stored project then drops what this
 * layout can't read and takes this build's header, as an unguarded load
 * does, and the extension the guarded load left out starts as that load's
 * would have (core_ext_unguard), so mods' fields take writes again. Every project load sets it again, CREATE NEW clears it. UI task. */
void core_store_guard(int on)
{
    if (on)
        guard = 1;
    else if (guard) {
        guard = 0;
        stored_clear();
        core_ext_unguard(load_boot, proj_slot);
    }
}

int core_store_guarded(void)
{
    return guard;
}

/* per-project mode, from ev_boot_drive (before the boot's project load): a
 * project load whose image carries a layout ID this build can't read (not
 * its own, not an ancestor) turns the guard on, before ev_project. Off (the
 * default), such a load drops that data, as before. */
void core_store_guard_auto(int on)
{
    guard_auto = on != 0;
}

/* ev_boot_drive: f(), once at boot, from the site 0x401061e8 in main()
 * (store.s), before its call of 0x400f1b18: the heap is up, the +Drive's
 * init done (0x40106124..0x4010613a; its result word 0x41865e98 is 0 when it
 * came up, which a handler checks before it reads) and the power-off image
 * read (0x401061a4); the audio interrupt (0x4010623a) and the UI task
 * (0x40106302) have not started. A factory boot skips it. 0x400f1b18 is the
 * boot's project load (the parameter maps, then 0x400145f6, stock's
 * check-and-load of the stored image into the live project through
 * 0x40011054, the boot word's reset and an upgraded image's save), so
 * nothing has loaded the live project yet: the Drive Loader links the +Drive
 * mods and may set the live layout (core_store_ids, core_store_gens), and
 * the boot's load and its ev_project(1) then read with it, unlike core-ar2
 * 0.14's, which loads again. The collection has no spare entries: a +Drive
 * mod is not called in it. */
typedef void (*ev_boot_drive_t)(void);
extern const ev_boot_drive_t ev_boot_drive[];

void core_boot_drive(void)
{
    const ev_boot_drive_t *f;
    for (f = ev_boot_drive; *f; f++)
        (*f)();
    core_ext_relayout();                /* (0.14) the +Drive mods' extension layout, before the boot's load reads it */
    core_ext_cold_relayout();           /* (0.15) then their cold layout, before the load reads either */
    slot_next = ACTIVE_BYTE;            /* (0.12) the boot's load: stock's active slot, kept from its last load or save */
    if ((unsigned)slot_next >= 128)
        slot_next = -1;
    ext_boot = 1;                       /* (0.14) the next load is the boot's: its working extension */
}

/* ev_drive_format: f(fs), from the site 0x40074af6 in FORMAT +DRIVE
 * (0x40074984; store.s), after stock erased the project and sound slots and
 * before it writes the header again, holding the store's mutex; fs is the
 * MmcFs. Both formats reach it: the menu's, and the one at UI start on a card
 * with no header. The Drive Loader empties its own store there. No spare
 * entries. */
typedef void (*ev_drive_format_t)(void *fs);
extern const ev_drive_format_t ev_drive_format[];

void core_drive_format(void *fs)
{
    const ev_drive_format_t *f;
    for (f = ev_drive_format; *f; f++)
        (*f)(fs);
    core_ext_format();                  /* (0.14) every slot's extension goes with its project */
}
