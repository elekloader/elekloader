/* SPDX-License-Identifier: GPL-2.0-or-later */
/* core-a4mk2's sound library records (mods/core-a4mk2/libkeep.c, 0.14) on a
 * computer: a fake eMMC holding library slots and the device store at
 * 0fc00000, stock's put, get and copy played by stand-ins, and the
 * extension's sound records faked. Run by tests/test_core_a4mk2_keep.py:
 * "ok NAME" or "FAIL NAME: why". */
#include <stdio.h>
#include <string.h>

#define STOCK
static unsigned char clip[0x18];
static unsigned char *clip_p = clip;
#define CLIPBOARD clip_p
static int drv_read(unsigned s, unsigned n, void *b);
static int drv_write(unsigned s, unsigned n, const void *b);
#define DRV_READ drv_read
#define DRV_WRITE drv_write

#include "../mods/core-a4mk2/libkeep.c"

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

/* the fake eMMC: library slots 0..15's first sectors, and the store */
#define SLOTS 16
static unsigned char lib[SLOTS][SECTOR], store[2][SLOTS][SECTOR];
static int torn, writes;

static unsigned char *at(unsigned s)
{
    if (s >= SLOT_FIRST(0) && s < SLOT_FIRST(SLOTS) && !(s & 1))
        return lib[(s - SLOT_FIRST(0)) / 2];
    if (s >= LIB_A && s < LIB_A + SLOTS)
        return store[0][s - LIB_A];
    if (s >= LIB_B && s < LIB_B + SLOTS)
        return store[1][s - LIB_B];
    return 0;
}

static int drv_read(unsigned s, unsigned n, void *b)
{
    unsigned char *p = at(s);
    if (!p || n != SECTOR)
        return 1;
    memcpy(b, p, SECTOR);
    return 0;
}

static int drv_write(unsigned s, unsigned n, const void *b)
{
    unsigned char *p = at(s);
    if (!p || n != SECTOR)
        return 1;
    writes++;
    memcpy(p, b, torn ? SECTOR / 2 : SECTOR);   /* a power cut part way */
    return 0;
}

/* the extension's sound records: a sound is 0x152 bytes, its record 40 */
#define REC 40
struct snd { unsigned char bytes[0x152]; unsigned char rec[REC]; int has; };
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

/* stock's side: a stored sound from a live one; the name at stored +0xc */
static void stored(unsigned n, const struct snd *s, const char *name)
{
    unsigned char *p = lib[n];
    memset(p, 0, SECTOR);
    wr32(p, SOUND_MAGIC);
    p[4] = 6;
    memcpy(p + 0x1c, s->bytes + 0x14, 0xd0);
    strncpy((char *)p + 0xc, name, 16);
}

static int refuse;
int core_lib_put_body(void *fs, void *live, int n)
{
    (void)fs;
    if (refuse)
        return 4;                               /* protected */
    stored((unsigned)n, live, "PUT");
    return 0;
}

static struct snd clipsound;                    /* a SoundCopy: vtable then the sound */
static unsigned char sndcopy[4 + sizeof clipsound];
int core_lib_copy_body(void *fs, int n)
{
    unsigned char *r = sndcopy;
    (void)fs, (void)n;
    wr32(r, VT_SOUND);
    memset(r + 4, 0, sizeof clipsound);         /* stock's load gives no record */
    memcpy(clip + CLIP_COPY, &r, sizeof r);
    return 1;
}

static int bad;
static void expect(const char *name, int cond)
{
    if (cond)
        printf("ok %s\n", name);
    else
        printf("FAIL %s\n", name), bad++;
}

static struct snd got;
static int get(unsigned n)
{
    void *res[2] = {&got, 0};
    memset(&got, 0, sizeof got);
    core_lib_got(res, (int)n);
    return got.has;
}

int main(void)
{
    struct snd a, b;
    unsigned i;
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    for (i = 0; i < 0x152; i++)
        a.bytes[i] = (unsigned char)i, b.bytes[i] = (unsigned char)(i * 7);
    a.has = 1, memset(a.rec, 0x5a, REC);
    b.has = 1, memset(b.rec, 0x33, REC);
    memset(store, 0xa5, sizeof store);          /* leftovers */

    expect("an empty slot has no record", !get(5));
    core_lib_put(0, &a, 5);
    expect("a put keeps the record, a get gives it", get(5) && !memcmp(got.rec, a.rec, REC));
    memcpy(lib[5] + 0xc, "RENAMED", 8);
    expect("a rename keeps it", get(5) && !memcmp(got.rec, a.rec, REC));
    stored(5, &b, "XFER");
    expect("another sound written there (Transfer) has none", !get(5));
    core_lib_put(0, &b, 5);
    expect("a second put alternates copies and wins", get(5) && !memcmp(got.rec, b.rec, REC));
    core_lib_put(0, &a, 5);
    expect("a third put wins", get(5) && !memcmp(got.rec, a.rec, REC));
    torn = 1;
    core_lib_put(0, &b, 5);
    torn = 0;
    expect("a torn put leaves no wrong record", !get(5) || !memcmp(got.rec, b.rec, REC));
    core_lib_put(0, &b, 5);
    expect("the next put after a torn one works", get(5) && !memcmp(got.rec, b.rec, REC));
    refuse = 1, i = (unsigned)writes;
    core_lib_put(0, &a, 6);
    refuse = 0;
    expect("a refused put writes nothing", writes == (int)i && !get(6));
    b.has = 0, i = (unsigned)writes;
    core_lib_put(0, &b, 7);
    expect("a sound with no record into a slot with none writes nothing", writes == (int)i && !get(7));
    {
        struct snd c;
        b.has = 1;
        core_lib_put(0, &b, 8);
        expect("a put into a slot with no record before keeps it", get(8));
        c = b, c.has = 0;
        core_lib_put(0, &c, 8);
        expect("the same sound saved back without its data loses the old data", !get(8));
    }
    b.has = 1;
    {
        unsigned char keep[2][SECTOR];
        int c;
        for (c = 0; c < 2; c++) {
            memcpy(keep[c], store[c][5], SECTOR);
            wr32(store[c][5] + 8, 0x3333);  /* another layout's, its CRC made good */
            wr32(store[c][5] + SECTOR - 4, ext_crc32(store[c][5], SECTOR - 4));
        }
        expect("a record of a layout this build does not read is not used", !get(5));
        for (c = 0; c < 2; c++)
            memcpy(store[c][5], keep[c], SECTOR);
        expect("its own layout's record is used", get(5));
    }
    core_lib_copy(0, 5);
    memcpy(&clipsound, sndcopy + 4, sizeof clipsound);
    expect("a library copy's clipboard sound gets the record", clipsound.has && clipsound.rec[0] == 0x33);
    printf(bad ? "%d failed\n" : "", bad);
    return bad != 0;
}
