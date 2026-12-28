# SPDX-License-Identifier: GPL-2.0-or-later
"""The model of mods/drive-loader-ar2/proj.c's pure half (per-project mods and storage,
mods/drive-loader-ar2/PROJECTS.md): the entry file, the known index, the converter and FORGET DATA's
new ID, written from the format descriptions alone, so tests/test_drive_proj.py can hold the C to
them. The layouts are elekloader/drive_store.py's states."""
import struct
import zlib

from elekloader import drive_store as ds
from elekloader import store

MAX_IDS = 15


def _crc(raw):
    return zlib.crc32(bytes(raw[:12]) + bytes(4) + bytes(raw[16:])) & 0xFFFFFFFF


def _seal(raw):
    struct.pack_into('>I', raw, 12, _crc(raw))
    return bytes(raw)


IMAGE = 1                                                      # an image record: no list


def entry_encode(slot, layout, lines, flags=0):
    """lines: [(name, crc)] -> sNNN's bytes"""
    text = ''.join('%s %08x\n' % (n, c) for n, c in lines).encode()
    raw = bytearray(b'DLPJ' + struct.pack('>HBBII', 1, slot, flags, layout, 0) + text)
    return _seal(raw)


def _field_rec(f):
    m, s = f['mod'].encode(), f['sym'].encode()
    rec = struct.pack('>BBHIBBH', store.SCOPE_NUM[f['scope']], f['bits'], f['offset'], f.get('init', 0),
                      len(m), len(s), 0) + m + s
    return rec + bytes(-len(rec) % 4)


def known_record(st):
    ids = st['ids'][:MAX_IDS]
    fields = [f for f in st['fields'] + st['parked'] if f['scope'] in ('sound', 'kit')]
    rec = struct.pack('>IIBBBBHH', st['id'], st['flashed_id'], len(ids), st['scopes']['sound']['gen'],
                      st['scopes']['kit']['gen'], 0, len(fields),
                      st['scopes']['sound']['fgen'] << 8 | st['scopes']['kit']['fgen'])
    rec += b''.join(struct.pack('>I', i) for i in ids)
    return rec + b''.join(_field_rec(f) for f in fields)


def known_index(states):
    """the index of these layouts, in this order"""
    body = b''.join(known_record(st) for st in states)
    raw = bytearray(b'DLKN' + struct.pack('>HHII', 1, len(states), 16 + len(body), 0) + body)
    return _seal(raw)


# an item's mod bytes by scope (proj.h PJ_SOUND_BYTES, PJ_KIT_BYTES): the Rytm's; the A4's test sets its own
BYTES = {'sound': 7, 'kit': 8}


def _bits_get(b, o):
    return b[o >> 3] >> (7 - (o & 7)) & 1


def _rec_key(f):
    return f['scope'], f['mod'], f['sym'], f['bits'], f.get('init', 0)


def convert(known, live, used, scope, item_id, gen, bits, listed=None, fgen=None, build=()):
    """known: [state] (the index's layouts), live: the live state, used: the flashed build's used bits by
    scope; listed: the sound and kit fields its layout record lists (None: a build without it), fgen its generations
    by scope, build its layout ID and ancestors -> (the converted bytes, the mask of live bits written), or None for an item no known layout
    wrote"""
    n = BYTES[scope]
    for L in known:
        if (item_id == L['id'] or item_id in L['ids'][:MAX_IDS]) and item_id \
                and L['scopes'][scope]['gen'] == gen:
            break
    else:
        return None
    out, mask = bytearray(n), bytearray(n)
    same = L['flashed_id'] == live['flashed_id']
    # the flashed build's bits: listed, or (no record) all below its mark; they stay when L was placed on the same build,
    # or on an ancestor of it that no repack separates, less those a field of L was on
    own = set(range(used[scope])) if listed is None else {
        f['offset'] + i for f in listed if f['scope'] == scope for i in range(f['bits'])}
    # the flashed generations whose places are the live build's: its own, those under a loader's repack it took over,
    # and those under one that a build before it took over
    gens = {fgen[scope]} if listed is not None else set()
    for _ in known:
        for M in known:
            m, to = M['scopes'][scope], fgen and fgen[scope]
            if m['fgen'] and m['gen'] in gens and (M['id'] in build or m['gen'] == to == live['scopes'][scope]['gen']
                                                   and M['id'] in live['ids']):
                gens = gens | {m['fgen']}
    older = listed is not None and (L['flashed_id'] in live['ids'] or L['flashed_id'] in build) and L['scopes'][scope]['fgen'] in gens
    if not same:
        own -= {f['offset'] + i for f in L['fields'] + L['parked'] if f['scope'] == scope for i in range(f['bits'])}
    kept = {i for i in own if i < 8 * n} if same or older else set()
    places = {_rec_key(f): f['offset'] for f in listed or () if f['mod']}   # of several the newest, after the live ones
    for f in live['parked'][::-1] + live['fields'][::-1]:      # the first match in fields then parked wins
        places[(f['scope'], f['mod'], f['sym'], f['bits'], f.get('init', 0))] = f['offset']
    moves = [(f, places[_rec_key(f)]) for f in L['fields'] + L['parked'] if f['scope'] == scope and _rec_key(f) in places]
    for i in kept - {to + i for f, to in moves for i in range(f['bits'])}:
        mask[i >> 3] |= 0x80 >> (i & 7)
        if _bits_get(bits, i):
            out[i >> 3] |= 0x80 >> (i & 7)
    for f, to in moves:
        for i in range(f['bits']):
            a, b = f['offset'] + i, to + i
            if a < 8 * n and b < 8 * n:
                mask[b >> 3] |= 0x80 >> (b & 7)
                if _bits_get(bits, a):
                    out[b >> 3] |= 0x80 >> (b & 7)
    return bytes(out), bytes(mask)


def rekey(lay):
    """FORGET DATA's layout under a new ID (proj.c pj_rekey)"""
    st = ds.decode(lay)
    old, salt = st['id'], 0
    while True:
        w = struct.pack('>II', old, salt)
        salt += 1
        new = zlib.crc32(lay, zlib.crc32(w, zlib.crc32(b'ELKFORGT'))) & 0xFFFFFFFF
        if new and new != old and new not in st['ids']:
            break
    st = dict(st, id=new, ids=([old] + st['ids'])[:MAX_IDS])
    return ds.encode(st)


def diff(want, run, library):
    """the prompt's lines: want and run [(name, crc)], library {name: crc}"""
    out = []
    rn = dict(run)
    for n, c in want:
        if rn.get(n) == c:
            continue
        sym = '?' if n not in library else '!' if library[n] != c else '~' if n in rn else '+'
        out.append(sym + ' ' + (n[5:] if n.startswith('.lib/') else n))
    wn = dict(want)
    out += ['- ' + (n[5:] if n.startswith('.lib/') else n) for n, _c in run if n not in wn]
    return out
