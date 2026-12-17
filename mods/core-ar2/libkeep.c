/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-ar2 0.30: the +Drive sound library keeps a sound's extension record
 * (docs/ADAPTING.md, "The sound library"), as core-a4mk2 0.15's libkeep.c
 * does on the A4. Every address is OS 1.74's (KB library-hooks-174).
 *
 * A sound's inline fields already go into the library with it (core's
 * st_sound_save writes its spare bytes into every stored sound, the
 * library's too); its extension record is the project's, and a library
 * sound loads with no handle (store.c's own_item), so without this a
 * library sound comes back with its extension fields at defaults. Core
 * keeps a copy of the record for each of the library's 4,096 slots in a
 * device store of its own, outside every project, in raw eMMC
 * 0fc00000..10000000 (4 MiB that stock 1.74, FORMAT +DRIVE, the Drive
 * Loader, the extensions and the cold areas never use; decided 2026-12-09):
 *
 *   slot n's record   sectors 0x7e000 + n (copy A) and 0x7f000 + n (copy B),
 *                     one 512-byte sector each:
 *     +0    magic 'ARLS'
 *     +4    slot n (u16), the record's bytes (u16)
 *     +8    the layout ID that wrote it
 *     +12   the key: a checksum of the stored sound in slot n
 *     +16   a write count; the newer valid copy wins
 *     +20   the record's bytes, at most LIB_PAYLOAD
 *     +508  CRC-32 of +0..+507
 *
 * A put writes the copy that is not the newer one, so a power cut mid-write
 * leaves the other. Space there may hold anything: a sector is a record only
 * with the magic, its own slot and a good CRC. A record bigger than
 * LIB_PAYLOAD is not kept.
 *
 * The key is position plus checksum (decided 2026-12-09). The checksum is of
 * the stored sound (0xa2 bytes at the slot's start) without its tags
 * (+0x08), name (+0x0c..+0x1b), project-relative sample slot (+0x30; the
 * sample's identity at +0x7e stays in) and core's spare bytes
 * (+0x70..+0x7b), so a rename or a tag edit (stock's get then put at the
 * same slot) keeps the record. A record applies only while the slot's
 * checksum is still its key: anything that rewrote the slot otherwise
 * (Transfer, SysEx, a delete and another sound) leaves it unused.
 *
 * Unlike the A4's, the Rytm's library does move sounds: a host's swap
 * request gets slots a and b, then puts a's sound into b and b's into a.
 * So nothing here reads a record at put time from where the sound came:
 * the record travels inside the live sound, as its handle:
 *
 *   get (n) -> a new live sound   at stock's success point (0x40094b86),
 *                                 when the stored sound's checksum matches
 *                                 slot n's key, the new live sound gets a
 *                                 project record holding slot n's record.
 *                                 Every get does this: a load to a track or
 *                                 the pool, Overbridge's, the clipboard's
 *                                 COPY (its SoundCopy is a memcpy of the
 *                                 sound, handle included), rename, tags and
 *                                 the swap; a record no item keeps is freed
 *                                 as any unreferenced record is
 *   put (live sound, n)           after stock's write (0x40094c4a), when it
 *                                 worked: the live sound's record and the
 *                                 written sound's checksum into slot n (a
 *                                 sound with none writes zeros only over a
 *                                 record the slot had)
 *
 * A record from a layout this build does not read (core_store_ids) is not
 * used; fields the linker moved are not converted here (the extension's
 * moves table is the project's). Both sites run with the library's store
 * mutex held, in whichever task called stock (the UI task from the panel;
 * the host's and Overbridge's from theirs), so the buffers below are never
 * used by two at once; the block reads and writes take the eMMC driver's
 * mutex after it, as stock does.
 */

#define LIB_MAGIC 0x41524c53u                   /* 'ARLS' */
#define LIB_A 0x7e000u                          /* 0fc00000 */
#define LIB_B 0x7f000u                          /* 0fe00000 */
#define LIB_SLOTS 4096
#define SECTOR 512
#define LIB_HEAD 20
#define LIB_PAYLOAD (SECTOR - LIB_HEAD - 4)
#define SOUND_STORED 0xa2                       /* what put writes at the slot's start */
#define SOUND_MAGIC 0xbeefbaceu

#ifndef STOCK                                   /* tests/core_ar2_libkeep_host.c gives its own */
#define DRV_READ ((int (*)(unsigned, int, void *))0x40092436)
#define DRV_WRITE ((int (*)(unsigned, int, const void *))0x40092606)
#endif

extern const unsigned core_store_ids[];
unsigned ext_crc32(const unsigned char *p, unsigned n);
unsigned core_ext_sound_get(void *sound, unsigned char *out, unsigned max);
int core_ext_sound_give(void *sound, const unsigned char *in, unsigned n);

unsigned core_lib_kept, core_lib_given, core_lib_bad;   /* (stats) records written, given to sounds, writes failed */

static unsigned char sec[SECTOR], rec[LIB_PAYLOAD], snd[SOUND_STORED];

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static void wr32(unsigned char *p, unsigned v)
{
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}

/* the key of a stored sound, 0 for none (not a stored sound); never 0
 * otherwise */
static unsigned key_of(const unsigned char *stored)
{
    unsigned i, c;
    if (!stored || rd32(stored) != SOUND_MAGIC)
        return 0;
    for (i = 0; i < SOUND_STORED; i++)
        snd[i] = stored[i];
    /* blank what the key must not depend on: tags +0x08..+0x0b, name
     * +0x0c..+0x1b, the sample slot +0x30, core's spare bytes +0x70..+0x7b */
    for (i = 0x08; i < 0x1c; i++)
        snd[i] = 0;
    snd[0x30] = snd[0x31] = 0;
    for (i = 0x70; i < 0x7c; i++)
        snd[i] = 0;
    c = ext_crc32(snd, SOUND_STORED);
    return c ? c : 1;
}

static int known(unsigned id)
{
    const unsigned *p;
    for (p = core_store_ids; *p; p++)
        if (*p == id)
            return 1;
    return 0;
}

/* copy c (LIB_A or LIB_B) of slot n into sec if it is a record: -> its
 * write count + 1, else 0 */
static unsigned valid(unsigned c, unsigned n)
{
    if (DRV_READ(c + n, SECTOR, sec) || rd32(sec) != LIB_MAGIC || (rd32(sec + 4) >> 16) != n
        || (rd32(sec + 4) & 0xffff) > LIB_PAYLOAD || rd32(sec + SECTOR - 4) != ext_crc32(sec, SECTOR - 4))
        return 0;
    return rd32(sec + 16) + 1;
}

/* slot n's newer record into sec: -> which copy (LIB_A or LIB_B), 0 none;
 * *count its write count, *other the copy to write next */
static unsigned newer(unsigned n, unsigned *count, unsigned *other)
{
    unsigned a = valid(LIB_A, n), b = valid(LIB_B, n);
    *count = 0, *other = LIB_A;
    if (!a && !b)
        return 0;
    if (a >= b) {                       /* A newer: read it again (sec holds B now) */
        *count = a - 1, *other = LIB_B;
        return valid(LIB_A, n) ? LIB_A : 0;
    }
    *count = b - 1;
    return LIB_B;
}

/* ---- the sites (mod.json, libkeep.s) ---- */

/* get's success point (0x40094b86): stock read slot n's stored sound into
 * stored and loaded it into live. live gets slot n's record when its key is
 * the stored sound's. */
void core_lib_got(void *live, const unsigned char *stored, unsigned n)
{
    unsigned count, other, key, len, i;
    n &= 0xffff;
    if (!live || n >= LIB_SLOTS || !(key = key_of(stored)) || !newer(n, &count, &other))
        return;
    if (rd32(sec + 12) != key || !known(rd32(sec + 8)))
        return;
    len = rd32(sec + 4) & 0xffff;
    for (i = 0; i < len; i++)
        rec[i] = sec[LIB_HEAD + i];
    if (len && core_ext_sound_give(live, rec, len))
        core_lib_given++;
}

/* put, after its write (0x40094c4a): status 0 when stock wrote stored (the
 * stored form of live) into slot n */
void core_lib_put(int status, void *live, const unsigned char *stored, unsigned n)
{
    unsigned len, count, other, key, i, any;
    n &= 0xffff;
    if (status || !live || n >= LIB_SLOTS || !(key = key_of(stored)))
        return;
    len = core_ext_sound_get(live, rec, LIB_PAYLOAD);
    if (!len || len > LIB_PAYLOAD)
        return;                         /* no sound records (or a load running), or too big to keep */
    for (i = any = 0; i < len; i++)
        any |= rec[i];
    if (!newer(n, &count, &other) && !any)
        return;                         /* no record before, none now: nothing to write */
    for (i = 0; i < SECTOR; i++)
        sec[i] = 0;
    wr32(sec, LIB_MAGIC);
    wr32(sec + 4, n << 16 | len);
    wr32(sec + 8, core_store_ids[0]);
    wr32(sec + 12, key);
    wr32(sec + 16, count + 1);
    for (i = 0; i < len; i++)
        sec[LIB_HEAD + i] = rec[i];
    wr32(sec + SECTOR - 4, ext_crc32(sec, SECTOR - 4));
    if (DRV_WRITE(other + n, SECTOR, sec))
        core_lib_bad++;
    else
        core_lib_kept++;
}
