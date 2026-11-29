/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-dn1 5.5's project data list (mods/core-dn1/projlist.c) on the host: a storage block's header as the
 * serializer leaves it, the list shared with another tool's records (KitBank's KBLK), the list of cores 2.1
 * to 5.4 at +0x20, and blocks that do not fit or run past the gap. */
#include <assert.h>
#include <stdint.h>
#include <string.h>

struct desc;
extern struct desc *core_projdata[];
#include "../mods/core-dn1/projlist.c"

static uint8_t a_data[8], b_data[64];
static int a_found = -1, b_found = -1, a_calls, b_calls;
static void a_loaded(int32_t found) { a_found = found; a_calls++; }
static void b_loaded(int32_t found) { b_found = found; b_calls++; }
static struct desc A = { 0x41414141u, 8, a_data, a_loaded };                    /* 'AAAA', fixed */
static struct desc B = { 0x42424242u, 64 | VARIABLE, b_data, b_loaded };       /* 'BBBB', variable */
struct desc *core_projdata[3];

static uint8_t blk[0x400];

static void put(uint8_t *p, uint32_t v) { wr(p, v); }
static uint32_t at(uint32_t off) { return rd(blk + off); }
static void table(struct desc *x, struct desc *y) { core_projdata[0] = x; core_projdata[1] = y; core_projdata[2] = 0; }
static void fill(uint8_t *p, uint8_t v, uint32_t n) { memset(p, v, n); }

int main(void)
{
    /* No block in the table: a save writes nothing. */
    table(0, 0);
    fill(blk, 0xee, sizeof blk);
    core_pd_stamp(blk);
    for (unsigned i = 0; i < sizeof blk; i++)
        assert(blk[i] == 0xee);

    /* An empty gap: 'ELKP' at +0x1c, AAAA, a zero tag. */
    table(&A, 0);
    memset(blk, 0, sizeof blk);
    memcpy(a_data, "\x01\x02\x03\x04\x05\x06\x07\x08", 8);
    core_pd_stamp(blk);
    assert(at(0x1c) == MAGIC && at(0x20) == A.tag && at(0x24) == 8 && at(0x28) == 0x01020304 && at(0x2c) == 0x05060708);
    assert(at(0x30) == 0);
    assert(at(0x18) == 0);                              /* the header's fields stay */

    /* Another tool's record first (KitBank's, written inside the serializer), ours of an old size after it:
     * KBLK stays where it is, ours is taken out and added anew, once. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x1c, MAGIC);
    put(blk + 0x20, 0x4b424c4bu); put(blk + 0x24, 20); fill(blk + 0x28, 0x5a, 20);
    put(blk + 0x3c, A.tag); put(blk + 0x40, 4); put(blk + 0x44, 0xdeadbeef);
    put(blk + 0x48, 0);
    core_pd_stamp(blk);
    assert(at(0x20) == 0x4b424c4bu && at(0x24) == 20 && blk[0x28] == 0x5a && blk[0x3b] == 0x5a);
    assert(at(0x3c) == A.tag && at(0x40) == 8 && at(0x44) == 0x01020304 && at(0x4c) == 0);
    core_pd_stamp(blk);                                 /* again: the same list */
    assert(at(0x3c) == A.tag && at(0x40) == 8 && at(0x4c) == 0 && at(0x50) == 0);

    /* A record of another tool with an odd size: ours after it, unaligned, saved and found. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x1c, MAGIC);
    put(blk + 0x20, 0x4f444431u); put(blk + 0x24, 5); fill(blk + 0x28, 0x77, 5);
    put(blk + 0x2d, 0);
    core_pd_stamp(blk);
    assert(at(0x2d) == A.tag && at(0x31) == 8 && at(0x35) == 0x01020304 && at(0x3d) == 0 && blk[0x2c] == 0x77);
    memset(a_data, 0, 8); a_calls = 0;
    core_pd_extract(blk);
    assert(a_calls == 1 && a_found == 1 && a_data[0] == 1 && a_data[7] == 8);

    /* Cores 2.1 to 5.4 kept the list at +0x20: a load reads it, a save moves it down to +0x1c. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x20, MAGIC);
    put(blk + 0x24, A.tag); put(blk + 0x28, 8); put(blk + 0x2c, 0x11223344); put(blk + 0x30, 0x55667788);
    put(blk + 0x34, 0);
    memset(a_data, 0, 8);
    core_pd_extract(blk);
    assert(a_found == 1 && rd(a_data) == 0x11223344 && rd(a_data + 4) == 0x55667788);
    memcpy(a_data, "\x01\x02\x03\x04\x05\x06\x07\x08", 8);
    core_pd_stamp(blk);
    assert(at(0x1c) == MAGIC && at(0x20) == A.tag && at(0x24) == 8 && at(0x28) == 0x01020304 && at(0x30) == 0);
    for (unsigned i = 0x1fc; i < 0x200; i++)
        assert(blk[i] == 0);

    /* A list at +0x1c wins over one at +0x20. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x1c, MAGIC); put(blk + 0x20, 0);
    put(blk + 0x40, MAGIC); put(blk + 0x44, A.tag); put(blk + 0x48, 8);
    core_pd_extract(blk);
    assert(a_found == 0 && rd(a_data) == 0);

    /* A list that runs past the gap: a load finds nothing, a save starts a new one. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x1c, MAGIC); put(blk + 0x20, 0x58585858u); put(blk + 0x24, 0x1000);
    core_pd_extract(blk);
    assert(a_found == 0);
    memcpy(a_data, "\x01\x02\x03\x04\x05\x06\x07\x08", 8);
    core_pd_stamp(blk);
    assert(at(0x1c) == MAGIC && at(0x20) == A.tag && at(0x2c) == 0x05060708 && at(0x30) == 0);

    /* Something else in the gap (no 'ELKP' at +0x1c or +0x20): a new list. */
    memset(blk, 0, sizeof blk);
    put(blk + 0x1c, 0x12345678);
    core_pd_stamp(blk);
    assert(at(0x1c) == MAGIC && at(0x20) == A.tag);

    /* A variable block saves what it holds (its first long, rounded up to 4); a load zeroes the rest. */
    table(&A, &B);
    memset(blk, 0, sizeof blk);
    memset(b_data, 0x33, sizeof b_data);
    put(b_data, 6);                                     /* 6 bytes: saved as 8 */
    core_pd_stamp(blk);
    assert(at(0x30) == B.tag && at(0x34) == 8 && at(0x38) == 6 && at(0x3c) == 0x33333333 && at(0x40) == 0);
    memset(b_data, 0x99, sizeof b_data);
    core_pd_extract(blk);
    assert(b_found == 1 && rd(b_data) == 6 && b_data[4] == 0x33 && b_data[8] == 0 && b_data[63] == 0);

    /* A block that does not fit is left out; the one after it still goes in. */
    B.size = 0x200 | VARIABLE;                          /* bigger than the gap, all of it saved */
    put(b_data, 0);
    table(&B, &A);
    memset(blk, 0, sizeof blk);
    core_pd_stamp(blk);
    assert(at(0x1c) == MAGIC && at(0x20) == A.tag && at(0x24) == 8 && at(0x30) == 0);
    B.size = 64 | VARIABLE;

    /* A new project (no block): zeros and loaded(0) for each. */
    memset(a_data, 0x44, 8); memset(b_data, 0x44, sizeof b_data); a_calls = b_calls = 0;
    core_pd_extract(0);
    assert(a_calls == 1 && b_calls == 1 && a_found == 0 && b_found == 0 && a_data[7] == 0 && b_data[63] == 0);
    return 0;
}
