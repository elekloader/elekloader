/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drive Loader, boot side (Analog Rytm MKII, OS 1.74): dl_boot, which core calls in
 * ev_boot_drive from its site 0x401009e0 (core-ar2 0.14), the skip key, the crash guard, /mods/active, and the
 * tick that clears the crash guard. The linker is dlink.c.
 *
 * At the site, main() (FUN_401006ee) has mounted ekFS (which the move off it, migrate.c, reads) and runs as an RTOS task with
 * interrupts on; the audio start (FUN_4011f9e0) and the UI task (0x40100a8c) come after it,
 * so no table the linker rewrites can be read while it does. */
#include "dl.h"
#include "fs.h"
#include "dstore.h"
#include "skip.h"
#include "lib.h"
#include "proj.h"

#ifndef DL_HOST_BOOT                    /* tests/drive_boot_skip_host.c: its own drive and key */
#define EMMC_ERROR (*(volatile u32 *)0x419ae2c0)     /* 0 = the eMMC came up */
#define EKFS_MOUNT (*(volatile u32 *)0x419ae2bc)     /* 0 = ekFS is mounted */
#else
extern u32 host_emmc_error, host_ekfs_mount;
int host_skip_key(void);
#define EMMC_ERROR host_emmc_error
#define EKFS_MOUNT host_ekfs_mount
#endif

/* The panel link (design-step-3.md, section 5) */
typedef void (*v_fn)(void);
typedef void (*send_fn)(u32 len, const u8 *buf);
typedef void (*sleep_fn)(u32 us);
typedef u32 (*held_fn)(u32 code);
#define PANEL_LOCK ((v_fn)0x40001bf6)                /* the panel TX mutex */
#define PANEL_UNLOCK ((v_fn)0x40001c06)
#define PANEL_SEND ((send_fn)0x400019e4)
#define SLEEP_US ((sleep_fn)0x40098c84)
#define KEY_HELD ((held_fn)0x40081c28)               /* reads the bitmap 0x418d1340 */
#define KEY_NO 0x45

#define CRASH_TICKS 200                              /* ev_tick is about 20 Hz: 10 s */
#define CRASH_TICKS_SITES 1200                       /* 60 s, after a boot that applied sites */
#define DTCN0 (*(volatile u32 *)0xfc07000c)          /* bus clock count (dl.h, "boot time") */

extern char core_desc[];
void dl_flush(u32 lo, u32 hi);

/* stock's heap (core-ar2 rows.c): main() has set it up and run the static constructors,
 * which use it, before the site (0x40100718 onwards). */
#define OP_NEW ((void *(*)(u32))0x40082a40)
#define OP_DELETE ((void (*)(void *))0x40082a4c)

#ifndef DL_HOST_HEAP                    /* tests/drive_payload_host.c: its own heap */
void *dl_alloc(u32 n)
{
    void *p = OP_NEW(n);
    if (p)
        dl_memset(p, 0, n);
    return p;
}

void dl_free(void *p)
{
    if (p)
        OP_DELETE(p);
}
#endif

/* dl.h: 1 ms for the tasks below the caller's, each 32 KB of a long check. Not during the
 * boot's link: main() runs it before the UI task and the audio start, the T178 boot linked
 * 6.3 MB without them, and the sleeps (about 2 ms each, 8 for each 32 KB of a file over both passes) made up
 * about 4 s of an 8.7 MB link (T178 against T192). */
static u8 booting;

void dl_breathe(void)
{
#ifndef DL_HOST                          /* the host tests (tests/drive_payload_host.c) sleep nowhere */
    if (!booting)
        SLEEP_US(1000);
#endif
}

struct dl_choice *dl_boot_choice;        /* the boot's set: dl_status[i] is line i's */
static u32 armed_ticks;
static u8 armed;

static void path_of(char *out, const char *name)
{
    const char *d = DL_DIR;
    u32 k = 0;
    while (*d)
        out[k++] = *d++;
    out[k++] = '/';
    while (*name && k < DL_PATH_MAX - 1)
        out[k++] = *name++;
    out[k] = 0;
}

/* path (DL_PATH_MAX + 4 bytes) with DL_NEW after it */
static void add_new(char *path)
{
    u32 k = dl_strlen(path), i;
    for (i = 0; i < sizeof DL_NEW; i++)
        path[k + i] = DL_NEW[i];
}

/* The updates an upload over a file in use left (route.c, <name>.new), before the boot stages
 * anything: each /mods/active line's <name>.new goes over <name> (the old file to <name>.old
 * first, as ekFS's rename takes no target that is there, and back when the .new won't rename). A
 * line with an update takes the new file's CRC, since it still names the old file's (stock's and
 * Transfer's uploads never write active; the emulator, 2026-11-22: the boot dropped the update,
 * code 2), and /mods/active is written with the new CRCs before any rename: a power cut then
 * leaves the .new for the next boot with active already naming its CRC, never the new file under
 * an active naming the old CRC. A cut between the two renames leaves no <name>: the next boot
 * keeps the <name>.old and renames the .new in; one after them leaves a <name>.old that the file's
 * next update removes. A swap that fails keeps the old file and the .new
 * for the next boot, its line takes back the old CRC and active is written again; an active that
 * can't be written renames nothing. dl_updates[1] counts each. */
u32 dl_updates[2];
extern unsigned char *volatile dl_stage_at;   /* route.c: the live stage */
extern volatile unsigned dl_stage_len;

/* the staged CRC of a file below DL_DIR (its payload's hex skipped), as /mods/active names it:
 * read through the live stage, which nothing else uses before the link. -> 0, or -1 */
static int staged_crc(const char *name, u32 *crc)
{
    struct dl_reader rd;
    int r;
    if (dl_read_open(&rd, name) < 0)
        return -1;
    while (!(r = dl_read_more(&rd, dl_stage_at, dl_stage_len)))
        ;
    if (r != 1 && r != -2)               /* -2: staged past the stage, the CRC is the whole file's */
        return -1;
    *crc = ~rd.st.crc;
    return 0;
}

/* /mods/active written from the set (its lines that name no CRC or are comments load nothing, so
 * they go), as the MODS page's save writes it: to active.tmp, then over active. -> 0, or -1 */
int dl_write_active(const struct dl_choice *ch, int n)
{
    static const char head[] = "# updates applied at boot\n";
    char path[DL_PATH_MAX], tmp[DL_PATH_MAX], *text, *at;
    dl_file f;
    int i, r, b;
    u32 k;
    text = dl_alloc(sizeof head + (u32)n * (DL_LINE_NAME_MAX + 10));
    if (!text)
        return -1;
    dl_memcpy(text, head, sizeof head - 1);
    at = text + sizeof head - 1;
    for (i = 0; i < n; i++) {
        k = dl_strlen(ch[i].name);
        dl_memcpy(at, ch[i].name, k);
        at += k;
        *at++ = ' ';
        for (b = 28; b >= 0; b -= 4)
            *at++ = "0123456789abcdef"[(ch[i].crc >> b) & 15];
        *at++ = '\n';
    }
    k = (u32)(at - text);
    path_of(tmp, "active.tmp");
    path_of(path, "active");
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, tmp, 1);
    if (!r)
        r = dl_fs_write(&f, text, k);
    dl_fs_close(&f);
    dl_free(text);
    if (!r && dl_fs_file_size(tmp) != (int)k)
        r = -1;
    if (!r) {
        dl_fs_delete(path);
        r = dl_fs_rename(tmp, path);
    } else
        dl_fs_delete(tmp);
    return r ? -1 : 0;
}

/* <name>.new over <name> (the old file to <name>.old meanwhile). -> 0, or -1 with the old file
 * at <name> and the .new kept */
static int swap_in(const char *name)
{
    char path[DL_PATH_MAX + 4], nw[DL_PATH_MAX + 4], old[DL_PATH_MAX + 4];
    u32 k;
    path_of(path, name);
    dl_memcpy(nw, path, sizeof path);
    add_new(nw);
    dl_memcpy(old, path, sizeof path);
    k = dl_strlen(old);
    old[k] = '.', old[k + 1] = 'o', old[k + 2] = 'l', old[k + 3] = 'd', old[k + 4] = 0;
    if (dl_fs_file_size(path) >= 0) {    /* else a cut between the renames: the old file is .old */
        dl_fs_delete(old);
        if (dl_fs_rename(path, old))
            return -1;
    }
    if (dl_fs_rename(nw, path)) {
        dl_fs_rename(old, path);
        return -1;
    }
    dl_fs_delete(old);
    return 0;
}

void dl_apply_updates(struct dl_choice *ch, int n)
{
    char nw[DL_PATH_MAX + 4];
    u32 *old, k;
    int i, changed = 0, back = 0;
    dl_updates[0] = dl_updates[1] = 0;
    old = n > 0 ? dl_alloc((u32)n * 8) : 0;  /* each line's CRC before, and 1 for a line with an update */
    if (!old)
        return;
    for (i = 0; i < n; i++) {             /* the new files' CRCs: dl_read_open reads <name>.new */
        path_of(nw, ch[i].name);
        add_new(nw);
        old[2 * i] = ch[i].crc;
        if (dl_fs_file_size(nw) < 0)
            continue;
        old[2 * i + 1] = 1;
        if (staged_crc(ch[i].name, &k) == 0 && k != ch[i].crc) {
            ch[i].crc = k;
            changed = 1;
        }
    }
    if (changed && dl_write_active(ch, n)) { /* the old files stay with the active that names them */
        for (i = 0; i < n; i++)
            ch[i].crc = old[2 * i];
        dl_updates[1]++;
        dl_free(old);
        return;
    }
    for (i = 0; i < n; i++) {
        if (!old[2 * i + 1])
            continue;
        if (swap_in(ch[i].name) == 0) {
            dl_updates[0]++;
            continue;
        }
        dl_updates[1]++;
        back |= ch[i].crc != old[2 * i];
        ch[i].crc = old[2 * i];           /* the old file stays: its CRC */
    }
    if (back && dl_write_active(ch, n))
        dl_updates[1]++;
    dl_free(old);
}

/* dl_stage_file's reads (skip.h): from the file at `at` (dl_fs_seek), 32 KB at most, 1 ms for the
 * tasks below after each outside the boot */
static s32 read_at(void *ctx, u32 at, u8 *dst, u32 n)
{
    dl_file *f = ctx;
    s32 r;
    dl_fs_seek(f, at);
    r = dl_fs_read(f, dst, n);
    if (r > 0)
        dl_breathe();
    return r;
}

/* dl.h: a file read whole for the linker, its payload's hex skipped (skip.h). At boot each payload
 * skipped is noted for the Drive payload table. */
s32 dl_read_file(const char *name, u8 *buf, u32 max)
{
    char path[DL_PATH_MAX];
    dl_file f;
    struct dl_pay pay;
    s32 r;
    path_of(path, name);
    dl_memset(&f, 0, sizeof f);
    if (dl_fs_open(&f, path, 0) < 0) {
        dl_fs_close(&f);
        return -1;
    }
    r = dl_stage_file(read_at, &f, buf, max, &pay);
    dl_fs_close(&f);
    if (r >= 0 && pay.len && booting)
        dl_payload_note(path, &pay);
    return r;
}

/* The MODS page's read of a file: its pending update (<name>.new, an upload over a file in use;
 * skip.h dl_payload_held) when there is one, since that is the file the next boot links, so the
 * page checks it and a save names its CRC */
int dl_read_open(struct dl_reader *rd, const char *name)
{
    char path[DL_PATH_MAX + 4];
    path_of(path, name);
    dl_memset(rd, 0, sizeof *rd);
    add_new(path);
    if (dl_fs_file_size(path) < 0)
        path[dl_strlen(path) - (sizeof DL_NEW - 1)] = 0;
    if (dl_fs_open(&rd->f, path, 0) < 0) {
        dl_fs_close(&rd->f);
        return -1;
    }
    rd->open = 1;
    rd->size = (u32)dl_fs_size(&rd->f);  /* before any read (fs.h) */
    dl_stage_rd_init(&rd->st);
    return 0;
}

void dl_read_close(struct dl_reader *rd)
{
    if (rd->open)
        dl_fs_close(&rd->f);
    rd->open = 0;
}

/* dl_read_more's reads: read_at without the breath (the page reads one stretch a tick) */
static s32 read_page(void *ctx, u32 at, u8 *dst, u32 n)
{
    dl_file *f = ctx;
    dl_fs_seek(f, at);
    return dl_fs_read(f, dst, n);
}

/* The page's reads stage as dl_read_file does (skip.h dl_stage_more): the linker's check then
 * sees the payload's hex as the boot does, and the CRC is the staged file's, as /mods/active and
 * the boot take it (the A4's page gave payload mods "!" with a whole-file read, 2026-11-15). */
int dl_read_more(struct dl_reader *rd, u8 *buf, u32 max)
{
    s32 r;
    if (!rd->open)
        return -3;
    r = dl_stage_more(&rd->st, read_page, &rd->f, buf, max);
    if (!r)
        return 0;
    dl_read_close(rd);
    return r;
}

static int exists(const char *name)
{
    char path[DL_PATH_MAX];
    dl_file f;
    int r;
    path_of(path, name);
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, path, 0);
    dl_fs_close(&f);
    return r == 0;
}

static void remove_file(const char *name)
{
    char path[DL_PATH_MAX];
    path_of(path, name);
    dl_fs_delete(path);
}

/* TELOS protocol 3 (telos.c STORE PUT): a .store or .units sent from a computer waits as
 * <name>.new, checked by ds_decode when it came; here, before anything reads either file, it
 * takes the place of the one there (the running core held that one's live fields in RAM until
 * now, so the swap waits for a boot). */
static void take_pending(const char *name)
{
    char path[DL_PATH_MAX], fresh[DL_PATH_MAX];
    u32 k;
    path_of(path, name);
    dl_memcpy(fresh, path, sizeof path);
    k = dl_strlen(fresh);
    dl_memcpy(fresh + k, ".new", 5);
    if (dl_fs_file_size(fresh) < 0)
        return;
    dl_fs_delete(path);
    dl_fs_rename(fresh, path);
}

static void write_armed(void)
{
    char path[DL_PATH_MAX];
    dl_file f;
    static const char text[] = "armed\n";
    path_of(path, ".armed");
    dl_memset(&f, 0, sizeof f);
    if (dl_fs_open(&f, path, 1) == 0)
        dl_fs_write(&f, text, sizeof text - 1);
    dl_fs_close(&f);
}

static void panel(u8 a, u8 b)
{
    static u8 msg[2];                    /* the panel's DMA ring copies from here */
    msg[0] = a;
    msg[1] = b;
    PANEL_LOCK();
    PANEL_SEND(2, msg);
    PANEL_UNLOCK();
}

/* [NO] held, read with the bootstrap's own "report every button group" query (61 01): a
 * key held since power-on was reported to the bootstrap, not to MAIN, so the bitmap needs
 * the query to see it. Then MAIN's own mode (60 00) again. */
#ifdef DL_HOST_BOOT
#define skip_key host_skip_key
#else
static int skip_key(void)
{
    int i, held;
    panel(0x61, 0x01);
    for (i = 0; i < 20; i++)
        SLEEP_US(1000);
    held = KEY_HELD(KEY_NO) != 0;
    panel(0x60, 0x00);
    return held;
}
#endif

/* The boot's time in µs: the whole of dl_boot, then its checks (drive, skip key, crash
 * guard), the link (/mods/active, .armed, the linker, the cache flush) and the inits (each
 * drive_init). A part the boot didn't reach takes 0. */
u32 dl_boot_us[4];
static u32 t_checks, t_link;

static void boot(void);

void dl_boot(void)
{
    u32 t0 = DTCN0, t1, lo, hi;
    t_checks = t_link = 0;
    dl_stage_top = 1;                    /* each file read into the +Drive area itself (dl.h) */
    booting = 1;
    boot();
    booting = 0;
    if (dl_area((u32)core_desc, &lo, &hi) == 0)   /* the free tail, above the layout's end: the */
        dl_stage_tail(dl_used_hi > lo && dl_used_hi <= hi ? dl_used_hi : lo, hi);   /* route and the
                                          * MODS page stage there from now on (fs.h) */
    t1 = DTCN0;
    if (!t_checks)
        t_checks = t1;
    if (!t_link)
        t_link = t1;
    dl_boot_us[DL_T_ALL] = dl_bus_us(t0, t1);
    dl_boot_us[DL_T_CHECKS] = dl_bus_us(t0, t_checks);
    dl_boot_us[DL_T_LINK] = dl_bus_us(t_checks, t_link);
    dl_boot_us[DL_T_INIT] = dl_bus_us(t_link, t1);
}

/* /mods/active, read whole into the heap (the caller frees it). -> its length, <= 0 none. Every
 * write of it (here, the MODS page's save, the route) checks active.tmp's size before it deletes
 * active and renames the .tmp over it, so an active.tmp with no active is a whole one a power cut
 * left between the two: it goes in. One beside an active is a cut write's: it goes. */
s32 dl_read_active(char **text)
{
    char path[DL_PATH_MAX], tmp[DL_PATH_MAX];
    s32 size, len;
    *text = 0;
    path_of(path, "active");
    path_of(tmp, "active.tmp");
    if (dl_fs_file_size(tmp) >= 0) {
        if (dl_fs_file_size(path) >= 0)
            dl_fs_delete(tmp);
        else
            dl_fs_rename(tmp, path);
    }
    size = dl_fs_file_size(path);
    if (size <= 0)
        return 0;
    *text = dl_alloc((u32)size + 1);
    if (!*text)
        return 0;
    len = dl_read_file("active", (u8 *)*text, (u32)size);
    return len;
}

/* ---- /mods/.store (dstore.h): read before the link, written after it when it changed ---- */
static u8 *store_prev;
u8 dl_store_io;                          /* .status: 0 none, 1 kept, 2 written, 3 a write failed */
u32 dl_store_info[3];                    /* .status: the live layout ID, fields, parked fields */

/* one file below DL_DIR whole into the heap (at most DS_MAX_FILE bytes) -> its length, 0 none */
static u32 read_small(const char *name, u8 **out)
{
    char path[DL_PATH_MAX];
    s32 size, len;
    *out = 0;
    path_of(path, name);
    size = dl_fs_file_size(path);
    if (size <= 0 || size > DS_MAX_FILE)
        return 0;
    *out = dl_alloc((u32)size);
    if (!*out)
        return 0;
    len = dl_read_file(name, *out, (u32)size);
    if (len != size) {
        dl_free(*out);
        *out = 0;
        return 0;
    }
    return (u32)len;
}

/* .store and .units (proj.h DL_UNITS, the unit-wide CCs and knob runs) as the allocator reads them:
 * one state, merged (dstore.h ds_units_merge). A .store from before the split carries its own. */
static u8 *lay_prev, *units_prev;
static u32 lay_prev_n, units_prev_n;
u8 *pj_live_lay_boot;                    /* proj.h: the live layout's .store bytes as written */
u32 pj_live_lay_boot_n;

static void read_store(void)
{
    u32 n = 0;
    dl_free(store_prev);
    dl_free(lay_prev);
    dl_free(units_prev);
    store_prev = 0;
    dl_store_prev = 0;
    dl_store_prev_n = 0;
    lay_prev_n = read_small(DL_STORE, &lay_prev);
    units_prev_n = read_small(DL_UNITS, &units_prev);
    if (!lay_prev && !units_prev)
        return;
    store_prev = ds_units_merge(lay_prev, lay_prev_n, units_prev, units_prev_n, &n);
    if (!store_prev)                     /* neither reads: as a bad .store, a fresh placement */
        return;
    dl_store_prev = store_prev;
    dl_store_prev_n = n;
}

/* name from p (n bytes) when its bytes differ from was (wn): to name.tmp, then over name. -> 0
 * kept, 1 written, -1 a write failed */
static int write_if(const char *name, const u8 *p, u32 n, const u8 *was, u32 wn)
{
    char path[DL_PATH_MAX], tmp[DL_PATH_MAX];
    dl_file f;
    u32 i, k;
    int r;
    if (was && wn == n) {
        for (i = 0; i < n && was[i] == p[i]; i++)
            ;
        if (i == n)
            return 0;
    }
    path_of(path, name);
    dl_memcpy(tmp, path, sizeof path);
    k = dl_strlen(tmp);
    dl_memcpy(tmp + k, ".tmp", 5);
    dl_lock();
    dl_memset(&f, 0, sizeof f);
    r = dl_fs_open(&f, tmp, 1);
    if (r == 0)
        r = dl_fs_write(&f, p, n);
    dl_fs_close(&f);
    if (r == 0) {
        dl_fs_delete(path);
        r = dl_fs_rename(tmp, path);
    } else {
        dl_fs_delete(tmp);
    }
    dl_unlock();
    return r == 0 ? 1 : -1;
}

/* the placement, split into the layout (.store) and the unit-wide CCs and knob runs (.units), each
 * written when its bytes changed (PROJECTS.md, "The files") */
static void write_store(void)
{
    const struct ds_out *o = &dl_store_out;
    u8 *lay, *units;
    u32 nlay, nunits;
    int a, b;
    dl_store_io = 0;
    if (!o->bytes)
        return;
    dl_store_io = 1;
    dl_store_info[0] = o->id;
    dl_store_info[1] = o->nfields;
    dl_store_info[2] = o->nparked;
    if (ds_units_split(o->bytes, o->nbytes, &lay, &nlay, &units, &nunits)) {
        dl_store_io = 3;
        return;
    }
    a = write_if(DL_STORE, lay, nlay, lay_prev, lay_prev_n);
    b = write_if(DL_UNITS, units, nunits, units_prev, units_prev_n);
    dl_free(units);
    dl_free(pj_live_lay_boot);
    pj_live_lay_boot = lay;
    pj_live_lay_boot_n = nlay;
    dl_store_io = a < 0 || b < 0 ? 3 : a || b ? 2 : 1;
}

/* A boot that skips the link while the +Drive placed fields before (a .store or .units there):
 * the flashed layout can't read the loaded project's +Drive fields (their extension and cold
 * stamp included), so core keeps that project's mod data as saved (core_store_guard_auto, before
 * the boot's load finishes): a save on this boot drops none of it (decided 2026-12-10). Nothing
 * is parsed, so a bad .store can't fault here. */
void core_store_guard_auto(int on);   /* core-ar2 0.24 (analog-rytm-mk2/store.h) */

static void keep_data(void)
{
    if (exists(DL_STORE) || exists(DL_UNITS))
        core_store_guard_auto(1);
}

static void boot(void)
{
    s32 len;
    int n, loaded;
    u32 i;
    char *active;

    dl_status_n = 0;
    dl_payload_reset();
    dl_skip_reason = DL_SKIP_NONE;
    if (EMMC_ERROR != 0 || EKFS_MOUNT != 0) {
        dl_skip_reason = DL_SKIP_DRIVE;
        return;
    }
    dl_migrate();                        /* 0.21: the first boot moves ekFS DL_DIR into the store (fs.h),
                                          * before the [NO] key's skip, which reads .store and .armed there */
    take_pending(DL_STORE);              /* TELOS protocol 3: a .store or .units sent to replace them */
    take_pending(DL_UNITS);
    if (skip_key()) {
        dl_skip_reason = DL_SKIP_KEY;
        if (!exists(".armed")) {         /* no mods, but the +Drive fields keep their layout */
            read_store();
            if (dl_store_prev) {
                write_armed();
                dl_link((u32)core_desc, 0, 0, 0, 0);
                remove_file(".armed");
            }
            dl_skip_reason = DL_SKIP_KEY;
        } else {                         /* the guard's flag too: [NO] has already skipped that
                                          * start, so the next boot links as ever (decided 2026-12-10) */
            remove_file(".armed");
            keep_data();
        }
        return;
    }
    if (exists(".armed")) {              /* the last start with mods didn't get 10 s in */
        remove_file(".armed");
        dl_skip_reason = DL_SKIP_ARMED;
        keep_data();
        return;
    }
    if (dl_list_dir("", 0, 0) > 0) {     /* the library's housekeeping (lib.h), guarded as the link
                                          * is: a fault in it skips the next boot's, once */
        write_armed();
        dl_lib_boot();
        remove_file(".armed");
    }
    t_checks = DTCN0;
    len = dl_read_active(&active);
    n = len > 0 ? dl_parse_active(active, (u32)len, 0) : 0;   /* how many lines, first */
    if (n > 0) {
        dl_boot_choice = dl_alloc((u32)n * sizeof *dl_boot_choice);
        if (dl_boot_choice)
            dl_parse_active(active, (u32)len, dl_boot_choice);
    }
    dl_free(active);
    if (n < 0) {
        dl_skip_reason = DL_SKIP_COUNT;
        keep_data();
        return;
    }
    read_store();
    if (!n && !dl_store_prev)
        return;                          /* no set chosen, no +Drive fields placed before */
    if (n && !dl_boot_choice) {
        dl_skip_reason = DL_SKIP_MEMORY;
        keep_data();
        return;
    }
    dl_apply_updates(dl_boot_choice, n); /* before any file is staged */
    write_armed();                       /* before the link, so a link that faults or hangs is
                                          * caught too: the next boot skips the set */
    loaded = dl_link((u32)core_desc, dl_boot_choice, n, 0, 0);   /* the stage at the top of the area */
    if (dl_status)                       /* the payloads skipped: the loaded mods' kept (skip.h), */
        dl_payload_keep(dl_status, dl_boot_choice, (int)dl_status_n);   /* before their drive_init */
    dl_flush(dl_ext_lo ? dl_ext_lo : dl_used_lo, dl_used_hi);   /* the grown extension RAM, and the area
                                          * the layout placed (code, .bss, +Drive
                                          * tables), after the link; each site's lines already
                                          * pushed by dl_apply_site */
    write_store();                       /* a set that left none loaded parks its fields too */
    pj_boot();                           /* per-project mods (proj.h), from the placement just written */
    t_link = DTCN0;
    if (loaded <= 0) {
        remove_file(".armed");           /* nothing runs, so nothing to guard */
        return;
    }
    armed = 1;
    armed_ticks = 0;
    for (i = 0; i < dl_inits_n; i++)
        if (dl_inits[i])
            ((v_fn)dl_inits[i])();
}

/* The MODS page's APPLY & RESTART, under dl_lock: the guard comes off before the reboot, as
 * dl_tick would take it off had the page not shown (page.c, restart_tick) */
void dl_guard_off(void)
{
    armed = 0;
    remove_file(".armed");
}

/* ev_tick: the MODS page's frames (page.c), and the crash guard comes off 10 s into
 * ticking; after a boot that applied a site (dl_applied_n), 60 s in and once the MODS page
 * doesn't show, whichever is later, so a site that breaks a page or the audio is caught. */
void dl_page_tick(void *ctrl);
int dl_page_shown(void);

void dl_telos_tick(void);                /* telos.c: TELOS's SysEx requests, in this task */

void dl_tick(void *ctrl)
{
    dl_telos_tick();
    dl_page_tick(ctrl);
    pj_tick(ctrl);
    if (!armed || ++armed_ticks < (dl_applied_n ? CRASH_TICKS_SITES : CRASH_TICKS))
        return;
    if (dl_applied_n && dl_page_shown())
        return;
    armed = 0;
    dl_lock();
    remove_file(".armed");
    dl_unlock();
}
