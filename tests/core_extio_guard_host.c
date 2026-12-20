/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's and core-a4mk2's extension (extio.c) across the guard (store.c's
 * core_store_guard) on a computer: a guarded load leaves no extension, and
 * the guard's lift (core_ext_unguard) starts it as the load would have
 * unguarded, so extension fields take writes again. tests/test_core_extio_guard.py
 * builds it once per core with -DCORE_HOST and the core's cflags, with
 * ext.c and cold.c, non-PIE: the firmware's RAM and the routines extio.c
 * calls at fixed addresses (the eMMC driver, the mutex, the tasks) are
 * mapped at those addresses, each routine a jump to a fake here.
 * "ok NAME" or "FAIL NAME: why" for each scenario. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>

#include "extio.c"

/* ---- the fakes extio.c links to ---- */
unsigned char __ext_ram[1 << 20] __attribute__((aligned(16)));
const unsigned core_ext_fields[1];
char core_xh_sound[1], core_xh_kit[1], core_xh_pattern[1], core_x_id[1], core_x_count[1];
#ifndef CORE_A4
volatile unsigned core_follow_flags;
const ev_ext_t ev_ext[1];                   /* (core-ar2 0.37) no ev_ext handler */
#endif
unsigned core_store_stage_dropped;
static int guarded;
static unsigned st_id, st_count;            /* the stored project's stamp */

unsigned core_store_get(unsigned field, void *item, int index)
{
    (void)item, (void)index;
    return field == (unsigned)(unsigned long)core_x_id ? st_id : field == (unsigned)(unsigned long)core_x_count ? st_count : 0;
}

void core_store_set(unsigned field, void *item, int index, unsigned value)
{
    (void)item, (void)index;
    if (field == (unsigned)(unsigned long)core_x_id)
        st_id = value;
    else if (field == (unsigned)(unsigned long)core_x_count)
        st_count = value;
}

int core_store_guarded(void) { return guarded; }
int core_store_field_in(unsigned field, void *item, unsigned a, unsigned n) { (void)field, (void)item, (void)a, (void)n; return 0; }
void core_store_stage_replay(int keep) { (void)keep; }
int core_store_stage_get(unsigned field, void *item, int index, unsigned *raw) { (void)field, (void)item, (void)index, (void)raw; return 0; }
void core_store_stored_handles(unsigned fs, unsigned fk, unsigned fp, void (*f)(int, unsigned)) { (void)fs, (void)fk, (void)fp, (void)f; }
#ifndef CORE_A4
unsigned core_store_image_word(const unsigned char *img, unsigned field) { (void)img, (void)field; return 0; }
void core_sample_unsync(void) {}
int core_track_copy_body(void *track) { (void)track; return 0; }
int core_track_paste_body(void *track, int undo) { (void)track, (void)undo; return 0; }
/* (core-ar2 0.38) the step fields' data gate (stepxio.c): not part of this test */
void core_stepx_stale(void) {}
void core_stepx_mark(const unsigned char *rec) { (void)rec; }
void core_stepx_check(const unsigned char *rec) { (void)rec; }
void core_stepx_handle(unsigned h) { (void)h; }
void core_stepx_tick(void) {}
#endif

/* ---- the firmware's routines ---- */
#define SECTORS 4096
static unsigned sec_no[SECTORS], sec_n;
static unsigned char sec_data[SECTORS][EXT_SECTOR];
static int depth, bad_lock;

static unsigned char *sector(unsigned s, int make)
{
    unsigned i;
    for (i = 0; i < sec_n; i++)
        if (sec_no[i] == s)
            return sec_data[i];
    if (!make || sec_n == SECTORS)
        return 0;
    sec_no[sec_n] = s;
    memset(sec_data[sec_n], 0, EXT_SECTOR);
    return sec_data[sec_n++];
}

static int f_read(unsigned s, unsigned n, void *b)
{
    unsigned char *p = b, *d;
    for (; n >= EXT_SECTOR; n -= EXT_SECTOR, s++, p += EXT_SECTOR)
        if ((d = sector(s, 0)))
            memcpy(p, d, EXT_SECTOR);
        else
            memset(p, 0, EXT_SECTOR);
    return 0;
}

static int f_write(unsigned s, unsigned n, const void *b)
{
    const unsigned char *p = b;
    unsigned char *d;
    for (; n >= EXT_SECTOR; n -= EXT_SECTOR, s++, p += EXT_SECTOR) {
        if (!(d = sector(s, 1)))
            return -1;
        memcpy(d, p, EXT_SECTOR);
    }
    return 0;
}

static int f_lock(void *m) { (void)m; if (depth++) bad_lock = 1; return 0; }
static int f_try_lock(void *m) { (void)m; if (depth) return 0; depth = 1; return 1; }
static void f_unlock(void *m) { (void)m; if (--depth) bad_lock = 1; }
static int f_none(void) { return 0; }

static void jump(unsigned long at, void *to)
{
    unsigned char *p = (unsigned char *)at;
    unsigned long t = (unsigned long)to;
    p[0] = 0x48, p[1] = 0xb8;                  /* movabs rax, to */
    memcpy(p + 2, &t, 8);
    p[10] = 0xff, p[11] = 0xe0;                /* jmp rax */
}

static int map(void)
{
    void *a = mmap((void *)0x40000000ul, 0x0a000000ul, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *b = mmap((void *)0xfc070000ul, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);
    if (a != (void *)0x40000000ul || b != (void *)0xfc070000ul)
        return 0;
    jump((unsigned long)DRV_READ, (void *)f_read);
    jump((unsigned long)DRV_WRITE, (void *)f_write);
    jump((unsigned long)MUTEX_LOCK, (void *)f_lock);
    jump((unsigned long)MUTEX_UNLOCK, (void *)f_unlock);
    jump((unsigned long)TASK_CREATE, (void *)f_none);
    jump((unsigned long)TASK_START, (void *)f_none);
    jump((unsigned long)EVENT_WAIT, (void *)f_none);
    jump((unsigned long)EVENT_SET, (void *)f_none);
#ifdef TRY_LOCK
    jump((unsigned long)TRY_LOCK, (void *)f_try_lock);
#endif
#ifdef DRV_TRIM
    jump((unsigned long)DRV_TRIM, (void *)f_none);
#endif
    (void)f_try_lock;
    BOOT_STATE = -1;
    return 1;
}

/* ---- the scenarios ---- */
/* one project record of 8 bytes, in 4 sectors; the field its first byte */
#define FIELD ((unsigned)SC_XPROJECT << 28 | 8u << 22)
static int fails;

static void check(const char *name, int ok, const char *why)
{
    if (ok)
        printf("ok %s\n", name);
    else {
        printf("FAIL %s: %s\n", name, why);
        fails++;
    }
}

static void load(int guard, int slot)
{
    core_ext_load_begin();
    guarded = guard;
    core_ext_finish(0, slot);
}

/* store.c's core_store_guard(0): the guard off, the stored project's
 * store cleared where this layout can't read it (keep: the stamp stays) */
static void lift(int keep, int slot)
{
    guarded = 0;
    if (!keep)
        st_id = st_count = 0;
    core_ext_unguard(0, slot);
}

int main(void)
{
    unsigned id;
    if (!map()) {
        printf("FAIL map: the firmware's addresses are taken on this computer\n");
        return 1;
    }
    core_ext_boot_init();
    core_ext_layout[0] = 0, core_ext_layout[1] = 0, core_ext_layout[2] = 8, core_ext_layout[3] = 0;
    core_ext_layout[4] = 0x01010101u, core_ext_layout[5] = 0x01010000u | 4;
    core_ext_relayout();

    load(0, 5);
    core_ext_set(FIELD, 0, 0, 0x5a);
    check("unguarded-load-writes", core_ext_get(FIELD, 0, 0) == 0x5a && st_id, "a field set after an unguarded load reads back");

    load(1, 6);
    core_ext_set(FIELD, 0, 0, 0x33);
    check("guarded-load-drops", core_ext_get(FIELD, 0, 0) == 0, "a guarded load keeps no extension");

    guarded = 0;
    st_id = st_count = 0;
    core_ext_set(FIELD, 0, 0, 0x33);
    check("guard-off-alone-drops", core_ext_get(FIELD, 0, 0) == 0, "the guard off without the lift's start: still none");

    core_ext_unguard(0, 6);
    core_ext_set(FIELD, 0, 0, 0x44);
    check("lift-writes", core_ext_get(FIELD, 0, 0) == 0x44 && st_id, "after the lift a field set reads back, under a new stamp");

    id = st_id;
    core_ext_set(FIELD, 0, 0, 0x11);
    guarded = 1;                         /* the guard put on over a live extension (drive loader's NO) */
    lift(1, 6);
    check("lift-keeps-live", core_ext_get(FIELD, 0, 0) == 0x11 && st_id == id, "a live extension keeps its records");

    load(0, 7);
    core_ext_set(FIELD, 0, 0, 0x77);
    core_ext_save(7);
    load(1, 7);
    check("guarded-reload-none", core_ext_get(FIELD, 0, 0) == 0, "the slot's project loaded guarded: no extension");
    lift(1, 7);
    check("lift-loads-slot", core_ext_get(FIELD, 0, 0) == 0x77, "lifted with the slot's stamp: its saved records back");

    load(0, -1);                         /* a recall of the same project: its records kept */
    check("recall-keeps", core_ext_get(FIELD, 0, 0) == 0x77, "a load from elsewhere under the same stamp keeps the records");

    check("lock-balanced", !bad_lock && !depth, "the mutex taken twice or released unheld");
    return fails ? 1 : 0;
}
