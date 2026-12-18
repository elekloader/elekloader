/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader (Analog Rytm MKII, OS 1.74): the MODS page (README, "The MODS page").
 *
 * A MODS row at the bottom of SETTINGS > GLOBAL (ev_settings, core_additem) opens stock's
 * two-pane file view, the one SAMPLES uses, on the folders and .elemod files in DL_DIR, one
 * folder at a time to DL_DEPTH deep. It works like SAMPLES (decided 2026-11-07): [YES] opens a
 * folder or ticks a file, RIGHT opens the action panel, and LOAD TO BUILD saves exactly the
 * ticked files, from every folder, as the build. LEFT opens VIEW BUILD / VIEW +DRIVE,
 * which switches the list to the build. Every change runs the boot linker's own pass 1,
 * checks and layout on the new set (dl_check, dlink.c) against core_desc: a set that would
 * load whole is written to DL_DIR/active for the next boot, one that wouldn't is never saved
 * and a box says why. The page never loads or unloads code: APPLY & RESTART, in the build
 * list's action panel while the saved set differs from the running one, keeps the working
 * project (core_project_keep) and reboots the unit (core_restart), so the next boot loads it.
 *
 * Everything here runs in the UI task. The route runs in the SysEx tasks: the page takes
 * the staging buffer only while it reads one file (the background check of the listed files,
 * one at a time while the page shows, and the files of a change), and not while a read of a file is open (dl_staging_take_idle), since stock streams a read
 * out of the buffer after the fill; a read that hasn't moved for READ_STALL ticks was left
 * by its client and doesn't count. The route answers "busy" while the page holds it, and
 * every ekFS call is made under dl_lock. All addresses are OS 1.74's (README, "Firmware
 * calls"). */

#include "dl.h"
#include "fs.h"
#include "park.h"
#include "skip.h"
#include "lib.h"
#include "proj.h"
#include "win.h"
#include <analog-rytm-mk2/system.h>

/* stock's menus (core-ar2 README; trace 2, section 1) */
#define NEW ((void *(*)(unsigned))0x40082a40)
#define ITEM_CTOR ((void (*)(void *, void *, void *, void *, void *, int, int))0x40072fbc)
#define MENU_ADD ((void (*)(void *, void *))0x400727f2)
#define FN_MGR 0x4019411au               /* std::function's manager for a plain pointer */
#define VIEW_SP 0x4007762cu              /* (parent, view + 0x38) -> %a0: shared_ptr<View> */
#define PUSH ((void (*)(void *, void *))0x40077a16)   /* (parent, &shared_ptr): show it */
#define SP_RELEASE ((void (*)(void *))0x40170bd8)     /* (&ctrl) */
#define STR_NEW ((void (*)(void *, const char *, void *))0x401bcff0)
#define STR_DEL ((void (*)(void *))0x401bb540)
/* printf-style text: (canvas, font, x, y, align 0 left, box 0 none, clear-as-wide-as, fmt, ...) */
#define TEXT ((void (*)(void *, unsigned, int, int, int, int, const char *, const char *, ...))0x4007154c)

extern char core_desc[];
extern void core_additem(void *menu, const void *row);
extern void dl_mods_label(void), dl_page_label(void), dl_mods_icon(void);   /* page.s */
extern void dl_call_a0(unsigned fn, void *res, void *a, unsigned b);   /* route.s */

#define READ_STALL 600                   /* ev_ticks (30 s) a read may stand still and count */
#define LINE_MAX (DL_NAME_MAX + 10)      /* an /mods/active line: path, space, 8 digits, \n */

/* Folders (decided 2026-11-08): the file list shows one folder of DL_DIR at a time, as SAMPLES
 * does, up to DL_DEPTH folders deep: "..", then its folders, then its .elemod files. YES on a
 * folder opens it, YES on ".." goes up with the cursor back on the folder just left. A file is
 * known by its path below DL_DIR ("drums/kicks/x.elemod"), the name /mods/active keeps. Unlike
 * SAMPLES the ticks stay when the folder changes (decided 2026-11-08): they are the build, and a
 * build takes mods from any folder. So the page keeps the ticks itself, one flag a file (pick),
 * and stock's tick vector only mirrors the open folder's. */

struct file {                            /* a mod the page knows: ticked, saved, loaded, or listed */
    char name[DL_NAME_MAX + 1];          /* its library entry (".lib/x.elemod", lib.h), the name
                                          * /mods/active keeps; a file not yet in the library: its path */
    u32 crc, size;
    u8 pick;                             /* ticked */
    u8 on;                               /* in the saved set */
    u8 keep, was;                        /* a new set's files, and the old one's (a save) */
    u8 here;                             /* in the open folder */
    u8 file_code;                        /* a refusal of the file itself (pass 1), or 0 */
    u8 boot;                             /* its boot record: DL_ST_*, or DL_ST_NONE */
    u8 boot_code;
    u16 boot_arg;                        /* the boot record's number (NO ROOM's KB, FULL's spare) */
    u8 checked;                          /* read and checked (crc, id, ver, file_code known) */
    u8 held;                             /* loaded with its payload in the table: in use (skip.h) */
    u8 pending;                          /* ... with an update waiting as <name>.new */
    u8 big;                              /* larger than the live stage but not the +Drive area:
                                          * read for its size and CRC, and its pass 1 and layout
                                          * left to the next boot (STAGE.md) */
    char id[DL_ID_MAX];
    char ver[DL_VER_MAX];
    char detail[32];                     /* the file's refusal's name argument */
    char boot_detail[32];                /* the boot record's */
};

enum { R_UP, R_DIR, R_FILE };
struct lrow {                            /* a row of the open folder */
    u8 kind;
    u16 sel;                             /* a folder: its ticked files, at any depth below it */
    int f;                               /* a file: its index in files */
    char name[DL_SEG_MAX + 1];           /* a folder's or a pointer's file name */
};

/* The pointers below DL_DIR (lib.h), every folder's, read with the open folder's listing: the open
 * folder's rows, a folder row's count of ticked mods below it, and INFO's folder (LIBRARY.md). A
 * mod can sit in several folders; its tick is one, the mod's. */
struct ptr {
    char rel[DL_NAME_MAX + 1];           /* the pointer's path below DL_DIR */
    char ent[DL_NAME_MAX + 1];           /* its entry (rel itself for a file not yet in the library) */
    int f;                               /* its mod in files, or -1 */
};
static struct ptr *ptrs;
static int nptrs, ptrcap;

/* The list grows like SAMPLES' (decided 2026-11-07): the arrays come from the heap when the page
 * reads a folder, sized to what it keeps (the ticked, saved and loaded files) and the folder's
 * entries, and go back at the next read. A save's set (choice .. cdet) is taken for the save
 * alone. */
static struct file *files;
static int nfiles, fcap;
static struct lrow *lrows;
static int nlrows;
static int *build_rows, nbuild;
static int *sel;
static char cwd[DL_NAME_MAX + 1];        /* the open folder below DL_DIR ("" DL_DIR itself) */
static int depth;                        /* its folders below DL_DIR */
static struct dl_choice *choice;         /* a save's set, from the heap while it runs */
static struct dl_status *cst;
static char (*cdet)[32];
static char label[48];

/* TELOS's SysEx (telos.c): its writes of /mods/active, and its SET's check, which the page's checks
 * wait for */
extern volatile unsigned dl_active_gen;
extern volatile u8 dl_telos_busy;
static unsigned seen_agen;

/* Saved data (PAGE.md, "Saved data"): the mods /mods/.store keeps fields, lock codes or CCs of,
 * read when the page opens and after FORGET DATA. A build row of such a mod has "* " before its
 * KEEP, ADD, DROP or "!" (decided 2026-11-18, the A4's, in place of PARK rows). The parked ones
 * (fields no chosen mod declares any more) are parks; the build list shows those of mods not on
 * it after the build's rows (prows, made with the list's rows in page_rows, so stock's row
 * count never changes under it), and FORGET DATA drops a ticked row's parked data. */
static struct dl_park *parks;
static int npark;
static u8 *forgetting;                   /* FORGET DATA's marks, one a parked mod */
static int *prows, nprow;                /* the parks with a row of their own, after the build's */
static u8 *stored;                       /* a copy of .store's bytes, for "* " */
static s32 nstored;
static u8 *store_raw, *store_out;        /* FORGET DATA's read of .store and its rewrite */
static s32 store_len;

/* The file being read, a stretch a tick (read_step): the staging buffer is the page's from its
 * open until the caller has checked what it read and given the buffer back. */
static struct dl_reader rd;
static const char *rd_name;              /* whose read: a file's or a save line's name */
static u8 reading;
static s32 rd_len;                       /* at a read's end: its bytes, or -1 missing, -2 too big, -3 */
static u32 rd_crc;

/* a read given up (its file, its line or the page gone): the buffer back */
static void read_stop(void)
{
    if (!reading)
        return;
    dl_lock();
    dl_read_close(&rd);
    dl_unlock();
    dl_staging_give();
    reading = 0;
}

static void set_free(void)
{
    read_stop();
    dl_free(choice);
    dl_free(cst);
    dl_free(cdet);
    dl_free(store_raw);
    dl_free(store_out);
    choice = 0;
    cst = 0;
    cdet = 0;
    store_raw = store_out = 0;
}

/* MOVE (decision 2, 2026-11-30): the ticked mods' pointers in the open folder, taken by MOVE, go to
 * the folder MOVE HERE is chosen in; only pointers move, the library stays as it is (LIBRARY.md) */
static char (*moving)[DL_NAME_MAX + 1];
static int nmoving;
static char moving_from[DL_NAME_MAX + 1];

static void move_stop(void)
{
    dl_free(moving);
    moving = 0;
    nmoving = 0;
}

static void page_free(void)
{
    move_stop();
    dl_free(ptrs);
    ptrs = 0;
    nptrs = ptrcap = 0;
    dl_free(files);
    dl_free(lrows);
    dl_free(build_rows);
    dl_free(sel);
    dl_free(parks);
    dl_free(forgetting);
    dl_free(prows);
    dl_free(stored);
    files = 0;
    lrows = 0;
    build_rows = sel = 0;
    parks = 0;
    forgetting = 0;
    prows = 0;
    stored = 0;
    nfiles = fcap = nlrows = nbuild = npark = nprow = 0;
    nstored = 0;
    set_free();
}

static u8 redraw;                        /* ask the next ev_tick for a frame */
static volatile u32 ticks, drawn_at;     /* the page's rows were drawn at this tick */
static int next_check;                   /* the next row the background checks (check_next) */
static volatile u32 last_input;          /* the tick of the last key or encoder event */
static unsigned held[2];                 /* our shared_ptr to the page's view: it outlives a close */

/* ---- text ---- */

static char *cat(char *at, char *end, const char *s)
{
    while (*s && at < end - 1)
        *at++ = *s++;
    *at = 0;
    return at;
}

static char *num(char *at, char *end, u32 v)
{
    char t[12];
    int i = 0;
    do
        t[i++] = (char)('0' + v % 10);
    while ((v /= 10) && i < 11);
    while (i && at < end - 1)
        *at++ = t[--i];
    *at = 0;
    return at;
}

static char *hex8(char *at, char *end, u32 v)
{
    int i;
    for (i = 28; i >= 0 && at < end - 1; i -= 4)
        *at++ = "0123456789abcdef"[(v >> i) & 15];
    *at = 0;
    return at;
}

static void copy_str(char *d, const char *s, u32 max)
{
    u32 i;
    for (i = 0; i < max - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

static int ends_elemod(const char *s)
{
    u32 n = dl_strlen(s);
    return n > 7 && !dl_strcmp(s + n - 7, ".elemod");
}

/* the last part of a path: its file name */
static const char *base_of(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

/* A status record's id is the mod's own once pass 1 has read it; before that (a file missing,
 * too big or not JSON) dlink.c's begin_line leaves the first DL_ID_MAX - 1 bytes of the file's
 * path there. -> 1 when `id` is the mod's id. */
static int real_id(const char *id, const char *path)
{
    u32 i;
    if (!id[0])
        return 0;
    for (i = 0; i < DL_ID_MAX - 1 && path[i]; i++)
        if (id[i] != path[i])
            return 1;
    return id[i] != 0;
}

/* a file's name as the rows show it: without its folders and without ".elemod" (decided
 * 2026-11-09: "syntakt-art-0.1") */
static char *bare_name(char *at, char *end, const char *path)
{
    const char *b = base_of(path);
    u32 n = dl_strlen(b);
    if (ends_elemod(b))
        n -= 7;
    while (n-- && at < end - 1)
        *at++ = *b++;
    *at = 0;
    return at;
}

/* `p` lies below the folder `dir` (a path below DL_DIR, "" DL_DIR itself) */
static int below(const char *p, const char *dir)
{
    if (!*dir)
        return 1;
    while (*dir && *dir == *p)
        dir++, p++;
    return !*dir && *p == '/';
}

/* rel "/" name into out (DL_NAME_MAX + 1 bytes). -> 0 when it doesn't fit. */
static int join(char *out, const char *rel, const char *name)
{
    u32 a = dl_strlen(rel), b = dl_strlen(name);
    if (a + (a ? 1 : 0) + b > DL_NAME_MAX)
        return 0;
    dl_memcpy(out, rel, a);
    if (a)
        out[a++] = '/';
    dl_memcpy(out + a, name, b + 1);
    return 1;
}

/* a refusal (the codes: dl.h). Stock's message box splits its text at newlines (0x400764cc)
 * and is as wide as its widest line;
 * about 32 characters fit the screen (DL6B, r-47b821), so a longer reason puts its detail on
 * a line of its own (decided 2026-11-07: multiple lines are fine) */
#define BOX_LINE 30

/* the next word of `s` (to a space or its end) into [at, end) -> past it and its space */
static const char *word(const char *s, char *at, char *end)
{
    while (*s && *s != ' ' && at < end - 1)
        *at++ = *s++;
    *at = 0;
    while (*s && *s != ' ')
        s++;
    return *s ? s + 1 : s;
}

/* DL_R_STORE's second line from its detail "WHAT NEED HAVE" (decided 2026-11-10 with the
 * storage loader): "sound: 62 of 56 bits", "codes: 3 of 1 free", "core_handles: 3 of 2 spare"; a field's
 * "offset" on bits it can't have (WHAT "offset", NEED the bits): "offset: 4 bits taken" */
static void store_line(char *at, char *end, const char *d)
{
    char what[32], need[12], have[12];
    int i, scope = 0;
    d = word(word(word(d, what, what + sizeof what), need, need + sizeof need), have, have + sizeof have);
    for (i = 0; i < DL_STORE_SCOPES; i++)
        scope |= !dl_strcmp(what, dl_store_scopes[i]);
    if (!dl_strcmp(what, "offset")) {
        cat(cat(cat(at, end, "offset: "), end, need), end, " bits taken");
        return;
    }
    at = cat(cat(cat(cat(cat(cat(at, end, what), end, ": "), end, need), end, " of "), end, have), end,
             scope ? " bits" : !dl_strcmp(what, "codes") ? " free" : " spare");
    (void)at;
}

/* DL_R_CLASH's text from its arg (kind << 8 | line) and detail ("400a005e" and, for a flashed
 * site, the flashed module's name): "SITE 0x400a005e" then who has it. The other +Drive mod is
 * named from the set's records (set, nset: the boot's or the save's). */
static void site_line(char *at, char *end, u32 arg, const char *d, const struct dl_status *set, u32 nset)
{
    char addr[12];
    u32 kind = arg >> 8, line = arg & 0xff;
    d = word(d, addr, addr + sizeof addr);
    at = cat(cat(cat(at, end, " 0x"), end, addr), end, "\n");
    if (kind == DL_SITE_CORE)
        cat(cat(at, end, "TAKEN BY "), end, *d ? d : "THE BUILD");
    else if (kind == DL_SITE_MOD) {
        char id[DL_ID_MAX];
        if (set && line < nset && set[line].id[0])
            copy_str(id, set[line].id, sizeof id);
        else
            copy_str(id, "ANOTHER MOD", sizeof id);
        cat(cat(at, end, "TAKEN BY "), end, id);
    } else if (kind == DL_SITE_PRELINK)
        cat(at, end, "IN A PRE-LINK RANGE");
    else if (kind == DL_SITE_STOCK)
        cat(at, end, "NOT STOCK BYTES");
    else
        cat(at, end, "REFUSED");
}

/* a refusal into [at, end); `line` is where its line starts in the same buffer; set and nset are
 * the set's records (a site's other mod) */
static void reason_line(const char *line, char *at, char *end, int code, u32 arg, const char *d,
                        const struct dl_status *set, u32 nset)
{
    static const char *const what[] = {
        "", "FILE MISSING", "FILE CHANGED", "TOO BIG", "BAD FILE", "NOT FORMAT 2",
        "OTHER DEVICE/OS", "CAN'T USE", "SAME ID AS", "NEEDS CORE", "NEEDS", "CONFLICTS",
        "EXPORT TAKEN", "CLAIMED", "NOT FOUND", "TABLE", "FULL", "NO ROOM", "OUT OF RANGE",
        "TOO MANY NAMES", "OVER 256 MODS",
        /* 21 to 28: TELOS's (DL_SITES, DL_REGIONS), which this loader doesn't build with */
        "REFUSED", "REFUSED", "REFUSED", "REFUSED", "REFUSED", "REFUSED", "REFUSED", "REFUSED",
        "NO STORAGE ROOM", "SITE", "EVENT NOT MAPPED", "KNOB IDS", "PAYLOAD TABLE FULL"};
    at = cat(at, end, code < (int)(sizeof what / sizeof what[0]) ? what[code] : "REFUSED");
    if (code == DL_R_STORE) {            /* always on two lines: the detail is the whole of it */
        store_line(cat(at, end, "\n"), end, d ? d : "");
        return;
    }
    if (code == DL_R_CLASH) {
        site_line(at, end, arg, d ? d : "", set, nset);
        return;
    }
    if (code == DL_R_ROOM) {
        at = cat(at, end, " +");
        at = num(at, end, arg);
        cat(at, end, "K");
        return;
    }
    if (d && d[0]) {
        u32 tail = dl_strlen(d) + (code == DL_R_FULL ? 12 : 0);
        at = cat(at, end, (u32)(at - line) + 1 + tail > BOX_LINE ? "\n" : " ");
        at = cat(at, end, d);
    }
    if (code == DL_R_FULL) {             /* "FULL ev_x (0 SPARE)" */
        at = num(cat(at, end, " ("), end, arg);
        cat(at, end, " SPARE)");
    }
}

static void reason(char *at, char *end, int code, u32 arg, const char *d, const struct dl_status *set,
                   u32 nset)
{
    reason_line(at, at, end, code, arg, d, set, nset);
}

/* ---- files ---- */

static void path_of(char *out, const char *name)
{
    char *end = out + DL_PATH_MAX;
    cat(cat(out, end, DL_DIR "/"), end, name);
}

/* DL_DIR/active, from files[].on. -> 0, or < 0 when it wasn't written. */
static int save_active(void)
{
    char *text, *end, *at, tmp[DL_PATH_MAX], path[DL_PATH_MAX];
    dl_file f;
    int i, r, on = 0;
    u32 n;
    for (i = 0; i < nfiles; i++)
        on += files[i].on;
    n = 64 + (u32)on * LINE_MAX;
    text = dl_alloc(n);
    if (!text)
        return -1;
    end = text + n;
    at = text;
    at = cat(at, end, "# chosen on the unit's MODS page\n");
    for (i = 0; i < nfiles; i++)
        if (files[i].on) {
            at = cat(at, end, files[i].name);
            at = cat(at, end, " ");
            at = hex8(at, end, files[i].crc);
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
    } else {
        dl_fs_delete(tmp);
    }
    dl_active_gen++;                     /* TELOS's list (telos.c) reads it again */
    seen_agen = dl_active_gen;           /* ... and the page has it */
    dl_unlock();
    dl_free(text);
    return r;
}

/* a loaded file's payload marks (skip.h), under dl_lock: in use, and an update pending for
 * one in use (one size read each, for the files in use alone, never for every listed file) */
static void pay_marks(struct file *r)
{
    char path[DL_PATH_MAX + 4];
    u32 k;
    r->held = r->pending = 0;
    if (r->boot != DL_ST_LOADED)
        return;
    path_of(path, r->name);
    r->held = (u8)dl_payload_held(path, 0);
    if (!r->held)
        return;
    k = dl_strlen(path);
    copy_str(path + k, DL_NEW, sizeof DL_NEW);
    r->pending = dl_fs_file_size(path) >= 0;
}

/* the boot linker's record of a file: the line of the boot's set that named its path */
static void boot_record(struct file *r)
{
    u32 i;
    r->boot = DL_ST_NONE;
    for (i = 0; i < dl_status_n && i < DL_MAX_MODS; i++)
        if (!dl_strcmp(dl_boot_choice[i].name, r->name)) {
            r->boot = dl_status[i].state;
            r->boot_code = dl_status[i].code;
            r->boot_arg = dl_status[i].arg;
            copy_str(r->boot_detail, dl_detail[i], sizeof r->boot_detail);
            if (!r->id[0] && real_id(dl_status[i].id, r->name))   /* the build list's label from */
                copy_str(r->id, dl_status[i].id, sizeof r->id);    /* the page's opening on */
            return;
        }
}

static int find_file(const char *path)
{
    int i;
    for (i = 0; i < nfiles; i++)
        if (!dl_strcmp(files[i].name, path))
            return i;
    return -1;
}

static int npicks(void)
{
    int i, n = 0;
    for (i = 0; i < nfiles; i++)
        n += files[i].pick;
    return n;
}

/* each folder row's count of ticked files below it */
static void count_sel(void)
{
    int i, k, j;
    char p[DL_NAME_MAX + 1];
    for (i = 0; i < nlrows; i++) {
        struct lrow *l = &lrows[i];
        if (l->kind != R_DIR)
            continue;
        l->sel = 0;
        if (!join(p, cwd, l->name))
            continue;
        for (k = 0; k < nptrs; k++) {    /* each ticked mod once, whatever its pointers below */
            int f = ptrs[k].f;
            if (f < 0 || !files[f].pick || !below(ptrs[k].rel, p))
                continue;
            for (j = 0; j < k && !(ptrs[j].f == f && below(ptrs[j].rel, p)); j++)
                ;
            l->sel += j == k;
        }
    }
}

/* ---- the pointers (struct ptr): every folder's .elemod files, listed with their sizes (no open;
 * a pointer naming another entry than its own name is read) ---- */

static int ptr_add(const char *rel, const struct dl_ent *e)
{
    struct ptr *p;
    if (nptrs >= ptrcap) {
        int cap = ptrcap ? 2 * ptrcap : 16;
        struct ptr *n = dl_alloc((u32)cap * sizeof *n);
        if (!n)
            return -2;
        if (ptrs)
            dl_memcpy(n, ptrs, (u32)nptrs * sizeof *n);
        dl_free(ptrs);
        ptrs = n;
        ptrcap = cap;
    }
    p = &ptrs[nptrs++];
    copy_str(p->rel, rel, sizeof p->rel);
    dl_lib_entry(rel, e->size, p->ent);
    p->f = -1;
    return 0;
}

/* rel's .elemod files and, to DL_DEPTH, its folders' (the library and dot names left out), under
 * dl_lock. -> 0, -2 no memory */
static int ptr_walk(const char *rel, int d)
{
    struct dl_ent *ents;
    char sub[DL_NAME_MAX + 1];
    int n, i, r = 0;
    n = dl_list_dir(rel, 0, 0);
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents)
        return -2;
    n = dl_list_dir(rel, ents, n);
    for (i = 0; i < n && !r; i++) {
        if (ents[i].name[0] == '.' || ents[i].name[0] == ' ' || !join(sub, rel, ents[i].name))
            continue;
        if (!ents[i].dir && ends_elemod(ents[i].name))
            r = ptr_add(sub, &ents[i]);
        else if (ents[i].dir && d < DL_DEPTH)
            r = ptr_walk(sub, d + 1);
    }
    dl_free(ents);
    return r;
}

static int find_ptr(const char *rel)
{
    int i;
    for (i = 0; i < nptrs; i++)
        if (!dl_strcmp(ptrs[i].rel, rel))
            return i;
    return -1;
}

static void build_list(void);

/* Read the open folder's listing (cwd): its folders and .elemod files, without opening any file
 * (decided 2026-11-07: opening the page with many large files held the key path and USB for
 * seconds, T178; T230, 2026-11-09: opening each of 257 files for its size alone, on the unit's
 * card, held the UI task long enough that the first DOWN after YES was refused). Each file is
 * read later, one at a time (inspect), which learns its size. The files the page keeps
 * across folders (ticked, saved, loaded at boot) stay with what is known of them. -> 0, -2 no
 * memory (nothing changed). The arrays are new, so the build list (build_rows) is made again
 * here, for every caller (a folder opened or left, a change over USB, a delete). */
static int read_folder(void)
{
    int i, n, kept = 0, k;
    struct dl_ent *ents;
    struct file *nf;
    struct lrow *nl;
    int *nb, *ns;
    char p[DL_NAME_MAX + 1];
    read_stop();                         /* the rows' names go */
    dl_lock();
    nptrs = 0;
    if (ptr_walk("", 0)) {
        nptrs = 0;
        dl_unlock();
        return -2;
    }
    n = dl_list_dir(cwd, 0, 0);
    if (n < 0)
        n = 0;
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents) {
        dl_unlock();
        return -2;
    }
    n = dl_list_dir(cwd, ents, n);
    if (n < 0)
        n = 0;
    for (i = 0; i < nfiles; i++)
        kept += files[i].pick || files[i].on || files[i].boot == DL_ST_LOADED;
    k = kept + n > 0 ? kept + n : 1;
    nf = dl_alloc((u32)k * sizeof *nf);
    nl = dl_alloc((u32)(n + 1) * sizeof *nl);
    nb = dl_alloc((u32)k * sizeof *nb);
    ns = dl_alloc((u32)k * sizeof *ns);
    if (!nf || !nl || !nb || !ns) {
        dl_unlock();
        dl_free(ents);
        dl_free(nf);
        dl_free(nl);
        dl_free(nb);
        dl_free(ns);
        return -2;
    }
    for (i = 0, kept = 0; i < nfiles; i++)
        if (files[i].pick || files[i].on || files[i].boot == DL_ST_LOADED) {
            dl_memcpy(&nf[kept], &files[i], sizeof *nf);
            nf[kept++].here = 0;
        }
    dl_free(files);
    dl_free(lrows);
    dl_free(build_rows);
    dl_free(sel);
    files = nf;
    nfiles = kept;
    fcap = k;
    lrows = nl;
    build_rows = nb;
    sel = ns;
    nlrows = 0;
    if (depth)                           /* "..", as stock's folders have it */
        lrows[nlrows++].kind = R_UP;
    for (i = 0; i < n; i++)              /* the folders, to DL_DEPTH below DL_DIR */
        if (ents[i].dir && depth < DL_DEPTH && ents[i].name[0] != '.' && ents[i].name[0] != ' ' &&
            join(p, cwd, ents[i].name)) {
            lrows[nlrows].kind = R_DIR;
            copy_str(lrows[nlrows++].name, ents[i].name, DL_SEG_MAX + 1);
        }
    for (i = 0; i < n; i++) {            /* then the .elemod files: pointers, each its mod's row */
        struct file *r;
        int f, q;
        if (ents[i].dir || !ends_elemod(ents[i].name) || ents[i].name[0] == ' ' || !join(p, cwd, ents[i].name))
            continue;
        if ((q = find_ptr(p)) >= 0)
            copy_str(p, ptrs[q].ent, sizeof p);
        f = find_file(p);
        if (f < 0) {
            if (nfiles >= fcap)
                break;
            f = nfiles++;
            r = &files[f];
            dl_memset(r, 0, sizeof *r);
            copy_str(r->name, p, sizeof r->name);
            boot_record(r);              /* its size, a file gone or one past the staging buffer:
                                          * the background check's read (inspect) */
        }
        files[f].here = 1;
        lrows[nlrows].kind = R_FILE;
        copy_str(lrows[nlrows].name, ents[i].name, DL_SEG_MAX + 1);
        lrows[nlrows++].f = f;
    }
    for (i = 0; i < nptrs; i++)
        ptrs[i].f = find_file(ptrs[i].ent);
    for (i = 0; i < nfiles; i++)         /* an upload over USB may have left an update since */
        pay_marks(&files[i]);
    dl_unlock();
    dl_free(ents);
    count_sel();
    build_list();                        /* build_rows is new (zeroed): left as it is, every build row
                                          * read files[0] (the FCR emulator run, 2026-11-09: VIEW BUILD
                                          * after a folder change drew one mod three times) */
    next_check = 0;
    return 0;
}

/* The parked mods from raw (/mods/.store's bytes, len of them), into parks; none for a missing
 * or bad file (the boot then places afresh, so nothing is parked). -> 0, -2 no memory. */
static int parks_from(const u8 *raw, s32 len)
{
    int n = len > 0 ? dl_park_list(raw, (u32)len, 0, 0) : 0;
    dl_free(parks);
    dl_free(forgetting);
    dl_free(prows);
    dl_free(stored);
    parks = 0;
    forgetting = 0;
    prows = 0;
    stored = 0;
    npark = nprow = 0;
    nstored = 0;
    if (len > 0) {
        if (!(stored = dl_alloc((u32)len)))
            return -2;
        dl_memcpy(stored, raw, (u32)len);
        nstored = len;
    }
    if (n <= 0)
        return 0;
    parks = dl_alloc((u32)n * sizeof *parks);
    forgetting = dl_alloc((u32)n);
    prows = dl_alloc((u32)n * sizeof *prows);
    if (!parks || !forgetting || !prows)
        return -2;
    npark = dl_park_list(raw, (u32)len, parks, n);
    if (npark < 0)
        npark = 0;
    return 0;
}

/* DL_DIR/.store whole into a new heap buffer (*raw) -> its length, or < 0 (none: missing, or no
 * memory, -2). Under dl_lock. */
static s32 read_store(u8 **raw)
{
    char path[DL_PATH_MAX];
    s32 size, len;
    *raw = 0;
    path_of(path, DL_STORE_NAME);
    size = dl_fs_file_size(path);
    if (size <= 0)
        return -1;
    *raw = dl_alloc((u32)size);
    if (!*raw)
        return -2;
    len = dl_read_file(DL_STORE_NAME, *raw, (u32)size);
    if (len < 0) {
        dl_free(*raw);
        *raw = 0;
    }
    return len;
}

/* Opening the page: the saved set from DL_DIR/active (ticked: the ticks start as the build), the
 * mods the last boot loaded, then DL_DIR's listing. -> 0, -2 no memory. */
static int scan(void)
{
    int i, k, m = 0, n = 0;
    s32 len = 0, size;
    char *text = 0, path[DL_PATH_MAX];
    struct dl_choice *set = 0;
    page_free();
    cwd[0] = 0;
    depth = 0;
    dl_lock();
    path_of(path, "active");
    size = dl_fs_file_size(path);
    if (size > 0 && (text = dl_alloc((u32)size + 1)) != 0)
        len = dl_read_file("active", (u8 *)text, (u32)size);
    dl_unlock();
    m = len > 0 ? dl_parse_active(text, (u32)len, 0) : 0;
    if (m > 0 && (set = dl_alloc((u32)m * sizeof *set)) != 0)
        dl_parse_active(text, (u32)len, set);
    else
        m = 0;
    dl_free(text);
    for (i = 0; i < (int)dl_status_n && i < DL_MAX_MODS && dl_boot_choice; i++)
        n++;
    files = dl_alloc((u32)(m + n > 0 ? m + n : 1) * sizeof *files);
    if (!files) {
        dl_free(set);
        return -2;
    }
    fcap = m + n;
    for (k = 0; k < m; k++)              /* a changed file stays ticked: its new CRC goes into the next save */
        if (find_file(set[k].name) < 0) {
            struct file *r = &files[nfiles++];
            copy_str(r->name, set[k].name, sizeof r->name);
            r->pick = r->on = 1;
        }
    dl_free(set);
    for (i = 0; i < n; i++)              /* DROP rows: loaded now, gone after the next boot */
        if (dl_status[i].state == DL_ST_LOADED && find_file(dl_boot_choice[i].name) < 0) {
            struct file *r = &files[nfiles++];
            copy_str(r->name, dl_boot_choice[i].name, sizeof r->name);
        }
    for (i = 0; i < nfiles; i++)
        boot_record(&files[i]);
    {
        u8 *raw;
        s32 slen;
        dl_lock();
        slen = read_store(&raw);
        dl_unlock();
        k = slen == -2 || parks_from(raw, slen);
        dl_free(raw);
        if (k) {
            page_free();
            return -2;
        }
    }
    if (read_folder()) {
        page_free();
        return -2;
    }
    return 0;
}

/* One stretch (32 KB) of name's read, from its open: one a tick, so no tick blocks the UI task
 * in a whole file's read. Whole-file reads every 2 ticks let stock's UI event queue grow (about
 * 40 events a second with 481 KB files); past 16 queued, analoghealth refuses a remote key as busy,
 * the refused key never reaches ev_key to start the QUIET pause, and after 2 s it expires
 * (emulator, 2026-11-08: a key 1.8 s into the check of 18 files of 481 KB; a stretch a tick
 * kept the queue at 8 or under). A read of another name first gives up the one
 * running. -> 1 more to read, 0 read (rd_len, rd_crc; the caller holds the staging buffer and
 * gives it back after its check), -1 busy (the buffer is the route's). */
static int read_step(const char *name)
{
    int res;
    if (reading && rd_name != name)
        read_stop();
    if (!reading) {
        if (!dl_staging_take_idle(ticks, READ_STALL))
            return -1;
        dl_lock();
        res = dl_read_open(&rd, name);
        dl_unlock();
        if (res < 0) {
            rd_len = -1;
            rd_crc = 0;
            return 0;
        }
        reading = 1;
        rd_name = name;
    }
    dl_lock();
    res = dl_read_more(&rd, dl_stage_at, dl_stage_len);
    dl_unlock();
    if (!res)
        return 1;
    reading = 0;
    rd_len = res == 1 ? (s32)rd.st.got : res;
    rd_crc = ~rd.st.crc;                 /* -2 too: the reader read it to its end; the staged
                                          * file's CRC (payload hex skipped), as /mods/active's */
    return 0;
}

/* A file of n bytes the boot reads into the +Drive area itself (dl.h, dl_stage_top): pass 1
 * takes it when it is no larger than the area. */
static int fits_area(u32 n)
{
    u32 lo, hi;
    return dl_stage_top && dl_area((u32)core_desc, &lo, &hi) == 0 && n <= hi - lo;
}

/* One file read, a stretch a call (read_step): its CRC-32 and size, then a check of it alone
 * for its id, version and pass-1 verdict (a check's set refusals mean nothing here: only codes
 * about the file itself are kept), so no number of files reaches a set's limits. Holds the
 * staging buffer from the read's open to the check's end. -> 0 (the file is checked), 1 more
 * to read, -1 busy. */
static int inspect(struct file *r)
{
    static struct dl_choice one;
    static struct dl_status one_st;
    static char one_det[1][32], one_ver[1][DL_VER_MAX];
    s32 len;
    int c;
    if (r->checked)
        return 0;
    c = read_step(r->name);
    if (c)
        return c;
    len = rd_len;
    r->checked = 1;
    r->big = 0;
    if (len == -2 && fits_area(rd.st.got)) {   /* the boot reads it in the area: it checks it */
        r->big = 1;
        r->size = rd.size;
        r->crc = rd_crc;
    } else if (len == -2)
        r->file_code = DL_R_TOO_BIG;
    else if (len < 0)
        r->file_code = DL_R_MISSING;
    else {
        r->size = rd.size;               /* the row's KB: the file on the +Drive, payload too */
        r->crc = rd_crc;
        copy_str(one.name, r->name, DL_LINE_NAME_MAX);
        one.crc = r->crc;
        if (dl_check_buf((u32)core_desc, &one, len, dl_stage_at, dl_stage_len, &one_st, one_det,
                         one_ver) >= 0) {        /* the file just read, not read again */
            c = one_st.code;
            if (real_id(one_st.id, r->name))
                copy_str(r->id, one_st.id, sizeof r->id);
            copy_str(r->ver, one_ver[0], sizeof r->ver);
            if (one_st.state != DL_ST_LOADED && c && (c <= DL_R_FEATURE || c == DL_R_CORE)) {
                r->file_code = (u8)c;
                copy_str(r->detail, one_det[0], sizeof r->detail);
            }
        }
    }
    dl_staging_give();
    return 0;
}


/* ---- the page: stock's two-pane file view, as SAMPLES' ---- */

/* the two-pane view (SampleManager's and ProjectManager's base): the list, a left panel
 * (x 0..0x2b) and the action panel (x 0x43..0x7f) */
#define PANE_CTOR ((void (*)(void *, const char *, int, int, int, int))0x400734f2)
#define PANE_SIZE 0x50c
#define PANE_LEFT 0x1ac                  /* the left panel (+0x6b words): VIEW BUILD / VIEW +DRIVE */
#define PANE_RIGHT 0x358                 /* the action panel (+0xd6 words) */
#define LIST_CLEAR ((void (*)(void *))0x40072914)
#ifndef VIEW_DIRTY                       /* (tests/drive_check_tick_host.c has its own) */
#define VIEW_DIRTY ((void (*)(void *))0x40078580)       /* (view + 0x38) */
#endif
#define FOCUS ((void (*)(void *, void *))0x400734a8)    /* (view, panel); (view, view) closes the panels */
/* the list view's calls (vtable offsets; the two-pane view's table 0x401d6974): +0x18 move the cursor
 * by n rows (0x40072024: relative, clamped to the list; found 2026-11-07, the CB11 runs: with the
 * cursor_to of an absolute row, a YES on row r jumped the cursor r + 1 rows), +0x24 the
 * cursor row, +0x54 tick a row (0x40072a98), +0x58 untick it (0x40072944); the ticks are a
 * vector of rows at +0x28/+0x2c */
#define VCALL(off) ((*(unsigned **)view)[(off) / 4])
#define V_WIDTH 0x88
/* stock's confirm window and message box: win.c */
#define FONT_LIST 0x4027aa28u            /* the browser's font */
/* stock's text width in pixels (font, -1, &string), as its TEXT (0x4007154c) measures */
#define TEXT_W ((int (*)(unsigned, int, void *))0x40071bf2)
#define LABEL_X 8                        /* the list's label starts this far into a row */
#define STATE_GAP 3                      /* pixels kept free before the state column */

#include "clip.inc"

static int text_w(const char *s)
{
    void *str;
    int w;
    STR_NEW(&str, s, 0);
    w = TEXT_W(FONT_LIST, -1, &str);
    STR_DEL(&str);
    return w;
}

struct fn {                              /* std::function: functor[2], manager, invoker */
    void *functor[2];
    unsigned mgr;
    void *inv;
};

enum { M_DRIVE, M_BUILD };
enum { P_NONE, P_LOAD, P_UNLOAD, P_DELETE, P_CLEAR, P_RMDIR, P_FORGET, P_RESTART };
static u8 mode;                          /* the list: the files, or the build */
static u8 pending;                       /* what the open confirm window does */
static void *view;                       /* the page's view while it shows (UI task only) */

/* the saved data "*" column's right edge, from the row's x: STATE_GAP left of the widest build
 * state word, so every row's "*" lines up whatever word follows it (decided 2026-11-18) */
static int star_x(void)
{
    static const char *const words[] = {"ON", "+ON", "-OFF", "E33"};
    int i, w, most = 0;
    for (i = 0; i < 4; i++)
        if ((w = text_w(words[i])) > most)
            most = w;
    return ((int (*)(void *))VCALL(V_WIDTH))(view) - 9 - most - STATE_GAP;
}

static char msg[80];
static char rmdir_name[DL_SEG_MAX + 1];  /* the folder DELETE DIR asked about */

static void page_rows(void);

/* the saved build is empty: the action reads LOAD TO BUILD, else UPDATE BUILD (decided 2026-11-07) */
static int build_empty(void)
{
    int i;
    for (i = 0; i < nfiles; i++)
        if (files[i].on)
            return 0;
    return 1;
}

/* a file's id names park pid: the whole id, or its first DL_ID_MAX - 1 bytes when the file's id
 * was cut there */
static int id_is(const char *fid, const char *pid)
{
    u32 i;
    if (!fid[0])
        return 0;
    for (i = 0; fid[i]; i++)
        if (fid[i] != pid[i])
            return 0;
    return !pid[i] || i == DL_ID_MAX - 1;
}

/* the park of file k's mod, or -1 */
static int park_of_file(int k)
{
    int p;
    for (p = 0; p < npark; p++)
        if (id_is(files[k].id, parks[p].id))
            return p;
    return -1;
}

/* prows again: the parks whose mod has no build row (page_rows, with the list's rows) */
static void park_rows(void)
{
    int p, i;
    nprow = 0;
    for (p = 0; p < npark && prows; p++) {
        for (i = 0; i < nbuild && !id_is(files[build_rows[i]].id, parks[p].id); i++)
            ;
        if (i == nbuild)
            prows[nprow++] = p;
    }
}

static int list_n(void)
{
    return mode == M_BUILD ? nbuild + nprow : nlrows;
}

/* the file of list row i in this mode, or -1 for "..", a folder and a parked mod */
static int file_k(int i)
{
    if (mode == M_BUILD)
        return i < nbuild ? build_rows[i] : -1;
    return lrows[i].kind == R_FILE ? lrows[i].f : -1;
}

/* the parked mod of list row i (the build list's rows after the build's), or -1 */
static int park_k(int i)
{
    return mode == M_BUILD && i >= nbuild && i < nbuild + nprow ? prows[i - nbuild] : -1;
}

/* the parked data FORGET DATA drops for list row i: a parked row's, or a build row's mod's */
static int park_of(int i)
{
    int k = park_k(i);
    if (k >= 0)
        return k;
    return mode == M_BUILD && i >= 0 && i < nbuild ? park_of_file(build_rows[i]) : -1;
}

/* the build list: the saved set, then the mods the last boot loaded that have left it
 * (DROP), which stay listed until the next boot */
static void build_list(void)
{
    int i;
    nbuild = 0;
    for (i = 0; i < nfiles && nbuild < fcap; i++)
        if (files[i].on)
            build_rows[nbuild++] = i;
    for (i = 0; i < nfiles && nbuild < fcap; i++)
        if (!files[i].on && files[i].boot == DL_ST_LOADED)
            build_rows[nbuild++] = i;
}

static int cursor_row(void)
{
    return ((int (*)(void *))VCALL(0x24))(view);
}

/* the open folder's ticked files */
static int picks_here(void)
{
    int i, n = 0;
    for (i = 0; i < nfiles; i++)
        n += files[i].pick && files[i].here;
    return n;
}

/* DELETE acts on the folder under the cursor (DELETE DIR, as SAMPLES offers on a folder) when
 * none of the open folder's files is ticked */
static int delete_dir_now(void)
{
    int row;
    if (mode != M_DRIVE || picks_here())
        return 0;
    row = cursor_row();
    return row >= 0 && row < nlrows && lrows[row].kind == R_DIR;
}

static const char *const acts_drive[] = {"SELECT ALL", "DESELECT ALL", "LOAD TO BUILD", "CLEAR BUILD", "DELETE",
                                         "MOVE"};
static const char *const acts_build[] = {"SELECT ALL", "DESELECT ALL", "UNLOAD", "INFO", "FORGET DATA",
                                         "APPLY & RESTART"};
#define NACT_DRIVE 6
#define NACT_BUILD 5                     /* the build panel's rows, APPLY & RESTART not counted */

/* The saved set differs from the running one: a build row reads ADD (saved, not loaded now) or
 * DROP (loaded now, not saved), and a "!" row of a saved mod the last boot refused or dropped
 * counts as ADD, since another boot tries it again. Saved data doesn't count: FORGET DATA
 * rewrites it at once. As the A4 loader's. */
static int set_differs(void)
{
    int i;
    for (i = 0; i < nfiles; i++)
        if (files[i].on != (files[i].boot == DL_ST_LOADED))
            return 1;
    return 0;
}

/* the action panel's rows: the build list adds APPLY & RESTART while the sets differ */
static int n_acts(void)
{
    return mode == M_BUILD ? NACT_BUILD + set_differs() : NACT_DRIVE;
}
/* functor indices: list rows are 1..list_n(), and the list has no file limit (one row a file in
 * /mods), so the other rows sit far above any list row. At 100/200/300 the 256-mod emulator
 * record drew list row 100 as SELECT ALL, rows from 200 as NO MODS ON +DRIVE and rows from 300
 * as VIEW BUILD (2026-11-08). A row needs a heap entry, so no list reaches 0x10000000. */
#define I_ACT 0x10000000                 /* functor index of the action panel's rows */
#define I_EMPTY 0x20000000               /* an empty list's one row (page_rows) */
#define I_LEFT 0x30000000                /* and of the left panel's row */

/* a row's label: list rows 1.., the action panel I_ACT.., the left panel I_LEFT. The file list
 * shows a folder by its bare name, as SAMPLES (its "(D)" is dl_page_draw's), and a file by its
 * file name without ".elemod", never its id (decided 2026-11-09: the rows don't change under the
 * check). The build list shows each mod's id (decided 2026-11-09, replacing 2026-11-08's paths):
 * the boot's record names the mods it read, the save's check the ones added since; a mod with no
 * id known shows its file name as the file list does. Ids can't repeat in a build (dlink
 * DL_R_DUPLICATE); INFO shows a build row's path. */
unsigned dl_page_text(int i)
{
    char *end = label + sizeof label;
    label[0] = 0;
    if (i == I_EMPTY)
        cat(label, end, mode == M_DRIVE ? "NO MODS ON +DRIVE" : "BUILD EMPTY");
    else if (i >= I_LEFT)
        cat(label, end, mode == M_DRIVE ? "VIEW BUILD" : "VIEW +DRIVE");
    else if (i >= I_ACT) {
        i -= I_ACT;
        if (mode == M_DRIVE && i < NACT_DRIVE)
            cat(label, end, i == 2 && !build_empty() ? "UPDATE BUILD"
                            : i == 4 && view && delete_dir_now() ? "DELETE DIR"
                            : i == 5 && moving ? "MOVE HERE" : acts_drive[i]);
        else if (mode == M_BUILD && i <= NACT_BUILD)
            cat(label, end, acts_build[i]);
    } else if (--i >= 0 && i < list_n()) {
        int k = file_k(i);
        if (park_k(i) >= 0) {            /* a parked mod: its id, clipped as the build's */
            const char *id = parks[park_k(i)].id;
            if (view)
                clip_tail(label, end, id, star_x() - text_w("*") - LABEL_X - STATE_GAP, text_w);
            else
                cat(label, end, id);
        } else if (k >= 0) {
            const struct file *r = &files[k];
            char name[DL_SEG_MAX + 1];
            if (mode == M_BUILD && r->id[0])
                copy_str(name, r->id, sizeof name);
            else                         /* the file list: the pointer's own file name */
                bare_name(name, name + sizeof name, mode == M_DRIVE ? lrows[i].name : r->name);
            if (mode == M_BUILD && view)     /* clipped left of the state column */
                clip_tail(label, end, name, star_x() - text_w("*") - LABEL_X - STATE_GAP, text_w);
            else
                cat(label, end, name);
        } else if (lrows[i].kind == R_UP)
            cat(label, end, "..");
        else
            cat(label, end, lrows[i].name);
    }
    return (unsigned)label;
}

/* The background check's progress (decided 2026-11-08, the 256-mod run: a plan proves the check
 * is done before its first key). From 2026-11-09 it is not drawn: the page looks like SAMPLES, and
 * /mods/.status has a line "check: n/N FOLDER" (route.c), n the open folder's files read and
 * checked, N its files, "check: -" before the page has read a folder. dl_page_tick publishes
 * it under dl_lock, so the route's read never sees a half-written folder. */
volatile int dl_check_n = -1, dl_check_all;
char dl_check_dir[DL_NAME_MAX + 1];

static void publish_check(void)
{
    int i, n = 0, all = 0;
    if (!lrows)
        return;
    for (i = 0; i < nlrows; i++)
        if (lrows[i].kind == R_FILE) {
            all++;
            n += files[lrows[i].f].checked;
        }
    if (n == dl_check_n && all == dl_check_all && !dl_strcmp(cwd, dl_check_dir))
        return;
    dl_lock();
    copy_str(dl_check_dir, cwd, sizeof dl_check_dir);
    dl_check_all = all;
    dl_check_n = n;
    dl_unlock();
}

/* the right-hand column, where SAMPLES puts sizes (0x400e5f94: x + width - 9, right-aligned).
 * The file list: whole KB rounded up once the check has read the file (blank before), E<n> for a
 * file pass 1 refuses. The build list: the other boxes' TELOS words (decision 12, 2026-11-30; the
 * KB size kept in the file list, decided 2026-12-01): ON (loaded now, stays), +ON (loads at the
 * next boot), -OFF (loaded now, gone after the next boot), E<n> (the last boot refused it, a mod
 * whose payload the table had no room for included; docs/FORMAT.md, "+Drive refusal codes"). A
 * file with an update waiting shows its normal word. Folders and "..": "(D)", as SAMPLES; a
 * folder with n ticked mods below it "(n)" in its place (decided 2026-11-09). */
/* list row i's right-hand column into t -> 1 when the row also gets the saved data mark "*"
 * (.store keeps data of the mod, live or parked), drawn in a column of its own at star_x; a
 * parked mod not on the build has the "*" alone (decided 2026-11-18, the A4's, in place of PARK) */
static int row_column(int i, char *t, char *end)
{
    int k = file_k(i), star = 0;
    const struct file *r;
    t[0] = 0;
    if (park_k(i) >= 0)                  /* parked data: its fields keep their bits */
        return 1;
    if (k < 0) {
        if (lrows[i].kind == R_DIR && lrows[i].sel)   /* "(3)": 3 ticked files below it */
            cat(num(cat(t, end, "("), end, lrows[i].sel), end, ")");
        else
            cat(t, end, "(D)");
    } else {
        r = &files[k];
        if (mode == M_BUILD)
            star = park_of_file(k) >= 0 || dl_store_has(stored, (u32)nstored, r->id, 1);
        if (mode == M_DRIVE) {
            if (r->file_code)            /* the file itself refused (pass 1) */
                num(cat(t, end, "E"), end, r->file_code);
            else if (r->checked)         /* the size once the check has read the file */
                cat(num(t, end, (r->size + 1023) / 1024), end, "KB");
        } else if (r->boot == DL_ST_REFUSED || r->boot == DL_ST_DROPPED)
            num(cat(t, end, "E"), end, r->boot_code ? r->boot_code : DL_R_LIMIT);
        else if (!r->on)
            cat(t, end, r->boot == DL_ST_LOADED ? "-OFF" : "OFF");
        else
            cat(t, end, r->boot == DL_ST_LOADED ? "ON" : "+ON");
    }
    return star;
}

void dl_page_draw(void **f, void *item, void *canvas, int x, int y)
{
    int i = (int)*f - 1, star;
    char t[16];
    (void)item;
    drawn_at = ticks;
    if (!view || i < 0 || i >= list_n())
        return;
    star = row_column(i, t, t + sizeof t);
    if (t[0])
        TEXT(canvas, FONT_LIST, x + ((int (*)(void *))VCALL(V_WIDTH))(view) - 9, y, 2, 0, "XXXXXXX", "%s", t);
    if (star)                            /* after the word: the word's "XXXXXXX" box clears what lies
                                          * under it, the star with it (DMS1 emulator, 2026-11-18:
                                          * "* KEEP" drew as "KEEP"); the star's own box is one "X" */
        TEXT(canvas, FONT_LIST, x + star_x(), y, 2, 0, "X", "%s", "*");
}

static void *show_box(const char *s)
{
    return dl_win_box(*(void **)((char *)view + 0x64), s);
}

void dl_page_yes(void **f, int yes);

static void confirm(const char *line1)
{
    dl_win_confirm(*(void **)((char *)view + 0x64), line1, "CONFIRM Y/N", dl_page_yes);
}

static int is_ticked(int row)
{
    int *v = ((int **)view)[10], *e = ((int **)view)[11];
    for (; v && v < e; v++)
        if (*v == row)
            return 1;
    return 0;
}

static void tick(int row, int on)
{
    if (on && !is_ticked(row))
        ((void (*)(void *, int))VCALL(0x54))(view, row);
    else if (!on && is_ticked(row))
        ((void (*)(void *, int))VCALL(0x58))(view, row);
}

/* The ticked files, as indices into files -> how many. The file list: every ticked file, in every
 * folder (here: only the open folder's). The build list: its ticked rows (stock's vector; none
 * means none: 0x4007265e would give the cursor row). */
static int ticked(int *out, int here)
{
    int n = 0, i;
    if (mode == M_DRIVE) {
        for (i = 0; i < nfiles && n < fcap; i++)
            if (files[i].pick && (!here || files[i].here))
                out[n++] = i;
        return n;
    }
    {
        int *v = ((int **)view)[10], *e = ((int **)view)[11];
        for (; v && v < e && n < fcap; v++)
            if (*v >= 0 && *v < nbuild)
                out[n++] = build_rows[*v];
    }
    return n;
}

static void cursor_to(int row)
{
    /* never on a row the list does not have: stock's view hangs the UI on a cursor in an empty
     * list (no files on the +Drive; found 2026-11-07 on DLP7). Stock's own lists are never empty
     * (a folder always has "..", VIEW RAM always its 128 slots), so the MODS page alone needs this. */
    int now;
    if (row < 0 || row >= list_n())
        return;
    now = cursor_row();
    if (row != now)
        ((void (*)(void *, int))VCALL(0x18))(view, row - now);
}

/* "n MODS <what>" into msg */
static const char *count_msg(int n, const char *what)
{
    char *end = msg + sizeof msg;
    cat(cat(num(msg, end, (u32)n), end, n == 1 ? " MOD " : " MODS "), end, what);
    return msg;
}

/* ---- folders ---- */

/* Open a folder of the open one (name), or go up (name 0) with the cursor on the folder just
 * left, as SAMPLES (0x400e92f8). -> 0, or -2 no memory (still in the old folder). */
static int go(const char *name)
{
    char old[DL_NAME_MAX + 1], left[DL_SEG_MAX + 1];
    int i, d = depth, r;
    copy_str(old, cwd, sizeof old);
    left[0] = 0;
    if (name) {
        if (!join(cwd, old, name))
            return -2;
        depth++;
    } else {
        for (i = (int)dl_strlen(cwd); i > 0 && cwd[i - 1] != '/'; i--)
            ;
        copy_str(left, cwd + i, sizeof left);
        cwd[i > 0 ? i - 1 : 0] = 0;
        depth--;
    }
    r = read_folder();
    if (r) {
        copy_str(cwd, old, sizeof cwd);
        depth = d;
        return r;
    }
    page_rows();
    for (i = 0; left[0] && i < nlrows; i++)
        if (lrows[i].kind == R_DIR && !dl_strcmp(lrows[i].name, left)) {
            cursor_to(i);
            break;
        }
    return 0;
}

/* A new build: the boot linker's pass 1, checks and layout on it (dl_check in steps, reads
 * only), one file a tick, so the key path and USB stay free between files (decided 2026-11-08:
 * the CB11 unit run's LOAD of 18 files of 482 KB held them for minutes in one call). A set
 * where every mod would load is written to DL_DIR/active, one that wouldn't isn't, and the box
 * says why. While a save runs the page takes no other action, changes no folder and checks
 * nothing else. */
enum { J_NONE, J_LOAD, J_CLEAR, J_UNLOAD, J_FORGET };
enum { JP_FILES, JP_START, JP_STEPS, JP_END };
enum { FP_READ, FP_WRITE, FP_COMMIT };   /* FORGET DATA's steps, one a tick */
static struct {
    u8 what, phase, first;
    int m, i, k, n;                      /* set size, next line or file, unloaded, ticked */
    int c;                               /* the set's files the check reads: m less the big ones */
    u32 tries;                           /* ticks the buffer was busy, in a row */
} job;
#define JOB_BUSY 600                     /* ticks (30 s) of a busy buffer before the save gives up */

/* The job's boxes (decided 2026-12-16). Stock's message box closes by itself after a few seconds,
 * and a save of large files takes longer: its "CHECKING n MODS" (or "FORGETTING DATA") is shown
 * again each time it closes while the job runs, so it stays until the job ends. The result's box
 * waits until that box has closed and the page shows: one pushed while the CHECKING box was up
 * was not seen (TL01 on the unit, 2026-12-16: a save that wrote /mods/active ended with no box),
 * and one for a job that ended while the page was closed shows when it opens again. job_boxes
 * runs each tick (dl_page_tick). */
int dl_page_shown(void);
static void *job_box;                    /* the running job's box, while it may be up; 0 none */
static char job_text[24];                /* its text: "CHECKING 256 MODS" at most */
static char result_text[sizeof msg];     /* the ended job's result, not shown yet ("" RESTART TO APPLY?) */
static u8 result_due;
static void ask_restart(void);

static void job_box_show(const char *s)
{
    copy_str(job_text, s, sizeof job_text);
    result_due = 0;                      /* an older result not shown yet: this job's replaces it */
    job_box = show_box(job_text);
}

static void job_boxes(void)
{
    void *ctrl = view ? *(void **)((char *)view + 0x64) : 0;
    if (!ctrl)
        return;
    if (job_box) {
        if (dl_win_up(ctrl, job_box))
            return;                      /* still up: the result waits for it */
        job_box = 0;
    }
    if (job.what) {
        if (job_text[0] && dl_page_shown())
            job_box = show_box(job_text);
        return;
    }
    if (result_due && dl_page_shown()) {
        result_due = 0;
        if (result_text[0])
            show_box(result_text);
        else
            ask_restart();
    }
}

/* box: the result's box, or 0 for RESTART TO APPLY? */
static void job_end(const char *box)
{
    job.what = J_NONE;
    set_free();
    job_text[0] = 0;
    copy_str(result_text, box ? box : "", sizeof result_text);
    result_due = 1;
    job_boxes();                         /* at once when no job box is up */
}

/* the save done: the ticks are the build again, the rows, the lists and the box, as each
 * action says */
static void job_saved(void)
{
    u8 what = job.what;
    int i;
    for (i = 0; i < nfiles; i++)
        files[i].pick = files[i].on;
    count_sel();
    build_list();
    page_rows();
    if (what == J_LOAD)
        cursor_to(0);                    /* as stock after LOAD TO PROJ */
    if (what == J_LOAD && job.c < job.m) {   /* a big file in the set: only the boot checks it */
        job_end("SAVED: BIG FILE\nCHECKED AT NEXT BOOT");
        return;
    }
    if (set_differs()) {                 /* saved, and not the running build: RESTART TO APPLY?
                                          * in place of the box (decided 2026-12-16) */
        job_end(0);
        return;
    }
    job_end(what == J_LOAD ? (job.first ? count_msg(job.n, "LOADED") : "BUILD UPDATED")
            : what == J_CLEAR ? "BUILD CLEARED" : count_msg(job.k, "UNLOADED"));
}

/* one step of the save: a file read (its CRC, or its pass 1), or the start, or the end */
static void save_step(void)
{
    int i, ok, k;
    if (!job.what)
        return;
    if (job.phase == JP_FILES) {         /* the kept files the background hasn't read yet */
        while (job.i < nfiles && (!files[job.i].keep || files[job.i].checked))
            job.i++;
        if (job.i < nfiles) {
            k = inspect(&files[job.i]);
            if (k > 0) {                 /* a stretch read; the rest on the next ticks */
                job.tries = 0;
                return;
            }
            if (k) {
                if (++job.tries > JOB_BUSY)
                    job_end("BUSY: TRY AGAIN");
                return;
            }
            if (files[job.i].file_code == DL_R_MISSING) {   /* gone since it was ticked (deleted over USB):
                                                             * left out, as a file no folder lists */
                files[job.i].keep = files[job.i].pick = 0;
                job.m--;
            }
            job.tries = 0;
            job.i++;
            return;
        }
        job.phase = JP_START;
    }
    if (job.phase == JP_START) {
        u32 s = (u32)(job.m > 0 ? job.m : 1);
        job.c = 0;                       /* a big file stays out of the check: the boot checks it */
        choice = dl_alloc(s * sizeof *choice);
        cst = dl_alloc(s * sizeof *cst);
        cdet = dl_alloc(s * sizeof *cdet);
        if (!choice || !cst || !cdet) {
            job_end("NO MEMORY");
            return;
        }
        for (i = 0, k = 0; i < nfiles && k < job.m; i++)
            if (files[i].keep && !files[i].big) {
                copy_str(choice[k].name, files[i].name, DL_LINE_NAME_MAX);
                choice[k++].crc = files[i].crc;
            }
        job.c = k;
        if (dl_check_start((u32)core_desc, job.c, dl_stage_at, dl_stage_len, cst, cdet, 0) < 0) {
            job_end("NOT SAVED");
            return;
        }
        job.i = 0;
        job.phase = JP_STEPS;
        return;
    }
    if (job.phase == JP_STEPS && job.i < job.c) {
        k = read_step(choice[job.i].name);  /* a stretch a tick, as the background's reads */
        if (k < 0) {
            if (++job.tries > JOB_BUSY) {
                dl_check_cancel();
                job_end("BUSY: TRY AGAIN");
            }
            return;
        }
        job.tries = 0;
        if (k > 0)
            return;
        dl_check_step_buf(&choice[job.i], rd_len, rd_crc);
        job.i++;
        dl_staging_give();
        return;
    }
    ok = dl_check_finish();
    if (ok != job.c) {
        msg[0] = 0;
        for (k = 0; k < job.c && ok >= 0; k++)
            if (cst[k].state != DL_ST_LOADED) {
                reason(msg, msg + sizeof msg, cst[k].code ? cst[k].code : DL_R_LIMIT, cst[k].arg, cdet[k], cst,
                       (u32)job.c);
                break;
            }
        job_end(msg[0] ? msg : "NOT SAVED");
        return;
    }
    for (i = 0, k = 0; i < nfiles; i++) {
        files[i].was = files[i].on;
        files[i].on = files[i].keep;
        if (files[i].keep && !files[i].big && k < job.c && real_id(cst[k++].id, files[i].name))   /* the save's check names */
            copy_str(files[i].id, cst[k - 1].id, sizeof files[i].id);          /* the rows added since boot */
    }
    if (save_active()) {
        for (i = 0; i < nfiles; i++)
            files[i].on = files[i].was;
        job_end("SAVE FAILED");
        return;
    }
    job_saved();
}

/* Start a save of files[].keep (what: J_*). -> 0 started, -1 not (a box says why). */
static int save_set(u8 what, int n, int k)
{
    int i, m = 0;
    if (job.what || dl_telos_busy) {     /* TELOS's SET checks a set (telos.c) */
        show_box("BUSY: TRY AGAIN");
        return -1;
    }
    for (i = 0; i < nfiles; i++)
        m += files[i].keep != 0;
    if (m > DL_MAX_MODS) {               /* the boot links at most DL_MAX_MODS lines */
        show_box("OVER 256 MODS");
        return -1;
    }
    dl_memset(&job, 0, sizeof job);
    job.what = what;
    job.first = (u8)build_empty();
    job.m = m;
    job.n = n;
    job.k = k;
    job.phase = JP_FILES;
    if (m) {                             /* "CHECKING 18 MODS": the box the result replaces */
        char *end = msg + sizeof msg;
        cat(num(cat(msg, end, "CHECKING "), end, (u32)m), end, m == 1 ? " MOD" : " MODS");
        job_box_show(msg);
    } else {
        while (job.what)                 /* an empty set: no file to read, done at once */
            save_step();
    }
    return 0;
}

/* FORGET DATA's text for a parked mod (INFO, and ticking its row): its parked bits per scope,
 * two scopes a line, then the lock codes and CCs kept for it. out holds 160. */
static void park_text(const struct dl_park *p, char *out, char *end)
{
    char *at = cat(out, end, "PARKED DATA"), *line = at, item[24];
    int i, first = 1;
    for (i = 0; i < DL_STORE_SCOPES; i++) {
        char *e = item + sizeof item;
        if (!p->bits[i])
            continue;
        cat(num(cat(cat(item, e, dl_store_scopes[i]), e, ": "), e, p->bits[i]), e, " bits");
        if (!first && (u32)(at - line) + 2 + dl_strlen(item) <= BOX_LINE)
            at = cat(at, end, ", ");
        else {
            at = cat(at, end, "\n");
            line = at;
        }
        first = 0;
        at = cat(at, end, item);
    }
    if (p->codes || p->ccs) {
        at = cat(at, end, "\n");
        if (p->codes)
            at = cat(num(at, end, p->codes), end, p->codes == 1 ? " LOCK CODE" : " LOCK CODES");
        if (p->codes && p->ccs)
            at = cat(at, end, ", ");
        if (p->ccs)
            cat(num(at, end, p->ccs), end, p->ccs == 1 ? " CC" : " CCS");
    }
}

/* FORGET DATA in steps (decided 2026-11-10: a stepped save, one file a tick, as LOAD TO BUILD):
 * read /mods/.store, write it again without the marked mods' parked fields, lock codes and CCs
 * to .store.tmp, then the old file goes and the tmp file takes its name. Their bits go back to
 * the scope only at its next repack (docs/DRIVE.md, "+Drive storage"). */
static void forget_step(void)
{
    char tmp[DL_PATH_MAX], path[DL_PATH_MAX];
    const char **ids;
    dl_file f;
    int i, n, r;
    if (job.phase == FP_READ) {
        dl_lock();
        store_len = read_store(&store_raw);
        dl_unlock();
        if (store_len == -2) {
            job_end("NO MEMORY");
            return;
        }
        if (store_len < 0 || dl_park_list(store_raw, (u32)store_len, 0, 0) <= 0) {
            job_end("NO PARKED DATA");   /* gone since the page read it: a boot repacked it */
            return;
        }
        job.phase = FP_WRITE;
        return;
    }
    if (job.phase == FP_WRITE) {
        ids = dl_alloc((u32)(npark > 0 ? npark : 1) * sizeof *ids);
        store_out = dl_alloc((u32)store_len);
        if (!ids || !store_out) {
            dl_free(ids);
            job_end("NO MEMORY");
            return;
        }
        for (i = n = 0; i < npark; i++)
            if (forgetting[i])
                ids[n++] = parks[i].id;
        store_len = dl_park_forget(store_raw, (u32)store_len, ids, n, store_out);
        dl_free(ids);
        if (store_len < 0) {
            job_end("NOT SAVED");
            return;
        }
        pj_forget_rekey(&store_out, &store_len);   /* per-project: a new ID, the old its ancestor */
        path_of(tmp, DL_STORE_NAME ".tmp");
        dl_lock();
        dl_memset(&f, 0, sizeof f);
        r = dl_fs_open(&f, tmp, 1);
        if (!r)
            r = dl_fs_write(&f, store_out, (u32)store_len);
        dl_fs_close(&f);
        if (!r && dl_fs_file_size(tmp) != store_len)
            r = -1;
        if (r)
            dl_fs_delete(tmp);
        dl_unlock();
        if (r) {
            job_end("SAVE FAILED");
            return;
        }
        job.phase = FP_COMMIT;
        return;
    }
    path_of(tmp, DL_STORE_NAME ".tmp");
    path_of(path, DL_STORE_NAME);
    dl_lock();
    dl_fs_delete(path);
    r = dl_fs_rename(tmp, path);
    dl_unlock();
    if (r) {
        job_end("SAVE FAILED");
        return;
    }
    n = job.n;
    pj_forgot(store_out, (u32)store_len);    /* the live project's entry names the forgotten layout */
    if (parks_from(store_out, store_len)) {
        job_end("NO MEMORY");
        return;
    }
    page_rows();
    cursor_to(nbuild < list_n() ? nbuild : 0);
    {
        char *end = msg + sizeof msg;
        cat(num(cat(msg, end, "DATA FORGOTTEN ("), end, (u32)n), end, n == 1 ? " MOD)" : " MODS)");
    }
    job_end(msg);
}

/* the save or FORGET DATA's next step */
static void job_step(void)
{
    if (job.what == J_FORGET)
        forget_step();
    else
        save_step();
}

/* A save or FORGET DATA still running when the MODS page opens again: it ends here, on the last
 * page's files (the page holds its view until this opening), and its result's box shows on the
 * new page (job_boxes). It used to be dropped with no box, and the build stayed the old one
 * (TL01, 2026-12-16: TempoSlice ticked, UPDATE BUILD, the page left and opened again while
 * CHECKING, and only smpl-machines stayed ticked). A busy buffer ends it as on the page
 * ("BUSY: TRY AGAIN", JOB_BUSY tries); JOB_SPINS steps at most, then it is dropped with a box
 * that says so. */
#define JOB_SPINS 100000

static void job_finish(void)
{
    u32 spins = 0;
    while (job.what && spins++ < JOB_SPINS)
        job_step();
    if (!job.what)
        return;
    if (job.what != J_FORGET && job.phase == JP_STEPS)
        dl_check_cancel();
    job_end(job.what == J_FORGET ? "NOT SAVED: FORGET DATA STOPPED" : "NOT SAVED: CHECK STOPPED");
}

/* FORGET DATA in the build list: the ticked parked mods (decided 2026-11-10), after its confirm */
static int forget_marks(void)
{
    int *v = ((int **)view)[10], *e = ((int **)view)[11], n = 0, k;
    for (k = 0; k < npark; k++)
        forgetting[k] = 0;
    for (; v && v < e; v++)
        if ((k = park_of(*v)) >= 0 && !forgetting[k]) {
            forgetting[k] = 1;
            n++;
        }
    return n;
}

static void ask_forget(void)
{
    char *end = msg + sizeof msg;
    int n;
    if (!npark) {
        show_box("NO PARKED DATA");
        return;
    }
    if (pj_guarded()) {                  /* S7: the project's mods aren't loaded (proj.h) */
        show_box("LOAD PROJECT MODS FIRST");
        return;
    }
    n = forget_marks();
    if (!n) {
        show_box("NO PARKED MOD SELECTED");
        return;
    }
    cat(num(cat(msg, end, "FORGET DATA? ("), end, (u32)n), end, n == 1 ? " MOD)" : " MODS)");
    pending = P_FORGET;
    confirm(msg);
}

static void do_forget(void)
{
    int n;
    if (job.what) {
        show_box("BUSY: TRY AGAIN");
        return;
    }
    n = forget_marks();                  /* the ticks again: the confirm window took no keys */
    if (!n)
        return;
    dl_memset(&job, 0, sizeof job);
    job.what = J_FORGET;
    job.phase = FP_READ;
    job.n = n;
    job_box_show("FORGETTING DATA");
}

static void keep_none(void)
{
    int i;
    for (i = 0; i < nfiles; i++)
        files[i].keep = 0;
}

/* LOAD TO BUILD / UPDATE BUILD: the ticked files, in every folder, are the whole build (decided
 * 2026-11-07, 2026-11-08) */
static void do_load(void)
{
    int n = ticked(sel, 0), i;
    keep_none();
    for (i = 0; i < n; i++)
        files[sel[i]].keep = 1;
    save_set(J_LOAD, n, 0);
}

/* CLEAR BUILD: an empty build (LOAD TO BUILD with nothing ticked does nothing; decided 2026-11-07) */
static void do_clear(void)
{
    keep_none();
    save_set(J_CLEAR, 0, 0);
}

/* UNLOAD in the build list: the build without the ticked mods */
static void do_unload(void)
{
    int n = ticked(sel, 0), i, k = 0;
    for (i = 0; i < nfiles; i++)
        files[i].keep = files[i].on;
    for (i = 0; i < n; i++)
        if (files[sel[i]].keep) {
            files[sel[i]].keep = 0;
            k++;
        }
    if (!k) {
        show_box("MOD NOT LOADED");
        return;
    }
    save_set(J_UNLOAD, n, k);
}

/* DELETE: the open folder's ticked mods' pointers there (as SAMPLES, whose DELETE takes the ticked
 * files of the folder it shows). A mod's library entry goes with its last pointer, unless the saved
 * build names it or it is in use (decided 2026-11-30: lib.h dl_lib_release; the boot's sweep takes
 * it once neither holds). A file not yet in the library is the mod itself: refused while in the
 * saved build or in use, as before the library. */
extern volatile unsigned dl_fs_gen;

/* DELETE's refusal of the files s[0..n-1], or 0: a file not yet in the library that is in the saved
 * build (unload it first) or in use (running with its payload in the table, skip.h) */
static const char *delete_why(const int *s, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (!dl_lib_in(files[s[i]].name) && files[s[i]].on)
            return "MOD IN USE";
    for (i = 0; i < n; i++)
        if (!dl_lib_in(files[s[i]].name) && files[s[i]].held)
            return "IN USE: RESTART FIRST";
    return 0;
}

static void do_delete(void)
{
    char path[DL_PATH_MAX], p[DL_NAME_MAX + 1];
    int n = ticked(sel, 1), i, j, k, done = 0, fail = 0;
    const char *why = delete_why(sel, n);
    if (why) {
        show_box(why);
        return;
    }
    if (!dl_staging_take_idle(ticks, READ_STALL)) {   /* no read of a file open */
        show_box("BUSY: TRY AGAIN");
        return;
    }
    dl_lock();
    for (i = 0; i < n; i++) {
        struct file *r = &files[sel[i]];
        int gone = 0;
        for (j = 0; j < nlrows; j++)     /* its rows here: one pointer each (or the file itself) */
            if (lrows[j].kind == R_FILE && lrows[j].f == sel[i] && join(p, cwd, lrows[j].name)) {
                path_of(path, p);
                if (dl_fs_delete(path))
                    fail = 1;
                else
                    gone = 1;
            }
        if (!gone)
            continue;
        done++;
        if (dl_lib_in(r->name))
            dl_lib_release(r->name);     /* with its last pointer, when not chosen and not in use */
        if (!r->on)
            r->pick = 0;                 /* gone from here: read_folder keeps a chosen one */
    }
    dl_fs_gen++;                         /* as the route's changes: a reader of the files sees it */
    dl_unlock();
    dl_staging_give();
    k = read_folder();
    if (k) {
        show_box("NO MEMORY");
        return;
    }
    page_rows();
    cursor_to(0);
    show_box(done == n && !fail ? count_msg(done, "DELETED") : "DELETE FAILED");
}

/* MOVE: takes the open folder's ticked mods (their pointers here); MOVE HERE in another folder moves
 * them there, a name already there kept where it was; MOVE HERE in the same folder drops the move.
 * A file not yet in the library stays (the next boot moves it in). */
static void do_move(void)
{
    char path[DL_PATH_MAX], to[DL_PATH_MAX], p[DL_NAME_MAX + 1], ent[DL_NAME_MAX + 1];
    int i, n = 0, done = 0;
    if (!moving) {
        for (i = 0; i < nlrows; i++)
            n += lrows[i].kind == R_FILE && files[lrows[i].f].pick;
        if (!n) {
            show_box("NO MODS SELECTED");
            return;
        }
        moving = dl_alloc((u32)n * sizeof *moving);
        if (!moving) {
            show_box("NO MEMORY");
            return;
        }
        for (i = 0; i < nlrows; i++)
            if (lrows[i].kind == R_FILE && files[lrows[i].f].pick && join(moving[nmoving], cwd, lrows[i].name))
                nmoving++;
        copy_str(moving_from, cwd, sizeof moving_from);
        show_box(nmoving == 1 ? "1 MOD TO MOVE:\nOPEN A FOLDER, MOVE HERE" : "MODS TO MOVE:\nOPEN A FOLDER, MOVE HERE");
        VIEW_DIRTY((char *)view + 0x38);
        return;
    }
    if (!dl_strcmp(cwd, moving_from)) {
        move_stop();
        show_box("MOVE CANCELLED");
        VIEW_DIRTY((char *)view + 0x38);
        return;
    }
    if (!dl_staging_take_idle(ticks, READ_STALL)) {   /* no read of a file open, as DELETE */
        show_box("BUSY: TRY AGAIN");
        return;
    }
    dl_lock();
    for (i = 0; i < nmoving; i++) {
        if (!dl_lib_entry(moving[i], -1, ent) || !join(p, cwd, base_of(moving[i])))
            continue;                    /* not a pointer (any more): stays */
        path_of(path, moving[i]);
        path_of(to, p);
        if (dl_fs_file_size(to) >= 0 || dl_fs_rename(path, to))
            continue;                    /* a name taken here, or gone */
        done++;
    }
    dl_fs_gen++;
    dl_unlock();
    dl_staging_give();
    n = nmoving;
    move_stop();
    if (read_folder()) {
        show_box("NO MEMORY");
        return;
    }
    page_rows();
    if (done == n)
        show_box(count_msg(done, "MOVED"));
    else {
        char *end = msg + sizeof msg;
        cat(num(cat(num(cat(msg, end, "MOVED "), end, (u32)done), end, " OF "), end, (u32)n), end, "");
        show_box(msg);
    }
}

/* DELETE DIR: an empty folder only, as SAMPLES (0x400e77b2, stock's rmdir: "ERROR (NOT EMPTY?)"
 * otherwise; stock never deletes a folder's files for it) */
static void do_rmdir(void)
{
    char p[DL_NAME_MAX + 1], path[DL_PATH_MAX];
    int r, i;
    if (!join(p, cwd, rmdir_name))
        return;
    path_of(path, p);
    dl_lock();
    r = dl_fs_rmdir(path);
    if (!r)
        dl_fs_gen++;
    dl_unlock();
    if (r) {
        show_box("ERROR (NOT EMPTY?)");
        return;
    }
    if (read_folder()) {
        show_box("NO MEMORY");
        return;
    }
    page_rows();
    for (i = 0; i < nlrows && lrows[i].kind != R_FILE; i++)
        ;
    cursor_to(i < nlrows ? i - 1 : nlrows - 1);   /* about where the folder was */
}

/* APPLY & RESTART's YES (and RESTART TO APPLY?'s): a box says RESTARTING... and the page takes no
 * more keys (dl_key); dl_page_tick reboots RESTART_TICKS later (restart_tick). Stock's box closes
 * by itself, so restart_tick shows it again until the reset, as the job's box (decided
 * 2026-12-17) */
static u8 restarting;
static u32 restart_asked;
static void *restart_box;                /* its box, while it may be up */
static u32 restart_shown;                /* the tick it was last shown */
#define RESTART_TEXT "RESTARTING..."

static void do_restart(void)
{
    restarting = 1;
    restart_asked = restart_shown = ticks;
    restart_box = show_box(RESTART_TEXT);
}

/* A save that left the saved build unlike the running one asks at once, in place of its box
 * (decided 2026-12-16): YES is APPLY & RESTART's, NO keeps the page, APPLY & RESTART staying in
 * the build list's action panel */
static void ask_restart(void)
{
    pending = P_RESTART;                 /* the working project is kept (restart_tick) */
    confirm("RESTART TO APPLY?");
}

void dl_page_yes(void **f, int yes)
{
    (void)f;
    if ((yes & 0xff) && view) {          /* the action panel stays open, as stock's */
        if (pending == P_LOAD)
            do_load();
        else if (pending == P_UNLOAD)
            do_unload();
        else if (pending == P_DELETE)
            do_delete();
        else if (pending == P_CLEAR)
            do_clear();
        else if (pending == P_RMDIR)
            do_rmdir();
        else if (pending == P_FORGET)
            do_forget();
        else if (pending == P_RESTART)
            do_restart();
    }
    pending = P_NONE;
}

static void ask(const char *verb, int what)
{
    char *end = msg + sizeof msg, *at;
    int n = ticked(sel, what == P_DELETE);
    if (!n) {
        show_box("NO MODS SELECTED");
        return;
    }
    if (what == P_LOAD && !build_empty()) {   /* "UPDATE BUILD? (2 MODS)" */
        at = num(cat(msg, end, "UPDATE BUILD? ("), end, (u32)n);
        cat(at, end, n == 1 ? " MOD)" : " MODS)");
    } else {                             /* "LOAD 2 MODS?", as stock's "LOAD 2 SAMPLES?" */
        at = cat(cat(msg, end, verb), end, " ");
        at = num(at, end, (u32)n);
        cat(at, end, n == 1 ? " MOD?" : " MODS?");
    }
    pending = (u8)what;
    confirm(msg);
}

/* A "!" row's whole refusal into out (as dl_page_draw marks it): in the file list the file's
 * own (pass 1), in the build list the last boot's, after "BOOT: ". -> 0 for a row without one. */
static int row_reason(const struct file *r, char *out, char *end)
{
    out[0] = 0;
    if (mode == M_DRIVE) {
        if (!r->file_code)
            return 0;
        reason(out, end, r->file_code, 0, r->detail, 0, 0);
        return 1;
    }
    if (r->boot != DL_ST_REFUSED && r->boot != DL_ST_DROPPED)
        return 0;
    reason_line(out, cat(out, end, "BOOT: "), end, r->boot_code ? r->boot_code : DL_R_LIMIT, r->boot_arg,
                r->boot_detail, dl_status, dl_status_n < DL_MAX_MODS ? dl_status_n : DL_MAX_MODS);
    return 1;
}

/* INFO's text for a file (decided 2026-11-09): its folder ("/mods/a/b") on one line, clipped
 * from the left behind "<" past BOX_LINE characters, then its file name, BOX_LINE characters a
 * line (DL_SEG_MAX: at most 3). out holds 160. */
static void info_text(const struct file *r, char *out, char *end)
{
    char dir[DL_PATH_MAX];
    const char *rel = r->name, *b;
    u32 n;
    char *at;
    int i;
    for (i = 0; i < nptrs; i++)          /* a mod in the library: its first pointer's folder and name */
        if (!dl_strcmp(ptrs[i].ent, r->name)) {
            rel = ptrs[i].rel;
            break;
        }
    b = base_of(rel);
    at = cat(dir, dir + sizeof dir, DL_DIR);
    if (b > rel) {
        at = cat(at, dir + sizeof dir, "/");
        n = (u32)(b - rel) - 1;
        if (at + n > dir + sizeof dir - 1)
            n = (u32)(dir + sizeof dir - 1 - at);
        dl_memcpy(at, rel, n);
        at[n] = 0;
    }
    n = dl_strlen(dir);
    at = n > BOX_LINE ? cat(cat(out, end, CLIP_MARK), end, dir + n - (BOX_LINE - 1)) : cat(out, end, dir);
    while (*b && at < end - 2) {
        *at++ = '\n';
        for (n = 0; n < BOX_LINE && *b && at < end - 1; n++)
            *at++ = *b++;
    }
    *at = 0;
}

/* INFO's last line for a loaded mod's payload (0.12): an update waiting */
static void pay_info(const struct file *r, char *out, char *end)
{
    if (r->pending)
        cat(out + dl_strlen(out), end, "\nUPDATE AT NEXT RESTART");
}

/* INFO in the build list: the cursor's mod's folder and file name, in a box closed with NO; on a
 * parked mod, its parked data */
static void do_info(void)
{
    static char info[192];
    int row = cursor_row();
    if (park_k(row) >= 0) {
        park_text(&parks[park_k(row)], info, info + sizeof info);
        show_box(info);
        return;
    }
    if (row < 0 || row >= nbuild) {
        show_box("NO MODS IN BUILD");
        return;
    }
    info_text(&files[build_rows[row]], info, info + sizeof info);
    pay_info(&files[build_rows[row]], info, info + sizeof info);
    show_box(info);
}

/* a file row's tick, the page's and the view's; -> 0 when the build is full (nothing changed) */
static int set_pick(int row, int on)
{
    int k = file_k(row);
    if (k < 0) {
        if (park_k(row) >= 0)            /* a parked mod: ticked for FORGET DATA */
            tick(row, on);
        return 1;
    }
    if (mode == M_DRIVE) {
        if (on && !files[k].pick && npicks() >= DL_MAX_MODS)
            return 0;
        files[k].pick = (u8)on;
    }
    tick(row, on);
    return 1;
}

/* YES on a list row, as in SAMPLES: ".." goes up, a folder opens, a file is ticked or unticked
 * and the cursor steps down. Ticking a "!" row also shows why it has one (decided 2026-11-07: the
 * whole reason, reachable from the page). */
static void row_yes(void)
{
    static char why[160];
    int row = cursor_row(), on, k;
    if (row < 0 || row >= list_n())
        return;
    if (mode == M_DRIVE && lrows[row].kind != R_FILE) {
        if (job.what) {                  /* a save holds the files where they are */
            show_box("BUSY: TRY AGAIN");
            return;
        }
        if (go(lrows[row].kind == R_UP ? 0 : lrows[row].name))
            show_box("NO MEMORY");
        return;
    }
    if (park_k(row) >= 0) {             /* a parked mod: its tick, and its data in the box */
        on = !is_ticked(row);
        set_pick(row, on);
        if (row + 1 < list_n())
            cursor_to(row + 1);
        VIEW_DIRTY((char *)view + 0x38);
        if (on) {
            park_text(&parks[park_k(row)], why, why + sizeof why);
            show_box(why);
        }
        return;
    }
    k = file_k(row);
    on = mode == M_DRIVE ? !files[k].pick : !is_ticked(row);   /* no read here: a tick is never held
                                          * up by a check (CB11 record runs: YES presses during a
                                          * check were lost) */
    if (!set_pick(row, on)) {
        show_box("OVER 256 MODS");
        return;
    }
    count_sel();
    if (row + 1 < list_n())
        cursor_to(row + 1);
    VIEW_DIRTY((char *)view + 0x38);
    if (on && row_reason(&files[k], why, why + sizeof why))
        show_box(why);
}

void dl_page_select(void **f)
{
    int i = (int)*f, r;
    if (!view)
        return;
    if (job.what && i >= I_ACT && i < I_LEFT && !(mode == M_BUILD && i == I_ACT + 3)) {   /* a save is
                                          * running: no other action until it ends (INFO reads only;
                                          * VIEW BUILD / VIEW +DRIVE only switches the list, as on the
                                          * A4's page: decided 2026-12-16) */
        show_box("BUSY: TRY AGAIN");
        return;
    }
    if (i < I_ACT) {
        row_yes();
        return;
    }
    if (i >= I_LEFT) {                   /* as SAMPLES' VIEW RAM (0x400e9062): switch, rebuild, back to the list */
        mode = mode == M_DRIVE ? M_BUILD : M_DRIVE;
        page_rows();                     /* back from BUILD: the file list's ticks, kept in files */
        FOCUS(view, view);
        return;
    }
    i -= I_ACT;
    if (i == 0 || i == 1) {              /* SELECT ALL, DESELECT ALL: the open folder's files, as
                                          * SAMPLES' (0x400e6620: files only, no folder, no depth) */
        for (r = 0; r < list_n(); r++)
            if (!set_pick(r, i == 0)) {
                show_box("OVER 256 MODS");
                break;
            }
        count_sel();
        VIEW_DIRTY((char *)view + 0x38);
    } else if (i == 2)
        ask(mode == M_DRIVE ? "LOAD" : "UNLOAD", mode == M_DRIVE ? P_LOAD : P_UNLOAD);
    else if (i == 3 && mode == M_BUILD)
        do_info();
    else if (i == 4 && mode == M_BUILD)
        ask_forget();
    else if (i == 3 && mode == M_DRIVE) {
        pending = P_CLEAR;
        confirm("CLEAR THE BUILD?");
    } else if (i == NACT_BUILD && mode == M_BUILD && set_differs()) {
        pending = P_RESTART;             /* the working project is kept (restart_tick) */
        confirm("RESTART NOW?");
    } else if (i == 4 && mode == M_DRIVE) {
        if (delete_dir_now()) {          /* as SAMPLES: "DELETE DIR?" over CONFIRM Y/N */
            copy_str(rmdir_name, lrows[cursor_row()].name, sizeof rmdir_name);
            pending = P_RMDIR;
            confirm("DELETE DIR?");
        } else
            ask("DELETE", P_DELETE);
    } else if (i == 5 && mode == M_DRIVE)
        do_move();
}

static int nothing(void)
{
    return 0;
}

static void add_item(void *list, int i, int index)
{
    struct fn l = {{(void *)i, 0}, FN_MGR, (void *)dl_page_label};
    struct fn s = {{(void *)i, 0}, FN_MGR, (void *)dl_page_select};
    struct fn d = {{(void *)i, 0}, i < I_ACT ? FN_MGR : 0, i < I_ACT ? (void *)dl_page_draw : 0};
    struct fn c = {{0, 0}, FN_MGR, (void *)nothing};
    void *it = NEW(0x54);
    ITEM_CTOR(it, &l, &s, &d, &c, index, 8);
    MENU_ADD(list, it);
}

/* (Re)build the list and both panels. In the file list the ticks are the page's own (files[].pick),
 * which start as the saved build on entering MODS and after a change (decided 2026-11-07) and stay
 * across folders (decided 2026-11-08). */
static void page_rows(void)
{
    int i;
    void *right = (char *)view + PANE_RIGHT, *left = (char *)view + PANE_LEFT;
    LIST_CLEAR(view);
    ((int *)view)[11] = ((int *)view)[10];   /* no ticks carried across lists */
    park_rows();                         /* the parked-only rows, fixed until the next rebuild */
    for (i = 0; i < list_n(); i++)
        add_item(view, i + 1, i);
    /* stock's list is never left with no row: its own lists never are (a folder has "..", VIEW
     * RAM its slots), and its label scroll (0x4006dce8, every third UI tick) reads the cursor's
     * row with no count check. LIST_CLEAR (0x40072914) frees the rows but keeps the vector's
     * storage, so on an empty list that read takes a freed row and calls its label through
     * whatever the heap has put there since: an illegal instruction and the OS's fatal halt
     * (FORGET DATA of the build list's last rows, the DV2B emulator runs, 3 in 4 tries, found
     * 2026-11-11). A list never shown with rows reads past a null vector instead (DLP7,
     * 2026-11-07: the UI hung). So a list with no row gets one that says so and does nothing
     * (YES on it changes nothing: it is no file): DL_DIR itself with nothing in it (a folder
     * below it has ".."), or a build list that a CLEAR, UNLOAD or FORGET DATA has emptied, or
     * that has nothing in it. */
    if (!list_n())
        add_item(view, I_EMPTY, 0);
    LIST_CLEAR(right);
    for (i = 0; i < n_acts(); i++)      /* LIST_CLEAR put its cursor on row 0, so it is never left
                                          * on APPLY & RESTART once that row has gone (trace R3) */
        add_item(right, I_ACT + i, -1);
    LIST_CLEAR(left);
    add_item(left, I_LEFT, -1);
    if (mode == M_DRIVE) {
        for (i = 0; i < nlrows; i++)
            if (lrows[i].kind == R_FILE && files[lrows[i].f].pick)
                tick(i, 1);
        cursor_to(0);
    }
    VIEW_DIRTY((char *)view + 0x38);
}

/* The MODS row's select: a new page each time, on DL_DIR itself. The GLOBAL view keeps one child
 * in a single shared_ptr slot (+0x84) that every push replaces, and the view stack holds its own
 * reference while the page shows, so the page and its rows are freed once it is closed and
 * another child is pushed or GLOBAL itself goes. */
void dl_mods_open(void **f)
{
    static const char *const skip[] = {
        "", "SKIPPED: [NO] HELD", "SKIPPED: CRASH", "NO +DRIVE", "OLD DESCRIPTOR",
        "SET UNSTABLE", "OVER 256 LINES", "NO MEMORY"};
    void *menu = *f, *p;
    unsigned sp[2] = {0, 0};
    int busy;
    read_stop();                         /* a read left running when its page closed */
    job_finish();                        /* a save left running when its page closed */
    job_box = 0;                         /* the last page's box went with it */
    view = 0;                            /* the last page (not showing: GLOBAL is) goes */
    if (held[1])
        SP_RELEASE(&held[1]);
    held[0] = held[1] = 0;
    busy = scan();
    build_list();
    mode = M_DRIVE;
    pending = P_NONE;
    p = NEW(PANE_SIZE);
    /* left panel on (+0x508), action panel on (+0x509); with no file and no folder both stay
     * shut, as there is nothing to act on or view (decided 2026-11-07) */
    PANE_CTOR(p, "ModsManager", 0x80, nlrows || npark, nlrows || npark, 0);   /* parked data: VIEW BUILD
                                          * opens for FORGET DATA with /mods empty */
    view = p;
    page_rows();
    dl_call_a0(VIEW_SP, sp, menu, (unsigned)((char *)p + 0x38));
    PUSH(menu, sp);
    held[0] = sp[0];                     /* kept, not released: the background may mark the view */
    held[1] = sp[1];                     /* dirty after the page closes; it goes at the next opening */
    if (busy)
        show_box("NO MEMORY");
    else if (dl_skip_reason && dl_skip_reason < sizeof skip / sizeof skip[0])
        show_box(skip[dl_skip_reason]);
    else if (pj_not_loaded)              /* NO at LOAD PROJECT MODS (proj.h; decided 2026-12-01) */
        show_box("PROJECT MODS NOT LOADED\nSAVES KEEP ITS MOD DATA");
}

static const void *const mods_row[4] = {
    (const void *)dl_mods_label, (const void *)dl_mods_open,
    (const void *)dl_mods_icon, (const void *)nothing,
};

/* ev_key, ev_enc: note the time, take nothing (the page's checks wait QUIET ticks after it) */
int dl_key(void *brain, void *ev)
{
    (void)brain;
    last_input = ticks;
    if (pj_key(ev))                      /* after a project prompt's YES, until the restart (proj.h) */
        return 1;
    return restarting;                   /* after APPLY & RESTART's YES: RESTARTING stays up */
}

int dl_enc(void *brain, void *ev)
{
    (void)brain;
    last_input = ticks;
    return pj_enc(ev);
}

/* ev_settings: GLOBAL's rows are built; MODS goes last */
void dl_settings(void *menu)
{
    core_additem(menu, mods_row);
}

/* from dl_tick: a frame after a change */
unsigned dl_page_now(void)
{
    return ticks;
}

/* The open folder's files are read and checked one at a time in the background (inspect), one
 * folder at a time as the user opens it (a scan of every folder at once would hold the UI task:
 * remote keys expire after 2 s), one every CHECK_EVERY ticks, only while the page's rows are
 * being drawn (within SHOWN ticks of a draw: the page shows); each check marks the view dirty, so
 * its rows are drawn again and the next check follows. (A frame request through ctrl + 0x20 alone
 * doesn't draw the rows: CB11 record run 2026-11-07 22:21, the background stopped after one file.)
 * The view is ours to mark: the page holds its own reference to it (held) until the next MODS
 * opening. A ticked file in another folder is read when a save needs it. */
#define CHECK_EVERY 2
#define SHOWN 10
#define QUIET 20                         /* ticks (1 s) after a key or a turn with no check: a file's
                                          * check holds the UI task, and a key sent meanwhile can
                                          * expire (CB11 unit run 2, 2026-11-08) */

static u32 probed;                       /* the tick check_next last asked for a frame */

static void check_next(void)
{
    if (!view || !lrows || job.what || dl_telos_busy)   /* TELOS's SET has the check (telos.c) */
        return;
    /* A frame asked for SHOWN ticks ago never came: the page has closed (or something covers it)
     * partway through a file's read. The staging buffer goes back, so the route no longer answers
     * "Busy" (T230, 2026-11-09: the page closed at 32/257 left /mods Busy until a power cycle);
     * the file is read again from its start when the page shows again. */
    if (reading && ticks - drawn_at > SHOWN && ticks - probed > SHOWN && (s32)(probed - drawn_at) > 0)
        read_stop();
    if ((!reading && ticks % CHECK_EVERY) || ticks - last_input < QUIET)
        return;
    while (next_check < nlrows && (lrows[next_check].kind != R_FILE || files[lrows[next_check].f].checked))
        next_check++;
    if (next_check >= nlrows)
        return;
    if (ticks - drawn_at > SHOWN) {      /* not drawn lately: ask for a frame; a page that shows */
        if (ticks - probed > SHOWN) {    /* draws its rows (drawn_at), one that doesn't stays still */
            probed = ticks;
            VIEW_DIRTY((char *)view + 0x38);
        }
        return;
    }
    if (!inspect(&files[lrows[next_check].f]))   /* checked (not a stretch of its read, not busy): its
                                                  * row now shows its id or "!"; the frame that */
        VIEW_DIRTY((char *)view + 0x38);          /* draws it keeps drawn_at fresh, so the next follows */
}

/* Does the MODS page show? Drawn within SHOWN ticks, or not yet asked: then a frame is asked
 * for, as check_next asks, and a page that asked and got none SHOWN ticks on has been left (or
 * something covers it). boot.c's crash guard waits for it after a boot that applied sites. */
int dl_page_shown(void)
{
    if (!view)
        return 0;
    if (ticks - drawn_at <= SHOWN)
        return 1;
    if ((s32)(probed - drawn_at) > 0 && ticks - probed > SHOWN)
        return 0;
    if (ticks - probed > SHOWN) {
        probed = ticks;
        VIEW_DIRTY((char *)view + 0x38);
    }
    return 1;
}

/* TELOS (telos.c): a save or FORGET DATA of the page's runs; and a background read gives the
 * staging buffer back before TELOS's SET checks (the file is read again later) */
int dl_page_busy(void)
{
    return job.what != J_NONE;
}

void dl_page_yield(void)
{
    if (!job.what)
        read_stop();
}

/* The route's changes over USB (route.c): dl_fs_gen counts them, and a move leaves its FROM and TO
 * until the page takes them (dl_move_seen). */
extern volatile int dl_move_seen;
extern char dl_move_from[], dl_move_to[];
static unsigned seen_gen;

/* `p` (DL_NAME_MAX + 1 bytes) after a move of `from` to `to`: renamed when it is from or below it */
static void follow_move(char *p, const char *from, const char *to)
{
    char t[DL_NAME_MAX + 1];
    u32 k = dl_strlen(from), n = dl_strlen(p);
    if ((n == k && !dl_strcmp(p, from)) || below(p, from)) {
        if (dl_strlen(to) + n - k > DL_NAME_MAX)
            return;
        copy_str(t, p + k, sizeof t);
        copy_str(p, to, DL_NAME_MAX + 1);
        copy_str(p + dl_strlen(to), t, DL_NAME_MAX + 1 - dl_strlen(to));
    }
}

/* DL_DIR "/" rel is a folder: its parent lists it as one. Under dl_lock. */
static int folder_there(const char *rel)
{
    char parent[DL_NAME_MAX + 1];
    const char *b = base_of(rel);
    struct dl_ent *ents;
    int n, i, r = 0;
    copy_str(parent, rel, (u32)(b - rel) > 0 ? (u32)(b - rel) : 1);
    n = dl_list_dir(parent, 0, 0);
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents)
        return 1;                        /* no memory: keep the folder */
    n = dl_list_dir(parent, ents, n);
    for (i = 0; i < n && !r; i++)
        r = ents[i].dir && !dl_strcmp(ents[i].name, b);
    dl_free(ents);
    return r;
}

/* After a change over USB: the page's files and its open folder follow a move, the open folder
 * goes up while it is gone (a move or DELETE DIR over USB), and the folder is read again, as after
 * the page's own changes. Not while a save runs: a move waits for it (the route answers "Busy"). */
static void follow_route(void)
{
    unsigned g;
    int i;
    if (!job.what && seen_agen != dl_active_gen) {   /* /mods/active written over TELOS (telos.c) */
        char keep[DL_NAME_MAX + 1];
        seen_agen = dl_active_gen;
        if (lrows) {                     /* the page has been opened: its build again, its folder kept */
            copy_str(keep, cwd, sizeof keep);
            if (scan() == 0 && keep[0]) {
                dl_lock();
                i = folder_there(keep);
                dl_unlock();
                if (i) {
                    copy_str(cwd, keep, sizeof cwd);
                    for (depth = 0, i = 0; cwd[i]; i++)
                        depth += cwd[i] == '/';
                    depth++;
                    read_folder();
                }
            }
            build_list();
            if (view) {
                page_rows();
                cursor_to(0);
            }
            redraw = 1;
        }
    }
    if (job.what || (seen_gen == dl_fs_gen && dl_move_seen))
        return;
    dl_lock();
    if (!dl_move_seen) {
        for (i = 0; i < nfiles; i++)
            follow_move(files[i].name, dl_move_from, dl_move_to);
        follow_move(cwd, dl_move_from, dl_move_to);
        dl_move_seen = 1;
    }
    g = dl_fs_gen;
    if (lrows)
        while (cwd[0] && !folder_there(cwd)) {
            i = (int)(base_of(cwd) - cwd);
            cwd[i > 0 ? i - 1 : 0] = 0;
        }
    dl_unlock();
    seen_gen = g;
    if (!lrows)                          /* the page hasn't been opened */
        return;
    for (depth = 0, i = 0; cwd[0] && cwd[i]; i++)
        depth += cwd[i] == '/';
    depth += cwd[0] != 0;
    if (read_folder())
        return;
    if (view) {
        page_rows();
        cursor_to(0);
    }
    redraw = 1;
}

/* The background's share of the UI task (decided 2026-11-09, T230): the check's and the save's
 * work on a tick is timed with the bus clock (DTCN0, dl.h "boot time"), and the work then rests
 * for WORK_SHARE - 1 times as long, so it takes at most 1/WORK_SHARE of the UI task whatever the
 * card's speed, and stock's UI event queue drains between stretches. A tick is 50 ms (20 a
 * second). On the unit, 257 files read one every 2 ticks held the UI task long enough that a
 * remote key was refused as busy (queue over 16) and never reached ev_key to start QUIET; the
 * emulator's faster card hid it. */
#ifndef DL_BUS_NOW                        /* (tests/drive_check_tick_host.c has its own) */
#define DL_BUS_NOW() (*(volatile u32 *)0xfc07000c)
#endif
#define WORK_SHARE 4
#define TICK_US 50000u
static u32 rest_until;                   /* the tick the background may work again */

/* APPLY & RESTART, RESTART_TICKS after its YES: the box shows that long (as stock's SUCCESS!
 * REBOOTING), and YES's release, and a remote key's status after it, are answered before the
 * reset (the A4's emulator gate's first try reset inside the remote tap, 2026-11-16). Then the
 * working project is kept as it is now (core_project_keep: written to the +Drive as stock's OS
 * upgrade writes it before its reboot, mod fields included), before any lock is held. Then the
 * crash guard comes off, since the restart is the user's and the running set got this far
 * (boot.c keeps it on while the page shows after a boot that applied sites), then dl_lock, held
 * for good, so no route upload or page write is cut between its ekFS calls, then core_restart,
 * which waits for the +Drive and the panel link and UART, and resets. An upload the route hasn't
 * committed is dropped, as at a power cut. As the A4 loader's (decided 2026-11-16). */
#define RESTART_TICKS 40                 /* 2 s */
#define RESTART_DRAWN 2                  /* ticks a box shown again gets to be drawn before the reset */

void dl_guard_off(void);

static void restart_tick(void)
{
    void *ctrl;
    if (!restarting)
        return;
    ctrl = view ? *(void **)((char *)view + 0x64) : 0;
    if (ctrl && !dl_win_up(ctrl, restart_box) && dl_page_shown()) {
        restart_box = show_box(RESTART_TEXT);   /* closed by itself: RESTARTING... until the reset */
        restart_shown = ticks;
    }
    if (ticks - restart_asked < RESTART_TICKS || ticks - restart_shown < RESTART_DRAWN)
        return;                          /* the last frame drawn, the one the reset leaves, has the box */
    core_project_keep();
    dl_lock();
    dl_guard_off();
    core_restart();
}

void dl_page_tick(void *ctrl)
{
    ticks++;
    dl_readers_poll(ticks);
    follow_route();
    if ((s32)(ticks - rest_until) >= 0) {
        u32 t0 = DL_BUS_NOW(), us;
        check_next();
        if (job.what && (reading || !(ticks % CHECK_EVERY)) && ticks - last_input >= QUIET)
            job_step();                  /* a file being read goes on each tick it may work */
        us = dl_bus_us(t0, DL_BUS_NOW());
        rest_until = ticks + 1 + (us > 10 * TICK_US ? 10 * TICK_US : us) * (WORK_SHARE - 1) / TICK_US;
    }
    publish_check();
    job_boxes();
    if (redraw) {
        redraw = 0;
        *((volatile u8 *)ctrl + 0x20) = 1;
    }
    restart_tick();
}
