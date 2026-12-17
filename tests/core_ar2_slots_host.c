/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's sample scope (mods/core-ar2/slots.c, 0.30) on a computer, against
 * a fake store of four fields and a fake pool table. tests/test_core_ar2_ext.py
 * builds and runs it: "ok NAME" or "FAIL NAME: why" for each scenario. */
#include <stdio.h>
#include <string.h>

#define CORE_HOST
static unsigned fields_n = 4, ids_field;
#define FIELDS_END(i) ((i) >= fields_n)
#define IDS_FIELD ids_field

/* the fields, as core_ext_fields' entries: a flagged array of 15 bits, a flagged
 * blob of 4 bytes a slot, a flagged cold blob of 3 a slot, an unflagged array;
 * the identities (index 4) */
const unsigned core_ext_fields[] = {
    0xc180000fu, 0, 127,
    0xc2800000u, 0, 4 * 127,
    0xc3800000u, 0, 3 * 127,
    0xc1000000u, 0, 127,
    0xc2000000u, 0, 2048,
};
static unsigned arr[2][127];             /* fields 0 and 3 */
static unsigned char blob[3][2048];      /* fields 1, 2 and 4 */
static unsigned char pool_table[128 * 16];
static int pool_gone, short_read, writes;

static int idx(unsigned field) { return field & 0xffff; }

void core_store_set_at(unsigned field, void *item, int index, unsigned elem, unsigned value)
{
    int i = idx(field);
    if (field >> 28 != 13 || (field >> 22 & 63) != (core_ext_fields[3 * i] & 63) || elem >= 127)
        printf("FAIL set_at: descriptor %08x, element %u\n", field, elem);
    else
        arr[i == 0 ? 0 : 1][elem] = value;
    writes++;
}

static unsigned char *blob_of(int i) { return blob[i == 1 ? 0 : i == 2 ? 1 : 2]; }

int core_store_read(unsigned field, void *item, int index, void *buf, unsigned at, unsigned n)
{
    if (short_read)
        return 0;
    memcpy(buf, blob_of(idx(field)) + at, n);
    return (int)n;
}

int core_store_write(unsigned field, void *item, int index, const void *buf, unsigned at, unsigned n)
{
    unsigned i = (unsigned)idx(field);
    if (at + n > core_ext_fields[3 * i + 2])
        printf("FAIL write: field %u past its bytes (%u + %u)\n", i, at, n);
    memcpy(blob_of(i) + at, buf, n);
    writes++;
    return (int)n;
}

const unsigned char *pool(void)
{
    return pool_gone ? 0 : pool_table;
}

#include "../mods/core-ar2/slots.c"

static int bad;

static void check(int ok, const char *name, const char *why)
{
    printf(ok ? "ok %s\n" : "FAIL %s: %s\n", name, why);
    bad += !ok;
}

static void fill(void)
{
    unsigned s, k;
    for (s = 0; s < 127; s++) {
        arr[0][s] = 1000 + s;
        arr[1][s] = 2000 + s;
        for (k = 0; k < 4; k++)
            blob[0][4 * s + k] = (unsigned char)(s + k + 1);
        for (k = 0; k < 3; k++)
            blob[1][3 * s + k] = (unsigned char)(s + k + 7);
    }
    for (s = 1; s < 128; s++)
        for (k = 0; k < 16; k++)
            pool_table[16 * s + k] = (unsigned char)(s * 3 + k);
}

/* slot's data as fill() left it (1) or cleared (0); -1 a mix */
static int slot_state(unsigned s)
{
    unsigned k, kept = 0, zero = 0;
    kept += arr[0][s - 1] == 1000 + s - 1;
    zero += arr[0][s - 1] == 0;
    for (k = 0; k < 4; k++) {
        kept += blob[0][4 * (s - 1) + k] == (unsigned char)(s - 1 + k + 1);
        zero += blob[0][4 * (s - 1) + k] == 0;
    }
    for (k = 0; k < 3; k++) {
        kept += blob[1][3 * (s - 1) + k] == (unsigned char)(s - 1 + k + 7);
        zero += blob[1][3 * (s - 1) + k] == 0;
    }
    return kept == 8 ? 1 : zero == 8 ? 0 : -1;
}

static int others_kept(unsigned skip)
{
    unsigned s;
    for (s = 1; s < 128; s++)
        if (s != skip && slot_state(s) != 1)
            return 0;
    for (s = 0; s < 127; s++)
        if (arr[1][s] != 2000 + s)
            return 0;
    return 1;
}

static void reset(void)
{
    memset(arr, 0, sizeof arr);
    memset(blob, 0, sizeof blob);
    pool_gone = short_read = writes = 0;
    ids_field = 13u << 28 | 4;
    live = loading = 0;
    fill();
}

/* a project saved before its first sample-scope field: no header, data kept, identities taken */
static void t_adopt(void)
{
    reset();
    core_sample_sync();
    check(others_kept(0) && !memcmp(blob[2], "XS29", 4) && !memcmp(blob[2] + 16, pool_table + 16, 127 * 16),
          "adopt", "data cleared, or the identities not taken");
}

/* a slot whose file changed while the project was away: only its fields cleared */
static void t_load_mismatch(void)
{
    reset();
    core_sample_sync();
    pool_table[16 * 5] ^= 0xff;
    core_sample_sync();
    check(slot_state(5) == 0 && others_kept(5) && !memcmp(blob[2] + 16 * 5, pool_table + 16 * 5, 16),
          "load clears a changed slot", "slot 5 not cleared, another touched, or its identity not stored");
    pool_table[16 * 5] ^= 0xff;
}

/* check: a slot changed after the load, once */
static void t_check(void)
{
    int a, b;
    reset();
    core_sample_sync();
    pool_table[16 * 127 + 3] ^= 1;
    pool_table[16 * 1] ^= 1;
    a = core_sample_check();
    b = core_sample_check();
    check(a == 2 && b == 0 && slot_state(1) == 0 && slot_state(127) == 0 && arr[1][0] == 2000,
          "check clears changed slots once", "wrong slots or counts");
}

/* the same identities: nothing written */
static void t_quiet(void)
{
    reset();
    core_sample_sync();
    writes = 0;
    core_sample_sync();
    check(!writes && core_sample_check() == 0 && others_kept(0), "unchanged slots write nothing", "writes");
}

/* no blob read, no pool table, no field: nothing cleared, nothing written */
static void t_refuse(void)
{
    reset();
    short_read = 1;
    pool_table[16 * 2] ^= 1;
    core_sample_sync();
    check(!writes && !live && core_sample_check() == 0 && others_kept(0), "short read: nothing", "wrote");
    reset();
    pool_gone = 1;
    core_sample_sync();
    check(!writes && !live, "no pool table: nothing", "wrote");
    reset();
    ids_field = 0;
    core_sample_sync();
    check(!writes && !live, "no sample field: nothing", "wrote");
}

/* a load under way: no slot checked until its sync */
static void t_unsync(void)
{
    reset();
    core_sample_sync();
    core_sample_unsync();
    pool_table[16 * 7] ^= 1;
    writes = 0;
    check(core_sample_check() == 0 && !writes && slot_state(7) == 1, "no check during a load", "cleared");
    core_sample_sync();
    check(slot_state(7) == 0 && others_kept(7), "the load's sync clears it", "not cleared");
}

/* the boot's sync finds no pool table yet: the first check syncs, and clears a slot changed against the saved identities */
static void t_late(void)
{
    reset();
    core_sample_sync();                  /* a saved project: identities kept */
    pool_gone = 1;
    core_sample_sync();                  /* the boot's: not live */
    pool_gone = 0;
    pool_table[16 * 9] ^= 1;
    check(!live && core_sample_check() == 1 && live && slot_state(9) == 0 && others_kept(9),
          "a late sync at the first check", "not synced or slot 9 not cleared");
    core_sample_unsync();
    pool_table[16 * 9] ^= 1;
    writes = 0;
    check(core_sample_check() == 0 && !writes, "no late sync during a load", "synced");
    core_sample_new();
    memset(blob[2], 0, sizeof blob[2]);  /* the new project's records at defaults */
    check(core_sample_check() == 0 && live && !memcmp(blob[2], "XS29", 4), "CREATE NEW: synced at the first check", "not live");
}

int main(void)
{
    t_late();
    t_unsync();
    t_adopt();
    t_load_mismatch();
    t_check();
    t_quiet();
    t_refuse();
    return bad != 0;
}
