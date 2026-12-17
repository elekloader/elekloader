/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-a4mk2 0.14: the +Drive sound library keeps a sound's extension record
 * (docs/ADAPTING.md, "The sound library"). Every address is OS 1.56's (KB
 * storage-scope-trace, sections 2 and "Build inputs" 5, 7 and 8).
 *
 * A sound's inline fields already go into the library with it (stock's raw
 * copy of the live sound carries core's spare bytes); its extension record
 * is the project's, so without this a library sound comes back with its
 * extension fields at defaults. Core keeps a copy of the record for each of
 * the library's 4,096 slots in a device store of its own, outside every
 * project, in raw eMMC 0fc00000..10000000 (4 MiB that stock, FORMAT +DRIVE,
 * the Drive Loader and the extensions never use; decided 2026-12-09):
 *
 *   slot n's record   sectors 0x7e000 + n (copy A) and 0x7f000 + n (copy B),
 *                     one 512-byte sector each:
 *     +0    magic 'A4LS'
 *     +4    slot n (u16), the record's bytes (u16)
 *     +8    the layout ID that wrote it
 *     +12   the key: a checksum of the stored sound in slot n
 *     +16   a write count; the newer valid copy wins
 *     +20   the record's bytes, at most LIB_PAYLOAD
 *     +508  CRC-32 of +0..+507
 *
 * A put writes the copy that is not the newer one, so a power cut mid-write
 * leaves the other. Space there may hold anything: a sector is a record only
 * with the magic, its own slot and a good CRC.
 *
 * The key is position plus checksum (decided 2026-12-09): stock never moves
 * a library sound to another slot, and a slot's bytes change only through
 * put, paste (a put), delete, rename, tags, SysEx and Transfer. The checksum
 * is of the slot's stored sound (0x15e bytes from its first sector) without
 * its name and tags, so a rename keeps the record, and without core's spare
 * bytes. The A4's stored sound has no project-relative word (the Rytm's
 * sample slot needed swapping). A record applies only while the slot's
 * checksum is still its key: anything that rewrote the slot otherwise
 * (Transfer, SysEx, delete then another sound) leaves it unused, so no hook
 * on the per-slot rescan is needed; it is read when used:
 *
 *   put (live sound, n)     after stock's write worked: the sound's record
 *                           and slot n's new checksum into the store (a
 *                           sound with none writes zeros only over a record
 *                           the slot had, so an unchanged sound saved back
 *                           without its data does not get the old data)
 *   get (n) -> a new sound  when slot n's checksum matches its record's key:
 *                           the new sound gets a record holding it
 *   copy (n)                the clipboard's new sound gets it the same way,
 *                           so a library paste (a put) carries it on
 *
 * A record from a layout this build does not read (core_store_ids) is not
 * used; fields the linker moved are not converted here (the extension's
 * moves table is the project's). All run in the UI task; the block reads and
 * writes take the eMMC driver's own mutex, after the library's store mutex
 * as stock takes them.
 */

#define LIB_MAGIC 0x41344c53u                   /* 'A4LS' */
#define LIB_A 0x7e000u                          /* 0fc00000 */
#define LIB_B 0x7f000u                          /* 0fe00000 */
#define LIB_SLOTS 4096
#define SECTOR 512
#define LIB_HEAD 20
#define LIB_PAYLOAD (SECTOR - LIB_HEAD - 4)
#define SLOT_FIRST(n) (((n) + 0x800u) * 2)      /* a library slot's first sector (0x40073656) */
#define SOUND_STORED 0x15e
#define SOUND_MAGIC 0xbeefbabau

#ifndef STOCK                                   /* tests/core_a4mk2_libkeep_host.c gives its own */
#define DRV_READ ((int (*)(unsigned, unsigned, void *))0x400721a6)
#define DRV_WRITE ((int (*)(unsigned, unsigned, const void *))0x40072376)
#define CLIPBOARD (*(unsigned char *volatile *)0x418717d8)
#endif
#define CLIP_COPY 4
#define VT_SOUND 0x4018d00cu                    /* a SoundCopy; its sound from +4 */

extern const unsigned core_store_ids[];
unsigned ext_crc32(const unsigned char *p, unsigned n);
unsigned core_ext_sound_get(void *sound, unsigned char *out, unsigned max);
int core_ext_sound_give(void *sound, const unsigned char *in, unsigned n);

/* stock's routines past their first instructions (libkeep.s) */
int core_lib_put_body(void *fs, void *live, int n);
int core_lib_copy_body(void *fs, int n);

unsigned core_lib_kept, core_lib_given, core_lib_bad;   /* (stats) records written, given to sounds, sectors refused */

static unsigned char sec[SECTOR], rec[LIB_PAYLOAD];

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static void wr32(unsigned char *p, unsigned v)
{
    p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
}

/* the key of slot n's stored sound, 0 for none (an empty slot, a read that
 * failed); never 0 otherwise */
static unsigned key_of(unsigned n)
{
    unsigned char *p = sec;
    unsigned i, c;
    if (DRV_READ(SLOT_FIRST(n), SECTOR, sec) || rd32(p) != SOUND_MAGIC)
        return 0;
    /* blank what the key must not depend on: tags +8..+0xb, name +0xc..+0x1b,
     * core's spare bytes +0xdc, +0xdd, +0xe8..+0xeb, +0xf1..+0xf3 */
    for (i = 8; i < 0x1c; i++)
        p[i] = 0;
    p[0xdc] = p[0xdd] = 0;
    for (i = 0xe8; i < 0xec; i++)
        p[i] = 0;
    for (i = 0xf1; i < 0xf4; i++)
        p[i] = 0;
    c = ext_crc32(p, SOUND_STORED);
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

/* slot n's record for its current stored sound into rec: -> its bytes, 0
 * for none */
static unsigned find(unsigned n)
{
    unsigned count, other, key, len, i;
    if (n >= LIB_SLOTS || !(key = key_of(n)) || !newer(n, &count, &other))
        return 0;
    if (rd32(sec + 12) != key || !known(rd32(sec + 8)))
        return 0;
    len = rd32(sec + 4) & 0xffff;
    for (i = 0; i < len; i++)
        rec[i] = sec[LIB_HEAD + i];
    return len;
}

/* a sound loaded from slot n gets its record */
static void give(void *sound, unsigned n)
{
    unsigned len = find(n);
    if (len && core_ext_sound_give(sound, rec, len))
        core_lib_given++;
}

/* ---- the sites (mod.json, libkeep.s) ---- */

/* put (0x400748bc): 0 when stock wrote slot n */
int core_lib_put(void *fs, void *live, int n)
{
    unsigned len = 0, count, other, key, i, any;
    int r;
    if ((unsigned)n < LIB_SLOTS && live)
        len = core_ext_sound_get(live, rec, LIB_PAYLOAD);
    r = core_lib_put_body(fs, live, n);
    if (r || !len || len > LIB_PAYLOAD || (unsigned)n >= LIB_SLOTS || !(key = key_of((unsigned)n)))
        return r;
    for (i = any = 0; i < len; i++)
        any |= rec[i];
    if (!newer((unsigned)n, &count, &other) && !any)
        return r;                       /* no record before, none now: nothing to write */
    for (i = 0; i < SECTOR; i++)
        sec[i] = 0;
    wr32(sec, LIB_MAGIC);
    wr32(sec + 4, (unsigned)n << 16 | len);
    wr32(sec + 8, core_store_ids[0]);
    wr32(sec + 12, key);
    wr32(sec + 16, count + 1);
    for (i = 0; i < len; i++)
        sec[LIB_HEAD + i] = rec[i];
    wr32(sec + SECTOR - 4, ext_crc32(sec, SECTOR - 4));
    if (DRV_WRITE(other + (unsigned)n, SECTOR, sec))
        core_lib_bad++;
    else
        core_lib_kept++;
    return r;
}

/* get (0x400747b2, libkeep.s): result the 8-byte shared pointer stock
 * filled, its first word the new sound (0x152 bytes, live form) or 0 */
void core_lib_got(void **result, int n)
{
    if (result && *result)
        give(*result, (unsigned)n);
}

static const unsigned char *copy_record(void)
{
    unsigned char *c = CLIPBOARD;
    return c ? *(const unsigned char **)(c + CLIP_COPY) : 0;
}

/* copy (0x40074fee): slot n into a SoundCopy in the clipboard's copy slot */
int core_lib_copy(void *fs, int n)
{
    const unsigned char *was = copy_record(), *now;
    int r = core_lib_copy_body(fs, n);
    now = copy_record();
    if (now && now != was && rd32(now) == VT_SOUND)
        give((void *)(now + 4), (unsigned)n);
    return r;
}
