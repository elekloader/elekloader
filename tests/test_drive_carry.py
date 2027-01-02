# SPDX-License-Identifier: GPL-2.0-or-later
"""Mod storage that carries over between a mod built into the OS and the same mod loaded from the +Drive
(docs/DRIVE-CARRY.md, "Places the flashed build keeps"): the build lists the places its lockfile keeps, the boot
allocator (drive_store.py) gives a loaded mod its own back, and a build given the unit's .store
(drive_store.carry) takes the loader's places and layout IDs. Needs no firmware: the flashed builds are lockfiles, and
their Bases are what the descriptor and tables of such a build would say (pytest, or run with python).
"""
import copy
import os
import random
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from elekloader import patch, store                           # noqa: E402
from elekloader import drive_store as ds                     # noqa: E402

AR2, A4 = 'analog-rytm-mk2', 'analog-four-mk2'
CORE = {AR2: '0.40', A4: '0.16'}


def mod(ident, *fields):
    return {'id': ident, 'storage': [dict(f) for f in fields]}


def f(sym, scope, bits, **kw):
    return dict(kw, sym=sym, scope=scope, bits=bits)


def blob(sym, scope, n, **kw):
    return dict(kw, sym=sym, scope=scope, bytes=n)


# a mod with every kind of field, codes and an LFO destination; and others beside it
CHOP = mod('chop', f('c_snd', 'sound', 4, lock=True, inline=True), f('c_kit', 'kit', 3, lock=True, init=2),
           f('c_len', 'track', 6), blob('c_rows', 'project', 640, inline=False), blob('c_peaks', 'project', 9000, cold=True),
           f('c_steps', 'pattern', 5, count=64))
OTHER = mod('other', f('o_snd', 'sound', 3, lock=True), f('o_glob', 'global', 2), blob('o_blob', 'project', 100))
ZED = mod('zed', f('z_snd', 'sound', 5, lock=True), f('z_kit', 'kit', 4, inline=True), blob('z_blob', 'project', 70))
LATE = mod('late', f('l_snd', 'sound', 2, inline=True, lock=True), f('l_kit', 'kit', 2, inline=True))


def flash(lock, mods, drive=None, dev=AR2):
    """A build's lockfile: link.link's store part. drive: a .store's bytes, carried over. -> (lockfile, notes)."""
    w, notes, carried = ds.Want(mods), [], False
    if drive is not None:
        got, drive, notes = ds.carry(lock, ds.decode(drive), dev, CORE[dev])
        carried, lock = got is not None, got if got is not None else lock
    where = {**w.inline, **{k: False for k in list(w.counts) + list(w.blobs)}}
    kinds = store.kinds(dev)
    kw = dict(locks=sorted(w.locks), ccs=sorted(w.ccs), inits=w.inits, cvs=sorted(w.cvs), drive=drive, moves=True,
              counts=w.counts, blobs=w.blobs)
    decls, n1 = store.place(lock, w.decls, where, dev, 'core', CORE[dev], cold=w.cold, **kw)
    lock, n2 = store.allocate(lock, decls, dev, CORE[dev], pins=store.ext_pins(decls, {}, 'core'), carried=carried, **kw)
    store.check_lock(lock, dev)
    assert kinds or 'codes' not in lock or len({c['code'] for c in lock['codes']}) == len(lock['codes'])
    return lock, notes + n1 + n2


def base(lock, dev=AR2, listed=True, spare=64):
    """The Base a lockfile's build gives the boot allocator, its loader with drive_layout (listed) or not."""
    cap, gen, nxt = store.capacity(dev, lock['split'], CORE[dev]), lock['generation'], lock['next']
    d = store.descriptors(lock)
    codes = [(d[(c['mod'], c['sym'])], c['code'] | (store.CV_FLAG if c.get('kind') == 'cv' else 0))
             for c in lock.get('codes', [])]
    lay = {'fields': [dict(x, freed=False) for x in lock['fields']] + [dict(x, freed=True) for x in lock['freed']],
           'codes': lock.get('freed_codes', []), 'pool_ids': [], 'machines': []}
    return ds.Base(dev, {s: (cap[s], nxt[s], gen[s]) for s in store.SCOPES}, int(lock['id'], 16),
                   [int(a, 16) for a in lock['ancestors']], codes, [], 0, {t: spare for t in ds.TABLES},
                   ext={'used': {x: nxt.get(x, 0) for x in store.XSCOPES}, 'gen': {x: gen.get(x, 0) for x in store.XSCOPES}},
                   cold={'used': {x: nxt.get(x, 0) for x in store.CSCOPES}, 'gen': {x: gen.get(x, 0) for x in store.CSCOPES}},
                   keeps=ds.KEYS, flashed_keys={}, layout=lay if listed else None)


def load(lock, mods, prev=None, dev=AR2, listed=True):
    """A boot -> (Base, Placed); prev: the .store's bytes."""
    b, w = base(lock, dev, listed), ds.Want(mods)
    short = ds.fit(b, w)
    assert not short, short
    p = ds.allocate(b, None if prev is None else ds.decode(prev), w)
    apart(b, p)
    return b, p


def apart(b, p):
    """No two fields, flashed or loaded, share a bit, but for a loaded field on the place kept for it."""
    fs = {ds._fkey(x) for x in p.state['fields'] + p.state['parked']}
    if b.layout is not None:
        fs |= {ds._fkey(x) for x in b.layout['fields']}
    for s in b.all_scopes():
        sp = sorted((x[3], x[3] + (8 * x[7] if x[7] else x[4] * max(1, x[6]))) for x in fs if x[2] == s)
        if b.layout is None and s in store.SCOPES:
            assert not sp or sp[0][0] >= b.scopes[s][1], (s, sp)
        assert all(q[0] >= r[1] for r, q in zip(sp, sp[1:])) and (not sp or sp[-1][1] <= b.info(s)[0]), (s, sp)
    if b.kinds:
        cs = [(c.get('kind'), c['code']) for c in p.state['codes']] + [
            (b.entry_kind(d, c), c & 0xFF) for d, c in b.codes]
    else:
        cs = [c['code'] for c in p.state['codes']] + [c & 0xFF for _d, c in b.codes]
    assert len(set(cs)) == len(cs), cs


def filler(lock):
    """A mod whose sound fields only fit in a sound scope packed again."""
    n = store.capacity(AR2, lock['split'], CORE[AR2])['sound'] - 12        # the core's own, too
    return mod('big', f('b1', 'sound', 30, inline=True), f('b2', 'sound', n - 30, inline=True))


def places(fs, *mods):
    return {(x['mod'], x['sym']): (x['scope'], x['offset']) for x in fs if x['mod'] in mods}


def codes(cs, *mods):
    return {(c['mod'], c['sym']): (c.get('kind'), c['code']) for c in cs if c['mod'] in mods}


def knows(lock, i):
    return i in [int(x, 16) for x in [lock['id']] + lock['ancestors']]


def reads(p, i):
    return i == p.id or i in p.ancestors


# ---- built in, then loaded ----------------------------------------------------------------------

def test_a_mod_built_in_then_loaded_keeps_its_places_codes_and_projects():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    for extra in ([], [ZED]):
        bs, p = load(b, [CHOP] + extra)
        assert places(p.state['fields'], 'chop') == places(a['fields'], 'chop')
        assert codes(p.state['codes'], 'chop') == codes(a['codes'], 'chop')
        assert reads(p, int(a['id'], 16)) and reads(p, int(b['id'], 16))
        assert {s: g for s, g in p.generations.items()} == {s: b['generation'].get(s, 0) for s in p.generations}
        assert (p.id == bs.flashed_id) == (not extra)       # as the lockfile lists it: the flashed layout itself
        _b, q = load(b, [CHOP] + extra, p.bytes)            # the next boot
        assert q.id == p.id and q.bytes == p.bytes and q.descriptors == p.descriptors
    # its data's room is counted once: the twin without the record has none for a second copy
    assert ds.fit(base(b), ds.Want([mod('big', blob('b1', 'project', 260096, cold=True))])) == []


def test_a_mod_whose_blob_fills_the_cold_area_loads_after_it_was_built_in():
    big = mod('big', blob('b1', 'project', 260096, cold=True))
    a, _ = flash(None, [big, OTHER])
    b, _ = flash(a, [OTHER])
    assert ds.fit(base(b, listed=False), ds.Want([big]))[0][:2] == ('big', 'cproject')      # as before
    _b, p = load(b, [big])
    assert places(p.state['fields'], 'big') == places(a['fields'], 'big')


def test_without_the_record_nothing_changes():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    _b, p = load(b, [CHOP], listed=False)
    assert not any(x.get('home') for x in p.state['fields'])
    assert places(p.state['fields'], 'chop') != places(a['fields'], 'chop')


def test_a_field_whose_shape_changed_takes_a_new_place():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    m = copy.deepcopy(CHOP)
    m['storage'][1]['init'] = 3
    m['storage'][2]['bits'] = 7
    _b, p = load(b, [m])
    was, now = places(a['fields'], 'chop'), places(p.state['fields'], 'chop')
    assert {k[1] for k in now if now[k] != was[k]} == {'c_kit', 'c_len'}


def test_a_place_in_the_store_wins_over_the_builds():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP])                                 # loaded first: the loader's places
    a, _ = flash(n, [CHOP, OTHER])                          # then built in without the .store
    b, _ = flash(a, [OTHER])
    _b, q = load(b, [CHOP], p.bytes)
    if all(q.generations[s] == p.generations[s] for s in p.generations):
        assert places(q.state['fields'], 'chop') == places(p.state['fields'], 'chop')


# ---- loaded, then built in ------------------------------------------------------------------------

def test_loaded_first_then_built_in_with_the_store_and_loaded_again():
    n, _ = flash(None, [OTHER])
    b, p = load(n, [CHOP, ZED])
    assert not any(x.get('home') for x in p.state['fields'])
    c, notes = flash(n, [CHOP, OTHER], p.bytes)
    assert any('carries over' in x for x in notes), notes
    assert places(c['fields'], 'chop') == places(p.state['fields'], 'chop'), notes
    assert codes(c['codes'], 'chop') == codes(p.state['codes'], 'chop')
    assert knows(c, p.id) and knows(c, int(n['id'], 16)) and c['ancestors'][0] == '0x%08x' % p.id
    assert all(c['generation'][s] == n['generation'].get(s, 0) for s in c['generation'])
    # zed is still loaded: its places are the build's to keep now, and the loader finds them there
    bs, q = load(c, [ZED], p.bytes)
    assert places(q.state['fields'], 'zed') == places(p.state['fields'], 'zed')
    assert codes(q.state['codes'], 'zed') == codes(p.state['codes'], 'zed')
    assert q.id == bs.flashed_id and reads(q, p.id)
    assert q.generations == p.generations
    # taken out and loaded again, with a new mod beside it: nothing moves
    d, _ = flash(c, [OTHER])
    _b, r = load(d, [CHOP, ZED, LATE], q.bytes)
    assert places(r.state['fields'], 'chop', 'zed') == places(p.state['fields'], 'chop', 'zed')
    assert codes(r.state['codes'], 'chop', 'zed') == codes(p.state['codes'], 'chop', 'zed')
    assert reads(r, int(c['id'], 16)) and r.generations == p.generations
    # and so with the .store lost
    _b, r = load(d, [CHOP, ZED, LATE])
    assert places(r.state['fields'], 'chop', 'zed') == places(p.state['fields'], 'chop', 'zed')


def test_back_to_built_in_without_the_store():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    _b, p = load(b, [CHOP])
    c, _ = flash(b, [CHOP, OTHER])
    assert knows(c, p.id) and places(c['fields'], 'chop') == places(a['fields'], 'chop')
    # with another loaded mod, the .store carries the ID over
    _b, p = load(b, [CHOP, ZED])
    assert not knows(flash(b, [CHOP, OTHER])[0], p.id)
    c, _ = flash(b, [CHOP, OTHER], p.bytes)
    assert knows(c, p.id) and places(c['fields'], 'chop') == places(p.state['fields'], 'chop')


def test_a_store_given_again_changes_nothing():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP, ZED])
    c, _ = flash(n, [CHOP, OTHER], p.bytes)
    d, _ = flash(c, [CHOP, OTHER], p.bytes)
    assert d['id'] == c['id'] and d['fields'] == c['fields']
    assert sorted(map(ds._fkey, d['freed'])) == sorted(map(ds._fkey, c['freed']))
    _b, q = load(c, [ZED], p.bytes)
    e, _ = flash(c, [CHOP, OTHER], q.bytes)
    assert e['id'] == c['id'] and e['fields'] == c['fields']


# ---- lock codes ----------------------------------------------------------------------------------

def test_a_lock_code_comes_back_with_its_field_and_new_ones_stay_clear():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    _b, p = load(b, [CHOP, ZED])
    kept = codes(a['codes'], 'chop')
    assert codes(p.state['codes'], 'chop') == kept
    assert not {c for c in codes(p.state['codes'], 'zed').values()} & set(kept.values())
    # out for a boot: another mod does not get it, and it comes back
    _b, q = load(b, [ZED, LATE], p.bytes)
    assert not {c for c in codes(q.state['codes'], 'zed', 'late').values()} & set(kept.values())
    _b, r = load(b, [CHOP, ZED, LATE], q.bytes)
    assert codes(r.state['codes'], 'chop') == kept
    assert codes(r.state['codes'], 'zed') == codes(p.state['codes'], 'zed')


def test_codes_after_a_carry_leave_both_sides_new_ones():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP])                                 # the loader's codes are at the top of the range
    c, _ = flash(n, [CHOP, OTHER], p.bytes)
    held = set(codes(c['codes'], 'chop', 'other').values())
    _b, q = load(c, [ZED], p.bytes)                          # a loaded mod's new code: the highest left
    top = codes(q.state['codes'], 'zed')[('zed', 'z_snd')][1]
    assert top == max(set(range(*[store.code_range(AR2)[0], store.code_range(AR2)[1] + 1])) - {x[1] for x in held})
    d, _ = flash(c, [CHOP, OTHER, LATE])                    # a flashed mod's: the lowest left
    low = codes(d['codes'], 'late')[('late', 'l_snd')][1]
    assert low == min(set(range(*[store.code_range(AR2)[0], store.code_range(AR2)[1] + 1])) - {x[1] for x in held})


def test_a4_codes_carry_over_per_track_kind():
    m = mod('chop', f('c1', 'sound', 4, lock=True), f('c2', 'kit', 4, lock=True), f('c3', 'kit', 3, lock=True, track='cv'))
    o = mod('other', f('o1', 'sound', 2, lock=True), f('o2', 'kit', 2, lock=True))
    z = mod('zed', f('z1', 'kit', 2, lock=True, track='cv'))
    a, _ = flash(None, [m, o], dev=A4)
    b, _ = flash(a, [o], dev=A4)
    _b, p = load(b, [m, z], dev=A4)
    assert codes(p.state['codes'], 'chop') == codes(a['codes'], 'chop')
    assert places(p.state['fields'], 'chop') == places(a['fields'], 'chop')
    n, _ = flash(None, [o], dev=A4)
    _b, p = load(n, [m, z], dev=A4)
    c, notes = flash(n, [m, o], p.bytes, dev=A4)
    assert codes(c['codes'], 'chop') == codes(p.state['codes'], 'chop'), notes
    assert places(c['fields'], 'chop') == places(p.state['fields'], 'chop')
    _b, q = load(c, [z], p.bytes, dev=A4)
    assert codes(q.state['codes'], 'zed') == codes(p.state['codes'], 'zed') and q.id == _b.flashed_id


# ---- bits of fields since forgotten ---------------------------------------------------------------

def forgotten(n):
    """chop and zed loaded, then zed out and its data forgotten -> the .store's bytes, zed's places."""
    _b, p = load(n, [CHOP, ZED])
    _b, q = load(n, [CHOP], p.bytes)
    st, changed = ds.forget(q.state, 'zed')
    assert changed
    return ds.encode(st), [x for x in p.state['fields'] if x['mod'] == 'zed']


def test_forgotten_bits_stay_out_of_new_fields_after_a_carry():
    n, _ = flash(None, [OTHER])
    raw, gone = forgotten(n)
    _b, p = load(n, [CHOP], raw)
    c, notes = flash(n, [CHOP, OTHER], p.bytes)
    assert places(c['fields'], 'chop') == places(p.state['fields'], 'chop'), notes
    bits = {(x['scope'], b) for x in gone for b in range(x['offset'], x['offset'] + store._span(x))}
    held = [x for x in c['freed'] if not x['mod']]
    assert bits <= {(x['scope'], b) for x in held for b in range(x['offset'], x['offset'] + store._span(x))}
    # neither a new flashed field nor a new loaded one gets them
    d, _ = flash(c, [CHOP, OTHER, LATE])
    _b, q = load(c, [LATE], p.bytes)
    for fs in ([x for x in d['fields'] if x['mod'] == 'late'], [x for x in q.state['fields'] if x['mod'] == 'late']):
        assert not bits & {(x['scope'], b) for x in fs for b in range(x['offset'], x['offset'] + store._span(x))}
    assert q.generations == p.generations
    # a repack gives them out again
    e, _ = flash(c, [filler(c), OTHER])
    assert e['generation']['sound'] > c['generation']['sound']
    assert not [x for x in e['freed'] if x['scope'] == 'sound']


def test_a_build_that_gives_forgotten_bits_to_a_field_repacks_the_scope():
    n, _ = flash(None, [OTHER])
    raw, gone = forgotten(n)
    at = next(x['offset'] for x in gone if x['sym'] == 'z_kit')
    c = copy.deepcopy(n)                                    # a build that does not know the .store puts a field there
    c['fields'].append({'mod': 'new', 'sym': 'n1', 'scope': 'kit', 'offset': at, 'bits': 2})
    c['next']['kit'] = max(c['next']['kit'], at + 2)
    c['ancestors'], c['id'] = [c['id']], '0x00c0ffee'
    _b, q = load(c, [CHOP], raw)
    assert q.generations['kit'] == n['generation']['kit'] + 1
    assert all(q.generations[s] == n['generation'].get(s, 0) for s in q.generations if s != 'kit')
    got, _keep, notes = ds.carry(c, ds.decode(raw), AR2, CORE[AR2])
    assert got is None and 'does not carry over' in notes[0] and 'kit' in notes[0]


def test_a_field_listed_later_on_the_loaders_own_place_repacks_nothing():
    n, _ = flash(None, [OTHER])
    raw, _gone = forgotten(n)
    c, _ = flash(n, [CHOP, OTHER], raw)
    b, p = load(c, [], raw)
    assert all(p.generations[s] == b.info(s)[2] for s in p.generations) and p.id == b.flashed_id
    d, _ = flash(c, [CHOP, OTHER, LATE])                    # its new fields are clear of what the .store held
    b, p = load(d, [ZED], p.bytes)
    assert all(p.generations[s] == b.info(s)[2] for s in p.generations)


# ---- differing generations and lockfiles ------------------------------------------------------------

def refused(lock, st, why):
    got, keep, notes = ds.carry(lock, st, AR2, CORE[AR2])
    assert got is None and keep == ds.reserve(st) and len(notes) == 1 and why in notes[0], notes


def test_a_store_of_another_generation_or_lockfile_does_not_carry_over():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP])
    st = ds.decode(p.bytes)
    refused(None, st, 'new lockfile')
    refused(flash(None, [LATE])[0], st, 'does not know')
    c = copy.deepcopy(n)
    c['generation']['sound'] = 2                            # the build did
    refused(c, st, 'the build repacked its sound storage')
    # and the build is then the one it is today
    x, notes = flash(c, [CHOP, OTHER], p.bytes)
    y, _ = flash(c, [CHOP, OTHER])
    assert x['fields'] == y['fields'] and x['id'] == y['id'] and any('does not carry over' in t for t in notes)
    assert x['drive'] == ds.reserve(st)


def repacked(n, times=7):
    """A .store whose sound scope the loader packed again so many times, by mods that fill it in turn, then CHOP and ZED."""
    room = base(n).info('sound')
    raw = None
    for i in range(times + 1):
        fs = [f('p%d_%d' % (i, j), 'sound', b, inline=True)
              for j, b in enumerate([30] * ((room[0] - room[1]) // 30) + [(room[0] - room[1]) % 30]) if b]
        _b, p = load(n, [mod('pack%d' % i, *fs)], raw)
        raw = p.bytes
    _b, p = load(n, [CHOP, ZED], raw)
    return p


def test_a_scope_the_loader_repacked_carries_over_with_its_generation():
    """The Rytm of a run of test builds: its sound storage at generation 9, the flashed build's at 1."""
    n, _ = flash(None, [OTHER])
    p = repacked(n)
    st = ds.decode(p.bytes)
    assert st['scopes']['sound'] == dict(st['scopes']['sound'], fgen=1, gen=9)
    c, notes = flash(n, [CHOP, OTHER], p.bytes)
    assert any('carries over' in x for x in notes), notes
    assert c['generation']['sound'] == 9 and c['generation']['kit'] == 1
    assert places(c['fields'], 'chop') == places(p.state['fields'], 'chop')
    assert places(c['fields'], 'other') == places(n['fields'], 'other')
    # its first boot repacks nothing, and the live layout is the flashed one
    b, q = load(c, [ZED], p.bytes)
    assert q.generations == p.generations and q.id == b.flashed_id and reads(q, p.id)
    assert places(q.state['fields'], 'zed') == places(p.state['fields'], 'zed')
    # nor a set loaded, or a mod forgotten, between reading .store and flashing the build
    _b, r = load(n, [CHOP, LATE], p.bytes)
    assert r.id != p.id
    _b, q = load(c, [LATE], r.bytes)
    assert q.generations == p.generations and reads(q, r.id)
    assert places(q.state['fields'], 'late') == places(r.state['fields'], 'late')
    gone = dict(ds.decode(p.bytes), id=0x0badcafe, ids=[p.id] + ds.decode(p.bytes)['ids'])     # proj.c pj_rekey
    _b, q = load(c, [ZED], ds.encode(gone))
    assert q.generations == p.generations and reads(q, 0x0badcafe)
    # the lockfile given the same .store again, or one from after it, before its build was flashed
    for raw in (p.bytes, r.bytes):
        d, notes = flash(c, [CHOP, OTHER], raw)
        assert any('carries over' in x for x in notes) and d['generation'] == c['generation'], notes
        assert places(d['fields'], 'chop') == places(p.state['fields'], 'chop')
    # with the .store lost, or no Drive Loader, the build reads what was saved
    _b, q = load(c, [])
    assert q.generations['sound'] == 9 and reads(q, p.id)


def test_a_build_at_the_loaders_generation_by_chance_repacks_the_scope():
    n, _ = flash(None, [OTHER])
    p = repacked(n, 0)
    assert p.generations['sound'] == 2
    c, _ = flash(n, [filler(n)])                            # never saw the .store, and packed its sounds again
    assert c['generation']['sound'] == 2
    _b, q = load(c, [mod('zed', f('z_kit', 'kit', 4, inline=True))], p.bytes)
    assert q.generations['sound'] == 3
    refused(c, ds.decode(p.bytes), 'the build')


def test_a_repack_after_the_carry_is_one():
    n, _ = flash(None, [OTHER])
    p = repacked(n, 0)
    c, _ = flash(n, [CHOP, OTHER], p.bytes)
    d, _ = flash(c, [filler(c)])
    assert d['generation']['sound'] == 3
    _b, q = load(d, [], p.bytes)                            # c itself was never flashed
    assert q.generations['sound'] == 3


def test_an_extension_scope_the_loader_repacked_gives_a_new_lockfile_scope_its_generation():
    only = mod('other', f('o_snd', 'sound', 3))
    n, _ = flash(None, [only])
    _b, p = load(n, [ZED])
    st = ds.decode(p.bytes)
    st['scopes']['xproject']['gen'] = 4
    _b, p = load(n, [ZED], ds.encode(st))
    c, _ = flash(n, [ZED, only], p.bytes)
    assert c['generation']['xproject'] == 4 and c['generation']['xkit'] == 0 and c['elekloader_store'] == 5
    b, q = load(c, [], p.bytes)
    assert q.generations == p.generations and q.id == b.flashed_id
    # the loader's fields gone since: the build's first ones still don't start at a generation it used
    st = ds.decode(p.bytes)
    st['fields'], st['parked'], st['scopes']['xproject']['low'] = [], [], 0
    c, _ = flash(n, [ZED, only], ds.encode(st))
    assert c['generation']['xproject'] == 4


# ---- the build's first extension or cold field, without the .store -----------------------------------

KITS = mod('car', *[f('k%d' % i, 'kit', 7, count=12) for i in range(3)])


def test_the_builds_first_extension_field_repacks_only_the_scope_it_is_in():
    only = mod('other', f('o_snd', 'sound', 3))
    ext = mod('fresh', blob('f_blob', 'project', 80))
    n, _ = flash(None, [only])
    _b, p = load(n, [KITS, ZED])
    assert p.generations['xkit'] == p.generations['xproject'] == 0
    c, _ = flash(n, [only, ext])
    assert c['generation']['xkit'] == c['generation']['xproject'] == 1
    for mods in ([KITS, ZED], []):                          # loaded, or all parked
        _b, q = load(c, mods, p.bytes)
        assert q.generations['xkit'] == 0 and q.generations['xproject'] == 1 and reads(q, p.id)
        assert places(q.state['fields'] + q.state['parked'], 'car') == places(p.state['fields'], 'car')
        st = q.state['scopes']
        assert (st['xkit']['fgen'], st['xsound']['gen'], st['xsound']['fgen']) == (1, 1, 1)
        _b, r = load(c, [KITS, ZED], q.bytes)               # and so at the boots after
        assert r.generations == q.generations
        assert places(r.state['fields'], 'car') == places(p.state['fields'], 'car')
    # a build given that .store takes generation 0 with the places
    d, notes = flash(c, [only, ext, KITS], q.bytes)
    assert any('carries over' in x for x in notes), notes
    assert d['generation']['xkit'] == 0 and d['generation']['xproject'] == 1 and d['elekloader_store'] == 5
    assert places(d['fields'], 'car') == places(p.state['fields'], 'car')
    b, r = load(d, [], q.bytes)
    assert r.generations == q.generations and r.id == b.flashed_id
    # a build that puts its own field in the scope without it: a repack
    d, _ = flash(c, [only, ext, mod('mine', f('m_kit', 'kit', 5, inline=False))])
    _b, r = load(d, [KITS], q.bytes)
    assert r.generations['xkit'] == 1


def test_forgotten_bits_under_the_builds_first_field_repack_the_scope():
    only = mod('other', f('o_snd', 'sound', 3))
    n, _ = flash(None, [only])
    _b, p = load(n, [mod('a', f('a1', 'kit', 8, count=4)), mod('b', f('b1', 'kit', 8, count=4))])
    st, changed = ds.forget(p.state, 'a')
    assert not changed                                      # loaded: FORGET DATA is for parked ones
    _b, p = load(n, [mod('b', f('b1', 'kit', 8, count=4))], p.bytes)
    st, changed = ds.forget(p.state, 'a')
    assert changed
    c, _ = flash(n, [only, mod('mine', f('m_kit', 'kit', 5, inline=False))])
    _b, q = load(c, [mod('b', f('b1', 'kit', 8, count=4))], ds.encode(st))
    assert q.generations['xkit'] == 1                       # a's old values are in those bits


def test_the_builds_first_cold_blob_leaves_the_other_cold_scope():
    only = mod('other', f('o_snd', 'sound', 3))
    n, _ = flash(None, [only])
    glob = mod('g', blob('g_cold', 'global', 200, cold=True))
    _b, p = load(n, [glob])
    c, _ = flash(n, [only, mod('fresh', blob('f_cold', 'project', 80, cold=True))])
    _b, q = load(c, [glob], p.bytes)
    assert q.generations['cglobal'] == 0 and places(q.state['fields'], 'g') == places(p.state['fields'], 'g')
    assert q.generations['cproject'] == 1


def test_a_flashed_repack_drops_the_kept_places_and_the_loader_follows():
    a, _ = flash(None, [CHOP, OTHER])
    b, _ = flash(a, [OTHER])
    _b, p = load(b, [CHOP])
    c, _ = flash(b, [filler(b)])
    assert c['generation']['sound'] == 2
    small = mod('chop', *[x for x in CHOP['storage'] if x['sym'] != 'c_snd'])
    b2, q = load(c, [small], p.bytes)
    assert q.generations['sound'] == 2 and q.generations['kit'] == 1
    assert places(q.state['fields'], 'chop') == {k: v for k, v in places(p.state['fields'], 'chop').items() if k[1] != 'c_snd'}


def test_a_lockfile_with_no_extension_yet_takes_the_loaders_generation_0():
    only = mod('other', f('o_snd', 'sound', 3))
    n, _ = flash(None, [only])
    assert 'xsound' not in n['generation']
    b, p = load(n, [CHOP])
    assert p.generations['xproject'] == 0
    c, _ = flash(n, [CHOP, only], p.bytes)
    assert c['elekloader_store'] == 5 and c['generation']['xproject'] == 0 and c['generation']['cproject'] == 0
    assert places(c['fields'], 'chop') == places(p.state['fields'], 'chop')
    b, q = load(c, [], p.bytes)
    assert q.generations == p.generations and q.id == b.flashed_id


# ---- pool ids and machine slots --------------------------------------------------------------------

POOL = 'smpl'


def test_pool_ids_and_machine_slots_carry_over():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP])
    st = p.state
    st['pool_ids'] = [{'pool': POOL, 'mod': 'chop', 'index': 0, 'id': 29}, {'pool': POOL, 'mod': 'zed', 'index': 0, 'id': 28}]
    st['machines'] = [{'mod': 'chop', 'index': 0, 'slot': 40, 'knobs': 3}]
    c, notes = flash(n, [CHOP, OTHER], ds.encode(st))
    got, _ = store.pool_ids(c, POOL, {'chop': 1, 'new': 1}, [0, 29], avoid=c['drive'].get('pool_ids', {}).get(POOL, ()))
    assert got == {'chop': [29], 'new': [0]}, notes
    slots, _ = store.machines(c, {'chop': [3], 'new': [3]}, {39: 3, 40: 3, 41: 3})
    assert slots == {'chop': [40], 'new': [39]}
    assert 'pool_ids' not in c['drive'] and 'machines' not in c['drive']
    store.check_lock(c, AR2)


def test_an_id_a_flashed_mod_holds_stays_its_own():
    n, _ = flash(None, [OTHER])
    n['pool_ids'], n['freed_pool_ids'] = [{'pool': POOL, 'mod': 'fl', 'index': 0, 'id': 29}], []
    n['machines'], n['freed_machines'] = [{'mod': 'fl', 'index': 0, 'slot': 40, 'knobs': 3}], []
    _b, p = load(n, [CHOP])
    p.state['pool_ids'] = [{'pool': POOL, 'mod': 'chop', 'index': 0, 'id': 29}]
    p.state['machines'] = [{'mod': 'chop', 'index': 0, 'slot': 40, 'knobs': 3}]
    got, keep, _ = ds.carry(n, ds.decode(ds.encode(p.state)), AR2, CORE[AR2])
    assert got['freed_pool_ids'] == [] and got['freed_machines'] == []
    assert keep['pool_ids'] == {POOL: [29]} and keep['machines'] == [40]
    store.check_lock(got, AR2)


# ---- the files -------------------------------------------------------------------------------------

def test_the_split_files_and_the_patchers_reader_keep_the_whole_state():
    n, _ = flash(None, [OTHER])
    _b, p = load(n, [CHOP, ZED])
    st = ds.decode(p.bytes)
    st['scopes']['kit']['listed'] = 7                       # bits the build lists above the scope's mark
    whole = ds.encode(st)
    assert ds.decode(whole) == st
    lay, units = ds.split_units(whole)
    with tempfile.TemporaryDirectory() as d:
        for name, raw in (('store', lay), ('units', units), ('bad', whole[1:])):
            with open(os.path.join(d, name), 'wb') as fh:
                fh.write(raw)
        got = patch.read_drive_state(os.path.join(d, 'store'), os.path.join(d, 'units'))
        assert ds.encode(got) == whole and ds.is_state(got)
        assert patch.read_drive_store(os.path.join(d, 'store'), os.path.join(d, 'units')) == ds.reserve(st)
        try:
            patch.read_drive_state(os.path.join(d, 'bad'))
        except patch.PatchError:
            pass
        else:
            raise AssertionError('a bad file was read')


# ---- the ancestors --------------------------------------------------------------------------------

def test_the_ancestors_are_the_stores_ids_first_15_at_most():
    n, _ = flash(None, [OTHER])
    prev, ids = None, []
    for i in range(18):                                     # a new loaded field each boot: a new layout ID
        _b, p = load(n, [CHOP, mod('m', *[f('m%d' % k, 'global', 1) for k in range(i + 1)])], prev)
        prev = p.bytes
        ids.insert(0, p.id)
    assert len(ds.decode(prev)['ids']) == 15 and int(n['id'], 16) not in ds.decode(prev)['ids']
    assert p.ancestors[:14] == ids[1:15] and p.ancestors[14] == int(n['id'], 16)   # the flashed build's stays in
    c, _ = flash(n, [CHOP, OTHER], prev)
    anc = [int(x, 16) for x in c['ancestors']]
    assert len(anc) == store.MAX_ANCESTORS and anc[:2] == [ids[0], int(n['id'], 16)] and anc[2:] == ids[1:14]


def test_a_full_list_of_earlier_layouts():
    """The Rytm of the emulator's run: 15 earlier IDs before this build, whose first boot has another live ID already."""
    for full in (0, 10, 13, 14, 15):
        n, _ = flash(None, [OTHER])
        f0 = int(n['id'], 16)
        st = ds.decode(load(n, [LATE])[1].bytes)
        st['ids'] = [0x1000 + i for i in range(full)]       # none of them this build's
        st['id'], st['scopes']['sound']['gen'] = 0x2000, 8
        _b, p = load(n, [CHOP, ZED, LATE], ds.encode(st))
        assert p.id != f0 and f0 not in p.state['ids'] and f0 in p.ancestors
        c, _ = flash(n, [CHOP, OTHER], p.bytes)
        assert knows(c, f0) and knows(c, p.id) and c['generation']['sound'] == 8, full
        r = load(n, [CHOP, LATE], p.bytes)[1]               # other sets loaded before the build is flashed
        r = load(n, [CHOP, mod('more', f('m_kit', 'kit', 2, inline=True))], r.bytes)[1]
        for raw in (p.bytes, r.bytes):
            _b, q = load(c, [ZED], raw)
            assert q.generations == p.generations, full
            assert places(q.state['fields'], 'zed') == places(p.state['fields'], 'zed')
            d, notes = flash(c, [CHOP, OTHER, LATE], raw)   # and a build after that one, given either
            assert any('carries over' in x for x in notes) and d['generation'] == c['generation'], notes
            assert knows(d, f0)
            assert load(d, [ZED], raw)[1].generations == p.generations, full


def test_the_builds_own_earlier_ids_stay_when_the_list_is_cut():
    """Three builds and more, the loader's 15 earlier IDs each time: the converter needs every build's ID."""
    lock, _ = flash(None, [OTHER])
    flashed, raw = [], None
    for i in range(5):
        flashed.append(int(lock['id'], 16))
        st = ds.decode(load(lock, [CHOP], raw)[1].bytes)
        st['ids'] = [0x1000 * (i + 1) + k for k in range(15)]
        raw = load(lock, [CHOP, mod('m%d' % i, f('m_glob', 'global', 1))], ds.encode(st))[1].bytes
        flashed.append(ds.decode(raw)['id'])
        lock, notes = flash(lock, [OTHER, mod('n%d' % i, f('n_track', 'track', 1))], raw)
        assert len(lock['ancestors']) == 15
        have = [int(x, 16) for x in lock['ancestors']]
        assert all(x in have for x in flashed[-9:]), i      # each build's and the layout it took over
        gone = [x for x in flashed if x not in have]
        said = [t for t in notes if 'dropped off' in t]
        assert all('0x%08x' % x in said[0] for x in gone)
        assert bool(said) == (i > 0) and not any('0x%08x' % x in t for x in have for t in said)
    n, _ = flash(None, [OTHER])
    m, _ = flash(n, [OTHER, LATE])
    p = load(m, [CHOP], None)[1]
    assert not any('dropped off' in t for t in flash(m, [OTHER, LATE, CHOP], p.bytes)[1])


# ---- any set, any order ------------------------------------------------------------------------------

def rand_mod(rng, ident, wide):
    fs = []
    for i in range(rng.randint(1, 4)):
        sym, sc = '%s_%d' % (ident, i), rng.choice(('sound', 'kit', 'track', 'global', 'pattern', 'project'))
        kind = rng.random()
        if kind < .15:
            fs.append(f(sym, sc, rng.randint(1, 9), count=rng.randint(2, 40)))
        elif kind < .3:
            fs.append(blob(sym, rng.choice(('project', 'global')), rng.randint(1, 900), **({'cold': True} if rng.random() < .5 else {})))
        else:
            kw = {} if rng.random() < .5 else {'inline': rng.random() < .6}
            if sc in ('sound', 'kit') and rng.random() < .5:
                kw['lock'] = True
            if rng.random() < .3:
                kw['init'] = 1
            fs.append(f(sym, sc, rng.randint(1, wide), **kw))
    return mod(ident, *fs)


def test_random_switches_keep_every_value():
    """Mods go in, out, loaded, forgotten and built in at random, a build given the .store each time. While no scope is
    repacked, each mod's fields read what they wrote whenever it is there, built in or loaded."""
    seen = moved = carried = 0
    for seed in range(120):
        rng = random.Random(seed)
        dev = A4 if seed % 4 == 3 else AR2
        mods = [rand_mod(rng, 'm%d' % i, 6 if seed % 2 else 24) for i in range(5)]
        lock, raw, at, cd, gens = None, None, {}, {}, None
        for step in range(14):
            if rng.random() < .3:                           # a new version of a mod, its fields other ones
                i = rng.randrange(5)
                mods[i] = rand_mod(rng, 'm%d' % i, 6 if seed % 2 else 24)
                at = {k: v for k, v in at.items() if k[0] != 'm%d' % i}
                cd = {k: v for k, v in cd.items() if k[0] != 'm%d' % i}
            here = [m for m in mods if rng.random() < .7]
            inn = [m for m in here if rng.random() < .5]
            try:
                lock, ns = flash(lock, inn, raw, dev=dev)
                carried += any('carries over' in x for x in ns)
                b, w = base(lock, dev), ds.Want([m for m in here if m not in inn])
                if ds.fit(b, w):
                    break
            except ds.ModError:
                break
            old = raw
            p = ds.allocate(b, None if raw is None else ds.decode(raw), w)
            apart(b, p)
            again = ds.allocate(b, ds.decode(p.bytes), w)
            assert again.id == p.id and again.bytes == p.bytes, (seed, step)
            raw = p.bytes
            fs = [x for x in lock['fields'] if x['mod'] != 'core'] + p.state['fields']
            cs = lock.get('codes', []) + p.state['codes']
            g = dict(p.generations)
            if gens is not None and any(g[s] != gens.get(s, g[s]) and gens.get(s) for s in g):
                at, cd = {}, {}
                moved += 1
            assert gens is None or at == {} or reads(p, last) or old is None, (seed, step)
            for x in fs:
                k = (x['mod'], x['sym'])
                if k in at:
                    seen += 1
                    assert at[k] == (x['scope'], x['offset']), (seed, step, k, at[k], x)
                at[k] = (x['scope'], x['offset'])
            for c in cs:
                k = (c['mod'], c['sym'])
                assert cd.get(k, c['code']) == c['code'], (seed, step, k)
                cd[k] = c['code']
            if rng.random() < .3:
                gone = rng.choice(mods)['id']
                st, changed = ds.forget(p.state, gone)
                if changed:
                    raw = ds.encode(st)
                    at = {k: v for k, v in at.items() if k[0] != gone}
                    cd = {k: v for k, v in cd.items() if k[0] != gone}
            gens, last = g, p.id
    assert seen > 500 and carried > 200, (seen, moved, carried)


if __name__ == '__main__':
    bad = 0
    for name, fn in sorted(globals().items()):
        if name.startswith('test_') and callable(fn):
            try:
                fn()
                print('ok      %s' % name)
            except Exception as e:                      # noqa: BLE001
                import traceback
                bad += 1
                print('FAILED  %s: %s' % (name, e))
                if '-v' in sys.argv:
                    traceback.print_exc()
    sys.exit(1 if bad else 0)
