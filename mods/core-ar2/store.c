/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.3: mod storage on the Analog Rytm MKII, OS 1.74 only (core 0.2
 * is the last with 1.73). Every address here is 1.74's.
 *
 * Mods declare fields in their mod.json ("storage"); elekloader places them
 * at build time from the build's lockfile (docs/ADAPTING.md, "Mod storage")
 * and gives each one an absolute symbol, its descriptor, which a mod passes to
 * core_store_get and core_store_set. Bits at zero always mean the mod's
 * default: from 0.10 a field declared with "init": N reads N there, as the
 * field's bits keep value ^ N (field_init below).
 *
 * Each item keeps its fields in a live home inside stock's own objects, so
 * copy, paste, undo and pattern switch carry them with no hooks:
 *
 *   scope     live home                         persisted in
 *   sound     live sound +0x6d..+0x6f (3 B)     stored sound +0x70..+0x72, with
 *             and the 4 velocity routes' amount the layout ID (+0x73) and the
 *             low bytes +0x71, +0x74, +0x77,    sound generation (+0x77), and
 *             +0x7a (from 0.3; route.s)         +0x78..+0x7b
 *   kit       live kit FX words 38..41          stored kit +0x7c6+0x50..+0x57,
 *             (+0x796..+0x79d, 8 B)             with the layout ID (+0x58) and
 *                                               the kit generation (+0x5c)
 *   global    core_store_globals (5 B a slot)   stored slot +0x4b..+0x4f
 *   track     live track +785.. (64 B)          the tagged store: the first T B
 *   pattern   live pattern +85696.. (64 B)      the tagged store: the first P B
 *   project   the tagged store itself           (it is the store)
 *
 * The tagged store is byte +2 of all 256 entries of the 17 songs in a whole
 * project image (4,352 B), which stock never reads or writes. It holds a
 * header (the layout ID, then one generation per scope: sound, kit, global,
 * track, pattern, project), then T B for each of the 129 x 13 pattern tracks,
 * then P B for each of the 129 patterns, then the project's bytes. The
 * stored project (the working copy at 0x405c8f20) carries the build's own
 * store; a project file and the like carry theirs (a Total Recall take sends
 * the stored project itself).
 *
 * The SysEx project commands that copy, swap or write whole stored songs go
 * through st_song_copy, which leaves the target's store bytes, and those for
 * whole stored patterns through st_pattern_copy, which clears the target
 * slot's fields (three sites each).
 *
 * From 0.7 core_store_set writes a field straight into its item's stored
 * copy (write_through), and after a whole save of the live project into
 * another image (SAVE PROJECT AS) core copies its own bytes from it into the
 * stored project (st_file_save), so a power cycle without a save keeps them.
 *
 * Stock saves an edited pattern track, a pattern's settings and its
 * parameter locks into the stored project one part at a time, not through
 * the pattern serializer (from 0.3: st_track_save and the others below), so
 * each of those saves also writes the pattern's track and pattern fields.
 *
 * Data is used only when it was written by this layout or one of its
 * ancestors (core_store_ids) and its scope's generation is this build's:
 * sounds and kits by their own copy of the ID, everything else by the header
 * of the image it is read from. Anything else loads as zeros, and so does a
 * global slot from a SysEx dump, which has no room for an ID. A kit counts
 * as this layout's only while its 12 stored sounds carry a known ID too
 * (0.20, kit_sounds_ok): stock's kit save leaves the kit's ID as it was.
 */

#define S ((unsigned char *)0x405c8f20)         /* the stored project */
#define IMAGE_SIZE 0x1f9f32
#define B(p) (*(volatile unsigned char *)(p))

#define SC_SOUND 1
#define SC_KIT 2
#define SC_GLOBAL 3
#define SC_TRACK 4
#define SC_PATTERN 5
#define SC_PROJECT 6
#define SC_XSOUND 7                     /* (0.28) the extension's scopes: xsound .. xproject */

#define SOUND_HOME 0x6d
#define SOUND_SPARE 0x70
#define SOUND_SPARE2 0x78       /* the route bytes' copies, 0.3 */
#define SOUND_BYTES 7
#define KIT_HOME 0x796
#define KIT_SPARE (0x7c6 + 0x50)
#define TRACK_HOME 785
#define PATTERN_HOME 85696
#define HOME_BYTES 64
#define GLOBALS_AT 0x1f9dee
#define GLOBAL_LIVE ((unsigned char *)0x413192ff) /* live global slot 0; slots are 228 B apart */

#define STORE_BYTES 4352
#define HEADER 10
#define TRACKS (129 * 13)

/* the live project, and where its parts sit in it and in a project image.
 * The live kits come twice: as edited (LIVE_KITS) and as last saved
 * (LIVE_KITS + LIVE_KITS_SAVED); a whole save writes the saved ones into the
 * image's 128 kits and the edited current kit into the image's working kit,
 * the copy of the kit whose index is at WORKING_KIT_INDEX. */
#define LIVE_PROJECT ((unsigned char *)0x407c89cb)
#define LIVE_KITS (LIVE_PROJECT + 0xa8cf18)
#define LIVE_KITS_SAVED 0x4f180
#define LIVE_KIT_SIZE 2531
#define LIVE_KIT_SOUNDS 42                      /* a live kit's 12 sounds, 152 B each */
#define LIVE_SOUND_SIZE 152
#define LIVE_POOL (LIVE_PROJECT + 0xb4b27c)     /* the 128 pool sounds */
#define LIVE_PATTERN0 (LIVE_PROJECT + 24)       /* the working pattern, then the 128 */
#define LIVE_PATTERNS (LIVE_PROJECT + 85784)
#define LIVE_PATTERN_SIZE 85760
#define WORKING_KIT 0x19c9c5
#define WORKING_KIT_INDEX 0x19d3f7
#define KITS_AT 0x19d3fb
#define KIT_STORED 2610
#define STORED_KIT_SOUNDS 46                    /* a stored kit's 12 sounds, 162 B each */
#define SOUND_STORED 162
#define POOL_AT 0x1f4397

/* From the linker, out of the lockfile: the IDs this build reads (its own
 * first, then its ancestors', zero-terminated), the generations (sound, kit,
 * global and track in __store_gen; pattern and project, then T and P, in
 * __store_gen2). */
extern const unsigned core_store_ids[];
extern char __store_gen[], __store_gen2[];

typedef int (*psave_t)(void *dst, void *live, int a, int flags, void *progress);
typedef int (*pload_t)(void *live, void *src, void *progress);
#define PROJECT_SAVE ((psave_t)0x4000d10e)
#define PROJECT_LOAD ((pload_t)0x4000cd2e)

/* the pattern serializer's parts that stock also calls on their own, each
 * (stored part, live part, ...) -> nonzero when done */
typedef int (*part_t)(unsigned char *dst, unsigned char *live, int a, int b, int c);
#define TRACK_SAVE ((part_t)0x40008dc8)         /* stored track (641 B), live track (917 B) */
#define SETTINGS_SAVE ((part_t)0x40008b06)      /* pattern +13089, live pattern +85683 */
#define LOCK_SAVE ((part_t)0x4000940c)          /* pattern +8337, live +11921, a, param, track */
#define LOCKS_SAVE ((part_t)0x40009216)         /* pattern +8337, live +11921, a */
#define REC_TRACKS 4                            /* the stored pattern's first track */
#define REC_TRACK 641
#define REC_LOCKS 8337
#define REC_SETTINGS 13089
#define LIVE_TRACK 917
#define LIVE_LOCKS 11921
#define LIVE_SETTINGS 85683
#define ROUTE_DEFAULTS ((void (*)(unsigned char *))0x4001224e)  /* a velocity route set's */

/* store.s: each routine's displaced first instructions, then a jump back */
extern int st_sound_save_body(void *dst, void *live, int a);
extern int st_sound_load_body(void *live, void *src);
extern int st_pat_save_body(void *dst, void *live, int a);
extern int st_pat_load_body(void *live, void *src);
extern int st_kit_save_body(void *dst, void *live, int a);
extern int st_kit_load_body(void *live, void *src);
extern int st_glob_save_body(void *dst, void *live, int a);
extern int st_glob_load_body(void *live, void *src);
extern int st_pat_init_body(void *pattern, int a);
extern int st_track_init_body(void *track, int a);
extern int st_sound_init_body(void *sound, int a, int b, int c);
extern int st_proj_init_body(void *project, int a, int b, int c);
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
volatile unsigned char core_store_globals[4][5];

/* the image a project file is being saved from or loaded into (the file
 * hooks set it), else the stored project; 0 while a file of another project
 * version loads */
static unsigned char *st_image = S;
extern unsigned core_follow_img;     /* (0.28) extio.c, read by rows.s */

/* (0.14) the live generations, one byte a scope (sound .. project): this
 * build's from .boot, which the Drive Loader may change in ev_boot_drive to
 * the live +Drive layout's, with the layout ID and its ancestors in
 * core_store_ids (its spare entries); the T and P split stays the build's */
unsigned char core_store_gens[6];

/* (0.24) per-project state (analog-rytm-mk2/store.h, core-ar2 0.24).
 * proj_slot: the slot the live project was loaded from or last saved to,
 * -1 for none (core_project_slot); slot_next: the slot a load in progress
 * reads, which proj_finish takes. Stock writes its own active slot
 * (0x405c8e4d, through 0x400aed2c) only after a load has finished, so
 * ev_project can't read it there.
 * loaded_id: the layout ID the last loaded image carried (core_project_layout_id).
 * guard: the live project's saved mod data is another layout's and is kept
 * as saved (core_store_guard); guard_auto: a project load whose layout this
 * build can't read turns the guard on (core_store_guard_auto, the Drive
 * Loader's per-project mode).
 * Per-project layouts' Ghidra facts (OS 1.74):
 * Every route by which a sound or kit reaches the live project from
 * another project goes through the loads 0x400081f6 and 0x4000863e (OS
 * 1.74). The +Drive sound library's read is the store's method +0x34
 * (0x40094ab0: item n of 4,096 through 0x4009396c, then 0x4000dda4), the
 * only reader of a sound's bytes among the store's eight raw readers, and
 * the sound browser draws and loads through it; the SYSEX RECEIVE menu
 * (`SysexReceiveMenuView`, 0x400f2480: types R/X/S/Y) loads kits and
 * sounds through 0x4000db0c and 0x4000dda4, or writes a sound to the
 * library raw with its ID (0x400f22bc, 0x400f2398); the dump handler's
 * copies between stored projects (0x4018…) load, or copy raw with the ID.
 * 0x40008384 (130 sounds) has no reference. The clipboards (`Clipboard`'s
 * `SoundCopy`, `KitCopy`, `PatternCopy`, ...) are heap objects: they hold
 * live data in the live layout, which changes only at a restart, so a
 * paste needs no conversion. */
static volatile int proj_slot = -1, slot_next = -1;
#define ACTIVE_BYTE (*(volatile signed char *)0x405c8e4d)   /* stock's active slot, battery-backed; -1 none */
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
#define SPLIT_T ((unsigned)__store_gen2 >> 8 & 255)
#define SPLIT_P ((unsigned)__store_gen2 & 255)
#define PATTERNS_AT (HEADER + TRACKS * SPLIT_T)
#define PROJECT_AT (PATTERNS_AT + 129 * SPLIT_P)

static volatile unsigned char *store_byte(unsigned char *img, unsigned k)
{
    return img + 0x1eecfb + 1304 * (k >> 8) + 0x116 + 4 * (k & 255);
}

/* sound byte k (0..6) of the live sound's fields, from +0x6d: its 3 spare
 * bytes, then the 4 velocity routes' amount low bytes (+0x71 + 3i) */
static unsigned sound_at(unsigned k)
{
    return k < 3 ? k : 3 * k - 5;
}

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

/* the image's layout ID: the store's bytes 0..3, which are 4 apart */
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

/* (0.24) a save into the live project's saved copy while the guard is on:
 * the stored project, or the image a whole save of the live project writes
 * (st_file_save). Other targets (the +Drive sound library, SysEx dumps, the
 * SysEx commands' other stored projects) get the live bits and ID as ever. */
static int guarded_at(const unsigned char *p)
{
    return guard && (in_image(S, p) || (st_image != S && in_image(st_image, p)));
}

static int is_image(const unsigned char *b)
{
    return (unsigned)b >= 0x40000000u && (unsigned)b + IMAGE_SIZE <= 0x48000000u &&
           rd32(b) == 0xbeefbace && rd32(b + 4) == 9 && rd32(b + 0x1f9f2e) == 0xbacef00c;
}

/* the whole project image a pattern record sits in: the current image, or
 * any other buffer that holds one (Total Recall's recall uses its own) */
static unsigned char *pattern_image(unsigned char *p)
{
    unsigned n;
    if (in_image(st_image, p))
        return st_image;
    if (is_image(p - 0x18))
        return p - 0x18;
    for (n = 0; n < 128; n++)
        if (is_image(p - 0x3345 - 13101 * n))
            return p - 0x3345 - 13101 * n;
    return 0;
}

/* the pattern's index in the store (0 = the working pattern, 1..128), or -1 */
static int pattern_index(unsigned char *img, unsigned char *p)
{
    unsigned o;
    if (!in_image(img, p))
        return -1;
    o = p - img;
    if (o == 0x18)
        return 0;
    if (o >= 0x3345 && (o - 0x3345) % 13101 == 0 && (o - 0x3345) / 13101 < 128)
        return 1 + (o - 0x3345) / 13101;
    return -1;
}

/* the image a stored global slot sits in, or 0 (a SysEx dump) */
static unsigned char *global_image(unsigned char *p)
{
    unsigned g;
    if (in_image(st_image, p))
        return st_image;
    if (in_image(S, p))
        return S;
    for (g = 0; g < 4; g++)
        if (is_image(p - GLOBALS_AT - 80 * g))
            return p - GLOBALS_AT - 80 * g;
    return 0;
}

static int global_slot(const unsigned char *live)
{
    unsigned o = live - GLOBAL_LIVE;
    return live >= GLOBAL_LIVE && o % 228 == 0 && o / 228 < 4 ? (int)(o / 228) : -1;
}

static void convert(unsigned scope, unsigned gen, unsigned char *src, int n, int t, void *item, int index);

/* ---- the pattern serializers: pattern-track, pattern and project data ---- */

/* a live pattern's track and pattern fields into pattern n of an image's store */
static void pattern_out(unsigned char *img, int n, const unsigned char *live, int tracks, int pattern)
{
    unsigned t, j, T = SPLIT_T, P = SPLIT_P;
    if (tracks)
        for (t = 0; t < 13; t++)
            for (j = 0; j < T; j++)
                B(store_byte(img, HEADER + (13 * n + t) * T + j)) = live[LIVE_TRACK * t + TRACK_HOME + j];
    if (pattern)
        for (j = 0; j < P; j++)
            B(store_byte(img, PATTERNS_AT + P * n + j)) = live[PATTERN_HOME + j];
}

int st_pat_save(unsigned char *dst, unsigned char *live, int a)
{
    unsigned char *img = pattern_image(dst);
    int r = st_pat_save_body(dst, live, a), n = pattern_index(img, dst);
    if (n < 0 || !live)
        return r;
    if (!guarded_at(dst))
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
    for (t = 0; t < 13; t++)
        for (j = 0; j < HOME_BYTES; j++)
            live[917 * t + TRACK_HOME + j] =
                tok && j < T ? B(store_byte(img, HEADER + (13 * n + t) * T + j)) : 0;
    for (j = 0; j < HOME_BYTES; j++)
        live[PATTERN_HOME + j] = pok && j < P ? B(store_byte(img, PATTERNS_AT + P * n + j)) : 0;
    if (n >= 0 && known_id(store_id(img))) {    /* (0.28) fields moved since it was saved */
        if (!tok)
            for (t = 0; t < 13; t++)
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
 * After a front-panel edit and on a pattern change, stock saves each edited
 * track (st_track_save), a pattern's settings (st_settings_save) and its
 * parameter locks (st_lock_save, st_locks_save) into the stored project, each
 * by itself. Each of those saves also writes the whole pattern's track and
 * pattern fields: their live homes are what a mod last set, and they have no
 * edit marks of their own. Only into an image whose header is this layout's
 * (the stored project's always is, from the first project load at boot). No
 * stock routine loads one of these parts by itself: a pattern comes back
 * whole, through st_pat_load. */

static void part_out(unsigned char *rec, unsigned char *live)
{
    unsigned char *img = pattern_image(rec);
    int n = pattern_index(img, rec);
    if (n < 0 || !live)
        return;
    pattern_out(img, n, live, store_ok(img, SC_TRACK), store_ok(img, SC_PATTERN));
}

/* 0x400bf818's call: (stored track, live track, a, b, c); the track is found
 * from where its record sits */
int st_track_save(unsigned char *dst, unsigned char *live, int a, int b, int c)
{
    int r = TRACK_SAVE(dst, live, a, b, c), t;
    unsigned char *rec;
    if (!dst || !live)
        return r;
    for (t = 0; t < 13; t++) {
        rec = dst - REC_TRACKS - REC_TRACK * t;
        if (pattern_index(pattern_image(rec), rec) >= 0) {
            part_out(rec, live - LIVE_TRACK * t);
            break;
        }
    }
    return r;
}

/* 0x400aacc4's call: (stored pattern +13089, live pattern +85683) */
int st_settings_save(unsigned char *dst, unsigned char *live, int a)
{
    int r = SETTINGS_SAVE(dst, live, a, 0, 0);
    if (dst && live)
        part_out(dst - REC_SETTINGS, live - LIVE_SETTINGS);
    return r;
}

/* 0x400ac2ce's call: one parameter's locks on one track */
int st_lock_save(unsigned char *dst, unsigned char *live, int a, int param, int track)
{
    int r = LOCK_SAVE(dst, live, a, param, track);
    if (dst && live)
        part_out(dst - REC_LOCKS, live - LIVE_LOCKS);
    return r;
}

/* 0x400ac2ec's call: all of a pattern's locks */
int st_locks_save(unsigned char *dst, unsigned char *live, int a)
{
    int r = LOCKS_SAVE(dst, live, a, 0, 0);
    if (dst && live)
        part_out(dst - REC_LOCKS, live - LIVE_LOCKS);
    return r;
}

/* ---- sounds and kits: their own bytes, with their own copy of the ID ---- */

/* The LFO's destination (0.8): stock saves it (live sound +28, a slot) as
 * the stored sound's +100, an index into a table of stock's 42 parameters,
 * and loads it back through the inverse table, which has no entry for a
 * lock code: a mod parameter's would come back as a stock one. So core
 * keeps the code, less 41, in its own sound field core_lfo_dst (the linker
 * places it in a build with an "lfo" field, the Drive Loader at boot for a
 * +Drive one (0.14); 0, none, otherwise), and the
 * stored byte gets DST_NONE, stock's own None (META:None, slot 0): stock,
 * or a build that does not know the code, loads an LFO with no destination,
 * and keeps it so through its own saves. Neither table has a bound, so a
 * slot above 41 saved by stock comes back as one of its parameters; and on
 * load, a slot of 42..127 that core_lfo_dst did not give (a sound from
 * stock or from another layout) would read as a code, so it loads as None. */
extern char core_lfo_dst[];

/* (0.14) the two LFO destinations' fields, live: [0] the sound's (the
 * build's core_lfo_dst), [1] the kit's (core_fx_lfo_dst); this build's from
 * .boot, 0 where it places none. The Drive Loader may set one in
 * ev_boot_drive to a field it placed itself, for a +Drive "lfo" field of
 * that scope, so a build places neither unless a mod has such a field. */
unsigned core_lfo_dsts[2];
#define LFO_DST core_lfo_dsts[0]
#define FX_LFO_DST core_lfo_dsts[1]
#define LIVE_DST 28
#define STORED_DST 100
#define DST_NONE 41
struct core_lock_param;
const struct core_lock_param *core_lock_lfo(unsigned code);
void core_routes_load(unsigned char *live, int ok);      /* routes.c, 0.9 */
unsigned core_store_get(unsigned field, void *item, int index);
void core_store_set(unsigned field, void *item, int index, unsigned value);
/* (0.28) extio.c: the extension's fields and its project lifecycle */
unsigned core_ext_get(unsigned field, void *item, int index);
void core_ext_set(unsigned field, void *item, int index, unsigned value);
unsigned core_ext_get_at(unsigned field, void *item, int index, unsigned elem);
int core_ext_blob(unsigned field, void *item, int index, unsigned char *buf, unsigned at, unsigned n, int write);
void core_ext_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value);
void core_ext_boot_init(void);
void core_ext_new(int boot_wait);
int core_ext_relayout(void);
int core_ext_cold_relayout(void);
void core_ext_finish(int boot, int slot);
void core_ext_unguard(int boot, int slot);
void core_sample_sync(void);             /* (0.30) slots.c */
void core_sample_boot_init(void);       /* (0.30) slots.c */
void core_sample_new(void);
void core_ext_load_begin(void);
int core_ext_loading(void);
void core_ext_save(int slot);
int core_ext_clip_item(const unsigned char *src);
extern char core_xh_sound[], core_xh_kit[];

/* (0.28) is src, a sound or kit being loaded, from the live project (its
 * stored copy, the image being loaded, the clipboard)? Its handle names one
 * of this project's records; one from anywhere else (the +Drive library, a
 * SysEx dump) names another project's, so it loads with none. */
static int own_item(const unsigned char *src)
{
    return in_image(S, src) || in_image(st_image, src) || core_ext_clip_item(src);
}

static void sound_bytes(unsigned char *to, const unsigned char *from);
static void kit_bytes(unsigned char *to, const unsigned char *from);

int st_sound_save(unsigned char *dst, unsigned char *live, int a)
{
    unsigned f = LFO_DST, c = live ? live[LIVE_DST] : 0;
    int mine = f && c >= 42 && c <= 127 && core_lock_lfo(c), r, kept = dst && guarded_at(dst);
    unsigned char was[SOUND_STORED];
    if (f && live)
        core_store_set(f, live, 0, mine ? c - 41 : 0);
    if (kept)                           /* (0.24) the guard: the saved copy's mod bytes stay */
        sound_bytes(was, dst);
    r = st_sound_save_body(dst, live, a);
    if (kept) {
        if (mine)
            dst[STORED_DST] = DST_NONE;
        sound_bytes(dst, was);
    } else if (dst && live) {
        int j;
        if (mine)
            dst[STORED_DST] = DST_NONE;
        for (j = 0; j < 3; j++)
            dst[SOUND_SPARE + j] = live[SOUND_HOME + j];
        for (j = 3; j < SOUND_BYTES; j++)
            dst[SOUND_SPARE2 + j - 3] = live[SOUND_HOME + sound_at(j)];
        wr32(dst + SOUND_SPARE + 3, core_store_ids[0]);
        dst[SOUND_SPARE + 7] = gen(SC_SOUND);
    }
    return r;
}

/* ---- ev_store_adopt (0.20): a sound's or kit's data from before core ----
 * A sound or kit whose stored layout ID and generation this build does not
 * read loads with its fields at zero (their inits). Just after that, and
 * before anything reads them, core calls each ev_store_adopt handler
 * f(scope, live, src, id): scope SC_SOUND or SC_KIT, live the live sound or
 * kit just loaded, src the stored sound (162 B) or stored kit (2610 B) it was
 * loaded from, and id the layout ID src carries (0: none, so saved by stock,
 * by a build with no sound or kit fields, or by a build from before core
 * kept mod storage; also a kit that carries this layout's ID but whose
 * sounds carry none, since such a build saved it after this layout did, so
 * its spare bytes hold this layout's last bytes or that build's own; else a
 * layout this build has no ancestor for, or one
 * whose generation for this scope was bumped, or a project file of an
 * older project version). A handler that recognises
 * its own pre-core bytes in src sets its fields in live with
 * core_store_set. Every handler is called; return values are ignored.
 *
 * It runs on every path a sound or kit loads (a project load, the boot's
 * load, a library or pool sound, a SysEx dump, a copy), from the task doing
 * the load, with nothing written to src. core_store_set does not write the
 * adopting item through to its stored copy here: the fields reach storage
 * with the item's next stock save or the next core_store_set on it, which
 * also writes this build's ID, so the item is adopted once. Until then each
 * load adopts it again from the same bytes. A handler should only read src,
 * and leave alone what it doesn't recognise.
 *
 * (0.38) Patterns come too, scope SC_PATTERN, but only from a whole
 * project's load, once it has finished (patterns_adopt, below). */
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

/* ---- (0.28) fields the linker moved: core_ext_moves ----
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

/* byte k of an old scope's bytes in src: a stored sound, kit or global
 * slot, or an image's store (pattern n's track t, pattern n, the project)
 * under the split (at bits 8..15 and 0..7) that generation had */
static const unsigned char *staged_src;  /* (below) a staged item's old bytes, when set */
static unsigned staged_len;

static unsigned old_byte(unsigned scope, unsigned char *src, int n, int t, unsigned at, unsigned k)
{
    unsigned T = at >> 8 & 255, P = at & 255, o;
    if (staged_src)
        return k < staged_len ? staged_src[k] : 0;
    switch (scope) {
    case SC_SOUND:
        return k < SOUND_BYTES ? src[k < 3 ? SOUND_SPARE + k : SOUND_SPARE2 + k - 3] : 0;
    case SC_KIT:
        return k < 8 ? src[KIT_SPARE + k] : 0;
    case SC_GLOBAL:
        return k < 5 ? src[0x4b + k] : 0;
    case SC_TRACK:
        return k < T ? B(store_byte(src, HEADER + (13 * n + t) * T + k)) : 0;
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

/* ---- (0.28) a project load's conversions into the extension ----
 * While a project loads, the extension still holds the previous project's
 * records (extio.c), so a move into the extension can't be written yet.
 * Each item that needs one is staged instead: the item, its scope and
 * generation, and the old bytes the moves read (only up to the last bit
 * any of them reads). core_ext_finish replays the stage into the loaded
 * project's records, before the writes ev_store_adopt's handlers made
 * then (extio.c's log), so a handler's value wins. One entry an item, so
 * a whole project fits whatever the fields: 13 tracks and a pattern for
 * each of 129, 12 sounds for each of 129 kits twice (the twin kits load
 * apart), the pool's 128 and 258 kits, 4 global slots. A stage that is
 * full counts the item in core_ext_dropped. Moves into inline storage are
 * written at once, as before. */
static unsigned short irq_mask(void);
static void irq_restore(unsigned short sr);
static void write_through(unsigned scope, unsigned char *item, int index);
#define STAGE_N 5632
#define STAGE_BYTES 32768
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

/* extio.c's core_ext_finish (under its lock, loading over): the stage into
 * the loaded project's records, or (keep 0) nowhere */
void core_store_stage_replay(int keep)
{
    unsigned i;
    unsigned short sr;
    for (i = 0; keep && i < stage_n; i++) {
        staged_src = stage_b + stage_e[i].off;
        staged_len = stage_e[i].len;
        moved_from(stage_e[i].scope, stage_e[i].gen, 0, 0, 0, 0, 0, stage_e[i].item, stage_e[i].index, MV_EXT);
        /* the stored project's copy takes the item as converted (its
         * handle, this layout's ID and generation), as an edit's would:
         * else a power cycle before a save reloads the old copy, which
         * converts again into new records while the first ones are still
         * held, and a full project runs out of them */
        sr = irq_mask();
        write_through(stage_e[i].scope, stage_e[i].item, stage_e[i].index);
        irq_restore(sr);
    }
    staged_src = 0;
    stage_reset();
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
                v = v << 1 | ((k >> 3) < stage_e[i].len ? stage_b[stage_e[i].off + (k >> 3)] : 0) >> (7 - (k & 7)) & 1;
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

int st_sound_load(unsigned char *live, unsigned char *src)
{
    int r = st_sound_load_body(live, src), j;
    if (live && src) {
        int ok = st_image && known_id(rd32(src + SOUND_SPARE + 3)) &&
                 src[SOUND_SPARE + 7] == gen(SC_SOUND);
        /* after the body: its route load wrote each amount's low byte 0 */
        for (j = 0; j < SOUND_BYTES; j++)
            live[SOUND_HOME + sound_at(j)] =
                ok ? src[j < 3 ? SOUND_SPARE + j : SOUND_SPARE2 + j - 3] : 0;
        if (!ok && known_id(rd32(src + SOUND_SPARE + 3)))   /* (0.28) */
            convert(SC_SOUND, src[SOUND_SPARE + 7], src, 0, 0, live, 0);
        if (!ok)
            adopt(SC_SOUND, live, src, rd32(src + SOUND_SPARE + 3));
        else if (!own_item(src))
            core_store_set((unsigned)core_xh_sound, live, 0, 0);
        core_routes_load(live, ok);
        if (LFO_DST) {
            if (live[LIVE_DST] >= 42 && live[LIVE_DST] <= 127)
                live[LIVE_DST] = 0;
            if ((j = core_store_get(LFO_DST, live, 0)) && core_lock_lfo(j + 41))
                live[LIVE_DST] = j + 41;
        }
    }
    return r;
}

/* 0x400bd412: stock's write of a sound edit into the stored sound (the
 * sound parameters' object, the stored sound, the edit). It saves the DST
 * byte through 0x40007602 too, which passes a drum track's code (for its
 * scene and performance entries), so a code would reach the stored sound,
 * where stock's load reads it through its unbounded table (0.8 left it
 * there). The object's words are the edit's own copy, not the live sound,
 * so after it core reads the code from the stored byte (stock's numbers are
 * 0..41), puts DST_NONE there, and keeps the code in core_lfo_dst of the
 * live sound the stored one is kept from (0.9). */
extern int st_sound_through_body(void *obj, unsigned char *dst, void *edit);

/* the live sound a stored sound is kept from (write_through's inverse), or 0 */
static unsigned char *live_of_stored(const unsigned char *dst)
{
    unsigned o, k, n, t;
    o = dst - (S + POOL_AT);
    if (dst >= S + POOL_AT && o % SOUND_STORED == 0 && o / SOUND_STORED < 128)
        return LIVE_POOL + LIVE_SOUND_SIZE * (o / SOUND_STORED);
    o = dst - (S + WORKING_KIT + STORED_KIT_SOUNDS);
    k = rd32(S + WORKING_KIT_INDEX);
    if (dst >= S + WORKING_KIT + STORED_KIT_SOUNDS && o % SOUND_STORED == 0 &&
        (t = o / SOUND_STORED) < 12)
        return k < 128 ? LIVE_KITS + LIVE_KIT_SIZE * k + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t : 0;
    if (dst < S + KITS_AT + STORED_KIT_SOUNDS)
        return 0;
    o = dst - (S + KITS_AT + STORED_KIT_SOUNDS);
    n = o / KIT_STORED;
    o %= KIT_STORED;
    if (n >= 128 || o % SOUND_STORED || (t = o / SOUND_STORED) >= 12)
        return 0;
    return LIVE_KITS + LIVE_KITS_SAVED + LIVE_KIT_SIZE * n + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t;
}

int st_sound_through(void *obj, unsigned char *dst, void *edit)
{
    int r = st_sound_through_body(obj, dst, edit);
    unsigned f = LFO_DST, c, v;
    unsigned char *live;
    if (!f || !dst)
        return r;
    c = dst[STORED_DST];
    if (c < 42 || c > 127) {
        /* a stock destination: the live sound's code goes */
        if ((live = live_of_stored(dst)) != 0 && core_store_get(f, live, 0) &&
            !(live[LIVE_DST] >= 42 && live[LIVE_DST] <= 127))
            core_store_set(f, live, 0, 0);
        return r;
    }
    dst[STORED_DST] = DST_NONE;
    v = core_lock_lfo(c) ? c - 41 : 0;
    if ((live = live_of_stored(dst)) != 0 && core_store_get(f, live, 0) != v)
        core_store_set(f, live, 0, v);
    return r;
}

/* a parameter object's words (vtable +40; stock returns them in %d0, where
 * gcc would read a pointer from %a0) */
static unsigned char *words_of(void *obj)
{
    return (unsigned char *)((unsigned (*)(void *))(*(void ***)obj)[10])(obj);
}

/* The FX LFO's destination (0.9): the FX LFO's DST is the high byte of the
 * live kit's FX code-4 word (+0x752), a FX slot, and stock saves and loads
 * it through two 38-entry tables with no bound (0x401c5b4c, 0x401c5be4), so a
 * code would read past them. As for a sound's LFO, core keeps a kit
 * parameter's code, less 41, in its kit field core_fx_lfo_dst (placed in a
 * build with a kit-scope "lfo" field, or at boot for a +Drive one), and
 * stock saves stock's None (slot 0) in its place: the live byte is None
 * while stock's save runs, and the code again after. On load, a slot of 42..127 (none stock's) becomes None, and
 * core_fx_lfo_dst gives the code back. Stock writes a FX edit straight into
 * the stored kit's FX words (0x400a545c, a jsr of the FX words' save
 * 0x40007f58 with the live FX block), not through the kit's save, so core
 * takes that call too (core_fx_words_save). */
extern char core_fx_lfo_dst[];
#define LIVE_FX_DST 0x752
#define LIVE_FX 0x74a
#define FX_DST_NONE 0
#define FX_WORDS_SAVE ((int (*)(unsigned char *, unsigned char *, int))0x40007f58)
const struct core_lock_param *core_lock_fx_lfo(unsigned code);

/* before a save of the live kit's FX words: the FX LFO's code into
 * core_fx_lfo_dst and None into the byte; the code, or 0 when there is
 * nothing to put back */
static unsigned fx_dst_out(unsigned char *live)
{
    unsigned f = FX_LFO_DST, c = live ? live[LIVE_FX_DST] : 0;
    int mine = f && c >= 42 && c <= 127 && core_lock_fx_lfo(c);
    if (f && live)
        core_store_set(f, live, 0, mine ? c - 41 : 0);
    if (!mine)
        return 0;
    live[LIVE_FX_DST] = FX_DST_NONE;
    return c;
}

static void fx_dst_back(unsigned char *live, unsigned c)
{
    if (c)
        live[LIVE_FX_DST] = c;
}

static int live_kit(const unsigned char *k)
{
    unsigned o = k - LIVE_KITS;
    return k >= LIVE_KITS && o % LIVE_KIT_SIZE == 0 && o / LIVE_KIT_SIZE < 128;
}

/* 0x400a545c: a FX edit's write into the stored kit (stored FX words, live
 * FX block, a) */
int core_fx_words_save(unsigned char *dst, unsigned char *fx, int a)
{
    unsigned char *live = fx && live_kit(fx - LIVE_FX) ? fx - LIVE_FX : 0;
    unsigned c = fx_dst_out(live);
    int r = FX_WORDS_SAVE(dst, fx, a);
    fx_dst_back(live, c);
    return r;
}

/* 0x400a5692: stock's write of a FX edit into the stored kit (the FX
 * parameters' object, the stored kit's FX words, the edit), the FX track's
 * counterpart of a sound's: it saves the DST byte through 0x40007602, which
 * passes a code (core_code_id, for the FX track's scene and performance
 * entries), so after it a code in the live byte becomes the stored None
 * (stock's number 37, slot 0's) and goes into core_fx_lfo_dst, which
 * core_store_set writes through; a stock slot clears core_fx_lfo_dst */
#define STORED_FX_DST 0x44
#define STORED_FX_NONE 37
extern int st_fx_through_body(void *obj, unsigned char *dst, void *edit);

int st_fx_through(void *obj, unsigned char *dst, void *edit)
{
    int r = st_fx_through_body(obj, dst, edit);
    unsigned f = FX_LFO_DST, c, v;
    unsigned char *fx, *live;
    if (!f || !obj || !dst)
        return r;
    fx = words_of(obj);
    live = fx && live_kit(fx - LIVE_FX) ? fx - LIVE_FX : 0;
    if (!live)
        return r;
    c = live[LIVE_FX_DST];
    v = c >= 42 && c <= 127 && core_lock_fx_lfo(c) ? c - 41 : 0;
    if (v)
        dst[STORED_FX_DST] = STORED_FX_NONE;
    if (core_store_get(f, live, 0) != v)
        core_store_set(f, live, 0, v);
    return r;
}

int st_kit_save(unsigned char *dst, unsigned char *live, int a)
{
    unsigned c = fx_dst_out(live);
    int kept = dst && guarded_at(dst), r, j;
    unsigned char was[13];
    if (kept)                           /* (0.24) the guard; its sounds are kept by st_sound_save */
        for (j = 0; j < 13; j++)
            was[j] = dst[KIT_SPARE + j];
    r = st_kit_save_body(dst, live, a);
    fx_dst_back(live, c);
    if (kept)
        for (j = 0; j < 13; j++)
            dst[KIT_SPARE + j] = was[j];
    else if (dst && live) {
        for (j = 0; j < 8; j++)
            dst[KIT_SPARE + j] = live[KIT_HOME + j];
        wr32(dst + KIT_SPARE + 8, core_store_ids[0]);
        dst[KIT_SPARE + 12] = gen(SC_KIT);
    }
    return r;
}

void core_kit_forget(unsigned char *kit);

/* (0.20) Stock's sound save clears the stored sound's spare bytes, its ID
 * with them, but stock's kit save writes the stored kit around its spare
 * bytes and leaves them, ID and generation included, as they were. So a kit
 * this layout saved, then saved again by stock or by a build that keeps no
 * core storage, still carries this layout's ID, over bytes that are stale
 * or that the other build wrote itself (an older build's own kit bytes sit
 * exactly there). Every save of a kit by this layout writes its 12 sounds
 * too, each with the ID (st_sound_save, to_stored, write_through), and any
 * other build's kit save writes them without one: a kit whose sounds don't
 * all carry a known ID was last saved by another build. */
static int kit_sounds_ok(const unsigned char *src)
{
    int t;
    for (t = 0; t < 12; t++)
        if (!known_id(rd32(src + STORED_KIT_SOUNDS + SOUND_STORED * t + SOUND_SPARE + 3)))
            return 0;
    return 1;
}

/* (0.38) patadopt.c: the ID each kit last loaded with, its patterns' */
void core_patadopt_kit_loaded(const unsigned char *live, unsigned id);
unsigned core_patadopt_id(const unsigned char *pattern, unsigned dflt);
int st_kit_load(unsigned char *live, unsigned char *src)
{
    int r = st_kit_load_body(live, src), j;
    if (live && src) {
        unsigned id = rd32(src + KIT_SPARE + 8);
        int ok;
        if (known_id(id) && !kit_sounds_ok(src))
            id = 0;                             /* re-saved by a build with no kit fields */
        core_patadopt_kit_loaded(live, id);     /* (0.38) its patterns' ID */
        ok = st_image && known_id(id) && src[KIT_SPARE + 12] == gen(SC_KIT);
        for (j = 0; j < 8; j++)
            live[KIT_HOME + j] = ok ? src[KIT_SPARE + j] : 0;
        if (!ok && known_id(id))                /* (0.28) */
            convert(SC_KIT, src[KIT_SPARE + 12], src, 0, 0, live, 0);
        if (!ok)
            adopt(SC_KIT, live, src, id);
        else if (!own_item(src))
            core_store_set((unsigned)core_xh_kit, live, 0, 0);
        if (FX_LFO_DST) {
            if (live[LIVE_FX_DST] >= 42 && live[LIVE_FX_DST] <= 127)
                live[LIVE_FX_DST] = FX_DST_NONE;
            if ((j = core_store_get(FX_LFO_DST, live, 0)) && core_lock_fx_lfo(j + 41))
                live[LIVE_FX_DST] = j + 41;
        }
        /* its scenes' and performances' mod entries are its layout's codes
         * (scenes.c, 0.8) */
        if (!ok)
            core_kit_forget(live);
    }
    return r;
}

/* ---- the global slots ---- */

int st_glob_save(unsigned char *dst, unsigned char *live, int a)
{
    int kept = dst && guarded_at(dst), r, g = global_slot(live), j;
    unsigned char was[5];
    if (kept)                           /* (0.24) the guard */
        for (j = 0; j < 5; j++)
            was[j] = dst[0x4b + j];
    r = st_glob_save_body(dst, live, a);
    if (dst)
        for (j = 0; j < 5; j++)
            dst[0x4b + j] = kept ? was[j] : g >= 0 ? core_store_globals[g][j] : 0;
    return r;
}

int st_glob_load(unsigned char *live, unsigned char *src)
{
    int r = st_glob_load_body(live, src), g = global_slot(live), j;
    if (src && g >= 0) {
        unsigned char *img = global_image(src);
        /* a SysEx dump (no image) carries no layout ID: its mod data is dropped */
        int ok = st_image && img && store_ok(img, SC_GLOBAL);
        for (j = 0; j < 5; j++)
            core_store_globals[g][j] = ok ? src[0x4b + j] : 0;
        if (!ok && st_image && img && known_id(store_id(img)))   /* (0.28) */
            convert(SC_GLOBAL, B(store_byte(img, 3 + SC_GLOBAL)), src, 0, 0, live, g);
    }
    return r;
}

/* ---- inits: stock leaves the spare bytes as they were ---- */

void core_rows_clear(unsigned obj);

int st_pat_init(unsigned char *pattern, int a)
{
    int r = st_pat_init_body(pattern, a), j;   /* its track inits go through st_track_init */
    if (pattern) {
        for (j = 0; j < HOME_BYTES; j++)
            pattern[PATTERN_HOME + j] = 0;
        core_rows_clear((unsigned)pattern);    /* its mod p-locks (rows.c, 0.8) */
    }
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

extern volatile unsigned char core_range_plain;     /* looks.c */

/* stock's body (0x400122b6) reads each parameter's default through range(id)
 * (0x40012320), which core answers with a knob face's default for the
 * current track's sound: while it runs, the records' own (a CREATE NEW from
 * a track on a faced machine left that machine's defaults in the new
 * sounds, found 2026-12-14) */
int st_sound_init(unsigned char *sound, int a, int b, int c)
{
    int r, j;
    core_range_plain++;
    r = st_sound_init_body(sound, a, b, c);
    core_range_plain--;
    if (sound)
        for (j = 0; j < SOUND_BYTES; j++)
            sound[SOUND_HOME + sound_at(j)] = 0;
    return r;
}

static unsigned short irq_mask(void);
static void irq_restore(unsigned short sr);

/* 0x400c542c's call, the VELOCITY MOD menu's reset of a sound's velocity
 * routes (routes: the live sound +0x70): the routes go to stock's defaults,
 * the fields in their low bytes stay. Interrupts are masked from the low
 * bytes' read to their write back, as core_store_set writes them, so a field
 * the audio interrupt sets meanwhile is not lost; the defaults are a leaf of
 * 14 instructions. */
void st_vel_defaults(unsigned char *routes)
{
    unsigned char keep[4];
    unsigned short sr;
    int i;
    if (!routes) {
        ROUTE_DEFAULTS(routes);
        return;
    }
    sr = irq_mask();
    for (i = 0; i < 4; i++)
        keep[i] = routes[3 * i + 1];
    ROUTE_DEFAULTS(routes);
    for (i = 0; i < 4; i++)
        routes[3 * i + 1] = keep[i];
    irq_restore(sr);
}

void core_rows_now_reset(void);

/* (0.14) the boot's project load, until ev_boot_drive (below) */
#define BOOT_IDS 17                     /* the layout ID, 15 ancestors, the 0 */
static int boot_wait, boot_loaded, boot_done;
static unsigned boot_ids[BOOT_IDS];
static unsigned char boot_gens[6];

/* CREATE NEW and the project reset: a fresh store, no global data, and no
 * playing trig's mod locks (rows.c) */
int st_proj_init(void *project, int a, int b, int c)
{
    int r = st_proj_init_body(project, a, b, c), g, j;
    boot_loaded = 0;                    /* (0.14) nothing of a boot load is left to finish */
    proj_slot = slot_next = -1;         /* (0.24) a new project has no slot until its save */
    loaded_id = 0;
    guard = 0;
    core_rows_now_reset();
    store_clear(S, 0, STORE_BYTES);
    store_header(S);
    for (g = 0; g < 4; g++)
        for (j = 0; j < 5; j++)
            core_store_globals[g][j] = 0;
    core_ext_new(boot_wait);            /* (0.28) a new ID, its records at defaults */
    core_sample_new();                  /* (0.30) its slots' identities: taken now, else at the first check */
    if (!boot_wait)
        core_sample_sync();
    project_event(0, 0);
    return r;
}

/* After any project load: the stored project's store drops what this layout
 * can't read, then takes this build's header, and the mods hear of it, with
 * the scopes the loaded image (a file's buffer, else the stored project) had
 * nothing for. A file of an older project version (st_image 0) brings no
 * project data.
 *
 * (0.14) The boot's own load of the working project runs before the +Drive
 * mods are linked (main() at 0x40100966, the hook at 0x401009e0), so it
 * leaves the stored project as it is and tells no mod: core finishes it at
 * the hook, after ev_boot_drive (core_boot_drive below). */
void core_rows_forget(void);

static void guard_take(const unsigned char *img);
static void stored_clear(void);

/* ---- (0.38) patterns through ev_store_adopt (patadopt.c) ----
 * After a load of an image whose layout ID this build does not read, each
 * of its 129 patterns (the working pattern, then 1..128) goes to the
 * handlers with scope SC_PATTERN: live the live pattern, src its stored
 * pattern (13,101 B) in the loaded image, id the image's layout ID. The
 * project load reads the patterns before the kits (0x4000cd2e), so this
 * waits for the whole load. A pattern whose stock locks a handler moved
 * (core_pattern_locks_map) has its rows rebuilt into the stored project
 * at once (0x40009216, through rows.c's core_rebuild), unless the guard
 * keeps the stored project as saved: the stored project's header is this
 * build's from here on, so no later load of the pattern from it comes
 * back here. A single pattern's SysEx dump is not handed over: with no
 * mod rows it carries no layout ID, so this layout's own dump could not
 * be told from a stock one. */
#define STORED_PATTERN0 0x18
#define STORED_PATTERN_SIZE 13101
#define LOCKS_REBUILD ((int (*)(unsigned char *, unsigned char *, int))0x40009216)
unsigned char *core_patadopt_live(int n);
void core_patadopt_begin(unsigned char *live);
int core_patadopt_end(void);

static void patterns_adopt(unsigned char *from, unsigned id)
{                                       /* each with its kit's ID (patadopt.c) */
    unsigned char *live;
    int n;
    if (!*ev_store_adopt)
        return;
    for (n = 0; n < 129; n++) {
        live = core_patadopt_live(n);
        core_patadopt_begin(live);
        adopt(SC_PATTERN, live, from + STORED_PATTERN0 + STORED_PATTERN_SIZE * n, core_patadopt_id(live, id));
        if (core_patadopt_end() && !guard)
            LOCKS_REBUILD(S + STORED_PATTERN0 + STORED_PATTERN_SIZE * n + REC_LOCKS, live + LIVE_LOCKS, 0);
    }
}
static int ext_boot;                    /* (0.28) core_boot_drive is finishing the boot's load */

static struct moved pmv[MOVES_MAX];

static void proj_finish(unsigned char *from)
{
    int s, nmv;
    unsigned dropped = 0;
    /* (0.24) the load's slot and the layout its image carried; a layout
     * this build can't read turns the guard on in per-project mode, and
     * the stored project then takes the image's mod data as it is */
    proj_slot = slot_next;
    slot_next = -1;
    loaded_id = from && st_image ? store_id(from) : 0;
    guard = guard_auto && loaded_id && !known_id(loaded_id);
    /* its mod p-locks' codes are its layout's (rows.c, 0.8); no trig of it
     * has played yet */
    if (!from || !known_id(store_id(from)))
        core_rows_forget();
    core_rows_now_reset();
    for (s = SC_GLOBAL; s <= SC_PROJECT; s++)
        if (!store_ok(from, s))
            dropped |= 1 << s;
    nmv = 0;                             /* (0.28) project fields moved since it was saved: read before the clear */
    if (!guard && from && st_image && known_id(store_id(from)) && !store_ok(from, SC_PROJECT))
        nmv = moved_from(SC_PROJECT, B(store_byte(from, 3 + SC_PROJECT)), from, 0, 0, pmv, MOVES_MAX, 0, 0, MV_ALL);
    if (guard) {
        if (from != S)
            guard_take(from);
    } else
        stored_clear();
    moved_set(pmv, nmv, 0, 0);
    /* (0.38) once the kits are in too, when the image's patterns are not
     * in this layout: by the ID taken before the clear, which at the boot's
     * load (from == S) has written this build's; 0 (no storage) included */
    if (from && st_image && !known_id(loaded_id))
        patterns_adopt(from, loaded_id);
    load_boot = ext_boot;                /* the guard's lift starts the extension as this load would */
    core_ext_finish(ext_boot, proj_slot);    /* (0.28) the loaded project's extension */
    core_sample_sync();                  /* (0.30) its sample slots' identities: fields of a changed slot cleared */
    boot_done = 1;
    project_event(1, dropped);
}

/* the stored project's store and global slots drop what this layout can't
 * read, then take this build's header */
static void stored_clear(void)
{
    int g, j;
    if (!store_ok(S, SC_TRACK))
        store_clear(S, HEADER, PATTERNS_AT);
    if (!store_ok(S, SC_PATTERN))
        store_clear(S, PATTERNS_AT, PROJECT_AT);
    if (!st_image || !store_ok(S, SC_PROJECT))
        store_clear(S, PROJECT_AT, STORE_BYTES);
    if (!store_ok(S, SC_GLOBAL))
        for (g = 0; g < 4; g++)
            for (j = 0; j < 5; j++)
                S[GLOBALS_AT + 80 * g + 0x4b + j] = 0;
    store_header(S);
}

int st_proj_load(void *live, unsigned char *src, void *progress)
{
    int r, i;
    unsigned char *from;
    core_ext_load_begin();              /* (0.28) the load's field writes wait for core_ext_finish */
    stage_reset();
    r = st_proj_load_body(live, src, progress);
    from = is_image(src) ? src : st_image;
    if (boot_wait && from == S) {
        const volatile unsigned *ids = core_store_ids;
        core_rows_now_reset();
        for (i = 0; i < BOOT_IDS && (boot_ids[i] = ids[i]); i++)
            ;
        for (i = 0; i < 6; i++)
            boot_gens[i] = core_store_gens[i];
        boot_loaded = 1;
        return r;
    }
    proj_finish(from);
    return r;
}

/* (0.14) .boot (core_boot_init): this build's generations and LFO
 * destinations' fields, and the boot's project load waits for ev_boot_drive */
void core_store_boot_init(void)
{
    int s;
    for (s = SC_SOUND; s <= SC_PROJECT; s++)
        core_store_gens[s - 1] = built_gen(s);
    core_lfo_dsts[0] = (unsigned)core_lfo_dst;
    core_lfo_dsts[1] = (unsigned)core_fx_lfo_dst;
    core_ext_boot_init();               /* (0.28) */
    core_sample_boot_init();            /* (0.30) the sample identities' descriptor */
    boot_wait = 1;
}

/* (0.14) did ev_boot_drive change the layout the boot's load read with? */
static int layout_moved(void)
{
    const volatile unsigned *ids = core_store_ids;
    int i;
    for (i = 0; i < 6; i++)
        if (core_store_gens[i] != boot_gens[i])
            return 1;
    for (i = 0; i < BOOT_IDS; i++) {
        if (ids[i] != boot_ids[i])
            return 1;
        if (!ids[i])
            return 0;
    }
    return 0;
}

/* (0.14) ev_boot_drive: f(), once at boot, from the site 0x401009e0 in
 * main() (store.s) after its own call: the +Drive is mounted and the working
 * project loaded, and the audio interrupt and the UI task have not started.
 * The Drive Loader links the +Drive mods there and may set the live layout
 * (core_store_ids, core_store_gens). Then core finishes the boot's project
 * load: if the layout moved, or (0.22) core wrote a +Drive mod's machine
 * (a track the first load found on a hidden slot is DISABLE), it loads the
 * working project again
 * (FUN_4000e846, main()'s own load, through st_proj_load; on a valid
 * version 9 image it neither upgrades, saves nor inits) so every item is
 * read with the live layout; else it finishes the first load as is. Either
 * way ev_project(1, dropped) comes then, to the +Drive mods too. The
 * collection has no spare entries: a +Drive mod is not called in it. */
typedef void (*ev_boot_drive_t)(void);
extern const ev_boot_drive_t ev_boot_drive[];
int core_boot_drive_machines(void);    /* machines.c (0.22) */
void core_steps_boot(void);             /* steps.c (0.33) */
void core_stepx_boot(void);             /* stepxio.c (0.33) */
/* (live, stored, bool *upgraded): it writes *upgraded whenever that is not
 * 0; returns 1 when loaded (low byte) */
#define PROJECT_CHECK_LOAD ((int (*)(void *, void *, unsigned char *))0x4000e846)

/* main()'s reset after its load (FUN_400fb268, 0x400fb2ae..0x400fb2ee, when
 * its flags, the word at 0x40272874, have 0x2 or 0x8: a reset asked for
 * before the reboot): the settings block's parts, the four global slots and
 * one 0x1e24-byte item, none through a routine core hooks. A second load
 * would bring the stored values back, so core keeps these bytes across it. */
#define BOOT_FLAGS (*(volatile unsigned *)0x40272874)
static const struct { unsigned at, n; } kept[] = {
    {0x41318977, 0x988},                /* the settings block, live +0xb4ffac */
    {0x413192ff, 0x390},                /* the four global slots */
    {0x412f3be3, 0x1e24},               /* live +0xb2b218 */
};
static unsigned char kept_bytes[0x988 + 0x390 + 0x1e24];

static void keep_reset(int back)
{
    unsigned i, j;
    unsigned char *k = kept_bytes;
    for (i = 0; i < sizeof kept / sizeof kept[0]; i++)
        for (j = 0; j < kept[i].n; j++, k++)
            if (back)
                B(kept[i].at + j) = *k;
            else
                *k = B(kept[i].at + j);
}

void core_boot_drive(void)
{
    const ev_boot_drive_t *f;
    unsigned char upgraded = 0;
    int machines, relaid;
    for (f = ev_boot_drive; *f; f++)
        (*f)();
    machines = core_boot_drive_machines();
    relaid = core_ext_relayout();       /* (0.28) the +Drive mods' extension layout, then (0.29) their cold */
    relaid |= core_ext_cold_relayout(); /* layout, before the load reads either; (0.37) 2: only the handles */
    core_steps_boot();                  /* (0.33) rows.s's gate: step owners and per-step fields, */
    core_stepx_boot();                  /* both final now */
    boot_wait = 0;
    if (!boot_loaded) {
        if (relaid)                     /* the boot made a new project: its records under the new layout */
            core_ext_new(0);
        return;
    }
    boot_loaded = boot_done = 0;
    slot_next = ACTIVE_BYTE;            /* the working project's slot (stock's, kept from its last load or save) */
    ext_boot = 1;
    if (layout_moved() || machines || relaid & 1) {   /* (0.37) handles alone: the extension's read is still to come */
        int reset = BOOT_FLAGS & 0xa;
        if (reset)
            keep_reset(0);
        PROJECT_CHECK_LOAD(LIVE_PROJECT, S, &upgraded);
        if (reset)
            keep_reset(1);
    }
    if (!boot_done)
        proj_finish(S);
    ext_boot = 0;
}

/* ---- the project file calls: the serializers work on the file's buffer ---- */

/* SAVE PROJECT AS writes only the project's name into the stored project
 * (stock's own data is already there, edit by edit) and then the whole live
 * project into the file's buffer. So after a save of the live project into
 * another image, core copies its own bytes from that image into the stored
 * project, by the parts the save wrote (flags: 2 the global slots, 4 the
 * kits and their sounds, 8 the patterns and with them the tagged store, 0x20
 * the sound pool): a power cycle straight after the save then keeps the
 * mods' fields, as it keeps stock's. Only core's bytes are copied. */

static void sound_bytes(unsigned char *to, const unsigned char *from)
{
    unsigned j;
    for (j = 0; j < 8; j++)                     /* the 3 bytes, the ID and the generation */
        to[SOUND_SPARE + j] = from[SOUND_SPARE + j];
    for (j = 0; j < 4; j++)                     /* the route bytes' copies */
        to[SOUND_SPARE2 + j] = from[SOUND_SPARE2 + j];
}

static void kit_bytes(unsigned char *to, const unsigned char *from)
{
    unsigned j;
    for (j = 0; j < 13; j++)                    /* the 8 bytes, the ID and the generation */
        to[KIT_SPARE + j] = from[KIT_SPARE + j];
    for (j = 0; j < 12; j++)
        sound_bytes(to + STORED_KIT_SOUNDS + SOUND_STORED * j, from + STORED_KIT_SOUNDS + SOUND_STORED * j);
}

/* the 128 kits' bytes and the working kit's, whichever kit it copies */
static void copy_kits(unsigned char *to, const unsigned char *from)
{
    unsigned i;
    for (i = 0; i < 128; i++)
        kit_bytes(to + KITS_AT + KIT_STORED * i, from + KITS_AT + KIT_STORED * i);
    kit_bytes(to + WORKING_KIT, from + WORKING_KIT);
}

static void to_stored(const unsigned char *img, int flags)
{
    unsigned i, j;
    if (flags & 2)
        for (i = 0; i < 4; i++)
            for (j = 0; j < 5; j++)
                S[GLOBALS_AT + 80 * i + 0x4b + j] = img[GLOBALS_AT + 80 * i + 0x4b + j];
    if (flags & 4) {
        for (i = 0; i < 128; i++)
            kit_bytes(S + KITS_AT + KIT_STORED * i, img + KITS_AT + KIT_STORED * i);
        if (rd32(img + WORKING_KIT_INDEX) == rd32(S + WORKING_KIT_INDEX))  /* the same kit's copy */
            kit_bytes(S + WORKING_KIT, img + WORKING_KIT);
    }
    if (flags & 0x20)
        for (i = 0; i < 128; i++)
            sound_bytes(S + POOL_AT + SOUND_STORED * i, img + POOL_AT + SOUND_STORED * i);
    if (flags & 8)
        store_copy(S, (unsigned char *)img, 0, STORE_BYTES);
}

/* (0.24) the guard's copies. guard_take: a guarded load's image gives its
 * mod bytes to the stored project, as they are (the kits, their sounds and
 * the working kit, the pool, the global slots, the tagged store with its
 * header), so the stored project is the loaded project's saved copy, which
 * the guard then keeps. from_stored: a guarded whole save of the live
 * project into another image (SAVE PROJECT, SAVE PROJECT AS, a SysEx dump of
 * the project) gives it the stored project's mod bytes by the parts it
 * wrote, the reverse of to_stored: the saved copy keeps the loaded
 * project's mod data, and SAVE PROJECT AS's copy has its source's (C4b). */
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
            for (j = 0; j < 5; j++)
                img[GLOBALS_AT + 80 * i + 0x4b + j] = S[GLOBALS_AT + 80 * i + 0x4b + j];
    if (flags & 4)
        copy_kits(img, S);
    if (flags & 0x20)
        for (i = 0; i < 128; i++)
            sound_bytes(img + POOL_AT + SOUND_STORED * i, S + POOL_AT + SOUND_STORED * i);
    if (flags & 8)
        store_copy(img, S, 0, STORE_BYTES);
}

int st_file_save(unsigned char *dst, void *live, int a, int flags, void *progress)
{
    int r;
    st_image = dst;
    core_follow_img = dst != S ? (unsigned)dst : 0;   /* (0.28) its copies carry no handle (rows.s) */
    r = PROJECT_SAVE(dst, live, a, flags, progress);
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

int st_file_load(void *live, unsigned char *src, void *progress)
{
    int r;
    st_image = src && rd32(src + 4) == 9 ? src : 0;
    r = PROJECT_LOAD(live, src, progress);   /* through st_proj_load */
    st_image = S;
    return r;
}

/* ---- ev_project_save (0.10): a whole save of the live project to the +Drive ----
 * Every front-panel save of the project (SAVE PROJECT, SAVE PROJECT AS, the
 * project menu's saves, SAVE ... BEFORE LOADING) ends in one routine,
 * 0x400b07a4(project model, slot, progress), which the "Project Save" job
 * runs: it makes the slot the active one, serializes the live project into
 * the slot's image (st_file_save), writes that to the +Drive, and clears the
 * modified mark. LOAD of an empty slot runs it too, from the "Project Load"
 * job, after CREATE NEW (ev_project 0), to write the new project there.
 * Core calls the mods' ev_project_save handlers f(pre, how) around it: pre 1
 * before anything is written, pre 0 after. how: the kind in bits 0..7 (1 a
 * save to the active slot, 2 a save to another slot, 3 the new project of an
 * empty slot's LOAD), the slot (0..127, 255 when stock has none) in bits
 * 8..15, and in the call after, bit 16 when the save failed (the slot on the
 * +Drive was not written, or only in part). A field a handler sets during
 * pre 1 is in the saved copy: the serializer reads the live homes and the
 * stored project's store. The active slot before the save is what tells a
 * save from a save to another slot; a save with no active slot (a new
 * project's first) is a save to another slot. */
typedef void (*ev_project_save_t)(unsigned pre, unsigned how);
extern const ev_project_save_t ev_project_save[];
extern int st_proj_save_body(void *model, int slot, void *progress);

#define ACTIVE_SLOT ((int (*)(void *))0x400aed54)
#define SAVE_NEW_RET 0x400530e6         /* the empty slot's LOAD: the call's return */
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
    core_ext_save(to);                  /* (0.28) the extension, then the stamp stock saves */
    r = st_proj_save_body(model, slot, progress);
    if ((r & 255) && (unsigned)to < 128)
        proj_slot = to;                 /* (0.24) stock makes it the active slot */
    save_event(0, (r & 255) ? how : how | SAVE_FAILED);
    return r;
}

/* ---- (0.24) per-project state: the API ---- */

/* the keep2 site 0x400b3f3a, LOAD PROJECT's job (0x400b3e8c): its call of
 * the slot load 0x40034f62(manager, slot, live project, progress), which
 * loads the slot's image through 0x4000cd2e and st_proj_load; stock makes
 * the slot active after it returns */
#define SLOT_LOAD ((int (*)(void *, int, void *, void *))0x40034f62)

int core_slot_load(void *mgr, int slot, void *live, void *progress)
{
    int was = proj_slot, r;
    slot_next = (unsigned)slot < 128 ? slot : -1;
    r = SLOT_LOAD(mgr, slot, live, progress);
    slot_next = -1;
    if (!(r & 255))
        proj_slot = was;                /* stock keeps its active slot too */
    return r;
}

/* C1: the live project's slot, 0..127, or -1: the slot it was loaded from
 * (set before ev_project), saved to last, or none (CREATE NEW, a project
 * from SysEx or Overbridge). At boot, stock's own. Any task. */
int core_project_slot(void)
{
    return proj_slot;
}

/* C2: the layout ID the last loaded project image carried, read before core
 * gives the stored project this build's header; 0 for none (CREATE NEW, a
 * project saved with no store, an older project version) */
unsigned core_project_layout_id(void)
{
    return loaded_id;
}

/* C4: the guard. On, the live project's saved mod data is left as saved:
 * core_store_set writes no further than the live item, and the stored
 * project and a whole save's image keep their mod bytes (sounds, kits,
 * global slots, the tagged store with its header); the save into any other
 * target is as ever. Off, from on: the stored project then drops what this
 * layout can't read and takes this build's header, as a load does when not
 * guarded (the live project already holds what this layout read), and the
 * extension the guarded load left out starts as that load's would have
 * (core_ext_unguard), so mods' fields take writes again. Every
 * project load sets it again, CREATE NEW clears it. UI task. */
void core_store_guard(int on)
{
    if (on)
        guard = 1;
    else if (guard) {
        guard = 0;
        stored_clear();
        core_ext_unguard(load_boot, proj_slot);
        core_sample_sync();
    }
}

int core_store_guarded(void)
{
    return guard;
}

/* C4: per-project mode, from ev_boot_drive (before the boot's project load
 * finishes): a project load whose image carries a layout ID this build
 * can't read (not its own, not an ancestor) turns the guard on, before
 * ev_project. Off (the default), such a load drops that data, as before. */
void core_store_guard_auto(int on)
{
    guard_auto = on != 0;
}

/* ---- the SysEx project commands: whole stored songs ----
 * The SysEx handler copies, swaps and writes stored song records (0x518 B,
 * song slots 1..16 of a project image) with memcpy. Byte +2 of each of a
 * record's 256 entries is the tagged store, which belongs to the image, not
 * the song: copy everything else and leave the target's store bytes. In a
 * swap the temporary buffer keeps its own (garbage) bytes, so both slots end
 * with their own. Any other length is a plain copy. */

void *st_song_copy(unsigned char *dst, const unsigned char *src, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++)
        if (n != 0x518 || i < 0x116 || i >= 0x116 + 4 * 256 || ((i - 0x116) & 3))
            dst[i] = src[i];
    return dst;
}

/* The same commands copy, write and swap whole stored patterns (13,101 B)
 * with memcpy. A pattern's track and pattern fields are kept by slot in the
 * image's store, so they can't follow it: clear the target slot's, so the
 * pattern loads with its mods' defaults instead of the slot's old values.
 * Only a scope this layout reads there is cleared: another layout places its
 * fields elsewhere, and this layout's offsets would hit other slots' fields
 * or the project's. A swap's temporary buffer is in no image and is left
 * alone. */

void *st_pattern_copy(unsigned char *dst, const unsigned char *src, unsigned n)
{
    unsigned char *img;
    unsigned i, t, j, T = SPLIT_T, P = SPLIT_P;
    int k;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
    if (n != 13101 || !(img = pattern_image(dst)) || (k = pattern_index(img, dst)) < 0)
        return dst;
    if (store_ok(img, SC_TRACK))
        for (t = 0; t < 13; t++)
            for (j = 0; j < T; j++)
                B(store_byte(img, HEADER + (13 * k + t) * T + j)) = 0;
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
 * global slot, index 0..3; a pattern track, the live pattern and index 0..12
 * (the track); a pattern, the live pattern; the project, neither.
 *
 * One byte can hold fields of several mods, and mods use them from the UI
 * and from the audio interrupt, so a field is read and written with
 * interrupts masked, as the OS's own critical sections do: no write is lost
 * to another's, and no reader sees half a value. */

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
        return item ? item + SOUND_HOME : 0;
    case SC_KIT:
        return item ? item + KIT_HOME : 0;
    case SC_GLOBAL:
        return (unsigned)index < 4 ? core_store_globals[index] : 0;
    case SC_TRACK:
        return item && (unsigned)index < 13 ? item + 917 * index + TRACK_HOME : 0;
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

/* Stock writes each parameter edit of the current kit both into the live kit
 * and into the stored project's copy of that kit, which is what a power
 * cycle brings back. A field set with core_store_set is written through to
 * the stored copy of its item at once, with the item's layout ID and
 * generation where it carries its own: the edited current kit (into the
 * working kit) and its sounds, a saved kit (into its slot of the 128) and
 * its sounds, a pool sound, a global slot, and a track or pattern of the
 * working pattern or of the 128 (their slots in the stored project's store,
 * when its header is this layout's, as it is from the first load at boot).
 * Other items (an edited kit that is not the current one, a buffer outside
 * the live project) reach the stored project by stock's saves, as their
 * stock data does. Called with interrupts masked. */

static void sound_through(unsigned char *dst, const unsigned char *live)
{
    unsigned j;
    for (j = 0; j < 3; j++)
        dst[SOUND_SPARE + j] = live[SOUND_HOME + j];
    for (j = 3; j < SOUND_BYTES; j++)
        dst[SOUND_SPARE2 + j - 3] = live[SOUND_HOME + sound_at(j)];
    wr32(dst + SOUND_SPARE + 3, core_store_ids[0]);
    dst[SOUND_SPARE + 7] = gen(SC_SOUND);
}

/* the stored kit a live kit is kept in, or 0: the edited current kit's is the
 * working kit, a saved kit's is its slot of the 128 */
static unsigned char *stored_kit(const unsigned char *kit)
{
    unsigned k = rd32(S + WORKING_KIT_INDEX), o;
    if (k < 128 && kit == LIVE_KITS + LIVE_KIT_SIZE * k)
        return S + WORKING_KIT;
    o = kit - (LIVE_KITS + LIVE_KITS_SAVED);
    if (kit >= LIVE_KITS + LIVE_KITS_SAVED && o % LIVE_KIT_SIZE == 0 && o / LIVE_KIT_SIZE < 128)
        return S + KITS_AT + KIT_STORED * (o / LIVE_KIT_SIZE);
    return 0;
}

static void write_through(unsigned scope, unsigned char *item, int index)
{
    unsigned j, t, o;
    unsigned char *dst;
    int n;
    if (guard)                          /* (0.24) the stored project keeps its saved mod data */
        return;
    switch (scope) {
    case SC_KIT:
        if ((dst = stored_kit(item)) != 0) {
            for (j = 0; j < 8; j++)
                dst[KIT_SPARE + j] = item[KIT_HOME + j];
            wr32(dst + KIT_SPARE + 8, core_store_ids[0]);
            dst[KIT_SPARE + 12] = gen(SC_KIT);
            /* (0.20) and its sounds', as a save would: the kit's ID holds
             * only while its sounds carry one too (kit_sounds_ok) */
            for (t = 0; t < 12; t++)
                sound_through(dst + STORED_KIT_SOUNDS + SOUND_STORED * t,
                              item + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t);
        }
        return;
    case SC_SOUND:
        o = item - LIVE_POOL;
        if (item >= LIVE_POOL && o % LIVE_SOUND_SIZE == 0 && o / LIVE_SOUND_SIZE < 128) {
            sound_through(S + POOL_AT + SOUND_STORED * (o / LIVE_SOUND_SIZE), item);
            return;
        }
        /* a kit's sound: the kit is the whole kit before it, if one is there */
        if (item < LIVE_KITS + LIVE_KIT_SOUNDS)
            return;
        o = item - (LIVE_KITS + LIVE_KIT_SOUNDS);
        if (o % LIVE_KIT_SIZE % LIVE_SOUND_SIZE || o % LIVE_KIT_SIZE / LIVE_SOUND_SIZE >= 12)
            return;
        t = o % LIVE_KIT_SIZE / LIVE_SOUND_SIZE;
        if ((dst = stored_kit(item - LIVE_KIT_SOUNDS - LIVE_SOUND_SIZE * t)) != 0)
            sound_through(dst + STORED_KIT_SOUNDS + SOUND_STORED * t, item);
        return;
    case SC_GLOBAL:
        for (j = 0; j < 5; j++)
            S[GLOBALS_AT + 80 * index + 0x4b + j] = core_store_globals[index][j];
        return;
    case SC_TRACK:
    case SC_PATTERN:
        if (item == LIVE_PATTERN0)
            n = 0;
        else if (item >= LIVE_PATTERNS && (o = item - LIVE_PATTERNS) % LIVE_PATTERN_SIZE == 0 &&
                 o / LIVE_PATTERN_SIZE < 128)
            n = 1 + o / LIVE_PATTERN_SIZE;
        else
            return;
        if (!store_ok(S, scope))
            return;
        if (scope == SC_PATTERN)
            for (j = 0; j < SPLIT_P; j++)
                B(store_byte(S, PATTERNS_AT + SPLIT_P * n + j)) = item[PATTERN_HOME + j];
        else
            for (t = index, j = 0; j < SPLIT_T; j++)
                B(store_byte(S, HEADER + (13 * n + t) * SPLIT_T + j)) = item[917 * t + TRACK_HOME + j];
        return;
    }
}

/* 0.10: a field's init. Its descriptor carries the field's slot in the table
 * core_field_inits (1..63) in bits 16..21, 0 for a field without one; no
 * scope keeps 2^16 bits, so the offset is bits 0..15. The field's bits keep
 * value ^ init: cleared bits (a new project, a reset, another layout's data)
 * read the init, and every value goes through unchanged. Every core read and
 * write of a field comes here, so p-locks, scenes, MIDI, the smoothed value
 * and RANDOMIZE and RELOAD PAGE all see the value; the saves, loads and
 * SysEx copy the bits. */
extern const unsigned core_field_inits[];

static unsigned field_init(unsigned field)
{
    unsigned k = field >> 16 & 63;
    return k ? core_field_inits[k - 1] : 0;
}

/* (0.28) a byte-aligned 32-bit project field (the extension's stamp) in an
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

/* (0.28) field (at most 32 bits, in the first HOME_BYTES) out of n of an item's
 * home bytes as stored, b */
static unsigned home_bits(unsigned field, const unsigned char *b, unsigned n)
{
    unsigned w = field >> 22 & 63, o = field & 0xffff, v = 0, i;
    if (!field || o + w > 8 * n)
        return 0;
    for (i = 0; i < w; i++, o++)
        v = v << 1 | (b[o >> 3] >> (7 - (o & 7)) & 1);
    return v ^ field_init(field);
}

static unsigned stored_sound_handle(unsigned fs, const unsigned char *p)
{
    unsigned char b[SOUND_BYTES];
    unsigned j;
    if (!known_id(rd32(p + SOUND_SPARE + 3)))
        return 0;
    for (j = 0; j < SOUND_BYTES; j++)
        b[j] = j < 3 ? p[SOUND_SPARE + j] : p[SOUND_SPARE2 + j - 3];
    return home_bits(fs, b, SOUND_BYTES);
}

static void stored_kit_handles(unsigned fs, unsigned fk, const unsigned char *p, void (*f)(int what, unsigned h))
{
    unsigned t;
    if (fk && known_id(rd32(p + KIT_SPARE + 8)))
        f(1, home_bits(fk, p + KIT_SPARE, 8));
    if (fs)
        for (t = 0; t < 12; t++)
            f(0, stored_sound_handle(fs, p + STORED_KIT_SOUNDS + SOUND_STORED * t));
}

/* (0.28, extio.c's full-scope retry) the handles the stored project's copies
 * carry (the working kit, the 128 kits and their sounds, the pool, the working
 * pattern and the 128): a recall brings them back, and the scan of the live
 * items never sees them. f(0 sound, 1 kit, 2 pattern, handle); a field of 0
 * skips its scope */
void core_store_stored_handles(unsigned fs, unsigned fk, unsigned fp, void (*f)(int what, unsigned h))
{
    unsigned char b[HOME_BYTES];
    unsigned k, j;
    stored_kit_handles(fs, fk, S + WORKING_KIT, f);
    for (k = 0; k < 128; k++)
        stored_kit_handles(fs, fk, S + KITS_AT + KIT_STORED * k, f);
    if (fs)
        for (k = 0; k < 128; k++)
            f(0, stored_sound_handle(fs, S + POOL_AT + SOUND_STORED * k));
    if (fp && store_ok(S, SC_PATTERN) && SPLIT_P <= HOME_BYTES)
        for (k = 0; k < 129; k++) {
            for (j = 0; j < SPLIT_P; j++)
                b[j] = B(store_byte(S, PATTERNS_AT + SPLIT_P * k + j));
            f(2, home_bits(fp, b, SPLIT_P));
        }
}

/* (0.28) element elem of an array field ("count"), in its item's extension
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

/* (0.28) a byte blob ("bytes"): n bytes from byte at, out of the item's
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

/* (0.28, extio.c's copies) does [a, a + n) hold every byte of an inline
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

unsigned core_store_get(unsigned field, void *item, int index)
{
    unsigned scope = field >> 28, w = field >> 22 & 63, o = field & 0xffff, v = 0, i, k, n;
    volatile unsigned char *base = field_base(scope, item, index);
    unsigned short sr;
    if (scope >= SC_XSOUND) {                 /* (0.28) a field in its item's extension record */
        sr = irq_mask();
        v = core_ext_get(field, item, index);
        irq_restore(sr);
        return v ^ field_init(field);
    }
    if (scope != SC_PROJECT && !base)
        return 0;
    n = ((o & 7) + w + 7) >> 3;               /* the bytes it spans */
    sr = irq_mask();
    if (n <= 4) {                             /* (0.10) a byte at a time: every field but a 26..32-bit one off its byte */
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
    if (scope >= SC_XSOUND) {                 /* (0.28) into its item's extension record */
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
    if ((unsigned char *)item != adopting)    /* (0.20) not while ev_store_adopt sets it */
        write_through(scope, item, index);
    irq_restore(sr);
}

/* After an edit of the live project, a project load asks first (ANY CHANGES
 * WILL BE LOST. PROCEED WITH LOADING?): stock marks the project modified
 * (0x400aed98(project, 1), which keeps the mark in the settings block at
 * 0x405c8e4e) from the UI task, on the project's change signal, and an edit
 * of only mod fields sends none. core_project_edited asks for the mark from
 * any task or the audio interrupt; core_edit_tick (ev_tick, the UI task)
 * makes it, with the project model 0x4017fa0a keeps at 0x419f28a8. Core
 * calls it for its own edits (a mod page's knob, a lockable parameter's CC
 * or NRPN, RANDOMIZE PAGE and RELOAD PAGE); a mod calls it after its own
 * keys or settings change a field. */
#define PROJECT_MODEL (*(void *volatile *)0x419f28a8)
#define SET_MODIFIED ((int (*)(void *, int))0x400aed98)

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

/* ---- handles (0.11): every handle field's value in the live project ----
 * The linker gives core_handles, the descriptor of each field a mod declared
 * "handle": true (zero-terminated). core_handle_fields calls fn(field, item,
 * index, value) for each item of the live project whose handle is not 0,
 * with the item and index core_store_get takes: the 128 kits as edited, then
 * as last saved, each followed by its 12 sounds; the 128 pool sounds; the 4
 * global slots; the 128 patterns and their 13 tracks; the project. The
 * working pattern (a copy of one of the 128) is left out. UI task. */
extern const unsigned core_handles[];

typedef void (*core_handle_fn)(unsigned field, void *item, int index, unsigned value);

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
                        for (t = 0; t < 12; t++)
                            handle_at(fn, *h, kit + LIVE_KIT_SOUNDS + LIVE_SOUND_SIZE * t, 0);
                }
            if (*h >> 28 == SC_SOUND)
                for (k = 0; k < 128; k++)
                    handle_at(fn, *h, LIVE_POOL + LIVE_SOUND_SIZE * k, 0);
            break;
        case SC_GLOBAL:
            for (k = 0; k < 4; k++)
                handle_at(fn, *h, 0, k);
            break;
        case SC_TRACK:
        case SC_PATTERN:
            for (k = 0; k < 128; k++) {
                p = LIVE_PATTERNS + LIVE_PATTERN_SIZE * k;
                if (*h >> 28 == SC_PATTERN)
                    handle_at(fn, *h, p, 0);
                else
                    for (t = 0; t < 13; t++)
                        handle_at(fn, *h, p, t);
            }
            break;
        case SC_PROJECT:
            handle_at(fn, *h, 0, 0);
            break;
        }
}
