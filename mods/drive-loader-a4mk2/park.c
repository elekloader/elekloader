/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Parked +Drive storage in /mods/.store for the MODS page (park.h). */

#include "park.h"

const char *const dl_store_scopes[DL_STORE_SCOPES] = {"sound", "kit", "global", "track", "pattern", "project"};

#define HEAD 0x28
#define SCOPE_REC 8
#define FORMAT 2                         /* the A4's: lock codes per track kind (dstore.h DS_FORMAT) */
#define FORMAT_KNOBS 3                   /* and the +Drive mods' knob runs after the CCs (DS_FORMAT_KNOBS) */
#define FORMAT_EXT 7                     /* format 3 with the extension scopes (dstore.h DS_FORMAT_EXT) */
#define FORMAT_COLD 8                    /* format 7 with the cold scopes (dstore.h DS_FORMAT_COLD) */
#define SC_CPROJECT 14                   /* the cold scopes' numbers (store.py SCOPE_NUM) */
#define SC_CGLOBAL 15
#define PAGE (8 * 504)                   /* dstore.h DS_PAGE */
#define MAX_BITS 32
#define MAX_RECS (DL_MAX_MODS * 64)      /* no store holds more records: a bound for a bad count */

/* the counts at +0x1a: fields, parked, codes, freed codes, CCs, freed CCs */
enum { C_FIELDS, C_PARKED, C_CODES, C_FREED_CODES, C_CCS, C_FREED_CCS, NCOUNTS };

struct rec {                             /* one record, as the walk finds it */
    u32 at, size;                        /* its place and length, padding included */
    u8 kind;                             /* its list: C_* */
    u8 scope, bits;                      /* a field's: its item's scope (1..6), its bits */
    u32 span;                            /* a field's bits in all (an array's, a blob's) */
    const u8 *mod;                       /* its mod id's bytes */
    u8 nmod;
};

/* The file's records one at a time: walk(raw, len, i, &r) for i = 0, 1, ... -> 1 a record,
 * 0 past the last, -1 a bad file. check() runs it once over the whole file first. */
struct walk {
    const u8 *raw;
    u32 len, at;
    u16 count[NCOUNTS];
    int list, left;
    int knobs;                           /* format 3, 7 or 8: the knob runs follow the CC records, kept whole */
    int ext;                             /* format 7 or 8: 12 scopes, 20-byte field records */
    int cold;                            /* format 8: and the 2 cold scopes */
};

/* Format 2 (drive_store.py FORMAT_KINDS) is format 1 with each code and freed code record's fourth
 * byte its track kind and the FX and CV tracks' next codes at +0x26/+0x27: nothing this walk reads.
 * Format 3 (FORMAT_KNOBS) adds the +Drive mods' knob runs after the CCs: no mod is parked for them, and
 * FORGET DATA keeps them (drive_store.forget). Format 7 (core-a4mk2 0.14) is format 3 with the 6
 * extension scopes after the 6 scopes, and field records of 20 bytes: u8 scope, u8 bits, u8 kind, u8 key,
 * u32 offset, u32 init, u32 count or bytes, u8 lm, u8 ls, u16 0. Format 8 (core-a4mk2 0.15) is format 7
 * with the 2 cold scopes after those, and cold blob records (scope 14 cproject or 15 cglobal, kind 3, 8
 * bits, offset on a byte). A format 1 file is one the A4's boot drops (dstore.c), so nothing in it is
 * parked.
 * The +Drive mods' pool ids (the header's flags bit 0) follow the knob runs and are kept whole the
 * same way: a saved sound names its machine by id. */
static int walk_start(struct walk *w, const u8 *raw, u32 len)
{
    u32 crc, i;
    u32 fmt, nsc;
    if (!raw || len < HEAD + SCOPE_REC * DL_STORE_SCOPES)
        return -1;
    fmt = dl_rd16(raw + 4);
    if (raw[0] != 'D' || raw[1] != 'L' || raw[2] != 'S' || raw[3] != 'T' ||
        (fmt != FORMAT && fmt != FORMAT_KNOBS && fmt != FORMAT_EXT && fmt != FORMAT_COLD) || dl_rd32(raw + 8) != len)
        return -1;
    nsc = fmt == FORMAT_COLD ? 2 * DL_STORE_SCOPES + 2 : fmt == FORMAT_EXT ? 2 * DL_STORE_SCOPES : DL_STORE_SCOPES;
    if (len < HEAD + SCOPE_REC * nsc)
        return -1;
    crc = dl_crc32_add(0xFFFFFFFF, raw, 0x0c);
    crc = dl_crc32_add(crc, (const u8 *)"\0\0\0\0", 4);
    crc = ~dl_crc32_add(crc, raw + 0x10, len - 0x10);
    if (crc != dl_rd32(raw + 0x0c))
        return -1;
    w->raw = raw;
    w->len = len;
    for (i = 0; i < NCOUNTS; i++)
        w->count[i] = dl_rd16(raw + 0x1a + 2 * i);
    w->at = HEAD + SCOPE_REC * nsc + 4 * (u32)raw[0x19];   /* past the scopes and the IDs */
    w->knobs = fmt == FORMAT_KNOBS || fmt == FORMAT_EXT || fmt == FORMAT_COLD;
    w->ext = fmt == FORMAT_EXT || fmt == FORMAT_COLD;
    w->cold = fmt == FORMAT_COLD;
    w->list = 0;
    w->left = w->count[0];
    return w->at > len ? -1 : 0;
}

static int walk_next(struct walk *w, struct rec *r)
{
    const u8 *p;
    u32 lm, ls, head;
    while (!w->left) {
        if (++w->list >= NCOUNTS)     /* the end; in format 3 the knob runs' block (8 bytes and more) */
            return w->at == w->len || (w->knobs && w->at + 8 <= w->len) ? 0 : -1;
        w->left = w->count[w->list];
    }
    w->left--;
    head = w->list <= C_PARKED ? (w->ext ? 20 : 12) : 4;
    if (w->at + head > w->len)
        return -1;
    p = w->raw + w->at;
    r->at = w->at;
    r->kind = (u8)w->list;
    if (head == 12) {                    /* u8 scope, u8 bits, u16 offset, u32 init, u8 lm, u8 ls, u16 0 */
        r->scope = p[0];
        r->bits = p[1];
        r->span = r->bits;
        lm = p[8];
        ls = p[9];
        if (r->scope < 1 || r->scope > DL_STORE_SCOPES || r->bits < 1 || r->bits > MAX_BITS ||
            (r->bits < 32 && dl_rd32(p + 4) >> r->bits))
            return -1;
    } else if (head == 20) {             /* formats 7 and 8 (drive_store.decode's checks, but the room's) */
        u32 kind = p[2], more = dl_rd32(p + 12), sc = p[0];
        int cs = sc == SC_CPROJECT || sc == SC_CGLOBAL;
        r->bits = p[1];
        lm = p[16];
        ls = p[17];
        if (sc < 1 || (sc > 2 * DL_STORE_SCOPES && !(w->cold && cs)) || r->bits < 1 || r->bits > MAX_BITS ||
            (r->bits < 32 && dl_rd32(p + 8) >> r->bits) || kind > 3 || (kind != 0) != (more != 0) ||
            (kind && (sc <= DL_STORE_SCOPES || dl_rd32(p + 8))) || (kind == 3) != cs ||
            ((kind == 2 || kind == 3) && (r->bits != 8 || more > 1u << 21)) || (kind == 3 && dl_rd32(p + 4) % 8) ||
            (kind == 1 && more > 1u << 16))
            return -1;
        /* an extension or cold field's bits count in its item's scope */
        r->scope = (u8)(sc == SC_CPROJECT ? 6 : sc == SC_CGLOBAL ? 3 : sc > DL_STORE_SCOPES ? sc - DL_STORE_SCOPES : sc);
        if (kind == 2 || kind == 3)
            r->span = 8 * more;
        else if (kind == 1)
            r->span = (more - 1) / (PAGE / r->bits) * PAGE + ((more - 1) % (PAGE / r->bits) + 1) * r->bits;
        else
            r->span = r->bits;
    } else {                             /* u8 code or CC, u8 lm, u8 ls, u8 0 */
        r->scope = r->bits = 0;
        lm = p[1];
        ls = p[2];
    }
    if (!lm || !ls)
        return -1;
    r->mod = p + head;
    r->nmod = (u8)lm;
    r->size = head + ((lm + ls + 3) & ~3u);
    if (w->at + head + lm + ls > w->len || w->at + r->size > w->len)
        return -1;
    w->at += r->size;
    return 1;
}

/* the whole file walks to its end -> 0, or -1 */
static int check(const u8 *raw, u32 len)
{
    struct walk w;
    struct rec r;
    int k, n = 0;
    if (walk_start(&w, raw, len))
        return -1;
    while ((k = walk_next(&w, &r)) > 0)
        if (++n > MAX_RECS)
            return -1;
    return k;
}

static int eq(const u8 *a, const u8 *b, u32 n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

static int same(const u8 *a, u32 n, const char *s)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (!s[i] || (u8)s[i] != a[i])
            return 0;
    return !s[n];
}

int dl_park_list(const u8 *raw, u32 len, struct dl_park *out, int max)
{
    struct walk w;
    struct rec r;
    int n = 0, i;
    if (check(raw, len))
        return -1;
    walk_start(&w, raw, len);
    while (walk_next(&w, &r) > 0) {
        struct dl_park *p = 0;
        if (r.kind != C_PARKED && r.kind != C_FREED_CODES && r.kind != C_FREED_CCS)
            continue;
        if (out) {
            for (i = 0; i < n && i < max; i++)
                if (same(r.mod, r.nmod, out[i].id)) {
                    p = &out[i];
                    break;
                }
        } else {                         /* counting: is this mod's id one met before? */
            struct walk v;
            struct rec q;
            int seen = 0;
            walk_start(&v, raw, len);
            while (!seen && walk_next(&v, &q) > 0 && q.at < r.at)
                seen = (q.kind == C_PARKED || q.kind == C_FREED_CODES || q.kind == C_FREED_CCS) &&
                       q.nmod == r.nmod && eq(q.mod, r.mod, r.nmod);
            if (!seen)
                n++;
            continue;
        }
        if (!p) {
            if (n >= max)
                continue;
            p = &out[n++];
            dl_memset(p, 0, sizeof *p);
            dl_memcpy(p->id, r.mod, r.nmod);
        }
        if (r.kind == C_PARKED) {
            p->bits[r.scope - 1] += r.span;
            p->fields++;
        } else if (r.kind == C_FREED_CODES)
            p->codes++;
        else
            p->ccs++;
    }
    return n;
}

int dl_store_has(const u8 *raw, u32 len, const char *id, int prefix)
{
    struct walk w;
    struct rec r;
    u32 n = 0;
    if (!id || !id[0] || check(raw, len))
        return 0;
    while (id[n])
        n++;
    walk_start(&w, raw, len);
    while (walk_next(&w, &r) > 0)
        if (prefix ? r.nmod >= n && eq(r.mod, (const u8 *)id, n) : same(r.mod, r.nmod, id))
            return 1;
    return 0;
}

s32 dl_park_forget(const u8 *raw, u32 len, const char *const *ids, int n, u8 *out)
{
    struct walk w;
    struct rec r;
    u32 at, crc;
    u16 count[NCOUNTS];
    int i, gone;
    if (check(raw, len))
        return -1;
    walk_start(&w, raw, len);
    for (i = 0; i < NCOUNTS; i++)
        count[i] = w.count[i];
    at = w.at;
    dl_memcpy(out, raw, at);             /* the head, the scopes and the IDs as they are */
    while (walk_next(&w, &r) > 0) {
        gone = 0;
        if (r.kind == C_PARKED || r.kind == C_FREED_CODES || r.kind == C_FREED_CCS)
            for (i = 0; i < n && !gone; i++)
                gone = same(r.mod, r.nmod, ids[i]);
        if (gone) {
            count[r.kind]--;
            continue;
        }
        dl_memcpy(out + at, raw + r.at, r.size);
        at += r.size;
    }
    dl_memcpy(out + at, raw + w.at, len - w.at);   /* the knob runs and pool ids, as they are */
    at += len - w.at;
    for (i = 0; i < NCOUNTS; i++)
        dl_wr16(out + 0x1a + 2 * i, count[i]);
    dl_wr32(out + 8, at);
    crc = dl_crc32_add(0xFFFFFFFF, out, 0x0c);
    crc = dl_crc32_add(crc, (const u8 *)"\0\0\0\0", 4);
    crc = ~dl_crc32_add(crc, out + 0x10, at - 0x10);
    dl_wr32(out + 0x0c, crc);
    return (s32)at;
}
