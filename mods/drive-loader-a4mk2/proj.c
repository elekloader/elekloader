/* SPDX-License-Identifier: GPL-2.0-or-later */
/* drive-loader-a4mk2 0.3 (drive-loader-ar2 0.15's): per-project mods and storage (proj.h, PROJECTS.md). This file is the pure
 * half: bytes in, bytes out. The unit's half (files, events, the prompt) is projunit.c. */
#include "proj.h"

static const char hexd[] = "0123456789abcdef";

static u32 pad4(u32 n) { return (n + 3) & ~3u; }

static u32 crc_with_zero(const u8 *p, u32 n)
{
    static const u8 z[4];
    u32 c = dl_crc32_add(0xFFFFFFFF, p, 12);
    c = dl_crc32_add(c, z, 4);
    return ~dl_crc32_add(c, p + 16, n - 16);
}

/* ---- names ------------------------------------------------------------------------------------- */
static void put_hex(char *at, u32 v, int digits)
{
    int i;
    for (i = digits - 1; i >= 0; i--, v >>= 4)
        at[i] = hexd[v & 15];
}

void pj_entry_name(char *out, int slot)
{
    const char *d = PJ_DIR "/s";
    u32 k = 0;
    while (*d)
        out[k++] = *d++;
    out[k++] = (char)('0' + slot / 100 % 10);
    out[k++] = (char)('0' + slot / 10 % 10);
    out[k++] = (char)('0' + slot % 10);
    out[k] = 0;
}

void pj_layout_name(char *out, u32 id)
{
    const char *d = PJ_DIR "/L";
    u32 k = 0;
    while (*d)
        out[k++] = *d++;
    put_hex(out + k, id, 8);
    out[k + 8] = 0;
}

/* ---- the entry ------------------------------------------------------------------------------------ */
u8 *pj_entry_encode(const struct pj_entry *e, u32 *len)
{
    u32 size = 16, i, k;
    u8 *p, *at;
    for (i = 0; i < (u32)e->n; i++)
        size += dl_strlen(e->list[i].name) + 10;
    p = dl_alloc(size);
    if (!p)
        return 0;
    dl_memcpy(p, "DLPJ", 4);
    dl_wr16(p + 4, PJ_FORMAT);
    p[6] = e->slot;
    p[7] = e->flags;
    dl_wr32(p + 8, e->layout);
    at = p + 16;
    for (i = 0; i < (u32)e->n; i++) {
        k = dl_strlen(e->list[i].name);
        dl_memcpy(at, e->list[i].name, k);
        at += k;
        *at++ = ' ';
        put_hex((char *)at, e->list[i].crc, 8);
        at += 8;
        *at++ = '\n';
    }
    dl_wr32(p + 12, crc_with_zero(p, size));
    *len = size;
    return p;
}

int pj_entry_decode(const u8 *p, u32 len, struct pj_entry *e)
{
    int n;
    dl_memset(e, 0, sizeof *e);
    if (!p || len < 16 || p[0] != 'D' || p[1] != 'L' || p[2] != 'P' || p[3] != 'J' || dl_rd16(p + 4) != PJ_FORMAT
        || p[6] >= PJ_SLOTS || p[7] & ~PJ_IMAGE || crc_with_zero(p, len) != dl_rd32(p + 12))
        return -1;
    n = dl_parse_active((const char *)p + 16, len - 16, 0);
    if (n < 0)
        return -1;
    e->slot = p[6];
    e->flags = p[7];
    e->layout = dl_rd32(p + 8);
    if (n) {
        e->list = dl_alloc((u32)n * sizeof *e->list);
        if (!e->list)
            return -1;
        dl_parse_active((const char *)p + 16, len - 16, e->list);
    }
    e->n = n;
    return 0;
}

void pj_entry_free(struct pj_entry *e)
{
    dl_free(e->list);
    e->list = 0;
    e->n = 0;
}

/* ---- the known index ------------------------------------------------------------------------------- */
#define KN_HEAD 16

/* one record's size at p (n bytes left) -> its size, 0 for a bad record */
static u32 rec_size(const u8 *p, u32 n)
{
    u32 at, i, nf;
    if (n < 16)
        return 0;
    nf = dl_rd16(p + 12);
    at = 16 + 4 * (u32)p[8];
    if (p[8] > DS_MAX_IDS || at > n)
        return 0;
    for (i = 0; i < nf; i++) {
        u32 lm, ls;
        if (at + 12 > n)
            return 0;
        lm = p[at + 8];
        ls = p[at + 9];
        if (!lm || !ls || (p[at] != 1 && p[at] != 2) || !p[at + 1] || p[at + 1] > DS_MAX_BITS
            || at + 12 + lm + ls > n)
            return 0;
        at += 12 + pad4(lm + ls);
    }
    return at <= n ? at : 0;
}

int pj_known_count(const u8 *p, u32 n)
{
    u32 at = KN_HEAD, k, c, s;
    if (!p || n < KN_HEAD || p[0] != 'D' || p[1] != 'L' || p[2] != 'K' || p[3] != 'N' || dl_rd16(p + 4) != PJ_FORMAT
        || dl_rd32(p + 8) != n || crc_with_zero(p, n) != dl_rd32(p + 12))
        return -1;
    c = dl_rd16(p + 6);
    for (k = 0; k < c; k++) {
        s = rec_size(p + at, n - at);
        if (!s)
            return -1;
        at += s;
    }
    return at == n ? (int)c : -1;
}

static u8 *known_new(u32 body, u32 count, u32 *len)
{
    u8 *p = dl_alloc(KN_HEAD + body);
    if (!p)
        return 0;
    dl_memcpy(p, "DLKN", 4);
    dl_wr16(p + 4, PJ_FORMAT);
    dl_wr16(p + 6, count);
    dl_wr32(p + 8, KN_HEAD + body);
    *len = KN_HEAD + body;
    return p;
}

static void known_seal(u8 *p, u32 len)
{
    dl_wr32(p + 12, crc_with_zero(p, len));
}

/* the layout's record (sound and kit fields, live then parked) at out (0: only its size) */
static u32 rec_of(const struct ds_state *st, u8 *out)
{
    u32 at = 16 + 4 * (st->nids > DS_MAX_IDS ? DS_MAX_IDS : st->nids), i, k, nf = 0;
    if (out) {
        dl_wr32(out, st->id);
        dl_wr32(out + 4, st->flashed_id);
        out[8] = (u8)(st->nids > DS_MAX_IDS ? DS_MAX_IDS : st->nids);
        out[9] = st->gen[0];
        out[10] = st->gen[1];
        out[14] = st->fgen[0];
        out[15] = st->fgen[1];
        for (i = 0; i < out[8]; i++)
            dl_wr32(out + 16 + 4 * i, st->ids[i]);
    }
    for (k = 0; k < 2; k++)
        for (i = 0; i < (k ? st->npk : st->nf); i++) {
            const struct ds_field *f = k ? &st->pk[i] : &st->f[i];
            u32 lm, ls;
            if (f->scope != 1 && f->scope != 2)
                continue;
            lm = dl_strlen(f->mod);
            ls = dl_strlen(f->sym);
            if (out) {
                u8 *r = out + at;
                r[0] = f->scope;
                r[1] = f->bits;
                dl_wr16(r + 2, f->off);
                dl_wr32(r + 4, f->init);
                r[8] = (u8)lm;
                r[9] = (u8)ls;
                dl_memcpy(r + 12, f->mod, lm);
                dl_memcpy(r + 12 + lm, f->sym, ls);
            }
            at += 12 + pad4(lm + ls);
            nf++;
        }
    if (out)
        dl_wr16(out + 12, nf);
    return at;
}

u8 *pj_known_drop(const u8 *index, u32 nindex, u32 id, u32 *len)
{
    int c = index ? pj_known_count(index, nindex) : 0;
    u32 at = KN_HEAD, body = 0, k, s, kept = 0;
    u8 *p, *w;
    if (c < 0)
        c = 0;                           /* a bad index starts again empty */
    for (k = 0; k < (u32)c; k++, at += s) {
        s = rec_size(index + at, nindex - at);
        if (dl_rd32(index + at) != id)
            body += s, kept++;
    }
    p = known_new(body, kept, len);
    if (!p)
        return 0;
    w = p + KN_HEAD;
    for (at = KN_HEAD, k = 0; k < (u32)c; k++, at += s) {
        s = rec_size(index + at, nindex - at);
        if (dl_rd32(index + at) != id) {
            dl_memcpy(w, index + at, s);
            w += s;
        }
    }
    known_seal(p, *len);
    return p;
}

u8 *pj_known_add(const u8 *index, u32 nindex, const u8 *lay, u32 nlay, u32 *len)
{
    struct ds_state *st = ds_decode(lay, nlay);
    u8 *base, *p;
    u32 nbase, s;
    if (!st)
        return 0;
    base = pj_known_drop(index, nindex, st->id, &nbase);
    if (!base) {
        ds_state_free(st);
        return 0;
    }
    s = rec_of(st, 0);
    p = known_new(nbase - KN_HEAD + s, dl_rd16(base + 6) + 1u, len);
    if (p) {
        dl_memcpy(p + KN_HEAD, base + KN_HEAD, nbase - KN_HEAD);
        rec_of(st, p + nbase);
        known_seal(p, *len);
    }
    dl_free(base);
    ds_state_free(st);
    return p;
}

/* ---- the converter --------------------------------------------------------------------------------- */
void pj_table_free(struct pj_table *t)
{
    u32 i;
    for (i = 0; t->l && i < t->n; i++) {
        dl_free(t->l[i].mv[0]);
        dl_free(t->l[i].mv[1]);
    }
    dl_free(t->l);
    dl_memset(t, 0, sizeof *t);
}

static int name_eq(const u8 *p, u32 n, const char *s)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (!s[i] || (u8)s[i] != p[i])
            return 0;
    return !s[n];
}

static int is_rec(const struct ds_field *f, const u8 *r)
{
    return f->scope == r[0] && f->bits == r[1] && f->init == dl_rd32(r + 4) && name_eq(r + 12, r[8], f->mod)
           && name_eq(r + 12 + r[8], r[9], f->sym);
}

/* the live layout's place of a source field (rec at r): live or parked, same scope, bits, init and
 * names; else the newest the flashed build lists (built in, or kept for it). -> its offset, or -1 */
static s32 live_place(const struct ds_state *live, const struct ds_flashed *fl, const u8 *r)
{
    u32 k, i;
    for (k = 0; k < 2; k++)
        for (i = 0; i < (k ? live->npk : live->nf); i++) {
            const struct ds_field *f = k ? &live->pk[i] : &live->f[i];
            if (is_rec(f, r))
                return (s32)f->off;
        }
    for (i = fl->nf; i-- > 0;)
        if (is_rec(&fl->f[i], r))
            return (s32)fl->f[i].off;
    return -1;
}

static u32 get_bit(const u8 *b, u32 o) { return b[o >> 3] >> (7 - (o & 7)) & 1; }
static void set_bit(u8 *b, u32 o) { b[o >> 3] |= (u8)(0x80 >> (o & 7)); }
static void clear_bit(u8 *b, u32 o) { b[o >> 3] &= (u8)~(0x80 >> (o & 7)); }

static int has_id(const u32 *ids, u32 n, u32 id)
{
    while (n--)
        if (ids[n] == id)
            return 1;
    return 0;
}

/* Are the flashed fields of sound (s 0) or kit (1) where a flashed build of generation g had them? At the live
 * build's own generation; and where that is a repack of the loader's that the build took over (docs/DRIVE-CARRY.md),
 * which moved no flashed field, at the flashed one of a layout that ran at it: one whose ID the build has, or one
 * before the live layout while that still runs at it. And so on back, by the build's IDs, over each such take-over. */
static int same_places(const u8 *index, u32 nindex, const struct ds_state *live, const struct ds_flashed *fl, u32 s, u32 g)
{
    u32 in[8], at, k, c = dl_rd16(index + 6), to = fl->gen[s];
    int more = 1;
    dl_memset(in, 0, sizeof in);         /* the flashed generations with the live build's places, found from the last back */
    in[to >> 5] |= 1u << (to & 31);
    while (more && g && !(in[g >> 5] >> (g & 31) & 1))
        for (more = 0, k = 0, at = KN_HEAD; k < c; k++, at += rec_size(index + at, nindex - at)) {
            u32 ran = index[at + 9 + s], was = index[at + 14 + s], id = dl_rd32(index + at);
            if (was && in[ran >> 5] >> (ran & 31) & 1 && !(in[was >> 5] >> (was & 31) & 1)
                && (has_id(fl->ids, fl->nids, id)
                    || (ran == to && live->gen[s] == to && has_id(live->ids, live->nids, id)))) {
                in[was >> 5] |= 1u << (was & 31);
                more = 1;
            }
        }
    return in[g >> 5] >> (g & 31) & 1;
}

/* the bits of an item of layout L that stay where they are: the flashed build's, when L was placed on the same build,
 * or on one the live build descends from (its ID is one of the build's or of the live layout's ancestors) and no
 * repack moved them since (p, L's record, has that build's generations) */
static void keep_bits(struct pj_layout *L, const u8 *p, const u8 *index, u32 nindex, const struct ds_state *live,
                      const struct ds_flashed *fl)
{
    u32 s, i, k, r, same = L->flashed == live->flashed_id;
    int older = fl->has_lay && (has_id(fl->ids, fl->nids, L->flashed) || has_id(live->ids, live->nids, L->flashed));
    for (s = 0; s < 2; s++) {
        if (!same && !(older && same_places(index, nindex, live, fl, s, p[14 + s])))
            continue;
        for (i = 0; !fl->has_lay && i < fl->used[s] && i < 8 * PJ_MASK; i++)
            set_bit(L->keep[s], i);
        for (k = 0; k < fl->nf; k++)
            for (i = 0; fl->f[k].scope == s + 1 && i < fl->f[k].bits && fl->f[k].off + i < 8 * PJ_MASK; i++)
                set_bit(L->keep[s], fl->f[k].off + i);
    }
    /* on an older build a loaded field could be where a flashed one is now */
    for (k = 0, r = 16 + 4 * (u32)L->nanc; !same && k < dl_rd16(p + 12); k++) {
        const u8 *f = p + r;
        for (i = 0; i < f[1] && dl_rd16(f + 2) + i < 8 * PJ_MASK; i++)
            clear_bit(L->keep[f[0] - 1], dl_rd16(f + 2) + i);
        r += 12 + pad4((u32)f[8] + f[9]);
    }
}

int pj_table_build(struct pj_table *t, const u8 *index, u32 nindex, const u8 *live, u32 nlive,
                   const struct ds_flashed *fl)
{
    struct ds_state *lv;
    int c = pj_known_count(index, nindex);
    u32 at = KN_HEAD, k, i, s;
    dl_memset(t, 0, sizeof *t);
    lv = ds_decode(live, nlive);
    if (c < 0 || !lv) {
        ds_state_free(lv);
        return -1;
    }
    t->l = dl_alloc((u32)(c ? c : 1) * sizeof *t->l);
    if (!t->l) {
        ds_state_free(lv);
        return -1;
    }
    for (k = 0; k < (u32)c; k++, at += s) {
        const u8 *p = index + at;
        struct pj_layout *L = &t->l[t->n++];
        u32 nf = dl_rd16(p + 12), r;
        s = rec_size(p, nindex - at);
        L->id = dl_rd32(p);
        L->flashed = dl_rd32(p + 4);
        L->nanc = p[8];
        L->gen[0] = p[9];
        L->gen[1] = p[10];
        L->moved = (p[14] && p[14] != p[9]) || (p[15] && p[15] != p[10]);
        for (i = 0; i < L->nanc; i++)
            L->anc[i] = dl_rd32(p + 16 + 4 * i);
        for (i = 0; i < 2; i++) {
            L->mv[i] = dl_alloc((nf ? nf : 1) * sizeof *L->mv[i]);
            if (!L->mv[i]) {
                ds_state_free(lv);
                pj_table_free(t);
                return -1;
            }
        }
        keep_bits(L, p, index, nindex, lv, fl);
        for (r = 16 + 4 * (u32)L->nanc, i = 0; i < nf; i++) {
            const u8 *f = p + r;
            s32 to = live_place(lv, fl, f);
            if (to >= 0) {
                struct pj_move *m = &L->mv[f[0] - 1][L->nmv[f[0] - 1]++];
                m->src = dl_rd16(f + 2);
                m->dst = (u16)to;
                m->bits = f[1];
            }
            r += 12 + pad4((u32)f[8] + f[9]);
        }
    }
    ds_state_free(lv);
    return 0;
}

int pj_table_find(const struct pj_table *t, int scope, u32 id, u32 gen)
{
    u32 k, i;
    if ((scope != 1 && scope != 2) || !id)
        return -1;
    for (k = 0; k < t->n; k++) {
        const struct pj_layout *L = &t->l[k];
        int hit = L->id == id;
        for (i = 0; !hit && i < L->nanc; i++)
            hit = L->anc[i] == id;
        if (hit && L->gen[scope - 1] == gen)
            return (int)k;
    }
    return -1;
}

int pj_convert(const struct pj_table *t, int scope, u32 id, u32 gen, u8 *bits, u8 *mask)
{
    u8 out[PJ_KIT_BYTES], wrote[PJ_KIT_BYTES];
    u32 nbytes = PJ_BYTES(scope), i, k;
    const struct pj_layout *L;
    int at = pj_table_find(t, scope, id, gen);
    if (at < 0)
        return 0;
    L = &t->l[at];
    dl_memset(out, 0, sizeof out);
    dl_memcpy(wrote, L->keep[scope - 1], nbytes);
    for (k = 0; k < L->nmv[scope - 1]; k++)  /* but where a field moves to, its own bits count */
        for (i = 0; i < L->mv[scope - 1][k].bits; i++)
            if (L->mv[scope - 1][k].dst + i < nbytes * 8)
                clear_bit(wrote, L->mv[scope - 1][k].dst + i);
    for (i = 0; i < nbytes; i++)
        out[i] = bits[i] & wrote[i];
    for (k = 0; k < L->nmv[scope - 1]; k++) {
        const struct pj_move *m = &L->mv[scope - 1][k];
        for (i = 0; i < m->bits; i++)
            if (m->src + i < nbytes * 8 && m->dst + i < nbytes * 8) {
                set_bit(wrote, m->dst + i);
                if (get_bit(bits, m->src + i))
                    set_bit(out, m->dst + i);
            }
    }
    for (i = 0; i < nbytes; i++) {
        bits[i] = out[i];
        if (mask)
            mask[i] = wrote[i];
    }
    return 1;
}

/* ---- the prompt's list ----------------------------------------------------------------------------- */
static int same_name(const char *a, const char *b) { return !dl_strcmp(a, b); }

int pj_find_line(const struct dl_choice *v, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (same_name(v[i].name, name))
            return i;
    return -1;
}

int pj_same_list(const struct dl_choice *a, int na, const struct dl_choice *b, int nb)
{
    int i, j;
    if (na != nb)
        return 0;
    for (i = 0; i < na; i++)
        if ((j = pj_find_line(b, nb, a[i].name)) < 0 || b[j].crc != a[i].crc)
            return 0;
    return 1;
}

static void put_line(struct pj_line *out, int k, int max, char sym, const char *name)
{
    const char *s = name;
    u32 i = 0;
    if (!out || k >= max)
        return;
    if (s[0] == '.' && s[1] == 'l' && s[2] == 'i' && s[3] == 'b' && s[4] == '/')
        s += 5;
    out[k].sym = sym;
    while (s[i] && i < sizeof out[k].name - 1) {
        out[k].name[i] = s[i];
        i++;
    }
    out[k].name[i] = 0;
}

int pj_diff(const struct dl_choice *want, int nwant, const struct dl_choice *run, int nrun,
            pj_have_fn have, struct pj_line *out, int max)
{
    int i, j, k = 0;
    u32 crc;
    for (i = 0; i < nwant; i++) {
        char sym;
        j = pj_find_line(run, nrun, want[i].name);
        if (j >= 0 && run[j].crc == want[i].crc)
            continue;
        if (have(want[i].name, &crc) < 0)
            sym = PJ_GONE;
        else if (crc != want[i].crc)
            sym = PJ_OTHER;
        else
            sym = j >= 0 ? PJ_VER : PJ_ON;
        put_line(out, k++, max, sym, want[i].name);
    }
    for (i = 0; i < nrun; i++)
        if (pj_find_line(want, nwant, run[i].name) < 0)
            put_line(out, k++, max, PJ_OFF, run[i].name);
    return k;
}

/* ---- FORGET DATA's new ID ------------------------------------------------------------------------ */
u8 *pj_rekey(const u8 *lay, u32 nlay, u32 *len)
{
    static const u8 tag[8] = {'E', 'L', 'K', 'F', 'O', 'R', 'G', 'T'};
    struct ds_state *st = ds_decode(lay, nlay);
    u32 old, id, c, i, salt = 0;
    u8 *p;
    if (!st)
        return 0;
    old = st->id;
    do {                                 /* a CRC of the tag, the old ID, a salt and the file: never 0,
                                          * never the old ID or one of its ancestors */
        u8 w[8];
        dl_wr32(w, old);
        dl_wr32(w + 4, salt++);
        c = dl_crc32_add(0xFFFFFFFF, tag, sizeof tag);
        c = dl_crc32_add(c, w, 8);
        id = ~dl_crc32_add(c, lay, nlay);
        c = id != 0 && id != old;
        for (i = 0; c && i < st->nids; i++)
            c = st->ids[i] != id;
    } while (!c);
    for (i = st->nids < DS_MAX_IDS ? st->nids : DS_MAX_IDS - 1; i > 0; i--)
        st->ids[i] = st->ids[i - 1];
    st->ids[0] = old;
    if (st->nids < DS_MAX_IDS)
        st->nids++;
    st->id = id;
    p = ds_encode(st, len);
    ds_state_free(st);
    return p;
}
