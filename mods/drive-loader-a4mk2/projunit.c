/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3 (drive-loader-ar2 0.15's): per-project mods and storage, the unit's half (proj.h, PROJECTS.md): the
 * .projects files, the migration, the converter's table, the project, save and slot events, the
 * prompts (LOAD PROJECT MODS, LOAD PROJECT MOD DATA) and FORGET DATA's entry. */
#include "proj.h"
#include "fs.h"
#include "skip.h"
#include "win.h"
#include <analog-four-mk2/system.h>
#include <analog-four-mk2/store.h>
#include <analog-four-mk2/moments.h>
#include <analog-four-mk2/screen.h>

/* ---- core's per-project hooks ---------------------------------------------------------------------
 * Every call to the per-project core goes through this block (core-a4mk2's README, "Mod
 * storage"), so a change of that API changes only these lines. */
#define PJ_SLOT() core_project_slot()
#define PJ_IMAGE_ID() core_project_layout_id()
#define PJ_GUARD(on) core_store_guard(on)
#define PJ_GUARDED() core_store_guarded()
#define PJ_SLOT_FROM(how) CORE_SLOT_FROM(how)
static void hooks_on(void)
{
    core_store_guard_auto(1);
}
/* the stored item's mod bytes and generation (core-a4mk2 store.c: a stored sound's copy of live
 * +0xd4, +0xd5, +0xe0, +0xe1 at +8 from them, SOUND_GEN; a stored kit's KIT_SPARE, its 16 bytes,
 * the ID, then the generation) */
#define PJ_SOUND_BIT_BYTE(j) ((j) < 2 ? 0xdc + (j) : 0xe6 + (j))
#define PJ_SOUND_GEN 0xf3
#define PJ_KIT_SPARE 0x5b0
#define PJ_KIT_GEN (PJ_KIT_SPARE + 16 + 4)

extern struct dl_choice *dl_boot_choice;
extern u8 *pj_live_lay_boot;             /* boot.c: the live layout's .store bytes as written */
extern u32 pj_live_lay_boot_n;
int dl_write_active(const struct dl_choice *ch, int n);   /* boot.c */
void dl_guard_off(void);                 /* boot.c */

u8 pj_mode, pj_not_loaded;
u32 pj_stats[4];

static struct pj_table table;            /* the converter's: read-only once the boot built it */
static u32 legacy_id;
static u32 live_id;                      /* the layout an unguarded save records now */
static u8 *live_lay;                     /* its .store bytes (the heap) */
static u32 live_lay_n;
#define LIVE_IDS (DS_MAX_IDS + 3)        /* the ID, its 15, and past a full list the flashed one and a FORGET */
static u32 live_anc[LIVE_IDS];           /* the running layout's ID and its ancestors, and FORGET's */
static u32 nlive_anc;
static int after_slot = -1;              /* the slot a YES restarted for */
static u8 boot_load = 1;                 /* the next ev_project is the boot's own load */

/* ---- files below DL_DIR ---------------------------------------------------------------------------- */
static void path_of(char *out, const char *name)
{
    const char *d = DL_DIR;
    u32 k = 0;
    while (*d)
        out[k++] = *d++;
    out[k++] = '/';
    while (*name && k < DL_PATH_MAX - 5)
        out[k++] = *name++;
    out[k] = 0;
}

/* name whole into the heap -> its length, -1 missing or unreadable, -2 no memory */
static s32 read_whole(const char *name, u8 **out, u32 max)
{
    char path[DL_PATH_MAX];
    dl_file f;
    s32 size, r;
    *out = 0;
    path_of(path, name);
    size = dl_fs_file_size(path);
    if (size < 0 || (u32)size > max)
        return -1;
    *out = dl_alloc((u32)size + 1);
    if (!*out)
        return -2;
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, path, 0) ? -1 : dl_fs_read(&f, *out, (u32)size);
    dl_fs_close(&f);
    if (r != size) {
        dl_free(*out);
        *out = 0;
        return -1;
    }
    return size;
}

/* name written whole. The A4's store makes an open-for-write file the file only at its close, over
 * any old one of that name (fs.h), so a failed write leaves the old file. -> 0, or -1 */
static int write_whole(const char *name, const void *p, u32 n)
{
    char path[DL_PATH_MAX];
    dl_file f;
    int r;
    path_of(path, name);
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, path, 1);
    if (!r)
        r = dl_fs_write(&f, p, n);
    dl_fs_close(&f);
    if (!r && dl_fs_file_size(path) != (int)n)
        r = -1;
    if (r)
        pj_stats[3]++;
    return r ? -1 : 0;
}

static void remove_file(const char *name)
{
    char path[DL_PATH_MAX];
    path_of(path, name);
    dl_fs_delete(path);
}

static int has_file(const char *name)
{
    char path[DL_PATH_MAX];
    path_of(path, name);
    return dl_fs_file_size(path) >= 0;
}

static void hex8(char *at, u32 v)
{
    int i;
    for (i = 7; i >= 0; i--, v >>= 4)
        at[i] = "0123456789abcdef"[v & 15];
    at[8] = '\n';
}

static u32 unhex8(const u8 *p, u32 n)
{
    u32 v = 0, i;
    for (i = 0; i < 8 && i < n; i++)
        v = v << 4 | (u32)(p[i] <= '9' ? p[i] - '0' : (p[i] | 0x20) - 'a' + 10);
    return v;
}

/* ---- the known index on the +Drive ---------------------------------------------------------------- */
static void known_add(const u8 *lay, u32 n)
{
    u8 *ix, *nx;
    u32 len;
    s32 k = read_whole(PJ_DIR "/" PJ_KNOWN, &ix, DS_MAX_FILE * 4);
    nx = pj_known_add(k > 0 ? ix : 0, k > 0 ? (u32)k : 0, lay, n, &len);
    dl_free(ix);
    if (nx)
        write_whole(PJ_DIR "/" PJ_KNOWN, nx, len);
    dl_free(nx);
}

static void known_drop(u32 id)
{
    u8 *ix, *nx;
    u32 len;
    s32 k = read_whole(PJ_DIR "/" PJ_KNOWN, &ix, DS_MAX_FILE * 4);
    if (k <= 0)
        return;
    nx = pj_known_drop(ix, (u32)k, id, &len);
    dl_free(ix);
    if (nx)
        write_whole(PJ_DIR "/" PJ_KNOWN, nx, len);
    dl_free(nx);
}

/* the layout file of id, written from bytes when it isn't there, and indexed */
static void layout_put(u32 id, const u8 *lay, u32 n)
{
    char name[24];
    pj_layout_name(name, id);
    if (has_file(name))
        return;
    if (!write_whole(name, lay, n))
        known_add(lay, n);
}

/* ---- the slots' layouts (each entry's or image record's ID, for the sweep) ------------------------ */
#define SLOT_UNREAD 0xFFFFFFFFu
static u32 slot_layout[PJ_SLOTS];        /* 0 no entry, SLOT_UNREAD before the scan reaches it */
static int scan_at;                      /* the next slot the background reads, PJ_SLOTS when done */
static u8 sweep_due;

static int entry_read(int slot, struct pj_entry *e)
{
    char name[16];
    u8 *p;
    s32 n;
    int r;
    dl_memset(e, 0, sizeof *e);
    pj_entry_name(name, slot);
    n = read_whole(name, &p, 0x10000);
    r = n > 0 && !pj_entry_decode(p, (u32)n, e) && e->slot == slot ? 0 : -1;
    dl_free(p);
    if (r)
        pj_entry_free(e);
    return r;
}

static void entry_remove(int slot)
{
    char name[16];
    pj_entry_name(name, slot);
    remove_file(name);
    if (slot_layout[slot])
        sweep_due = 1;
    slot_layout[slot] = 0;
}

static void entry_write(int slot, u32 layout, const struct dl_choice *list, int n, u8 flags)
{
    struct pj_entry e;
    char name[16];
    u8 *p;
    u32 len;
    e.slot = (u8)slot;
    e.flags = flags;
    e.layout = layout;
    e.list = (struct dl_choice *)list;
    e.n = n;
    p = pj_entry_encode(&e, &len);
    if (!p)
        return;
    pj_entry_name(name, slot);
    if (!write_whole(name, p, len)) {
        if (slot_layout[slot] && slot_layout[slot] != layout)
            sweep_due = 1;
        slot_layout[slot] = layout;
    }
    dl_free(p);
}

/* the slot's image carries layout (a known one's ID), and no entry with a list names it: an image
 * record keeps its file through the sweep (Transfer wrote the slot, or a guarded SAVE AS copied one) */
static void image_write(int slot, u32 layout)
{
    if (layout == live_id)
        layout_put(live_id, live_lay, live_lay_n);
    entry_write(slot, layout, 0, 0, PJ_IMAGE);
}

/* the layout files no entry or image record names go, but L0 and the live one (S5), and leave the
 * index */
static void sweep(void)
{
    struct dl_ent *ents;
    int n, i, k;
    sweep_due = 0;
    for (k = 0, pj_stats[1] = 0; k < PJ_SLOTS; k++)   /* .status: the slots with an entry or record */
        if (slot_layout[k] && slot_layout[k] != SLOT_UNREAD)
            pj_stats[1]++;
    n = dl_list_dir(PJ_DIR, 0, 0);
    if (n <= 0)
        return;
    ents = dl_alloc((u32)n * sizeof *ents);
    if (!ents)
        return;
    n = dl_list_dir(PJ_DIR, ents, n);
    for (i = 0; i < n; i++) {
        char name[24];
        u32 id;
        if (ents[i].dir || ents[i].name[0] != 'L' || dl_strlen(ents[i].name) != 9)
            continue;
        id = unhex8((const u8 *)ents[i].name + 1, 8);
        if (id == legacy_id || id == live_id)
            continue;
        for (k = 0; k < PJ_SLOTS && slot_layout[k] != id; k++)
            ;
        if (k < PJ_SLOTS)
            continue;
        pj_layout_name(name, id);
        remove_file(name);
        for (k = 0; k < (int)table.n && !(table.l[k].id == id && table.l[k].moved); k++)
            ;
        if (k == (int)table.n)           /* one the loader repacked to leads from a build's places to the next's */
            known_drop(id);
    }
    dl_free(ents);
}

/* ---- the running set ------------------------------------------------------------------------------- */
static const struct dl_choice *run_list(int *n)
{
    *n = dl_boot_choice ? (int)dl_status_n : 0;
    return dl_boot_choice;
}

static int is_live(u32 id)
{
    u32 i;
    if (!id)
        return 0;
    for (i = 0; i < nlive_anc; i++)
        if (live_anc[i] == id)
            return 1;
    return 0;
}

/* a library entry's staged CRC, as /mods/active names it (boot.c dl_read_open and dl_read_more, read
 * through a heap buffer: the CRC is the whole file's past it) */
static s32 have(const char *name, u32 *crc)
{
    struct dl_reader rd;
    u8 *buf;
    int r;
    char path[DL_PATH_MAX];
    path_of(path, name);
    if (dl_fs_file_size(path) < 0)
        return -1;
    buf = dl_alloc(0x8000);
    if (!buf || dl_read_open(&rd, name) < 0) {
        dl_free(buf);
        return -1;
    }
    while (!(r = dl_read_more(&rd, buf, 0x8000)))
        ;
    dl_free(buf);
    if (r != 1 && r != -2)
        return -1;
    *crc = ~rd.st.crc;
    return 0;
}

/* ---- the prompt ------------------------------------------------------------------------------------
 * Stock's own confirm window and message box (win.h; decided 2026-12-02: as stock's project load
 * prompt, no list of mods): LOAD PROJECT MODS / AND RESTART? Y/N, or LOAD PROJECT MOD DATA / AND
 * RESTART? Y/N when only the layout differs or the project has no entry; YES's RESTARTING and the
 * report after it are message boxes. Stock's window takes the keys; its answer comes to answer().
 * The window waits until no stock window has been up for SETTLE ticks: stock takes away what it finds
 * over the panel when LOAD OK closes (the PRJ7 emulator spike, 2026-12-02: pushed at the load's tick,
 * the window never showed). One gone unanswered is shown again, at most RESHOWS times, then as NO. */
enum { Q_NONE, Q_MODS, Q_DATA, Q_RESTART };
#define LIST_MAX 64
static u8 ask;                           /* the prompt up: Q_* */
static u8 layout_only;
#define SETTLE 10                        /* 0.5 s with no stock window up before the prompt's shows */
#define RESHOWS 3
static u8 ask_seen;                      /* the window was seen on the controller's list */
static u8 show_due;                      /* the window waits to be shown (settle: ticks with none of stock's) */
static u8 settle, reshows;
static void *ask_win;                    /* the confirm window, until its answer */
static int ask_slot = -1;
static u32 ask_layout;                   /* the layout file YES puts in place */
static struct pj_entry ask_entry;        /* Q_MODS: the project's list */
static struct pj_line *lines;            /* the report's lines (heap), LIST_MAX */
static int nlines;
static u32 restart_at;
static u32 ticks;
static void *ctrl_last;
static char box_text[24];                /* the report's box: BOX_HOLD ticks after the boot's load, */
static u8 box_due, box_settle;           /* then once no stock window has been up for SETTLE ticks */
static u32 box_at;
#define BOX_HOLD 60                      /* 3 s: past the stock UI's stall at the first load after a boot */

static void close_ask(void)
{
    ask = Q_NONE;
    ask_win = 0;
    show_due = 0;
    pj_entry_free(&ask_entry);
}

static void list_from(const struct dl_choice *want, int nwant)
{
    const struct dl_choice *run;
    int nrun;
    if (!lines)
        lines = dl_alloc(LIST_MAX * sizeof *lines);
    run = run_list(&nrun);
    nlines = lines ? pj_diff(want, nwant, run, nrun, have, lines, LIST_MAX) : 0;
    if (nlines > LIST_MAX)
        nlines = LIST_MAX;
}

int pj_prompt_up(void)
{
    return ask != Q_NONE;
}

int pj_guarded(void)
{
    return pj_mode && (PJ_GUARDED() || pj_not_loaded);
}

/* YES: the project's list and layout go live, then APPLY & RESTART's restart (page.c restart_tick).
 * A layout the live one reads (the live one, or an ancestor) stays as .store: the project loaded
 * unguarded, so the working project core_project_keep writes carries the live layout, which the
 * next boot's layout reads too. Any other: its file over .store, and the guarded load kept the
 * project's saved bytes and header in the working project. */
static void yes(void)
{
    char name[24];
    u8 *lay;
    s32 n;
    dl_lock();
    if (ask == Q_MODS)
        dl_write_active(ask_entry.list, ask_entry.n);
    if (!is_live(ask_layout)) {
        pj_layout_name(name, ask_layout);
        n = read_whole(name, &lay, DS_MAX_FILE);
        if (n > 0)
            write_whole(DL_STORE, lay, (u32)n);
        dl_free(lay);
    }
    {
        char t[9];
        hex8(t, (u32)ask_slot);
        write_whole(PJ_DIR "/" PJ_AFTER, t, 9);
    }
    dl_unlock();
    pj_entry_free(&ask_entry);
    ask = Q_RESTART;
    ask_win = 0;
    restart_at = ticks + 40;             /* 2 s, as APPLY & RESTART (page.c RESTART_TICKS) */
    dl_win_box(ctrl_last, "RESTARTING");
}

/* NO: the running mods stay, and core's guard keeps the project's saved mod data as saved */
/* A layout the live one reads (live, or an ancestor) loaded unguarded and stays so: the live project
 * holds its saved bytes, and its saves and the working copy keep them. Core's guard would keep the
 * stored project's mod bytes as they were before the load. Any other is guarded by core already. */
static void no(void)
{
    if (!is_live(ask_layout) && !PJ_GUARDED())
        PJ_GUARD(1);
    pj_not_loaded = 1;
    close_ask();
}

/* the confirm window's answer (stock calls it with YES or NO, in the UI task) */
static void answer(void **f, int y)
{
    (void)f;
    if (ask != Q_MODS && ask != Q_DATA)
        return;
    ask_win = 0;
    if (y & 0xff)
        yes();
    else
        no();
}

static void ask_later(void)
{
    show_due = 1;
    settle = 0;
}

static void show_ask(void)
{
    ask_seen = 0;
    ask_win = dl_win_confirm(ctrl_last, layout_only ? "LOAD PROJECT MOD DATA" : "LOAD PROJECT MODS",
                             "AND RESTART? Y/N", answer);
    if (!ask_win)                        /* no window (no memory): as NO */
        no();
}

/* while a prompt is up its window, stock's, has the keys; after YES nothing does until the restart */
int pj_key(void *ev)
{
    (void)ev;
    return ask == Q_RESTART;
}

int pj_enc(void *ev)
{
    (void)ev;
    return ask == Q_RESTART;
}

/* ---- the project load ------------------------------------------------------------------------------ */
static u8 load_due;
static u8 load_new;

void dl_project(int how, unsigned dropped)
{
    (void)dropped;
    load_due = 1;
    load_new = how == CORE_PROJECT_NEW;
}

/* the entry's layout reads the image: it is the layout or one of its ancestors */
static int entry_reads(const struct pj_entry *e, u32 img)
{
    u32 i, k;
    if (!img)
        return 0;
    if (img == e->layout)
        return 1;
    if (e->layout == live_id)
        return is_live(img);
    for (k = 0; k < table.n; k++)
        if (table.l[k].id == e->layout)
            for (i = 0; i < table.l[k].nanc; i++)
                if (table.l[k].anc[i] == img)
                    return 1;
    return 0;
}

static int has_layout(u32 id)
{
    char name[24];
    pj_layout_name(name, id);
    return has_file(name);
}

/* a known layout reading img, as YES's .store: -> its ID, 0 none. One indexed with no file (note_prev) is none. */
static u32 known_of(u32 img)
{
    u32 k, i;
    for (k = 0; img && k < table.n; k++) {
        if (table.l[k].id == img && has_layout(img))
            return img;
        for (i = 0; i < table.l[k].nanc; i++)
            if (table.l[k].anc[i] == img && has_layout(table.l[k].id))
                return table.l[k].id;
    }
    return 0;
}

/* after a YES's restart: what is still not as the project had it (?, !, and the boot's refusals and
 * drops). A line the library no longer has stays in the boot's set as dropped (dlink.c), with the
 * entry's CRC, so the diff passes it as running: the boot's state counts it. A line the diff counted
 * already (the entry names another version) is not counted again. */
static void report(const struct pj_entry *e)
{
    const struct dl_choice *run;
    int nrun, i, j, k = 0;
    list_from(e->list, e->n);
    for (i = 0; i < nlines; i++)
        if (lines[i].sym == PJ_GONE || lines[i].sym == PJ_OTHER)
            dl_memcpy(&lines[k++], &lines[i], sizeof *lines);   /* not a struct copy: gcc makes that a memcpy call, which no mod exports */
    run = run_list(&nrun);
    for (i = 0; i < nrun && k < LIST_MAX && lines; i++)
        if (dl_status && (dl_status[i].state == DL_ST_REFUSED || dl_status[i].state == DL_ST_DROPPED)) {
            const char *s = run[i].name;
            u32 n;
            j = pj_find_line(e->list, e->n, s);
            if (j >= 0 && e->list[j].crc != run[i].crc)
                continue;
            if (s[0] == '.' && s[1] == 'l' && s[2] == 'i' && s[3] == 'b' && s[4] == '/')
                s += 5;
            n = dl_strlen(s);
            if (n > sizeof lines[k].name - 4)
                n = sizeof lines[k].name - 4;
            lines[k].sym = 'E';
            lines[k].name[0] = (char)('0' + dl_status[i].code / 10);
            lines[k].name[1] = (char)('0' + dl_status[i].code % 10);
            lines[k].name[2] = ' ';
            dl_memcpy(lines[k].name + 3, s, n);
            lines[k].name[3 + n] = 0;
            k++;
        }
    nlines = k;
    if (k) {                             /* a count, not the names (decided 2026-12-02) */
        const char *w = k == 1 ? " MOD FAILED TO LOAD" : " MODS FAILED TO LOAD";
        char *at = box_text;
        if (k >= 10)
            *at++ = (char)('0' + k / 10);
        *at++ = (char)('0' + k % 10);
        dl_memcpy(at, w, dl_strlen(w) + 1);
        box_due = 1;
        box_settle = 0;
        box_at = ticks + BOX_HOLD;
    }
}

static void on_load(void)
{
    struct pj_entry e;
    int slot = PJ_SLOT(), boot = boot_load, has, nrun;
    u32 img = PJ_IMAGE_ID(), lay;
    const struct dl_choice *run = run_list(&nrun);
    boot_load = 0;
    pj_not_loaded = 0;
    if (ask != Q_NONE && ask != Q_RESTART)
        close_ask();                     /* a prompt left up by a load before this one */
    if (load_new || ask == Q_RESTART)
        return;
    has = slot >= 0 && slot < PJ_SLOTS && !entry_read(slot, &e);
    if (has && !entry_reads(&e, img)) {
        if (!boot) {                     /* Transfer or SysEx wrote the slot since: stale */
            pj_entry_free(&e);
            entry_remove(slot);
            has = 0;
        } else if (!is_live(img)) {      /* the boot's load is the working copy, not the slot's */
            slot_layout[slot] = e.layout;    /* image: the entry stays, this load asks as none */
            pj_entry_free(&e);
            has = 3;
        } else if (!is_live(e.layout)) { /* the working copy carries the live layout: as today */
            slot_layout[slot] = e.layout;
            pj_entry_free(&e);
            if (PJ_GUARDED())
                PJ_GUARD(0);
            return;
        }                                /* else the live layout reads both: as an entry that reads it */
    }
    if (slot >= 0 && slot < PJ_SLOTS && has != 3)
        slot_layout[slot] = has ? e.layout : 0;
    if (has && e.flags & PJ_IMAGE) {     /* an image record: the image's layout is kept already */
        pj_entry_free(&e);
        has = 2;
    }
    if (has == 1) {
        int same = pj_same_list(e.list, e.n, run, nrun);
        if (is_live(e.layout) && (same || boot)) {
            if (PJ_GUARDED())
                PJ_GUARD(0);
            if (boot && after_slot == slot)
                report(&e);
            pj_entry_free(&e);
            return;
        }
        ask_entry = e;
        ask_slot = slot;
        ask_layout = e.layout;
        layout_only = (u8)same;
        ask = Q_MODS;
        reshows = 0;
        ask_later();
        return;
    }
    lay = is_live(img) ? 0 : known_of(img);
    if (!has && !boot && slot >= 0 && slot < PJ_SLOTS && (lay || (img && is_live(img))))
        image_write(slot, lay ? lay : live_id);
    if (lay) {
        ask_slot = slot;
        ask_layout = lay;
        layout_only = 1;
        ask = Q_DATA;
        reshows = 0;
        ask_later();
        return;
    }
    if (PJ_GUARDED())                    /* unknown or no layout: it loads as today, zeroed */
        PJ_GUARD(0);
}

/* ---- saves and slot events (queued from the job task, done at the tick) ---------------------------- */
#define Q_LEN 8
struct ev {
    u8 kind;                             /* CORE_SAVE_* or 0x80 | CORE_SLOT_* */
    u8 guarded;
    short slot, src;
};
static struct ev q[Q_LEN];
static volatile u32 q_in, q_out;
static short save_src;
static u8 save_guarded;

static void push(u8 kind, int slot, int src, int guarded)
{
    u32 i = q_in;
    if (i - q_out >= Q_LEN)
        return;                          /* a burst past 8: the stale check catches it at the load */
    q[i % Q_LEN].kind = kind;
    q[i % Q_LEN].slot = (short)slot;
    q[i % Q_LEN].src = (short)src;
    q[i % Q_LEN].guarded = (u8)guarded;
    q_in = i + 1;
}

void dl_project_save(unsigned pre, unsigned how)
{
    if (!pj_mode)
        return;
    if (pre) {
        save_src = (short)PJ_SLOT();
        save_guarded = (u8)(PJ_GUARDED() || pj_not_loaded);   /* the project's list stays its entry */
        return;
    }
    if (!(how & CORE_SAVE_FAILED) && CORE_SAVE_SLOT(how) < PJ_SLOTS)
        push((u8)CORE_SAVE_KIND(how), (int)CORE_SAVE_SLOT(how), save_src,
             CORE_SAVE_KIND(how) != CORE_SAVE_NEW && save_guarded);
}

void dl_project_slot(int slot, unsigned how)
{
    if (pj_mode && !(how & CORE_SLOT_FAILED) && slot >= 0 && slot < PJ_SLOTS)
        push((u8)(0x80 | CORE_SLOT_KIND(how)), slot, (int)PJ_SLOT_FROM(how), 0);
}

static void live_entry(int slot)
{
    const struct dl_choice *run;
    int nrun;
    run = run_list(&nrun);
    layout_put(live_id, live_lay, live_lay_n);
    entry_write(slot, live_id, run, nrun, 0);
}

static void copy_entry(int from, int to)
{
    struct pj_entry e;
    if (from >= 0 && from < PJ_SLOTS && from != to && !entry_read(from, &e)) {
        entry_write(to, e.layout, e.list, e.n, e.flags);
        pj_entry_free(&e);
    } else if (from != to)
        entry_remove(to);
}

static void do_event(const struct ev *v)
{
    if (v->kind == (0x80 | CORE_SLOT_CLEARED) || v->kind == (0x80 | CORE_SLOT_INIT))
        entry_remove(v->slot);
    else if (v->kind == (0x80 | CORE_SLOT_PASTED))
        copy_entry(v->src, v->slot);     /* 255, unknown: the target's entry goes */
    else if (!v->guarded)
        live_entry(v->slot);             /* SAVE, SAVE AS, a new project's first save */
    else if (v->kind == CORE_SAVE_OTHER)
        copy_entry(v->src, v->slot);     /* a guarded SAVE AS: the copy takes its source's entry */
}

/* ---- FORGET DATA ---------------------------------------------------------------------------------- */
void pj_forget_rekey(u8 **p, s32 *len)
{
    u8 *n;
    u32 k;
    if (!pj_mode || *len <= 0)
        return;
    n = pj_rekey(*p, (u32)*len, &k);
    if (!n)
        return;
    dl_free(*p);
    *p = n;
    *len = (s32)k;
}

static void live_from(const u8 *lay, u32 n)
{
    struct ds_state *st = ds_decode(lay, n);
    u8 *c = dl_alloc(n);
    u32 i;
    if (!st || !c) {
        ds_state_free(st);
        dl_free(c);
        return;
    }
    dl_memcpy(c, lay, n);
    dl_free(live_lay);
    live_lay = c;
    live_lay_n = n;
    live_id = st->id;
    {                                    /* the new ID and its ancestors first, then what was there */
        u32 was[LIVE_IDS], nwas = nlive_anc, k;
        dl_memcpy(was, live_anc, sizeof was);
        nlive_anc = 0;
        live_anc[nlive_anc++] = st->id;
        for (i = 0; i < st->nids && nlive_anc < LIVE_IDS; i++)
            if (!is_live(st->ids[i]))
                live_anc[nlive_anc++] = st->ids[i];
        for (k = 0; k < nwas && nlive_anc < LIVE_IDS; k++)
            if (!is_live(was[k]))
                live_anc[nlive_anc++] = was[k];
    }
    ds_state_free(st);
}

void pj_forgot(const u8 *lay, u32 len)
{
    int slot;
    if (!pj_mode)
        return;
    live_from(lay, len);
    slot = PJ_SLOT();
    dl_lock();
    if (slot >= 0 && slot < PJ_SLOTS)
        live_entry(slot);
    else
        layout_put(live_id, live_lay, live_lay_n);
    dl_unlock();
}

/* ---- the converter: ev_store_adopt ------------------------------------------------------------------ */
/* A sound or kit of a layout this build doesn't read loads with its fields zeroed; when a known
 * layout wrote it, its bits go to the live layout's places. Only the bits the conversion owns are
 * set (raw: init slot 0), so other handlers' fields stay as they set them. */
void dl_store_adopt(unsigned scope, void *live, const unsigned char *src, unsigned id)
{
    u8 bits[PJ_KIT_BYTES], mask[PJ_KIT_BYTES];
    u32 n, i, gen, run;
    if (!pj_mode || !id || (scope != STORE_SOUND && scope != STORE_KIT))
        return;
    if (scope == STORE_SOUND) {
        n = PJ_SOUND_BYTES;
        for (i = 0; i < n; i++)
            bits[i] = src[PJ_SOUND_BIT_BYTE(i)];
        gen = src[PJ_SOUND_GEN];
    } else {
        n = PJ_KIT_BYTES;
        for (i = 0; i < n; i++)
            bits[i] = src[PJ_KIT_SPARE + i];
        gen = src[PJ_KIT_GEN];
    }
    if (!pj_convert(&table, (int)scope, id, gen, bits, mask))
        return;
    for (i = 0; i < 8 * n; i += run) {   /* each run of written bits, at most 32 at a time */
        u32 v = 0, k;
        if (!(mask[i >> 3] & 0x80 >> (i & 7))) {
            run = 1;
            continue;
        }
        for (run = 0; i + run < 8 * n && run < 32 && mask[(i + run) >> 3] & 0x80 >> ((i + run) & 7); run++)
            ;
        for (k = 0; k < run; k++)
            v = v << 1 | (bits[(i + k) >> 3] >> (7 - ((i + k) & 7)) & 1);
        core_store_set(scope << 28 | run << 22 | i, live, 0, v);
    }
}

/* ---- the boot and the tick ------------------------------------------------------------------------- */

/* The layout that ran until this boot, where the sounds' or the kits' generation, live or flashed, changed: indexed
 * with no file, as no project may have been saved under it. The converter reads what it saved (a sound, the working
 * project) and, where a build took over its repack, finds an older build's places through it (proj.c same_places). */
static void note_prev(void)
{
    struct ds_state *a = dl_store_prev ? ds_decode(dl_store_prev, dl_store_prev_n) : 0;
    struct ds_state *b = a ? ds_decode(live_lay, live_lay_n) : 0;
    int i, moved = 0;
    for (i = 0; b && i < 2; i++)
        moved |= a->gen[i] != b->gen[i] || a->fgen[i] != b->fgen[i];
    if (moved && a->id != b->id)
        known_add(dl_store_prev, dl_store_prev_n);
    ds_state_free(b);
    ds_state_free(a);
}

void pj_boot(void)
{
    char path[DL_PATH_MAX];
    u8 *p;
    s32 n;
    u32 i;
    if (!pj_live_lay_boot || dl_skip_reason != DL_SKIP_NONE)
        return;
    live_from(pj_live_lay_boot, pj_live_lay_boot_n);
    for (i = 0; i < dl_store_out.nanc && nlive_anc < LIVE_IDS; i++)
        if (!is_live(dl_store_out.anc[i]))
            live_anc[nlive_anc++] = dl_store_out.anc[i];
    if (!live_lay)
        return;
    path_of(path, PJ_DIR);
    dl_fs_mkdir(path);
    n = read_whole(PJ_DIR "/" PJ_LEGACY, &p, 64);
    if (n >= 8) {
        legacy_id = unhex8(p, (u32)n);
    } else {                             /* the first boot: today's layout is L0, every project's */
        char t[9];
        legacy_id = live_id;
        layout_put(live_id, live_lay, live_lay_n);
        hex8(t, legacy_id);
        write_whole(PJ_DIR "/" PJ_LEGACY, t, 9);
        pj_stats[2] = 1;
    }
    dl_free(p);
    n = read_whole(PJ_DIR "/" PJ_AFTER, &p, 64);
    if (n >= 8) {
        after_slot = (int)unhex8(p, (u32)n);
        remove_file(PJ_DIR "/" PJ_AFTER);
    }
    dl_free(p);
    note_prev();
    n = read_whole(PJ_DIR "/" PJ_KNOWN, &p, DS_MAX_FILE * 4);
    if (n > 0) {
        if (pj_table_build(&table, p, (u32)n, live_lay, live_lay_n, &dl_store_flashed))
            dl_memset(&table, 0, sizeof table);
    }
    dl_free(p);
    pj_stats[0] = table.n;
    for (i = 0; i < PJ_SLOTS; i++)
        slot_layout[i] = SLOT_UNREAD;
    scan_at = 0;
    hooks_on();
    pj_mode = 1;
}

void pj_tick(void *ctrl)
{
    ctrl_last = ctrl;
    ticks++;
    if (!pj_mode)
        return;
    if (ask == Q_RESTART) {
        if (ticks - restart_at < 0x80000000u) {
            core_project_keep();
            dl_lock();
            dl_guard_off();
            core_restart();
        }
        return;
    }
    if (ask_win) {                       /* gone without an answer (once seen up): shown again */
        if (dl_win_up(ctrl, ask_win))
            ask_seen = 1;
        else if (ask_seen) {
            ask_win = 0;
            if (++reshows > RESHOWS)
                no();
            else
                ask_later();
        }
    }
    if (show_due) {
        if (core_stock_overlay() & CORE_OVERLAY_WINDOW)
            settle = 0;
        else if (++settle >= SETTLE) {
            show_due = 0;
            show_ask();
        }
    }
    if (box_due && !show_due && !ask_win && ticks - box_at < 0x80000000u) {
        if (core_stock_overlay() & CORE_OVERLAY_WINDOW)
            box_settle = 0;
        else if (++box_settle >= SETTLE) {
            box_due = 0;
            dl_win_box(ctrl, box_text);
        }
    }
    if (load_due) {
        load_due = 0;
        dl_lock();
        on_load();
        dl_unlock();
    }
    while (q_out != q_in) {
        struct ev v = q[q_out % Q_LEN];
        q_out++;
        dl_lock();
        do_event(&v);
        dl_unlock();
    }
    if (scan_at < PJ_SLOTS) {            /* one entry a tick: the sweep's map */
        struct pj_entry e;
        dl_lock();
        if (slot_layout[scan_at] == SLOT_UNREAD) {
            slot_layout[scan_at] = entry_read(scan_at, &e) ? 0 : e.layout;
            pj_entry_free(&e);
            if (slot_layout[scan_at])
                pj_stats[1]++;
        }
        dl_unlock();
        if (++scan_at == PJ_SLOTS)
            sweep_due = 1;
    } else if (sweep_due) {
        dl_lock();
        sweep();
        dl_unlock();
    }
}
