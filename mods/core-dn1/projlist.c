/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 irpina and the elekloader contributors. */
/* Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE). */
/* core-dn1 5.5: the project data list in a storage block's header, shared (projdata.s has the calls).
 *
 * The serializer writes the header's fields up to +0x1c and nothing from there to the first record at
 * +0x200, and a load reads none of it. From 5.5 the list starts at +0x1c: 'ELKP', then per record its tag
 * (four characters), its size in bytes and its bytes, then a zero tag. It is shared with every tool that
 * keeps records there in this form, as KitBank (by ZOGV) does from inside the serializer: a save takes out
 * only the records of core_projdata's tags and adds them anew after the others, so a record of another
 * tag stays where it is. Cores 2.1 to 5.4 kept the list at +0x20: a load still reads one there, and a save
 * moves it down to +0x1c. With no block in core_projdata a save writes nothing. Bytes are read and written
 * one at a time, since another tool's record may leave the next one unaligned. */
#include <stdint.h>

#define GAP     0x1c            /* the list, from 5.5 */
#define OLDGAP  0x20            /* the list of cores 2.1 to 5.4 */
#define GAPEND  0x200           /* the first record of the project */
#define MAGIC   0x454c4b50u     /* 'ELKP' */
#define VARIABLE 0x80000000u    /* 4.2: size is the most; the data's first long the bytes it holds */

struct desc { uint32_t tag, size; uint8_t *data; void (*loaded)(int32_t found); };
extern struct desc *core_projdata[];

static uint32_t rd(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void wr(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t n)     /* to below from, or apart */
{
    while (n--)
        *to++ = *from++;
}

static void zero(uint8_t *p, uint32_t n)
{
    while (n--)
        *p++ = 0;
}

static int ours(uint32_t tag)
{
    for (struct desc **d = core_projdata; *d; d++)
        if ((*d)->tag == tag)
            return 1;
    return 0;
}

/* The bytes a block saves: a fixed one all of it, a variable one what its data's first long says (rounded
 * up to 4; 0 or more than the most: all of it). */
static uint32_t used(const struct desc *d)
{
    uint32_t most = d->size & ~VARIABLE, n;
    if (!(d->size & VARIABLE))
        return most;
    n = (rd(d->data) + 3) & ~3u;
    return n && n <= most ? n : most;
}

/* -> the first record of the list in data's header (just after 'ELKP'), or 0 when it holds none. */
static uint8_t *list(uint8_t *data)
{
    if (rd(data + GAP) == MAGIC)
        return data + GAP + 4;
    if (rd(data + OLDGAP) == MAGIC)
        return data + OLDGAP + 4;
    return 0;
}

/* After the serializer wrote a storage block: the list with core_projdata's blocks in it. */
void core_pd_stamp(uint8_t *data)
{
    uint8_t *end = data + GAPEND, *p;
    uint32_t tag, size;
    struct desc **d;
    if (!data || !core_projdata[0])
        return;
    if (rd(data + GAP) != MAGIC) {
        if (rd(data + OLDGAP) == MAGIC) {               /* 2.1 to 5.4's: moved down to +0x1c */
            copy(data + GAP, data + OLDGAP, GAPEND - OLDGAP);
            zero(end - (OLDGAP - GAP), OLDGAP - GAP);
        } else {
fresh:      wr(data + GAP, MAGIC);
            wr(data + GAP + 4, 0);
        }
    }
    p = data + GAP + 4;
    for (;;) {                                          /* ours out, the others kept, up to the zero tag */
        if (end - p < 4)
            goto fresh;                                 /* no zero tag: not a list, a new one */
        tag = rd(p);
        if (!tag)
            break;
        if (end - p < 8)
            goto fresh;
        size = rd(p + 4);
        if (size > (uint32_t)(end - p - 8))
            goto fresh;                                 /* runs past the gap: a new one */
        if (ours(tag)) {
            copy(p, p + 8 + size, (uint32_t)(end - p) - 8 - size);
            zero(end - 8 - size, 8 + size);
        } else {
            p += 8 + size;
        }
    }
    for (d = core_projdata; *d; d++) {                  /* the table's order; one that does not fit: left out */
        size = used(*d);
        if ((uint32_t)(end - p) < 8 + size + 4)
            continue;
        wr(p, (*d)->tag);
        wr(p + 4, size);
        copy(p + 8, (*d)->data, size);
        p += 8 + size;
    }
    wr(p, 0);
}

/* After a project is in RAM (data, its storage block) or a new one is made (data 0): each block's bytes
 * from the list, or zeros, then its loaded(found). */
void core_pd_extract(uint8_t *data)
{
    for (struct desc **d = core_projdata; *d; d++) {
        uint32_t most = (*d)->size & ~VARIABLE, size, tag;
        uint8_t *p = data ? list(data) : 0, *end = data ? data + GAPEND : 0;
        int32_t found = 0;
        zero((*d)->data, most);
        while (p && end - p >= 8 && (tag = rd(p)) != 0) {
            size = rd(p + 4);
            if (size > (uint32_t)(end - p - 8))
                break;                                  /* runs past the gap: corrupt, stop */
            if (tag == (*d)->tag) {
                copy((*d)->data, p + 8, size < most ? size : most);
                found = 1;
                break;
            }
            p += 8 + size;
        }
        if ((*d)->loaded)
            (*d)->loaded(found);
    }
}
