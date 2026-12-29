/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Drive Loader: +Drive storage, the boot allocator and /mods/.store (dstore.h). Each function
 * names the one of elekloader/drive_store.py it follows; the lists keep that file's orders, so the
 * same inputs give the same bytes. */
#include "dstore.h"

const char *const ds_what[DS_W_N] = {
    "sound", "kit", "global", "track", "pattern", "project", "extension", "cproject", "cglobal", "core_ext_fields",
    "scene-fields", "perf-fields", "step-fields", "codes", "core_lock_codes", "core_field_inits", "core_handles",
    "sample-fields", "offset",
};
static const u32 KEY_FLAG[DS_KEYS] = DS_KEY_FLAGS;

#define HEAD 0x28
#define SCOPE_REC 8
#define KIT 2                            /* the kit scope's number */
static const u8 MAGIC[4] = {'D', 'L', 'S', 'T'};
static const u8 ID_HASH[8] = {'E', 'L', 'K', 'D', 'R', 'I', 'V', 'E'};
const struct ds_knobset *ds_knobs_in;
const struct ds_poolset *ds_pools_in;
const struct ds_machset *ds_machines_in;

/* the device's CC pool in the order fields get them, and those a kit field gets none of
 * (store.DEVICES['analog-rytm-mk2']) */
static const u8 CC_POOL[] = {8, 9, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
                             65, 66, 67, 68, 69, 84, 85, 110, 111, 112, 113, 114, 115, 116, 119};
#define CC_POOL_N (sizeof CC_POOL)
static int fx_taken(u32 cc) { return cc == 84 || cc == 85; }

/* ---- names ----------------------------------------------------------------------------- */
static int keycmp(const char *am, const char *as, const char *bm, const char *bs)
{
    int c = dl_strcmp(am, bm);
    return c ? c : dl_strcmp(as, bs);
}

static int keyeq(const char *am, const char *as, const char *bm, const char *bs)
{
    return !dl_strcmp(am, bm) && !dl_strcmp(as, bs);
}

/* Python's strict UTF-8 */
static int utf8_ok(const u8 *p, u32 n)
{
    u32 i = 0;
    while (i < n) {
        u8 c = p[i];
        u32 k, need;
        u8 lo = 0x80, hi = 0xBF;
        if (c < 0x80) {
            if (!c)
                return 0;                /* a NUL: the loader's names end there */
            i++;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF)
            need = 1;
        else if (c >= 0xE0 && c <= 0xEF) {
            need = 2;
            if (c == 0xE0)
                lo = 0xA0;
            if (c == 0xED)
                hi = 0x9F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            need = 3;
            if (c == 0xF0)
                lo = 0x90;
            if (c == 0xF4)
                hi = 0x8F;
        } else {
            return 0;
        }
        if (i + need >= n)
            return 0;
        for (k = 1; k <= need; k++) {
            u8 d = p[i + k];
            if (k == 1 ? (d < lo || d > hi) : (d < 0x80 || d > 0xBF))
                return 0;
        }
        i += need + 1;
    }
    return 1;
}

static u32 pad4(u32 n) { return (n + 3) & ~3u; }

/* ---- the extension (core-ar2 0.28; store._span, _fit, ext_geometry; drive_store "where each field goes") */
#define XS(s) ((s) > DS_SCOPES && (s) <= 2 * DS_SCOPES)   /* an extension scope (7..12) */
#define CS(s) ((s) >= DS_CPROJECT)       /* a cold scope (13, 14; core-ar2 0.29) */
#define FAR(s) ((s) > DS_SCOPES)         /* either: outside the item's bytes */
#define FSC(s) ((s) >= DS_CPROJECT ? (s) + 1 : (s))   /* a scope's number in .store and the layout ID */

/* a far scope's (7..14) room, flashed bits and generation (drive_store.Base.info) */
static u32 far_room(u32 s)
{
    return XS(s) ? DS_EXT_ROOM : s == DS_CPROJECT ? DS_COLD_PROOM : DS_COLD_GROOM;
}

static u32 far_used(const struct ds_base *b, u32 s)
{
    return XS(s) ? b->xused[s - DS_SCOPES - 1] : b->cused[s - DS_CPROJECT];
}

static u32 far_gen(const struct ds_base *b, u32 s)
{
    return XS(s) ? b->xgen[s - DS_SCOPES - 1] : b->cgen[s - DS_CPROJECT];
}
/* the records a project keeps (store.DEVICES['analog-rytm-mk2']['ext']): sounds, kits, patterns; tracks a pattern */
static const u32 X_RECORDS[3] = {2 * 128 * 12 + 128 + 2 * 12, 2 * 128 + 2, 1 + 128 + 2};
#define X_TRACKS 13
#define NOWHERE 0xFFFFFFFFu

static u32 span_of(u32 bits, u32 count)
{
    u32 per;
    if (!count)
        return bits;
    per = DS_PAGE / bits;
    return (count - 1) / per * DS_PAGE + ((count - 1) % per + 1) * bits;
}

static u32 fspan(const struct ds_field *f)
{
    return f->kind == DS_KIND_BLOB || f->kind == DS_KIND_COLD ? 8 * f->more
                                                               : span_of(f->bits, f->kind == DS_KIND_ARRAY ? f->more : 0);
}

/* drive_store._wide: an extension field from bit DS_WIDE, an array or a blob; a cold blob */
static int is_wide(const struct ds_field *f)
{
    return CS(f->scope) || (XS(f->scope) && (f->off >= DS_WIDE || f->kind != DS_KIND_FIELD));
}

/* drive_store.Want.far: the scope a field goes to outside its item's bytes */
static u8 want_far(const struct ds_want *w)
{
    if (w->flags & DS_COLD)
        return w->scope == 6 ? DS_CPROJECT : DS_CGLOBAL;
    return (u8)(w->scope + DS_SCOPES);
}

/* drive_store.Want.mode: where a field may go; the core's LFO fields stay inline */
static u32 where_of(const struct ds_base *b, const struct ds_want *w)
{
    if (!b->has_ext)
        return DS_INLINE;
    if (w->count || w->bytes)
        return DS_OUTLINE;
    return w->where;
}

/* a want entry's bits in its scope (store._span) */
static u32 wspan(const struct ds_want *e)
{
    return e->bytes ? 8 * e->bytes : span_of(e->bits, e->count);
}

static u32 base_scope(u32 s) { return CS(s) ? (s == DS_CPROJECT ? 6u : 3u) : XS(s) ? s - DS_SCOPES : s; }

/* ---- the places the flashed build keeps (its layout record; drive_store.Base.listed, _homes) ---- */
/* The place it keeps for a chosen field: a freed field of the same mod, name and shape, where the field may go; of
 * several the newest. 0 for none. */
static const struct ds_field *home_of(const struct ds_base *b, const struct ds_want *x)
{
    u32 i, md, kind, more;
    if (!b->has_lay)
        return 0;
    md = where_of(b, x);
    kind = x->flags & DS_COLD ? DS_KIND_COLD : x->bytes ? DS_KIND_BLOB : x->count ? DS_KIND_ARRAY : DS_KIND_FIELD;
    more = x->bytes ? x->bytes : x->count;
    for (i = b->nlf; i-- > 0;) {
        const struct ds_field *f = &b->lf[i];
        if (f->home && f->bits == x->bits && f->kind == kind && f->more == more && f->init == x->init
            && base_scope(f->scope) == x->scope && f->mod[0] && keyeq(f->mod, f->sym, x->mod, x->sym)
            && (!x->pinned || x->pin == f->off) && (md == DS_PREFER || (md == DS_INLINE) == !FAR(f->scope))
            && (!FAR(f->scope) || b->has_ext) && (!CS(f->scope) || b->has_cold))
            return f;
    }
    return 0;
}

/* How many of the bits lo..hi of item scope s (0..5) flashed fields take: the listed ones; without the record, all
 * below the used mark */
static u32 on_listed(const struct ds_base *b, u32 s, u32 lo, u32 hi)
{
    u32 i, n = 0;
    if (!b->has_lay)
        return lo < b->used[s] ? b->used[s] - lo : 0;
    for (i = 0; i < b->nlf; i++) {
        const struct ds_field *f = &b->lf[i];
        u32 x = f->off > lo ? f->off : lo, y = f->off + f->bits < hi ? f->off + f->bits : hi;
        if (f->scope == s + 1 && x < y)
            n += y - x;
    }
    return n;
}

/* drive_store.Base.named_bits: how many bits of item scope s from low up are listed for named fields */
static u32 named_bits(const struct ds_base *b, u32 s, u32 low)
{
    u32 i, n = 0;
    for (i = 0; i < b->nlf; i++) {
        const struct ds_field *f = &b->lf[i];
        if (f->scope == s + 1 && f->mod[0] && f->off + f->bits > low)
            n += f->off + f->bits - (f->off > low ? f->off : low);
    }
    return n;
}

/* item scope s's listed spans into a, e from n on -> how many are there */
static u32 listed_spans(const struct ds_base *b, u32 s, s32 *a, s32 *e, u32 n)
{
    u32 i;
    for (i = 0; b->has_lay && i < b->nlf; i++)
        if (b->lf[i].scope == s + 1) {
            a[n] = (s32)b->lf[i].off;
            e[n++] = (s32)(b->lf[i].off + b->lf[i].bits);
        }
    return n;
}

/* where an item scope's +Drive bits start (drive_store._around): the used mark, or 0 around the listed fields */
static s32 floor_of(const struct ds_base *b, u32 s) { return b->has_lay ? 0 : (s32)b->used[s]; }

/* drive_store._pinned_scope: a pinned field's scope (1..14): "inline": true its own, false its far one,
 * "prefer" its own where its bits lie in what the flashed build leaves of the item's, else its far one */
static u8 pinned_scope(const struct ds_base *b, const struct ds_want *e)
{
    u32 md = where_of(b, e), r = b->room[e->scope - 1];
    if (md == DS_INLINE)
        return e->scope;
    if (md == DS_OUTLINE)
        return want_far(e);
    return e->bits <= r && e->pin <= r - e->bits && !on_listed(b, e->scope - 1u, e->pin, e->pin + e->bits) ? e->scope
                                                                                                          : want_far(e);
}

/* spans taken in an extension scope, kept sorted by (start, end) */
struct spans {
    u32 n;
    u32 *a, *e;
};

static void span_add(struct spans *T, u32 a, u32 e)
{
    u32 k;
    for (k = T->n; k > 0 && (T->a[k - 1] > a || (T->a[k - 1] == a && T->e[k - 1] > e)); k--) {
        T->a[k] = T->a[k - 1];
        T->e[k] = T->e[k - 1];
    }
    T->a[k] = a;
    T->e[k] = e;
    T->n++;
}

/* store._fit: the lowest bit where f lies clear of T inside room; inside one page but for a blob (on a
 * byte, across pages) and an array past a page (from a page's first bit). -> NOWHERE for none. */
static u32 fit_at(const struct spans *T, const struct ds_field *f, u32 room)
{
    u32 bits = fspan(f), at = 0, i;
    if (f->kind != DS_KIND_BLOB && f->kind != DS_KIND_COLD) {
        for (;;) {
            u32 hit = 0;
            int any = 0;
            if (bits > DS_PAGE)
                at = (at + DS_PAGE - 1) / DS_PAGE * DS_PAGE;
            else if (at / DS_PAGE != (at + bits - 1) / DS_PAGE)
                at = (at / DS_PAGE + 1) * DS_PAGE;
            for (i = 0; i < T->n; i++)
                if (at < T->e[i] && T->a[i] < at + bits && (!any || T->e[i] > hit)) {
                    hit = T->e[i];
                    any = 1;
                }
            if (!any)
                break;
            at = hit;
        }
    } else {
        for (i = 0; i < T->n; i++) {
            if (at + bits <= T->a[i])
                break;
            at = ((at > T->e[i] ? at : T->e[i]) + 7) & ~7u;
        }
    }
    return at + bits <= room ? at : NOWHERE;
}

static const struct ds_want *want_of(const struct ds_want *w, u32 n, const char *mod, const char *sym);
#define PINCLASH 0xFFFFFFFEu

/* drive_store._xpack: place fs clear of T (which holds the flashed bits and the held fields'): first those
 * with an "offset" in w (w may be 0) at it, then the others in order, each where fit_at says; T grows. -> the
 * scope's end bit (at least *end in), NOWHERE for no room, PINCLASH for a pinned field's bits taken. */
static u32 xpack(struct spans *T, struct ds_field **fs, u32 n, u32 end, u32 room, const struct ds_want *w, u32 nw)
{
    u32 i, j, at, pass;
    for (i = 0; i < T->n; i++)
        if (T->e[i] > end)
            end = T->e[i];
    for (pass = 0; pass < 2; pass++)
    for (i = 0; i < n; i++) {
        const struct ds_want *x = w ? want_of(w, nw, fs[i]->mod, fs[i]->sym) : 0;
        if ((x && x->pinned) != !pass)
            continue;
        if (!pass) {
            at = x->pin;
            if (fspan(fs[i]) > room || at > room - fspan(fs[i]))
                return PINCLASH;
            for (j = 0; j < T->n; j++)
                if (T->a[j] < at + fspan(fs[i]) && at < T->e[j])
                    return PINCLASH;
        } else if ((at = fit_at(T, fs[i], room)) == NOWHERE)
            return NOWHERE;
        fs[i]->off = at;
        fs[i]->placed = 1;
        span_add(T, at, at + fspan(fs[i]));
        if (at + fspan(fs[i]) > end)
            end = at + fspan(fs[i]);
    }
    return end;
}

/* store.ext_geometry over each extension scope's end bit (ends[0..5], xsound .. xproject): the record
 * parts' bytes, the sectors and the RAM. -> 0 where no scope has a bit (no extension). */
struct xgeo {
    u32 size[DS_SCOPES], sectors, ram;
};

static u32 x_sectors(u32 rec, u32 count)
{
    if (!rec || !count)
        return 0;
    if (rec <= DS_EXT_PAYLOAD)
        return (count + DS_EXT_PAYLOAD / rec - 1) / (DS_EXT_PAYLOAD / rec);
    return count * ((rec + DS_EXT_PAYLOAD - 1) / DS_EXT_PAYLOAD);
}

static int ext_geo(const struct ds_base *b, const u32 *ends, struct xgeo *g)
{
    u32 i, any = 0, clip, t;
    for (i = 0; i < DS_SCOPES; i++) {
        u32 nx = ends[i] > b->xused[i] ? ends[i] : b->xused[i];
        g->size[i] = (nx + 7) / 8;
        any |= g->size[i];
    }
    if (!any)
        return 0;
    /* EXT_ORDER: project, global, sound, kit, pattern, track (the size index: 5, 2, 0, 1, 4, 3) */
    g->sectors = 1 + x_sectors(g->size[5], 1) + x_sectors(g->size[2], 4) + x_sectors(g->size[0], X_RECORDS[0])
                 + x_sectors(g->size[1], X_RECORDS[1]) + x_sectors(g->size[4], X_RECORDS[2])
                 + x_sectors(g->size[3], X_RECORDS[2] * X_TRACKS);
    clip = g->size[0];
    t = g->size[1] + 12 * g->size[0];
    if (t > clip)
        clip = t;
    t = g->size[4] + X_TRACKS * g->size[3];
    if (t > clip)
        clip = t;
    /* core-ar2 packs the records tight in RAM (ext.c place, ext_ram_bytes): the records, then the sector map
     * (2 bytes a sector), each from a 16-byte boundary, then the clip, then the write runs' staging
     * (store.ext_geometry's 'ram') */
    t = g->size[5] + 4 * g->size[2] + X_RECORDS[0] * g->size[0] + X_RECORDS[1] * g->size[1]
        + X_RECORDS[2] * g->size[4] + X_RECORDS[2] * X_TRACKS * g->size[3];
    g->ram = g->sectors <= DS_EXT_SECTORS
        ? ((t + 15) & ~15u) + ((2 * g->sectors + 15) & ~15u) + ((clip + 15) & ~15u) + 512 * DS_EXT_RUN : NOWHERE;
    return 1;
}

static int keycmp(const char *am, const char *as, const char *bm, const char *bs);

/* want indices (the n with off[i] zero; off may be 0) in (mod id, symbol) order -> how many */
static u32 by_key(const struct ds_want *w, u32 n, const u8 *off, u32 *idx)
{
    u32 i, k, m = 0;
    for (i = 0; i < n; i++) {
        if (off && off[i])
            continue;
        for (k = m; k > 0 && keycmp(w[i].mod, w[i].sym, w[idx[k - 1]].mod, w[idx[k - 1]].sym) < 0; k--)
            idx[k] = idx[k - 1];
        idx[k] = i;
        m++;
    }
    return m;
}

/* drive_store._top_place, a step: n spans (a, e) taken; -> the highest bits below top clear of them that take
 * bits (below 0 too) */
static s32 top_at(const s32 *a, const s32 *e, u32 n, s32 top, s32 bits)
{
    s32 at = top - bits, hit;
    u32 j;
    int any;
    for (;;) {
        for (j = 0, any = 0, hit = 0; j < n; j++)
            if (at < e[j] && a[j] < at + bits && (!any || a[j] < hit)) {
                hit = a[j];
                any = 1;
            }
        if (!any)
            return at;
        at = hit - bits;
    }
}

/* drive_store._fresh_scopes: each field's scope (1..14) in a fresh placement, into sc[i]; x the core's
 * LFO fields (nx), which take their bits first. A field with an "offset" goes where pinned_scope says, and
 * in a scope with one the others go around it (_top_place: the "inline": true fields and the core's, then
 * the "prefer" ones while they lie above the flashed bits); need[s] is then such a scope's bits from its
 * lowest to its room, else -1. hm: the places the flashed build keeps (home_of), where those fields go; with a
 * layout record every scope's others go around the listed fields, and need[s] past the room is a field with no
 * gap. -> 0, or -1 no memory. */
static int fresh_scopes(const struct ds_base *b, const struct ds_want *w, u32 n, const u8 *off,
                        const struct ds_field *const *hm, const struct ds_want *x, u32 nx, u32 *idx, u8 *sc,
                        s32 *need)
{
    s32 free[DS_SCOPES], *a = 0, *e = 0;
    const struct ds_want **o = 0;
    u32 s, i, k, m, pins = 0;
    for (s = 0; s < DS_SCOPES; s++) {
        free[s] = (s32)b->room[s] - (s32)b->used[s];
        need[s] = -1;
    }
    for (i = 0; i < nx; i++)
        free[x[i].scope - 1] -= x[i].bits;
    for (i = 0; i < n; i++) {
        if (off && off[i])
            continue;
        if (hm[i]) {
            sc[i] = hm[i]->scope;
            continue;
        }
        if (where_of(b, &w[i]) == DS_INLINE)
            free[w[i].scope - 1] -= w[i].bits;
        if (w[i].pinned) {
            sc[i] = pinned_scope(b, &w[i]);
            pins |= !FAR(sc[i]);
        }
    }
    m = by_key(w, n, off, idx);
    pins |= b->has_lay;
    if (pins) {
        a = dl_alloc((n + nx + b->nlf + 1) * 4);
        e = dl_alloc((n + nx + b->nlf + 1) * 4);
        o = dl_alloc((n + nx + 1) * sizeof *o);
        if (!a || !e || !o) {
            dl_free(a);
            dl_free(e);
            dl_free(o);
            return -1;
        }
    }
    for (s = 0; pins && s < DS_SCOPES; s++) {
        s32 low = (s32)b->room[s], at;
        u32 nt = listed_spans(b, s, a, e, 0), nm = 0;
        for (i = 0; i < n; i++)
            if (!(off && off[i]) && !hm[i] && w[i].pinned && sc[i] == s + 1) {
                a[nt] = (s32)w[i].pin;
                e[nt++] = (s32)(w[i].pin + w[i].bits);
                if ((s32)w[i].pin < low)
                    low = (s32)w[i].pin;
            }
        if (!nt && !b->has_lay)
            continue;
        for (i = 0; i < n + nx; i++) {   /* the "inline": true fields and the core's, in key order */
            const struct ds_want *q = i < n ? &w[i] : &x[i - n];
            if (q->scope != s + 1 || (i < n && ((off && off[i]) || hm[i] || q->pinned || where_of(b, q) != DS_INLINE)))
                continue;
            for (k = nm; k > 0 && keycmp(q->mod, q->sym, o[k - 1]->mod, o[k - 1]->sym) < 0; k--)
                o[k] = o[k - 1];
            o[k] = q;
            nm++;
        }
        for (i = 0; i < nm; i++) {
            at = top_at(a, e, nt, (s32)b->room[s], o[i]->bits);
            a[nt] = at;
            e[nt++] = at + o[i]->bits;
            if (at < low)
                low = at;
        }
        for (i = 0; i < m; i++) {        /* the "prefer" ones: inline while they lie above the flashed bits */
            const struct ds_want *q = &w[idx[i]];
            if (q->scope != s + 1 || hm[idx[i]] || q->pinned || where_of(b, q) != DS_PREFER)
                continue;
            at = top_at(a, e, nt, (s32)b->room[s], q->bits);
            if (at >= floor_of(b, s)) {
                a[nt] = at;
                e[nt++] = at + q->bits;
                if (at < low)
                    low = at;
                sc[idx[i]] = q->scope;
            } else
                sc[idx[i]] = (u8)(q->scope + DS_SCOPES);
        }
        need[s] = (s32)b->room[s] - low;
    }
    for (i = 0; i < m; i++) {
        const struct ds_want *q = &w[idx[i]];
        u32 md = where_of(b, q);
        if (hm[idx[i]] || q->pinned)
            ;                            /* where the build keeps it, or where pinned_scope says */
        else if (md == DS_INLINE)
            sc[idx[i]] = q->scope;
        else if (md == DS_OUTLINE)
            sc[idx[i]] = want_far(q);
        else if (need[q->scope - 1] >= 0)
            ;                            /* around the scope's pinned fields: decided above */
        else if ((s32)q->bits <= free[q->scope - 1]) {
            sc[idx[i]] = q->scope;
            free[q->scope - 1] -= q->bits;
        } else
            sc[idx[i]] = (u8)(q->scope + DS_SCOPES);
    }
    dl_free(a);
    dl_free(e);
    dl_free(o);
    return 0;
}

static void field_of(const struct ds_want *w, struct ds_field *f)
{
    dl_memset(f, 0, sizeof *f);
    f->mod = w->mod;
    f->sym = w->sym;
    f->scope = w->scope;
    f->bits = w->bits;
    f->init = w->init;
    f->kind = w->flags & DS_COLD ? DS_KIND_COLD : w->bytes ? DS_KIND_BLOB : w->count ? DS_KIND_ARRAY : DS_KIND_FIELD;
    f->more = w->bytes ? w->bytes : w->count;
    f->key = w->key;
}

/* drive_store._with_core: does the set need the core's sample identities placed by the +Drive (a sample
 * field, and a flashed build with none of its own)? -> 1, with *x the entry */
static int with_core(const struct ds_base *b, const struct ds_want *w, u32 n, const u8 *off, struct ds_want *x)
{
    u32 i;
    if (!b->has_ext || b->fkeys[DS_KEY_SAMPLE] || !b->core)
        return 0;
    for (i = 0; i < n && !(!(off && off[i]) && w[i].key == DS_KEY_SAMPLE); i++)
        ;
    if (i == n)
        return 0;
    dl_memset(x, 0, sizeof *x);
    x->mod = b->core;
    x->sym = DS_SAMPLE_IDS;
    x->scope = 6;
    x->bits = 8;
    x->bytes = DS_SAMPLE_IDS_BYTES;
    x->where = DS_OUTLINE;
    return 1;
}

/* drive_store._ext_need: the sectors a fresh placement of the set's extension fields needs and the
 * core_ext_fields entries they take. -> 0, or -1 no memory. */
static int ext_need(const struct ds_base *b, const struct ds_want *w, u32 n, const struct ds_field *const *hm, const u8 *sc,
                    const u32 *idx, u32 m, u32 *sectors, u32 *wide, u32 *cneed)
{
    struct ds_field *fl = dl_alloc((n + 1) * sizeof *fl), **fp = dl_alloc((n + 1) * sizeof *fp);
    struct spans T;
    u32 ends[DS_SCOPES], s, i, k, nf = 0;
    struct xgeo g;
    int rc = 0;
    T.a = dl_alloc((n + 2) * 4);
    T.e = dl_alloc((n + 2) * 4);
    *sectors = *wide = 0;
    cneed[0] = cneed[1] = NOWHERE;
    if (!fl || !fp || !T.a || !T.e) {
        rc = -1;
        goto out;
    }
    for (s = 0; b->has_cold && s < 2; s++) {   /* a cold part with pinned blobs: where the packing ends */
        int pins = 0;
        for (i = 0, k = 0; i < m; i++)
            if (sc[idx[i]] == DS_CPROJECT + s && !hm[idx[i]]) {
                field_of(&w[idx[i]], &fl[k]);
                fl[k].scope = sc[idx[i]];
                fp[k] = &fl[k];
                pins |= w[idx[i]].pinned;
                k++;
            }
        if (!pins)
            continue;
        T.n = 0;
        span_add(&T, 0, b->cused[s]);
        cneed[s] = xpack(&T, fp, k, b->cused[s], 0xFFFFFFF0u, w, n) - b->cused[s];
    }
    for (i = 0; i < m; i++)
        if (XS(sc[idx[i]]) && hm[idx[i]])
            *wide += (u32)is_wide(hm[idx[i]]);   /* where the build keeps it: no room, but its entry */
        else if (XS(sc[idx[i]])) {
            field_of(&w[idx[i]], &fl[nf]);
            fl[nf].scope = sc[idx[i]];
            if (fl[nf].kind != DS_KIND_FIELD)
                (*wide)++;
            nf++;
        } else if (CS(sc[idx[i]]))       /* a cold blob's entry (core-ar2 0.29) */
            (*wide)++;
    for (s = 0; s < DS_SCOPES; s++) {
        T.n = 0;
        span_add(&T, 0, b->xused[s]);
        for (i = 0, k = 0; i < nf; i++)
            if (fl[i].scope == s + 1 + DS_SCOPES)
                fp[k++] = &fl[i];
        ends[s] = xpack(&T, fp, k, b->xused[s], DS_EXT_ROOM, w, n);
        if (ends[s] == NOWHERE || ends[s] == PINCLASH) {        /* past an extension scope's room: past the budget too */
            *sectors = b->xsectors + 1;
            goto out;
        }
    }
    *sectors = ext_geo(b, ends, &g) ? g.sectors : 0;
    for (i = 0, *wide = 0; i < nf; i++)
        if (is_wide(&fl[i]))
            (*wide)++;
    for (i = 0; i < m; i++)
        if (CS(sc[idx[i]]) || (hm[idx[i]] && is_wide(hm[idx[i]])))
            (*wide)++;
out:
    dl_free(fl);
    dl_free(fp);
    dl_free(T.a);
    dl_free(T.e);
    return rc;
}

/* ---- the core's LFO destination fields (drive_store.Base.lfo_dst, dst_fields) ------------ */
static const char *const DST_SYM[2] = {"core_lfo_dst", "core_fx_lfo_dst"};

/* Does the flashed build place the core's LFO destination field for this scope (1 sound, 2 kit)? It
 * does when one of its own fields of the scope is an LFO destination. */
static int lfo_dst(const struct ds_base *b, u32 scope)
{
    u32 i;
    for (i = 0; i < b->ncodes; i++)
        if ((dl_rd32(b->codes + 8 * i + 4) & DS_LFO_FLAG) && dl_rd32(b->codes + 8 * i) >> 28 == scope)
            return 1;
    return 0;
}

/* The core's LFO destination fields the +Drive places for w: for each scope with an "lfo" field, where
 * the core keeps the field live and the flashed build does not place it. -> how many, into x[0..1]. */
static u32 dst_fields(const struct ds_base *b, const struct ds_want *w, u32 n, struct ds_want *x)
{
    u32 s, i, k = 0;
    if (!b->live_dst || !b->core)
        return 0;
    for (s = 1; s <= 2; s++) {
        if (lfo_dst(b, s))
            continue;
        for (i = 0; i < n && !(w[i].scope == s && (w[i].flags & DS_LFO)); i++)
            ;
        if (i == n)
            continue;
        dl_memset(&x[k], 0, sizeof x[k]);
        x[k].mod = b->core;
        x[k].sym = DST_SYM[s - 1];
        x[k].scope = (u8)s;
        x[k].bits = DS_LFO_DST_BITS;
        x[k].where = DS_INLINE;
        k++;
    }
    return k;
}

/* ---- fit (drive_store.fit, _needs) ------------------------------------------------------ */
/* Does the want entry use what? Its scope (sc, 1..12) is where a fresh placement puts it. */
static int uses(const struct ds_want *e, u32 sc, u32 what)
{
    if (what < DS_SCOPES)
        return sc == what + 1;
    if (what == DS_W_EXT)
        return XS(sc);
    if (what == DS_W_CPROJECT || what == DS_W_CGLOBAL)
        return sc == (what == DS_W_CPROJECT ? DS_CPROJECT : DS_CGLOBAL);
    if (what == DS_W_FIELDS_TABLE)
        return FAR(sc);
    if (what == DS_W_SCENE || what == DS_W_PERF || what == DS_W_STEP)
        return e->key == (what == DS_W_SCENE ? DS_KEY_SCENE : what == DS_W_PERF ? DS_KEY_PERF : DS_KEY_STEP);
    if (what == DS_W_SAMPLE)
        return 0;
    if (what == DS_W_CODES || what == DS_W_CODES_TABLE)
        return (e->flags & DS_LOCK) != 0;
    if (what == DS_W_INITS_TABLE)
        return e->init != 0;
    return (e->flags & DS_HANDLE) != 0;
}

static int fit_one(const struct ds_base *b, const struct ds_want *w, u32 n, u32 nmods, const u8 *off,
                   struct ds_short *s);

/* drive_store._pin_clash: the first entry with an "offset" (w's order) whose bits are not all there for it:
 * before what the flashed build uses of its scope, past the scope's room, across a sector's payload in an
 * extension record (an array longer than one: not from a payload's first bit), or on an earlier pinned
 * entry's bits. -> 1 with *s filled (DS_W_OFFSET, need the bits that clash), 0 for none. */
static int pin_clash(const struct ds_base *b, const struct ds_want *w, u32 n, const u8 *off,
                     const struct ds_field *const *hm, struct ds_short *s)
{
    u32 i, j;
    for (i = 0; i < n; i++) {
        u8 sc;
        u32 room, lo, sp, hi, bad = 0;
        if ((off && off[i]) || hm[i] || !w[i].pinned)
            continue;
        sc = pinned_scope(b, &w[i]);
        room = FAR(sc) ? far_room(sc) : b->room[sc - 1];
        lo = w[i].pin;
        sp = wspan(&w[i]);
        if (!FAR(sc))
            bad += on_listed(b, sc - 1u, lo, lo + sp);
        else if (lo < far_used(b, sc))
            bad += far_used(b, sc) - lo;
        if (sp > room || lo > room - sp)
            bad += lo >= room ? sp : lo + sp - room;
        if (bad > sp)
            bad = sp;
        hi = lo + sp;
        if (!bad && XS(sc) && !w[i].bytes) {
            if (sp <= DS_PAGE && lo / DS_PAGE != (hi - 1) / DS_PAGE)
                bad = hi - (hi - 1) / DS_PAGE * DS_PAGE;
            else if (sp > DS_PAGE && lo % DS_PAGE)
                bad = DS_PAGE - lo % DS_PAGE;
        }
        for (j = 0; !bad && j < i; j++)
            if (!(off && off[j]) && !hm[j] && w[j].pinned && pinned_scope(b, &w[j]) == sc) {
                u32 a = w[j].pin > lo ? w[j].pin : lo, e = w[j].pin + wspan(&w[j]) < hi ? w[j].pin + wspan(&w[j]) : hi;
                if (a < e)
                    bad += e - a;
            }
        if (bad) {
            s->victim = i;
            s->what = DS_W_OFFSET;
            s->need = (s32)bad;
            s->have = 0;
            return 1;
        }
    }
    return 0;
}

/* the set and, where it needs them, the core's sample identities after it (drive_store._with_core): never a
 * victim, so a resource only they use refuses the last mod with a sample field */
int ds_fit_one(const struct ds_base *b, const struct ds_want *w, u32 n, const u8 *off, struct ds_short *s)
{
    struct ds_want x, *a;
    u8 *o;
    u32 i;
    int rc;
    if (!with_core(b, w, n, off, &x))
        return fit_one(b, w, n, n, off, s);
    a = dl_alloc((n + 1) * sizeof *a);
    o = dl_alloc(n + 1);
    if (!a || !o) {
        dl_free(a);
        dl_free(o);
        return 0;                        /* no memory: refuses nothing; allocate fails instead */
    }
    for (i = 0; i < n; i++) {
        dl_memcpy(&a[i], &w[i], sizeof a[i]);   /* not a struct copy: GCC calls memcpy for one */
        o[i] = off ? off[i] : 0;
    }
    dl_memcpy(&a[n], &x, sizeof x);
    o[n] = 0;
    rc = fit_one(b, a, n + 1, n, o, s);
    if (rc && s->victim >= n)
        for (i = n; i-- > 0;)
            if (!o[i] && w[i].key == DS_KEY_SAMPLE) {
                s->victim = i;
                break;
            }
    dl_free(a);
    dl_free(o);
    return rc;
}

static int fit_one(const struct ds_base *b, const struct ds_want *w, u32 n, u32 nmods, const u8 *off,
                   struct ds_short *s)
{
    u32 what, i, nx = 0, m, xsec = 0, xwide = 0, *idx, cneed[2] = {NOWHERE, NOWHERE};
    s32 pneed[DS_SCOPES];
    struct ds_want x[2];
    const struct ds_field **hm;
    u8 *sc;
    int rc = 0;
    if (b->live_dst) {                   /* the core's LFO fields, for the living set's "lfo" fields */
        struct ds_want *a = dl_alloc((n + 1) * sizeof *a);
        u32 k = 0;
        if (a) {
            for (i = 0; i < n; i++)
                if (!(off && off[i]))
                    dl_memcpy(&a[k++], &w[i], sizeof a[0]);
            nx = dst_fields(b, a, k, x);
            dl_free(a);
        }
        for (i = 0, k = 0; i < nx; i++)  /* one on the place the build keeps for it takes no room */
            if (!home_of(b, &x[i])) {
                if (k != i)
                    dl_memcpy(&x[k], &x[i], sizeof x[0]);
                k++;
            }
        nx = k;
    }
    sc = dl_alloc(n + 1);
    idx = dl_alloc((n + 1) * 4);
    hm = dl_alloc((n + 1) * sizeof *hm);
    if (!sc || !idx || !hm)
        goto out;                        /* no memory: refuses nothing; allocate fails instead */
    if (!b->has_ext) {                   /* an array or a blob without extension storage (drive_store._no_cv) */
        for (i = n; i-- > 0;)
            if (!(off && off[i]) && (w[i].count || w[i].bytes)) {
                s->victim = i;
                s->what = DS_W_EXT;
                s->need = 1;
                s->have = 0;
                rc = 1;
                goto out;
            }
    }
    if (!b->has_cold) {                  /* a cold blob without cold storage (drive_store._no_cv) */
        for (i = n; i-- > 0;)
            if (!(off && off[i]) && (w[i].flags & DS_COLD)) {
                s->victim = i;
                s->what = w[i].scope == 6 ? DS_W_CPROJECT : DS_W_CGLOBAL;
                s->need = 1;
                s->have = 0;
                rc = 1;
                goto out;
            }
    }
    for (i = nmods; i-- > 0;)            /* a keyed field the core keeps none of (drive_store._no_cv) */
        if (!(off && off[i]) && w[i].key && !(b->has_ext && (b->keeps >> w[i].key & 1))) {
            s->victim = i;
            s->what = w[i].key == DS_KEY_SCENE ? DS_W_SCENE : w[i].key == DS_KEY_PERF ? DS_W_PERF
                      : w[i].key == DS_KEY_STEP ? DS_W_STEP : DS_W_SAMPLE;
            s->need = 1;
            s->have = 0;
            rc = 1;
            goto out;
        }
    for (i = 0; i < n; i++)
        hm[i] = off && off[i] ? 0 : home_of(b, &w[i]);
    if (pin_clash(b, w, n, off, hm, s)) {    /* a field's "offset" not all there (drive_store._needs: first) */
        rc = 1;
        goto out;
    }
    if (fresh_scopes(b, w, n, off, hm, x, nx, idx, sc, pneed))
        goto out;
    m = by_key(w, n, off, idx);
    if (b->has_ext && ext_need(b, w, n, hm, sc, idx, m, &xsec, &xwide, cneed))
        goto out;
    for (what = 0; what < DS_W_N; what++) {
        s32 need = 0, have, sp;
        int victim = -1;
        if ((what == DS_W_EXT || what == DS_W_FIELDS_TABLE || what == DS_W_SCENE || what == DS_W_PERF
             || what == DS_W_STEP) && !b->has_ext)
            continue;
        if (what == DS_W_SAMPLE || what == DS_W_OFFSET)
            continue;
        if ((what == DS_W_CPROJECT || what == DS_W_CGLOBAL) && !b->has_cold)
            continue;
        for (i = 0; i < n; i++) {
            if ((off && off[i]) || !uses(&w[i], sc[i], what))
                continue;
            if (hm[i] && (what <= DS_W_EXT || what == DS_W_CPROJECT || what == DS_W_CGLOBAL))
                continue;                /* on the place the build keeps for it: no room of the scope */
            need += what < DS_SCOPES ? w[i].bits : what == DS_W_CPROJECT || what == DS_W_CGLOBAL ? 8 * w[i].bytes : 1;
            if (i < nmods || victim < 0)
                victim = (int)i;         /* the core's entry (i >= nmods) only alone: ds_fit_one picks a mod */
        }
        for (i = 0; i < nx; i++)
            if (what < DS_SCOPES ? x[i].scope == what + 1 : uses(&x[i], x[i].scope, what))
                need += x[i].bits;
        if (what < DS_SCOPES) {
            have = (s32)b->room[what] - (s32)b->used[what];
            if (b->has_lay) {            /* around the listed fields: short when one found no gap */
                have = (s32)(b->room[what] - on_listed(b, what, 0, b->room[what]));
                if (pneed[what] > (s32)b->room[what] && need <= have)
                    need = have + 1;
            } else if (pneed[what] >= 0) /* pinned fields: the others around them, to the lowest bit */
                need = pneed[what];
        } else if (what == DS_W_EXT) {
            need = (s32)xsec;
            have = (s32)b->xsectors;
        } else if (what == DS_W_CPROJECT || what == DS_W_CGLOBAL) {
            if (cneed[what == DS_W_CPROJECT ? 0 : 1] != NOWHERE)   /* pinned blobs: where the packing ends */
                need = (s32)cneed[what == DS_W_CPROJECT ? 0 : 1];
            have = (s32)far_room(what == DS_W_CPROJECT ? DS_CPROJECT : DS_CGLOBAL)
                   - (s32)b->cused[what == DS_W_CPROJECT ? 0 : 1];
        } else if (what == DS_W_FIELDS_TABLE) {
            need = (s32)xwide;
            have = b->spare[DS_T_FIELDS] < 0 ? 0 : b->spare[DS_T_FIELDS];
        } else if (what == DS_W_SCENE || what == DS_W_PERF || what == DS_W_STEP) {
            have = DS_MAX_KEYED - (s32)b->fkeys[what == DS_W_SCENE ? DS_KEY_SCENE : what == DS_W_PERF ? DS_KEY_PERF
                                                                                                    : DS_KEY_STEP];
        } else if (what == DS_W_CODES) {
            have = DS_LAST_CODE - DS_FIRST_CODE + 1 - (s32)b->ncodes;
        } else {
            sp = b->spare[what == DS_W_CODES_TABLE ? DS_T_CODES : what == DS_W_INITS_TABLE ? DS_T_INITS
                                                                                            : DS_T_HANDLES];
            have = sp < 0 ? 0 : sp;
            if (what == DS_W_INITS_TABLE && sp >= 0 && DS_MAX_INITS - (s32)b->inits < have)
                have = DS_MAX_INITS - (s32)b->inits;
        }
        if (need > have && victim >= 0) {
            s->victim = (u32)victim;
            s->what = what;
            s->need = need;
            s->have = have;
            rc = 1;
            goto out;
        }
    }
out:
    dl_free(sc);
    dl_free(idx);
    dl_free(hm);
    return rc;
}

/* ---- the state: /mods/.store (drive_store.fresh, encode, decode, forget) ---------------- */
static struct ds_state *fresh(const struct ds_base *b)
{
    struct ds_state *st = dl_alloc(sizeof *st);
    u32 s;
    if (!st)
        return 0;
    st->flashed_id = st->id = b->flashed_id;
    for (s = 0; s < DS_SCOPES; s++) {
        st->fgen[s] = st->gen[s] = (u8)b->gen[s];
        st->low[s] = b->room[s];
    }
    if (b->has_ext) {                    /* an extension scope's mark is its end, from the flashed bits up */
        st->ext = 1;
        for (s = 0; s < DS_SCOPES; s++) {
            st->fgen[DS_SCOPES + s] = st->gen[DS_SCOPES + s] = (u8)b->xgen[s];
            st->low[DS_SCOPES + s] = b->xused[s];
        }
    }
    if (b->has_ext && b->has_cold) {     /* a cold scope's likewise (core-ar2 0.29) */
        st->cold = 1;
        for (s = 0; s < 2; s++) {
            st->fgen[DS_CPROJECT - 1 + s] = st->gen[DS_CPROJECT - 1 + s] = (u8)b->cgen[s];
            st->low[DS_CPROJECT - 1 + s] = b->cused[s];
        }
    }
    st->next_code = DS_LAST_CODE;
    return st;
}

void ds_state_free(struct ds_state *st)
{
    if (st)
        dl_free(st->names);
    dl_free(st);
}

static u32 crc_of(const u8 *p, u32 n)
{
    static const u8 z[4];
    u32 c = 0xFFFFFFFF;
    c = dl_crc32_add(c, p, 0x0c);
    c = dl_crc32_add(c, z, 4);
    c = dl_crc32_add(c, p + 0x10, n - 0x10);
    return ~c;
}

u8 *ds_encode(const struct ds_state *st, u32 *n)
{
    const struct ds_tag *tl[4] = {st->cd, st->fcd, st->cc, st->fcc};
    u32 tn[4] = {st->ncd, st->nfcd, st->ncc, st->nfcc};
    u32 nsc = st->cold ? DS_ALL : st->ext ? 2 * DS_SCOPES : DS_SCOPES, frec = st->ext ? 20 : 12;
    u32 size = HEAD + SCOPE_REC * nsc + 4 * st->nids, i, k, at, knobbed, pooled, machined, nf = 0;
    u8 *p;
    for (k = 0; k < 2; k++)
        for (i = 0; i < (k ? st->npk : st->nf); i++) {
            const struct ds_field *f = k ? &st->pk[i] : &st->f[i];
            u32 lm = dl_strlen(f->mod), ls = dl_strlen(f->sym);
            if (!k && f->home)
                continue;                /* the flashed build keeps that place */
            nf += !k;
            if (!lm || !ls || lm > DS_NAME_MAX || ls > DS_NAME_MAX)
                return 0;
            size += frec + pad4(lm + ls);
        }
    for (k = 0; k < 4; k++)
        for (i = 0; i < tn[k]; i++) {
            u32 lm = dl_strlen(tl[k][i].mod), ls = dl_strlen(tl[k][i].sym);
            if (!lm || !ls || lm > DS_NAME_MAX || ls > DS_NAME_MAX)
                return 0;
            size += 4 + pad4(lm + ls);
        }
    pooled = st->npid || st->nfpid;   /* flags bit 0: the pool ids after the knob runs */
    machined = st->nmach || st->nfmach;   /* flags bit 1: the machine slots after those */
    knobbed = st->nkn || st->nfkn || st->next_knob || st->ext || pooled || machined;   /* format 5 always has the section */
    if (knobbed) {                       /* format 4: u16 runs, u16 freed, u32 next, then the runs */
        size += 8;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfkn : st->nkn); i++) {
                u32 lm = dl_strlen((k ? st->fkn : st->kn)[i].mod);
                if (!lm || lm > DS_NAME_MAX)
                    return 0;
                size += 8 + pad4(lm);
            }
    }
    if (pooled) {                        /* u16 ids, u16 freed, then each id */
        size += 4;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfpid : st->npid); i++) {
                const struct ds_pid *r = &(k ? st->fpid : st->pid)[i];
                u32 lp = dl_strlen(r->pool), lm = dl_strlen(r->mod);
                if (!lp || !lm || lp > DS_NAME_MAX || lm > DS_NAME_MAX)
                    return 0;
                size += 8 + pad4(lp + lm);
            }
    }
    if (machined) {                      /* u16 slots, u16 freed, then each slot */
        size += 4;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfmach : st->nmach); i++) {
                u32 lm = dl_strlen((k ? st->fmach : st->mach)[i].mod);
                if (!lm || lm > DS_NAME_MAX)
                    return 0;
                size += 4 + pad4(lm);
            }
    }
    p = dl_alloc(size);
    if (!p)
        return 0;
    dl_memcpy(p, MAGIC, 4);
    dl_wr16(p + 4, st->cold ? DS_FORMAT_COLD : st->ext ? DS_FORMAT_EXT : knobbed ? DS_FORMAT_KNOBS : DS_FORMAT);
    dl_wr16(p + 6, (pooled ? DS_FLAG_POOLS : 0) | (machined ? DS_FLAG_MACHINES : 0));
    dl_wr32(p + 8, size);
    dl_wr32(p + 0x10, st->flashed_id);
    dl_wr32(p + 0x14, st->id);
    p[0x18] = st->next_code;
    p[0x19] = (u8)st->nids;
    dl_wr16(p + 0x1a, nf);
    dl_wr16(p + 0x1c, st->npk);
    dl_wr16(p + 0x1e, st->ncd);
    dl_wr16(p + 0x20, st->nfcd);
    dl_wr16(p + 0x22, st->ncc);
    dl_wr16(p + 0x24, st->nfcc);
    at = HEAD;
    for (i = 0; i < nsc; i++, at += SCOPE_REC) {
        p[at] = st->fgen[i];
        p[at + 1] = st->gen[i];
        dl_wr16(p + at + 2, st->listed[i]);
        dl_wr32(p + at + 4, st->low[i]);
    }
    for (i = 0; i < st->nids; i++, at += 4)
        dl_wr32(p + at, st->ids[i]);
    for (k = 0; k < 2; k++)
        for (i = 0; i < (k ? st->npk : st->nf); i++) {
            const struct ds_field *f = k ? &st->pk[i] : &st->f[i];
            u32 lm = dl_strlen(f->mod), ls = dl_strlen(f->sym);
            if (!k && f->home)
                continue;
            p[at] = (u8)FSC(f->scope);
            p[at + 1] = f->bits;
            if (st->ext) {               /* format 5: the kind, the key, a 32-bit offset, the count or bytes */
                p[at + 2] = f->kind;
                p[at + 3] = f->key;
                dl_wr32(p + at + 4, f->off);
                dl_wr32(p + at + 8, f->init);
                dl_wr32(p + at + 12, f->more);
                p[at + 16] = (u8)lm;
                p[at + 17] = (u8)ls;
            } else {
                dl_wr16(p + at + 2, (u16)f->off);
                dl_wr32(p + at + 4, f->init);
                p[at + 8] = (u8)lm;
                p[at + 9] = (u8)ls;
            }
            dl_memcpy(p + at + frec, f->mod, lm);
            dl_memcpy(p + at + frec + lm, f->sym, ls);
            at += frec + pad4(lm + ls);
        }
    for (k = 0; k < 4; k++)
        for (i = 0; i < tn[k]; i++) {
            u32 lm = dl_strlen(tl[k][i].mod), ls = dl_strlen(tl[k][i].sym);
            p[at] = tl[k][i].v;
            p[at + 1] = (u8)lm;
            p[at + 2] = (u8)ls;
            dl_memcpy(p + at + 4, tl[k][i].mod, lm);
            dl_memcpy(p + at + 4 + lm, tl[k][i].sym, ls);
            at += 4 + pad4(lm + ls);
        }
    if (knobbed) {
        dl_wr16(p + at, st->nkn);
        dl_wr16(p + at + 2, st->nfkn);
        dl_wr32(p + at + 4, st->next_knob);
        at += 8;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfkn : st->nkn); i++) {
                const struct ds_knob *r = &(k ? st->fkn : st->kn)[i];
                u32 lm = dl_strlen(r->mod);
                dl_wr32(p + at, r->first);
                dl_wr16(p + at + 4, r->count);
                p[at + 6] = (u8)lm;
                dl_memcpy(p + at + 8, r->mod, lm);
                at += 8 + pad4(lm);
            }
    }
    if (pooled) {
        dl_wr16(p + at, st->npid);
        dl_wr16(p + at + 2, st->nfpid);
        at += 4;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfpid : st->npid); i++) {
                const struct ds_pid *r = &(k ? st->fpid : st->pid)[i];
                u32 lp = dl_strlen(r->pool), lm = dl_strlen(r->mod);
                dl_wr16(p + at, r->id);
                dl_wr16(p + at + 2, r->index);
                p[at + 4] = (u8)lp;
                p[at + 5] = (u8)lm;
                p[at + 6] = p[at + 7] = 0;
                dl_memcpy(p + at + 8, r->pool, lp);
                dl_memcpy(p + at + 8 + lp, r->mod, lm);
                at += 8 + pad4(lp + lm);
            }
    }
    if (machined) {
        dl_wr16(p + at, st->nmach);
        dl_wr16(p + at + 2, st->nfmach);
        at += 4;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfmach : st->nmach); i++) {
                const struct ds_mach *r = &(k ? st->fmach : st->mach)[i];
                u32 lm = dl_strlen(r->mod);
                p[at] = r->slot;
                p[at + 1] = r->index;
                p[at + 2] = r->knobs;
                p[at + 3] = (u8)lm;
                dl_memcpy(p + at + 4, r->mod, lm);
                at += 4 + pad4(lm);
            }
    }
    dl_wr32(p + 0x0c, crc_of(p, size));
    *n = size;
    return p;
}

/* names at p (lm and ls bytes) -> the arena, NUL-terminated. -> 0 when bad. */
static int names(const u8 *raw, u32 n, u32 at, u32 lm, u32 ls, char **arena, const char **m, const char **s)
{
    if (!lm || !ls || at + lm + ls > n || !utf8_ok(raw + at, lm) || !utf8_ok(raw + at + lm, ls))
        return 0;
    dl_memcpy(*arena, raw + at, lm);
    (*arena)[lm] = 0;
    *m = *arena;
    *arena += lm + 1;
    dl_memcpy(*arena, raw + at + lm, ls);
    (*arena)[ls] = 0;
    *s = *arena;
    *arena += ls + 1;
    return 1;
}

struct ds_state *ds_decode(const u8 *p, u32 n)
{
    struct ds_state *st;
    struct ds_tag *tl[4];
    u32 tn[4], i, k, at, size, fmt, nsc, frec, flags;
    char *arena;
    if (!p || n < HEAD + SCOPE_REC * DS_SCOPES || n > DS_MAX_FILE)
        return 0;
    size = dl_rd32(p + 8);
    fmt = dl_rd16(p + 4);
    if (p[0] != 'D' || p[1] != 'L' || p[2] != 'S' || p[3] != 'T'
        || (fmt != DS_FORMAT && fmt != DS_FORMAT_KNOBS && fmt != DS_FORMAT_EXT && fmt != DS_FORMAT_COLD) || size != n)
        return 0;
    nsc = fmt == DS_FORMAT_COLD ? DS_ALL : fmt == DS_FORMAT_EXT ? 2 * DS_SCOPES : DS_SCOPES;
    frec = fmt == DS_FORMAT_EXT || fmt == DS_FORMAT_COLD ? 20 : 12;
    if (n < HEAD + SCOPE_REC * nsc)
        return 0;
    flags = dl_rd16(p + 6);              /* bits 0 and 1 only, and only with the knob runs' part */
    if ((flags & ~(DS_FLAG_POOLS | DS_FLAG_MACHINES)) || (flags && fmt == DS_FORMAT))
        return 0;
    if (crc_of(p, n) != dl_rd32(p + 0x0c))
        return 0;
    st = dl_alloc(sizeof *st);
    if (!st)
        return 0;
    st->names = dl_alloc(2 * n);         /* every name with its NUL: fewer bytes than the file */
    if (!st->names)
        goto bad;
    arena = st->names;
    st->flashed_id = dl_rd32(p + 0x10);
    st->id = dl_rd32(p + 0x14);
    st->next_code = p[0x18];
    st->nids = p[0x19];
    st->nf = dl_rd16(p + 0x1a);
    st->npk = dl_rd16(p + 0x1c);
    st->ncd = dl_rd16(p + 0x1e);
    st->nfcd = dl_rd16(p + 0x20);
    st->ncc = dl_rd16(p + 0x22);
    st->nfcc = dl_rd16(p + 0x24);
    st->ext = fmt == DS_FORMAT_EXT || fmt == DS_FORMAT_COLD;
    st->cold = fmt == DS_FORMAT_COLD;
    if (st->nf > DS_MAX_FIELDS || st->npk > DS_MAX_FIELDS || st->ncd > DS_MAX_TAGS || st->nfcd > DS_MAX_TAGS
        || st->ncc > DS_MAX_TAGS || st->nfcc > DS_MAX_TAGS)
        goto bad;
    at = HEAD;
    for (i = 0; i < nsc; i++, at += SCOPE_REC) {
        st->fgen[i] = p[at];
        st->gen[i] = p[at + 1];
        st->listed[i] = dl_rd16(p + at + 2);
        st->low[i] = dl_rd32(p + at + 4);
    }
    if (at + 4 * st->nids > n)
        goto bad;
    for (i = 0; i < st->nids; i++, at += 4)
        st->ids[i] = dl_rd32(p + at);
    for (k = 0; k < 2; k++)
        for (i = 0; i < (k ? st->npk : st->nf); i++) {
            struct ds_field *f = k ? &st->pk[i] : &st->f[i];
            u32 lm, ls;
            if (at + frec > n)
                goto bad;
            /* .store's 14 and 15 are the cold scopes (13 here and 14); its 13 is no scope */
            f->scope = p[at] == DS_CPROJECT ? 0 : p[at] > DS_CPROJECT ? (u8)(p[at] - 1) : p[at];
            f->bits = p[at + 1];
            if (st->ext) {
                f->kind = p[at + 2];
                f->key = p[at + 3];
                f->off = dl_rd32(p + at + 4);
                f->init = dl_rd32(p + at + 8);
                f->more = dl_rd32(p + at + 12);
                lm = p[at + 16];
                ls = p[at + 17];
            } else {
                f->kind = DS_KIND_FIELD;
                f->off = dl_rd16(p + at + 2);
                f->init = dl_rd32(p + at + 4);
                f->more = 0;
                lm = p[at + 8];
                ls = p[at + 9];
            }
            if (!names(p, n, at + frec, lm, ls, &arena, &f->mod, &f->sym))
                goto bad;
            if (f->scope < 1 || f->scope > nsc || f->bits < 1 || f->bits > DS_MAX_BITS
                || (f->bits < 32 && f->init >> f->bits) || f->kind > DS_KIND_COLD || (f->kind != 0) != (f->more != 0)
                || (f->kind && !FAR(f->scope)) || (f->kind == DS_KIND_COLD) != CS(f->scope)
                || ((f->kind == DS_KIND_BLOB || f->kind == DS_KIND_COLD)
                    && (f->bits != 8 || f->init || f->more > DS_MAX_BLOB))
                || (f->kind == DS_KIND_ARRAY && f->more > DS_MAX_COUNT) || (f->kind == DS_KIND_COLD && f->off % 8))
                goto bad;
            /* a key needs its scope's array (a sample's blob too): drive_store.decode */
            if (f->key && (f->key >= DS_KEYS
                           || (f->key == DS_KEY_SAMPLE ? f->scope != 12 && f->scope != DS_CPROJECT
                               : f->scope != (f->key == DS_KEY_STEP ? 10 : 8))
                           || !(f->kind == DS_KIND_ARRAY
                                || (f->key == DS_KEY_SAMPLE && (f->kind == DS_KIND_BLOB || f->kind == DS_KIND_COLD)))))
                goto bad;
            /* past any room (drive_store.decode): offsets and spans stay well inside 32 bits */
            if (f->off > (FAR(f->scope) ? far_room(f->scope) : 0x10000u)
                || fspan(f) > (FAR(f->scope) ? far_room(f->scope) : 0x10000u) - f->off)
                goto bad;
            f->placed = 1;
            at += frec + pad4(lm + ls);
        }
    tl[0] = st->cd;
    tl[1] = st->fcd;
    tl[2] = st->cc;
    tl[3] = st->fcc;
    tn[0] = st->ncd;
    tn[1] = st->nfcd;
    tn[2] = st->ncc;
    tn[3] = st->nfcc;
    for (k = 0; k < 4; k++)
        for (i = 0; i < tn[k]; i++) {
            u32 lm, ls;
            if (at + 4 > n)
                goto bad;
            tl[k][i].v = p[at];
            lm = p[at + 1];
            ls = p[at + 2];
            if (!names(p, n, at + 4, lm, ls, &arena, &tl[k][i].mod, &tl[k][i].sym))
                goto bad;
            at += 4 + pad4(lm + ls);
        }
    if (fmt == DS_FORMAT_KNOBS || fmt == DS_FORMAT_EXT || fmt == DS_FORMAT_COLD) {   /* the knob runs */
        if (at + 8 > n)
            goto bad;
        st->nkn = dl_rd16(p + at);
        st->nfkn = dl_rd16(p + at + 2);
        st->next_knob = dl_rd32(p + at + 4);
        at += 8;
        if (st->nkn > DS_MAX_KNOBS || st->nfkn > DS_MAX_KNOBS || st->next_knob > DS_KNOB_TOP + 1)
            goto bad;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfkn : st->nkn); i++) {
                struct ds_knob *r = &(k ? st->fkn : st->kn)[i];
                u32 lm;
                if (at + 8 > n)
                    goto bad;
                r->first = dl_rd32(p + at);
                r->count = dl_rd16(p + at + 4);
                lm = p[at + 6];
                if (!lm || !r->count || r->first > DS_KNOB_TOP || r->first + r->count - 1 > DS_KNOB_TOP
                    || at + 8 + lm > n || !utf8_ok(p + at + 8, lm))
                    goto bad;
                dl_memcpy(arena, p + at + 8, lm);
                arena[lm] = 0;
                r->mod = arena;
                arena += lm + 1;
                at += 8 + pad4(lm);
            }
    }
    if (flags & DS_FLAG_POOLS) {         /* the pool ids (drive_store.decode) */
        if (at + 4 > n)
            goto bad;
        st->npid = dl_rd16(p + at);
        st->nfpid = dl_rd16(p + at + 2);
        at += 4;
        if (st->npid > DS_MAX_POOL_IDS || st->nfpid > DS_MAX_POOL_IDS)
            goto bad;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfpid : st->npid); i++) {
                struct ds_pid *r = &(k ? st->fpid : st->pid)[i];
                u32 lp, lm;
                if (at + 8 > n)
                    goto bad;
                r->id = dl_rd16(p + at);
                r->index = dl_rd16(p + at + 2);
                lp = p[at + 4];
                lm = p[at + 5];
                if (!names(p, n, at + 8, lp, lm, &arena, &r->pool, &r->mod))
                    goto bad;
                at += 8 + pad4(lp + lm);
            }
    }
    if (flags & DS_FLAG_MACHINES) {      /* the machine slots (drive_store.decode) */
        if (at + 4 > n)
            goto bad;
        st->nmach = dl_rd16(p + at);
        st->nfmach = dl_rd16(p + at + 2);
        at += 4;
        if (st->nmach > DS_MAX_MACHINES || st->nfmach > DS_MAX_MACHINES)
            goto bad;
        for (k = 0; k < 2; k++)
            for (i = 0; i < (k ? st->nfmach : st->nmach); i++) {
                struct ds_mach *r = &(k ? st->fmach : st->mach)[i];
                u32 lm;
                if (at + 4 > n)
                    goto bad;
                r->slot = p[at];
                r->index = p[at + 1];
                r->knobs = p[at + 2];
                lm = p[at + 3];
                if (!lm || at + 4 + lm > n || !utf8_ok(p + at + 4, lm))
                    goto bad;
                dl_memcpy(arena, p + at + 4, lm);
                arena[lm] = 0;
                r->mod = arena;
                arena += lm + 1;
                at += 4 + pad4(lm);
            }
    }
    if (at != size)
        goto bad;
    return st;
bad:
    ds_state_free(st);
    return 0;
}

static u32 drop_fields(struct ds_field *a, u32 n, const char *mod)
{
    u32 i, k = 0;
    for (i = 0; i < n; i++)
        if (dl_strcmp(a[i].mod, mod))
            a[k++] = a[i];
    return k;
}

static u32 drop_tags(struct ds_tag *a, u32 n, const char *mod)
{
    u32 i, k = 0;
    for (i = 0; i < n; i++)
        if (dl_strcmp(a[i].mod, mod))
            a[k++] = a[i];
    return k;
}

int ds_forget(struct ds_state *st, const char *mod)
{
    u32 a = st->npk, b = st->nfcd, c = st->nfcc;
    st->npk = drop_fields(st->pk, st->npk, mod);
    st->nfcd = drop_tags(st->fcd, st->nfcd, mod);
    st->nfcc = drop_tags(st->fcc, st->nfcc, mod);
    return a != st->npk || b != st->nfcd || c != st->nfcc;
}

/* ---- /mods/.units (drive_store.split_units, merge_units) ---------------------------------- */
int ds_units_split(const u8 *p, u32 n, u8 **lay, u32 *nlay, u8 **units, u32 *nunits)
{
    struct ds_state *st = ds_decode(p, n);
    u32 keep[6];
    *lay = *units = 0;
    if (!st)
        return -1;
    keep[0] = st->ncc, keep[1] = st->nfcc, keep[2] = st->nkn, keep[3] = st->nfkn, keep[4] = st->next_knob;
    st->ncc = st->nfcc = st->nkn = st->nfkn = st->next_knob = 0;
    *lay = ds_encode(st, nlay);
    st->ncc = keep[0], st->nfcc = keep[1], st->nkn = keep[2], st->nfkn = keep[3], st->next_knob = keep[4];
    keep[0] = st->nf, keep[1] = st->npk, keep[2] = st->ncd, keep[3] = st->nfcd;
    st->nf = st->npk = st->ncd = st->nfcd = 0;
    *units = ds_encode(st, nunits);
    ds_state_free(st);
    if (!*lay || !*units) {
        dl_free(*lay);
        dl_free(*units);
        *lay = *units = 0;
        return -1;
    }
    return 0;
}

u8 *ds_units_merge(const u8 *lay, u32 nlay, const u8 *units, u32 nunits, u32 *n)
{
    struct ds_state *a = lay ? ds_decode(lay, nlay) : 0, *u = units ? ds_decode(units, nunits) : 0;
    u8 *out = 0;
    u32 i;
    if (a && u) {
        a->ncc = u->ncc;
        a->nfcc = u->nfcc;
        for (i = 0; i < u->ncc; i++)
            a->cc[i] = u->cc[i];
        for (i = 0; i < u->nfcc; i++)
            a->fcc[i] = u->fcc[i];
        a->nkn = u->nkn;
        a->nfkn = u->nfkn;
        a->next_knob = u->next_knob;
        for (i = 0; i < u->nkn; i++)
            a->kn[i] = u->kn[i];
        for (i = 0; i < u->nfkn; i++)
            a->fkn[i] = u->fkn[i];
    }
    if (a || u)
        out = ds_encode(a ? a : u, n);   /* the names stay in u's arena until after this */
    ds_state_free(a);
    ds_state_free(u);
    return out;
}

/* ---- the layout ID (drive_store.layout_id) ---------------------------------------------- */
struct item { u32 scope, off; const void *p; };

/* Is a lock code one the flashed build keeps for its field? */
static int code_listed(const struct ds_base *b, const struct ds_tag *c)
{
    u32 i;
    for (i = 0; b->has_lay && i < b->nlc; i++)
        if (b->lc[i].v == c->v && keyeq(b->lc[i].mod, b->lc[i].sym, c->mod, c->sym))
            return 1;
    return 0;
}

static u32 layout_id(const struct ds_state *st, const struct ds_base *b, int *err)
{
    u32 size = 8 + 4 + DS_SCOPES + 1 + DS_SCOPES + 1 + 2, i, k, at, nf = st->nf + st->npk, nc = st->ncd + st->nfcd, id;
    const struct ds_field **fs;
    const struct ds_tag **cs;
    u8 *h, dg[32];
    int same = 1, xmoved = 0, xany = 0, cmoved = 0, cany = 0;
    *err = 0;
    for (i = 0; i < DS_SCOPES; i++) {
        if (st->gen[i] != b->gen[i])
            same = 0;
        if (b->has_ext && st->ext && st->gen[DS_SCOPES + i] != b->xgen[i])
            xmoved = 1;
    }
    for (i = 0; i < 2; i++)
        if (b->has_cold && st->cold && st->gen[DS_CPROJECT - 1 + i] != b->cgen[i])
            cmoved = 1;
    fs = dl_alloc((nf + 1) * sizeof *fs);
    cs = dl_alloc((nc + 1) * sizeof *cs);
    if (!fs || !cs) {
        dl_free(fs);
        dl_free(cs);
        *err = 1;
        return 0;
    }
    /* less what the flashed layout itself lists: fields on the places it keeps, their codes */
    for (i = 0, k = 0; i < nf; i++) {
        const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
        if (i >= st->nf || !f->home)
            fs[k++] = f;
    }
    nf = k;
    for (i = 0, k = 0; i < nc; i++) {
        const struct ds_tag *c = i < st->ncd ? &st->cd[i] : &st->fcd[i - st->ncd];
        if (!code_listed(b, c))
            cs[k++] = c;
    }
    nc = k;
    if (!nf && !nc && same && !xmoved && !cmoved) {
        dl_free(fs);
        dl_free(cs);
        return b->flashed_id;
    }
    for (i = 0; i < nf; i++) {
        const struct ds_field *f = fs[i];
        size += 16 + 2 + dl_strlen(f->mod) + dl_strlen(f->sym);
        if (XS(f->scope))
            xany = 1;
        if (CS(f->scope))
            cany = 1;
    }
    for (i = 0; i < nc; i++) {
        const struct ds_tag *c = cs[i];
        size += 3 + dl_strlen(c->mod) + dl_strlen(c->sym);
    }
    h = dl_alloc(size);
    if (!h) {
        dl_free(fs);
        dl_free(cs);
        dl_free(h);
        *err = 1;
        return 0;
    }
    /* fields then parked fields, a stable sort by (scope, offset); codes then freed codes by code */
    for (i = 0; i < nf; i++) {
        const struct ds_field *x = fs[i];
        k = i;
        while (k > 0 && (fs[k - 1]->scope > x->scope || (fs[k - 1]->scope == x->scope && fs[k - 1]->off > x->off))) {
            fs[k] = fs[k - 1];
            k--;
        }
        fs[k] = x;
    }
    for (i = 0; i < nc; i++) {
        const struct ds_tag *x = cs[i];
        k = i;
        while (k > 0 && cs[k - 1]->v > x->v) {
            cs[k] = cs[k - 1];
            k--;
        }
        cs[k] = x;
    }
    dl_memcpy(h, ID_HASH, 8);
    dl_wr32(h + 8, b->flashed_id);
    at = 12;
    for (i = 0; i < DS_SCOPES; i++)
        h[at++] = st->gen[i];
    if (st->ext && (xmoved || xany)) {   /* the extension's generations, so a state without them keeps its ID */
        h[at++] = 'X';
        for (i = 0; i < DS_SCOPES; i++)
            h[at++] = st->gen[DS_SCOPES + i];
    }
    if (st->cold && (cmoved || cany)) {  /* and the cold ones' (core-ar2 0.29) */
        h[at++] = 'C';
        h[at++] = st->gen[DS_CPROJECT - 1];
        h[at++] = st->gen[DS_CGLOBAL - 1];
    }
    for (i = 0; i < nf; i++) {
        u32 lm = dl_strlen(fs[i]->mod), ls = dl_strlen(fs[i]->sym);
        h[at] = (u8)FSC(fs[i]->scope);
        h[at + 1] = fs[i]->bits;
        if (FAR(fs[i]->scope)) {
            h[at + 2] = h[at + 3] = 0;
            dl_wr32(h + at + 4, fs[i]->off);
            dl_wr32(h + at + 8, fs[i]->init);
            dl_wr32(h + at + 12, fs[i]->more);
            at += 16;
        } else {
            dl_wr16(h + at + 2, (u16)fs[i]->off);
            dl_wr32(h + at + 4, fs[i]->init);
            at += 8;
        }
        h[at++] = (u8)lm;
        dl_memcpy(h + at, fs[i]->mod, lm);
        at += lm;
        h[at++] = (u8)ls;
        dl_memcpy(h + at, fs[i]->sym, ls);
        at += ls;
    }
    for (i = 0; i < nc; i++) {
        u32 lm = dl_strlen(cs[i]->mod), ls = dl_strlen(cs[i]->sym);
        h[at++] = cs[i]->v;
        h[at++] = (u8)lm;
        dl_memcpy(h + at, cs[i]->mod, lm);
        at += lm;
        h[at++] = (u8)ls;
        dl_memcpy(h + at, cs[i]->sym, ls);
        at += ls;
    }
    dl_sha256(h, at, dg);
    dl_free(fs);
    dl_free(cs);
    dl_free(h);
    id = dl_rd32(dg);
    return id ? id : 1;
}

/* ---- the allocator (drive_store.allocate) ----------------------------------------------- */
static u8 bump(u32 g) { return g >= 255 ? 1 : (u8)(g + 1); }

static const struct ds_want *want_of(const struct ds_want *w, u32 n, const char *mod, const char *sym)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (keyeq(w[i].mod, w[i].sym, mod, sym))
            return &w[i];
    return 0;
}

static int field_eq(const struct ds_field *a, const struct ds_field *b)
{
    return keyeq(a->mod, a->sym, b->mod, b->sym) && a->scope == b->scope && a->off == b->off
           && a->bits == b->bits && a->init == b->init && a->kind == b->kind && a->more == b->more;
}

static void remove_at(void *a, u32 size, u32 *n, u32 i)
{
    u8 *p = a;
    dl_memcpy(p + i * size, p + (i + 1) * size, (*n - i - 1) * size);   /* forward copy: safe */
    (*n)--;
}

/* the allocator's working lists */
struct work {
    struct ds_field fl[DS_MAX_FIELDS];   /* kept, then added (fields) */
    struct ds_field gone[DS_MAX_FIELDS];
    u8 back[DS_MAX_FIELDS];              /* fl[i] came back to its parked place */
    u8 kept[DS_MAX_FIELDS];
    struct ds_tag t[DS_MAX_TAGS], fr[2 * DS_MAX_TAGS];
    u32 a2[2 * DS_MAX_FIELDS + DS_MAX_LISTED], e2[2 * DS_MAX_FIELDS + DS_MAX_LISTED];
    u32 idx[DS_MAX_FIELDS], dsc[DS_MAX_FIELDS], ids[256];
    u32 sa[2 * DS_MAX_FIELDS + 2], se[2 * DS_MAX_FIELDS + 2];   /* an extension scope's spans taken */
    struct ds_field *fp[DS_MAX_FIELDS];
};

/* Do a scope's held fields (live and parked) lie in the pool, at or above the low mark, apart? */
static int held_ok(const struct ds_state *st, struct work *W, u32 s, u32 low, u32 room, u32 used)
{
    u32 i, k, n = 0, *a = W->a2, *e = W->e2;
    for (i = 0; i < st->nf + st->npk; i++) {
        const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
        u32 x, y;
        if (f->scope != s + 1)
            continue;
        x = f->off;
        y = f->off + fspan(f);
        for (k = n; k > 0 && (a[k - 1] > x || (a[k - 1] == x && e[k - 1] > y)); k--) {
            a[k] = a[k - 1];
            e[k] = e[k - 1];
        }
        a[k] = x;
        e[k] = y;
        n++;
    }
    for (i = 0; i < n; i++) {
        if (!(used <= a[i] && e[i] <= room && low <= a[i]))
            return 0;
        if (i && a[i] < e[i - 1])
            return 0;
    }
    return 1;
}


static int sorted_by_key(const struct ds_field *a, const struct ds_field *b)
{
    return keycmp(a->mod, a->sym, b->mod, b->sym) < 0;
}

/* where a placed field's chosen mod lets it go (allocate's want_f mode): the core's LFO fields inline */
static u32 mode_of(const struct ds_base *b, const struct ds_want *w, u32 n, u32 nw, const struct ds_field *f)
{
    const struct ds_want *x = want_of(w, n, f->mod, f->sym);
    return !x || ((u32)(x - w) >= nw && !x->bytes) ? DS_INLINE : where_of(b, x);
}

/* a field's want entry where it has an "offset", else 0 */
static const struct ds_want *pin_of(const struct ds_want *w, u32 n, const struct ds_field *f)
{
    const struct ds_want *x = want_of(w, n, f->mod, f->sym);
    return x && x->pinned ? x : 0;
}

/* a field's want entry's scope (1..6) */
static u32 want_scope(const struct ds_want *w, u32 n, const struct ds_field *f)
{
    const struct ds_want *x = want_of(w, n, f->mod, f->sym);
    return x ? x->scope : base_scope(f->scope);
}

/* a field (fl[i]) with a kept place to it (drive_store.allocate's go_home) -> 1, 0 for one with none */
static int go_home(const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n, u32 i)
{
    struct ds_field *f = &W->fl[i];
    const struct ds_want *x = want_of(w, n, f->mod, f->sym);
    const struct ds_field *g = x ? home_of(b, x) : 0;
    if (!g)
        return 0;
    f->scope = g->scope;
    f->off = g->off;
    f->placed = f->home = 1;
    W->back[i] = 0;
    return 1;
}

/* the fields (fl[0..nf)) of extension scope s (0..5) into W->fp in key order, those placed or not: placed
 * 1 the placed ones, 0 the others, 2 all. -> how many. */
static u32 x_fields(struct work *W, u32 nf, u32 s, int placed)
{
    u32 i, k, m = 0;
    for (i = 0; i < nf; i++) {
        struct ds_field *f = &W->fl[i];
        if (f->scope != DS_SCOPES + s + 1 || f->home || (placed < 2 && f->placed != placed))
            continue;
        for (k = m; k > 0 && sorted_by_key(f, W->fp[k - 1]); k--)
            W->fp[k] = W->fp[k - 1];
        W->fp[k] = f;
        m++;
    }
    return m;
}

/* drive_store.allocate's repack: the "inline": true fields first, then each "prefer" field of the scope
 * in key order while the bits take it, the others to the extension; then all from the room down. -> 0
 * when the true ones do not fit. */
static int repack_pins(const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n, u32 nw, u32 nf,
                       u32 s, u32 *low);

static int repack(struct ds_state *st, const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n,
                  u32 nw, u32 nf, u32 s, u8 gen, u8 *repacked)
{
    u32 i, k, at = b->room[s], m = 0, *idx = W->idx;
    s32 free = (s32)b->room[s] - (s32)b->used[s];
    int pins = 0;
    st->gen[s] = gen;
    for (i = 0, k = 0; i < st->npk; i++)
        if (st->pk[i].scope != s + 1)
            st->pk[k++] = st->pk[i];
    st->npk = k;
    for (i = 0; b->has_lay && i < nf; i++)
        if (W->fl[i].scope == s + 1)
            go_home(b, W, w, n, i);
    for (i = 0; i < nf; i++)
        if (W->fl[i].scope == s + 1 && !W->fl[i].home && mode_of(b, w, n, nw, &W->fl[i]) == DS_INLINE) {
            free -= W->fl[i].bits;
            pins |= pin_of(w, n, &W->fl[i]) != 0;
        }
    if (free < 0 && !b->has_lay)
        return 0;
    pins |= (int)b->has_lay;             /* around the listed fields */
    for (i = 0; i < nf; i++) {           /* the "prefer" fields of the scope, inline or not given one yet */
        struct ds_field *f = &W->fl[i];
        if (f->home || mode_of(b, w, n, nw, f) != DS_PREFER
            || !(f->scope == s + 1 || (!f->scope && want_scope(w, n, f) == s + 1)))
            continue;
        for (k = m; k > 0 && sorted_by_key(f, &W->fl[idx[k - 1]]); k--)
            idx[k] = idx[k - 1];
        idx[k] = i;
        m++;
        pins |= pin_of(w, n, f) != 0;
    }
    if (pins) {                          /* fields with an "offset": the others around them */
        if (!repack_pins(b, W, w, n, nw, nf, s, &at))
            return 0;
        st->low[s] = at;
        repacked[s] = 1;
        return 1;
    }
    for (i = 0; i < m; i++) {
        struct ds_field *f = &W->fl[idx[i]];
        if ((s32)f->bits <= free) {
            f->scope = (u8)(s + 1);
            free -= f->bits;
        } else {
            f->scope = (u8)(s + 1 + DS_SCOPES);
            f->off = 0;
            f->placed = 0;
        }
    }
    m = 0;
    for (i = 0; i < nf; i++) {           /* this scope's fields by (mod, sym) */
        if (W->fl[i].scope != s + 1)
            continue;
        for (k = m; k > 0 && sorted_by_key(&W->fl[i], &W->fl[idx[k - 1]]); k--)
            idx[k] = idx[k - 1];
        idx[k] = i;
        m++;
    }
    for (i = 0; i < m; i++) {
        at -= W->fl[idx[i]].bits;
        W->fl[idx[i]].off = at;
        W->fl[idx[i]].placed = 1;
    }
    st->low[s] = at;
    repacked[s] = 1;
    return 1;
}

/* repack's scope with fields that have an "offset" (drive_store.allocate's repack, _top_place): those of the
 * scope (an "inline": true one, a "prefer" one where pinned_scope says) at their bits; the other "inline": true
 * fields in key order from the top down around them, then the "prefer" ones while they lie above the flashed
 * bits; a "prefer" one with no room, or pinned elsewhere, to its extension record. -> 0 when they do not fit,
 * else 1 with *low the lowest bit. */
static int repack_pins(const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n, u32 nw, u32 nf,
                       u32 s, u32 *low)
{
    s32 *a = (s32 *)W->a2, *e = (s32 *)W->e2, lo = (s32)b->room[s], at;
    u32 i, k, j, nt = listed_spans(b, s, a, e, 0), m, pass, *idx = W->idx, room = b->room[s];
    for (i = 0; i < nf; i++) {           /* the pinned ones here */
        struct ds_field *f = &W->fl[i];
        const struct ds_want *x = pin_of(w, n, f);
        u32 md = mode_of(b, w, n, nw, f);
        if (!x || f->home || !(md == DS_INLINE ? f->scope == s + 1
                    : md == DS_PREFER && (f->scope == s + 1 || (!f->scope && want_scope(w, n, f) == s + 1))))
            continue;
        if (md == DS_PREFER && pinned_scope(b, x) != s + 1) {   /* pinned in its record */
            f->scope = (u8)(s + 1 + DS_SCOPES);
            f->off = 0;
            f->placed = 0;
            continue;
        }
        if (f->bits > room || x->pin > room - f->bits)
            return 0;
        for (j = 0; j < nt; j++)
            if (a[j] < (s32)(x->pin + f->bits) && (s32)x->pin < e[j])
                return 0;
        a[nt] = (s32)x->pin;
        e[nt++] = (s32)(x->pin + f->bits);
        f->scope = (u8)(s + 1);
        f->off = x->pin;
        f->placed = 1;
        if ((s32)x->pin < lo)
            lo = (s32)x->pin;
    }
    for (pass = 0; pass < 2; pass++) {   /* the "inline": true fields, then the "prefer" ones, each in key order */
        for (i = 0, m = 0; i < nf; i++) {
            struct ds_field *f = &W->fl[i];
            u32 md = mode_of(b, w, n, nw, f);
            if (f->home || pin_of(w, n, f) || md != (pass ? DS_PREFER : DS_INLINE)
                || !(f->scope == s + 1 || (pass && !f->scope && want_scope(w, n, f) == s + 1)))
                continue;
            for (k = m; k > 0 && sorted_by_key(f, &W->fl[idx[k - 1]]); k--)
                idx[k] = idx[k - 1];
            idx[k] = i;
            m++;
        }
        for (i = 0; i < m; i++) {
            struct ds_field *f = &W->fl[idx[i]];
            at = top_at(a, e, nt, (s32)room, f->bits);
            if (pass && at < floor_of(b, s)) {
                f->scope = (u8)(s + 1 + DS_SCOPES);
                f->off = 0;
                f->placed = 0;
                continue;
            }
            a[nt] = at;
            e[nt++] = at + f->bits;
            f->scope = (u8)(s + 1);
            f->off = (u32)at;
            f->placed = 1;
            if (at < lo)
                lo = at;
        }
    }
    if (lo < floor_of(b, s))
        return 0;
    *low = (u32)lo;
    return 1;
}

/* an extension scope's spans: its flashed bits, then the placed fields and parked fields (all when held) */
static void x_taken(const struct ds_state *st, const struct ds_base *b, struct work *W, u32 nf, u32 s, int held,
                    struct spans *T)
{
    u32 i;
    T->n = 0;
    T->a = W->sa;
    T->e = W->se;
    if (!held) {
        span_add(T, 0, far_used(b, DS_SCOPES + s + 1));
        return;
    }
    /* up to the low mark: the bits any field holds or held (a forgotten field's stay unused until a repack) */
    span_add(T, 0, st->low[DS_SCOPES + s] > far_used(b, DS_SCOPES + s + 1) ? st->low[DS_SCOPES + s]
                                                                         : far_used(b, DS_SCOPES + s + 1));
    for (i = 0; i < nf; i++)
        if (W->fl[i].scope == DS_SCOPES + s + 1 && W->fl[i].placed)
            span_add(T, W->fl[i].off, W->fl[i].off + fspan(&W->fl[i]));
    for (i = 0; i < st->npk; i++)
        if (st->pk[i].scope == DS_SCOPES + s + 1)
            span_add(T, st->pk[i].off, st->pk[i].off + fspan(&st->pk[i]));
}

/* drive_store.allocate's xrepack: an extension scope's fields again from its flashed bits, its parked
 * fields dropped. -> 0 when they do not fit. */
static int xrepack(struct ds_state *st, const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n,
                   u32 nf, u32 s, u8 gen, u8 *repacked)
{
    struct spans T;
    u32 i, k, m, end;
    st->gen[DS_SCOPES + s] = gen;
    for (i = 0, k = 0; i < st->npk; i++)
        if (st->pk[i].scope != DS_SCOPES + s + 1)
            st->pk[k++] = st->pk[i];
    st->npk = k;
    for (i = 0; b->has_lay && i < nf; i++)
        if (W->fl[i].scope == DS_SCOPES + s + 1)
            go_home(b, W, w, n, i);
    m = x_fields(W, nf, s, 2);
    x_taken(st, b, W, nf, s, 0, &T);
    end = xpack(&T, W->fp, m, far_used(b, DS_SCOPES + s + 1), far_room(DS_SCOPES + s + 1), w, n);
    if (end == NOWHERE || end == PINCLASH)
        return 0;
    st->low[DS_SCOPES + s] = end;
    repacked[DS_SCOPES + s] = 1;
    return 1;
}

/* each extension scope's end: its flashed bits and every field and parked field in it */
static void x_ends(const struct ds_state *st, const struct ds_base *b, struct work *W, u32 nf, u32 *ends)
{
    u32 s, i;
    for (s = 0; s < DS_SCOPES; s++)
        ends[s] = b->xused[s];
    for (i = 0; i < nf + st->npk; i++) {
        const struct ds_field *f = i < nf ? &W->fl[i] : &st->pk[i - nf];
        if (XS(f->scope) && f->off + fspan(f) > ends[f->scope - DS_SCOPES - 1])
            ends[f->scope - DS_SCOPES - 1] = f->off + fspan(f);
    }
}

static int in_kept(const struct work *W, u32 nkept, const char *m, const char *s)
{
    u32 i;
    for (i = 0; i < nkept; i++)
        if (keyeq(W->fl[i].mod, W->fl[i].sym, m, s))
            return 1;
    return 0;
}

/* Is a field on the place the flashed build keeps for it? */
static int at_home(const struct work *W, u32 nf, const char *m, const char *s)
{
    u32 i;
    for (i = 0; i < nf; i++)
        if (W->fl[i].home && keyeq(W->fl[i].mod, W->fl[i].sym, m, s))
            return 1;
    return 0;
}

/* _codes: each lockable field its code, top down, past the build's codes */
static int codes(struct ds_state *st, const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n,
                 u32 nkept, u32 nf)
{
    u8 flashed[256];
    s32 top = DS_FIRST_CODE - 1, nxt;
    u32 i, k, nt = 0, nfr = 0;
    dl_memset(flashed, 0, sizeof flashed);
    for (i = 0; i < b->ncodes; i++) {
        u32 c = dl_rd32(b->codes + 8 * i + 4) & 0xFF;
        flashed[c] = 1;
        if ((s32)c > top)
            top = (s32)c;
    }
    for (i = 0; i < st->nfcd; i++)
        if (!flashed[st->fcd[i].v])
            W->fr[nfr++] = st->fcd[i];
    for (i = 0; i < st->ncd; i++) {
        const struct ds_tag *c = &st->cd[i];
        const struct ds_want *x = want_of(w, n, c->mod, c->sym);
        if (flashed[c->v])
            continue;
        if (x && (x->flags & DS_LOCK) && (in_kept(W, nkept, c->mod, c->sym) || at_home(W, nf, c->mod, c->sym)))
            W->t[nt++] = *c;
        else
            W->fr[nfr++] = *c;
    }
    nxt = st->next_code;
    for (;;) {                           /* the wanted keys not coded yet, in key order */
        const struct ds_want *x = 0;
        struct ds_tag c;
        int j = -1, back = 0, home;
        s32 own, new;
        for (i = 0; i < n; i++) {
            if (!(w[i].flags & DS_LOCK))
                continue;
            for (k = 0; k < nt && !keyeq(W->t[k].mod, W->t[k].sym, w[i].mod, w[i].sym); k++)
                ;
            if (k < nt)
                continue;
            if (!x || keycmp(w[i].mod, w[i].sym, x->mod, x->sym) < 0)
                x = &w[i];
        }
        if (!x)
            break;
        for (i = 0; i < nf; i++)
            if (W->back[i] && keyeq(W->fl[i].mod, W->fl[i].sym, x->mod, x->sym))
                back = 1;
        for (i = 0; i < nfr; i++)
            if (keyeq(W->fr[i].mod, W->fr[i].sym, x->mod, x->sym))
                j = (int)i;
        c.mod = x->mod;
        c.sym = x->sym;
        /* the code the flashed build keeps for a field on its kept place, and the never-used one: with a layout
         * record the highest neither the build nor .store has or keeps */
        home = at_home(W, nf, x->mod, x->sym);
        own = -1;
        new = nxt > top ? nxt : 0;
        if (b->has_lay) {
            u8 held[256];
            dl_memcpy(held, flashed, sizeof held);
            for (i = 0; i < nt; i++)
                held[W->t[i].v] = 1;
            for (i = b->nlc; home && !back && own < 0 && i-- > 0;)
                if (keyeq(b->lc[i].mod, b->lc[i].sym, x->mod, x->sym) && !held[b->lc[i].v])
                    own = b->lc[i].v;
            for (i = 0; i < nfr; i++)
                held[W->fr[i].v] = 1;
            for (i = 0; i < b->nlc; i++)
                held[b->lc[i].v] = 1;
            for (new = nxt; new >= DS_FIRST_CODE && held[new]; new--)
                ;
            if (new < DS_FIRST_CODE)
                new = 0;
        }
        if (j >= 0 && own < 0 && (back || home)) {
            u32 q;
            c = W->fr[j];
            for (q = 0; !(keyeq(W->fr[q].mod, W->fr[q].sym, c.mod, c.sym) && W->fr[q].v == c.v); q++)
                ;
            remove_at(W->fr, sizeof W->fr[0], &nfr, q);
        } else if (own >= 0) {
            c.v = (u8)own;
        } else if (new) {
            c.v = (u8)new;
            nxt = new - 1;
        } else if (nfr) {
            c.v = W->fr[0].v;
            remove_at(W->fr, sizeof W->fr[0], &nfr, 0);
        } else {
            s32 v;
            for (v = DS_LAST_CODE; v >= DS_FIRST_CODE; v--) {
                if (flashed[v])
                    continue;
                for (k = 0; k < nt && W->t[k].v != v; k++)
                    ;
                if (k == nt)
                    break;
            }
            if (v < DS_FIRST_CODE)
                return 0;
            c.v = (u8)v;
        }
        for (i = 0, k = 0; i < nfr; i++)
            if (!keyeq(W->fr[i].mod, W->fr[i].sym, x->mod, x->sym))
                W->fr[k++] = W->fr[i];
        nfr = k;
        if (nt >= DS_MAX_TAGS)
            return 0;
        W->t[nt++] = c;
    }
    for (i = 1; i < nt; i++) {           /* by code, stable */
        struct ds_tag c = W->t[i];
        for (k = i; k > 0 && W->t[k - 1].v > c.v; k--)
            W->t[k] = W->t[k - 1];
        W->t[k] = c;
    }
    dl_memcpy(st->cd, W->t, nt * sizeof W->t[0]);
    st->ncd = nt;
    if (nfr > DS_MAX_TAGS)
        return 0;
    dl_memcpy(st->fcd, W->fr, nfr * sizeof W->fr[0]);
    st->nfcd = nfr;
    st->next_code = (u8)(nxt > DS_FIRST_CODE - 1 ? nxt : DS_FIRST_CODE - 1);
    return 1;
}

static int is_kit(const struct ds_state *st, const char *m, const char *s)
{
    u32 i;
    for (i = 0; i < st->nf; i++)
        if (base_scope(st->f[i].scope) == KIT && keyeq(st->f[i].mod, st->f[i].sym, m, s))
            return 1;
    return 0;
}

static int cc_flashed(const struct ds_base *b, u32 cc)
{
    u32 i;
    for (i = 0; i < b->nccs; i++)
        if (dl_rd32(b->ccs + 8 * i + 4) == cc)
            return 1;
    return 0;
}

/* _ccs: each field with "cc" its CC from the pool, from its end, past the build's own */
static int ccs(struct ds_state *st, const struct ds_base *b, struct work *W, const struct ds_want *w, u32 n)
{
    u8 unused[CC_POOL_N];
    u32 nun = 0, i, k, nt = 0, nfr = 0, room = b->spare[DS_T_CCS] > 0 ? (u32)b->spare[DS_T_CCS] : 0;
    for (i = 0; i < st->nfcc; i++)
        if (!cc_flashed(b, st->fcc[i].v))
            W->fr[nfr++] = st->fcc[i];
    for (i = 0; i < st->ncc; i++) {
        const struct ds_tag *c = &st->cc[i];
        const struct ds_want *x = want_of(w, n, c->mod, c->sym);
        if (cc_flashed(b, c->v))
            continue;
        if (x && (x->flags & DS_CC) && !(is_kit(st, c->mod, c->sym) && fx_taken(c->v)))
            W->t[nt++] = *c;
        else
            W->fr[nfr++] = *c;
    }
    for (i = CC_POOL_N; i-- > 0;) {      /* the pool from its end, less the build's and the held */
        u8 cc = CC_POOL[i];
        if (cc_flashed(b, cc))
            continue;
        for (k = 0; k < nt && W->t[k].v != cc; k++)
            ;
        if (k < nt)
            continue;
        for (k = 0; k < nfr && W->fr[k].v != cc; k++)
            ;
        if (k < nfr)
            continue;
        unused[nun++] = cc;
    }
    {
        /* the wanted keys without a CC, in key order: each once */
        u32 *order = W->idx, no = 0;
        for (i = 0; i < n; i++) {
            if (!(w[i].flags & DS_CC))
                continue;
            for (k = 0; k < nt && !keyeq(W->t[k].mod, W->t[k].sym, w[i].mod, w[i].sym); k++)
                ;
            if (k < nt)
                continue;
            for (k = no; k > 0 && keycmp(w[i].mod, w[i].sym, w[order[k - 1]].mod, w[order[k - 1]].sym) < 0; k--)
                order[k] = order[k - 1];
            order[k] = i;
            no++;
        }
        for (i = 0; i < no; i++) {
            const struct ds_want *x = &w[order[i]];
            int kit = is_kit(st, x->mod, x->sym), j = -1, o = -1, nw = -1;
            struct ds_tag c;
            u32 q;
            for (q = 0; q < nfr; q++) {
                int ok = !kit || !fx_taken(W->fr[q].v);
                if (ok && keyeq(W->fr[q].mod, W->fr[q].sym, x->mod, x->sym))
                    j = (int)q;
                if (ok && o < 0)
                    o = (int)q;
            }
            for (q = 0; q < nun && nw < 0; q++)
                if (!kit || !fx_taken(unused[q]))
                    nw = (int)q;
            if (nt >= room)
                continue;
            c.mod = x->mod;
            c.sym = x->sym;
            if (j >= 0) {
                c = W->fr[j];
                for (q = 0; !(keyeq(W->fr[q].mod, W->fr[q].sym, c.mod, c.sym) && W->fr[q].v == c.v); q++)
                    ;
                remove_at(W->fr, sizeof W->fr[0], &nfr, q);
            } else if (nw >= 0) {
                c.v = unused[nw];
                for (q = (u32)nw; q + 1 < nun; q++)
                    unused[q] = unused[q + 1];
                nun--;
            } else if (o >= 0) {
                c.v = W->fr[o].v;
                remove_at(W->fr, sizeof W->fr[0], &nfr, (u32)o);
            } else {
                continue;
            }
            W->t[nt++] = c;
        }
    }
    for (i = 1; i < nt; i++) {           /* by CC, stable */
        struct ds_tag c = W->t[i];
        for (k = i; k > 0 && W->t[k - 1].v > c.v; k--)
            W->t[k] = W->t[k - 1];
        W->t[k] = c;
    }
    dl_memcpy(st->cc, W->t, nt * sizeof W->t[0]);
    st->ncc = nt;
    if (nfr > DS_MAX_TAGS)
        return 0;
    dl_memcpy(st->fcc, W->fr, nfr * sizeof W->fr[0]);
    st->nfcc = nfr;
    return 1;
}

/* Is the core's LFO destination field of this scope (1 sound, 2 kit) among the placed fields? */
static int placed_dst(const struct ds_state *st, const struct ds_base *b, u32 scope)
{
    u32 i;
    if (!b->core || scope < 1 || scope > 2)
        return 0;
    for (i = 0; i < st->nf; i++)
        if (keyeq(st->f[i].mod, st->f[i].sym, b->core, DST_SYM[scope - 1]))
            return 1;
    return 0;
}

void ds_out_free(struct ds_out *o)
{
    dl_free(o->desc);
    dl_free(o->pdesc);
    dl_free(o->fents);
    dl_free(o->codes);
    dl_free(o->ccs);
    dl_free(o->inits);
    dl_free(o->handles);
    dl_free(o->bytes);
    dl_memset(o, 0, sizeof *o);
}

static void add_id(u32 *list, u32 *n, u32 max, u32 id, u32 self)
{
    u32 i;
    if (!id || id == self || *n >= max)
        return;
    for (i = 0; i < *n; i++)
        if (list[i] == id)
            return;
    list[(*n)++] = id;
}

static int allocate(const struct ds_base *b, const u8 *prev, u32 nprev, const struct ds_want *w, u32 n,
                    u32 nw, struct ds_out *out);

/* The chosen set and the core's LFO destination fields it needs, placed together (drive_store.allocate's
 * want_f); out->desc covers the set's n entries, out->lfo_dst the core's. */
int ds_allocate(const struct ds_base *b, const u8 *prev, u32 nprev, const struct ds_want *w, u32 n,
                struct ds_out *out)
{
    struct ds_want *a;
    u32 nx, ns, i;
    int rc;
    dl_memset(out, 0, sizeof *out);
    if (n > DS_MAX_FIELDS)
        return -2;
    a = dl_alloc((n + 3) * sizeof *a);
    if (!a)
        return -1;
    for (i = 0; i < n; i++)
        dl_memcpy(&a[i], &w[i], sizeof a[i]);   /* not a struct copy: GCC calls memcpy for one */
    nx = dst_fields(b, w, n, a + n);
    ns = with_core(b, w, n, 0, a + n + nx);
    rc = allocate(b, prev, nprev, a, n + nx + ns, n, out);
    if (!rc)
        for (i = 0; i < nx; i++)
            out->lfo_dst[a[n + i].scope - 1] = out->desc[n + i];
    if (!rc && ns)
        out->sample_ids = out->desc[n + nx];
    dl_free(a);
    return rc;
}

/* Did the flashed build take the places of this .store, or of an earlier one of the same flashed build's? It then
 * knows a live ID newer than that build's own (drive_store._took_over; its IDs come newest first). */
static int took_over(const struct ds_base *b, const struct ds_state *st)
{
    u32 i, k, id;
    int live = 0;
    for (i = 0; i <= b->nanc; i++) {
        id = i ? b->anc[i - 1] : b->flashed_id;
        if (id == st->flashed_id)
            return live;
        for (k = 0; k < st->nids; k++)
            live |= st->ids[k] == id;
        live |= st->id == id;
    }
    for (i = 0; i <= b->nanc; i++)
        if ((i ? b->anc[i - 1] : b->flashed_id) == st->id)
            return 1;
    return 0;
}

/* n entries of w, the first nw the chosen set's (ds_fit_one's input), the rest the core's */
static int allocate(const struct ds_base *b, const u8 *prev, u32 nprev, const struct ds_want *w, u32 n,
                    u32 nw, struct ds_out *out)
{
    struct ds_state *st = 0;
    struct work *W = 0;
    struct ds_short sh;
    u8 has_to[DS_ALL], gen_to[DS_ALL], repacked[DS_ALL];
    u32 took[DS_SCOPES];                 /* the bits of .store's fields the flashed build lists now, by item scope */
    u32 i, k, s, nf = 0, nkept, ngone = 0, old_id, slot;
    u32 nsc = b->has_ext && b->has_cold ? DS_ALL : b->has_ext ? 2 * DS_SCOPES : DS_SCOPES;
    int err, rc = -2, taken;

    if (n > DS_MAX_FIELDS || ds_fit_one(b, w, nw, 0, &sh))
        return -2;
    for (i = 0; i < n; i++)              /* a symbol declared twice (the link refuses it first) */
        for (k = 0; k < i; k++)
            if (!dl_strcmp(w[i].sym, w[k].sym))
                return -2;
    st = prev ? ds_decode(prev, nprev) : 0;
    if (!st)
        st = fresh(b);
    W = dl_alloc(sizeof *W);
    if (!st || !W) {
        rc = -1;
        goto done;
    }
    old_id = st->id;
    if (b->has_ext && b->has_cold && !st->cold) {   /* the cold scopes likewise (core-ar2 0.29) */
        st->cold = 1;
        for (s = 0; s < 2; s++) {
            st->fgen[DS_CPROJECT - 1 + s] = st->gen[DS_CPROJECT - 1 + s] = (u8)b->cgen[s];
            st->low[DS_CPROJECT - 1 + s] = b->cused[s];
        }
    } else if (!(b->has_ext && b->has_cold) && st->cold) {   /* a flashed build without cold storage */
        for (i = 0, k = 0; i < st->nf; i++)
            if (!CS(st->f[i].scope))
                st->f[k++] = st->f[i];
        st->nf = k;
        for (i = 0, k = 0; i < st->npk; i++)
            if (!CS(st->pk[i].scope))
                st->pk[k++] = st->pk[i];
        st->npk = k;
        st->cold = 0;
    }
    if (b->has_ext && !st->ext) {        /* a state from before the extension: its scopes start empty */
        st->ext = 1;
        for (s = 0; s < DS_SCOPES; s++) {
            st->fgen[DS_SCOPES + s] = st->gen[DS_SCOPES + s] = (u8)b->xgen[s];
            st->low[DS_SCOPES + s] = b->xused[s];
        }
    } else if (!b->has_ext && st->ext) { /* a flashed build without the extension: its fields go */
        for (i = 0, k = 0; i < st->nf; i++)
            if (!XS(st->f[i].scope))
                st->f[k++] = st->f[i];
        st->nf = k;
        for (i = 0, k = 0; i < st->npk; i++)
            if (!XS(st->pk[i].scope))
                st->pk[k++] = st->pk[i];
        st->npk = k;
        st->ext = 0;
    }

    /* a field on a place the flashed build lists now: the build keeps it, and home_of gives it back */
    dl_memset(took, 0, sizeof took);
    for (k = 0; b->has_lay && k < 2; k++) {
        struct ds_field *a = k ? st->pk : st->f;
        u32 m = k ? st->npk : st->nf, q = 0, j;
        for (i = 0; i < m; i++) {
            for (j = 0; j < b->nlf && !field_eq(&b->lf[j], &a[i]); j++)
                ;
            if (j == b->nlf) {
                if (q != i)
                    dl_memcpy(&a[q], &a[i], sizeof a[0]);
                q++;
            } else if (!FAR(a[i].scope) && a[i].off + a[i].bits > st->low[a[i].scope - 1])
                took[a[i].scope - 1] += a[i].bits;
        }
        if (k)
            st->npk = q;
        else
            st->nf = q;
    }

    /* what the flashed build changed under the +Drive. No repack: the live generation, in a build that took the
     * +Drive's places (drive_store.carry), and generation 1 of an extension or a cold scope in which the build has
     * nothing, given to them all with its first such field. That scope then stays at the +Drive's generation, but for
     * generation 0 only until the build has a field in it */
    taken = took_over(b, st);
    for (s = 0; s < nsc; s++) {
        u32 room = FAR(s + 1) ? far_room(s + 1) : b->room[s], used = FAR(s + 1) ? far_used(b, s + 1) : b->used[s];
        u32 gen = FAR(s + 1) ? far_gen(b, s + 1) : b->gen[s];
        int ok = FAR(s + 1) ? held_ok(st, W, s, used, room, used)
                           : held_ok(st, W, s, st->low[s], room, used) && used <= st->low[s] && st->low[s] <= room;
        if (b->has_lay && !FAR(s + 1)) { /* clear of the listed fields, none of which is on bits given out here */
            ok = held_ok(st, W, s, st->low[s], room, 0) && st->low[s] <= room
                 && named_bits(b, s, st->low[s]) <= took[s] + st->listed[s];
            for (i = 0; ok && i < st->nf + st->npk; i++) {
                const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
                if (f->scope == s + 1 && on_listed(b, s, f->off, f->off + f->bits))
                    ok = 0;
            }
        }
        has_to[s] = repacked[s] = 0;
        if (st->fgen[s] != gen && !(taken && st->gen[s] == gen)
            && !(FAR(s + 1) && !st->fgen[s] && gen == 1 && !used && st->low[s])) {
            has_to[s] = 1;
            gen_to[s] = st->gen[s] == st->fgen[s] ? (u8)gen : bump(st->gen[s]);
        } else if (!ok || (FAR(s + 1) && used && gen && !st->gen[s])) {
            has_to[s] = 1;
            gen_to[s] = bump(st->gen[s]);
        }
        st->fgen[s] = (u8)gen;
    }
    for (; s < DS_ALL; s++)
        has_to[s] = repacked[s] = 0;
    /* kept and gone: a field stays as it was while its mod declares it so and its "inline" lets it */
    for (i = 0; i < st->nf; i++) {
        const struct ds_field *f = &st->f[i];
        const struct ds_want *x = want_of(w, n, f->mod, f->sym);
        u32 md = x ? ((u32)(x - w) >= nw && !x->bytes ? DS_INLINE : where_of(b, x)) : 0;
        if (x && x->scope == base_scope(f->scope) && x->bits == f->bits && x->init == f->init
            && x->count == (f->kind == DS_KIND_ARRAY ? f->more : 0) && x->bytes == (f->kind >= DS_KIND_BLOB ? f->more : 0)
            && !CS(f->scope) == !CS(want_far(x)) && (!x->pinned || x->pin == f->off)
            && (md == DS_PREFER || (md == DS_INLINE) == !FAR(f->scope))) {
            dl_memcpy(&W->fl[nf], f, sizeof *f);
            W->fl[nf++].key = x->key;    /* a key is not part of the shape: the bits and data stay */
        } else
            dl_memcpy(&W->gone[ngone++], f, sizeof *f);
    }
    nkept = nf;
    for (i = 0; i < nf; i++)
        W->kept[i] = 1;
    /* added, in key order, not given a scope yet */
    for (i = 0; i < n; i++) {
        struct ds_field f;
        if (in_kept(W, nkept, w[i].mod, w[i].sym))
            continue;
        field_of(&w[i], &f);
        f.scope = 0;
        for (k = nf; k > nkept && sorted_by_key(&f, &W->fl[k - 1]); k--)
            W->fl[k] = W->fl[k - 1];
        W->fl[k] = f;
        nf++;
    }
    for (i = nkept; i < nf; i++)
        W->back[i] = W->kept[i] = 0;
    /* a parked field back with the same shape, where it may stay, takes its old place */
    for (i = nkept; i < nf; i++) {
        struct ds_field *f = &W->fl[i];
        const struct ds_want *x = want_of(w, n, f->mod, f->sym);
        u32 md = (u32)(x - w) >= nw && !x->bytes ? DS_INLINE : where_of(b, x);
        int j = -1;
        for (k = 0; k < st->npk; k++) {
            const struct ds_field *g = &st->pk[k];
            if (keyeq(g->mod, g->sym, f->mod, f->sym) && base_scope(g->scope) == x->scope && g->bits == f->bits
                && g->init == f->init && g->kind == f->kind && g->more == f->more
                && !CS(g->scope) == !CS(want_far(x)) && (!x->pinned || x->pin == g->off)
                && (md == DS_PREFER || (md == DS_INLINE) == !FAR(g->scope)))
                j = (int)k;
        }
        if (j >= 0 && !has_to[st->pk[j].scope - 1]) {
            struct ds_field g; dl_memcpy(&g, &st->pk[j], sizeof g);
            f->scope = g.scope;
            f->off = g.off;
            f->placed = 1;
            for (k = 0; !field_eq(&st->pk[k], &g); k++)
                ;
            remove_at(st->pk, sizeof st->pk[0], &st->npk, k);
            W->back[i] = 1;
        } else
            go_home(b, W, w, n, i);      /* else to the place the flashed build keeps for it */
    }
    /* a field no chosen mod declares as it was is parked */
    for (i = 0; i < ngone; i++) {
        u32 q = 0;
        for (k = 0; k < st->npk; k++)
            if (!keyeq(st->pk[k].mod, st->pk[k].sym, W->gone[i].mod, W->gone[i].sym))
                st->pk[q++] = st->pk[k];
        st->npk = q;
        if (st->npk >= DS_MAX_FIELDS) {
            rc = -2;
            goto done;
        }
        st->pk[st->npk++] = W->gone[i];
    }
    /* where a new field goes, but for "prefer" ones (below) */
    for (i = nkept; i < nf; i++) {
        struct ds_field *f = &W->fl[i];
        u32 md = mode_of(b, w, n, nw, f);
        if (!f->scope && pin_of(w, n, f))    /* pinned: as fit saw it */
            f->scope = pinned_scope(b, pin_of(w, n, f));
        else if (!f->scope && md == DS_INLINE)
            f->scope = (u8)want_scope(w, n, f);
        else if (!f->scope && md == DS_OUTLINE)
            f->scope = want_far(want_of(w, n, f->mod, f->sym));
    }
    for (s = 0; s < DS_SCOPES; s++) {
        s32 avail;
        if (has_to[s]) {
            if (!repack(st, b, W, w, n, nw, nf, s, gen_to[s], repacked))
                goto done;
            continue;
        }
        for (i = nkept, k = 0; i < nf; i++)
            if (b->has_lay ? !W->fl[i].placed && (W->fl[i].scope ? W->fl[i].scope == s + 1
                                                                 : want_scope(w, n, &W->fl[i]) == s + 1)
                           : W->fl[i].scope == s + 1 && !W->fl[i].placed && pin_of(w, n, &W->fl[i]) != 0)
                k++;
        if (b->has_lay && !k)            /* nothing new here */
            continue;
        if (k) {
            /* new fields with an "offset": each at its bits, in the scope's never-used bits (below the low mark:
             * no field holds or held them), the other new fields around them below the mark (_top_place); else
             * the scope is repacked */
            s32 *a = (s32 *)W->a2, *e = (s32 *)W->e2, *to = (s32 *)W->idx, lo = (s32)st->low[s], at;
            u32 nt = listed_spans(b, s, a, e, 0), q, pass, low0 = st->low[s];
            int bad = 0;
            for (i = nkept; i < nf && !bad; i++) {
                const struct ds_field *f = &W->fl[i];
                const struct ds_want *x = pin_of(w, n, f);
                if (f->scope != s + 1 || f->placed || !x)
                    continue;
                if ((s32)x->pin < floor_of(b, s) || f->bits > low0 || x->pin > low0 - f->bits)
                    bad = 1;
                for (q = 0; q < nt && !bad; q++)
                    if (a[q] < (s32)(x->pin + f->bits) && (s32)x->pin < e[q])
                        bad = 1;
                a[nt] = to[i] = (s32)x->pin;
                e[nt++] = (s32)(x->pin + f->bits);
                if ((s32)x->pin < lo)
                    lo = (s32)x->pin;
            }
            for (pass = 0; pass < 2 && !bad; pass++)   /* the scope's new fields, then the new "prefer" ones */
                for (i = nkept; i < nf; i++) {
                    const struct ds_field *f = &W->fl[i];
                    if (pass ? f->scope || want_scope(w, n, f) != s + 1
                             : f->scope != s + 1 || f->placed || pin_of(w, n, f))
                        continue;
                    at = top_at(a, e, nt, (s32)low0, f->bits);
                    to[i] = at;
                    if (pass && at < floor_of(b, s))
                        continue;
                    a[nt] = at;
                    e[nt++] = at + f->bits;
                    if (at < lo)
                        lo = at;
                }
            if (bad || lo < floor_of(b, s)) {
                if (!repack(st, b, W, w, n, nw, nf, s, bump(st->gen[s]), repacked))
                    goto done;
                continue;
            }
            for (i = nkept; i < nf; i++) {
                struct ds_field *f = &W->fl[i];
                if (f->scope == s + 1 && !f->placed) {
                    f->off = (u32)to[i];
                    f->placed = 1;
                } else if (!f->scope && want_scope(w, n, f) == s + 1) {
                    if (to[i] >= floor_of(b, s)) {
                        f->scope = (u8)(s + 1);
                        f->off = (u32)to[i];
                        f->placed = 1;
                    } else
                        f->scope = (u8)(s + 1 + DS_SCOPES);
                }
            }
            st->low[s] = (u32)lo;
            continue;
        }
        avail = (s32)st->low[s] - (s32)b->used[s];
        for (i = nkept; i < nf; i++)
            if (W->fl[i].scope == s + 1 && !W->fl[i].placed)
                avail -= W->fl[i].bits;
        if (avail < 0) {
            if (!repack(st, b, W, w, n, nw, nf, s, bump(st->gen[s]), repacked))
                goto done;
            continue;
        }
        for (i = nkept; i < nf; i++) {   /* "prefer": inline while the never-used bits last */
            struct ds_field *f = &W->fl[i];
            if (f->scope || want_scope(w, n, f) != s + 1)
                continue;
            if ((s32)f->bits <= avail) {
                f->scope = (u8)(s + 1);
                avail -= f->bits;
            } else {
                f->scope = (u8)(s + 1 + DS_SCOPES);
            }
        }
        for (i = nkept; i < nf; i++)
            if (W->fl[i].scope == s + 1 && !W->fl[i].placed) {
                st->low[s] -= W->fl[i].bits;
                W->fl[i].off = st->low[s];
                W->fl[i].placed = 1;
            }
    }
    for (i = 0; i < nf; i++)             /* "prefer" without extension storage: inline (where_of says) */
        if (!W->fl[i].scope)
            goto done;
    if (b->has_ext) {
        u32 ends[DS_SCOPES], room, wide = 0, pw = 0, drop;
        struct xgeo g;
        for (s = 0; s < nsc - DS_SCOPES; s++) {   /* the extension's scopes, then (core-ar2 0.29) the cold ones */
            struct spans T;
            u32 m, end;
            if (has_to[DS_SCOPES + s]) {
                if (!xrepack(st, b, W, w, n, nf, s, gen_to[DS_SCOPES + s], repacked))
                    goto done;
                continue;
            }
            m = x_fields(W, nf, s, 0);
            x_taken(st, b, W, nf, s, 1, &T);
            end = xpack(&T, W->fp, m, far_used(b, DS_SCOPES + s + 1), far_room(DS_SCOPES + s + 1), w, n);
            if (end == PINCLASH) {       /* a pinned field on bits another holds or held: packed again */
                for (i = 0; i < m; i++)
                    W->fp[i]->placed = 0;
                if (!xrepack(st, b, W, w, n, nf, s, bump(st->gen[DS_SCOPES + s]), repacked))
                    goto done;
                continue;
            }
            if (end == NOWHERE)
                goto done;
            if (end > st->low[DS_SCOPES + s])
                st->low[DS_SCOPES + s] = end;
        }
        x_ends(st, b, W, nf, ends);
        if (ext_geo(b, ends, &g) && g.sectors > b->xsectors) {
            /* parked fields and gaps: pack each extension scope that has them again */
            for (s = 0; s < DS_SCOPES; s++) {
                int any = 0;
                if (repacked[DS_SCOPES + s])
                    continue;
                for (i = 0; i < nf; i++)
                    if (W->fl[i].scope == DS_SCOPES + s + 1)
                        any = 1;
                for (i = 0; i < st->npk; i++)
                    if (st->pk[i].scope == DS_SCOPES + s + 1)
                        any = 1;
                if (any && !xrepack(st, b, W, w, n, nf, s, bump(st->gen[DS_SCOPES + s]), repacked))
                    goto done;
            }
            x_ends(st, b, W, nf, ends);
            if (ext_geo(b, ends, &g) && g.sectors > b->xsectors)
                goto done;
        }
        room = b->spare[DS_T_FIELDS] > 0 ? (u32)b->spare[DS_T_FIELDS] : 0;
        for (i = 0; i < nf; i++)
            if (is_wide(&W->fl[i]))
                wide++;
        if (wide > room)
            goto done;
        for (i = 0; i < st->npk; i++)
            if (is_wide(&st->pk[i]))
                pw++;
        drop = wide + pw > room ? wide + pw - room : 0;   /* parked wide fields keep an entry too: the oldest go */
        for (i = 0, k = 0; i < st->npk; i++) {
            if (drop && is_wide(&st->pk[i])) {
                drop--;
                continue;
            }
            if (k != i)
                dl_memcpy(&st->pk[k], &st->pk[i], sizeof st->pk[k]);
            k++;
        }
        st->npk = k;
    }
    for (i = nkept; i < nf; i++)
        if (repacked[W->fl[i].scope - 1])
            W->back[i] = 0;
    /* the fields by (scope, offset), stable */
    for (i = 0; i < nf; i++) {
        struct ds_field f; dl_memcpy(&f, &W->fl[i], sizeof f);
        for (k = i; k > 0 && (st->f[k - 1].scope > f.scope || (st->f[k - 1].scope == f.scope && st->f[k - 1].off > f.off)); k--)
            st->f[k] = st->f[k - 1];
        st->f[k] = f;
    }
    st->nf = nf;
    for (s = 0; b->has_lay && s < DS_SCOPES; s++)
        st->listed[s] = (u16)named_bits(b, s, st->low[s]);
    if (!codes(st, b, W, w, n, nkept, nf))
        goto done;
    if (!ccs(st, b, W, w, n))
        goto done;
    st->id = layout_id(st, b, &err);
    if (err) {
        rc = -1;
        goto done;
    }
    if (st->id != old_id) {
        u32 *ids = W->ids, m = 0;
        add_id(ids, &m, 256, old_id, st->id);
        for (i = 0; i < st->nids; i++)
            add_id(ids, &m, 256, st->ids[i], st->id);
        st->nids = m < DS_MAX_IDS ? m : DS_MAX_IDS;
        dl_memcpy(st->ids, ids, st->nids * 4);
    }
    st->flashed_id = b->flashed_id;

    /* Placed */
    out->id = st->id;
    for (i = 0; i < st->nids; i++)
        add_id(out->anc, &out->nanc, DS_MAX_IDS, st->ids[i], st->id);
    add_id(out->anc, &out->nanc, DS_MAX_IDS, b->flashed_id, st->id);
    for (i = 0; i < b->nanc; i++)
        add_id(out->anc, &out->nanc, DS_MAX_IDS, b->anc[i], st->id);
    for (i = 0; i < out->nanc && out->anc[i] != b->flashed_id; i++)
        ;
    if (i == DS_MAX_IDS && b->flashed_id != st->id)   /* a long list keeps the flashed ID: saved with the loader skipped */
        out->anc[DS_MAX_IDS - 1] = b->flashed_id;
    for (s = 0; s < DS_ALL; s++)
        out->gen[s] = st->gen[s];
    out->desc = dl_alloc((n + 1) * 4);
    out->pdesc = dl_alloc((st->npk + 1) * 4);
    out->codes = dl_alloc(st->ncd * 8 + 8);
    out->ccs = dl_alloc(st->ncc * 8 + 8);
    out->inits = dl_alloc(st->nf * 4 + 4);
    out->handles = dl_alloc(st->nf * 4 + 4);
    out->fents = dl_alloc((st->nf + st->npk) * 12 + 12);
    if (!out->desc || !out->pdesc || !out->codes || !out->ccs || !out->inits || !out->handles || !out->fents) {
        rc = -1;
        goto done;
    }
    {
        u32 *dsc = W->dsc;
        /* a wide extension field, an array or a blob takes a core_ext_fields entry after the flashed
         * build's, live and parked alike (a parked one keeps its bits owned) */
        for (i = 0; i < st->nf + st->npk; i++) {
            const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
            u8 *e = out->fents + 12 * out->nfents;
            if (!is_wide(f))
                continue;
            /* a cold blob with its x scope's number (store.field_entries) */
            /* a live keyed field's flag and an array's width (store.field_entries); a parked one's none */
            dl_wr32(e, (u32)(f->scope == DS_CPROJECT ? 12 : f->scope == DS_CGLOBAL ? 9 : f->scope) << 28
                           | (u32)f->kind << 24
                           | (i < st->nf && f->key && f->key < DS_KEYS
                              ? KEY_FLAG[f->key] | (f->kind == DS_KIND_ARRAY ? f->bits : 0) : 0));
            dl_wr32(e + 4, f->off);
            dl_wr32(e + 8, f->more);
            out->nfents++;
        }
        slot = 0;
        for (i = 0, k = 0; i < st->nf + st->npk; i++) {
            const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
            const struct ds_want *x = i < st->nf ? want_of(w, n, f->mod, f->sym) : 0;
            u32 sl = 0, where;
            if (is_wide(f))
                where = (u32)DS_SC_TABLE << 28 | (b->nfields + k++);
            else
                where = (u32)f->scope << 28 | f->off;
            if (i < st->nf && f->init) {
                sl = b->inits + ++slot;
                out->inits[out->ninits++] = f->init;
            }
            where |= (f->kind == DS_KIND_BLOB || f->kind == DS_KIND_COLD ? 0 : (u32)f->bits) << 22 | sl << 16;
            if (i >= st->nf) {
                out->pdesc[i - st->nf] = where;
                continue;
            }
            dsc[i] = where;
            if (x)
                out->desc[x - w] = dsc[i];
            if (x && (x->flags & DS_HANDLE))
                out->handles[out->nhandles++] = dsc[i];
        }
        for (i = 0; i < st->ncd; i++) {
            const struct ds_tag *c = &st->cd[i];
            const struct ds_want *x = want_of(w, n, c->mod, c->sym);
            u32 flags = 0, d = x ? out->desc[x - w] : 0;
            if (x && (x->flags & DS_LFO) && (lfo_dst(b, x->scope) || placed_dst(st, b, x->scope)))
                flags |= DS_LFO_FLAG;
            if (x && (x->flags & DS_ROUGH))
                flags |= DS_SMOOTH_OFF;
            if (x && (x->flags & DS_ROUTE))
                flags |= DS_ROUTE_FLAG;
            dl_wr32(out->codes + 8 * i, d);
            dl_wr32(out->codes + 8 * i + 4, c->v | flags);
        }
        out->ncodes = st->ncd;
        for (i = 0; i < st->ncc; i++) {
            const struct ds_tag *c = &st->cc[i];
            const struct ds_want *x = want_of(w, n, c->mod, c->sym);
            dl_wr32(out->ccs + 8 * i, x ? out->desc[x - w] : 0);
            dl_wr32(out->ccs + 8 * i + 4, c->v);
        }
        out->nccs = st->ncc;
    }
    if (b->has_ext) {                    /* the layout words (core_ext_layout) and the RAM */
        u32 ends[DS_SCOPES], g1, g2;
        const u8 *xg = st->gen + DS_SCOPES;
        struct xgeo g;
        x_ends(st, b, W, 0, ends);       /* parked first: then the live fields */
        for (i = 0; i < st->nf; i++) {
            const struct ds_field *f = &st->f[i];
            if (XS(f->scope) && f->off + fspan(f) > ends[f->scope - DS_SCOPES - 1])
                ends[f->scope - DS_SCOPES - 1] = f->off + fspan(f);
        }
        out->has_ext = 1;
        g1 = (u32)xg[0] << 24 | (u32)xg[1] << 16 | (u32)xg[2] << 8 | xg[3];
        g2 = (u32)xg[4] << 24 | (u32)xg[5] << 16;
        out->ext_layout[4] = g1;
        if (ext_geo(b, ends, &g)) {
            if (g.sectors > DS_EXT_SECTORS)
                goto done;
            out->ext_layout[0] = g.size[0] << 16 | g.size[1];
            out->ext_layout[1] = g.size[2];
            out->ext_layout[2] = g.size[5];
            out->ext_layout[3] = g.size[3] << 16 | g.size[4];
            out->ext_layout[5] = g2 | g.sectors;
            out->ext_ram = g.ram;
        } else {
            out->ext_layout[5] = g2;
        }
    }
    if (st->cold) {                      /* the cold layout words (core_ext_cold; core-ar2 0.29) */
        u32 e[2];
        e[0] = b->cused[0];
        e[1] = b->cused[1];
        for (i = 0; i < st->nf + st->npk; i++) {
            const struct ds_field *f = i < st->nf ? &st->f[i] : &st->pk[i - st->nf];
            if (CS(f->scope) && f->off + fspan(f) > e[f->scope - DS_CPROJECT])
                e[f->scope - DS_CPROJECT] = f->off + fspan(f);
        }
        out->has_cold = 1;
        out->cold_layout[0] = (e[0] + 7) / 8;
        out->cold_layout[1] = (u32)st->gen[DS_CPROJECT - 1] << 24 | (u32)st->gen[DS_CGLOBAL - 1] << 16 | (e[1] + 7) / 8;
    }
    out->nfields = st->nf;
    out->nparked = st->npk;
    if (ds_knobs_in) {                   /* the link's knob runs (drive.py check: Placed.state.update) */
        st->nkn = ds_knobs_in->n;
        st->nfkn = ds_knobs_in->nf;
        st->next_knob = ds_knobs_in->next;
        for (i = 0; i < st->nkn; i++)
            dl_memcpy(&st->kn[i], &ds_knobs_in->kn[i], sizeof st->kn[i]);
        for (i = 0; i < st->nfkn; i++)
            dl_memcpy(&st->fkn[i], &ds_knobs_in->fkn[i], sizeof st->fkn[i]);
    }
    if (ds_pools_in) {                   /* the link's pool ids, likewise */
        st->npid = ds_pools_in->n;
        st->nfpid = ds_pools_in->nf;
        /* dl_memcpy, not struct copies: GCC turns those loops into memcpy, which the build has not */
        dl_memcpy(st->pid, ds_pools_in->pid, st->npid * sizeof st->pid[0]);
        dl_memcpy(st->fpid, ds_pools_in->fpid, st->nfpid * sizeof st->fpid[0]);
    }
    if (ds_machines_in) {                /* the link's machine slots, likewise */
        st->nmach = ds_machines_in->n;
        st->nfmach = ds_machines_in->nf;
        dl_memcpy(st->mach, ds_machines_in->mach, st->nmach * sizeof st->mach[0]);
        dl_memcpy(st->fmach, ds_machines_in->fmach, st->nfmach * sizeof st->fmach[0]);
    }
    out->bytes = ds_encode(st, &out->nbytes);
    rc = out->bytes ? 0 : -1;
done:
    if (rc)
        ds_out_free(out);
    ds_state_free(st);
    dl_free(W);
    return rc;
}
