/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3: the hidden mod library (lib.h, LIBRARY.md), drive-loader-ar2 0.14's lib.c
 * on the loader's own store: a file written replaces the old one of its name only at its close
 * (fs.h), and a listing carries each file's size from the directory. */
#include "dl.h"
#include "fs.h"
#include "lib.h"
#include "skip.h"

unsigned dl_lib_stats[5];                /* the last boot's: moved, merged, renamed, dropped, failed */

/* ---- small helpers ---- */

static char *cat(char *at, char *end, const char *s)
{
    while (*s && at < end - 1)
        *at++ = *s++;
    *at = 0;
    return at;
}

static void path_of(char *out, const char *rel)
{
    char *end = out + DL_PATH_MAX;
    cat(cat(out, end, DL_DIR "/"), end, rel);
}

static const char *base_of(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '/')
            b = p + 1;
    return b;
}

static int ends_elemod(const char *s)
{
    u32 n = dl_strlen(s);
    return n > 7 && !dl_strcmp(s + n - 7, ".elemod");
}

/* rel "/" name into out (DL_NAME_MAX + 1 bytes). -> 0 when it doesn't fit */
static int join(char *out, const char *rel, const char *name)
{
    u32 a = dl_strlen(rel), b = dl_strlen(name);
    if (a + (a ? 1 : 0) + b > DL_NAME_MAX)
        return 0;
    dl_memcpy(out, rel, a);
    if (a)
        out[a++] = '/';
    dl_memcpy(out + a, name, b + 1);
    return 1;
}

int dl_lib_in(const char *rel)
{
    static const char lib[] = DL_LIB "/";
    u32 i;
    for (i = 0; i < sizeof lib - 1; i++)
        if (rel[i] != lib[i])
            return 0;
    return rel[i] != 0;
}

/* a library entry's file name: a plain .elemod name, no folder */
static int entry_name_ok(const char *s, u32 n)
{
    u32 i;
    if (n <= 7 || n > DL_SEG_MAX || s[0] == '.' || s[0] == ' ')
        return 0;
    for (i = 0; i < n; i++)
        if (s[i] == '/' || s[i] == '\\' || (u8)s[i] < 0x20)
            return 0;
    return s[n - 7] == '.' && s[n - 6] == 'e' && s[n - 5] == 'l' && s[n - 4] == 'e' && s[n - 3] == 'm'
        && s[n - 2] == 'o' && s[n - 1] == 'd';
}

static void entry_of(char *out, const char *name, u32 n)
{
    char *end = out + DL_NAME_MAX + 1, *at = cat(out, end, DL_LIB "/");
    if (at + n >= end)
        n = (u32)(end - at - 1);
    dl_memcpy(at, name, n);
    at[n] = 0;
}

/* ---- pointers ---- */

int dl_lib_entry(const char *rel, int size, char *out)
{
    char path[DL_PATH_MAX], data[DL_PTR_MAX + 1];
    dl_file f;
    s32 n = -1;
    const char *b = base_of(rel);
    if (dl_lib_in(rel) || !ends_elemod(b))
        goto none;
    if (size <= 0) {                     /* unknown (a listing's 0 is read again: a pointer is never empty) */
        path_of(path, rel);
        size = dl_fs_file_size(path);
    }
    if (size < DL_LIB_TAG_LEN || size > DL_PTR_MAX)
        goto none;
    if (size == DL_LIB_TAG_LEN) {        /* the tag alone: no read (the MODS page lists folders
                                          * without opening a file) */
        entry_of(out, b, dl_strlen(b));
        return 1;
    }
    path_of(path, rel);
    dl_memset(&f, 0, sizeof f);
    if (dl_fs_open(&f, path, 0) == 0)
        n = dl_fs_read(&f, data, (u32)size);
    dl_fs_close(&f);
    if (n != size || data[0] != 'L' || data[1] != 'I' || data[2] != 'B' || data[3] != ':')
        goto none;
    if (!entry_name_ok(data + DL_LIB_TAG_LEN, (u32)n - DL_LIB_TAG_LEN))
        goto none;
    entry_of(out, data + DL_LIB_TAG_LEN, (u32)n - DL_LIB_TAG_LEN);
    return 1;
none:
    if (out != rel)
        cat(out, out + DL_NAME_MAX + 1, rel);
    return 0;
}

int dl_lib_put(const char *rel, const char *entry)
{
    char path[DL_PATH_MAX], data[DL_PTR_MAX + 1];
    const char *e = base_of(entry), *b = base_of(rel);
    dl_file f;
    u32 n;
    int r;
    data[0] = 0;
    cat(data, data + sizeof data, DL_LIB_TAG);
    if (dl_strcmp(e, b))
        cat(data + DL_LIB_TAG_LEN, data + sizeof data, e);
    n = dl_strlen(data);
    path_of(path, rel);
    dl_memset(&f, 0, sizeof f);          /* over a stray file there or an old pointer, at the close */
    r = dl_fs_open(&f, path, 1);
    if (!r)
        r = dl_fs_write(&f, data, n);
    dl_fs_close(&f);
    if (!r && dl_fs_file_size(path) != (int)n)
        r = -1;
    return r;
}

/* ---- the tree walk: every .elemod file below DL_DIR, to DL_DEPTH folders, the library left out ---- */

typedef int (*visit_fn)(void *ctx, const char *rel, const struct dl_ent *e);

/* rel's files to `visit` (a result != 0 stops the walk), then its folders. -> 0, the visit's
 * result, or -1 for no memory */
static int walk(const char *rel, int depth, visit_fn visit, void *ctx)
{
    struct dl_ent *ents;
    char sub[DL_NAME_MAX + 1];
    int n, i, r = 0, pass;
    n = dl_list_dir(rel, 0, 0);
    ents = dl_alloc((u32)(n > 0 ? n : 1) * sizeof *ents);
    if (!ents)
        return -1;
    n = dl_list_dir(rel, ents, n);
    for (pass = 0; pass < 2 && !r; pass++)
        for (i = 0; i < n && !r; i++) {
            if (ents[i].name[0] == '.' || (int)ents[i].dir != pass || !join(sub, rel, ents[i].name))
                continue;
            if (!pass) {
                if (ends_elemod(ents[i].name))
                    r = visit(ctx, sub, &ents[i]);
            } else if (depth < DL_DEPTH)
                r = walk(sub, depth + 1, visit, ctx);
        }
    dl_free(ents);
    return r;
}

struct links {
    const char *entry, *skip;
    int remove, n;
};

static int links_visit(void *ctx, const char *rel, const struct dl_ent *e)
{
    struct links *l = ctx;
    char ent[DL_NAME_MAX + 1], path[DL_PATH_MAX];
    if ((l->skip && !dl_strcmp(rel, l->skip)) || !dl_lib_entry(rel, e->size, ent) || dl_strcmp(ent, l->entry))
        return 0;
    if (l->remove) {
        path_of(path, rel);
        if (dl_fs_delete(path))
            return 0;
    }
    l->n++;
    return 0;
}

int dl_lib_links(const char *entry, const char *skip, int remove)
{
    struct links l;
    l.entry = entry;
    l.skip = skip;
    l.remove = remove;
    l.n = 0;
    return walk("", 0, links_visit, &l) < 0 ? -1 : l.n;
}

/* ---- /mods/active ---- */

static struct dl_choice *active_set(int *n)
{
    char *text = 0;
    s32 len = dl_read_active(&text);
    struct dl_choice *set = 0;
    int m = len > 0 ? dl_parse_active(text, (u32)len, 0) : 0;
    if (m > 0 && (set = dl_alloc((u32)m * sizeof *set)) != 0)
        dl_parse_active(text, (u32)len, set);
    else
        m = 0;
    dl_free(text);
    *n = m;
    return set;
}

int dl_lib_chosen(const char *entry)
{
    int n, i, r = 0;
    struct dl_choice *set = active_set(&n);
    for (i = 0; i < n && !r; i++)
        r = !dl_strcmp(set[i].name, entry);
    dl_free(set);
    return r;
}

extern int dl_payload_held(const char *path, int dir) __attribute__((weak));   /* payload.c */

static int held(const char *rel)
{
    char path[DL_PATH_MAX];
    if (!&dl_payload_held)
        return 0;
    path_of(path, rel);
    return dl_payload_held(path, 0);
}

int dl_lib_drop(const char *entry)
{
    char path[DL_PATH_MAX + 4];
    u32 k;
    int r;
    path_of(path, entry);
    r = dl_fs_delete(path);
    k = dl_strlen(path);
    cat(path + k, path + sizeof path, DL_NEW);
    dl_fs_delete(path);
    return r;
}

int dl_lib_release(const char *entry)
{
    if (!dl_lib_in(entry) || dl_lib_links(entry, 0, 0) != 0 || dl_lib_chosen(entry) || held(entry))
        return 0;
    return dl_lib_drop(entry) == 0;
}

/* active written from set (n lines; a name "" is left out), as the boot's write_active: straight
 * over active, which the store replaces only at the close. -> 0, -1 */
static int write_set(const struct dl_choice *set, int n)
{
    static const char head[] = "# names the library's entries\n";
    char path[DL_PATH_MAX], *text, *at, *end;
    dl_file f;
    u32 len = sizeof head + (u32)n * (DL_LINE_NAME_MAX + 12);
    int i, d, r;
    text = dl_alloc(len);
    if (!text)
        return -1;
    end = text + len;
    at = cat(text, end, head);
    for (i = 0; i < n; i++) {
        if (!set[i].name[0])
            continue;
        at = cat(cat(at, end, set[i].name), end, " ");
        for (d = 28; d >= 0 && at < end - 2; d -= 4)
            *at++ = "0123456789abcdef"[set[i].crc >> d & 15];
        at = cat(at, end, "\n");
    }
    path_of(path, "active");
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, path, 1);
    if (!r)
        r = dl_fs_write(&f, text, (u32)(at - text));
    dl_fs_close(&f);
    if (!r && dl_fs_file_size(path) != (int)(at - text))
        r = -1;
    dl_free(text);
    return r;
}

int dl_lib_fix_active(void)
{
    char ent[DL_NAME_MAX + 1];
    int n, i, k, changed = 0, r = 0;
    struct dl_choice *set = active_set(&n);
    for (i = 0; i < n; i++) {
        if (!dl_lib_in(set[i].name) && dl_lib_entry(set[i].name, -1, ent) && dl_strlen(ent) < DL_LINE_NAME_MAX) {
            cat(set[i].name, set[i].name + DL_LINE_NAME_MAX, ent);
            changed = 1;
        }
        for (k = 0; k < i; k++)
            if (set[i].name[0] && !dl_strcmp(set[k].name, set[i].name)) {
                set[i].name[0] = 0;      /* one line an entry */
                changed = 1;
            }
    }
    if (changed)
        r = write_set(set, n);
    dl_free(set);
    return r;
}

/* ---- the boot: migration, then the entries nothing names ---- */

/* the data of two files below DL_DIR is the same */
static int same_bytes(const char *a, const char *b)
{
    char pa[DL_PATH_MAX], pb[DL_PATH_MAX];
    dl_file fa, fb;
    u8 *buf;
    s32 sa, sb, x, y, i;
    int same = 0;
    path_of(pa, a);
    path_of(pb, b);
    sa = dl_fs_file_size(pa);
    sb = dl_fs_file_size(pb);
    if (sa < 0 || sa != sb || !(buf = dl_alloc(2 * 4096)))
        return 0;
    dl_memset(&fa, 0, sizeof fa);
    dl_memset(&fb, 0, sizeof fb);
    if (dl_fs_open(&fa, pa, 0) == 0 && dl_fs_open(&fb, pb, 0) == 0) {
        same = 1;
        while (same && sa > 0) {
            x = dl_fs_read(&fa, buf, 4096);
            y = dl_fs_read(&fb, buf + 4096, 4096);
            if (x <= 0 || x != y) {
                same = 0;
                break;
            }
            for (i = 0; i < x && same; i++)
                same = buf[i] == buf[4096 + i];
            sa -= x;
        }
    }
    dl_fs_close(&fa);
    dl_fs_close(&fb);
    dl_free(buf);
    return same;
}

/* the library's <name>, or <name>-k for k >= 2, into out (DL_NAME_MAX + 1 bytes) -> 0 when it
 * doesn't fit a file name */
static int dup_name(char *out, const char *name, int k)
{
    char t[DL_SEG_MAX + 8], *end = t + sizeof t, *at;
    u32 n = dl_strlen(name) - 7;         /* without ".elemod" */
    dl_memcpy(t, name, n);
    at = t + n;
    if (k > 1) {
        *at++ = '-';
        if (k >= 10)
            *at++ = (char)('0' + k / 10);
        *at++ = (char)('0' + k % 10);
    }
    *at = 0;
    at = cat(at, end, ".elemod");
    if ((u32)(at - t) > DL_SEG_MAX)
        return 0;
    entry_of(out, t, (u32)(at - t));
    return 1;
}

static int exists(const char *rel)
{
    char path[DL_PATH_MAX];
    path_of(path, rel);
    return dl_fs_file_size(path) >= 0;
}

/* rel's <name>.new (an upload over it while it was in use) goes with it to entry's */
static void move_new(const char *rel, const char *entry)
{
    char a[DL_PATH_MAX + 4], b[DL_PATH_MAX + 4];
    path_of(a, rel);
    cat(a + dl_strlen(a), a + sizeof a, DL_NEW);
    if (dl_fs_file_size(a) < 0)
        return;
    path_of(b, entry);
    cat(b + dl_strlen(b), b + sizeof b, DL_NEW);
    dl_fs_delete(b);
    if (dl_fs_rename(a, b))
        dl_fs_delete(a);
}

/* one .elemod below DL_DIR that is no pointer: into the library */
static int migrate_visit(void *ctx, const char *rel, const struct dl_ent *e)
{
    char ent[DL_NAME_MAX + 1], a[DL_PATH_MAX], b[DL_PATH_MAX];
    const char *name = base_of(rel);
    int k;
    (void)ctx;
    if (dl_lib_entry(rel, e->size, ent))
        return 0;                        /* a pointer already */
    for (k = 1; k <= DL_LIB_DUPS; k++) {
        if (!dup_name(ent, name, k))
            break;
        if (!exists(ent)) {              /* a free name: the file moves there (the store renames in
                                          * its directory, the sectors stay) */
            path_of(a, rel);
            path_of(b, ent);
            if (dl_fs_rename(a, b))
                break;
            if (dl_lib_put(rel, ent)) {  /* no pointer (the directory full): back where it was, so
                                          * the sweep can't take it */
                dl_fs_rename(b, a);
                break;
            }
            dl_lib_stats[k > 1 ? 2 : 0]++;
            move_new(rel, ent);
            return 0;
        }
        if (same_bytes(rel, ent)) {      /* the same mod: one entry, the pointer written over the
                                          * file (the store replaces it at the close) */
            if (dl_lib_put(rel, ent))
                break;
            dl_lib_stats[1]++;
            move_new(rel, ent);
            return 0;
        }
    }
    dl_lib_stats[4]++;                   /* left where it is: it still loads as its own entry */
    return 0;
}

/* the entries the pointers name, for the boot's sweep */
struct named {
    char (*names)[DL_SEG_MAX + 1];
    int n, cap;
};

static int named_visit(void *ctx, const char *rel, const struct dl_ent *e)
{
    struct named *s = ctx;
    char ent[DL_NAME_MAX + 1];
    int i;
    if (!dl_lib_entry(rel, e->size, ent))
        return 0;
    for (i = 0; i < s->n; i++)
        if (!dl_strcmp(s->names[i], base_of(ent)))
            return 0;
    if (s->n >= s->cap)
        return -1;
    cat(s->names[s->n], s->names[s->n] + DL_SEG_MAX + 1, base_of(ent));
    s->n++;
    return 0;
}

/* each entry no pointer and no line of active names goes (a crash between an entry's write and its
 * pointer's, or a pointer deleted while its mod was in the build) */
static void sweep(void)
{
    struct dl_ent *ents;
    struct named s;
    struct dl_choice *set;
    char ent[DL_NAME_MAX + 1];
    int n, i, k, m, keep;
    n = dl_list_dir(DL_LIB, 0, 0);
    if (n <= 0)
        return;
    ents = dl_alloc((u32)n * sizeof *ents);
    s.cap = 2 * n + 16;                  /* the entries, and pointers to entries not there */
    s.n = 0;
    s.names = dl_alloc((u32)s.cap * sizeof *s.names);
    if (!ents || !s.names || walk("", 0, named_visit, &s) < 0) {
        dl_free(ents);
        dl_free(s.names);
        return;                          /* not sure what is named: nothing goes */
    }
    n = dl_list_dir(DL_LIB, ents, n);
    set = active_set(&m);
    for (i = 0; i < n; i++) {
        if (ents[i].dir || !ends_elemod(ents[i].name))
            continue;                    /* <name>.new and the like go with their entry */
        keep = 0;
        for (k = 0; k < s.n && !keep; k++)
            keep = !dl_strcmp(s.names[k], ents[i].name);
        entry_of(ent, ents[i].name, dl_strlen(ents[i].name));
        for (k = 0; k < m && !keep; k++)
            keep = !dl_strcmp(set[k].name, ent);
        if (!keep && !dl_lib_drop(ent))
            dl_lib_stats[3]++;
    }
    dl_free(set);
    dl_free(ents);
    dl_free(s.names);
}

void dl_lib_boot(void)
{
    char path[DL_PATH_MAX];
    int i;
    for (i = 0; i < 5; i++)
        dl_lib_stats[i] = 0;
    if (dl_list_dir("", 0, 0) <= 0)      /* an empty DL_DIR: nothing to do */
        return;
    path_of(path, DL_LIB);
    if (dl_list_dir(DL_LIB, 0, 0) <= 0)
        dl_fs_mkdir(path);               /* the first boot of the library */
    walk("", 0, migrate_visit, 0);
    dl_lib_fix_active();
    sweep();
}
