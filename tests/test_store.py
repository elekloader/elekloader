# SPDX-License-Identifier: GPL-2.0-or-later
"""Mod storage's lockfile and allocator, elekloader/store.py (pytest, or run
with python). Needs no stock file: js/test/store.test.ts checks the
TypeScript port against the same module's results."""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from elekloader import store                 # noqa: E402
from elekloader.elemod import ModError       # noqa: E402

DEV = 'analog-rytm-mk2'


def where(lock):
    return {f['sym']: (f['scope'], f['offset'], f['bits']) for f in lock['fields']}


def refused(fn, *args, **kw):
    try:
        fn(*args, **kw)
    except ModError as e:
        return str(e)
    raise AssertionError('not refused')


def test_a_new_lockfile_packs_from_bit_0():
    lock, _ = store.allocate(None, [('a', 'x', 'track', 4), ('a', 'y', 'track', 3),
                                    ('b', 'z', 'sound', 24)], DEV)
    assert where(lock) == {'x': ('track', 0, 4), 'y': ('track', 4, 3), 'z': ('sound', 0, 24)}
    assert lock['ancestors'] == [] and lock['id'] == '0x%08x' % store.layout_id(lock)
    assert lock['next']['track'] == 7 and lock['split'] == {'track': 2, 'pattern': 4}


def test_the_same_mods_from_no_lockfile_get_the_same_layout_and_id():
    decls = [('a', 'x', 'track', 4), ('b', 'z', 'kit', 9)]
    l1, _ = store.allocate(None, decls, DEV)
    l2, _ = store.allocate(None, list(reversed(decls)), DEV)
    assert l1 == l2
    l3, _ = store.allocate(None, decls + [('c', 'w', 'kit', 1)], DEV)
    assert l3['id'] != l1['id']


def test_an_unchanged_build_keeps_the_layout_and_its_id():
    decls = [('a', 'x', 'track', 4), ('b', 'z', 'kit', 9)]
    l1, _ = store.allocate(None, decls, DEV)
    l2, notes = store.allocate(l1, list(reversed(decls)), DEV)
    assert l2 == l1 and notes == []
    # an ID not from a hash (an older lockfile's) stays while nothing changes
    old = dict(l1, id='0x5a17c0de')
    assert store.allocate(old, decls, DEV)[0] == old


def test_fields_keep_their_place_and_new_ones_take_never_used_bits():
    l1, _ = store.allocate(None, [('a', 'x', 'pattern', 8), ('a', 'y', 'pattern', 8)], DEV)
    l2, _ = store.allocate(l1, [('a', 'y', 'pattern', 8), ('b', 'w', 'pattern', 5)], DEV)
    # x is freed; w does not reuse its bits, so w reads zero in every old project
    assert where(l2) == {'y': ('pattern', 8, 8), 'w': ('pattern', 16, 5)}
    assert [f['sym'] for f in l2['freed']] == ['x']
    assert l2['id'] == '0x%08x' % store.layout_id(l2) and l2['ancestors'] == [l1['id']]
    assert l2['generation'] == l1['generation']


def test_a_field_back_in_the_build_takes_its_old_place():
    both = [('a', 'x', 'track', 4), ('b', 'y', 'track', 4)]
    l1, _ = store.allocate(None, both, DEV)
    l2, notes = store.allocate(l1, [('b', 'y', 'track', 4)], DEV)
    assert any('gets its values back if it returns' in n for n in notes)
    lock = l2
    for _ in range(5):              # off and on, more times than the scope has spare bits for
        lock, notes = store.allocate(lock, both, DEV)
        assert where(lock) == where(l1) and lock['freed'] == [] and lock['next'] == l1['next']
        assert lock['generation'] == l1['generation']
        assert any('back at bit 0 of track storage' in n for n in notes)
        # the same layout as before it left, so the same ID, never its own ancestor
        assert lock['id'] == l1['id'] and lock['ancestors'] == [l2['id']]
        lock, _ = store.allocate(lock, [('b', 'y', 'track', 4)], DEV)
        assert lock == l2


def test_a_changed_width_is_a_new_field():
    l1, _ = store.allocate(None, [('a', 'x', 'global', 8)], DEV)
    l2, notes = store.allocate(l1, [('a', 'x', 'global', 9)], DEV)
    assert where(l2) == {'x': ('global', 8, 9)}
    assert any('changed size' in n for n in notes)
    l3, _ = store.allocate(l2, [('a', 'x', 'global', 8)], DEV)
    assert where(l3) == {'x': ('global', 0, 8)}


def test_freed_bits_count_in_the_id():
    l1, _ = store.allocate(None, [('a', 'x', 'kit', 8)], DEV)
    l2, _ = store.allocate(l1, [('a', 'x', 'kit', 8), ('b', 'y', 'kit', 8)], DEV)
    gone, _ = store.allocate(l2, [('a', 'x', 'kit', 8)], DEV)
    assert gone['next'] == l2['next'] and where(gone) == where(l1)
    assert gone['id'] not in (l1['id'], l2['id'])      # y's bits still hold y's values


def test_a_full_scope_is_repacked_under_a_new_generation():
    l1, _ = store.allocate(None, [('a', 'x', 'kit', 32), ('a', 'y', 'kit', 32)], DEV)
    l2, notes = store.allocate(l1, [('a', 'y', 'kit', 32), ('b', 'z', 'kit', 16)], DEV)
    assert l2['generation']['kit'] == l1['generation']['kit'] + 1
    assert where(l2) == {'y': ('kit', 0, 32), 'z': ('kit', 32, 16)}
    assert l2['freed'] == [] and l2['next']['kit'] == 48
    assert all(l2['generation'][s] == l1['generation'][s] for s in store.SCOPES if s != 'kit')
    assert 'a x (kit): no longer in the build, its data is dropped' in notes


def test_the_split_grows_and_moves_the_store():
    l1, _ = store.allocate(None, [('a', 'x', 'pattern', 32), ('a', 'p', 'project', 8),
                                  ('a', 't', 'track', 4)], DEV)
    l2, _ = store.allocate(l1, [('a', 'x', 'pattern', 32), ('a', 'y', 'pattern', 8),
                                ('a', 'p', 'project', 8), ('a', 't', 'track', 4)], DEV)
    assert l2['split'] == {'track': 2, 'pattern': 5}
    for s in ('pattern', 'project'):
        assert l2['generation'][s] == l1['generation'][s] + 1
    # the pattern tracks come first in the store and kept their size: they stay
    for s in ('sound', 'kit', 'global', 'track'):
        assert l2['generation'][s] == l1['generation'][s]
    assert where(l2)['t'] == where(l1)['t']


def test_what_does_not_fit_is_refused():
    assert 'sound' in refused(store.allocate, None, [('a', 'x', 'sound', 32), ('a', 'y', 'sound', 25)], DEV)
    # core-ar2 0.2 keeps 24 bits a sound, 0.3 (OS 1.74 only) 56
    # (the core named exists: on 1.73, which 0.3 is not made for, building with it says so)
    assert 'with core 0.2 (56 with core 0.3)' in refused(store.allocate, None,
                                                         [('a', 'x', 'sound', 25)], DEV, '0.2')
    # three bytes a pattern track would not fit in the store
    assert refused(store.allocate, None, [('a', 'x', 'track', 17)], DEV)
    assert 'two mods' in refused(store.allocate, None, [('a', 'x', 'kit', 1), ('b', 'x', 'kit', 1)],
                                 DEV)


def test_a_sounds_room_is_its_cores():
    assert store.capacity(DEV, {'track': 2, 'pattern': 4}, '0.2')['sound'] == 24
    assert store.capacity(DEV, {'track': 2, 'pattern': 4}, '0.3')['sound'] == 56
    assert store.capacity(DEV, {'track': 2, 'pattern': 4})['sound'] == 56
    # bits 0..23 mean the same with either core: a 0.2 build's fields keep their places with 0.3
    l2, _ = store.allocate(None, [('a', 'x', 'sound', 24)], DEV, '0.2')
    l3, notes = store.allocate(l2, [('a', 'x', 'sound', 24), ('b', 'y', 'sound', 32)], DEV, '0.3')
    assert where(l3) == {'x': ('sound', 0, 24), 'y': ('sound', 24, 32)}
    assert l3['generation']['sound'] == l2['generation']['sound']
    # a field a 0.3 build placed past bit 24 repacks the scope when built with 0.2
    back, notes = store.allocate(l3, [('b', 'y', 'sound', 8)], DEV, '0.2')
    assert where(back) == {'y': ('sound', 0, 8)} and back['generation']['sound'] == 2
    assert any('repacked' in n for n in notes)
    # and one that fits stays where it is
    l4, _ = store.allocate(None, [('a', 'x', 'sound', 8)], DEV, '0.3')
    assert store.allocate(l4, [('a', 'x', 'sound', 8)], DEV, '0.2')[0] == l4
    # the same mods rebuilt with 0.2: the repack alone moves a field, so the layout takes its new ID
    l5, _ = store.allocate(None, [('a', 'x', 'sound', 24)], DEV, '0.3')
    l6, _ = store.allocate(l5, [('b', 'y', 'sound', 8)], DEV, '0.3')
    assert where(l6) == {'y': ('sound', 24, 8)}
    l7, notes = store.allocate(l6, [('b', 'y', 'sound', 8)], DEV, '0.2')
    assert where(l7) == {'y': ('sound', 0, 8)} and l7['generation']['sound'] == l6['generation']['sound'] + 1
    assert l7['id'] == '0x%08x' % store.layout_id(l7) and l7['id'] != l6['id']
    assert l7['ancestors'][0] == l6['id'] and any('layout ID' in n for n in notes)


def test_the_analog_four_mk2s_room():
    """core-a4mk2 (mods/core-a4mk2/store.c): 32 bits a sound, 128 a kit, 64 a global
    slot, and the 4,342 bytes of the tagged store for 129 x 6 pattern tracks,
    129 patterns and the project."""
    a4 = 'analog-four-mk2'
    assert store.supports(a4)
    assert store.capacity(a4, {'track': 2, 'pattern': 4}) == {
        'sound': 32, 'kit': 128, 'global': 64, 'track': 16, 'pattern': 32,
        'project': 8 * (4342 - 774 * 2 - 129 * 4), **store.ext_spec(a4)['room'],
        **store.cold_spec(a4)['room']}                  # core-a4mk2 0.15's cold blobs
    assert 'sound' in refused(store.allocate, None, [('a', 'x', 'sound', 33)], a4)
    assert 'kit' in refused(store.allocate, None, [('a', 'x', 'kit', 32), ('a', 'y', 'kit', 32),
                                                   ('a', 'z', 'kit', 32), ('a', 'w', 'kit', 32),
                                                   ('a', 'v', 'kit', 1)], a4)
    # six tracks a pattern: three bytes a track still fit (the Rytm's 13 do not)
    lock, _ = store.allocate(None, [('a', 'x', 'track', 17)], a4)
    assert lock['split'] == {'track': 3, 'pattern': 4} and lock['device'] == a4


def test_ancestors_keep_the_newest_15():
    lock, _ = store.allocate(None, [], DEV)
    seen = [lock['id']]
    for i in range(20):
        lock, _ = store.allocate(lock, [('a', 'f%d' % i, 'project', 1)], DEV)
        seen.append(lock['id'])
    assert len(set(seen)) == 21
    assert lock['ancestors'] == list(reversed(seen[-16:-1])) and lock['id'] == seen[-1]


def test_symbols_and_the_id_table():
    l1, _ = store.allocate(None, [('a', 'x', 'track', 4), ('a', 'y', 'project', 7)], DEV)
    lock, _ = store.allocate(l1, [('a', 'x', 'track', 4), ('a', 'y', 'project', 7),
                                  ('a', 'z', 'sound', 3)], DEV)
    syms, tab = store.symbols(lock, DEV)
    assert syms['x'] == 4 << 28 | 4 << 22 | 0
    assert syms['y'] == 6 << 28 | 7 << 22 | 0
    assert syms['z'] == 1 << 28 | 3 << 22 | 0
    assert syms['__store_gen'] == 0x01010101 and syms['__store_gen2'] == 0x01010204
    assert tab == [bytes.fromhex(lock['id'][2:]), bytes.fromhex(l1['id'][2:])]


def test_a_mods_storage_declarations():
    assert store.parse_decls({'storage': [{'sym': 'a_b', 'scope': 'kit', 'bits': 32}]}) == [('a_b', 'kit', 32)]
    for bad in ([{'sym': '1x', 'scope': 'kit', 'bits': 1}], [{'sym': 'x', 'scope': 'song', 'bits': 1}],
                [{'sym': 'x', 'scope': 'kit', 'bits': 33}], [{'sym': 'x', 'scope': 'kit', 'bits': 0}],
                [{'sym': 'x', 'scope': 'kit', 'bits': 1, 'more': 1}],
                [{'sym': 'x', 'scope': 'kit', 'bits': 1}, {'sym': 'x', 'scope': 'kit', 'bits': 1}], {}):
        refused(store.parse_decls, {'storage': bad})


def test_lockfiles_it_refuses():
    good, _ = store.allocate(None, [], DEV)
    for k, v in (('elekloader_store', store.FORMAT + 1), ('device', 'digitakt'), ('id', '0x0'), ('fields', {})):
        bad = dict(good, **{k: v})
        refused(store.allocate, bad, [], DEV)


def test_cold_blobs_take_the_cold_scopes():
    """core-ar2 0.29: "cold": true on a project or global byte blob; the cold scopes start at the first one, the
    lockfile turns format 4, an area's room is the limit, and a cold scope in an older lockfile is refused."""
    R = 'analog-rytm-mk2'
    assert store.parse_decls({'storage': [{'sym': 'c', 'scope': 'global', 'bytes': 9, 'cold': True}]}) ==         [('c', 'global', 8)]
    for bad in ({'sym': 'c', 'scope': 'sound', 'bytes': 9, 'cold': True},
                {'sym': 'c', 'scope': 'project', 'bits': 8, 'cold': True},
                {'sym': 'c', 'scope': 'project', 'bytes': 9, 'cold': 1}):
        refused(store.parse_decls, {'storage': [bad]})
    lock, notes = store.allocate(None, [('m', 'c', 'cproject', 8), ('m', 'g', 'cglobal', 8)], R, '0.29',
                                 blobs={('m', 'c'): 1000, ('m', 'g'): 3})
    assert lock['elekloader_store'] == 4 and 'xsound' not in lock['generation']
    assert store.cold_geometry(lock) == {'cproject': 1000, 'cglobal': 3}
    store.check_lock(lock, R)
    refused(store.check_lock, dict(lock, elekloader_store=3), R)
    refused(store.allocate, None, [('m', 'c', 'cproject', 8)], R, '0.29')            # not a blob
    refused(store.allocate, None, [('m', 'c', 'cproject', 8)], R, '0.29', blobs={('m', 'c'): 1000 * 500 + 1})
    store.allocate(None, [('m', 'c', 'cproject', 8)], R, '0.29', blobs={('m', 'c'): 1000 * 500})
    refused(store.allocate, None, [('m', 'g', 'cglobal', 8)], R, '0.29', blobs={('m', 'g'): 64 * 500 + 1})
    # core-a4mk2 0.15 keeps them too, with the same room; 0.14 none
    A4 = 'analog-four-mk2'
    assert store.cold_spec(A4, '0.14') is None and store.cold_spec(A4, '0.15')['room'] == store.cold_spec(R)['room']
    a4, _ = store.allocate(None, [('m', 'c', 'cproject', 8)], A4, '0.15', blobs={('m', 'c'): 1000 * 500})
    assert a4['elekloader_store'] == 4 and store.cold_geometry(a4) == {'cproject': 500000, 'cglobal': 0}
    # a second cold blob is added after the first, which keeps its place
    two, _ = store.allocate(lock, [('m', 'c', 'cproject', 8), ('m', 'g', 'cglobal', 8), ('m', 'd', 'cproject', 8)],
                            R, '0.29', blobs={('m', 'c'): 1000, ('m', 'g'): 3, ('m', 'd'): 5})
    at = {f['sym']: (f['scope'], f['offset']) for f in two['fields']}
    assert at['c'] == ('cproject', 0) and at['d'] == ('cproject', 8000) and two['generation']['cproject'] == 1


def test_the_build_carries_the_lockfile():
    lock, _ = store.allocate(None, [('a', 'x', 'track', 4)], DEV)
    image = bytes(1000) + b'any image' + store.trailer(lock)
    assert store.from_image(image) == lock
    assert store.from_image(bytes(1000)) is None
    assert 'cannot be read' in refused(store.from_image, store.TRAILER + (5).to_bytes(4, 'big') + b'{nope')


def test_lockable_fields_get_codes_that_follow_them():
    d = [('a', 'x', 'sound', 7), ('a', 'y', 'sound', 8), ('b', 'z', 'sound', 3)]
    l1, _ = store.allocate(None, d, DEV, None, [('a', 'x'), ('b', 'z')])
    assert [(c['sym'], c['code']) for c in l1['codes']] == [('x', 42), ('z', 43)] and l1['next_code'] == 44
    assert store.code_entries(l1)[0] == (1 << 28 | 7 << 22 | 0).to_bytes(4, 'big') + (42).to_bytes(4, 'big')
    l2, notes = store.allocate(l1, d[:1], DEV, None, [('a', 'x')])
    assert l2['freed_codes'] == [{'mod': 'b', 'sym': 'z', 'code': 43}]
    l3, notes = store.allocate(l2, d, DEV, None, [('a', 'x'), ('b', 'z')])
    assert 'b z: back with lock code 43' in notes and l3['id'] == l1['id']
    store.check_lock(l3, DEV)


def test_ccs_follow_their_fields_and_not_the_layout():
    d = [('a', 'x', 'sound', 7), ('b', 'z', 'sound', 3)]
    xz = [('a', 'x'), ('b', 'z')]
    l1, _ = store.allocate(None, d, DEV, None, xz, xz)
    assert [(c['sym'], c['cc']) for c in l1['ccs']] == [('x', 8), ('z', 9)]
    assert store.cc_entries(l1)[1] == (1 << 28 | 3 << 22 | 7).to_bytes(4, 'big') + (9).to_bytes(4, 'big')
    l0, _ = store.allocate(None, d, DEV, None, xz)
    assert l1['id'] == l0['id']                     # a CC is not where data is
    l2, notes = store.allocate(l1, [('a', 'x', 'sound', 9), d[1]], DEV, None, xz, xz)
    assert l2['codes'][-1]['code'] == 44 and l2['ccs'] == l1['ccs']
    l3, notes = store.allocate(l2, d[1:], DEV, None, xz[1:], xz[1:])
    assert l3['freed_ccs'] == [{'mod': 'a', 'sym': 'x', 'cc': 8}]
    store.check_lock(l3, DEV)
    assert 'only a lockable field' in refused(store.parse_decls,
                                              {'storage': [{'sym': 's', 'scope': 'sound', 'bits': 3, 'cc': True}]})
    assert 'no lock code' in refused(store.check_lock, dict(store.fresh(DEV), ccs=[{'mod': 'a', 'sym': 'x', 'cc': 8}],
                                                            freed_ccs=[]), DEV)


def test_a_lockfile_without_lockable_fields_keeps_its_id():
    l1, _ = store.allocate(None, [('a', 'x', 'kit', 4)], DEV)
    l2, _ = store.allocate(l1, [('a', 'x', 'kit', 4)], DEV, None, [])
    assert l2 == l1 and 'codes' not in l2


def test_only_sound_and_kit_fields_can_be_lockable():
    assert 'only sound and kit fields' in refused(store.parse_decls,
                                                  {'storage': [{'sym': 'g', 'scope': 'global', 'bits': 3, 'lock': True}]})


def test_a_field_with_an_init_is_kept_xored_and_its_init_is_part_of_the_layout():
    """"init" (core-ar2 0.10): kept with the field in the lockfile (format 2), in the descriptor's
    bits 16..21 as a slot of core_field_inits, and part of the layout ID."""
    assert store.parse_inits({'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 7, 'init': 100},
                                          {'sym': 'b', 'scope': 'kit', 'bits': 7, 'init': 0}]}) == {'a': 100}
    refused(store.parse_decls, {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 7, 'init': 128}]})
    plain, _ = store.allocate(None, [('m', 'a', 'kit', 7)], DEV)
    inited, _ = store.allocate(None, [('m', 'a', 'kit', 7)], DEV, inits={('m', 'a'): 100})
    assert plain['elekloader_store'] == 1 and inited['elekloader_store'] == 2
    assert inited['fields'][0]['init'] == 100 and inited['id'] != plain['id']
    syms, _ = store.symbols(inited, DEV)
    assert syms['a'] == 2 << 28 | 7 << 22 | 1 << 16 | 0
    assert store.init_entries(inited) == [(100).to_bytes(4, 'big')]
    assert store.symbols(plain, DEV)[0]['a'] == 2 << 28 | 7 << 22
    assert store.parse_locks({'storage': [{'sym': 's', 'scope': 'sound', 'bits': 3, 'lock': True},
                                          {'sym': 't', 'scope': 'sound', 'bits': 3}]}) == ['s']



def test_a_handle_field_is_placed_like_any_and_listed_in_core_handles():
    """"handle": true (core-ar2 0.11): not in the lockfile, not part of the layout; core_handles lists
    the handle fields' descriptors in the lockfile's order. A handle has no lock and no init."""
    doc = {'storage': [{'sym': 'h', 'scope': 'project', 'bits': 16, 'handle': True},
                       {'sym': 'k', 'scope': 'kit', 'bits': 4, 'handle': False}]}
    assert store.parse_handles(doc) == ['h'] and store.parse_decls(doc) == [('h', 'project', 16), ('k', 'kit', 4)]
    d = [('m', 'k', 'kit', 4), ('m', 'h', 'project', 16)]
    lock, _ = store.allocate(None, d, DEV)
    assert 'handle' not in json.dumps(lock)
    syms, _ = store.symbols(lock, DEV)
    assert store.handle_entries(lock, [('m', 'h')]) == [syms['h'].to_bytes(4, 'big')]
    assert store.handle_entries(lock) == []
    assert 'cannot be lockable' in refused(store.parse_decls, {'storage': [
        {'sym': 'h', 'scope': 'sound', 'bits': 8, 'lock': True, 'handle': True}]})
    assert 'has no init' in refused(store.parse_decls, {'storage': [
        {'sym': 'h', 'scope': 'kit', 'bits': 8, 'init': 1, 'handle': True}]})
    assert 'true or false' in refused(store.parse_decls, {'storage': [
        {'sym': 'h', 'scope': 'kit', 'bits': 8, 'handle': 1}]})


A4 = 'analog-four-mk2'


def test_a4_codes_are_per_track_kind():
    """core-a4mk2 0.5: a sound field's code is the synth tracks', a kit field's the FX track's, or the CV
    track's with "track": "cv", each kind from 0x70; a field that changes kind gets a new code, and a
    17th field of a kind is refused."""
    decls = [('a', 's', 'sound', 7), ('a', 'k', 'kit', 7), ('a', 'c', 'kit', 7)]
    locks = [('a', 's'), ('a', 'k'), ('a', 'c')]
    l1, _ = store.allocate(None, decls, A4, None, locks, (), cvs=[('a', 'c')])
    assert [(c['sym'], c['code'], c['kind']) for c in l1['codes']] == \
        [('s', 0x70, 'synth'), ('k', 0x70, 'fx'), ('c', 0x70, 'cv')]
    assert l1['next_code'] == {'synth': 0x71, 'fx': 0x71, 'cv': 0x71}
    assert [int.from_bytes(e[4:], 'big') for e in store.code_entries(l1)] == [0x70, 0x70, 0x70 | store.CV_FLAG]
    l2, _ = store.allocate(l1, decls, A4, None, locks, (), cvs=[('a', 'c')])
    assert l2 == l1
    l3, _ = store.allocate(l1, decls, A4, None, locks, (), cvs=[])
    assert [(c['sym'], c['code'], c['kind']) for c in l3['codes']] == \
        [('s', 0x70, 'synth'), ('k', 0x70, 'fx'), ('c', 0x71, 'fx')] and l3['id'] != l1['id']
    many = [('m', 'f%d' % i, 'kit', 1) for i in range(17)]
    store.allocate(None, many[:16], A4, None, [d[:2] for d in many[:16]])
    assert 'more than 16 lockable parameters on the FX track' in \
        refused(store.allocate, None, many, A4, None, [d[:2] for d in many])


def test_a4_ccs():
    """core-a4mk2 0.5: a synth field's CC comes first from those the FX and CV tables map, a kit field's (FX or
    CV) only from those every kind leaves free."""
    decls = [('m', 's', 'sound', 7), ('m', 'k', 'kit', 7), ('m', 'c', 'kit', 7)]
    locks = [('m', 's'), ('m', 'k'), ('m', 'c')]
    l1, _ = store.allocate(None, decls, A4, None, locks, locks, cvs=[('m', 'c')])
    assert [(c['sym'], c['cc']) for c in l1['ccs']] == [('s', 12), ('c', 35), ('k', 36)]
    assert len(store.cc_entries(l1)) == 3


def test_a4_flags():
    """On the A4 "lfo" is refused (every source is a destination of a "mod" field), "mod" is taken on
    a kit field, and "cc" is taken (core-a4mk2 0.5's CC pool); the Rytm has no CV track."""
    scopes = {('m', 'a'): 'sound', ('m', 'k'): 'kit'}
    store.check_flags(A4, scopes, (), [('m', 'a'), ('m', 'k')], [('m', 'k')])
    assert '"lfo" is the Analog Rytm MKII' in refused(store.check_flags, A4, scopes, [('m', 'a')])
    store.check_flags(A4, scopes, (), (), (), [('m', 'a'), ('m', 'k')])
    assert 'has no CV track' in refused(store.check_flags, 'analog-rytm-mk2', scopes, (), (), [('m', 'k')])
    assert 'the FX track has no routes' in refused(store.check_flags, 'analog-rytm-mk2', scopes, (), [('m', 'k')])
    assert store.parse_cvs({'storage': [{'sym': 'c', 'scope': 'kit', 'bits': 3, 'lock': True, 'track': 'cv'}]}) == ['c']
    refused(store.parse_decls, {'storage': [{'sym': 'c', 'scope': 'sound', 'bits': 3, 'lock': True, 'track': 'cv'}]})


def test_knob_ids_follow_their_mods_and_not_the_layout():
    lock = store.fresh(DEV)
    lid = lock['id']
    base, notes = store.knobs(lock, {'b': 4, 'a': 2}, 555, [(560, 573)])
    assert base == {'a': 555, 'b': 574} and lock['next_knob'] == 578       # a fits under 560, b past 573
    assert notes == ['a: knob ids 555..556', 'b: knob ids 574..577']
    assert store.layout_id(lock) == store.layout_id(store.fresh(DEV)) and lock['id'] == lid
    store.check_lock(lock, DEV)
    base, notes = store.knobs(lock, {'b': 4, 'a': 2}, 555, [(560, 573)])
    assert base == {'a': 555, 'b': 574} and notes == []                     # the same build: the same ids
    base, notes = store.knobs(lock, {'b': 4}, 555, [(560, 573)])           # a leaves: its ids are kept
    assert base == {'b': 574} and lock['freed_knobs'] == [{'mod': 'a', 'first': 555, 'count': 2}]
    assert notes == ['a: knob ids 555..556 freed, and kept for it until the unused ids run out']
    base, notes = store.knobs(lock, {'b': 4, 'c': 1}, 555, [(560, 573)])   # c takes never-used ids
    assert base == {'b': 574, 'c': 578}
    base, notes = store.knobs(lock, {'a': 2, 'b': 6, 'c': 1}, 555, [(560, 573)])
    assert base == {'a': 555, 'b': 579, 'c': 578}                          # a back; b grew past c
    assert notes == ['a: back with knob ids 555..556', 'b: knob ids 579..584']
    base, _ = store.knobs(lock, {'a': 2, 'b': 5, 'c': 1}, 555, [(560, 573)])
    assert base['b'] == 579                                                 # b shrank: same first id
    store.check_lock(lock, DEV)


def test_knob_ids_run_out_then_freed_runs_are_given_again():
    lock = {}
    store.knobs(lock, {'a': 4, 'b': 4}, 10, (), top=20)
    store.knobs(lock, {'b': 4}, 10, (), top=20)
    base, notes = store.knobs(lock, {'b': 4, 'c': 4}, 10, (), top=20)    # 18..21 is past 20
    assert base == {'b': 14, 'c': 10} and lock['freed_knobs'] == []
    assert notes == ['knob ids freed by a given out again', 'c: knob ids 10..13']
    assert refused(store.knobs, {}, {'d': 30}, 10, (), 20) == \
        'd asks for 30 knob ids, and ids 10..20 have no run that long free'


def test_knob_lockfiles_it_refuses():
    lock = store.fresh(DEV)
    store.knobs(lock, {'a': 2, 'b': 2}, 555)
    for edit in (lambda l: l.update(next_knob=556), lambda l: l['knobs'][1].update(first=556),
                 lambda l: l['knobs'].append(dict(l['knobs'][0])), lambda l: l.update(freed_knobs={})):
        bad = json.loads(json.dumps(lock))
        edit(bad)
        assert refused(store.check_lock, bad, DEV).startswith('lockfile: ')


SLOTS = {34: 3, 35: 8, 36: 8, 43: 5, 45: 4}


def test_machine_slots_follow_their_mods_and_run_out_then_freed_ones_are_given_again():
    lock = {}
    got, notes = store.machines(lock, {'a': [8, 4], 'b': [5]}, SLOTS, {36})
    assert got == {'a': [35, 45], 'b': [43]}
    assert notes == ['a: machine 0 in slot 35', 'a: machine 1 in slot 45', 'b: machine 0 in slot 43']
    got, notes = store.machines(lock, {'b': [5], 'c': [3]}, SLOTS, {36})      # a out: its slots kept for it
    assert got == {'b': [43], 'c': [34]} and len(lock['freed_machines']) == 2
    got, notes = store.machines(lock, {'b': [5], 'c': [3], 'd': [8]}, SLOTS, {36})  # 35 is all that is left
    assert got == {'b': [43], 'c': [34], 'd': [35]}
    assert notes == ['machine slots freed by a given out again', 'd: machine 0 in slot 35']
    got, notes = store.machines(lock, {'b': [8]}, SLOTS, ())    # b needs more knobs: it moves, and says so
    assert got == {'b': [36]} and any(n.startswith('b: machine 0 needs 8 knobs, which slot 43 has not') for n in notes)
    assert refused(store.machines, {}, {'e': [9]}, SLOTS, ()) == \
        'e asks for a machine with 9 knobs, and no machine slot with that many is free'


def test_machine_lockfiles_it_refuses():
    lock = store.fresh(DEV)
    store.machines(lock, {'a': [8, 8]}, SLOTS)
    store.check_lock(json.loads(json.dumps(lock)), DEV)
    for edit in (lambda l: l['machines'][1].update(slot=35), lambda l: l['machines'][1].update(index=0),
                 lambda l: l['machines'][0].pop('knobs'), lambda l: l.update(freed_machines={}),
                 lambda l: l['machines'][0].update(slot='35')):
        bad = json.loads(json.dumps(lock))
        edit(bad)
        assert refused(store.check_lock, bad, DEV).startswith('lockfile: ')


def test_pool_ids_follow_their_mods_and_run_out_then_freed_ones_are_given_again():
    lock = {}
    got, notes = store.pool_ids(lock, 'smpl', {'a': 2, 'b': 1}, [1, 4])
    assert got == {'a': [1, 2], 'b': [3]}
    got, notes = store.pool_ids(lock, 'other', {'a': 1}, [10, 10])           # pools are apart
    assert got == {'a': [10]}
    got, notes = store.pool_ids(lock, 'smpl', {'b': 1, 'c': 1}, [1, 4])       # a out: 1, 2 kept for it
    assert got == {'b': [3], 'c': [4]} and len(lock['freed_pool_ids']) == 2
    got, notes = store.pool_ids(lock, 'smpl', {'b': 1, 'c': 1, 'd': 1}, [1, 4])
    assert got == {'b': [3], 'c': [4], 'd': [1]} and notes[0] == 'pool smpl: ids freed by a given out again'
    assert refused(store.pool_ids, {}, 'smpl', {'e': 5}, [1, 4]) == \
        'e asks for more ids from the pool smpl than it has free (1..4)'


def test_pool_lockfiles_it_refuses():
    lock = store.fresh(DEV)
    store.pool_ids(lock, 'smpl', {'a': 2}, [1, 4])
    store.check_lock(json.loads(json.dumps(lock)), DEV)
    for edit in (lambda l: l['pool_ids'][1].update(id=1), lambda l: l['pool_ids'][1].update(index=0),
                 lambda l: l['pool_ids'][0].pop('pool'), lambda l: l.update(freed_pool_ids={}),
                 lambda l: l['pool_ids'][0].update(id='1')):
        bad = json.loads(json.dumps(lock))
        edit(bad)
        assert refused(store.check_lock, bad, DEV).startswith('lockfile: ')



SC = [('sc', 'arp', 'sound', 10), ('sc', 'tag', 'sound', 14)]
SC_PINS = {('sc', 'arp'): 30, ('sc', 'tag'): 42}


def test_a_pinned_field_is_placed_at_its_offset_and_others_fill_the_gaps():
    lock, notes = store.allocate(None, SC, DEV, '0.19', pins=SC_PINS)
    assert where(lock) == {'arp': ('sound', 30, 10), 'tag': ('sound', 42, 14)} and lock['next']['sound'] == 56
    lock, notes = store.allocate(lock, SC + [('o', 'x', 'sound', 8), ('o', 'y', 'sound', 2)], DEV, '0.19',
                                 pins=SC_PINS)
    assert where(lock)['x'] == ('sound', 0, 8) and where(lock)['y'] == ('sound', 8, 2), lock
    assert lock['generation']['sound'] == 1 and not any('repacked' in n for n in notes), notes
    kit = [('fx', 'w%d' % i, 'kit', 16) for i in range(4)]
    lock, _ = store.allocate(None, kit, DEV, None, pins={k[:2]: 16 * i for i, k in enumerate(kit)})
    assert [f['offset'] for f in lock['fields']] == [0, 16, 32, 48]


def test_a_repack_keeps_the_pins():
    """Another mod's new field that fits no gap repacks the scope: the pinned fields stay put."""
    lock, _ = store.allocate(None, SC + [('o', 'x', 'sound', 20)], DEV, '0.19', pins=SC_PINS)
    lock, notes = store.allocate(lock, SC + [('o', 'y', 'sound', 20)], DEV, '0.19', pins=SC_PINS)
    assert any('repacked (generation 2)' in n for n in notes), notes
    assert where(lock) == {'y': ('sound', 0, 20), 'arp': ('sound', 30, 10), 'tag': ('sound', 42, 14)}
    store.check_lock(json.loads(json.dumps(lock)), DEV)


def test_a_pin_on_a_fields_bits_or_a_freed_fields_repacks_the_scope():
    lock, _ = store.allocate(None, [('a', 'z', 'sound', 8)], DEV, '0.19')
    lock2, notes = store.allocate(lock, [('a', 'z', 'sound', 8)] + SC, DEV, '0.19',
                                  pins={('sc', 'arp'): 0, ('sc', 'tag'): 42})
    assert where(lock2)['arp'] == ('sound', 0, 10) and where(lock2)['z'] == ('sound', 10, 8), notes
    assert lock2['generation']['sound'] == 2
    lock3, _ = store.allocate(lock, [], DEV, '0.19')                  # z freed: its bits keep its values
    lock4, notes = store.allocate(lock3, SC, DEV, '0.19', pins={('sc', 'arp'): 4, ('sc', 'tag'): 42})
    assert lock4['generation']['sound'] == 2 and lock4['freed'] == [], notes


def test_a_pin_that_changes_moves_the_field():
    lock, _ = store.allocate(None, SC, DEV, '0.19', pins=SC_PINS)
    moved, notes = store.allocate(lock, SC, DEV, '0.19', pins={('sc', 'arp'): 16, ('sc', 'tag'): 42})
    assert where(moved)['arp'] == ('sound', 16, 10) and 'sc arp (sound): moved to its offset, its data is dropped' \
        in notes, notes
    same, notes = store.allocate(moved, SC, DEV, '0.19', pins={('sc', 'tag'): 42})   # no pin: it stays
    assert same['id'] == moved['id'] and notes == [], notes


def test_pins_it_refuses():
    assert refused(store.allocate, None, SC, DEV, '0.19', (), (), None, (), None,
                   {('sc', 'arp'): 30, ('sc', 'tag'): 35}) == \
        'the storage fields arp (sc, bits 30..39) and tag (sc, bits 35..48) are both pinned on bits 35..39 of ' \
        'sound storage'
    assert refused(store.allocate, None, SC, DEV, '0.2', (), (), None, (), None, SC_PINS) == \
        'sc: storage field arp: offset 30 with 10 bits ends past the 24 bits of sound storage the ' \
        'analog-rytm-mk2 keeps for mods with core 0.2 (56 with core 0.3)'
    assert refused(store.allocate, None, SC, DEV, '0.19', (), (), None, (), None,
                   {('sc', 'arp'): 30, ('sc', 'tag'): 50}) == \
        'sc: storage field tag: offset 50 with 14 bits ends past the 56 bits of sound storage the ' \
        'analog-rytm-mk2 keeps for mods'
    assert refused(store.allocate, None, SC + [('o', 'x', 'sound', 8), ('o', 'y', 'sound', 23)], DEV, '0.19',
                   (), (), None, (), None, SC_PINS) == \
        "the mods' sound fields do not fit in the 56 bits of sound storage the analog-rytm-mk2 has, their " \
        'pinned fields at their offsets'
    for bad in (-1, '30', True, 1.5):
        assert 'offset' in refused(store.parse_decls, {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3,
                                                                    'offset': bad}]})
    assert store.parse_offsets({'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'offset': 30},
                                            {'sym': 'b', 'scope': 'sound', 'bits': 3}]}) == {'a': 30}


def test_extension_fields_get_their_own_scopes_and_a_format_3_lockfile():
    # core-ar2 0.28: a field not declared inline goes to its scope's extension; a lockfile with none keeps
    # its format, its scopes and its ID
    plain, _ = store.allocate(None, [('a', 'x', 'sound', 4)], DEV)
    assert store.scopes_of(plain) == store.SCOPES and plain['elekloader_store'] == 1
    assert store.ext_geometry(plain, DEV) is None
    lock, _ = store.allocate(plain, [('a', 'x', 'sound', 4), ('a', 'big', 'xsound', 32), ('a', 'p', 'xtrack', 9),
                                     ('core', 'core_xh_sound', 'sound', 12)], DEV)
    assert lock['elekloader_store'] == 3 and store.scopes_of(lock) == store.SCOPES + store.XSCOPES
    assert where(lock)['big'] == ('xsound', 0, 32) and where(lock)['x'] == ('sound', 0, 4)
    assert lock['ancestors'] == [plain['id']]
    store.check_lock(json.loads(store.dumps(lock)), DEV)
    geo = store.ext_geometry(lock, DEV)
    assert geo['size']['xsound'] == 4 and geo['size']['xtrack'] == 2
    # as many records as the live items can name at once: 126 sound records to a sector, 252 track records;
    # each scope from a sector of its own
    assert geo['record']['track'] == 2 and geo['count']['track'] == 131 * 13 and geo['count']['pattern'] == 0
    assert geo['count']['sound'] == 2 * 128 * 12 + 128 + 2 * 12 == 3224 and geo['count']['kit'] == 0
    assert geo['at'] == {'project': 0, 'global': 0, 'sound': 0, 'kit': 26 * 504, 'pattern': 26 * 504,
                         'track': 26 * 504}
    assert geo['sectors'] == 1 + 26 + 7
    # in RAM the records run back to back (no card filler), then the sector map, then the clipboard's stash (its
    # largest item, here a kit's 12 sounds), then the write runs' staging
    assert geo['packed'] == 3224 * 4 + 131 * 13 * 2
    assert geo['clip'] == 12 * 4 and geo['ram'] == 16304 + 80 + 48 + 512 * store.EXT_RUN
    # the scopes share the 2 MiB: a record may take up to 16 sectors in any scope, the total refuses
    wide, _ = store.allocate(None, [('a', 'k%03d' % i, 'xkit', 32) for i in range(300)], DEV)
    assert store.ext_geometry(wide, DEV)['record']['kit'] == 1200
    assert 'sectors of a project' in refused(store.allocate, None,
                                             [('a', 'k%04d' % i, 'xkit', 32) for i in range(2016)], DEV)
    # no extension field crosses a sector's 4032 bits
    paged, _ = store.allocate(None, [('a', 'f%03d' % i, 'xproject', 32) for i in range(125)]
                              + [('a', 'g', 'xproject', 31), ('a', 'h', 'xproject', 2)], DEV)
    assert where(paged)['g'] == ('xproject', 4000, 31) and where(paged)['h'] == ('xproject', 4032, 2)
    syms, _t = store.symbols(lock, DEV)
    assert syms['big'] >> 28 == 7 and syms['__xsz1'] == 4 << 16 and syms['__xsz3'] == 2 << 16
    assert syms['__xgen2'] & 0xffff == geo['sectors']
    assert store.ext_spec(DEV, '0.26') is None and store.ext_spec(DEV, '0.28') is not None
    # core-a4mk2 0.14: the A4's, 6 tracks a pattern, an 11-bit sound handle in its 32 sound bits, and the records
    # its items name at once: 1160 sounds (4 a kit), 258 kits, 131 patterns
    a4 = 'analog-four-mk2'
    assert store.ext_spec(a4, '0.13') is None and store.ext_spec(a4, '0.14') is not None
    lock4, _ = store.allocate(None, [('a', 'big', 'xsound', 32), ('a', 'p', 'xtrack', 9),
                                     ('core', 'core_xh_sound', 'sound', 11), ('core', 'core_xh_pattern', 'pattern', 8)],
                              a4, '0.14')
    geo4 = store.ext_geometry(lock4, a4)
    assert geo4['count']['sound'] == 2 * 128 * 4 + 128 + 2 * 4 and geo4['count']['track'] == 131 * 6
    assert geo4['count']['pattern'] == 0 and geo4['at']['kit'] == 10 * 504 and geo4['sectors'] == 1 + 10 + 4
    assert geo4['clip'] == 4 * 4                # a kit's 4 sounds
    # (core-a4mk2 0.14) in RAM the records packed (1160 x 4 + 786 x 2 bytes), the sector map (2 bytes a sector), the
    # clip, then a copied track's record and the one its paste replaced, then the write runs' staging
    assert geo4['packed'] == 1160 * 4 + 786 * 2
    assert geo4['ram'] == 6224 + 32 + 16 + 2 * 16 + 512 * store.EXT_RUN
    assert store.parse_inline({'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'inline': True},
                                           {'sym': 'b', 'scope': 'sound', 'bits': 3},
                                           {'sym': 'c', 'scope': 'sound', 'bits': 3, 'inline': False},
                                           {'sym': 'd', 'scope': 'sound', 'bits': 3, 'inline': 'prefer'}]})         == {'a': True, 'b': 'prefer', 'c': False, 'd': 'prefer'}
    assert 'or "prefer"' in refused(store.parse_decls, {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3,
                                                                      'inline': 'yes'}]})


def test_array_elements_never_cross_a_sector_payload():
    # core-ar2 0.28: element e of an array at first + e // per * 4032 + e % per * bits (mods/core-ar2/extio.c's
    # where), per = 4032 // bits; the span the allocator gives it ends at its last element
    page = 8 * store.EXT_PAYLOAD
    for bits in (1, 7, 20, 31, 32, 63):
        for count in (1, 2, page // bits, page // bits + 1, 3 * (page // bits) + 5):
            per = page // bits
            at = [e // per * page + e % per * bits for e in range(count)]
            assert all(a // page == (a + bits - 1) // page for a in at), (bits, count)
            assert store._span_of(bits, count) == at[-1] + bits, (bits, count)
    lock, _ = store.allocate(None, [('a', 'x', 'xtrack', 8), ('a', 'arr', 'xtrack', 20)], DEV, '0.28',
                             counts={('a', 'arr'): 300})
    f = {g['sym']: g for g in lock['fields']}
    assert f['arr']['offset'] % page == 0 and f['arr']['count'] == 300     # past a payload: from a payload's start
    assert 'past its' not in str(lock) and store.field_entries(lock)[0][:1] == bytes([0xa1])


def test_prefer_fields_go_inline_while_there_is_room():
    # core-ar2 0.28 (decided 2026-12-09): a field with no "inline" key prefers the item's spare bits (56 a sound
    # here), then its extension record; true needs the spare bits, false takes the extension
    P = store.PREFER
    decls = [('a', 's1', 'sound', 20), ('a', 's2', 'sound', 20), ('a', 's3', 'sound', 20), ('a', 'k', 'kit', 8),
             ('a', 'x', 'kit', 4)]
    where = {('a', 'x'): False}
    got, notes = store.place(None, decls, where, DEV, 'core', '0.28')
    sc = {d[1]: d[2] for d in got}
    assert sc['s1'] == sc['s2'] == 'sound' and sc['s3'] == 'xsound', sc
    assert sc['k'] == 'kit' and sc['x'] == 'xkit' and sc['core_xh_sound'] == 'sound' and sc['core_xh_kit'] == 'kit'
    assert sc['core_x_id'] == 'project'
    assert any('s3' in n and 'extension record' in n for n in notes)
    # 12 bits of handle + 20 + 20 = 52 of 56
    lock, _ = store.allocate(None, got, DEV, '0.28', pins=store.ext_pins(got, {}, 'core'))
    # the next build keeps each where it is, even with room freed: s1 gone, s3 stays in the extension
    got2, _ = store.place(lock, [d for d in decls if d[1] != 's1'], where, DEV, 'core', '0.28')
    assert {d[1]: d[2] for d in got2}['s3'] == 'xsound'
    # an "inline": true field that needs a prefer field's bits moves it to the extension (converted at load)
    got3, notes3 = store.place(lock, decls + [('b', 't', 'sound', 20)], {**where, ('b', 't'): True}, DEV,
                               'core', '0.28')
    sc3 = {d[1]: d[2] for d in got3}
    assert sc3['t'] == 'sound' and [sc3['s1'], sc3['s2']].count('xsound') == 1 and sc3['s3'] == 'xsound'
    assert any('"inline": true' in n for n in notes3)
    # one that can't fit even so is refused
    assert 'bits of sound storage' in refused(store.place, lock, decls + [('b', 't', 'sound', 60)],
                                              {**where, ('b', 't'): True}, DEV, 'core', '0.28')


def test_moved_fields_keep_where_they_were():
    # core-ar2 0.28: a field moved into its scope's extension, or displaced by the handle's pin at bit 0,
    # keeps its old place, generation and split in the lockfile's "moves", for the core to convert old items
    old, _ = store.allocate(None, [('a', 'x', 'sound', 4), ('a', 'y', 'sound', 6), ('a', 'p', 'pattern', 3)], DEV)
    decls = [('a', 'x', 'xsound', 4), ('a', 'y', 'sound', 6), ('a', 'p', 'pattern', 3),
             ('core', 'core_xh_sound', 'sound', 12)]
    pins = {('core', 'core_xh_sound'): 0}
    lock, notes = store.allocate(old, decls, DEV, None, (), (), None, (), None, pins, True)
    ms = {m['sym']: m for m in lock['moves']}
    assert set(ms) == {'x', 'y'}                       # p stays: its scope kept its generation
    assert ms['x'] == {'mod': 'a', 'sym': 'x', 'scope': 'sound', 'offset': 0, 'bits': 4, 'generation': 1,
                       'split': dict(old['split'])}
    assert ms['y']['offset'] == 4 and where(lock)['y'] == ('sound', 12, 6) and lock['generation']['sound'] == 2
    assert any('a x: moved from bit 0 of sound storage (generation 1)' in n for n in notes)
    assert store.layout_id(lock) == int(lock['id'], 16)  # not part of the layout
    store.check_lock(json.loads(store.dumps(lock)), DEV)
    e = store.move_entries(lock)
    d = store.descriptors(lock)
    assert e[0] == (1 << 28 | 4 << 22 | 0).to_bytes(4, 'big') + (1 << 24 | old['split']['track'] << 8
                                                                 | old['split']['pattern']).to_bytes(4, 'big')         + d[('a', 'x')].to_bytes(4, 'big')
    # the next build keeps them while their field has the same width; without the core's table, none
    again, _ = store.allocate(lock, decls, DEV, None, (), (), None, (), None, pins, True)
    assert again['moves'] == lock['moves']
    resized, _ = store.allocate(lock, [('a', 'x', 'xsound', 5)] + decls[1:], DEV, None, (), (), None, (), None,
                                pins, True)
    assert [m['sym'] for m in resized['moves']] == ['y']
    plain, _ = store.allocate(old, decls, DEV, None, (), (), None, (), None, pins)
    assert 'moves' not in plain
    bad = json.loads(store.dumps(lock))
    bad['moves'][0]['generation'] = 0
    assert 'moves' in refused(store.check_lock, bad, DEV)


if __name__ == '__main__':
    for name, fn in sorted(globals().items()):
        if name.startswith('test_'):
            fn()
            print('ok', name)
