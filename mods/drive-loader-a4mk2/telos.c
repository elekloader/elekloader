/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3: TELOS's SysEx transfer on the A4's /mods (TELOS.md), drive-loader-ar2
 * 0.14's telos.c over the A4's own store (fs.h).
 *
 * The other boxes' TELOS (telos's upload.c) answers tools/telos.py and the web view over SysEx:
 *
 *   request  F0 7D 54 4C <cmd> <seq> <body, Elektron's 7-bit groups> F7
 *   reply    F0 7D 54 4C <cmd | 0x40> <seq> <status, then the reply's body, 7-bit groups> F7
 *
 * Here the same commands map onto /mods, the loader's own store; from 0.9 there is no Data router
 * /mods route, so TELOS SysEx is the only way in from a computer. The
 * computer sees a flat list of mods: the hidden library's entries, DL_DIR "/" DL_LIB (lib.h,
 * LIBRARY.md), by file name, so each name lists once; a name longer than TELOS's 31 bytes isn't
 * listed. An upload goes to the library entry of its name: a new one gets a pointer in
 * `transfers/` at the top of DL_DIR (made when missing; <name>-2 .. -99 when that name is another
 * entry's there), and one already there is replaced with its pointers kept.
 *
 *   01 INFO     -> u8 protocol 1, u8 store 1, u16 entries, u16 most (256), u32 sectors, u32 free,
 *                  u32 largest (the store's data sectors, its free ones, and its largest free run,
 *                  in 512-byte sectors: the largest upload the unit takes), 8 bytes the TELOS
 *                  version (DL_TELOS_VERSION)
 *   02 ENTRY    u8 index -> u8 flags (1: in /mods/active), u8 boot state, u8 boot code, u8 0,
 *                  u32 size, u32 CRC (/mods/active's for a file in it, else 0), name, title
 *   03 BEGIN    u32 size, u32 CRC, u8 on, name, title: a run of sectors is reserved for the upload
 *               (ds_reserve_in, DS_RES_TELOS) until END or ABORT
 *   04 DATA     u32 offset, up to 512 bytes, in order: written straight to the run's sector
 *   05 END      CRC checked, then the run made the file (ds_commit_in), or <name>.new when <name>
 *               is in use (skip.h dl_payload_held), as the route commits; with `on`, or for a file
 *               in /mods/active, SET on follows and END answers for both
 *   06 SET      u8 on, name: the MODS page's check (dl_check) on /mods/active with the file added
 *               (its CRC now) or left out; written only when every mod in it would load, else
 *               S_NO_FIT with the first refusal
 *   07 DELETE   name: refused (S_IN_USE) while the entry is in /mods/active or in use; else every
 *               pointer naming it, the entry and its <name>.new go; saved data stays parked
 *               (FORGET DATA is the page's)
 *   08 RESTART  the reply, then APPLY & RESTART's restart: the working project kept, the crash
 *               guard off, core_restart
 *   09 ABORT    drops an upload in progress
 *   0A FORMAT   refused (S_RUNNING) while any +Drive mod runs; else everything under DL_DIR goes
 *               (folders, files, active, .store), in one directory write (ds_remove_below)
 *   0B READ     u32 offset, name -> u32 total, u32 offset, then up to 384 bytes from offset (0.9,
 *               protocol 2): .build (the build descriptor), .status (the loader's status text),
 *               .store, .units, active, or a listed entry's name. With no /mods route (0.9), the
 *               computer's only way to read them; S_NOT_FOUND for a name that isn't there
 *
 * Protocol 3 (0.11: folder backup, long names, .store and .units back; TELOS.md):
 *   - a name field (BEGIN, SET, DELETE, READ) is 32 bytes or 64 (TL_LONG), told by the body's
 *     length, so a name to DL_SEG_MAX bytes can be named; INFO's body gains u16 all entries (+26)
 *   - the list holds names to DL_SEG_MAX bytes: ENTRY's indexes are the short names' (INFO +2),
 *     the long ones follow them, and only 0F ENTRY2 gives those
 *   - READ ".tree": the folders and files below DL_DIR to DL_DEPTH folders, a line each,
 *     "D <path>/", "P <path>\t<entry>" (a pointer and the library entry it names), "F <path>\t<size>"
 *   - 0C LINK path[128], entry[64]: the pointer path (its folders made) to a listed entry
 *   - 0D UNLINK path[128]: one pointer goes, never an entry (the next boot drops an entry nothing
 *     names: LIBRARY.md "The boot")
 *   - 0E MKDIR path[128]: a folder, and those above it
 *   - 0F ENTRY2 u8 index -> ENTRY's body with a 64-byte name: u8 flags, state, code, 0, u32 size,
 *     u32 CRC, name[64], title[16]
 *   - BEGIN of ".store" or ".units" (on ignored): the upload, its CRC and ds_decode checked at END,
 *     waits as <name>.new, and the next boot puts it in place before reading it (boot.c
 *     take_pending); READ and DELETE take "<name>.new" to see or drop a pending one
 *
 * A name is 32 bytes and a title 16, NUL-padded; words big-endian. A failure's reply carries no
 * body, except S_NO_FIT: u8 code, u8 0, u16 arg, 32 bytes detail (docs/FORMAT.md, "+Drive refusal
 * codes"), the first refusal of the check.
 *
 * USB only: core-a4mk2 has no DIN send that never waits, so a request from DIN is left to stock.
 *
 * Tasks: ev_sysex_in (std1's, core-a4mk2's std_sysex_in) runs in the MIDI task. DATA, END and
 * ABORT are carried out there, as the route's writes are; everything else is handed to the UI
 * task's tick (dl_telos_tick, from dl_tick), which reads the folders and files a stretch a tick,
 * as the MODS page does, and answers when done. One request at a time: one that comes while
 * another is being carried out is answered S_BUSY, and the host asks again. While SET's check runs
 * the page's own checks wait (dl_telos_busy), and while the page saves a build SET, DELETE,
 * FORMAT and RESTART answer S_BUSY. A reply that can't go out at once (stock's sender busy) goes at
 * a later tick. */
#include <std1.h>
#include "dl.h"
#include "fs.h"
#include "skip.h"
#include "lib.h"
#ifndef DL_HOST
#include <analog-four-mk2/system.h>
#include <analog-four-mk2/moments.h>
#else
void core_restart(void);
void core_project_keep(void);
int core_midi_try_send(int len, const unsigned char *msg);
#endif

#ifndef DL_TELOS_VERSION
#define DL_TELOS_VERSION "0.5"           /* telos passes its own */
#endif
#ifdef DL_TEST_DIR
#define TL_TRANSFERS "~T TRANSFERS"      /* the test rules allow only ~T items */
#else
#define TL_TRANSFERS "transfers"         /* at the top of /mods, made when missing */
#endif

#define PROTO 3                          /* 0.9: READ; 0.11: folders, long names, .store back */
#define READ_MAX 384                     /* READ's bytes a reply: packed to 7 bits, a reply of 8 +
                                            * 384 stays under core_midi_try_send's 512 bytes (464) */
#define BODY_MAX (8 + READ_MAX)          /* a reply's body at most: READ's */
#define CHUNK 512
#define TL_MAX DL_MAX_MODS               /* entries listed: ENTRY's index is one byte */
#define TL_NAME 32
#define TL_TITLE 16
#define TL_LONG 64                       /* protocol 3's long name field: DL_SEG_MAX + 1 */
#define TL_PATH (DL_NAME_MAX + 1)        /* LINK, UNLINK, MKDIR's path field */
#define TREE_MAX 16384                   /* READ .tree's text at most */
#define TL_STORE_MAX 0x10000             /* a .store or .units sent back at most (dstore.h DS_MAX_FILE) */
#define REQ_MAX (CHUNK + 64)
#define REPLY_TICKS 40                   /* a reply not sent in 2 s is dropped */
#define UPLOAD_IDLE 200                  /* an upload with no DATA for 10 s gives its run back */
#define INDEX_IDLE 600                   /* the list's memory goes 30 s after the last request */
#define RESTART_TICKS 10                 /* RESTART: the reply out first */
#define READ_STALL 600                   /* page.c's: a read standing still that long doesn't count */

enum { C_INFO = 1, C_ENTRY, C_BEGIN, C_DATA, C_END, C_SET, C_DELETE, C_RESTART, C_ABORT, C_FORMAT, C_READ,
       C_LINK, C_UNLINK, C_MKDIR, C_ENTRY2 };
enum { S_OK, S_BUSY, S_BAD, S_NO_STORE, S_EXISTS, S_DIR_FULL, S_NO_ROOM, S_ORDER, S_CRC, S_WRITE,
       S_NOT_FOUND, S_NO_UPLOAD,
       S_NO_FIT,                         /* SET: the MODS page's check refused the set (body: why) */
       S_IN_USE,                         /* DELETE: in /mods/active, or in use (restart first) */
       S_RUNNING };                      /* FORMAT: +Drive mods are running */

static const u8 HDR[4] = {0xF0, 0x7D, 0x54, 0x4C};

extern const unsigned char core_desc[];
const char *dl_status_now(void);         /* route.c: .status's text, under dl_lock; 0 for no memory */
extern volatile unsigned dl_fs_gen;      /* route.c: bumped by each change under DL_DIR */
volatile unsigned dl_active_gen;         /* bumped by each write of /mods/active outside the page */
volatile u8 dl_telos_busy;               /* SET's check runs: the page's checks wait */
unsigned dl_page_now(void);              /* page.c */
int dl_page_busy(void);                  /* page.c: a save or FORGET DATA runs */
void dl_page_yield(void);                /* page.c: a background read gives the stage back */
void dl_guard_off(void);                 /* boot.c */
extern int dl_payload_held(const char *path, int dir) __attribute__((weak));
struct ds_state;
struct ds_state *ds_decode(const u8 *p, u32 n);   /* dstore.h: the boot's own reader of .store */
void ds_state_free(struct ds_state *st);

/* ---- small helpers ---- */

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static char *cat(char *at, char *end, const char *s)
{
    while (*s && at < end - 1)
        *at++ = *s++;
    *at = 0;
    return at;
}

static void path_of(char *out, const char *rel)
{
    char *end = out + DL_PATH_MAX;
    cat(cat(out, end, DL_DIR "/"), end, rel);
}

static const char *base_of(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static int ends_elemod(const char *s)
{
    u32 n = dl_strlen(s);
    return n > 7 && !dl_strcmp(s + n - 7, ".elemod");
}

static int held(const char *rel)
{
    char path[DL_PATH_MAX];
    if (!&dl_payload_held)
        return 0;
    path_of(path, rel);
    return dl_payload_held(path, 0);
}

/* rel (below DL_DIR), and rel ".new" while it is in use, fit the store's paths (fs.h DS_PATH:
 * "mods/" rel, NUL-ended) */
static int fits_store(const char *rel)
{
    return dl_strlen(DL_DIR) + dl_strlen(rel) + (held(rel) ? sizeof DL_NEW - 1 : 0) < DS_PATH;
}

/* ---- the reply: one slot, sent now or at the next ticks ---- */

static u8 out[8 + (BODY_MAX + 1 + 6) / 7 * 8];   /* header, cmd, seq, 7-bit groups, F7 */
static int out_len, out_ticks;
static volatile u8 out_waiting;

/* both tasks reply: the slot is filled and sent under dl_lock (never held by the caller) */
static int send_now(void)
{
    int ok;
    dl_lock();
    ok = !out_waiting || core_midi_try_send(out_len, out);
    if (ok)
        out_waiting = 0;
    dl_unlock();
    return ok;
}

static void reply(u8 cmd, u8 seq, u8 status, const u8 *body, int n, int port)
{
    static u8 plain[1 + BODY_MAX];       /* under dl_lock */
    int k = 0, i, j, m;
    dl_lock();
    if (n > BODY_MAX)
        n = 0;
    m = n + 1;
    plain[0] = status;
    for (i = 0; i < n; i++)
        plain[1 + i] = body[i];
    for (i = 0; i < 4; i++)
        out[k++] = HDR[i];
    out[k++] = (u8)((cmd & 0x3F) | 0x40);
    out[k++] = seq & 0x7F;
    for (i = 0; i < m; i += 7) {         /* Elektron's 7-bit groups */
        u8 hi = 0;
        for (j = 0; j < 7 && i + j < m; j++)
            if (plain[i + j] & 0x80)
                hi |= (u8)(0x40 >> j);
        out[k++] = hi;
        for (j = 0; j < 7 && i + j < m; j++)
            out[k++] = plain[i + j] & 0x7F;
    }
    out[k++] = 0xF7;
    out_len = k;
    (void)port;                          /* USB: the only port answered */
    out_ticks = 0;
    out_waiting = 1;
    dl_unlock();
    send_now();
}

static int unpack7(const u8 *in, int n, u8 *o, int max)
{
    int k = 0, i, j;
    for (i = 0; i < n; i += 8) {
        u8 hi = in[i];
        for (j = 1; j < 8 && i + j < n; j++) {
            if (k >= max)
                return -1;
            o[k++] = (u8)(in[i + j] | ((hi & (0x40 >> (j - 1))) ? 0x80 : 0));
        }
    }
    return k;
}

/* ---- the flat list (pre-library: the files below DL_DIR) ---- */

struct tl_ent {
    char rel[DL_NAME_MAX + 1];           /* its path below DL_DIR */
    u32 size, crc;                       /* crc: /mods/active's, for a file in it */
    u8 on;                               /* in /mods/active */
    u8 state, code;                      /* the boot's record of it, when the boot read it */
};

static struct tl_ent *ix;                /* from the heap while TELOS is in use */
static int nix, nshort;                  /* nshort: the names under TL_NAME, first (ENTRY's) */
static u8 ix_ok;                         /* built for gen and agen */
static unsigned ix_gen, ix_agen, last_req;

/* the folders still to list (the walk), each a path below DL_DIR */
static char (*todo)[DL_NAME_MAX + 1];
static int ntodo, ndone_sizes;

static void tree_free(void);

static void ix_free(void)
{
    tree_free();
    dl_free(ix);
    dl_free(todo);
    ix = 0;
    todo = 0;
    nix = nshort = ntodo = ndone_sizes = 0;
    ix_ok = 0;
}

static int ix_find(const char *name)
{
    int i;
    for (i = 0; i < nix; i++)
        if (!dl_strcmp(base_of(ix[i].rel), name))
            return i;
    return -1;
}

/* the library (lib.h), under dl_lock: its entries to the list, each once by construction. -> 0, or
 * -1 for no memory */
static int ix_folder(const char *rel)
{
    struct dl_ent *ents;
    int n, i;
    n = dl_list_dir(rel, 0, 0);
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents)
        return -1;
    n = dl_list_dir(rel, ents, n);
    for (i = 0; i < n; i++) {
        u32 lr = dl_strlen(rel), ln = dl_strlen(ents[i].name);
        if (ents[i].name[0] == '.' || ents[i].name[0] == ' ' || lr + 1 + ln > DL_NAME_MAX)
            continue;
        if (ents[i].dir)
            continue;
        if (ends_elemod(ents[i].name) && ln < TL_LONG && nix < TL_MAX && ix_find(ents[i].name) < 0) {
            struct tl_ent *e = &ix[nix++];
            dl_memset(e, 0, sizeof *e);
            if (lr)
                cat(cat(e->rel, e->rel + sizeof e->rel, rel), e->rel + sizeof e->rel, "/");
            cat(e->rel + dl_strlen(e->rel), e->rel + sizeof e->rel, ents[i].name);
        }
    }
    dl_free(ents);
    return 0;
}

/* /mods/active, whole, from the heap (0: none), under dl_lock */
static char *active_text(s32 *len)
{
    char path[DL_PATH_MAX], *text;
    s32 size;
    *len = 0;
    path_of(path, "active");
    size = dl_fs_file_size(path);
    if (size <= 0 || !(text = dl_alloc((u32)size + 1)))
        return 0;
    *len = dl_read_file("active", (u8 *)text, (u32)size);
    if (*len <= 0) {
        dl_free(text);
        return 0;
    }
    return text;
}

/* the list's marks: /mods/active's lines and the boot's records */
static void ix_marks(void)
{
    struct dl_choice *set = 0;
    char *text;
    s32 len;
    int m = 0, i, k;
    dl_lock();
    text = active_text(&len);
    dl_unlock();
    if (text && (m = dl_parse_active(text, (u32)len, 0)) > 0 && (set = dl_alloc((u32)m * sizeof *set)) != 0)
        dl_parse_active(text, (u32)len, set);
    else
        m = 0;
    dl_free(text);
    for (i = 0; i < nix; i++) {
        ix[i].on = 0;
        ix[i].crc = 0;
        for (k = 0; k < m; k++)
            if (!dl_strcmp(set[k].name, ix[i].rel)) {
                ix[i].on = 1;
                ix[i].crc = set[k].crc;
            }
        ix[i].state = ix[i].code = 0;
        for (k = 0; dl_boot_choice && k < (int)dl_status_n; k++)
            if (!dl_strcmp(dl_boot_choice[k].name, ix[i].rel)) {
                ix[i].state = dl_status[k].state;
                ix[i].code = dl_status[k].code;
            }
    }
    dl_free(set);
}

/* The list, a step a tick: the walk a folder a tick, then the sizes 16 a tick, then the marks.
 * -> 1 ready, 0 more to do, -1 no memory */
static int ix_step(void)
{
    if (ix_ok && ix_gen == dl_fs_gen && ix_agen == dl_active_gen)
        return 1;
    if (ix_ok || !ix) {                  /* stale, or not begun: from the start */
        ix_free();
        ix = dl_alloc(TL_MAX * sizeof *ix);
        todo = dl_alloc(TL_MAX * sizeof *todo);
        if (!ix || !todo) {
            ix_free();
            return -1;
        }
        ix_gen = dl_fs_gen;
        ix_agen = dl_active_gen;
        cat(todo[0], todo[0] + DL_NAME_MAX + 1, DL_LIB);
        ntodo = 1;
        return 0;
    }
    if (ix_gen != dl_fs_gen) {           /* changed under the walk: again */
        ix_ok = 1;
        return 0;
    }
    if (ntodo) {
        char rel[DL_NAME_MAX + 1];
        int r;
        dl_memcpy(rel, todo[--ntodo], sizeof rel);
        dl_lock();
        r = ix_folder(rel);
        dl_unlock();
        return r < 0 ? (ix_free(), -1) : 0;
    }
    if (ndone_sizes < nix) {
        int k;
        char path[DL_PATH_MAX];
        dl_lock();
        for (k = 0; k < 16 && ndone_sizes < nix; k++, ndone_sizes++) {
            s32 s;
            path_of(path, ix[ndone_sizes].rel);
            s = dl_fs_file_size(path);
            ix[ndone_sizes].size = s > 0 ? (u32)s : 0;
        }
        dl_unlock();
        return 0;
    }
    {                                    /* the short names first, in walk order: ENTRY's */
        int i, k;
        for (i = 0, nshort = 0; i < nix; i++)
            if (dl_strlen(base_of(ix[i].rel)) < TL_NAME) {
                struct tl_ent t;
                dl_memcpy(&t, &ix[i], sizeof t);
                for (k = i; k > nshort; k--)
                    dl_memcpy(&ix[k], &ix[k - 1], sizeof t);
                dl_memcpy(&ix[nshort++], &t, sizeof t);
            }
    }
    ix_agen = dl_active_gen;
    ix_marks();
    ix_ok = 1;
    return 1;
}

/* ---- READ .tree (protocol 3): the folder layout, built a folder a tick ---- */

static char *tree;                       /* from the heap: the text, tree_n bytes */
static u32 tree_n;
static u8 tree_ok, tree_over;
static unsigned tree_gen;
static char (*ttodo)[DL_NAME_MAX + 1];
static int nttodo;

static void tree_free(void)
{
    dl_free(tree);
    dl_free(ttodo);
    tree = 0;
    ttodo = 0;
    tree_n = 0;
    nttodo = 0;
    tree_ok = tree_over = 0;
}

static void tree_add(const char *a, const char *b, const char *c, const char *d)
{
    char *at = tree + tree_n, *end = tree + TREE_MAX;
    at = cat(at, end, a);
    at = cat(at, end, b);
    at = cat(at, end, c);
    at = cat(at, end, d);
    at = cat(at, end, "\n");
    if (at >= end - 1)
        tree_over = 1;
    tree_n = (u32)(at - tree);
}

static int depth_of(const char *rel)
{
    int d = rel[0] != 0;
    for (; *rel; rel++)
        d += *rel == '/';
    return d;                            /* folders: "" 0, "a" 1, "a/b" 2 */
}

/* one folder's lines, under dl_lock; its folders to the walk. -> 0, -1 no memory */
static int tree_folder(const char *rel)
{
    struct dl_ent *ents;
    int n, i;
    n = dl_list_dir(rel, 0, 0);
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents)
        return -1;
    n = dl_list_dir(rel, ents, n);
    for (i = 0; i < n; i++) {
        char sub[DL_NAME_MAX + 1], ent[DL_NAME_MAX + 1], num[12];
        u32 lr = dl_strlen(rel), ln = dl_strlen(ents[i].name);
        if (ents[i].name[0] == '.' || lr + 1 + ln > DL_NAME_MAX)
            continue;
        sub[0] = 0;
        if (lr)
            cat(cat(sub, sub + sizeof sub, rel), sub + sizeof sub, "/");
        cat(sub + dl_strlen(sub), sub + sizeof sub, ents[i].name);
        if (!lr && (!dl_strcmp(sub, "active") || !dl_strcmp(sub, "active.tmp")))
            continue;
        if (ents[i].dir) {
            if (depth_of(sub) > DL_DEPTH)
                continue;                /* past the MODS page's folders */
            tree_add("D ", sub, "/", "");
            if (nttodo < TL_MAX) {
                char *d = ttodo[nttodo++];
                cat(d, d + DL_NAME_MAX + 1, sub);
            }
        } else if (dl_lib_entry(sub, ents[i].size > 0 ? ents[i].size : -1, ent) == 1) {
            tree_add("P ", sub, "\t", base_of(ent));
        } else {
            u32 v = ents[i].size > 0 ? (u32)ents[i].size : 0;
            int k = 11;
            num[k] = 0;
            do
                num[--k] = (char)('0' + v % 10);
            while ((v /= 10) && k);
            tree_add("F ", sub, "\t", num + k);
        }
    }
    dl_free(ents);
    return 0;
}

/* -> 1 ready, 0 more to do, -1 no memory */
static int tree_step(void)
{
    if (tree_ok && tree_gen == dl_fs_gen)
        return 1;
    if (tree_ok || !tree || tree_gen != dl_fs_gen) {
        tree_free();
        tree = dl_alloc(TREE_MAX);
        ttodo = dl_alloc(TL_MAX * sizeof *ttodo);
        if (!tree || !ttodo) {
            tree_free();
            return -1;
        }
        tree_gen = dl_fs_gen;
        ttodo[0][0] = 0;
        nttodo = 1;
        return 0;
    }
    if (nttodo) {
        char rel[DL_NAME_MAX + 1];
        int r;
        dl_memcpy(rel, ttodo[--nttodo], sizeof rel);
        dl_lock();
        r = tree_folder(rel);
        dl_unlock();
        return r < 0 ? (tree_free(), -1) : 0;
    }
    tree_ok = 1;
    return 1;
}

/* ---- the upload (BEGIN in the UI task, DATA and END in the MIDI task) ---- */

static struct {
    volatile u8 active;
    u8 on;
    u8 store;                            /* protocol 3: a .store or .units, to <name>.new */
    char rel[DL_NAME_MAX + 1];           /* the library entry it goes to, below DL_DIR */
    char link[DL_NAME_MAX + 1];          /* a new entry's pointer in TL_TRANSFERS, or "" */
    u32 size, crc, next, run;            /* run: the CRC register over the bytes so far */
    unsigned token;                      /* its reservation (DS_RES_TELOS) */
    volatile unsigned idle;              /* ticks since the last DATA */
} up;
static u8 sec[512] __attribute__((aligned(4)));   /* DATA's last, partial sector, zero-padded */

/* a new entry's pointer: TL_TRANSFERS "/" name, or name-2 .. name-99 when that name is taken
 * there (by another entry's pointer). -> 0, -1 */
static int transfer_link(const char *name, char *out)
{
    char path[DL_PATH_MAX];
    u32 n = dl_strlen(name) - 7;
    int k, r;
    for (k = 1; k <= DL_LIB_DUPS; k++) {
        char *at, *end = out + DL_NAME_MAX + 1;
        out[0] = 0;
        at = cat(cat(out, end, TL_TRANSFERS), end, "/");
        if ((u32)(end - at) <= n + 11)
            return -1;
        dl_memcpy(at, name, n);
        at += n;
        if (k > 1) {
            *at++ = '-';
            if (k >= 10)
                *at++ = (char)('0' + k / 10);
            *at++ = (char)('0' + k % 10);
        }
        *at = 0;
        cat(at, end, ".elemod");
        path_of(path, out);
        dl_lock();
        r = dl_fs_file_size(path);
        dl_unlock();
        if (r < 0)
            return 0;
    }
    return -1;
}

/* an upload given up: its run back */
static void up_drop(void)
{
    dl_lock();
    if (up.active)
        ds_unreserve(DS_RES_TELOS, up.token);
    up.active = 0;
    up.token = 0;
    dl_unlock();
}

/* ---- the UI task's request ---- */

enum { P_FREE, P_QUEUED, P_RUNNING };
enum { J_NONE, J_SET, J_WIPE, J_RESTART };
static struct {
    volatile u8 state;
    u8 cmd, seq;
    int port, len;
    u8 req[TL_PATH + TL_LONG];           /* LINK's, the longest */
    u8 job, on;
    int step;
} pend;

/* SET's check (the MODS page's save, page.c save_step): the set, then each file read a stretch
 * a tick and checked */
static struct dl_choice *set;            /* /mods/active's lines with the change: n of them */
static s32 *set_len;                     /* each line's staged length once read (-1 missing, -2 big) */
static int nset, nchk, cur, target;
static struct dl_status *cst;
static char (*cdet)[32];
static struct dl_reader rd;
static u8 rd_open, staged;

static void set_free(void)
{
    if (rd_open) {
        dl_lock();
        dl_read_close(&rd);
        dl_unlock();
        rd_open = 0;
    }
    if (staged) {
        dl_staging_give();
        staged = 0;
    }
    dl_free(set);
    dl_free(set_len);
    dl_free(cst);
    dl_free(cdet);
    set = 0;
    set_len = 0;
    cst = 0;
    cdet = 0;
    nset = nchk = 0;
    dl_telos_busy = 0;
}

static void answer(u8 status, const u8 *body, int n)
{
    reply(pend.cmd, pend.seq, status, body, n, pend.port);
    pend.job = J_NONE;
    pend.state = P_FREE;
}

static void refused(const struct dl_status *s, const char *d)
{
    u8 b[4 + 32];
    dl_memset(b, 0, sizeof b);
    b[0] = s ? s->code : DL_R_LIMIT;
    b[2] = (u8)((s ? s->arg : 0) >> 8);
    b[3] = (u8)(s ? s->arg : 0);
    if (d) {
        u32 k;
        for (k = 0; k < 31 && d[k]; k++)
            b[4 + k] = (u8)d[k];
    }
    set_free();
    answer(S_NO_FIT, b, sizeof b);
}

/* A file the boot reads into the +Drive area itself (dl.h dl_stage_top): pass 1 takes it when it
 * is no larger than the area (page.c fits_area) */
static int fits_area(u32 n)
{
    u32 lo, hi;
    return dl_stage_top && dl_area((u32)(unsigned long)core_desc, &lo, &hi) == 0 && n <= hi - lo;
}

/* One stretch of line i's read. -> 1 more, 0 read (len, crc set), -1 busy */
static int read_line(int i, s32 *len, u32 *crc)
{
    int r;
    if (!rd_open) {
        if (!staged) {
            if (!dl_staging_take_idle(dl_page_now(), READ_STALL))
                return -1;
            staged = 1;
        }
        dl_lock();
        r = dl_read_open(&rd, set[i].name);
        dl_unlock();
        if (r < 0) {
            *len = -1;
            *crc = 0;
            return 0;
        }
        rd_open = 1;
    }
    dl_lock();
    r = dl_read_more(&rd, dl_stage_at, dl_stage_len);
    dl_unlock();
    if (!r)
        return 1;
    rd_open = 0;
    *len = r == 1 ? (s32)rd.st.got : r;
    *crc = ~rd.st.crc;
    return 0;
}

/* /mods/active from the set (the big files and the checked ones), as the page's save_active */
static int write_active(void)
{
    char *text, *at, *end, tmp[DL_PATH_MAX], path[DL_PATH_MAX];
    dl_file f;
    int i, r;
    u32 n = 64 + (u32)nset * (DL_NAME_MAX + 12);
    static const char hex[] = "0123456789abcdef";
    text = dl_alloc(n);
    if (!text)
        return -1;
    end = text + n;
    at = cat(text, end, "# chosen over TELOS\n");
    for (i = 0; i < nset; i++) {
        int d;
        if (set_len[i] == -1)
            continue;                    /* gone: left out, as the page leaves it */
        at = cat(at, end, set[i].name);
        at = cat(at, end, " ");
        for (d = 28; d >= 0 && at < end - 2; d -= 4)
            *at++ = hex[set[i].crc >> d & 15];
        at = cat(at, end, "\n");
    }
    n = (u32)(at - text);
    path_of(tmp, "active.tmp");
    path_of(path, "active");
    dl_lock();
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, tmp, 1);
    if (!r)
        r = dl_fs_write(&f, text, n);
    dl_fs_close(&f);
    if (!r && dl_fs_file_size(tmp) != (int)n)
        r = -1;
    if (!r) {
        dl_fs_delete(path);
        r = dl_fs_rename(tmp, path);
    } else
        dl_fs_delete(tmp);
    dl_active_gen++;
    dl_unlock();
    dl_free(text);
    return r;
}

/* Start SET of ix[k] (on or off). -> 0 started, or a status to answer at once */
static int set_start(int k, int on)
{
    struct dl_choice *have = 0;
    char *text;
    s32 len;
    int m = 0, i, n;
    if (dl_page_busy())
        return S_BUSY;
    dl_lock();
    text = active_text(&len);
    dl_unlock();
    if (text && (m = dl_parse_active(text, (u32)len, 0)) > 0 && (have = dl_alloc((u32)m * sizeof *have)) != 0)
        dl_parse_active(text, (u32)len, have);
    else
        m = 0;
    dl_free(text);
    n = m + 1;
    set = dl_alloc((u32)n * sizeof *set);
    set_len = dl_alloc((u32)n * sizeof *set_len);
    if (!set || !set_len) {
        dl_free(have);
        set_free();
        return S_WRITE;
    }
    target = -1;
    for (i = 0; i < m; i++) {
        if (!dl_strcmp(have[i].name, ix[k].rel)) {
            if (!on || target >= 0)
                continue;                /* off: left out; a second line of it: once */
            target = nset;
        }
        dl_memcpy(&set[nset++], &have[i], sizeof *set);   /* no struct copy: memcpy isn't exported */
    }
    dl_free(have);
    if (on && target < 0) {
        target = nset;
        dl_memset(&set[nset], 0, sizeof set[nset]);
        cat(set[nset].name, set[nset].name + DL_LINE_NAME_MAX, ix[k].rel);
        nset++;
    }
    if (nset > DL_MAX_MODS) {
        struct dl_status s;
        dl_memset(&s, 0, sizeof s);
        s.code = DL_R_COUNT;
        refused(&s, 0);
        return -1;                       /* answered */
    }
    dl_page_yield();                     /* a background read gives the stage back */
    dl_telos_busy = 1;
    pend.job = J_SET;
    pend.step = 0;                       /* 0: the big files' first read; 1: the check */
    cur = 0;
    for (i = 0; i < nset; i++)
        set_len[i] = 0;
    return 0;
}

/* a line's file over the live stage may still be one the boot reads into the area (dl_stage_top):
 * it is read first for its staged length; the others are read once, in the check */
static int raw_over(int i)
{
    char path[DL_PATH_MAX];
    s32 s;
    path_of(path, set[i].name);
    dl_lock();
    s = dl_fs_file_size(path);
    dl_unlock();
    return s < 0 ? -1 : (u32)s > dl_stage_len;
}

/* One tick of SET's job */
static void set_step(void)
{
    s32 len;
    u32 crc;
    int r, i, ok;
    if (pend.step == 0) {                /* the missing and the big ones, before the check */
        while (cur < nset) {
            r = raw_over(cur);
            if (r < 0) {
                set_len[cur++] = -1;     /* gone: left out (the page's save leaves it out) */
                continue;
            }
            if (!r) {
                cur++;
                continue;
            }
            r = read_line(cur, &len, &crc);
            if (r)
                return;                  /* a stretch read, or busy: on at the next tick */
            if (len == -2 && fits_area(rd.st.got)) {
                set_len[cur] = -2;       /* checked at the next boot, as the page's big file */
                set[cur].crc = crc;
            } else if (len == -1)
                set_len[cur] = -1;
            dl_staging_give();
            staged = 0;
            cur++;
            return;
        }
        for (i = 0, nchk = 0; i < nset; i++)
            nchk += set_len[i] == 0;
        if (target >= 0 && set_len[target] == -1) {
            set_free();
            answer(S_NOT_FOUND, 0, 0);
            return;
        }
        cst = dl_alloc((u32)(nchk ? nchk : 1) * sizeof *cst);
        cdet = dl_alloc((u32)(nchk ? nchk : 1) * sizeof *cdet);
        if (!cst || !cdet
            || dl_check_start((u32)(unsigned long)core_desc, nchk, dl_stage_at, dl_stage_len, cst, cdet, 0) < 0) {
            set_free();
            answer(S_WRITE, 0, 0);
            return;
        }
        pend.step = 1;
        cur = 0;
        return;
    }
    if (pend.step == 1) {
        while (cur < nset && set_len[cur])
            cur++;
        if (cur < nset) {
            r = read_line(cur, &len, &crc);
            if (r)
                return;
            set[cur].crc = crc;          /* the file as it is now, as the page's save takes it */
            dl_check_step_buf(&set[cur], len, crc);
            if (staged) {
                dl_staging_give();
                staged = 0;
            }
            if (len == -1)
                set_len[cur] = -1;
            cur++;
            return;
        }
        ok = dl_check_finish();
        if (ok != nchk) {
            int k = -1, j, c = 0;
            for (i = 0, j = 0; i < nset && ok >= 0; i++) {
                if (set_len[i])
                    continue;
                if (cst[j].state != DL_ST_LOADED && (k < 0 || i == target))
                    k = j, c = i;
                j++;
            }
            (void)c;
            refused(k >= 0 ? &cst[k] : 0, k >= 0 ? cdet[k] : 0);
            return;
        }
        r = write_active();
        set_free();
        answer(r ? S_WRITE : S_OK, 0, 0);
    }
}

/* ---- FORMAT: everything under DL_DIR, in one directory write ---- */

static void wipe_step(void)
{
    int r;
    dl_lock();
    r = ds_clear();
    dl_fs_gen++;
    dl_active_gen++;
    dl_unlock();
    answer(r ? S_WRITE : S_OK, 0, 0);
}

static int mods_running(void)
{
    u32 i;
    for (i = 0; dl_status && i < dl_status_n; i++)
        if (dl_status[i].state == DL_ST_LOADED)
            return 1;
    return 0;
}

/* ---- the UI task ---- */

static void copy_name(char *d, const u8 *s, int n)
{
    int k;
    for (k = 0; k < n - 1 && s[k]; k++)
        d[k] = (char)s[k];
    for (; k < n; k++)
        d[k] = 0;
}

static u8 restarting;
static unsigned restart_tick;

/* a request's name field from byte `at`, `after` bytes following it: 64 bytes when the body has
 * them (protocol 3), else 32. -> its length, or 0 for a body too short */
static int name_field(int at, int after)
{
    if (pend.len >= at + TL_LONG + after)
        return TL_LONG;
    return pend.len >= at + TL_NAME + after ? TL_NAME : 0;
}

/* .store or .units: protocol 3 sends them back, to <name>.new */
static int store_name(const char *name)
{
    return !dl_strcmp(name, DL_STORE) || !dl_strcmp(name, DL_UNITS);
}

static int pending_name(const char *name)
{
    return !dl_strcmp(name, DL_STORE ".new") || !dl_strcmp(name, DL_UNITS ".new");
}

/* LINK, UNLINK, MKDIR's path: below DL_DIR, no empty, dot or space-led part (so never in .lib),
 * each part to DL_SEG_MAX bytes, to DL_DEPTH folders, and a file's ending .elemod. -> 1 good */
static int good_path(const char *p, int file)
{
    int parts = 0;
    u32 seg = 0;
    const char *q;
    if (!p[0] || dl_strlen(p) > DL_NAME_MAX)
        return 0;
    for (q = p;; q++) {
        if (*q == '/' || !*q) {
            if (!seg)
                return 0;
            parts++;
            seg = 0;
            if (!*q)
                break;
            continue;
        }
        if (!seg && (*q == '.' || *q == ' '))
            return 0;
        if (++seg > DL_SEG_MAX)
            return 0;
    }
    if (file)
        return ends_elemod(p) && parts - 1 <= DL_DEPTH && dl_strcmp(p, "active");
    return parts <= DL_DEPTH;
}

static void make_parents(const char *rel);

/* LINK, UNLINK, MKDIR (protocol 3), under dl_lock. -> a status */
static int folder_op(u8 cmd)
{
    char rel[TL_PATH], name[TL_LONG], ent[DL_NAME_MAX + 1], path[DL_PATH_MAX];
    int k, r;
    if (pend.len < TL_PATH + (cmd == C_LINK ? TL_LONG : 0))
        return S_BAD;
    copy_name(rel, pend.req, TL_PATH);
    if (!good_path(rel, cmd != C_MKDIR))
        return S_BAD;
    path_of(path, rel);
    if (cmd == C_MKDIR) {
        char sub[TL_PATH + 2];
        sub[0] = 0;
        cat(cat(sub, sub + sizeof sub, rel), sub + sizeof sub, "/x");
        make_parents(sub);
        dl_fs_gen++;
        return dl_list_dir(rel, 0, 0) >= 0 ? S_OK : S_WRITE;
    }
    if (cmd == C_UNLINK) {
        if (dl_fs_file_size(path) < 0)
            return S_NOT_FOUND;
        if (dl_lib_entry(rel, -1, ent) != 1)
            return S_BAD;                /* a mod file itself, or another file: no pointer */
        r = dl_fs_delete(path);
        dl_fs_gen++;
        return r ? S_WRITE : S_OK;
    }
    copy_name(name, pend.req + TL_PATH, TL_LONG);
    k = ix_find(name);
    if (k < 0)
        return S_NOT_FOUND;
    if (dl_fs_file_size(path) >= 0) {    /* there: fine when it already names that entry */
        if (dl_lib_entry(rel, -1, ent) == 1 && !dl_strcmp(ent, ix[k].rel))
            return S_OK;
        return S_EXISTS;
    }
    make_parents(rel);
    r = dl_lib_put(rel, ix[k].rel);
    dl_fs_gen++;
    return r ? S_WRITE : S_OK;
}

/* READ (0.9): a name's bytes from an offset, under dl_lock. The list is ready (a listed entry's
 * name reads its library file). */
static void read_named(void)
{
    static u8 body[BODY_MAX];
    char name[TL_LONG], path[DL_PATH_MAX];
    const u8 *src = 0;
    u32 off, total = 0, k = 0;
    int r, st = S_OK, nf = name_field(4, 0);
    if (!nf) {
        answer(S_BAD, 0, 0);
        return;
    }
    off = rd32(pend.req);
    copy_name(name, pend.req + 4, nf);
    path[0] = 0;
    dl_lock();
    if (!dl_strcmp(name, ".tree")) {     /* protocol 3: carry_out built it */
        src = (const u8 *)tree;
        total = tree_n;
        if (!tree || tree_over)
            st = S_NO_ROOM;
    } else if (!dl_strcmp(name, ".build")) {
        src = core_desc;
        total = rd32(core_desc + 8);
    } else if (!dl_strcmp(name, ".status")) {
        src = (const u8 *)dl_status_now();
        if (!src)
            st = S_NO_ROOM;
        else
            total = dl_strlen((const char *)src);
    } else if (store_name(name) || pending_name(name) || !dl_strcmp(name, "active")) {
        path_of(path, name);
    } else if (name[0] != '.' && (r = ix_find(name)) >= 0) {
        path_of(path, ix[r].rel);
    } else {
        st = S_NOT_FOUND;
    }
    if (!st && path[0]) {
        dl_file f;
        r = dl_fs_open(&f, path, 0);
        if (r < 0)
            st = S_NOT_FOUND;
        else {
            total = (u32)dl_fs_size(&f);
            if (off < total) {
                k = total - off > READ_MAX ? READ_MAX : total - off;
                f.pos = off;                 /* the store's read starts at pos (store.c) */
                if (dl_fs_read(&f, body + 8, k) != (int)k)
                    st = S_WRITE;
            }
        }
        dl_fs_close(&f);
    } else if (!st && off < total) {
        k = total - off > READ_MAX ? READ_MAX : total - off;
        dl_memcpy(body + 8, src + off, k);
    }
    dl_unlock();
    if (st) {
        answer((u8)st, 0, 0);
        return;
    }
    dl_wr32(body, total);
    dl_wr32(body + 4, off);
    answer(S_OK, body, (int)(8 + k));
}

/* a request the list must be ready for: INFO, ENTRY, BEGIN, SET, DELETE, READ */
static void carry_out(void)
{
    u8 body[12 + TL_LONG + TL_TITLE];
    char name[TL_LONG];
    int r, k, nf;
    r = ix_step();
    if (r == 0)
        return;                          /* on at the next tick */
    if (r < 0) {
        answer(S_WRITE, 0, 0);
        return;
    }
    if (pend.cmd == C_READ && (nf = name_field(4, 0)) != 0) {
        copy_name(name, pend.req + 4, nf);
        if (!dl_strcmp(name, ".tree")) {
            r = tree_step();             /* a folder a tick, as the list */
            if (r == 0)
                return;
            if (r < 0) {
                answer(S_NO_ROOM, 0, 0);
                return;
            }
        }
    }
    switch (pend.cmd) {
    case C_INFO: {
        unsigned largest, total;
        ds_room(&largest, &total);
        dl_memset(body, 0, 28);
        body[0] = PROTO;
        body[1] = 1;                     /* a store, always (no auto-format) */
        body[2] = (u8)(nshort >> 8);     /* ENTRY's: the names under 32 bytes */
        body[3] = (u8)nshort;
        body[4] = (u8)(TL_MAX >> 8);
        body[5] = (u8)TL_MAX;
        dl_wr32(body + 6, DS_END - DS_DATA);
        dl_wr32(body + 10, total / 512);
        dl_wr32(body + 14, largest / 512);
        cat((char *)body + 18, (char *)body + 26, DL_TELOS_VERSION);
        body[26] = (u8)(nix >> 8);       /* protocol 3: every entry, ENTRY2's */
        body[27] = (u8)nix;
        answer(S_OK, body, 28);
        return;
    }
    case C_READ:
        read_named();
        return;
    case C_ENTRY:
    case C_ENTRY2: {
        const struct tl_ent *e;
        const char *b;
        u32 q;
        int nm = pend.cmd == C_ENTRY ? TL_NAME : TL_LONG;
        if (pend.len < 1 || pend.req[0] >= (pend.cmd == C_ENTRY ? nshort : nix)) {
            answer(S_NOT_FOUND, 0, 0);
            return;
        }
        e = &ix[pend.req[0]];
        dl_memset(body, 0, sizeof body);
        body[0] = e->on;
        body[1] = e->state;
        body[2] = e->code;
        dl_wr32(body + 4, e->size);
        dl_wr32(body + 8, e->crc);
        b = base_of(e->rel);
        cat((char *)body + 12, (char *)body + 12 + nm, b);
        for (q = 0; q < TL_TITLE - 1 && b[q] && b + q < b + dl_strlen(b) - 7; q++)
            body[12 + nm + q] = (u8)b[q];   /* the title: the name without .elemod */
        answer(S_OK, body, 12 + nm + TL_TITLE);
        return;
    }
    case C_LINK:
    case C_UNLINK:
    case C_MKDIR:
        if (dl_page_busy()) {
            answer(S_BUSY, 0, 0);
            return;
        }
        dl_lock();
        r = folder_op(pend.cmd);
        dl_unlock();
        answer((u8)r, 0, 0);
        return;
    case C_BEGIN: {
        u32 size;
        int st;
        nf = name_field(9, TL_TITLE);
        if (!nf) {
            answer(S_BAD, 0, 0);
            return;
        }
        size = rd32(pend.req);
        copy_name(name, pend.req + 9, nf);
        st = store_name(name);
        if (!size || (!st && (!ends_elemod(name) || name[0] == '.' || name[0] == ' ' || base_of(name) != name))
            || (st && size > TL_STORE_MAX)) {
            answer(S_BAD, 0, 0);
            return;
        }
        if (up.active)
            up_drop();
        dl_memset(up.rel, 0, sizeof up.rel);
        dl_memset(up.link, 0, sizeof up.link);
        if (st) {                        /* protocol 3: .store or .units back, to <name>.new */
            cat(cat(up.rel, up.rel + sizeof up.rel, name), up.rel + sizeof up.rel, ".new");
        } else {
            k = ix_find(name);
            if (k < 0 && nix >= TL_MAX) {
                answer(S_DIR_FULL, 0, 0);
                return;
            }
            cat(cat(up.rel, up.rel + sizeof up.rel, DL_LIB "/"), up.rel + sizeof up.rel, name);
            if (k < 0 && transfer_link(name, up.link)) {   /* a new entry: its pointer in transfers */
                answer(S_DIR_FULL, 0, 0);
                return;
            }                            /* a same-name entry is replaced, its links kept */
        }
        if (!fits_store(up.rel) || (up.link[0] && !fits_store(up.link))) {   /* a path, or <path>.new
                                                                              * while in use, past the store's */
            answer(S_BAD, 0, 0);
            return;
        }
        {
            unsigned token, at = ds_reserve_in(DS_RES_TELOS, size, &token);
            if (!at) {
                answer(S_NO_ROOM, 0, 0); /* no free run that long (INFO's largest) */
                return;
            }
            dl_lock();
            up.token = token;
            up.size = size;
            up.crc = rd32(pend.req + 4);
            up.run = ~0u;
            up.on = !st && pend.req[8] != 0;
            up.store = (u8)st;
            up.next = 0;
            up.idle = 0;
            up.active = 1;
            dl_unlock();
        }
        answer(S_OK, 0, 0);
        return;
    }
    case C_SET:
    case C_DELETE: {
        int on = pend.cmd == C_SET ? pend.req[0] != 0 : 0, s;
        nf = name_field(pend.cmd == C_SET, 0);
        if (!nf) {
            answer(S_BAD, 0, 0);
            return;
        }
        copy_name(name, pend.req + (pend.cmd == C_SET), nf);
        if (pend.cmd == C_DELETE && pending_name(name)) {   /* protocol 3: a pending .store dropped */
            char path[DL_PATH_MAX];
            path_of(path, name);
            dl_lock();
            s = dl_fs_file_size(path) < 0 ? S_NOT_FOUND : dl_fs_delete(path) ? S_WRITE : S_OK;
            dl_fs_gen++;
            dl_unlock();
            answer((u8)s, 0, 0);
            return;
        }
        k = ix_find(name);
        if (k < 0) {
            answer(S_NOT_FOUND, 0, 0);
            return;
        }
        if (pend.cmd == C_SET) {
            pend.state = P_RUNNING;
            s = set_start(k, on);
            if (s > 0)
                answer((u8)s, 0, 0);
            return;
        }
        if (dl_page_busy()) {
            answer(S_BUSY, 0, 0);
            return;
        }
        if (ix[k].on || held(ix[k].rel)) {
            answer(S_IN_USE, 0, 0);
            return;
        }
        dl_lock();                       /* every pointer, then the entry and its update */
        s = dl_lib_links(ix[k].rel, 0, 1) < 0 ? -1 : dl_lib_drop(ix[k].rel);
        dl_fs_gen++;
        dl_unlock();
        answer(s ? S_WRITE : S_OK, 0, 0);
        return;
    }
    }
    answer(S_BAD, 0, 0);
}

/* an END the UI task finishes: SET on follows when the upload asked for it or the file is in
 * /mods/active (its line takes the new CRC) */
static u8 end_set, end_on;
static char end_rel[DL_NAME_MAX + 1];

void dl_telos_tick(void)
{
    unsigned now = dl_page_now();
    if (out_waiting && !send_now() && ++out_ticks > REPLY_TICKS)
        out_waiting = 0;
    if (up.active && ++up.idle > UPLOAD_IDLE)
        up_drop();                       /* a host that went away: its run back */
    if (restarting) {
        if (!out_waiting && now - restart_tick >= RESTART_TICKS) {
            core_project_keep();
            dl_lock();
            dl_guard_off();
            core_restart();              /* never returns */
        }
        return;
    }
    if (pend.state == P_FREE) {
        if (ix && !dl_telos_busy && now - last_req > INDEX_IDLE)
            ix_free();                   /* resources on demand: the list goes when unused */
        return;
    }
    last_req = now;
    if (pend.job == J_SET) {
        set_step();
        return;
    }
    if (pend.job == J_WIPE) {
        wipe_step();
        return;
    }
    if (end_set) {                       /* END: the file's list entry first */
        int r = ix_step(), k;
        if (!r)
            return;
        end_set = 0;
        k = -1;
        if (r > 0)
            for (k = 0; k < nix && dl_strcmp(ix[k].rel, end_rel); k++)
                ;
        if (k < 0 || k >= nix || (!end_on && !ix[k].on)) {
            answer(S_OK, 0, 0);          /* saved, and not on (or not listed: its name past 63) */
            return;
        }
        pend.state = P_RUNNING;
        r = set_start(k, 1);
        if (r > 0)
            answer((u8)r, 0, 0);
        return;
    }
    switch (pend.cmd) {
    case C_RESTART:
        if (dl_page_busy() || dl_telos_busy) {
            answer(S_BUSY, 0, 0);
            return;
        }
        if (up.active)
            up_drop();
        answer(S_OK, 0, 0);
        restarting = 1;                  /* APPLY & RESTART's, once the reply is out */
        restart_tick = now;
        return;
    case C_FORMAT:
        if (mods_running()) {
            answer(S_RUNNING, 0, 0);     /* "switch the mods off and restart, then FORMAT" */
            return;
        }
        if (dl_page_busy()) {
            answer(S_BUSY, 0, 0);
            return;
        }
        if (up.active)
            up_drop();
        ix_free();
        pend.job = J_WIPE;
        pend.state = P_RUNNING;
        wipe_step();
        return;
    default:
        carry_out();
    }
}

/* ---- the MIDI task ---- */

static u8 req[REQ_MAX];

/* the folders above DL_DIR "/" rel, made when missing (the store keeps no file without its
 * folder), under dl_lock */
static void make_parents(const char *rel)
{
    char path[DL_PATH_MAX];
    u32 k, n = dl_strlen(DL_DIR) + 1;
    path_of(path, rel);
    for (k = n; path[k]; k++)
        if (path[k] == '/') {
            path[k] = 0;
            dl_fs_mkdir(path);           /* fails when it is there: fine */
            path[k] = '/';
        }
}

/* END: the CRC of the bytes written checked, and the run committed as the route commits: over
 * <name>, or over <name>.new when <name> is in use, which the next boot swaps in (boot.c). -> a
 * status, or -1 when the UI task finishes it (SET on, when asked for or the file is in
 * /mods/active). */
static int end_upload(void)
{
    char path[DL_PATH_MAX], nw[DL_PATH_MAX];
    int r, pend;
    dl_lock();
    if (!up.active) {
        dl_unlock();
        return S_NO_UPLOAD;
    }
    if (up.next != up.size) {
        dl_unlock();
        return S_ORDER;
    }
    if (~up.run != up.crc) {
        ds_unreserve(DS_RES_TELOS, up.token);
        up.active = 0;
        dl_unlock();
        return S_CRC;
    }
    make_parents(up.rel);
    if (up.link[0])
        make_parents(up.link);
    path_of(path, up.rel);
    cat(cat(nw, nw + sizeof nw, path), nw + sizeof nw, DL_NEW);
    pend = held(up.rel);
    r = ds_commit_in(DS_RES_TELOS, pend ? nw : path, up.token, up.size);
    if (!r && !pend)
        dl_fs_delete(nw);                /* an update left from before is not the file now */
    if (r)
        ds_unreserve(DS_RES_TELOS, up.token);
    else if (up.link[0] && dl_lib_put(up.link, up.rel))
        r = -1;                          /* saved, but no pointer: the next boot's sweep removes it */
    if (!r && up.store) {                /* protocol 3: a .store or .units the boot can read, else none */
        u8 *raw = dl_alloc(up.size);
        struct ds_state *st = raw && dl_read_file(up.rel, raw, up.size) == (s32)up.size ? ds_decode(raw, up.size) : 0;
        dl_free(raw);
        if (!st) {
            dl_fs_delete(path);
            r = -2;
        }
        ds_state_free(st);
    }
    up.active = 0;
    up.token = 0;
    dl_fs_gen++;
    dl_unlock();
    if (r)
        return r == -2 ? S_BAD : S_WRITE;
    if (up.store) {
        up.store = 0;
        return S_OK;
    }
    if (pend)
        return S_OK;
    dl_memcpy(end_rel, up.rel, sizeof end_rel);
    end_on = up.on;
    return -1;
}

static int telos_in(const unsigned char *msg, int len, unsigned port)
{
    int n;
    u8 cmd, seq, st = S_OK, body[4];
    if (len < 7 || msg[0] != HDR[0] || msg[1] != HDR[1] || msg[2] != HDR[2] || msg[3] != HDR[3])
        return 0;
    if (port != PORT_USB)
        return 0;                        /* replies go over USB only: DIN's is stock's */
    if (msg[len - 1] != 0xF7)
        return 1;
    cmd = msg[4];
    seq = msg[5];
    if (pend.state != P_FREE || restarting) {
        reply(cmd, seq, S_BUSY, 0, 0, port);
        return 1;
    }
    n = unpack7(msg + 6, len - 7, req, REQ_MAX);
    if (n < 0) {
        reply(cmd, seq, S_BAD, 0, 0, port);
        return 1;
    }
    switch (cmd) {
    case C_DATA: {
        u32 off, k;
        if (n < 5) {
            st = S_BAD;
            break;
        }
        off = rd32(req);
        k = (u32)n - 4;
        dl_lock();
        if (!up.active)
            st = S_NO_UPLOAD;
        else if (off != up.next || off % CHUNK || k > CHUNK || off + k > up.size
                 || (k < CHUNK && off + k != up.size))
            st = S_ORDER;
        else {
            const u8 *src = req + 4;
            if (k < CHUNK) {             /* the last sector: zero-padded, whole */
                dl_memset(sec, 0, sizeof sec);
                dl_memcpy(sec, req + 4, k);
                src = sec;
            }
            if (ds_put(DS_RES_TELOS, up.token, off / CHUNK, src))
                st = S_WRITE;
            else {
                up.run = dl_crc32_add(up.run, req + 4, k);
                up.next = off + k;
                up.idle = 0;
            }
        }
        dl_unlock();
        if (st)
            break;
        dl_wr32(body, off + k);
        reply(cmd, seq, S_OK, body, 4, port);
        return 1;
    }
    case C_END: {
        int r = end_upload();
        if (r >= 0) {
            st = (u8)r;
            break;
        }
        pend.cmd = cmd;                  /* SET on follows in the UI task, which answers */
        pend.seq = seq;
        pend.port = port;
        pend.len = 0;
        pend.job = J_NONE;
        end_set = 1;
        pend.state = P_QUEUED;
        return 1;
    }
    case C_ABORT:
        up_drop();
        break;
    case C_INFO: case C_ENTRY: case C_BEGIN: case C_SET: case C_DELETE: case C_RESTART: case C_FORMAT:
    case C_READ: case C_LINK: case C_UNLINK: case C_MKDIR: case C_ENTRY2:
        if (n > (int)sizeof pend.req)
            n = sizeof pend.req;
        dl_memcpy(pend.req, req, (u32)n);
        pend.len = n;
        pend.cmd = cmd;
        pend.seq = seq;
        pend.port = port;
        pend.job = J_NONE;
        pend.state = P_QUEUED;           /* the UI task's next tick carries it out */
        return 1;
    default:
        st = S_BAD;
    }
    reply(cmd, seq, st, 0, 0, port);
    return 1;
}

/* ev_sysex_in (std1, core-a4mk2's std_sysex_in): MIDI task; nonzero takes the message */
int dl_telos_sysex(const unsigned char *msg, unsigned len, unsigned port)
{
    return telos_in(msg, (int)len, port);
}
