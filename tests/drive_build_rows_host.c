/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The MODS page's build list (page.c build_rows) after the page's folder changes and after the
 * route's changes over USB, built for the computer: tests/test_drive_page.py builds it with the
 * host's cc and drives it. The FCR emulator run (2026-11-09) drew one mod three times in VIEW
 * BUILD after the page had changed folder: read_folder gave build_rows new, zeroed memory and
 * only some of its callers made the build list again.
 * stdin: the +Drive's DL_DIR as paths below it, one a line (a folder ends in "/"; "PATH@" a
 * pointer of the library to the entry of its own name, "PATH@NAME" one to .lib/NAME, lib.h), then "--",
 * then the saved build (/mods/active's names, in order), one a line, then "--", then requests:
 *   open REL      the page opens the folder REL ("" DL_DIR itself), as go() and the opening do
 *   mv FROM|TO    a move over USB (route.c move: the tree changes, dl_move_from/to are set),
 *                 then the page's next tick (follow_route)
 *   build         the build list's labels, as VIEW BUILD shows them -> "BUILD l1|l2|..."
 *   drive         the open folder's rows, label and right-hand column -> "DRIVE l1=c1|l2=c2|..."
 *   check         the background check's progress as /mods/.status shows it -> "CHECK n/N FOLDER"
 *   checked PATH  the background check has read PATH (no id learnt)
 *   id PATH|ID    a check has named PATH's mod ID (the save's)
 *   boot PATH|ID  the boot's record of PATH holds ID (the mod's id, or dlink's path prefix),
 *                 as the page's opening reads it (boot_record)
 *   info N        INFO's box on build row N (from 0) -> "INFO line1~line2~..."
 *   store HEX     /mods/.store's bytes, as the page's opening reads them (parks_from); the build
 *                 list then shows the parked mods not on it after the build's rows
 *   build         (above) a row with saved data ends "=* WORD" ("=*" a parked mod's own row)
 *   forget ID|ID  park.c's FORGET DATA of those mods on the last store -> "FORGET HEX" (or -1)
 *   setid N ID    the set's record N names ID (a site refusal's other mod)
 *   reason C A D  the "!" box of refusal code C, arg A, detail D (the rest of the line), against
 *                 the set's records -> "REASON line1~line2"
 *   inuse PATH    the Drive payload table keeps PATH's payload (skip.h dl_payload_held: in use)
 *   update PATH   PATH.new is there: an upload over the file in use waits for the next boot
 *                 (the three take effect at the page's next folder read: "open")
 *   delwhy PATH   DELETE's refusal of PATH alone (delete_why) -> "DELWHY text" or "DELWHY ok"
 *   binfo N       INFO's box on build row N with its payload line (do_info) -> "INFO ..."
 *   bcols         the build list's rows and right-hand column -> "BCOLS l1=c1|l2=c2|..."
 *   jobstart TEXT a save starts, its box TEXT (job_box_show) -> "WINBOX TEXT"
 *   boxgone       stock's timer closes every box shown so far
 *   jobtick       a tick of the page shown (job_boxes): a box or window it shows -> "WINBOX ..."
 *                 or "WINCONFIRM line1"
 *   jobend TEXT   the job ends with result TEXT ("-": the saved build differs, RESTART TO APPLY?)
 *   pending       the confirm window's action -> "PENDING n"
 * Only the functions these call are stubbed; the rest of page.c is linked against nothing and
 * never runs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mods/drive-loader-ar2/page.c"
static void out_text_fwd(const char *kind, const char *t);
/* per-project mods (proj.h): off here, as on a boot that placed no +Drive storage */
u8 pj_not_loaded;
int pj_key(void *ev) { (void)ev; return 0; }
int pj_enc(void *ev) { (void)ev; return 0; }
int pj_guarded(void) { return 0; }
void pj_forget_rekey(u8 **p, s32 *len) { (void)p; (void)len; }
void pj_forgot(const u8 *lay, u32 len) { (void)lay; (void)len; }
/* telos.c's (drive-loader-ar2 0.13): its writes of /mods/active and its SET's check */
volatile unsigned dl_active_gen;
volatile u8 dl_telos_busy;
#include "../mods/drive-loader-ar2/park.c"

u32 dl_crc32_add(u32 c, const u8 *p, u32 n)   /* dlink.c's, which isn't linked here */
{
    int k;
    while (n--)
        for (c ^= *p++, k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
    return c;
}

/* win.c's, for the job's boxes: each box or window is up until "boxgone" */
static int wins_made, wins_gone;
void *dl_win_box(void *ctrl, const char *t)
{
    (void)ctrl;
    out_text_fwd("WINBOX", t);
    return (void *)(long)++wins_made;
}
void *dl_win_confirm(void *ctrl, const char *line1, const char *line2, dl_win_fn inv)
{
    (void)ctrl, (void)line2, (void)inv;
    out_text_fwd("WINCONFIRM", line1);
    return (void *)(long)++wins_made;
}
int dl_win_up(void *ctrl, const void *win)
{
    (void)ctrl;
    return (long)win > wins_gone;
}
static void *fake_ctrl[64];               /* the page's view: +0x64 its controller */

static u8 store_hex[65536];
static s32 store_n;
static struct dl_status set_recs[DL_MAX_MODS];

static void out_text(const char *kind, const char *t)
{
    printf("%s ", kind);
    for (; *t; t++)
        putchar(*t == '\n' ? '~' : *t);
    printf("\n");
}

static void out_text_fwd(const char *kind, const char *t) { out_text(kind, t); }

static char tree[64][DL_NAME_MAX + 2];
static int ntree;

/* DL_DIR "/" rel's entries, one level, as fs.c's */
int dl_list_dir(const char *rel, struct dl_ent *out, int max)
{
    int i, k = 0;
    size_t a = strlen(rel);
    for (i = 0; i < ntree; i++) {
        const char *t = tree[i], *rest, *slash;
        if (!t[0] || (a && (strncmp(t, rel, a) || t[a] != '/')))
            continue;
        rest = t + (a ? a + 1 : 0);
        slash = strchr(rest, '/');
        if (!*rest || (slash && slash[1]))
            continue;
        if (out && k < max) {
            const char *at = strchr(rest, '@');
            size_t n = slash ? (size_t)(slash - rest) : at ? (size_t)(at - rest) : strlen(rest);
            memcpy(out[k].name, rest, n);
            out[k].name[n] = 0;
            out[k].dir = slash != 0;
            out[k].size = slash ? 0 : at ? 4 + (int)strlen(at + 1) : 100;
        }
        k++;
    }
    return out ? (k < max ? k : max) : k;
}

/* a pointer's "@" part, for a path DL_DIR "/" rel, or 0 */
static const char *ptr_of(const char *path)
{
    size_t d = strlen(DL_DIR "/"), k;
    int i;
    if (strncmp(path, DL_DIR "/", d))
        return 0;
    path += d;
    k = strlen(path);
    for (i = 0; i < ntree; i++)
        if (!strncmp(tree[i], path, k) && tree[i][k] == '@')
            return tree[i] + k + 1;
    return 0;
}
static char ptr_data[DL_PTR_MAX + 1];
int dl_fs_open(dl_file *f, const char *path, int write)
{
    const char *p = ptr_of(path);
    (void)f;
    if (write || !p)
        return -1;
    snprintf(ptr_data, sizeof ptr_data, "LIB:%s", p);
    return 0;
}
int dl_fs_read(dl_file *f, void *buf, unsigned n)
{
    unsigned k = (unsigned)strlen(ptr_data);
    (void)f;
    if (n > k)
        n = k;
    memcpy(buf, ptr_data, n);
    return (int)n;
}
void dl_fs_close(dl_file *f) { (void)f; }

static int locked, guard_off, kept;
void dl_lock(void) { locked++; }
void dl_unlock(void) { locked--; }
/* APPLY & RESTART's calls (page.c restart_tick): the keep before any lock, then the guard */
void dl_guard_off(void) { guard_off = 1; }
void core_project_keep(void) { kept = !locked && !guard_off; }
void core_restart(void)                  /* never returns: the script ends here */
{
    printf("RESTART kept=%d locked=%d guard_off=%d\n", kept, locked, guard_off);
    exit(0);
}
/* the Drive payload table's answers and the pending updates, by path below DL_DIR */
static char inuse[8][DL_NAME_MAX + 2], updates[8][DL_NAME_MAX + 2];
static int ninuse, nupdates;
static int listed(char (*v)[DL_NAME_MAX + 2], int n, const char *path, const char *tail)
{
    size_t d = strlen(DL_DIR "/"), t = strlen(tail), k = strlen(path);
    int i;
    if (strncmp(path, DL_DIR "/", d) || k < d + t || strcmp(path + k - t, tail))
        return 0;
    for (i = 0; i < n; i++)
        if (strlen(v[i]) == k - d - t && !strncmp(v[i], path + d, k - d - t))
            return 1;
    return 0;
}
int dl_payload_held(const char *path, int dir) { return !dir && listed(inuse, ninuse, path, ""); }
static const char *ptr_of(const char *path);
int dl_fs_file_size(const char *path)
{
    size_t k = strlen(path);
    const char *p;
    if (k > 4 && !strcmp(path + k - 4, DL_NEW))
        return listed(updates, nupdates, path, DL_NEW) ? 100 : -1;
    if ((p = ptr_of(path)) != 0)
        return 4 + (int)strlen(p);
    return 100;
}
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }   /* zeroed, as boot.c's */
void dl_free(void *p) { free(p); }
void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
u32 dl_status_n;                         /* no boot records */
struct dl_choice *dl_boot_choice;
struct dl_status *dl_status;
char (*dl_detail)[32];
/* route.c's */
volatile unsigned dl_fs_gen;
volatile int dl_move_seen = 1;
char dl_move_from[DL_NAME_MAX + 1], dl_move_to[DL_NAME_MAX + 1];

/* the tree after a move of `from` to `to` (a file, or a folder with what is below it) */
static void tree_move(const char *from, const char *to)
{
    char t[DL_NAME_MAX + 2];
    size_t k = strlen(from);
    int i;
    for (i = 0; i < ntree; i++)
        if (!strncmp(tree[i], from, k) && (tree[i][k] == 0 || tree[i][k] == '/')) {
            snprintf(t, sizeof t, "%s%s", to, tree[i] + k);
            strcpy(tree[i], t);
        }
}

static void open_folder(const char *rel)
{
    int i;
    copy_str(cwd, rel, sizeof cwd);
    for (depth = 0, i = 0; cwd[0] && cwd[i]; i++)
        depth += cwd[i] == '/';
    depth += cwd[0] != 0;
    if (read_folder())
        printf("no memory\n");
}

int main(void)
{
    static char line[140000];
    int i, part = 0;
    files = calloc(64, sizeof *files);   /* the saved build, as scan() takes it from active */
    fcap = 64;
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "--")) {
            if (++part == 2)
                break;
            continue;
        }
        if (!part && ntree < 64)
            strcpy(tree[ntree++], line);
        else if (part == 1 && nfiles < 64) {
            copy_str(files[nfiles].name, line, sizeof files[nfiles].name);
            files[nfiles].pick = files[nfiles].on = 1;
            nfiles++;
        }
    }
    open_folder("");                     /* dl_mods_open: scan, then build_list */
    build_list();
    mode = M_DRIVE;
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "open ", 5) || !strcmp(line, "open"))
            open_folder(line[4] ? line + 5 : "");
        else if (!strncmp(line, "mv ", 3)) {
            char *to = strchr(line + 3, '|');
            if (!to)
                continue;
            *to++ = 0;
            tree_move(line + 3, to);
            copy_str(dl_move_from, line + 3, sizeof dl_move_from);
            copy_str(dl_move_to, to, sizeof dl_move_to);
            dl_move_seen = 0;
            dl_fs_gen++;
            follow_route();
        } else if (!strncmp(line, "checked ", 8) || !strncmp(line, "id ", 3) || !strncmp(line, "boot ", 5)) {
            char *arg = strchr(line, ' ') + 1, *id = strchr(arg, '|');
            int f;
            if (id)
                *id++ = 0;
            f = find_file(arg);
            if (f < 0)
                continue;
            if (line[0] == 'c')
                files[f].checked = 1;
            else if (line[0] == 'i')
                copy_str(files[f].id, id ? id : "", sizeof files[f].id);
            else {
                static struct dl_choice bc;
                static struct dl_status bs;
                static char bd[1][32];
                copy_str(bc.name, arg, sizeof bc.name);
                memset(&bs, 0, sizeof bs);
                bs.state = DL_ST_LOADED;
                strncpy(bs.id, id ? id : "", DL_ID_MAX - 1);
                dl_boot_choice = &bc;
                dl_status = &bs;
                dl_detail = bd;
                dl_status_n = 1;
                files[f].id[0] = 0;
                boot_record(&files[f]);
                dl_status_n = 0;
            }
        } else if (!strncmp(line, "inuse ", 6) && ninuse < 8) {
            strcpy(inuse[ninuse++], line + 6);
        } else if (!strncmp(line, "update ", 7) && nupdates < 8) {
            strcpy(updates[nupdates++], line + 7);
        } else if (!strcmp(line, "bcols")) {   /* the build list's rows with their right-hand column */
            char t[16];
            mode = M_BUILD;
            printf("BCOLS");
            for (i = 0; i < nbuild; i++) {
                row_column(i, t, t + sizeof t);
                printf("%c%s=%s", i ? '|' : ' ', (const char *)dl_page_text(i + 1), t);
            }
            printf("\n");
            mode = M_DRIVE;
        } else if (!strncmp(line, "delwhy ", 7)) {
            int f = find_file(line + 7);
            const char *why = f >= 0 ? delete_why(&f, 1) : "?";
            printf("DELWHY %s\n", why ? why : "ok");
        } else if (!strncmp(line, "binfo ", 6)) {
            static char t[192];
            char *c;
            int row = atoi(line + 6);
            if (row < 0 || row >= nbuild)
                continue;
            info_text(&files[build_rows[row]], t, t + sizeof t);
            pay_info(&files[build_rows[row]], t, t + sizeof t);
            for (c = t; *c; c++)
                if (*c == '\n')
                    *c = '~';
            printf("INFO %s\n", t);
        } else if (!strncmp(line, "info ", 5)) {
            char t[160], *c;
            int row = atoi(line + 5);
            if (row < 0 || row >= nbuild)
                continue;
            info_text(&files[build_rows[row]], t, t + sizeof t);
            for (c = t; *c; c++)
                if (*c == '\n')
                    *c = '~';
            printf("INFO %s\n", t);
        } else if (!strncmp(line, "store ", 6)) {
            const char *h = line + 6;
            for (store_n = 0; h[0] && h[1] && store_n < (s32)sizeof store_hex; h += 2) {
                unsigned v;
                sscanf(h, "%2x", &v);
                store_hex[store_n++] = (u8)v;
            }
            parks_from(store_hex, store_n);
        } else if (!strncmp(line, "forget ", 7)) {
            static u8 out[65536];
            const char *ids[16];
            char *p = line + 7;
            int n = 0;
            s32 k;
            while (p && n < 16) {
                ids[n++] = p;
                p = strchr(p, '|');
                if (p)
                    *p++ = 0;
            }
            k = dl_park_forget(store_hex, (u32)store_n, ids, n, out);
            printf("FORGET ");
            if (k < 0)
                printf("-1");
            for (i = 0; i < k; i++)
                printf("%02x", out[i]);
            printf("\n");
        } else if (!strncmp(line, "setid ", 6)) {
            char *id;
            int n = (int)strtol(line + 6, &id, 10);
            if (n >= 0 && n < DL_MAX_MODS && *id)
                copy_str(set_recs[n].id, id + 1, DL_ID_MAX);
        } else if (!strncmp(line, "reason ", 7)) {
            char t[160], *d;
            int c = (int)strtol(line + 7, &d, 10);
            u32 a = (u32)strtoul(d, &d, 0);
            reason(t, t + sizeof t, c, a, *d ? d + 1 : "", set_recs, DL_MAX_MODS);
            out_text("REASON", t);
        } else if (!strncmp(line, "parkinfo ", 9)) {
            char t[160];
            int k = atoi(line + 9);
            if (k >= 0 && k < npark) {
                park_text(&parks[k], t, t + sizeof t);
                out_text("PARKINFO", t);
            }
        } else if (!strncmp(line, "jobstart ", 9)) {
            static char vbuf[0x80];
            *(void **)(vbuf + 0x64) = fake_ctrl;
            view = vbuf;
            job.what = J_LOAD;
            job_box_show(line + 9);
        } else if (!strcmp(line, "boxgone")) {
            wins_gone = wins_made;
        } else if (!strcmp(line, "jobtick")) {
            ticks++;
            drawn_at = ticks;                /* the page shows */
            job_boxes();
        } else if (!strncmp(line, "jobend ", 7)) {
            job_end(strcmp(line + 7, "-") ? line + 7 : 0);
        } else if (!strcmp(line, "pending")) {
            printf("PENDING %d\n", pending);
        } else if (!strcmp(line, "check")) {
            publish_check();
            printf("CHECK %d/%d %s\n", dl_check_n, dl_check_all, dl_check_dir);
        } else if (!strcmp(line, "drive")) {
            char t[16];
            printf("DRIVE");
            for (i = 0; i < nlrows; i++) {
                row_column(i, t, t + sizeof t);
                printf("%c%s=%s", i ? '|' : ' ', (const char *)dl_page_text(i + 1), t);
            }
            printf("\n");
        } else if (!strcmp(line, "acts")) {   /* the build list's action panel rows */
            mode = M_BUILD;
            printf("ACTS");
            for (i = 0; i < n_acts(); i++)
                printf("%c%s", i ? '|' : ' ', (const char *)dl_page_text(I_ACT + i));
            printf("\n");
            mode = M_DRIVE;
        } else if (!strncmp(line, "restart ", 8)) {   /* YES on its confirm (do_restart without the
                                                         * box), then n ticks of restart_tick */
            int n = atoi(line + 8);
            restarting = 1;
            restart_asked = ticks;
            printf("KEY %d\n", dl_key(0, 0));
            while (n-- > 0) {
                ticks++;
                restart_tick();
            }
            printf("WAITING kept=%d locked=%d guard_off=%d\n", kept, locked, guard_off);
        } else if (!strcmp(line, "restartyes")) {   /* YES on its confirm, as the page takes it */
            static char vbuf[0x80];
            *(void **)(vbuf + 0x64) = fake_ctrl;
            view = vbuf;
            do_restart();
        } else if (!strcmp(line, "restarttick")) {  /* a tick of the page: shown, restart_tick */
            ticks++;
            drawn_at = ticks;
            restart_tick();
        } else if (!strcmp(line, "build")) {
            mode = M_BUILD;
            park_rows();                 /* as page_rows makes them with the list's rows */
            printf("BUILD");
            for (i = 0; i < list_n(); i++) {
                char t[16];
                int star = row_column(i, t, t + sizeof t);
                printf("%c%s", i ? '|' : ' ', (const char *)dl_page_text(i + 1));
                if (star)
                    printf("=*%s%s", t[0] ? " " : "", t);
            }
            printf("\n");
            mode = M_DRIVE;
        }
    }
    return 0;
}
