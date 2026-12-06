/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3's hidden mod library (lib.c, LIBRARY.md), built for the computer over the
 * loader's own store (store.c) on a card in RAM: drive-loader-ar2's tests/drive_lib_host.c over the
 * A4's store. tests/test_drive_a4_lib.py builds it with the host's cc and drives it.
 * stdin: the tree, paths below DL_DIR one a line (a folder ends in "/", a file "PATH=TEXT", "|" a
 * newline in it), then "--", then requests:
 *   boot           dl_lib_boot -> "STATS moved merged renamed dropped failed"
 *   entry REL      dl_lib_entry -> "ENTRY 1 .lib/x.elemod" (a pointer) or "ENTRY 0 REL"
 *   release ENTRY  dl_lib_release -> "RELEASE 1" (gone) or "RELEASE 0"
 *   links ENTRY    dl_lib_links (count) -> "LINKS n"
 *   unlink ENTRY   dl_lib_links (remove) -> "LINKS n"
 *   fix            dl_lib_fix_active -> "FIX r"
 *   inuse REL      the Drive payload table keeps DL_DIR "/" REL (in use)
 *   fill N         N folders more ("~fill/<k>"), to bring the store's directory near DS_MAX
 *   tree           -> "TREE rel=text ..." sorted ("|" a newline; folders "rel/"; ~fill left out)
 *   cat REL        -> "CAT text" ("|" a newline) or "CAT none" */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mods/drive-loader-a4mk2/dl.h"
#include "../mods/drive-loader-a4mk2/fs.h"
#include "../mods/drive-loader-a4mk2/lib.h"

void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }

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
    if (sector + (bytes + 511) / 512 > SECTORS)
        return -10;
    memcpy(card + (size_t)sector * 512, src, bytes);
    return 0;
}
unsigned ds_host_sectors(void) { return SECTORS; }

static void path_of(char *out, const char *rel)
{
    snprintf(out, DL_PATH_MAX + 8, "%s/%s", DL_DIR, rel);
}

/* the folders above rel, then rel's own when it is one */
static void mkdirs(const char *rel, int self)
{
    char p[DL_PATH_MAX + 8];
    size_t k, n = strlen(DL_DIR) + 1;
    path_of(p, rel);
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
    char p[DL_PATH_MAX + 8];
    dl_file f;
    mkdirs(rel, 0);
    path_of(p, rel);
    memset(&f, 0, sizeof f);
    if (dl_fs_open(&f, p, 1) == 0)
        dl_fs_write(&f, data, n);
    dl_fs_close(&f);
}

static char *get(const char *rel, int *n)
{
    char p[DL_PATH_MAX + 8], *b;
    dl_file f;
    int s;
    path_of(p, rel);
    s = dl_fs_file_size(p);
    if (s < 0)
        return 0;
    b = calloc(1, (size_t)s + 1);
    memset(&f, 0, sizeof f);
    *n = dl_fs_open(&f, p, 0) == 0 ? dl_fs_read(&f, b, (unsigned)s) : -1;
    dl_fs_close(&f);
    return b;
}

int dl_read_active(char **text)
{
    int n;
    *text = get("active", &n);
    return *text ? n : 0;
}

/* /mods/active's lines: "name crc", "#" comments (dlink.c's rule, short) */
int dl_parse_active(const char *text, u32 len, struct dl_choice *out)
{
    int n = 0;
    unsigned i = 0;
    while (i < len) {
        unsigned e = i, sp;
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

static char inuse[8][DL_PATH_MAX + 8];
static int ninuse;
int dl_payload_held(const char *path, int dir)
{
    int i;
    for (i = 0; i < ninuse && !dir; i++)
        if (!strcmp(inuse[i], path))
            return 1;
    return 0;
}

static char *names[4096];
static int nnames;

static void walk(const char *rel)
{
    struct dl_ent *ents;
    int n = dl_list_dir(rel, 0, 0), i;
    ents = calloc((size_t)(n > 0 ? n : 1), sizeof *ents);
    n = dl_list_dir(rel, ents, n);
    for (i = 0; i < n; i++) {
        char sub[DL_NAME_MAX + 8], *b;
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", ents[i].name);
        if (!strcmp(sub, "~fill"))
            continue;
        if (ents[i].dir) {
            b = malloc(strlen(sub) + 2);
            sprintf(b, "%s/", sub);
            names[nnames++] = b;
            walk(sub);
        } else {
            int k, len = 0;
            char *t = get(sub, &len), *c;
            b = malloc(strlen(sub) + (size_t)(len > 0 ? len : 0) + 2);
            sprintf(b, "%s=", sub);
            c = b + strlen(b);
            for (k = 0; k < len; k++)
                *c++ = t[k] == '\n' ? '|' : t[k];
            *c = 0;
            free(t);
            names[nnames++] = b;
        }
    }
    free(ents);
}

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(void)
{
    static char line[4096];
    int tree = 1, i;
    card = calloc(SECTORS, 512);
    ds_mount();
    while (fgets(line, sizeof line, stdin)) {
        char *c, ent[DL_NAME_MAX + 1];
        line[strcspn(line, "\r\n")] = 0;
        if (tree) {
            if (!strcmp(line, "--")) {
                tree = 0;
                continue;
            }
            if (line[0] && line[strlen(line) - 1] == '/') {
                line[strlen(line) - 1] = 0;
                mkdirs(line, 1);
            } else if ((c = strchr(line, '=')) != 0) {
                *c++ = 0;
                for (i = 0; c[i]; i++)
                    if (c[i] == '|')
                        c[i] = '\n';
                put(line, c, (unsigned)strlen(c));
            }
            continue;
        }
        if (!strcmp(line, "boot")) {
            dl_lib_boot();
            printf("STATS %u %u %u %u %u\n", dl_lib_stats[0], dl_lib_stats[1], dl_lib_stats[2], dl_lib_stats[3],
                   dl_lib_stats[4]);
        } else if (!strncmp(line, "entry ", 6)) {
            int r = dl_lib_entry(line + 6, -1, ent);
            printf("ENTRY %d %s\n", r, ent);
        } else if (!strncmp(line, "release ", 8)) {
            printf("RELEASE %d\n", dl_lib_release(line + 8));
        } else if (!strncmp(line, "links ", 6)) {
            printf("LINKS %d\n", dl_lib_links(line + 6, 0, 0));
        } else if (!strncmp(line, "unlink ", 7)) {
            printf("LINKS %d\n", dl_lib_links(line + 7, 0, 1));
        } else if (!strcmp(line, "fix")) {
            printf("FIX %d\n", dl_lib_fix_active());
        } else if (!strncmp(line, "inuse ", 6) && ninuse < 8) {
            path_of(inuse[ninuse++], line + 6);
        } else if (!strncmp(line, "fill ", 5)) {
            int n = atoi(line + 5);
            char p[DL_PATH_MAX + 8];
            mkdirs("~fill", 1);
            for (i = 0; i < n; i++) {
                snprintf(p, sizeof p, "%s/~fill/%d", DL_DIR, i);
                dl_fs_mkdir(p);
            }
        } else if (!strcmp(line, "tree")) {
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
            int n = 0, k;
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
        }
    }
    return 0;
}
