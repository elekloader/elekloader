/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A made-up file store (before 0.21 ekFS) for the Drive Loader's host tests (tests/drive_lib_host.c, tests/drive_projunit_host.c):
 * paths below DL_DIR, a file opened to write makes its folders, rename never over a name there.
 * Include it after dl.h and fs.h. */
#define MAXF 512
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
    if ((s = strrchr(parent, '/')) != 0) {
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
    fsn[i].data = 0;
    fsn[i].rel[0] = 0;
    return 0;
}
int dl_fs_rename(const char *a, const char *b)
{
    const char *ra = rel_of(a), *rb = rel_of(b);
    char parent[DL_NAME_MAX + 8], *s;
    int i = ra ? find(ra) : -1;
    if (i < 0 || !rb || find(rb) >= 0)
        return -1;
    strcpy(parent, rb);
    if ((s = strrchr(parent, '/')) != 0) {        /* stock's: the folder must be there */
        *s = 0;
        if (find(parent) < 0)
            return -1;
    }
    strcpy(fsn[i].rel, rb);
    return 0;
}
int dl_fs_mkdir(const char *p)
{
    const char *r = rel_of(p);
    if (!r || !r[0] || find(r) >= 0)
        return -1;
    add(r, 1);
    return 0;
}
struct hf { int i; unsigned at; };
int dl_fs_open(dl_file *f, const char *p, int write)
{
    struct hf *h = (struct hf *)(void *)f;
    const char *r = rel_of(p);
    h->i = r ? find(r) : -1;
    h->at = 0;
    if (write && r) {
        put(r, "", 0);
        h->i = find(r);
    }
    return h->i < 0 || fsn[h->i].dir ? -1 : 0;
}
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

int dl_list_dir(const char *rel, struct dl_ent *out, int max)
{
    int i, k = 0;
    size_t n = strlen(rel);
    if (n && (find(rel) < 0 || !fsn[find(rel)].dir))
        return 0;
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
    return out ? (k < max ? k : max) : k;          /* the count, without "." and "..", as the store's (0.21) */
}

