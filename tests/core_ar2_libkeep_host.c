/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-ar2's sound library records (mods/core-ar2/libkeep.c, 0.30) on a
 * computer: a fake eMMC holding the device store at 0fc00000, stock's get
 * and put played by stand-ins that call the two sites as stock's would, and
 * the extension's sound records faked. Run by tests/test_core_ar2_libkeep.py:
 * "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <string.h>

#define STOCK
static int drv_read(unsigned s, int n, void *b);
static int drv_write(unsigned s, int n, const void *b);
#define DRV_READ drv_read
#define DRV_WRITE drv_write

#include "../mods/core-ar2/libkeep.c"

unsigned ext_crc32(const unsigned char *p, unsigned n)
{
    unsigned c = 0xffffffffu, k;
    while (n--) {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320u & -(c & 1));
    }
    return ~c;
}

const unsigned core_store_ids[] = {0x1111, 0x2222, 0};

/* the fake eMMC: the library's slots 0..15 (their stored sounds) and the store */
#define SLOTS 16
static unsigned char lib[SLOTS][SOUND_STORED], store[2][SLOTS][SECTOR];
static int torn, writes;

static unsigned char *at(unsigned s)
{
    if (s >= LIB_A && s < LIB_A + SLOTS)
        return store[0][s - LIB_A];
    if (s >= LIB_B && s < LIB_B + SLOTS)
        return store[1][s - LIB_B];
    return 0;
}

static int drv_read(unsigned s, int n, void *b)
{
    unsigned char *p = at(s);
    if (!p || n != SECTOR)
        return 1;
    memcpy(b, p, SECTOR);
    return 0;
}

static int drv_write(unsigned s, int n, const void *b)
{
    unsigned char *p = at(s);
    if (!p || n != SECTOR)
        return 1;
    writes++;
    memcpy(p, b, torn ? SECTOR / 2 : SECTOR);   /* a power cut part way */
    return 0;
}

/* a live sound (0x98 bytes on the unit) and its extension record (40 bytes
 * here); the record goes where the sound goes, as the handle does */
#define REC 40
struct snd { unsigned char bytes[0x40]; unsigned char rec[REC]; int has; };
unsigned core_ext_sound_get(void *sound, unsigned char *out, unsigned max)
{
    struct snd *s = sound;
    unsigned i;
    for (i = 0; i < REC && i < max; i++)
        out[i] = s->has ? s->rec[i] : 0;
    return REC;
}

int core_ext_sound_give(void *sound, const unsigned char *in, unsigned n)
{
    struct snd *s = sound;
    unsigned i, any = 0;
    for (i = 0; i < n; i++)
        any |= in[i];
    s->has = any != 0;
    memset(s->rec, 0, REC);
    memcpy(s->rec, in, n < REC ? n : REC);
    return s->has;
}

/* stock's put: the stored form of live (name at +0xc, sample slot at +0x30,
 * core's spare bytes +0x70.. with the handle), then the site */
static int refuse;
static void put(const struct snd *live, unsigned n, const char *name, unsigned char slot)
{
    unsigned char *p = lib[n];
    memset(p, 0, SOUND_STORED);
    wr32(p, SOUND_MAGIC);
    p[7] = 4;
    memcpy(p + 0x1c, live->bytes, 0x40);
    strncpy((char *)p + 0xc, name, 16);
    p[0x31] = slot;
    p[0x70] = (unsigned char)(live->has ? 0x80 | n : 0);   /* the handle in core's spare bytes */
    core_lib_put(refuse ? 4 : 0, (void *)live, p, n);
}

/* stock's get: a new live sound from slot n's stored sound, loaded with no
 * record (store.c's own_item), then the site */
static struct snd get(unsigned n)
{
    struct snd s;
    memset(&s, 0, sizeof s);
    memcpy(s.bytes, lib[n] + 0x1c, 0x40);
    core_lib_got(&s, lib[n], n);
    return s;
}

static int bad;
static void expect(const char *name, int cond)
{
    if (cond)
        printf("ok %s\n", name);
    else
        printf("FAIL %s\n", name), bad++;
}

int main(void)
{
    struct snd a, b, g, h;
    unsigned i;
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    for (i = 0; i < sizeof a.bytes; i++)
        a.bytes[i] = (unsigned char)i, b.bytes[i] = (unsigned char)(i * 7 + 1);
    a.has = 1, memset(a.rec, 0x5a, REC);
    b.has = 1, memset(b.rec, 0x33, REC);
    memset(store, 0xa5, sizeof store);          /* leftovers */

    expect("an empty slot has no record", !get(5).has);
    put(&a, 5, "A", 3);
    g = get(5);
    expect("a put keeps the record, a get gives it", g.has && !memcmp(g.rec, a.rec, REC));
    put(&g, 5, "RENAMED", 3);                   /* stock's rename: get, then put at n */
    g = get(5);
    expect("a rename keeps it", g.has && !memcmp(g.rec, a.rec, REC));
    lib[5][0x09] = 1;                           /* tags */
    lib[5][0x31] = 9;                           /* another project's sample slot */
    lib[5][0x75] = 0x77;                        /* core's layout ID bytes */
    g = get(5);
    expect("tags, sample slot and core's spare bytes are not in the key", g.has);
    lib[5][0x40] ^= 1;                          /* Transfer or SysEx wrote another sound */
    expect("another sound written there has none", !get(5).has);
    put(&b, 5, "B", 0);
    g = get(5);
    expect("a second put alternates copies and wins", g.has && !memcmp(g.rec, b.rec, REC));
    put(&a, 5, "A", 0);
    g = get(5);
    expect("a third put wins", g.has && !memcmp(g.rec, a.rec, REC));
    torn = 1;
    put(&b, 5, "B", 0);
    torn = 0;
    g = get(5);
    expect("a torn put leaves no wrong record", !g.has || !memcmp(g.rec, b.rec, REC));
    put(&b, 5, "B", 0);
    g = get(5);
    expect("the next put after a torn one works", g.has && !memcmp(g.rec, b.rec, REC));
    refuse = 1, i = (unsigned)writes;
    put(&a, 6, "A", 0);
    refuse = 0;
    expect("a put that failed writes nothing", writes == (int)i);
    b.has = 0, i = (unsigned)writes;
    put(&b, 7, "B", 0);
    expect("a sound with no record into a slot with none writes nothing", writes == (int)i && !get(7).has);
    b.has = 1;
    put(&b, 8, "B", 0);
    expect("a put into a slot with no record before keeps it", get(8).has);
    g = b, g.has = 0;
    put(&g, 8, "B", 0);
    expect("the same sound saved back without its data loses the old data", !get(8).has);

    /* the host's swap: get a, get b, put a's into b, put b's into a */
    put(&a, 10, "A", 0);
    put(&b, 11, "B", 0);
    g = get(10), h = get(11);
    put(&g, 11, "A", 0);
    put(&h, 10, "B", 0);
    g = get(10), h = get(11);
    expect("a swap moves each record with its sound",
           g.has && !memcmp(g.rec, b.rec, REC) && h.has && !memcmp(h.rec, a.rec, REC));

    /* COPY then PASTE: the clipboard's sound is a memcpy of get's */
    g = get(11);
    h = g;
    put(&h, 12, "A", 0);
    g = get(12);
    expect("a copy pasted into another slot carries the record", g.has && !memcmp(g.rec, a.rec, REC));

    {
        unsigned char keep[2][SECTOR];
        int c;
        for (c = 0; c < 2; c++) {
            memcpy(keep[c], store[c][12], SECTOR);
            wr32(store[c][12] + 8, 0x3333);     /* another layout's, its CRC made good */
            wr32(store[c][12] + SECTOR - 4, ext_crc32(store[c][12], SECTOR - 4));
        }
        expect("a record of a layout this build does not read is not used", !get(12).has);
        for (c = 0; c < 2; c++)
            memcpy(store[c][12], keep[c], SECTOR);
        expect("its own layout's record is used", get(12).has);
    }
    memset(lib[12], 0, SOUND_STORED);           /* a delete trims the slot */
    expect("a deleted slot gives nothing", !get(12).has);
    put(&a, 1, "A", 0);
    memset(&g, 0, sizeof g);
    core_lib_got(&g, lib[1], 4096 + 1);
    expect("a slot past the library gives nothing", !g.has);
    printf(bad ? "%d failed\n" : "", bad);
    return bad != 0;
}
