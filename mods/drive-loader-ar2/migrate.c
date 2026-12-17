/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2 0.21: the first boot's move of the loader's files off the +Drive's ekFS into the
 * store (fs.h, dl_migrate; STORE.md). Decided 2026-12-09: copy every file of ekFS
 * DL_DIR into the store, check each copy's CRC-32 against the ekFS file, and delete ekFS DL_DIR only
 * once all of them check.
 *
 * The copies go in as one batch (store.c ds_batch_begin): each file is written into sectors no
 * entry holds, read back and checked, and the store's directory names them all in one write at the
 * end, together with the marker DL_DIR "/" MIG_MARK. A copy or check that fails drops the batch,
 * so the store stays as it was and ekFS DL_DIR is untouched; the next boot tries again. A power cut
 * before the directory write is the same. After it, the marker says the copies are in, and the
 * deletes of ekFS DL_DIR run (again, at each boot, until it is gone); the marker goes last.
 *
 * Only files the loader wrote move (each starts with ekFS's 16 zero bytes, which the copy drops); any
 * other file stays on ekFS with its folders, and is named in .status. Runs in the boot (no other
 * task yet), before the crash guard: holding [NO] at power-on skips it with the mods. */
#include "dl.h"
#include "fs.h"
#include "ekfs.h"

#define MIG_MARK ".moved"                /* in the store's DL_DIR: the copies are in, ekFS DL_DIR to delete */
#define MIG_DEPTH 6                      /* folder levels walked (the route makes DL_DEPTH) */

extern unsigned char drive_staging[];    /* route.s: the floor, 64 KB, free at boot */

unsigned char dl_mig_result;
unsigned dl_mig_files;
unsigned dl_mig_skipped;                 /* ekFS files that weren't the loader's, left there */
unsigned dl_mig_bytes;
char dl_mig_fail[DL_PATH_MAX];           /* the file or folder a failed move stopped at */

static char *cat(char *at, char *end, const char *s)
{
    while (*s && at < end - 1)
        *at++ = *s++;
    *at = 0;
    return at;
}

/* dir "/" name into out (DL_PATH_MAX). -> 0, or -1 when it doesn't fit */
static int join(char *out, const char *dir, const char *name)
{
    u32 a = dl_strlen(dir), b = dl_strlen(name);
    if (a + 1 + b + 1 > DL_PATH_MAX || a + 1 + b > DS_PATH)
        return -1;
    dl_memcpy(out, dir, a);
    out[a] = '/';
    dl_memcpy(out + a + 1, name, b + 1);
    return 0;
}

static void failed_at(const char *path)
{
    cat(dl_mig_fail, dl_mig_fail + sizeof dl_mig_fail, path);
}

/* one ekFS file into the store at the same path, then read back: same size, same CRC-32. -> 0,
 * 1 not the loader's (left on ekFS), -1 failed */
static int copy_file(const char *path)
{
    ek_file e;
    dl_file f;
    u8 *buf = drive_staging;
    u32 crc = ~0u, back = ~0u, done = 0;
    int size, k, r = -1;
    if (ek_open(&e, path)) {
        ek_close(&e);
        return 1;
    }
    size = ek_size(&e);
    if (size < 0 || dl_fs_open(&f, path, 1)) {
        dl_fs_close(&f);
        ek_close(&e);
        return -1;
    }
    while (done < (u32)size) {
        u32 want = (u32)size - done < DL_STAGING_SIZE ? (u32)size - done : DL_STAGING_SIZE;
        k = ek_read(&e, buf, want);
        if (k <= 0 || dl_fs_write(&f, buf, (u32)k))
            break;
        crc = dl_crc32_add(crc, buf, (u32)k);
        done += (u32)k;
    }
    ek_close(&e);
    if (done != (u32)size)
        f.bad = 1;                       /* the close drops it */
    dl_fs_close(&f);
    if (done != (u32)size)
        return -1;
    if (dl_fs_open(&f, path, 0) || dl_fs_size(&f) != size) {
        dl_fs_close(&f);
        return -1;
    }
    for (done = 0; done < (u32)size; done += (u32)k) {
        u32 want = (u32)size - done < DL_STAGING_SIZE ? (u32)size - done : DL_STAGING_SIZE;
        k = dl_fs_read(&f, buf, want);
        if (k != (int)want)
            break;
        back = dl_crc32_add(back, buf, want);
    }
    dl_fs_close(&f);
    if (done == (u32)size && back == crc) {
        dl_mig_files++;
        dl_mig_bytes += (u32)size;
        r = 0;
    }
    return r;
}

/* ekFS folder path, and everything below it, into the store. -> 0, or -1 */
static int copy_tree(const char *path, int depth)
{
    struct ek_ent *ents;
    char sub[DL_PATH_MAX];
    int n, i, r = 0;
    if (depth > MIG_DEPTH || (n = ek_list(path, 0, 0)) < 0) {
        failed_at(path);
        return -1;
    }
    if (!n)
        return 0;
    if (!(ents = dl_alloc((u32)n * sizeof *ents)) || ek_list(path, ents, n) != n) {
        dl_free(ents);
        failed_at(path);
        return -1;
    }
    for (i = 0; i < n && !r; i++) {
        if (join(sub, path, ents[i].name)) {
            failed_at(path);
            r = -1;
        } else if (ents[i].dir) {
            dl_fs_mkdir(sub);            /* there already (an earlier boot's copy) is fine */
            r = copy_tree(sub, depth + 1);
        } else if ((r = copy_file(sub)) > 0) {
            dl_mig_skipped++;
            r = 0;
        } else if (r)
            failed_at(sub);
    }
    dl_free(ents);
    return r;
}

/* ekFS folder path's files and folders, then path itself. -> 0 when it is gone, or -1 */
static int delete_tree(const char *path, int depth)
{
    struct ek_ent *ents;
    char sub[DL_PATH_MAX];
    int n, i, r = 0;
    if (depth > MIG_DEPTH || (n = ek_list(path, 0, 0)) < 0)
        return -1;
    if (n) {
        if (!(ents = dl_alloc((u32)n * sizeof *ents)) || ek_list(path, ents, n) != n) {
            dl_free(ents);
            return -1;
        }
        for (i = 0; i < n; i++) {
            ek_file e;
            int ours;
            if (join(sub, path, ents[i].name)) {
                r = -1;
                continue;
            }
            if (ents[i].dir) {
                if (delete_tree(sub, depth + 1))
                    r = -1;
                continue;
            }
            ours = ek_open(&e, sub) == 0;    /* only the loader's files: another stays */
            ek_close(&e);
            if (!ours || ek_delete(sub))
                r = -1;
        }
        dl_free(ents);
    }
    if (r == 0 && ek_rmdir(path))
        r = -1;
    return r;
}

int dl_migrate(void)
{
    char mark[DL_PATH_MAX];
    dl_mig_result = DL_MIG_NONE;
    dl_mig_files = dl_mig_skipped = dl_mig_bytes = 0;
    dl_mig_fail[0] = 0;
    if (ek_list(DL_DIR, 0, 0) < 0)
        return DL_MIG_NONE;              /* no ekFS DL_DIR: moved already, or never there */
    if (ds_mount()) {                    /* the store didn't read: touch nothing */
        failed_at("store");
        return dl_mig_result = DL_MIG_FAILED;
    }
    join(mark, DL_DIR, MIG_MARK);
    if (dl_fs_file_size(mark) < 0) {
        dl_file f;
        int r;
        ds_batch_begin();
        r = copy_tree(DL_DIR, 0);
        if (!r) {                        /* the marker, in the same directory write */
            r = dl_fs_open(&f, mark, 1);
            if (!r)
                r = dl_fs_write(&f, "ekFS " DL_DIR " moved\n", sizeof "ekFS " DL_DIR " moved\n" - 1);
            if (r)
                f.bad = 1;
            dl_fs_close(&f);
            if (!r && dl_fs_file_size(mark) < 0)
                r = -1;
            if (r)
                failed_at(mark);
        }
        if (ds_batch_end(!r) || r) {
            if (!dl_mig_fail[0])
                failed_at("store");
            dl_mig_files = dl_mig_bytes = 0;
            return dl_mig_result = DL_MIG_FAILED;
        }
    }
    if (delete_tree(DL_DIR, 0))
        return dl_mig_result = DL_MIG_LEFT;
    dl_fs_delete(mark);
    return dl_mig_result = DL_MIG_DONE;
}
