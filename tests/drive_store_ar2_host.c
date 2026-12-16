/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2's store (mods/drive-loader-ar2/store.c, 0.21) and the first boot's move off ekFS
 * (migrate.c) on the computer, over a card in RAM that counts the sector writes and can fail one on
 * demand, and a made-up ekFS (tests/test_drive_store_ar2.py runs it). Prints "ok" lines and exits 0,
 * or a FAIL line and exits 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dl.h"
#include "fs.h"
#include "ekfs.h"

#define SECTORS 0x80000u
static unsigned char *card;
static long writes, reads;
static long fail_at = -1;                 /* the write (counted from 0) that fails, -1 none */
static int reads_fail;                    /* every read fails while set */
static unsigned max_written;              /* the highest sector any write reached, +1 */
static unsigned min_written = 0xFFFFFFFFu;

int ds_host_read(unsigned sector, unsigned bytes, void *dest)
{
    if (bytes != 512 || sector >= SECTORS)
        return -1;                        /* the store calls the driver one sector at a time */
    reads++;
    if (reads_fail)
        return -3;
    memcpy(dest, card + (size_t)sector * 512, 512);
    return 0;
}

int ds_host_write(unsigned sector, unsigned bytes, const void *src)
{
    if (bytes != 512 || sector >= SECTORS)
        return -10;
    if (writes++ == fail_at)
        return -2;
    memcpy(card + (size_t)sector * 512, src, 512);
    if (sector < min_written)
        min_written = sector;
    if (sector + 1 > max_written)
        max_written = sector + 1;
    return 0;
}

/* ---- dl.h's helpers the move uses ---- */
unsigned char drive_staging[DL_STAGING_SIZE];
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
void dl_memcpy(void *d, const void *s, u32 n) { memmove(d, s, n); }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
u32 dl_crc32_add(u32 c, const u8 *p, u32 n)
{
    int k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return c;
}

/* ---- a made-up ekFS: absolute paths, files with the loader's 16 zero bytes or without ---- */
#define EKMAX 256
static struct { char path[200]; unsigned char *data; unsigned n; int dir; int used; } ek[EKMAX];
static int ek_fail_delete;                /* ek_delete of this many-th call fails (1-based), 0 none */
static int ek_deletes;
static int ek_short_read;                 /* ek_read gives up after this many bytes of a file, 0 never */

static int ek_find(const char *p)
{
    int i;
    for (i = 0; i < EKMAX; i++)
        if (ek[i].used && !strcmp(ek[i].path, p))
            return i;
    return -1;
}

static void ek_put(const char *p, const unsigned char *d, unsigned n, int dir, int header)
{
    int i;
    for (i = 0; ek[i].used; i++)
        ;
    ek[i].used = 1;
    strcpy(ek[i].path, p);
    ek[i].dir = dir;
    if (!dir) {
        ek[i].n = n + (header ? 16 : 0);
        ek[i].data = calloc(1, ek[i].n + 1);
        memcpy(ek[i].data + (header ? 16 : 0), d, n);
        if (!header && n)
            ek[i].data[0] |= 1;           /* no 16 zero bytes */
    }
}

/* the file object: index, position */
int ek_open(ek_file *f, const char *path)
{
    int i = ek_find(path), *w = (int *)f->raw, k;
    w[0] = -1;
    if (i < 0 || ek[i].dir)
        return -1;
    w[0] = i;
    w[1] = 16;
    if (ek[i].n < 16)
        return -1;
    for (k = 0; k < 16; k++)
        if (ek[i].data[k])
            return -1;
    return 0;
}

int ek_read(ek_file *f, void *buf, unsigned n)
{
    int *w = (int *)f->raw, i = w[0];
    unsigned left;
    if (i < 0)
        return -1;
    if (ek_short_read && (unsigned)w[1] - 16 >= (unsigned)ek_short_read)
        return 0;
    left = ek[i].n - (unsigned)w[1];
    if (n > left)
        n = left;
    memcpy(buf, ek[i].data + w[1], n);
    w[1] += (int)n;
    return (int)n;
}

int ek_size(ek_file *f)
{
    int i = ((int *)f->raw)[0];
    return i < 0 ? -1 : (int)ek[i].n - 16;
}

void ek_close(ek_file *f) { ((int *)f->raw)[0] = -1; }

int ek_delete(const char *path)
{
    int i = ek_find(path);
    if (++ek_deletes == ek_fail_delete)
        return -1;
    if (i >= 0 && !ek[i].dir) {
        free(ek[i].data);
        ek[i].used = 0;
    }
    return ek_find(path) < 0 ? 0 : -1;
}

static int ek_below(const char *q, const char *p)
{
    size_t k = strlen(p);
    return !strncmp(q, p, k) && q[k] == '/';
}

static int ek_child(const char *q, const char *p)
{
    return ek_below(q, p) && !strchr(q + strlen(p) + 1, '/');
}

int ek_rmdir(const char *path)
{
    int i = ek_find(path), j;
    if (i < 0 || !ek[i].dir)
        return -1;
    for (j = 0; j < EKMAX; j++)
        if (ek[j].used && ek_below(ek[j].path, path))
            return -1;
    ek[i].used = 0;
    return 0;
}

int ek_exists(const char *path) { return ek_find(path) >= 0; }

int ek_list(const char *path, struct ek_ent *out, int max)
{
    int i = ek_find(path), j, k = 0;
    if (i < 0 || !ek[i].dir)
        return -1;
    for (j = 0; j < EKMAX; j++)
        if (ek[j].used && ek_child(ek[j].path, path)) {
            if (out && k < max) {
                strcpy(out[k].name, ek[j].path + strlen(path) + 1);
                out[k].dir = (unsigned char)ek[j].dir;
            }
            k++;
        }
    return k;
}

static int ek_count(void)
{
    int j, k = 0;
    for (j = 0; j < EKMAX; j++)
        k += ek[j].used;
    return k;
}

static void ek_wipe(void)
{
    int j;
    for (j = 0; j < EKMAX; j++)
        if (ek[j].used) {
            free(ek[j].data);
            ek[j].used = 0;
        }
}

/* ---- the checks ---- */
static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } else printf("ok %s\n", what); } while (0)

static void remount(void)
{
    ds_ready = 0;
    ds_mount();
}

static unsigned char pat(unsigned i, unsigned seed)
{
    return (unsigned char)(i * 31 + seed * 7 + (i >> 9));
}

static unsigned char *pattern(unsigned size, unsigned seed)
{
    unsigned char *b = malloc(size + 1);
    unsigned i;
    for (i = 0; i < size; i++)
        b[i] = pat(i, seed);
    return b;
}

static int put(const char *path, unsigned size, unsigned seed, unsigned chunk)
{
    dl_file f;
    unsigned char *b = pattern(size, seed);
    unsigned at = 0;
    int r;
    r = dl_fs_open(&f, path, 1);
    while (!r && at < size) {
        unsigned k = size - at < chunk ? size - at : chunk;
        r = dl_fs_write(&f, b + at, k);
        at += k;
    }
    dl_fs_close(&f);
    free(b);
    return r ? r : dl_fs_file_size(path) == (int)size ? 0 : -9;
}

static int same_as(const char *path, unsigned size, unsigned seed, unsigned chunk)
{
    dl_file f;
    unsigned char *b = malloc(size + 1);
    unsigned i, at = 0;
    int ok = dl_fs_open(&f, path, 0) == 0 && dl_fs_size(&f) == (int)size;
    while (ok && at < size) {
        unsigned k = size - at < chunk ? size - at : chunk;
        ok = dl_fs_read(&f, b + at, k) == (int)k;
        at += k;
    }
    ok = ok && dl_fs_read(&f, b, 1) == 0;  /* at the end */
    dl_fs_close(&f);
    for (i = 0; ok && i < size; i++)
        ok = b[i] == pat(i, seed);
    free(b);
    return ok;
}

static int listed(const char *rel, const char *name, int dir)
{
    struct dl_ent e[64];
    int n = dl_list_dir(rel, e, 64), i;
    for (i = 0; i < n; i++)
        if (!strcmp(e[i].name, name) && e[i].dir == dir)
            return 1;
    return 0;
}

static void ek_file_of(const char *p, unsigned size, unsigned seed, int header)
{
    unsigned char *b = pattern(size, seed);
    ek_put(p, b, size, 0, header);
    free(b);
}

/* an older loader's ekFS DL_DIR: the library, a pointer folder, the state files */
static void ek_tree(void)
{
    ek_put(DL_DIR, 0, 0, 1, 1);
    ek_put(DL_DIR "/.lib", 0, 0, 1, 1);
    ek_file_of(DL_DIR "/.lib/big.elemod", 700001, 41, 1);
    ek_file_of(DL_DIR "/.lib/small.elemod", 3, 42, 1);
    ek_put(DL_DIR "/synths", 0, 0, 1, 1);
    ek_put(DL_DIR "/synths/deep", 0, 0, 1, 1);
    ek_file_of(DL_DIR "/synths/deep/ptr.elemod", 20, 43, 1);
    ek_file_of(DL_DIR "/active", 0, 44, 1);
    ek_file_of(DL_DIR "/.store", 1234, 45, 1);
    ek_put(DL_DIR "/.projects", 0, 0, 1, 1);
    ek_file_of(DL_DIR "/.projects/s001", 77, 46, 1);
}

static int moved_ok(void)
{
    return same_as(DL_DIR "/.lib/big.elemod", 700001, 41, 0x8000) && same_as(DL_DIR "/.lib/small.elemod", 3, 42, 1)
        && same_as(DL_DIR "/synths/deep/ptr.elemod", 20, 43, 7) && same_as(DL_DIR "/active", 0, 44, 1)
        && same_as(DL_DIR "/.store", 1234, 45, 100) && same_as(DL_DIR "/.projects/s001", 77, 46, 77)
        && listed("synths", "deep", 1);
}

int main(void)
{
    static const unsigned sizes[] = {0, 1, 511, 512, 513, 4096, 100000, 1500001};
    unsigned i, largest, total;
    char p[DL_PATH_MAX + 80];
    card = calloc((size_t)SECTORS, 512);
    if (!card)
        return 2;
    memset(card, 0x5A, (size_t)DS_END * 512); /* a used card: not zeros where the store goes */

    CHECK(DS_FIRST * 512u == 0x00608000u && DS_END * 512u == 0x0a23e000u, "the store is 00608000..0a23e000");
    CHECK(ds_mount() == 0 && dl_list_dir("", 0, 0) == 0, "a card with no store reads as an empty one");
    CHECK(writes == 0, "mounting writes nothing");
    CHECK(dl_fs_mkdir(DL_DIR) == 0, "DL_DIR is always there");

    for (i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        snprintf(p, sizeof p, DL_DIR "/f%u.elemod", i);
        CHECK(put(p, sizes[i], i, 1000 + i * 77) == 0, "write a file");
        CHECK(same_as(p, sizes[i], i, 333 + i), "read it back in odd chunks");
        CHECK(same_as(p, sizes[i], i, 0x8000), "and in 32 KB stretches");
    }
    remount();
    for (i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        snprintf(p, sizeof p, DL_DIR "/f%u.elemod", i);
        CHECK(same_as(p, sizes[i], i, 4096), "every file after a remount");
    }
    CHECK(min_written >= DS_FIRST && max_written <= DS_END, "every write inside the store's range");

    /* dl_fs_seek (payload.c's reader) */
    {
        dl_file f;
        unsigned char b[600];
        int ok = dl_fs_open(&f, DL_DIR "/f6.elemod", 0) == 0;
        dl_fs_seek(&f, 99000);
        ok = ok && dl_fs_read(&f, b, 600) == 600 && b[0] == pat(99000, 6) && b[599] == pat(99599, 6);
        dl_fs_seek(&f, 200000);
        ok = ok && dl_fs_read(&f, b, 10) == 0;
        dl_fs_close(&f);
        CHECK(ok, "a seek, then a read from there; past the end reads nothing");
    }

    /* a write that fails leaves the old file */
    fail_at = writes + 1;
    CHECK(put(DL_DIR "/f6.elemod", 70000, 99, 0x8000) != 0, "a failed write is refused");
    fail_at = -1;
    CHECK(same_as(DL_DIR "/f6.elemod", 100000, 6, 4096), "and the old file stays");
    CHECK(put(DL_DIR "/f6.elemod", 70000, 99, 0x8000) == 0 && same_as(DL_DIR "/f6.elemod", 70000, 99, 4096),
          "a replaced file reads as the new one");

    /* a cut while the directory is written: the older copy stands */
    {
        unsigned g = ds_gen;
        fail_at = writes + 1;             /* the entries go, a later write fails */
        CHECK(dl_fs_delete(DL_DIR "/f1.elemod") != 0, "a delete whose directory write fails is refused");
        fail_at = -1;
        remount();
        CHECK(ds_gen == g && dl_fs_file_size(DL_DIR "/f1.elemod") == 1, "the store is as before it");
        CHECK(dl_fs_delete(DL_DIR "/f1.elemod") == 0 && dl_fs_file_size(DL_DIR "/f1.elemod") < 0, "delete");
        remount();
        CHECK(dl_fs_file_size(DL_DIR "/f1.elemod") < 0 && ds_gen == g + 1, "and it stays deleted");
        card[(size_t)(ds_gen & 1 ? DS_COPY_A : DS_COPY_B) * 512 + 512 + 3] ^= 0xFF;
        remount();
        CHECK(ds_gen == g && dl_fs_file_size(DL_DIR "/f1.elemod") == 1, "a torn newer copy falls back to the older");
        CHECK(dl_fs_delete(DL_DIR "/f1.elemod") == 0, "and the next change writes over the torn one");
        remount();
        CHECK(dl_fs_file_size(DL_DIR "/f1.elemod") < 0, "which then stands");
    }

    /* a read that fails at mount: the store stays unread and nothing is written over it */
    {
        long w = writes;
        ds_ready = 0;
        reads_fail = 1;
        CHECK(ds_mount() != 0 && !ds_ready, "a failed read leaves the store unread");
        CHECK(dl_fs_mkdir(DL_DIR "/x") != 0 && writes == w, "and a change can't write a fresh directory");
        reads_fail = 0;
        CHECK(ds_mount() == 0 && same_as(DL_DIR "/f0.elemod", 0, 0, 1) && same_as(DL_DIR "/f7.elemod", 1500001, 7, 0x8000),
              "the next mount reads it whole");
    }

    /* folders */
    CHECK(dl_fs_mkdir(DL_DIR "/a/b") != 0, "mkdir needs its parent");
    CHECK(dl_fs_mkdir(DL_DIR "/a") == 0 && dl_fs_mkdir(DL_DIR "/a/b") == 0 && dl_fs_mkdir(DL_DIR "/a/b/c") == 0,
          "mkdir, three deep");
    CHECK(put(DL_DIR "/a/b/c/x.elemod", 9000, 5, 512) == 0, "a file in it");
    CHECK(listed("", "a", 1) && listed("a", "b", 1) && listed("a/b/c", "x.elemod", 0) && !listed("", "b", 1),
          "listings show each level's own entries, without . and ..");
    CHECK(dl_fs_rename(DL_DIR "/a/b", DL_DIR "/moved") == 0 && same_as(DL_DIR "/moved/c/x.elemod", 9000, 5, 700),
          "a folder moves with everything below it");
    CHECK(dl_fs_delete(DL_DIR "/moved/c/x.elemod") == 0 && dl_fs_rmdir(DL_DIR "/moved/c") == 0
          && dl_fs_rmdir(DL_DIR "/moved") == 0 && dl_fs_rmdir(DL_DIR "/a") == 0, "empty folders go");
    CHECK(dl_fs_open(&(dl_file){0}, "/projects/x", 1) != 0 && dl_fs_mkdir("/other") != 0, "nothing outside DL_DIR");
    ds_room(&largest, &total);
    CHECK(largest > 150u << 20 && total >= largest, "about 156 MiB free");

    /* a batch: nothing on the card until it ends; dropped, the store is as it was */
    {
        unsigned g = ds_gen;
        long w;
        ds_batch_begin();
        CHECK(put(DL_DIR "/b1", 5000, 61, 512) == 0 && dl_fs_mkdir(DL_DIR "/bd") == 0
              && put(DL_DIR "/bd/b2", 9000, 62, 4096) == 0, "files and a folder in a batch");
        CHECK(same_as(DL_DIR "/b1", 5000, 61, 512) && same_as(DL_DIR "/bd/b2", 9000, 62, 900), "read back inside it");
        CHECK(ds_gen == g, "no directory write inside a batch");
        ds_batch_end(0);
        CHECK(dl_fs_file_size(DL_DIR "/b1") < 0 && !listed("", "bd", 1) && ds_gen == g, "dropped: as it was");
        ds_batch_begin();
        put(DL_DIR "/b1", 5000, 61, 512);
        dl_fs_mkdir(DL_DIR "/bd");
        put(DL_DIR "/bd/b2", 9000, 62, 4096);
        w = writes;
        CHECK(ds_batch_end(1) == 0 && ds_gen == g + 1, "kept: one directory write");
        CHECK(writes - w <= 2 + 3, "... of a few sectors");
        remount();
        CHECK(same_as(DL_DIR "/b1", 5000, 61, 512) && same_as(DL_DIR "/bd/b2", 9000, 62, 900), "... on the card");
        ds_batch_begin();
        put(DL_DIR "/b3", 100, 63, 100);
        fail_at = writes;
        CHECK(ds_batch_end(1) != 0, "a batch whose directory write fails is refused");
        fail_at = -1;
        CHECK(dl_fs_file_size(DL_DIR "/b3") < 0 && same_as(DL_DIR "/b1", 5000, 61, 512), "and the store is as before it");
    }

    /* ---- the move off ekFS ---- */
    CHECK(dl_migrate() == DL_MIG_NONE && dl_mig_result == DL_MIG_NONE, "no ekFS DL_DIR: nothing to move");

    ek_tree();
    {
        unsigned g = ds_gen;
        ek_short_read = 600000;           /* big.elemod's read stops short */
        CHECK(dl_migrate() == DL_MIG_FAILED, "a copy that fails: the move fails");
        ek_short_read = 0;
        CHECK(ds_gen == g && dl_fs_file_size(DL_DIR "/.store") < 0 && dl_fs_file_size(DL_DIR "/.lib/small.elemod") < 0,
              "... the store as it was");
        CHECK(ek_find(DL_DIR "/.lib/big.elemod") >= 0 && ek_count() == 11, "... and ekFS DL_DIR untouched");
        CHECK(strstr(dl_mig_fail, "big.elemod") != 0, "... naming the file");
        fail_at = writes + 40;            /* a write inside a copy */
        CHECK(dl_migrate() == DL_MIG_FAILED && ek_count() == 11 && ds_gen == g, "a failed store write: the same");
        fail_at = -1;
    }
    CHECK(dl_migrate() == DL_MIG_DONE, "the move");
    CHECK(moved_ok(), "every file in the store, byte for byte, without the 16 zero bytes");
    CHECK(dl_mig_files == 6 && ek_count() == 0, "six files moved, ekFS DL_DIR gone");
    CHECK(dl_fs_file_size(DL_DIR "/.moved") < 0, "the marker gone with it");
    CHECK(same_as(DL_DIR "/b1", 5000, 61, 512), "the store's own files stay");
    remount();
    CHECK(moved_ok(), "... on the card");
    CHECK(dl_migrate() == DL_MIG_NONE, "the next boot has nothing to move");

    /* deletes that fail part way: copies are in, the rest of ekFS DL_DIR goes next boot */
    ek_tree();
    ek_file_of(DL_DIR "/synths/kick.wav", 5000, 50, 0);   /* not the loader's: no 16 zero bytes */
    ek_deletes = 0;
    ek_fail_delete = 2;
    CHECK(dl_migrate() == DL_MIG_LEFT, "a failed delete: moved, ekFS DL_DIR partly left");
    CHECK(moved_ok() && dl_fs_file_size(DL_DIR "/.moved") == (int)strlen("ekFS " DL_DIR " moved\n"),
          "... the copies and the marker in");
    CHECK(dl_mig_skipped == 1 && dl_fs_file_size(DL_DIR "/synths/kick.wav") < 0, "... a file not the loader's not copied");
    {
        unsigned g = ds_gen;
        ek_fail_delete = 0;
        dl_fs_delete(DL_DIR "/active");   /* changed after the move: the next boot doesn't copy again */
        g = ds_gen;
        CHECK(dl_migrate() == DL_MIG_LEFT && ds_gen == g, "next boot: deletes only (the other file still there)");
        CHECK(dl_fs_file_size(DL_DIR "/active") < 0, "... nothing copied over the store's files");
        CHECK(ek_count() == 3 && ek_find(DL_DIR "/synths/kick.wav") >= 0, "... only the other file and its two folders left");
        ek_delete(DL_DIR "/synths/kick.wav");
        CHECK(dl_migrate() == DL_MIG_DONE && ek_count() == 0 && dl_fs_file_size(DL_DIR "/.moved") < 0,
              "once it is gone, ekFS DL_DIR and the marker go");
    }
    ek_wipe();

    /* a tree too large for the store's directory: refused whole */
    {
        unsigned g = ds_gen;
        ek_put(DL_DIR, 0, 0, 1, 1);
        for (i = 0; i < 200; i++) {
            snprintf(p, sizeof p, DL_DIR "/n%03u.elemod", i);
            ek_file_of(p, 10, i, 1);
        }
        /* fill the directory nearly full first */
        for (i = 0; dl_list_dir("", 0, 0) < DS_MAX - 100; i++) {
            snprintf(p, sizeof p, DL_DIR "/z%04u", i);
            if (put(p, 1, 1, 1))
                break;
        }
        g = ds_gen;
        CHECK(dl_migrate() == DL_MIG_FAILED && ds_gen == g && dl_fs_file_size(DL_DIR "/n000.elemod") < 0
              && ek_count() == 201, "a move the directory has no room for: refused, both as they were");
        ek_wipe();
    }
    CHECK(min_written >= DS_FIRST && max_written <= DS_END, "still nothing written outside the range");

    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
