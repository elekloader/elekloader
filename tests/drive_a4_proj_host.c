/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mods/drive-loader-a4mk2/proj.c's pure half (per-project mods, proj.h) on the computer, for
 * tests/test_drive_proj.py. One request a line on stdin, one answer a line on stdout:
 *
 *   encode SLOT LAYOUT N (NAME CRC)...       -> the entry's bytes, hex (SLOT | flags << 8)
 *   decode HEX                               -> SLOT LAYOUT N (NAME CRC)..., or BAD (the same SLOT)
 *   add INDEX|- LAY                          -> the index with LAY's record, hex (BAD for none)
 *   drop INDEX ID                            -> the index without ID, hex
 *   count INDEX                              -> the layouts, or -1
 *   convert INDEX LIVE USED_SOUND USED_KIT SCOPE ID GEN BITS   -> BITS MASK, hex, or NONE
 *   rekey LAY                                -> hex
 *   diff NW (NAME CRC)... NR (NAME CRC)... NL (NAME CRC)...    -> SYM NAME|...
 *   same NA (NAME CRC)... NB (NAME CRC)...   -> 1 or 0
 *   split STORE                              -> LAY UNITS, hex (dstore.c ds_units_split), or BAD
 *   merge LAY|- UNITS|-                      -> hex (ds_units_merge), or BAD
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "proj.h"

void *dl_alloc(u32 n) { return calloc(n ? n : 1, 1); }
void dl_free(void *p) { free(p); }
void dl_breathe(void) {}
s32 dl_read_file(const char *name, u8 *buf, u32 max) { (void)name; (void)buf; (void)max; return -1; }
u8 *dl_host_mem(u32 a) { (void)a; exit(5); }
void dl_apply_site(u32 addr, const u8 *src, u32 len) { (void)addr; (void)src; (void)len; exit(5); }

static char word[1 << 20];

static char *next(void)
{
    if (scanf("%1048575s", word) != 1)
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

static void put(const u8 *p, u32 n)
{
    u32 i;
    if (!p) {
        printf("BAD\n");
        return;
    }
    for (i = 0; i < n; i++)
        printf("%02x", p[i]);
    printf("\n");
}

static int lines(struct dl_choice **out)
{
    int n = (int)strtol(next(), 0, 0), i;
    *out = calloc((size_t)(n ? n : 1), sizeof **out);
    for (i = 0; i < n; i++) {
        strncpy((*out)[i].name, next(), sizeof (*out)[i].name - 1);
        (*out)[i].crc = (u32)strtoul(next(), 0, 16);
    }
    return n;
}

static struct dl_choice *lib;
static int nlib;
static s32 have(const char *name, u32 *crc)
{
    int i;
    for (i = 0; i < nlib; i++)
        if (!strcmp(lib[i].name, name)) {
            *crc = lib[i].crc;
            return 0;
        }
    return -1;
}

int main(void)
{
    for (;;) {
        char *w = next();
        if (!strcmp(w, "encode")) {
            struct pj_entry e;
            int i;
            u32 n;
            u8 *p;
            i = (int)strtol(next(), 0, 0);
            e.slot = (u8)i;
            e.flags = (u8)(i >> 8);
            e.layout = (u32)strtoul(next(), 0, 0);
            e.n = lines(&e.list);
            p = pj_entry_encode(&e, &n);
            put(p, n);
            free(p);
            free(e.list);
        } else if (!strcmp(w, "decode")) {
            struct pj_entry e;
            u32 n;
            u8 *p = unhex(next(), &n);
            int i;
            if (pj_entry_decode(p, n, &e))
                printf("BAD\n");
            else {
                printf("%u %u %d", e.slot | e.flags << 8, e.layout, e.n);
                for (i = 0; i < e.n; i++)
                    printf(" %s %08x", e.list[i].name, e.list[i].crc);
                printf("\n");
            }
            pj_entry_free(&e);
            free(p);
        } else if (!strcmp(w, "add")) {
            u32 ni = 0, nl, n;
            u8 *ix = strcmp(next(), "-") ? unhex(word, &ni) : 0, *lay = unhex(next(), &nl), *p;
            p = pj_known_add(ix, ni, lay, nl, &n);
            put(p, n);
            free(p), free(ix), free(lay);
        } else if (!strcmp(w, "drop")) {
            u32 ni, n, id;
            u8 *ix = unhex(next(), &ni), *p;
            id = (u32)strtoul(next(), 0, 0);
            p = pj_known_drop(ix, ni, id, &n);
            put(p, n);
            free(p), free(ix);
        } else if (!strcmp(w, "count")) {
            u32 ni;
            u8 *ix = unhex(next(), &ni);
            printf("%d\n", pj_known_count(ix, ni));
            free(ix);
        } else if (!strcmp(w, "convert")) {
            struct pj_table t;
            struct ds_flashed fl;
            u32 ni, nl, nb, id, gen, i;
            int scope;
            u8 *ix = unhex(next(), &ni), *live = unhex(next(), &nl), *bits, mask[PJ_KIT_BYTES];
            memset(&fl, 0, sizeof fl);
            fl.used[0] = (u32)strtoul(next(), 0, 0);
            fl.used[1] = (u32)strtoul(next(), 0, 0);
            if (strcmp(next(), "-")) {   /* the build's layout record: its generations, its fields */
                fl.has_lay = 1;
                fl.nf = (u32)strtoul(word, 0, 0);
                fl.gen[0] = (u8)strtoul(next(), 0, 0);
                fl.gen[1] = (u8)strtoul(next(), 0, 0);
                fl.nids = (u32)strtoul(next(), 0, 0);   /* and its layout IDs */
                for (i = 0; i < fl.nids; i++)
                    fl.ids[i] = (u32)strtoul(next(), 0, 0);
                fl.f = calloc(fl.nf + 1, sizeof *fl.f);
                for (i = 0; i < fl.nf; i++) {
                    fl.f[i].scope = (u8)strtoul(next(), 0, 0);
                    fl.f[i].off = (u32)strtoul(next(), 0, 0);
                    fl.f[i].bits = (u8)strtoul(next(), 0, 0);
                    fl.f[i].init = (u32)strtoul(next(), 0, 0);
                    fl.f[i].mod = strdup(next());
                    fl.f[i].sym = strdup(next());
                }
            }
            scope = (int)strtol(next(), 0, 0);
            id = (u32)strtoul(next(), 0, 0);
            gen = (u32)strtoul(next(), 0, 0);
            bits = unhex(next(), &nb);
            if (pj_table_build(&t, ix, ni, live, nl, &fl))
                printf("BAD\n");
            else if (!pj_convert(&t, scope, id, gen, bits, mask))
                printf("NONE\n");
            else {
                for (i = 0; i < nb; i++)
                    printf("%02x", bits[i]);
                printf(" ");
                put(mask, nb);
            }
            pj_table_free(&t);
            free(ix), free(live), free(bits);
        } else if (!strcmp(w, "rekey")) {
            u32 nl, n;
            u8 *lay = unhex(next(), &nl), *p = pj_rekey(lay, nl, &n);
            put(p, n);
            free(p), free(lay);
        } else if (!strcmp(w, "diff")) {
            struct dl_choice *a, *b;
            struct pj_line out[64];
            int na = lines(&a), nb = lines(&b), n, i;
            nlib = lines(&lib);
            n = pj_diff(a, na, b, nb, have, out, 64);
            for (i = 0; i < n; i++)
                printf("%s%c %s", i ? "|" : "", out[i].sym, out[i].name);
            printf("\n");
            free(a), free(b), free(lib);
        } else if (!strcmp(w, "same")) {
            struct dl_choice *a, *b;
            int na = lines(&a), nb = lines(&b);
            printf("%d\n", pj_same_list(a, na, b, nb));
            free(a), free(b);
        } else if (!strcmp(w, "split")) {
            u32 n, nl, nu;
            u8 *p = unhex(next(), &n), *l, *u;
            if (ds_units_split(p, n, &l, &nl, &u, &nu))
                printf("BAD\n");
            else {
                u32 i;
                for (i = 0; i < nl; i++)
                    printf("%02x", l[i]);
                printf(" ");
                put(u, nu);
            }
            free(p);
        } else if (!strcmp(w, "merge")) {
            u32 nl = 0, nu = 0, n;
            u8 *l = strcmp(next(), "-") ? unhex(word, &nl) : 0, *u = strcmp(next(), "-") ? unhex(word, &nu) : 0, *p;
            p = ds_units_merge(l, nl, u, nu, &n);
            put(p, n);
            free(p), free(l), free(u);
        } else
            return 2;
        fflush(stdout);
    }
}
