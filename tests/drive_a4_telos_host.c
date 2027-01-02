/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3's TELOS SysEx (telos.c), built for the computer over the loader's own
 * store (store.c) on a card in RAM, with the MODS page's check stubbed: a file whose text holds
 * "REFUSE" is refused (code 17, arg 5, detail "x"), the rest load. tests/test_drive_a4_telos.py
 * builds it with the host's cc and drives it.
 * stdin, one request a line:
 *   file REL TEXT     DL_DIR "/" REL holds TEXT ("|" a newline), its folders made
 *   dir REL           an empty folder (and its parents)
 *   boot REL STATE CODE   the boot's record of REL (DL_ST_*, DL_R_*)
 *   held REL          REL's mod runs with its payload kept: in use
 *   pagebusy 0|1      the MODS page saves a build (dl_page_busy)
 *   sendfail N        the next N sends find stock's sender busy
 *   sx HEX            one SysEx message in from USB (std1 PORT_USB): dl_telos_sysex
 *   din HEX           ... from DIN (PORT_DIN)
 *   tick N            N ticks of the UI task (dl_telos_tick)
 *   tree              -> "TREE rel=size ..." (sorted; folders as "rel/")
 *   cat REL           -> "CAT text" ("|" a newline) or "CAT none"
 *   busy              -> "BUSY telos staging"
 *   room              -> "ROOM largest total" (the store's free bytes)
 * Out: "OUT HEX" for each reply sent, "CHECK n name ..." for each check started and its lines,
 * "RESTART" (then the program ends) at core_restart. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dl.h"
#include "fs.h"
#include "skip.h"

int dl_telos_sysex(const unsigned char *msg, unsigned len, unsigned port);
void dl_telos_tick(void);
extern volatile u8 dl_telos_busy;

void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
u32 dl_crc32_add(u32 c, const u8 *p, u32 n)
{
    u32 k;
    while (n--)
        for (c ^= *p++, k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    return c;
}
u32 dl_crc32(const u8 *p, u32 n) { return ~dl_crc32_add(~0u, p, n); }

/* ---- the card ---- */
#define SECTORS 0x80000u
static unsigned char *card;
int ds_host_read(unsigned sector, unsigned bytes, void *dest)
{
    if (sector + (bytes + 511) / 512 > SECTORS)
        return -1;
    memcpy(dest, card + (size_t)sector * 512, bytes);
    return 0;
}
int ds_host_write(unsigned sector, unsigned bytes, const void *src)
{
    unsigned n = (bytes + 511) / 512;
    if (sector + n > SECTORS)
        return -10;
    memset(card + (size_t)sector * 512, 0xA5, (size_t)n * 512);
    memcpy(card + (size_t)sector * 512, src, bytes);
    return 0;
}
unsigned ds_host_sectors(void) { return SECTORS; }

static void path_of(char *out, size_t n, const char *rel)
{
    snprintf(out, n, "%s/%s", DL_DIR, rel);
}

static void mkdirs(const char *rel, int self)
{
    char p[DL_PATH_MAX];
    size_t k, n = strlen(DL_DIR) + 1;
    path_of(p, sizeof p, rel);
    for (k = n; p[k]; k++)
        if (p[k] == '/') {
            p[k] = 0;
            dl_fs_mkdir(p);
            p[k] = '/';
        }
    if (self)
        dl_fs_mkdir(p);
}

static void put(const char *rel, const char *data, unsigned n)
{
    char p[DL_PATH_MAX];
    dl_file f;
    mkdirs(rel, 0);
    path_of(p, sizeof p, rel);
    if (dl_fs_open(&f, p, 1) || dl_fs_write(&f, data, n))
        printf("PUT FAILED %s\n", rel);
    dl_fs_close(&f);
}

/* a file below DL_DIR, whole, from the heap (n its length) or 0 */
static char *get(const char *rel, int *n)
{
    char p[DL_PATH_MAX], *b;
    dl_file f;
    int s;
    path_of(p, sizeof p, rel);
    if (dl_fs_open(&f, p, 0) || (s = dl_fs_size(&f)) < 0) {
        dl_fs_close(&f);
        return 0;
    }
    b = malloc((size_t)s + 1);
    *n = dl_fs_read(&f, b, (unsigned)s);
    dl_fs_close(&f);
    return b;
}

s32 dl_read_file(const char *name, u8 *buf, u32 max)
{
    int n;
    char *b = get(name, &n);
    if (!b)
        return -1;
    if ((u32)n > max) {
        free(b);
        return -2;
    }
    memcpy(buf, b, (size_t)n);
    free(b);
    return n;
}

/* /mods/active for lib.c (boot.c's dl_read_active) */
int dl_read_active(char **text)
{
    int n;
    *text = get("active", &n);
    return *text ? n : 0;
}

/* the page's reads: one call reads it whole into the stage */
static char rd_name[DL_NAME_MAX + 1];
int dl_read_open(struct dl_reader *rd, const char *name)
{
    char p[DL_PATH_MAX];
    memset(rd, 0, sizeof *rd);
    path_of(p, sizeof p, name);
    if (dl_fs_file_size(p) < 0)
        return -1;
    strcpy(rd_name, name);
    rd->open = 1;
    return 0;
}
int dl_read_more(struct dl_reader *rd, u8 *buf, u32 max)
{
    int n;
    char *b = get(rd_name, &n);
    rd->open = 0;
    if (!b)
        return -1;
    rd->st.got = (u32)n;
    rd->st.crc = dl_crc32_add(~0u, (u8 *)b, (u32)n);
    if ((u32)n > max) {
        free(b);
        return -2;
    }
    memcpy(buf, b, (size_t)n);
    free(b);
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

/* the stage (store.c keeps the floor; the test's stage is the floor) */
u8 dl_stage_top;
int dl_area(u32 desc, u32 *lo, u32 *hi) { (void)desc; *lo = 0; *hi = 0; return -1; }
const unsigned char core_desc[16] = {'E', 'L', 'K', 'D', 0, 0, 0, 1, 0, 0, 0, 16, 1, 2, 3, 4};   /* its size at +8 */
const char *dl_status_now(void) { return "drive-loader route\nhost status\n"; }   /* route.c's */

static char heldp[16][DL_NAME_MAX + 8];
static int nheld;
int dl_payload_held(const char *path, int dir)
{
    size_t k = strlen(DL_DIR);
    int i;
    if (strncmp(path, DL_DIR, k) || path[k] != '/')
        return 0;
    for (i = 0; !dir && i < nheld; i++)
        if (!strcmp(heldp[i], path + k + 1))
            return 1;
    return 0;
}
volatile unsigned dl_fs_gen;
/* dstore.c's ds_decode: the harness takes a .store whose bytes start DLST (protocol 3's STORE PUT) */
struct ds_state { int x; };
static struct ds_state ds_one;
struct ds_state *ds_decode(const u8 *p, u32 n) { return n >= 4 && !memcmp(p, "DLST", 4) ? &ds_one : 0; }
void ds_state_free(struct ds_state *st) { (void)st; }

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
    if (!dl_staging_owner)
        printf("(NOSTAGE)");
    cbad[cnext] = len < 0 || crc != ch->crc
                  || (len >= 6 && memmem(dl_stage_at, (size_t)len, "REFUSE", 6) != 0);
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
int core_midi_try_send(int len, const unsigned char *msg)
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
    printf("OUT ");
    for (i = 0; i < len; i++)
        printf("%02x", msg[i]);
    printf("\n");
    return 1;
}

/* ---- tree: the store's entries below DL_DIR, walked with dl_list_dir ---- */
static char *names[2048];
static int nnames;

static void walk(const char *rel)
{
    struct dl_ent ents[256];
    int n = dl_list_dir(rel, ents, 256), i;
    for (i = 0; i < n; i++) {
        char sub[DL_NAME_MAX + DL_SEG_MAX + 2], p[DL_PATH_MAX + DL_SEG_MAX];
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", ents[i].name);
        if (ents[i].dir) {
            char *t = malloc(strlen(sub) + 2);
            sprintf(t, "%s/", sub);
            names[nnames++] = t;
            walk(sub);
        } else {
            char *t = malloc(strlen(sub) + 16);
            path_of(p, sizeof p, sub);
            sprintf(t, "%s=%d", sub, dl_fs_file_size(p));
            names[nnames++] = t;
        }
    }
}

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(void)
{
    static char line[16384];
    static unsigned char msg[8192];
    card = calloc(SECTORS, 512);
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
        } else if (!strncmp(line, "dir ", 4)) {
            mkdirs(line + 4, 1);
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
            r = dl_telos_sysex(msg, (unsigned)n, din ? 1u : 2u);   /* std1 PORT_DIN, PORT_USB */
            if (!r)
                printf("NOT TAKEN\n");
        } else if (!strncmp(line, "tick ", 5)) {
            int n = atoi(line + 5);
            while (n-- > 0) {
                now_++;
                dl_telos_tick();
            }
        } else if (!strcmp(line, "tree")) {
            int i;
            nnames = 0;
            walk("");
            qsort(names, (size_t)nnames, sizeof names[0], cmp);
            printf("TREE");
            for (i = 0; i < nnames; i++) {
                printf(" %s", names[i]);
                free(names[i]);
            }
            printf("\n");
        } else if (!strncmp(line, "cat ", 4)) {
            int n, k;
            char *b = get(line + 4, &n);
            if (!b) {
                printf("CAT none\n");
                continue;
            }
            printf("CAT ");
            for (k = 0; k < n; k++)
                putchar(b[k] == '\n' ? '|' : b[k]);
            printf("\n");
            free(b);
        } else if (!strcmp(line, "busy")) {
            printf("BUSY %d %d\n", dl_telos_busy, dl_staging_owner);
        } else if (!strcmp(line, "room")) {
            unsigned largest, total;
            ds_room(&largest, &total);
            printf("ROOM %u %u\n", largest, total);
        }
    }
    return 0;
}
