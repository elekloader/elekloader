/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-ar2's boot skips (boot.c boot()), built for the computer over a made-up /mods:
 * tests/test_drive_boot_skip.py builds it with the host's cc.
 *
 *   drive_boot_skip_host KEY FILE...
 *
 * KEY is 1 when [NO] is held at the boot; each FILE is a name in /mods that is there (.armed,
 * .store, .units). Runs the boot as far as a skip and prints one line:
 * "REASON r ARMED 0|1 GUARD 0|1": the skip reason, whether /mods/.armed is left, and whether
 * core's guard_auto was turned on. A boot that would go past the skips prints "REASON past". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

#include "../mods/drive-loader-ar2/boot.c"

u32 host_emmc_error, host_ekfs_mount;
u32 dl_status_n;                         /* dlink.c's, as the two below */
u8 dl_skip_reason;
const u8 *dl_store_prev;                 /* dlink.c's */
u32 dl_store_prev_n;
static int key;
int host_skip_key(void) { return key; }

static char present[8][DL_PATH_MAX];
static int npresent, guard_auto;
static jmp_buf past;

static int find(const char *path)
{
    int i;
    for (i = 0; i < npresent; i++)
        if (!strcmp(present[i], path))
            return i;
    return -1;
}
void core_store_guard_auto(int on) { guard_auto = on; }
u32 dl_strlen(const char *s) { return (u32)strlen(s); }
void dl_memcpy(void *d, const void *s, u32 n) { memcpy(d, s, n); }
void dl_memset(void *d, int c, u32 n) { memset(d, c, n); }
void *dl_alloc(u32 n) { return calloc(1, n ? n : 1); }
void dl_free(void *p) { free(p); }
int dl_fs_open(dl_file *f, const char *path, int write)
{
    (void)f;
    if (write)                            /* a write: past the skips this test covers */
        longjmp(past, 1);
    return find(path) >= 0 ? 0 : -1;
}
void dl_fs_close(dl_file *f) { (void)f; }
int dl_fs_delete(const char *path)
{
    int i = find(path);
    if (i < 0)
        return -1;
    strcpy(present[i], present[--npresent]);
    return 0;
}
void dl_payload_reset(void) {}
int dl_migrate(void) { return 0; }    /* migrate.c: nothing on ekFS to move */
int dl_list_dir(const char *rel, struct dl_ent *out, int max) { (void)rel, (void)out, (void)max; longjmp(past, 1); }
int dl_fs_file_size(const char *path)    /* a read of .store or .units: the layout's link, past */
{
    if (find(path) >= 0)
        longjmp(past, 1);
    return -1;
}

int main(int argc, char **argv)
{
    int i;
    char path[DL_PATH_MAX];
    if (argc < 2)
        return 2;
    key = atoi(argv[1]);
    for (i = 2; i < argc && npresent < 8; i++) {
        path_of(path, argv[i]);
        strcpy(present[npresent++], path);
    }
    if (setjmp(past)) {
        printf("REASON past\n");
        return 0;
    }
    boot();
    path_of(path, ".armed");
    printf("REASON %d ARMED %d GUARD %d\n", (int)dl_skip_reason, find(path) >= 0, guard_auto);
    return 0;
}
