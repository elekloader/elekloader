/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2 0.21: the +Drive's ekFS calls the move off ekFS needs (ekfs.h). Every ekFS call
 * takes stock's ekFS mutex (0x419f5320) itself and returns an error while ekFS isn't mounted. */

#include "ekfs.h"

/* std::string (copy-on-write, one pointer): ctor from a C string, dtor */
#define STR_NEW ((void (*)(void *, const char *, void *))0x401bcff0)
#define STR_DEL ((void (*)(void *))0x401bb540)

#define FILE_NEW ((void (*)(void *, void *, int))0x4007dcfa)    /* (file, &path, 0 read / 1 write) */
#define FILE_DEL ((void (*)(void *))0x4007d956)                 /* closes when open */
#define FILE_READ ((int (*)(void *, void *, unsigned))0x4007d822)
#define FILE_NODE ((void *(*)(void *))0x4007d9d2)
#define NODE_SIZE ((int (*)(void *))0x4007d9ec)                 /* data size, without the header */
#define FS_DELETE ((int (*)(const char *))0x4007da78)
#define FS_RMDIR ((int (*)(const char *))0x4007bef8)     /* 0, or -1: an empty folder only (SAMPLES' DELETE DIR, 0x400e77b2) */
/* a Directory object (0x130 bytes) and its children (route.c's listing before 0.21) */
#define DIR_NEW ((void (*)(void *, const char *, int))0x4007ed48)
#define DIR_DEL ((void (*)(void *))0x4007ee02)
#define DIR_COUNT ((int (*)(void *))0x4007e1bc)
#define DIR_CHILD 0x4007e794                   /* (dir, i) -> %a0: shared_ptr {node, ctrl} */
#define SP_RELEASE ((void (*)(void *))0x40170bd8)     /* (&ctrl) */
#define NODE_KIND 4                            /* u16, 1: a folder */
#define NODE_NAME 0x14

#define F_OPEN 0x18                       /* u8: the open succeeded */

extern void dl_call_a0(unsigned fn, void *res, void *a, unsigned b);   /* route.s */

static unsigned dir_obj[0x130 / 4];      /* the boot's alone (no other task yet) */

/* A file the loader wrote on ekFS starts with 16 zero bytes (stock's SAMPLES browser lists every
 * folder of ekFS, and LOAD TO PROJECT reads a file's first 16 bytes as FsSample's own header);
 * one without them was not written by the loader and doesn't open. */
int ek_open(ek_file *f, const char *path)
{
    void *s;
    unsigned char h[EK_HEADER];
    int i, k;
    STR_NEW(&s, path, 0);
    FILE_NEW(f, &s, 0);
    STR_DEL(&s);
    if (!f->raw[F_OPEN])
        return -1;
    k = FILE_READ(f, h, EK_HEADER);
    for (i = 0; i < k && !h[i]; i++)
        ;
    return k == EK_HEADER && i == EK_HEADER ? 0 : -1;
}

int ek_read(ek_file *f, void *buf, unsigned n)
{
    return FILE_READ(f, buf, n);
}

int ek_size(ek_file *f)
{
    void *node;
    if (!f->raw[F_OPEN] || !(node = FILE_NODE(f)))
        return -1;
    return NODE_SIZE(node);
}

void ek_close(ek_file *f)
{
    FILE_DEL(f);
}

/* a file that doesn't open to read isn't there (or isn't a file) */
static int file_there(const char *path)
{
    ek_file f;
    void *s;
    int there;
    STR_NEW(&s, path, 0);
    FILE_NEW(&f, &s, 0);
    STR_DEL(&s);
    there = f.raw[F_OPEN] != 0;
    FILE_DEL(&f);
    return there;
}

/* stock's delete gives no result worth trusting (not traced): the file being gone afterwards is */
int ek_delete(const char *path)
{
    FS_DELETE(path);
    return file_there(path) ? -1 : 0;
}

int ek_rmdir(const char *path)
{
    return FS_RMDIR(path) ? -1 : 0;
}

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static int dots(const char *s)
{
    return s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2]));
}

int ek_list(const char *path, struct ek_ent *out, int max)
{
    int i, n, k = 0, bad = 0;
    DIR_NEW(dir_obj, path, 0);
    n = DIR_COUNT(dir_obj);
    if (n <= 0) {                        /* a folder counts "." and "..": none is no folder */
        DIR_DEL(dir_obj);
        return -1;
    }
    for (i = 0; i < n; i++) {
        unsigned sp[2] = {0, 0};
        const unsigned char *node;
        dl_call_a0(DIR_CHILD, sp, dir_obj, (unsigned)i);
        node = (const unsigned char *)sp[0];
        if (node) {
            const char *nm = (const char *)node + NODE_NAME;
            unsigned q = slen(nm), j;
            if (!q || q > 63)
                bad = 1;
            else if (!dots(nm)) {
                if (out && k < max) {
                    for (j = 0; j <= q; j++)
                        out[k].name[j] = nm[j];
                    out[k].dir = *(const unsigned short *)(node + NODE_KIND) == 1;
                }
                k++;
            }
        }
        if (sp[1])
            SP_RELEASE(&sp[1]);
    }
    DIR_DEL(dir_obj);
    return bad ? -1 : k;
}

int ek_exists(const char *path)
{
    return file_there(path) || ek_list(path, 0, 0) >= 0;
}
