/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2 0.14's hidden mod library (lib.c), built for the computer over a made-up ekFS:
 * paths below DL_DIR, a file opened to write makes its folders, rename never over a name there.
 * tests/test_drive_lib.py builds it with the host's cc and drives it.
 * stdin: the tree, paths below DL_DIR one a line (a folder ends in "/", a file "PATH=TEXT", "|" a
 * newline in it), then "--", then requests:
 *   boot           dl_lib_boot -> "STATS moved merged renamed dropped failed"
 *   entry REL      dl_lib_entry -> "ENTRY 1 .lib/x.elemod" (a pointer) or "ENTRY 0 REL"
 *   release ENTRY  dl_lib_release -> "RELEASE 1" (gone) or "RELEASE 0"
 *   links ENTRY    dl_lib_links (count) -> "LINKS n"
 *   unlink ENTRY   dl_lib_links (remove) -> "LINKS n"
 *   fix            dl_lib_fix_active -> "FIX r"
 *   inuse REL      the Drive payload table keeps DL_DIR "/" REL (in use)
 *   tree           -> "TREE rel=text ..." sorted ("|" a newline; folders "rel/")
 *   cat REL        -> "CAT text" ("|" a newline) or "CAT none" */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../mods/drive-loader-ar2/dl.h"
#include "../mods/drive-loader-ar2/fs.h"
#include "../mods/drive-loader-ar2/lib.h"

void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
int dl_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }

#include "drive_fake_ekfs.inc"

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

static char inuse[8][DL_PATH_MAX];
static int ninuse;
int dl_payload_held(const char *path, int dir)
{
    int i;
    for (i = 0; !dir && i < ninuse; i++)
        if (!strcmp(inuse[i], path))
            return 1;
    return 0;
}

static int cmp(const void *a, const void *b)
{
    return strcmp(fsn[*(const int *)a].rel, fsn[*(const int *)b].rel);
}

static void show_tree(void)
{
    int idx[MAXF], n = 0, i;
    unsigned k;
    for (i = 0; i < nfs; i++)
        if (fsn[i].rel[0])
            idx[n++] = i;
    qsort(idx, (size_t)n, sizeof idx[0], cmp);
    printf("TREE");
    for (i = 0; i < n; i++) {
        printf(" %s%s", fsn[idx[i]].rel, fsn[idx[i]].dir ? "/" : "=");
        for (k = 0; !fsn[idx[i]].dir && k < fsn[idx[i]].n; k++)
            putchar(fsn[idx[i]].data[k] == '\n' ? '|' : fsn[idx[i]].data[k]);
    }
    printf("\n");
}

int main(void)
{
    static char line[4096];
    char out[DL_NAME_MAX + 1];
    int tree = 1, r;
    unsigned k;
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (tree) {
            char *eq = strchr(line, '=');
            size_t n = strlen(line);
            if (!strcmp(line, "--"))
                tree = 0;
            else if (n && line[n - 1] == '/') {
                line[n - 1] = 0;
                add(line, 1);
            } else if (eq) {
                *eq++ = 0;
                for (k = 0; eq[k]; k++)
                    if (eq[k] == '|')
                        eq[k] = '\n';
                put(line, eq, (unsigned)strlen(eq));
            }
            continue;
        }
        if (!strcmp(line, "boot")) {
            dl_lib_boot();
            printf("STATS %u %u %u %u %u\n", dl_lib_stats[0], dl_lib_stats[1], dl_lib_stats[2], dl_lib_stats[3],
                   dl_lib_stats[4]);
        } else if (!strncmp(line, "entry ", 6)) {
            r = dl_lib_entry(line + 6, -1, out);
            printf("ENTRY %d %s\n", r, out);
        } else if (!strncmp(line, "release ", 8)) {
            printf("RELEASE %d\n", dl_lib_release(line + 8));
        } else if (!strncmp(line, "links ", 6)) {
            printf("LINKS %d\n", dl_lib_links(line + 6, 0, 0));
        } else if (!strncmp(line, "unlink ", 7)) {
            printf("LINKS %d\n", dl_lib_links(line + 7, 0, 1));
        } else if (!strcmp(line, "fix")) {
            printf("FIX %d\n", dl_lib_fix_active());
        } else if (!strncmp(line, "inuse ", 6) && ninuse < 8) {
            snprintf(inuse[ninuse++], DL_PATH_MAX, "%s/%.100s", DL_DIR, line + 6);
        } else if (!strcmp(line, "tree")) {
            show_tree();
        } else if (!strncmp(line, "cat ", 4)) {
            int i = find(line + 4);
            printf("CAT ");
            if (i < 0 || fsn[i].dir)
                printf("none");
            for (k = 0; i >= 0 && !fsn[i].dir && k < fsn[i].n; k++)
                putchar(fsn[i].data[k] == '\n' ? '|' : fsn[i].data[k]);
            printf("\n");
        }
    }
    return 0;
}
