/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tests/test_drive_store_ar2.py: drive-loader-ar2's ekFS calls (ekfs.c) on the computer, over a
 * made-up stock with stock's own arguments (OS 1.74, traced 2026-12-30): the size call (0x4007d9ec, by
 * 0x4007d9dc) takes the File object and reads its node's number at +8 itself; the node call
 * (0x4007d9d2) gives that number, not a pointer. A size asked of anything but the open File is stock's
 * answer for a node that isn't there: length -1, less 16, as unsigned past its check: -17. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ekfs.h"

#define NODE 35                          /* an ekFS node number */
static unsigned char disk[4096];
static unsigned disk_len;
static void *open_file;
static int fails;

#define CHECK(c, what) do { int ok_ = (c); printf("%s: %s\n", ok_ ? "ok" : "FAILED", what); fails += !ok_; } while (0)

void ekh_str_new(void *s, const char *text, void *alloc) { (void)alloc; *(const char **)s = text; }
void ekh_str_del(void *s) { (void)s; }
void ekh_file_new(void *f, void *path, int write)
{
    uint32_t *w = f;
    (void)write;
    memset(f, 0, EK_FILE_BYTES);
    if (strcmp(*(const char **)path, "/mods/a.elemod"))
        return;
    w[2] = NODE;                         /* +8 the node's number, +0xc the position */
    ((unsigned char *)f)[0x18] = 1;
    open_file = f;
}
void ekh_file_del(void *f) { if (f == open_file) open_file = 0; }
int ekh_file_read(void *f, void *buf, unsigned n)
{
    uint32_t *w = f;
    if (f != open_file)
        return -1;
    if (n > disk_len - w[3])
        n = disk_len - w[3];
    memcpy(buf, disk + w[3], n);
    w[3] += n;
    return (int)n;
}
int ekh_file_size(void *f)
{
    unsigned len = f == open_file && ((uint32_t *)f)[2] == NODE ? disk_len : ~0u;
    return len > 15 ? (int)(len - 16) : 0;
}
int ekh_delete(const char *path) { (void)path; return 0; }
int ekh_rmdir(const char *path) { (void)path; return 0; }
void ekh_dir_new(void *d, const char *path, int recurse) { (void)d; (void)path; (void)recurse; }
void ekh_dir_del(void *d) { (void)d; }
int ekh_dir_count(void *d) { (void)d; return 0; }
void ekh_sp_release(void *ctrl) { (void)ctrl; }
void dl_call_a0(unsigned fn, void *res, void *a, unsigned b) { (void)fn; (void)res; (void)a; (void)b; }

static void sized(unsigned data)
{
    ek_file f;
    unsigned char b[4096];
    char what[80];
    disk_len = 16 + data;
    memset(disk, 0, 16);
    memset(disk + 16, 0x5a, data);
    CHECK(ek_open(&f, "/mods/a.elemod") == 0, "a file with the header opens");
    snprintf(what, sizeof what, "its size is its data's, %u bytes", data);
    CHECK(ek_size(&f) == (int)data, what);
    CHECK(ek_read(&f, b, sizeof b) == (int)data, "and that many are read");
    ek_close(&f);
}

int main(void)
{
    ek_file f;
    sized(1532);
    sized(1);
    sized(0);
    CHECK(ek_open(&f, "/mods/none") != 0 && ek_size(&f) == -1, "a file that isn't there: no size");
    ek_close(&f);
    printf(fails ? "%d FAILED\n" : "PASSED\n", fails);
    return fails != 0;
}
