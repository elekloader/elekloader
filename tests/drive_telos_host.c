/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2 0.13's TELOS SysEx (telos.c), built for the computer over a made-up ekFS
 * (paths below DL_DIR, folders made by the files in them or by `dir`), with the MODS page's
 * check stubbed: a file whose text holds "REFUSE" is refused (code 17, arg 5, detail "x"), the
 * rest load. tests/test_drive_telos.py builds it with the host's cc and drives it.
 * stdin, one request a line:
 *   file REL TEXT     DL_DIR "/" REL holds TEXT ("|" a newline)
 *   dir REL           an empty folder
 *   strictdirs        from here a file is written only into a folder that is there (the raw store)
 *   boot REL STATE CODE   the boot's record of REL (DL_ST_*, DL_R_*)
 *   held REL          REL's mod runs with its payload kept: in use
 *   pagebusy 0|1      the MODS page saves a build (dl_page_busy)
 *   sendfail N        the next N sends find stock's sender busy
 *   sx HEX            one SysEx message in from USB (iface 0x02): dl_telos_sysex
 *   din HEX           ... from DIN (iface 0x08)
 *   tick N            N ticks of the UI task (dl_telos_tick)
 *   tree              -> "TREE rel=size ..." (sorted; folders as "rel/")
 *   cat REL           -> "CAT text" ("|" a newline) or "CAT none"
 *   busy              -> "BUSY telos staging"
 * Out: "OUT HEX" (USB) or "DIN HEX" for each reply sent, "CHECK n name ..." for each check
 * started and its lines, "RESTART" (then the program ends) at core_restart. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mods/drive-loader-ar2/dl.h"
#include "../mods/drive-loader-ar2/fs.h"
#include "../mods/drive-loader-ar2/skip.h"

s32 dl_telos_sysex(const unsigned char *msg, s32 len, s32 iface);
void dl_telos_tick(void);
extern volatile u8 dl_telos_busy;

void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
static int locked;
void dl_lock(void)
{
    if (locked)
        printf("LOCK TWICE\n");
    locked++;
}
void dl_unlock(void) { locked--; }
u32 dl_crc32_add(u32 c, const u8 *p, u32 n)
{
    u32 k;
    while (n--)
        for (c ^= *p++, k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    return c;
}
u32 dl_crc32(const u8 *p, u32 n) { return ~dl_crc32_add(~0u, p, n); }

/* ---- the made-up ekFS: paths below DL_DIR ---- */
#define MAXF 1024
static struct { char rel[DL_NAME_MAX + 8]; char *data; unsigned n; int dir; } fsn[MAXF];
static int nfs;

static int find(const char *rel)
{
    int i;
    for (i = 0; i < nfs; i++)
        if (fsn[i].rel[0] && !strcmp(fsn[i].rel, rel))
            return i;
    return -1;
}

static const char *rel_of(const char *path)
{
    size_t k = strlen(DL_DIR);
    if (!strncmp(path, DL_DIR, k) && path[k] == '/')
        return path + k + 1;
    if (!strcmp(path, DL_DIR))
        return "";
    return 0;
}

static int add(const char *rel, int dir)
{
    int i = find(rel);
    char parent[DL_NAME_MAX + 8], *s;
    if (i >= 0)
        return i;
    strcpy(parent, rel);
    if ((s = strrchr(parent, '/')) != 0) {      /* its folders too */
        *s = 0;
        add(parent, 1);
    }
    for (i = 0; i < nfs && fsn[i].rel[0]; i++)
        ;
    if (i == nfs)
        nfs++;
    memset(&fsn[i], 0, sizeof fsn[i]);
    strcpy(fsn[i].rel, rel);
    fsn[i].dir = dir;
    return i;
}

static void put(const char *rel, const char *data, unsigned n)
{
    int i = add(rel, 0);
    free(fsn[i].data);
    fsn[i].data = malloc(n + 1);
    memcpy(fsn[i].data, data, n);
    fsn[i].n = n;
}

int dl_fs_file_size(const char *p)
{
    const char *r = rel_of(p);
    int i = r ? find(r) : -1;
    return i < 0 || fsn[i].dir ? -1 : (int)fsn[i].n;
}
int dl_fs_delete(const char *p)
{
    const char *r = rel_of(p);
    int i = r ? find(r) : -1;
    if (i < 0 || fsn[i].dir)
        return -1;
    free(fsn[i].data);
    fsn[i].rel[0] = 0;
    return 0;
}
int dl_fs_rmdir(const char *p)
{
    const char *r = rel_of(p);
    int i = r ? find(r) : -1, k;
    size_t n;
    if (i < 0 || !fsn[i].dir)
        return -1;
    n = strlen(r);
    for (k = 0; k < nfs; k++)
        if (fsn[k].rel[0] && !strncmp(fsn[k].rel, r, n) && fsn[k].rel[n] == '/')
            return -1;
    fsn[i].rel[0] = 0;
    return 0;
}
int dl_fs_rename(const char *a, const char *b)
{
    const char *ra = rel_of(a), *rb = rel_of(b);
    int i = ra ? find(ra) : -1;
    if (i < 0 || !rb || find(rb) >= 0)
        return -1;
    strcpy(fsn[i].rel, rb);
    return 0;
}
/* "strictdirs": as the raw store (0.21), a file is written only into a folder that is there */
static int strict_dirs;
static int parent_missing(const char *rel)
{
    char parent[DL_NAME_MAX + 8], *s;
    int i;
    if (!strict_dirs)
        return 0;
    strcpy(parent, rel);
    if ((s = strrchr(parent, '/')) == 0)
        return 0;
    *s = 0;
    i = find(parent);
    return i < 0 || !fsn[i].dir;
}
struct hf { int i; unsigned at; };
int dl_fs_open(dl_file *f, const char *p, int write)
{
    struct hf *h = (struct hf *)(void *)f;
    const char *r = rel_of(p);
    h->i = r ? find(r) : -1;
    h->at = 0;
    if (write && r && parent_missing(r))
        return h->i = -1;
    if (write && r) {
        put(r, "", 0);
        h->i = find(r);
    }
    return h->i < 0 ? -1 : 0;
}
int dl_fs_write(dl_file *f, const void *buf, unsigned n)
{
    struct hf *h = (struct hf *)(void *)f;
    if (h->i < 0)
        return -1;
    fsn[h->i].data = realloc(fsn[h->i].data, fsn[h->i].n + n + 1);
    memcpy(fsn[h->i].data + fsn[h->i].n, buf, n);
    fsn[h->i].n += n;
    return 0;
}
void dl_fs_close(dl_file *f) { (void)f; }
int dl_fs_read(dl_file *f, void *buf, unsigned n)
{
    struct hf *h = (struct hf *)(void *)f;
    unsigned k;
    if (h->i < 0)
        return -1;
    k = fsn[h->i].n - h->at < n ? fsn[h->i].n - h->at : n;
    memcpy(buf, fsn[h->i].data + h->at, k);
    h->at += k;
    return (int)k;
}
int dl_fs_size(dl_file *f)
{
    struct hf *h = (struct hf *)(void *)f;
    return h->i < 0 ? -1 : (int)fsn[h->i].n;
}
void dl_fs_seek(dl_file *f, unsigned at)
{
    struct hf *h = (struct hf *)(void *)f;
    h->at = h->i >= 0 && at > fsn[h->i].n ? fsn[h->i].n : at;
}
const char *dl_status_now(void) { return "drive-loader route\nhost status\n"; }   /* route.c's */
int dl_fs_mkdir(const char *p)
{
    const char *r = rel_of(p);
    if (!r || find(r) >= 0)
        return -1;
    add(r, 1);
    return 0;
}
s32 dl_read_active(char **text)
{
    int i = find("active");
    *text = 0;
    if (i < 0 || !fsn[i].n)
        return 0;
    *text = calloc(1, fsn[i].n + 1);
    memcpy(*text, fsn[i].data, fsn[i].n);
    return (s32)fsn[i].n;
}

int dl_list_dir(const char *rel, struct dl_ent *out, int max)
{
    int i, k = 0;
    size_t n = strlen(rel);
    if (!locked)
        printf("LIST UNLOCKED\n");
    for (i = 0; i < nfs; i++) {
        const char *r = fsn[i].rel, *rest;
        if (!r[0])
            continue;
        if (n) {
            if (strncmp(r, rel, n) || r[n] != '/')
                continue;
            rest = r + n + 1;
        } else
            rest = r;
        if (strchr(rest, '/'))
            continue;
        if (out && k < max) {
            strncpy(out[k].name, rest, DL_SEG_MAX);
            out[k].name[DL_SEG_MAX] = 0;
            out[k].dir = (unsigned char)fsn[i].dir;
            out[k].size = fsn[i].dir ? 0 : (int)fsn[i].n;
        }
        k++;
    }
    return out && k > max ? max : k;
}

s32 dl_read_file(const char *name, u8 *buf, u32 max)
{
    int i = find(name);
    if (i < 0 || fsn[i].dir)
        return -1;
    if (fsn[i].n > max)
        return -2;
    memcpy(buf, fsn[i].data, fsn[i].n);
    return (s32)fsn[i].n;
}

/* the page's reads: one call reads it whole */
int dl_read_open(struct dl_reader *rd, const char *name)
{
    char path[DL_PATH_MAX];
    memset(rd, 0, sizeof *rd);
    snprintf(path, sizeof path, "%s/%s", DL_DIR, name);
    if (dl_fs_file_size(path) < 0)
        return -1;
    ((struct hf *)(void *)&rd->f)->i = find(name);
    rd->open = 1;
    return 0;
}
int dl_read_more(struct dl_reader *rd, u8 *buf, u32 max)
{
    int i = ((struct hf *)(void *)&rd->f)->i;
    rd->open = 0;
    rd->st.got = fsn[i].n;
    rd->st.crc = dl_crc32_add(~0u, (u8 *)fsn[i].data, fsn[i].n);
    if (fsn[i].n > max)
        return -2;
    memcpy(buf, fsn[i].data, fsn[i].n);
    return 1;
}
void dl_read_close(struct dl_reader *rd) { rd->open = 0; }

/* /mods/active's lines: "name crc", "#" comments */
int dl_parse_active(const char *text, u32 len, struct dl_choice *out)
{
    int n = 0;
    u32 i = 0;
    while (i < len) {
        u32 e = i, sp;
        while (e < len && text[e] != '\n')
            e++;
        for (sp = e; sp > i && text[sp - 1] != ' '; sp--)
            ;
        if (text[i] != '#' && sp > i + 1) {
            if (out) {
                memset(&out[n], 0, sizeof out[n]);
                memcpy(out[n].name, text + i, sp - 1 - i);
                out[n].crc = (u32)strtoul(text + sp, 0, 16);
            }
            n++;
        }
        i = e + 1;
    }
    return n;
}

/* the stage */
static unsigned char stage[4096];
unsigned char *volatile dl_stage_at = stage;
volatile unsigned dl_stage_len = sizeof stage;
static int staging;
int dl_staging_take_idle(unsigned now, unsigned stall)
{
    (void)now, (void)stall;
    if (staging)
        return 0;
    staging = 1;
    return 1;
}
void dl_staging_give(void) { staging = 0; }
u8 dl_stage_top;
int dl_area(u32 desc, u32 *lo, u32 *hi) { (void)desc; *lo = 0; *hi = 0; return -1; }
const unsigned char core_desc[16] = {'E', 'L', 'K', 'D', 0, 0, 0, 1, 0, 0, 0, 16, 1, 2, 3, 4};   /* its size at +8 */

/* the commit (route.c's dl_commit_file): over <rel>, or <rel>.new when held */
static char heldp[16][DL_NAME_MAX + 8];
static int nheld;
int dl_payload_held(const char *path, int dir)
{
    const char *r = rel_of(path);
    int i;
    for (i = 0; r && !dir && i < nheld; i++)
        if (!strcmp(heldp[i], r))
            return 1;
    return 0;
}
volatile unsigned dl_fs_gen;
/* dstore.c's ds_decode: the harness takes a .store whose bytes start DLST (protocol 3's STORE PUT) */
struct ds_state { int x; };
static struct ds_state ds_one;
struct ds_state *ds_decode(const u8 *p, u32 n) { return n >= 4 && !memcmp(p, "DLST", 4) ? &ds_one : 0; }
void ds_state_free(struct ds_state *st) { (void)st; }
int dl_commit_file(const char *rel, const unsigned char *src, unsigned n, int *pending)
{
    char r[DL_NAME_MAX + 8], path[DL_PATH_MAX + 8];
    snprintf(path, sizeof path, "%s/%s", DL_DIR, rel);
    *pending = dl_payload_held(path, 0);
    snprintf(r, sizeof r, "%s%s", rel, *pending ? ".new" : "");
    if (parent_missing(r))
        return 1;                            /* route.c's commit_to: 1, the open failed */
    put(r, (const char *)src, n);
    dl_fs_gen++;
    return 0;
}

/* the boot's records */
static struct dl_status st_[16];
static struct dl_choice ch_[16];
struct dl_status *dl_status;
struct dl_choice *dl_boot_choice;
u32 dl_status_n;

/* the check, stubbed */
static int cn, cnext;
static int cbad[DL_MAX_MODS];
static struct dl_status *cst;
static char (*cdet)[32];
int dl_check_start(u32 desc, int n, u8 *buf, u32 max, struct dl_status *st, char (*det)[32],
                   char (*ver)[DL_VER_MAX])
{
    (void)desc, (void)buf, (void)max, (void)ver;
    cn = n;
    cnext = 0;
    cst = st;
    cdet = det;
    printf("CHECK %d", n);
    return 0;
}
int dl_check_step_buf(const struct dl_choice *ch, s32 len, u32 crc)
{
    printf(" %s", ch->name);
    if (!staging)
        printf("(NOSTAGE)");
    cbad[cnext] = len < 0 || crc != ch->crc || (len >= 6 && memmem(stage, (size_t)len, "REFUSE", 6) != 0);
    cnext++;
    return cn - cnext;
}
int dl_check_finish(void)
{
    int i, ok = 0;
    printf("\n");
    for (i = 0; i < cn; i++) {
        memset(&cst[i], 0, sizeof cst[i]);
        cst[i].state = cbad[i] ? DL_ST_REFUSED : DL_ST_LOADED;
        if (cbad[i]) {
            cst[i].code = DL_R_ROOM;
            cst[i].arg = 5;
            strcpy(cdet[i], "x");
        }
        ok += !cbad[i];
    }
    return ok;
}
void dl_check_cancel(void) {}

/* the page, the core */
static unsigned now_;
static int page_busy;
unsigned dl_page_now(void) { return now_; }
int dl_page_busy(void) { return page_busy; }
void dl_page_yield(void) {}
void dl_guard_off(void) { printf("GUARD OFF\n"); }
void core_project_keep(void) { printf("KEEP\n"); }
void core_restart(void)
{
    printf("RESTART\n");
    exit(0);
}
static int sendfail;
static int sent(const char *what, int len, const unsigned char *msg)
{
    int i;
    if (sendfail > 0) {
        sendfail--;
        return 0;
    }
    if (len > 512) {                     /* core's senders refuse a message over 512 bytes */
        printf("TOO LONG %d\n", len);
        return 0;
    }
    printf("%s ", what);
    for (i = 0; i < len; i++)
        printf("%02x", msg[i]);
    printf("\n");
    return 1;
}
int core_midi_try_send(int len, const unsigned char *msg) { return sent("OUT", len, msg); }
int core_midi_din_try_send(int len, const unsigned char *msg) { return sent("DIN", len, msg); }

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(void)
{
    static char line[16384];
    static unsigned char msg[8192];
    dl_status = st_;
    dl_boot_choice = ch_;
    while (fgets(line, sizeof line, stdin)) {
        char *c;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "file ", 5)) {
            char *rel = line + 5, *text = strchr(rel, ' ');
            *text++ = 0;
            for (c = text; *c; c++)
                if (*c == '|')
                    *c = '\n';
            put(rel, text, (unsigned)strlen(text));
        } else if (!strcmp(line, "strictdirs")) {
            strict_dirs = 1;
        } else if (!strncmp(line, "dir ", 4)) {
            add(line + 4, 1);
        } else if (!strncmp(line, "boot ", 5)) {
            char rel[DL_NAME_MAX + 1];
            int s, k;
            sscanf(line + 5, "%127s %d %d", rel, &s, &k);
            memset(&st_[dl_status_n], 0, sizeof st_[0]);
            strcpy(ch_[dl_status_n].name, rel);
            st_[dl_status_n].state = (u8)s;
            st_[dl_status_n].code = (u8)k;
            dl_status_n++;
        } else if (!strncmp(line, "held ", 5)) {
            strcpy(heldp[nheld++], line + 5);
        } else if (!strncmp(line, "pagebusy ", 9)) {
            page_busy = atoi(line + 9);
        } else if (!strncmp(line, "sendfail ", 9)) {
            sendfail = atoi(line + 9);
        } else if (!strncmp(line, "sx ", 3) || !strncmp(line, "din ", 4)) {
            int din = line[0] == 'd', n = 0, r;
            const char *h = line + (din ? 4 : 3);
            while (h[0] && h[1]) {
                unsigned v;
                sscanf(h, "%2x", &v);
                msg[n++] = (unsigned char)v;
                h += 2;
            }
            r = dl_telos_sysex(msg, n, din ? 0x08 : 0x02);
            if (!r)
                printf("NOT TAKEN\n");
        } else if (!strncmp(line, "tick ", 5)) {
            int n = atoi(line + 5);
            while (n-- > 0) {
                now_++;
                dl_telos_tick();
            }
        } else if (!strcmp(line, "tree")) {
            char *names[MAXF];
            int i, k = 0;
            for (i = 0; i < nfs; i++)
                if (fsn[i].rel[0])
                    names[k++] = fsn[i].rel;
            qsort(names, (size_t)k, sizeof names[0], cmp);
            printf("TREE");
            for (i = 0; i < k; i++) {
                int j = find(names[i]);
                if (fsn[j].dir)
                    printf(" %s/", names[i]);
                else
                    printf(" %s=%u", names[i], fsn[j].n);
            }
            printf("\n");
        } else if (!strncmp(line, "cat ", 4)) {
            int i = find(line + 4);
            unsigned k;
            if (i < 0 || fsn[i].dir) {
                printf("CAT none\n");
                continue;
            }
            printf("CAT ");
            for (k = 0; k < fsn[i].n; k++)
                putchar(fsn[i].data[k] == '\n' ? '|' : fsn[i].data[k]);
            printf("\n");
        } else if (!strcmp(line, "busy")) {
            printf("BUSY %d %d\n", dl_telos_busy, staging);
        }
        if (locked)
            printf("LOCK LEFT\n");
    }
    return 0;
}
