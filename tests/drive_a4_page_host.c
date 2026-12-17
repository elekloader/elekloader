/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The A4 Drive Loader's MODS page (mods/drive-loader-a4mk2/page.c) on the computer: its std1
 * drawing, keys and turns, with a made-up /mods in memory and the linker's checks passing every
 * file. tests/test_drive_a4_page.py builds it with the host's cc and reads what it prints.
 *
 * argv[1] is a script, one step a character:
 *   o open the page (the MODS row's select)    u d l r y n   UP DOWN LEFT RIGHT YES NO (press+release)
 *   U   FUNC + DOWN                            + -   a DATA encoder turn up / down
 *   a   an encoder A turn                      t   20 ticks (1 s: past the checks' quiet time)
 *   T   200 ticks                              f   a frame: prints its text, "F" lines
 *   s   print the state ("S" line)             k   the PERF key (0x30)
 * Every key and turn prints "TAKE key=... ret=n" when the page took it (n 1) or not (n 0).
 * argv[2..] are the files in /mods ("name:size", a folder as "dir/"; "dir/x.elemod:size" inside),
 * and /mods/.store's made-up content: "@park=ID" a mod with parked data, "@store=ID" one with
 * live data only. From 0.2: "@active=PATH" a line of /mods/active, "@boot=PATH" the last boot
 * loaded PATH, "@inuse=PATH" the Drive payload table keeps its payload (skip.h dl_payload_held),
 * "@update=PATH" PATH.new waits for the next boot;
 * and the script's c (each list row's right-hand column, "C" line), w (DELETE's refusal of each
 * file, "W" line), i (INFO with its payload line on each build row, "I" lines). From 0.3 the
 * script's G: TELOS's SET wrote /mods/active, with b.elemod added (telos.c bumps dl_active_gen).
 * From 0.4 the library (lib.h): a file of 4 bytes is a pointer to ".lib/<its name>", the entries
 * files below ".lib"; the script's e prints every file and folder ("E" line). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
static unsigned long long bus;
#define DL_BUS_NOW() ((unsigned)bus)

#include "../mods/drive-loader-a4mk2/page.c"

/* telos.c's (drive-loader-a4mk2 0.3): its writes of /mods/active and its SET's check */
volatile unsigned dl_active_gen;
volatile u8 dl_telos_busy;

/* ---- std1's helpers: text is logged per frame, boxes are not drawn ---- */
static char flog[64][96];
static int nflog;

static int composes;                     /* core_redraw asked for a frame: the next tick composes one */
void core_redraw(void) { composes = 1; }
void core_fill(void *fb, int x, int y, int w, int h, int on)
{
    (void)fb;
    if (w == 3 && h == 3 && nflog < 64)  /* a row's tick */
        snprintf(flog[nflog++], sizeof flog[0], "%3d %2d %sTICK", x, y, on ? " " : "*");
}
int core_text(void *fb, int x, int y, unsigned style, const char *str)
{
    (void)fb;
    if (nflog < 64)
        snprintf(flog[nflog++], sizeof flog[0], "%3d %2d %s%s", x, y, style & TEXT_INVERT ? "*" : " ", str);
    return (int)strlen(str) * 4;
}
int core_text_width(int font, const char *str) { (void)font; return (int)strlen(str) * 4; }
/* core's screen calls (font 13 for the list): y from the bottom, logged as the top row */
int core_font_height(int font) { (void)font; return 6; }
void core_text_draw(void *fb, int font, int x, int y, int align, const char *str)
{
    (void)fb;
    if (nflog < 64)
        snprintf(flog[nflog++], sizeof flog[0], "%3d %2d %s%s", x, 64 - core_font_height(font) - y,
                 align & 0x10 ? "*" : " ", str);
}
/* core_additem: the row's select runs at once, with a functor whose payload is the menu */
void core_additem(void *menu, const void *row)
{
    void *f[2] = {menu, 0};
    ((void (*)(void **))((const void *const *)row)[1])(f);
}
void dl_mods_label(void) {}
/* the per-project prompts (projunit.c): none here */
u8 pj_not_loaded;
int pj_key(void *ev) { (void)ev; return 0; }
int pj_enc(void *ev) { (void)ev; return 0; }
int pj_guarded(void) { return 0; }
void pj_forget_rekey(u8 **p, s32 *len) { (void)p; (void)len; }
void pj_forgot(const u8 *lay, u32 len) { (void)lay; (void)len; }
void dl_mods_icon(void) {}

/* ---- the made-up /mods ---- */
struct ent { char path[DL_NAME_MAX + 1]; int dir; u32 size; };
static struct ent ents[64];
static int nents;
static char active[4096];
static int active_len = -1;
static char tmp_text[4096];
static int tmp_len = -1;

char core_desc[4];
struct dl_status *dl_status;
char (*dl_detail)[32];
u32 dl_status_n;
u8 dl_skip_reason;
struct dl_choice *dl_boot_choice;
u8 dl_stage_top;
static u8 stage[0x8000];
unsigned char *volatile dl_stage_at = stage;
volatile unsigned dl_stage_len = sizeof stage;
volatile unsigned dl_fs_gen;
volatile int dl_move_seen = 1;
char dl_move_from[DL_NAME_MAX + 1], dl_move_to[DL_NAME_MAX + 1];
const char *const dl_store_scopes[DL_STORE_SCOPES] = {"sound", "kit", "global", "track", "pattern", "project"};
static int staging;

void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
static int locked, guard_off;
void dl_lock(void) { locked++; }
void dl_unlock(void) { locked--; }
void dl_guard_off(void) { guard_off = 1; }
static int kept;
void core_project_keep(void) { kept = !locked && !guard_off; }   /* before any lock */
void core_restart(void)                  /* never returns: the script ends here */
{
    printf("RESTART kept=%d locked=%d guard_off=%d box=%s\n", kept, locked, guard_off, box);
    exit(0);
}
int dl_staging_take_idle(unsigned now, unsigned stall) { (void)now, (void)stall; if (staging) return 0; staging = 1; return 1; }
void dl_staging_give(void) { staging = 0; }
void dl_readers_poll(unsigned now) { (void)now; }
int dl_area(u32 desc, u32 *lo, u32 *hi) { (void)desc; *lo = 0; *hi = 0x100000; return 0; }
static char parked[8][DL_STORE_NAME_MAX + 1], live[8][DL_STORE_NAME_MAX + 1];
static int nparked, nlive;
int dl_park_list(const u8 *raw, u32 len, struct dl_park *out, int max)
{
    int i;
    (void)raw, (void)len;
    for (i = 0; out && i < nparked && i < max; i++) {
        memset(&out[i], 0, sizeof out[i]);
        strcpy(out[i].id, parked[i]);
        out[i].fields = 1;
        out[i].bits[0] = 8;
    }
    return nparked;
}
static int has_id(char (*ids)[DL_STORE_NAME_MAX + 1], int n, const char *id, int prefix)
{
    int i;
    for (i = 0; i < n; i++)
        if (prefix ? !strncmp(ids[i], id, strlen(id)) : !strcmp(ids[i], id))
            return 1;
    return 0;
}
int dl_store_has(const u8 *raw, u32 len, const char *id, int prefix)
{
    (void)raw, (void)len;
    return id[0] && (has_id(parked, nparked, id, prefix) || has_id(live, nlive, id, prefix));
}
s32 dl_park_forget(const u8 *raw, u32 len, const char *const *ids, int n, u8 *out) { (void)raw, (void)ids, (void)n, (void)out; return (s32)len; }

static const char *rel_of(const char *path)  /* DL_DIR "/x" -> "x" */
{
    size_t n = strlen(DL_DIR);
    return !strncmp(path, DL_DIR, n) && path[n] == '/' ? path + n + 1 : path;
}

static struct ent *find(const char *rel)
{
    int i;
    for (i = 0; i < nents; i++)
        if (!strcmp(ents[i].path, rel))
            return &ents[i];
    return 0;
}

int dl_list_dir(const char *rel, struct dl_ent *out, int max)
{
    int i, k = 0;
    size_t n = strlen(rel);
    for (i = 0; i < nents; i++) {
        const char *p = ents[i].path, *b;
        if (n && (strncmp(p, rel, n) || p[n] != '/'))
            continue;
        b = n ? p + n + 1 : p;
        if (strchr(b, '/'))
            continue;
        if (out && k < max) {
            snprintf(out[k].name, sizeof out[k].name, "%s", b);
            out[k].dir = (u8)ents[i].dir;
            out[k].size = ents[i].dir ? 0 : (int)ents[i].size;
        }
        k++;
    }
    return out ? (k < max ? k : max) : k;
}

/* the Drive payload table's answers and the pending updates, by path below DL_DIR */
static char inuse[8][DL_NAME_MAX + 1], updates[8][DL_NAME_MAX + 1];
static int ninuse, nupdates;
static int named(char (*v)[DL_NAME_MAX + 1], int n, const char *rel)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(v[i], rel))
            return 1;
    return 0;
}
int dl_payload_held(const char *path, int dir) { return !dir && named(inuse, ninuse, rel_of(path)); }

int dl_fs_file_size(const char *path)
{
    const char *r = rel_of(path);
    struct ent *e;
    size_t k = strlen(r);
    if (k > 4 && !strcmp(r + k - 4, DL_NEW)) {
        char b[DL_NAME_MAX + 1];
        snprintf(b, sizeof b, "%.*s", (int)k - 4, r);
        return named(updates, nupdates, b) ? 100 : -1;
    }
    if (!strcmp(r, "active"))
        return active_len;
    if (!strcmp(r, "active.tmp"))
        return tmp_len;
    if (!strcmp(r, ".store"))
        return nparked || nlive ? 16 : -1;
    e = find(r);
    return e && !e->dir ? (int)e->size : -1;
}

s32 dl_read_file(const char *name, u8 *buf, u32 max)
{
    if (!strcmp(name, ".store") && (nparked || nlive) && max >= 16) {
        memset(buf, 0, 16);
        return 16;
    }
    if (strcmp(name, "active") || active_len < 0)
        return -1;
    if ((u32)active_len > max)
        return -2;
    memcpy(buf, active, (size_t)active_len);
    return active_len;
}

int dl_fs_open(dl_file *f, const char *path, int write) { (void)f; if (write && !strcmp(rel_of(path), "active.tmp")) { tmp_len = 0; return 0; } return -1; }
int dl_fs_write(dl_file *f, const void *buf, unsigned n) { (void)f; memcpy(tmp_text + tmp_len, buf, n); tmp_len += (int)n; return 0; }
void dl_fs_close(dl_file *f) { (void)f; }
int dl_fs_delete(const char *path)
{
    const char *r = rel_of(path);
    struct ent *e;
    if (!strcmp(r, "active")) {
        active_len = -1;
        return 0;
    }
    e = find(r);
    if (!e || e->dir)
        return -1;
    *e = ents[--nents];
    return 0;
}
int dl_fs_rename(const char *from, const char *to)
{
    struct ent *e = find(rel_of(from));
    if (e && !e->dir && !find(rel_of(to))) {   /* MOVE HERE's rename of a pointer */
        snprintf(e->path, sizeof e->path, "%s", rel_of(to));
        return 0;
    }
    if (strcmp(rel_of(from), "active.tmp") || strcmp(rel_of(to), "active"))
        return -1;
    memcpy(active, tmp_text, (size_t)tmp_len);
    active_len = tmp_len;
    tmp_len = -1;
    return 0;
}
int dl_fs_rmdir(const char *path)
{
    const char *r = rel_of(path);
    struct ent *e = find(r);
    int i;
    size_t n = strlen(r);
    for (i = 0; i < nents; i++)
        if (!strncmp(ents[i].path, r, n) && ents[i].path[n] == '/')
            return -1;                   /* not empty */
    if (!e || !e->dir)
        return -1;
    *e = ents[--nents];
    return 0;
}

/* The library (lib.h) as the page sees it: a file of 4 bytes is a pointer whose tag alone names
 * the entry of its own name, ".lib/<name>" (lib.c reads no file for those either); the entries
 * are made-up files below ".lib". dl_lib_release counts its calls and drops an entry with no
 * pointer left that isn't in active or in use, as lib.c does. */
static int lib_released;
static const char *base_of_host(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}
int dl_lib_in(const char *rel) { return !strncmp(rel, ".lib/", 5) && rel[5]; }
int dl_lib_entry(const char *rel, int size, char *out)
{
    struct ent *e = find(rel);
    if (!dl_lib_in(rel) && size < 0 && e && !e->dir)
        size = (int)e->size;
    if (!dl_lib_in(rel) && size == 4) {
        snprintf(out, DL_NAME_MAX + 1, ".lib/%s", base_of_host(rel));
        return 1;
    }
    if (out != rel)
        snprintf(out, DL_NAME_MAX + 1, "%s", rel);
    return 0;
}
int dl_lib_release(const char *entry)
{
    int i;
    char ent[DL_NAME_MAX + 1], line[DL_NAME_MAX + 2];
    struct ent *e;
    lib_released++;
    for (i = 0; i < nents; i++)
        if (!ents[i].dir && dl_lib_entry(ents[i].path, (int)ents[i].size, ent) && !strcmp(ent, entry))
            return 0;
    snprintf(line, sizeof line, "%s ", entry);
    if ((active_len > 0 && strstr(active, line)) || named(inuse, ninuse, entry) || !(e = find(entry)))
        return 0;
    *e = ents[--nents];
    return 1;
}

int dl_read_open(struct dl_reader *rd, const char *name)
{
    memset(rd, 0, sizeof *rd);
    if (!find(name))
        return -1;
    rd->open = 1;
    rd->st.crc = 0xffffffffu;
    return 0;
}
int dl_read_more(struct dl_reader *rd, unsigned char *buf, unsigned max)
{
    (void)buf, (void)max;
    rd->st.got = 1000;                   /* every made-up file reads in one stretch */
    rd->st.crc = ~0x12345678u;
    rd->size = 1000;
    rd->open = 0;
    return 1;
}
void dl_read_close(struct dl_reader *rd) { rd->open = 0; }

int dl_parse_active(const char *text, u32 len, struct dl_choice *out)
{
    int n = 0;
    const char *p = text, *e = text + len;
    while (p < e) {
        const char *nl = memchr(p, '\n', (size_t)(e - p));
        size_t l = nl ? (size_t)(nl - p) : (size_t)(e - p);
        if (l && *p != '#') {
            if (out) {
                const char *sp = memchr(p, ' ', l);
                size_t k = sp ? (size_t)(sp - p) : l;
                memcpy(out[n].name, p, k);
                out[n].name[k] = 0;
                out[n].crc = sp ? (u32)strtoul(sp + 1, 0, 16) : 0;
            }
            n++;
        }
        p += l + 1;
    }
    return n;
}

/* the checks: every file loads, its id its bare name in upper case */
static void id_of(char *id, const char *path)
{
    const char *b = strrchr(path, '/');
    int i;
    b = b ? b + 1 : path;
    for (i = 0; b[i] && b[i] != '.' && i < DL_ID_MAX - 1; i++)
        id[i] = b[i];
    id[i] = 0;
}
int dl_check_buf(u32 desc, const struct dl_choice *ch, s32 len, u8 *buf, u32 max, struct dl_status *st,
                 char (*det)[32], char (*ver)[DL_VER_MAX])
{
    (void)desc, (void)len, (void)buf, (void)max;
    memset(st, 0, sizeof *st);
    st->state = DL_ST_LOADED;
    id_of(st->id, ch->name);
    det[0][0] = 0;
    strcpy(ver[0], "0.1");
    return 1;
}
static struct dl_status *ck_st;
static int ck_n, ck_i;
int dl_check_start(u32 desc, int n, u8 *buf, u32 max, struct dl_status *st, char (*det)[32], char (*ver)[DL_VER_MAX])
{
    (void)desc, (void)buf, (void)max, (void)det, (void)ver;
    ck_st = st;
    ck_n = n;
    ck_i = 0;
    return 0;
}
int dl_check_step_buf(const struct dl_choice *ch, s32 len, u32 crc)
{
    (void)len, (void)crc;
    ck_st[ck_i].state = DL_ST_LOADED;
    id_of(ck_st[ck_i].id, ch->name);
    ck_i++;
    return ck_n - ck_i;
}
int dl_check_finish(void) { return ck_i; }
void dl_check_cancel(void) {}

/* ---- the script ---- */
static void frame(void)
{
    int i;
    nflog = 0;
    dl_draw(0, 0);
    printf("F %d\n", nflog);
    for (i = 0; i < nflog; i++)
        printf("F %s\n", flog[i]);
}

static void key(unsigned k, unsigned flags)
{
    u8 ev[24] = {0};
    int r;
    unsigned f = flags | 1;
    memcpy(ev + 12, &k, 4);              /* the event's words, in the host's order */
    memcpy(ev + 16, &f, 4);
    r = dl_key(0, ev);
    printf("TAKE key=%02x ret=%d\n", k, r);
    f = flags & ~1u;
    memcpy(ev + 16, &f, 4);
    r = dl_key(0, ev);
    printf("TAKE key=%02x up ret=%d\n", k, r);
}

static void turn(int e, int d)
{
    u8 ev[24] = {0};
    int r;
    memcpy(ev + 12, &e, 4);
    memcpy(ev + 16, &d, 4);
    r = dl_enc(0, ev);
    printf("TAKE enc=%d ret=%d\n", e, r);
}

static void ticks_run(int n)
{
    while (n--) {
        bus += 50000;
        dl_page_tick(0);
        if (composes) {                  /* the frame it asked for, as core's ev_tick composes it */
            composes = 0;
            nflog = 0;
            dl_draw(0, 0);
        }
    }
}

static struct dl_status boot_st[8];
static struct dl_choice boot_ch[8];
static char boot_det[8][32];
static int nboot;

int main(int argc, char **argv)
{
    const char *s;
    int i;
    for (i = 2; i < argc && nents < 64; i++) {
        char *c = strchr(argv[i], ':');
        size_t l = strlen(argv[i]);
        struct ent *e;
        if (!strncmp(argv[i], "@park=", 6) && nparked < 8) {
            snprintf(parked[nparked++], sizeof parked[0], "%s", argv[i] + 6);
            continue;
        }
        if (!strncmp(argv[i], "@store=", 7) && nlive < 8) {
            snprintf(live[nlive++], sizeof live[0], "%s", argv[i] + 7);
            continue;
        }
        if (!strncmp(argv[i], "@active=", 8)) {
            active_len = (active_len < 0 ? 0 : active_len)
                       + sprintf(active + (active_len < 0 ? 0 : active_len), "%s 12345678\n", argv[i] + 8);
            continue;
        }
        if (!strncmp(argv[i], "@boot=", 6) && nboot < 8) {
            memset(&boot_st[nboot], 0, sizeof boot_st[nboot]);
            snprintf(boot_ch[nboot].name, sizeof boot_ch[nboot].name, "%s", argv[i] + 6);
            boot_st[nboot].state = DL_ST_LOADED;
            id_of(boot_st[nboot].id, argv[i] + 6);
            nboot++;
            dl_status = boot_st;
            dl_boot_choice = boot_ch;
            dl_detail = boot_det;
            dl_status_n = (u32)nboot;
            continue;
        }
        if (!strncmp(argv[i], "@inuse=", 7) && ninuse < 8) {
            snprintf(inuse[ninuse++], sizeof inuse[0], "%s", argv[i] + 7);
            continue;
        }
        if (!strncmp(argv[i], "@update=", 8) && nupdates < 8) {
            snprintf(updates[nupdates++], sizeof updates[0], "%s", argv[i] + 8);
            continue;
        }
        e = &ents[nents++];
        if (argv[i][l - 1] == '/') {
            snprintf(e->path, sizeof e->path, "%.*s", (int)l - 1, argv[i]);
            e->dir = 1;
        } else {
            snprintf(e->path, sizeof e->path, "%.*s", c ? (int)(c - argv[i]) : (int)l, argv[i]);
            e->size = c ? (u32)atoi(c + 1) : 1000;
        }
    }
    for (s = argv[1]; *s; s++) {
        switch (*s) {
        case 'o': dl_settings(0); break;
        case 'G':
            active_len = (active_len < 0 ? 0 : active_len)
                       + sprintf(active + (active_len < 0 ? 0 : active_len), "b.elemod 12345678\n");
            dl_active_gen++;
            break;
        case 'u': key(K_UP, 0); break;
        case 'd': key(K_DOWN, 0); break;
        case 'U': key(K_DOWN, F_FUNC); break;
        case 'l': key(K_LEFT, 0); break;
        case 'r': key(K_RIGHT, 0); break;
        case 'y': key(K_YES, 0); break;
        case 'n': key(K_NO, 0); break;
        case 'k': key(0x30, 0); break;
        case '+': turn(ENC_DATA, 0x100); break;
        case '-': turn(ENC_DATA, -0x100); break;
        case 'a': turn(0, 0x100); break;
        case 't': ticks_run(20); break;
        case 'T': ticks_run(200); break;
        case 'f': frame(); break;
        case 'c': {                      /* each row of this list: its label's file and column */
            char t[16];
            int j;
            printf("C");
            for (j = 0; j < list_n(); j++) {
                int k = file_k(j);
                row_column(j, t, t + sizeof t);
                printf("%c%s=%s", j ? '|' : ' ', k >= 0 ? files[k].name : "-", t);
            }
            printf("\n");
            break;
        }
        case 'w': {                      /* DELETE's refusal of each file alone */
            int j;
            const char *why;
            printf("W");
            for (j = 0; j < nfiles; j++) {
                why = delete_why(&j, 1);
                printf("%c%s=%s", j ? '|' : ' ', files[j].name, why ? why : "ok");
            }
            printf("\n");
            break;
        }
        case 'i': {                      /* INFO on each build row, with its payload line */
            static char t[192];
            int j;
            char *c;
            for (j = 0; j < nbuild; j++) {
                info_text(&files[build_rows[j]], t, t + sizeof t);
                pay_info(&files[build_rows[j]], t, t + sizeof t);
                for (c = t; *c; c++)
                    if (*c == '\n')
                        *c = '~';
                printf("I %s\n", t);
            }
            break;
        }
        case 'e': {                      /* the made-up /mods's files and folders, sorted ("E" line) */
            int j, m;
            const char *v[64];
            for (j = 0; j < nents; j++)
                v[j] = ents[j].path;
            for (j = 1; j < nents; j++)  /* a short insertion sort */
                for (m = j; m > 0 && strcmp(v[m - 1], v[m]) > 0; m--) {
                    const char *t = v[m];
                    v[m] = v[m - 1];
                    v[m - 1] = t;
                }
            printf("E");
            for (j = 0; j < nents; j++)
                printf("%c%s", j ? '|' : ' ', v[j]);
            printf(" released=%d\n", lib_released);
            break;
        }
        case 's': {
            char b[sizeof box], a[8192];
            int j, k = 0;
            for (j = 0; box[j]; j++)
                b[j] = box[j] == ' ' ? '_' : box[j] == '\n' ? '|' : box[j];
            b[j] = 0;
            for (j = 0; j < active_len && k < (int)sizeof a - 3; j++)
                if (active[j] == '\n')
                    a[k++] = '\\', a[k++] = 'n';
                else
                    a[k++] = active[j] == ' ' ? '_' : active[j];
            a[k] = 0;
            printf("S open=%d mode=%d cur=%d top=%d panel=%d pending=%d staging=%d box=%s active=%s\n",
                   page_on, mode, cur, top, panel, pending, staging, box[0] ? b : "-", a);
            break;
        }
        }
    }
    return 0;
}
