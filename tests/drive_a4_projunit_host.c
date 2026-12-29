/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mods/drive-loader-a4mk2/projunit.c (per-project mods, the unit's half) on the computer, over a made-up
 * ekFS (drive_fake_ekfs.inc) and a made-up core: tests/test_drive_projunit.py drives it.
 * stdin, one request a line:
 *   lay HEX                 the boot's live layout (.store bytes) and its ID as dl_store_out's
 *   run N (NAME CRC)...     the boot's set (dl_boot_choice), every line loaded
 *   state I S               line I of the boot's set in state S (DL_ST_*: 2 refused, 3 dropped)
 *   lib NAME CRC            a library file whose staged CRC is CRC
 *   put NAME HEX            a file below DL_DIR
 *   prev STORE              the .store the boot read
 *   boot                    pj_boot -> "BOOT mode known migrated"
 *   core SLOT IMG           what core_project_slot and core_project_layout_id give next
 *   load | new              ev_project (LOADED, NEW), then 12 ticks (the window's settle) -> "ASK up guarded=g"
 *   overlay N               what core_stock_overlay gives next (2: a stock window is up)
 *   key yes|no              the confirm window's answer -> the tick after it: "ASK ...", or "RESTART kept"
 *   close                   stock takes the confirm window away unanswered, then 12 ticks -> "ASK ..."
 *   win                     -> "WIN text" of the windows shown since the last win ("|" between a
 *                           confirm's lines, ";" between windows), or "WIN none"
 *   save KIND SLOT [fail]   ev_project_save around a save, then a tick
 *   slot KIND SLOT FROM     ev_project_slot (1 cleared, 2 init, 3 pasted), then a tick
 *   ticks N                 N ticks (the slots' scan, then the sweep)
 *   forget HEX              FORGET DATA's .store (pj_forget_rekey, then pj_forgot) -> "FORGOT id"
 *   adopt SCOPE ID GEN BITS PRE   ev_store_adopt of a stored sound (1) or kit (2) whose mod bytes are
 *                           BITS, into a live item whose bits PRE another handler set -> "LIVE hex"
 *   guarded                 -> "GUARDED g" (core's guard)
 *   kept                    -> "KEPT k" (pj_guarded: FORGET DATA refused)
 *   ls                      -> "LS name ..." below .projects, sorted
 *   cat NAME                -> "CAT hex" or "CAT none" */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mods/drive-loader-a4mk2/dl.h"
#include "../mods/drive-loader-a4mk2/fs.h"
#include "../mods/drive-loader-a4mk2/skip.h"
#include "../mods/drive-loader-a4mk2/proj.h"
#include "../mods/drive-loader-a4mk2/win.h"
#include <analog-four-mk2/store.h>

#define raw path                         /* the fake keeps its handle where the A4's dl_file has room */
#include "drive_fake_ekfs.inc"
#undef raw

void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
void dl_breathe(void) {}
s32 dl_read_file(const char *name, u8 *buf, u32 max) { (void)name, (void)buf, (void)max; return -1; }

/* ---- what boot.c and the core give ------------------------------------------------------------------- */
struct dl_choice *dl_boot_choice;
u8 *pj_live_lay_boot;
u32 pj_live_lay_boot_n;
void dl_lock(void) {}
void dl_unlock(void) {}
void dl_guard_off(void) {}
static int restarted, kept, actives;
int dl_write_active(const struct dl_choice *ch, int n)
{
    char text[8192] = "", line[200];
    int i;
    for (i = 0; i < n; i++) {
        snprintf(line, sizeof line, "%s %08x\n", ch[i].name, ch[i].crc);
        strcat(text, line);
    }
    put("active", text, (unsigned)strlen(text));
    actives++;
    return 0;
}

static int c_slot = -1, c_guard;
static unsigned c_img;
int core_project_slot(void) { return c_slot; }
unsigned core_project_layout_id(void) { return c_img; }
/* core_store_set on a made-up live item: its mod bits as they lie in storage, most significant first */
void core_store_set(unsigned field, void *item, int index, unsigned value)
{
    unsigned w = field >> 22 & 63, o = field & 0xffff, i;
    u8 *b = item;
    (void)index;
    for (i = 0; i < w; i++, o++)
        if (value >> (w - 1 - i) & 1)
            b[o >> 3] |= 0x80 >> (o & 7);
        else
            b[o >> 3] &= ~(0x80 >> (o & 7));
}
void dl_store_adopt(unsigned scope, void *live, const unsigned char *src, unsigned id);
void core_store_guard(int on) { c_guard = on; }
int core_store_guarded(void) { return c_guard; }
void core_store_guard_auto(int on) { (void)on; }
void core_project_keep(void) { kept = 1; }
void core_restart(void) { restarted = 1; }

/* stock's windows (win.c): a made-up confirm window that is up until answered or closed */
static char wins[512];
static dl_win_fn w_inv;
static int w_up;
static char w_one;
static void w_note(const char *a, const char *b)
{
    if (wins[0])
        strcat(wins, ";");
    strcat(wins, a);
    if (b) {
        strcat(wins, "|");
        strcat(wins, b);
    }
}
void *dl_win_confirm(void *ctrl, const char *line1, const char *line2, dl_win_fn inv)
{
    (void)ctrl;
    w_note(line1, line2);
    w_inv = inv;
    w_up = 1;
    return &w_one;
}
void *dl_win_box(void *ctrl, const char *s)
{
    (void)ctrl;
    w_note(s, 0);
    return 0;
}
static int c_overlay;
int core_stock_overlay(void) { return c_overlay; }
int dl_win_up(void *ctrl, const void *win)
{
    (void)ctrl;
    return win == &w_one && w_up;
}

/* the library's staged CRCs */
static struct { char name[DL_LINE_NAME_MAX]; u32 crc; } libs[32];
static int nlibs;
int dl_read_open(struct dl_reader *rd, const char *name)
{
    int i;
    memset(rd, 0, sizeof *rd);
    for (i = 0; i < nlibs; i++)
        if (!strcmp(libs[i].name, name)) {
            rd->st.crc = ~libs[i].crc;
            rd->open = 1;
            return 0;
        }
    return -1;
}
int dl_read_more(struct dl_reader *rd, u8 *buf, u32 max) { (void)rd, (void)buf, (void)max; return 1; }

void dl_project(int how, unsigned dropped);
void dl_project_save(unsigned pre, unsigned how);
void dl_project_slot(int slot, unsigned how);

/* ---- the harness ------------------------------------------------------------------------------------- */
static char word[1 << 18];
static char *next(void)
{
    if (scanf("%262143s", word) != 1)
        exit(0);
    return word;
}

static u8 *unhex(const char *w, u32 *n)
{
    size_t i, k = strlen(w) / 2;
    u8 *p = calloc(k + 1, 1);
    for (i = 0; i < k; i++) {
        unsigned v;
        sscanf(w + 2 * i, "%2x", &v);
        p[i] = (u8)v;
    }
    *n = (u32)k;
    return p;
}

static u8 ctrl[0x40];

static void tick(void) { pj_tick(ctrl); }

/* the prompt's state, from a draw into nothing: the test reads projunit's own answers through keys */
extern int pj_prompt_up(void);
static void show(void)
{
    if (restarted) {
        printf("RESTART kept=%d\n", kept);
        restarted = kept = 0;
        return;
    }
    printf("ASK %d guarded=%d\n", pj_prompt_up(), c_guard);
}

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(void)
{
    for (;;) {
        char *w = next();
        if (!strcmp(w, "lay")) {
            struct ds_state *st;
            pj_live_lay_boot = unhex(next(), &pj_live_lay_boot_n);
            st = ds_decode(pj_live_lay_boot, pj_live_lay_boot_n);
            dl_store_out.id = st ? st->id : 0;
            ds_state_free(st);
        } else if (!strcmp(w, "run")) {
            int n = atoi(next()), i;
            dl_boot_choice = calloc((size_t)n + 1, sizeof *dl_boot_choice);
            dl_status = calloc((size_t)n + 1, sizeof *dl_status);
            for (i = 0; i < n; i++) {
                strcpy(dl_boot_choice[i].name, next());
                dl_boot_choice[i].crc = (u32)strtoul(next(), 0, 16);
                dl_status[i].state = DL_ST_LOADED;
            }
            dl_status_n = (u32)n;
        } else if (!strcmp(w, "state")) {
            int i = atoi(next());
            dl_status[i].state = (u8)atoi(next());
        } else if (!strcmp(w, "lib")) {
            strcpy(libs[nlibs].name, next());
            libs[nlibs++].crc = (u32)strtoul(next(), 0, 16);
            put(libs[nlibs - 1].name, "x", 1);
        } else if (!strcmp(w, "put")) {
            char name[DL_NAME_MAX + 1];
            u32 n;
            u8 *p;
            strcpy(name, next());
            p = unhex(next(), &n);
            put(name, (const char *)p, n);
            free(p);
        } else if (!strcmp(w, "prev")) {
            dl_store_prev = unhex(next(), &dl_store_prev_n);
        } else if (!strcmp(w, "boot")) {
            pj_boot();
            printf("BOOT %d %u %u\n", pj_mode, pj_stats[0], pj_stats[2]);
        } else if (!strcmp(w, "core")) {
            c_slot = atoi(next());
            c_img = (unsigned)strtoul(next(), 0, 0);
        } else if (!strcmp(w, "load") || !strcmp(w, "new")) {
            int i;
            dl_project(!strcmp(w, "load"), 0);
            for (i = 0; i < 12; i++)
                tick();
            show();
        } else if (!strcmp(w, "overlay")) {
            c_overlay = atoi(next());
        } else if (!strcmp(w, "key")) {
            int y = !strcmp(next(), "yes"), i;
            if (w_up) {                  /* stock answers, then takes its window away */
                w_up = 0;
                w_inv(0, y);
            }
            for (i = 0; i < 41; i++)
                tick();
            show();
        } else if (!strcmp(w, "close")) {
            int i;
            tick();                      /* seen up */
            w_up = 0;
            for (i = 0; i < 12; i++)
                tick();
            show();
        } else if (!strcmp(w, "win")) {
            printf("WIN %s\n", wins[0] ? wins : "none");
            wins[0] = 0;
        } else if (!strcmp(w, "save")) {
            unsigned kind = (unsigned)atoi(next()), slot = (unsigned)atoi(next());
            dl_project_save(1, kind | slot << 8);
            c_slot = (int)slot;
            dl_project_save(0, kind | slot << 8);
            tick();
        } else if (!strcmp(w, "slot")) {
            unsigned kind = (unsigned)atoi(next());
            int slot = atoi(next());
            unsigned from = (unsigned)atoi(next());
            dl_project_slot(slot, kind | from << 8);
            tick();
        } else if (!strcmp(w, "ticks")) {
            int n = atoi(next());
            while (n-- > 0)
                tick();
        } else if (!strcmp(w, "forget")) {
            u32 n;
            u8 *p = unhex(next(), &n);
            s32 len = (s32)n;
            struct ds_state *st;
            pj_forget_rekey(&p, &len);
            pj_forgot(p, (u32)len);
            st = ds_decode(p, (u32)len);
            printf("FORGOT %08x\n", st ? st->id : 0);
            ds_state_free(st);
            free(p);
        } else if (!strcmp(w, "adopt")) {
            static u8 src[2610];
            unsigned scope = (unsigned)atoi(next()), id = (unsigned)strtoul(next(), 0, 0), i;
            unsigned gen = (unsigned)strtoul(next(), 0, 0);
            u32 nb, np;
            u8 *bits = unhex(next(), &nb), *pre = unhex(next(), &np), live[PJ_KIT_BYTES] = {0};
            memset(src, 0, sizeof src);
            /* the stored item's mod bytes and generation (core-a4mk2 store.c): a sound's at +0xdc, +0xdd,
             * +0xe8, +0xe9 and +0xf3, a kit's at +0x5b0..+0x5bf and +0x5c4 */
            for (i = 0; i < nb && i < PJ_BYTES(scope); i++)
                src[scope == 1 ? (i < 2 ? 0xdc + i : 0xe6 + i) : 0x5b0 + i] = bits[i];
            src[scope == 1 ? 0xf3 : 0x5c4] = (u8)gen;
            memcpy(live, pre, np < PJ_KIT_BYTES ? np : PJ_KIT_BYTES);
            dl_store_adopt(scope, live, src, id);
            printf("LIVE ");
            for (i = 0; i < PJ_BYTES(scope); i++)
                printf("%02x", live[i]);
            printf("\n");
            free(bits), free(pre);
        } else if (!strcmp(w, "guarded")) {
            printf("GUARDED %d\n", c_guard);
        } else if (!strcmp(w, "kept")) {
            printf("KEPT %d\n", pj_guarded());
        } else if (!strcmp(w, "ls")) {
            char *names[MAXF];
            int i, k = 0;
            for (i = 0; i < nfs; i++)
                if (fsn[i].rel[0] && !strncmp(fsn[i].rel, PJ_DIR "/", sizeof PJ_DIR))
                    names[k++] = fsn[i].rel + sizeof PJ_DIR;
            qsort(names, (size_t)k, sizeof *names, cmp);
            printf("LS");
            for (i = 0; i < k; i++)
                printf(" %s", names[i]);
            printf("\n");
        } else if (!strcmp(w, "cat")) {
            int i = find(next());
            unsigned k;
            if (i < 0)
                printf("CAT none\n");
            else {
                printf("CAT ");
                for (k = 0; k < fsn[i].n; k++)
                    printf("%02x", (u8)fsn[i].data[k]);
                printf("\n");
            }
        } else
            return 2;
        fflush(stdout);
    }
}
