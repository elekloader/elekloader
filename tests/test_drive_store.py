# SPDX-License-Identifier: GPL-2.0-or-later
"""+Drive storage (elekloader/drive_store.py): the boot allocator's twin and /mods/.store (pytest, or run
with python). Needs no firmware: the flashed builds are made-up Bases of the Analog Rytm MKII's rooms.
With ELEKLOADER_DRIVE_BUILD=<a built .syx that carries the Drive Loader> it also reads a real build's
Base, from the image and from its descriptor alone.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from elekloader import desc, drive, store                    # noqa: E402
from elekloader import drive_store as ds                      # noqa: E402
from elekloader.elemod import ModError                        # noqa: E402

DEV = 'analog-rytm-mk2'
ROOM = {'sound': 56, 'kit': 64, 'global': 40, 'track': 16, 'pattern': 32, 'project': 3776}
FID = 0x5a17c0de


def base(used=None, gen=None, codes=(), ccs=(), inits=0, spare=32, fid=FID, room=None, live=False):
    used, gen, room = used or {}, gen or {}, dict(ROOM, **(room or {}))
    return ds.Base(DEV, {s: (room[s], used.get(s, 0), gen.get(s, 1)) for s in store.SCOPES}, fid, [0x1234],
                   codes, ccs, inits, {t: spare for t in ds.TABLES}, live_dst=live)


def mod(ident, *fields):
    return {'id': ident, 'storage': [dict(f) for f in fields]}


def f(sym, scope, bits, **kw):
    return dict({'sym': sym, 'scope': scope, 'bits': bits}, **kw)


DUCK = mod('duck', f('duck_src', 'kit', 4, lock=True, cc=True), f('duck_amt', 'kit', 28, lock=True, init=5))
LFO = mod('lfo-rnd', f('lr_a', 'sound', 16, lock=True, lfo=True))
KLFO = mod('kit-lfo', f('kl_a', 'kit', 8, lock=True, lfo=True))
FX = mod('fx-sends', f('fx_k', 'kit', 25), f('fx_k2', 'kit', 24), f('fx_s', 'sound', 7, lock=True, cc=True))
VDAC = mod('voice-dac', f('vd_s', 'sound', 32), f('vd_s2', 'sound', 7), f('vd_g', 'global', 1))


def place(b, prev, *mods):
    return ds.allocate(b, prev, ds.Want(list(mods)))


def where(p):
    return {'%s/%s' % k: (d >> 28, d >> 22 & 63, d & 0xFFFF) for k, d in p.descriptors.items()}


def test_a_set_with_no_storage_keeps_the_flashed_layout():
    p = place(base(), None)
    assert p.id == FID and p.ancestors == [0x1234] and p.state['ids'] == []
    assert p.generations == {s: 1 for s in store.SCOPES}
    assert ds.decode(p.bytes) == p.state


def test_fields_go_into_the_free_bits_from_the_top_down():
    b = base(used={'sound': 20, 'kit': 8})
    p = place(b, None, DUCK, LFO)
    # by (mod id, symbol), each below the last: the flashed build grows from its used bits up
    assert where(p) == {'duck/duck_amt': (2, 28, 36), 'duck/duck_src': (2, 4, 32), 'lfo-rnd/lr_a': (1, 16, 40)}
    assert p.state['scopes']['kit']['low'] == 32 and p.state['scopes']['sound']['low'] == 40
    assert p.id != FID and p.ancestors == [FID, 0x1234]
    assert p.init_entries == [(5).to_bytes(4, 'big')]
    assert p.descriptors[('duck', 'duck_amt')] >> 16 & 63 == 1            # its init's slot


def test_init_slots_follow_the_build_s_own():
    p = place(base(inits=3), None, DUCK)
    assert p.descriptors[('duck', 'duck_amt')] >> 16 & 63 == 4


def test_the_same_inputs_give_the_same_bytes_and_the_store_round_trips():
    a = place(base(), None, LFO, DUCK)
    b = place(base(), None, DUCK, LFO)
    assert a.bytes == b.bytes and a.summary() == b.summary()
    again = place(base(), ds.decode(a.bytes), DUCK, LFO)
    assert again.bytes == a.bytes and again.id == a.id
    assert [n for n in again.notes if 'LFO' not in n] == []                # nothing moved, nothing to say


def test_a_removed_mod_is_parked_and_gets_its_bits_back():
    p1 = place(base(), None, DUCK, LFO)
    p2 = place(base(), p1.state, LFO)
    assert ('duck', 'duck_src') not in p2.descriptors
    assert sorted(k for k, _d in p2.parked) == [('duck', 'duck_amt'), ('duck', 'duck_src')]
    assert p2.id == p1.id                                                 # a park moves no bit
    assert any('parked' in n for n in p2.notes)
    p3 = place(base(), p2.state, DUCK, LFO)
    assert where(p3) == where(p1) and p3.id == p1.id
    assert p3.code_entries == p1.code_entries and p3.cc_entries == p1.cc_entries
    assert any('back at bit 32 of kit storage' in n for n in p3.notes)


def test_a_new_field_never_takes_a_parked_field_s_bits_while_fresh_bits_last():
    p1 = place(base(), None, DUCK)
    p2 = place(base(), p1.state, LFO)                                     # duck parked at kit 32..63
    small = mod('small', f('sm', 'kit', 8))
    p3 = place(base(), p2.state, LFO, small)
    assert where(p3)['small/sm'] == (2, 8, 24) and p3.generations['kit'] == 1


def test_when_fresh_bits_run_out_the_scope_is_repacked_and_parked_fields_dropped():
    p1 = place(base(), None, DUCK)
    p2 = place(base(), p1.state)
    assert len(p2.parked) == 2
    p3 = place(base(), p2.state, FX)                                      # 49 kit bits: only 32 never used
    assert p3.generations['kit'] == 2 and p3.generations['sound'] == 1
    assert p3.parked == []
    assert where(p3) == {'fx-sends/fx_k': (2, 25, 39), 'fx-sends/fx_k2': (2, 24, 15), 'fx-sends/fx_s': (1, 7, 49)}
    assert any('kit storage repacked (generation 2)' in n for n in p3.notes)
    assert p3.ancestors[0] == p2.id


def test_forget_data_drops_a_parked_mod_and_its_bits_stay_used():
    p1 = place(base(), None, DUCK, LFO)
    p2 = place(base(), p1.state, LFO)
    st, changed = ds.forget(p2.state, 'duck')
    assert changed and st['parked'] == [] and st['freed_codes'] == [] and st['freed_ccs'] == []
    assert ds.forget(st, 'duck')[1] is False
    assert p2.state['parked']                                             # not changed in place
    p3 = place(base(), st, LFO, DUCK)
    assert where(p3)['duck/duck_src'] == (2, 4, 0)                        # below the forgotten bits: no reuse
    assert p3.generations['kit'] == 1 and p3.id != p1.id


A4 = mod('a', f('a1', 'sound', 4))
B4 = mod('b', f('b1', 'sound', 4))


def test_the_flashed_build_growing_into_a_field_repacks_its_scope():
    p1 = place(base(), None, A4, B4)
    assert where(p1) == {'a/a1': (1, 4, 52), 'b/b1': (1, 4, 48)}
    p2 = place(base(), p1.state, A4)                                      # b parked at 48..51
    p3 = place(base(used={'sound': 50}), p2.state, A4)                    # the build grew into it
    assert p3.generations['sound'] == 2 and p3.parked == []
    assert where(p3) == {'a/a1': (1, 4, 52)}
    assert any('the flashed build took its bits' in n for n in p3.notes)


def test_a_flashed_repack_gives_the_scope_the_build_s_generation():
    p1 = place(base(), None, DUCK, LFO)
    p2 = place(base(gen={'kit': 2}), p1.state, DUCK, LFO)
    assert p2.generations == dict({s: 1 for s in store.SCOPES}, kit=2)
    assert where(p2) == where(p1)
    # once the +Drive has bumped a scope itself, a flashed repack bumps its live generation again
    q1 = place(base(), None, A4, B4)
    q2 = place(base(), q1.state, A4)
    q3 = place(base(used={'sound': 50}), q2.state, A4)
    assert q3.generations['sound'] == 2
    q4 = place(base(used={'sound': 50}, gen={'sound': 2}), q3.state, A4)
    assert q4.generations['sound'] == 3


def test_a_flashed_repack_of_a_scope_the_drive_never_used_keeps_the_flashed_layout():
    p1 = place(base(), None)
    p2 = place(base(gen={'kit': 2}, fid=0x0badcafe), p1.state)
    assert p2.id == 0x0badcafe and p2.generations['kit'] == 2


def test_lock_codes_come_from_the_top_past_the_build_s_own():
    codes = [(1 << 28 | 8 << 22 | c - 42, c) for c in (42, 43, 120)]
    p = place(base(codes=codes), None, DUCK, LFO)
    got = [int.from_bytes(e[4:], 'big') & 0xFF for e in p.code_entries]
    assert sorted(got) == [125, 126, 127]                                 # 120 is below: never in the way
    p2 = place(base(codes=codes + [(1 << 28, 126)]), p.state, DUCK, LFO)
    assert any('lock code 126 is the flashed build\'s now' in n for n in p2.notes)
    assert 126 not in [int.from_bytes(e[4:], 'big') & 0xFF for e in p2.code_entries]


def test_codes_run_out_into_the_freed_ones_then_refuse():
    many = [(1 << 28, c) for c in range(42, 126)]                         # the build leaves 126 and 127
    one = mod('one', f('o1', 'sound', 1, lock=True))
    two = mod('two', f('t1', 'sound', 1, lock=True), f('t2', 'sound', 1, lock=True))
    p1 = place(base(codes=many), None, two)
    p2 = place(base(codes=many), p1.state, one)                           # two parked: its codes freed
    assert [int.from_bytes(e[4:], 'big') & 0xFF for e in p2.code_entries] == [126]
    assert any("(was two t2's)" in n for n in p2.notes)
    assert ds.fit(base(codes=many), ds.Want([one, two])) == [('two', 'codes', 1)]


def test_lfo_flag_only_where_the_build_places_the_destination():
    p = place(base(), None, LFO)
    assert int.from_bytes(p.code_entries[0][4:], 'big') & store.LFO_FLAG == 0
    has = base(codes=[(1 << 28 | 3 << 22, 42 | store.LFO_FLAG)])
    p = place(has, None, LFO)
    assert int.from_bytes(p.code_entries[0][4:], 'big') == 127 | store.LFO_FLAG


def test_a_live_core_places_its_lfo_fields_only_for_lfo_fields():
    p = place(base(live=True), None, DUCK)                           # no "lfo" field: nothing of the core's
    assert p.lfo_dsts == {} and not any(k[0] == 'core' for k in p.descriptors)
    p = place(base(live=True), None, DUCK, LFO)
    d = p.descriptors[('core', store.LOCK_DST)]
    assert p.lfo_dsts == {'sound': d} and d >> 28 == 1 and d >> 22 & 63 == 7
    assert ('core', store.FX_LOCK_DST) not in p.descriptors          # duck's kit fields are no LFO's
    mine = p.descriptors[('lfo-rnd', 'lr_a')].to_bytes(4, 'big')
    assert [int.from_bytes(e[4:], 'big') & store.LFO_FLAG for e in p.code_entries if e[:4] == mine] == [store.LFO_FLAG]
    p2 = place(base(live=True), p.state, DUCK)                      # lfo-rnd gone: the core's field parks too
    assert p2.lfo_dsts == {} and any(x[0] == ('core', store.LOCK_DST) for x in p2.parked)
    p3 = place(base(live=True), p2.state, DUCK, LFO)                # and comes back to its bits
    assert p3.lfo_dsts == {'sound': d}
    p = place(base(live=True), None, KLFO)
    assert set(p.lfo_dsts) == {'kit'}
    # the flashed build places it itself: the +Drive needs none
    p = place(base(live=True, codes=[(1 << 28 | 3 << 22, 42 | store.LFO_FLAG)]), None, LFO)
    assert p.lfo_dsts == {} and int.from_bytes(p.code_entries[0][4:], 'big') & store.LFO_FLAG


def test_the_core_s_lfo_field_counts_in_the_room():
    assert ds.fit(base(), ds.Want([LFO, VDAC])) == []                # 16 + 39 of 56 sound bits
    assert ds.fit(base(live=True), ds.Want([LFO, VDAC])) == [('voice-dac', 'sound', 6)]    # and 7 more


def test_ccs_come_from_the_pool_s_end_and_a_kit_field_skips_the_fx_channel_s():
    pool = store.DEVICES[DEV]['ccs']
    p = place(base(ccs=[(0, 119)]), None, DUCK, mod('s', f('s1', 'sound', 1, lock=True, cc=True)))
    ccs = {e[:4]: int.from_bytes(e[4:], 'big') for e in p.cc_entries}
    assert ccs == {p.descriptors[('duck', 'duck_src')].to_bytes(4, 'big'): 116,     # 119 is the build's
                   p.descriptors[('s', 's1')].to_bytes(4, 'big'): 115}
    kit = mod('kitcc', f('kc', 'kit', 1, lock=True, cc=True))
    taken = [(0, cc) for cc in pool if cc not in (84, 85)]               # only the FX channel's are left
    p = place(base(ccs=taken), None, kit)
    assert p.cc_entries == [] and any('no CC left' in n for n in p.notes)


def test_fit_refuses_the_last_mod_in_id_order_scope_by_scope():
    b = base()
    assert ds.fit(b, ds.Want([DUCK, FX])) == [('fx-sends', 'kit', 17)]
    assert ds.fit(b, ds.Want([FX, LFO, VDAC])) == [('voice-dac', 'sound', 6)]
    assert ds.fit(base(used={'kit': 40}), ds.Want([DUCK])) == [('duck', 'kit', 8)]
    assert ds.fit(base(spare=0), ds.Want([LFO])) == [('lfo-rnd', store.CODES_TABLE, 1)]
    assert ds.fit(base(spare=0), ds.Want([VDAC])) == []
    try:
        place(b, None, DUCK, FX)
        raise AssertionError('placed a set that does not fit')
    except ModError as e:
        assert 'fx-sends does not fit' in str(e)


def test_a_bad_store_reads_as_none():
    good = place(base(), None, DUCK).bytes
    assert ds.decode(good) is not None
    for bad in (None, b'', good[:-1], good + b'\0', b'XLST' + good[4:],
                good[:0x20] + bytes([good[0x20] ^ 1]) + good[0x21:]):
        assert ds.decode(bad) is None


def test_a_record_that_does_not_fit_the_build_is_placed_again():
    p1 = place(base(), None, DUCK)
    st = ds.decode(p1.bytes)
    st['fields'][0]['offset'] = 60                                        # past the room, as a bad write
    p2 = place(base(), st, DUCK)
    assert p2.generations['kit'] == 2 and where(p2) == where(p1)


def test_handles_get_their_table_entries():
    h = mod('sidecar', f('sc_h', 'project', 16, handle=True))
    p = place(base(), None, h)
    assert p.handle_entries == [p.descriptors[('sidecar', 'sc_h')].to_bytes(4, 'big')]


def test_a_descriptor_alone_fits_but_does_not_place():
    b = base()
    b.codes = b.ccs = None
    b.flashed_id = None
    assert ds.fit(b, ds.Want([DUCK])) == []
    try:
        place(b, None, DUCK)
        raise AssertionError('placed without the build\'s tables')
    except ModError as e:
        assert 'descriptor alone' in str(e)


def test_a_real_build():
    path = os.environ.get('ELEKLOADER_DRIVE_BUILD')
    if not path:
        print('skipped: ELEKLOADER_DRIVE_BUILD is not set')
        return
    build = drive.load_build(path)
    b = ds.Base.from_build(build)
    assert b.flashed_id and b.codes is not None
    alone = ds.Base.from_build(drive.load_build(desc.encode(build.d)))
    assert alone.scopes == b.scopes and alone.ncodes == len(b.codes)
    w = ds.Want([LFO])
    assert ds.fit(alone, w) == ds.fit(b, w)


def test_a_cold_blob_is_refused():
    """core-ar2 0.29's cold blobs are kept only by a flashed build."""
    m = {'id': 'm', 'storage': [{'sym': 'c', 'scope': 'project', 'bytes': 64, 'cold': True}]}
    try:
        ds.Want([m])
    except ModError as e:
        assert str(e) == "m: storage field 'c': +Drive storage keeps no cold blobs (\"cold\": true)", e
    else:
        raise AssertionError('a cold blob on +Drive was not refused')


# ---- extension storage (core-ar2 0.28) ----------------------------------------------------------

def xbase(used=None, xused=None, xgen=None, fields_spare=64, nfields=0, **kw):
    """A Base whose build keeps extension storage: xused {xscope: bits the flashed build uses}."""
    b = base(used=used, **kw)
    xused, xgen = xused or {}, xgen or {}
    b.ext = {'used': {xs: xused.get(xs, 0) for xs in store.XSCOPES},
             'gen': {xs: xgen.get(xs, 1) for xs in store.XSCOPES}, 'ram': 0x47b00000, 'bytes': 0,
             'sectors': store.EXT_SECTORS}
    b.room[store.FIELDS_TABLE] = fields_spare
    b.nfields = nfields
    return b


def test_prefer_fields_stay_inline_while_the_build_leaves_bits_then_go_to_the_extension():
    """A mod loaded from the +Drive places its fields as the flashed linker would: "prefer" inline while the
    item's spare bits take it, the rest in its extension record; "inline": false always there."""
    b = xbase(used={'sound': 40})               # 16 sound bits left
    m = mod('xm', f('a', 'sound', 12), f('b', 'sound', 12), f('c', 'sound', 4, inline=False),
            f('arr', 'sound', 4, count=10), {'sym': 'blob', 'scope': 'project', 'bytes': 100})
    p = place(b, None, m)
    sc = {k[1]: (store.SCOPES + store.XSCOPES)[(d >> 28) - 1] if d >> 28 != store.SC_TABLE else 'table'
          for k, d in p.descriptors.items()}
    assert sc == {'a': 'sound', 'b': 'xsound', 'c': 'xsound', 'arr': 'table', 'blob': 'table'}
    assert len(p.field_entries) == 2 and p.ext_layout is not None and p.ext_ram > 0
    assert p.state['scopes']['xsound']['low'] == 12 + 4 + 40   # b, c, then the array's 10 elements
    assert ds.decode(p.bytes) == p.state and p.bytes[4:6] == b'\x00\x05'
    # the same set again keeps every place, and its layout ID
    q = place(b, ds.decode(p.bytes), m)
    assert q.descriptors == p.descriptors and q.id == p.id and q.ext_layout == p.ext_layout


def test_extension_fields_go_above_the_flashed_builds_and_a_build_that_grows_into_them_repacks():
    b = xbase(xused={'xkit': 20})
    m = mod('xm', f('k', 'kit', 8, inline=False))
    p = place(b, None, m)
    assert where(p)['xm/k'] == (store.SCOPE_NUM['xkit'], 8, 20)
    grown = xbase(xused={'xkit': 24})
    q = place(grown, p.state, m)
    assert where(q)['xm/k'] == (store.SCOPE_NUM['xkit'], 8, 24) and q.generations['xkit'] == 2
    assert any('xkit storage repacked' in n for n in q.notes)


def test_a_field_that_leaves_is_parked_in_the_extension_and_comes_back_with_its_values():
    b = xbase()
    m = mod('xm', f('k', 'kit', 8, inline=False))
    p = place(b, None, m)
    out = place(b, p.state)
    assert [x['sym'] for x in out.state['parked']] == ['k'] and ds.decode(out.bytes) == out.state
    back = place(b, out.state, m)
    assert back.descriptors == p.descriptors and any('back at bit' in n for n in back.notes)


def test_a_set_past_a_projects_extension_is_refused_last_mod_first():
    b = xbase()
    big = {'sym': 'big', 'scope': 'project', 'bytes': store.MAX_BLOB}
    assert ds.fit(b, ds.Want([mod('a1', f('k', 'kit', 8, inline=False)), mod('z9', big)]))[0][:2] == ('z9', 'extension')


def test_without_extension_storage_prefer_and_false_are_inline_and_arrays_are_refused():
    b = base()
    p = place(b, None, mod('xm', f('a', 'sound', 4, inline=False)))
    assert where(p)['xm/a'][0] == store.SCOPE_NUM['sound'] and p.ext_layout is None and p.bytes[4:6] == b'\x00\x01'
    try:
        place(b, None, mod('xm', f('arr', 'sound', 4, count=3)))
    except ModError as e:
        assert 'extension storage' in str(e)
    else:
        raise AssertionError('an array without extension storage')


def test_a_set_without_extension_fields_keeps_the_flashed_layout_words_and_its_old_store_format():
    b = xbase(xused={'xsound': 16})
    p = place(b, None, DUCK)
    assert p.id != FID and p.ext_layout[0] == 2 << 16 and p.field_entries == []
    # a format 1 file from before reads, and the extension scopes start empty
    old = place(base(), None, DUCK)
    q = place(b, ds.decode(old.bytes), DUCK)
    assert q.descriptors == old.descriptors and q.id == old.id


def test_a4_extension_fields_are_format_7_with_codes_per_track_kind():
    """core-a4mk2 0.16: a device with lock codes per track kind keeps the extension scopes in format 7 (format 3's
    kinds and knob runs, format 5's field records); a state without extension fields stays format 2
    (js/test/drivestore-a4-vectors.json)."""
    a4 = 'analog-four-mk2'
    room = {'sound': 32, 'kit': 128, 'global': 64, 'track': 16, 'pattern': 32, 'project': 18224}
    b = ds.Base(a4, {s: (room[s], 0, 1) for s in store.SCOPES}, FID, [0x1234], (), (), 0,
                {t: 32 for t in ds.TABLES})
    b.ext = {'used': {xs: 0 for xs in store.XSCOPES}, 'gen': {xs: 1 for xs in store.XSCOPES}, 'ram': 0x47b00000,
             'bytes': 0, 'sectors': store.EXT_SECTORS}
    b.room[store.FIELDS_TABLE] = 64
    m = mod('xa', f('s', 'sound', 4, lock=True, inline=False), f('c', 'kit', 8, lock=True, track='cv', inline=False),
            f('arr', 'track', 7, count=64))
    p = place(b, None, m)
    assert p.bytes[4:6] == b'\x00\x07', p.bytes[:8]
    st = ds.decode(p.bytes)
    assert st == p.state and ds.encode(st) == p.bytes
    assert {c['sym']: c['kind'] for c in st['codes']} == {'s': 'synth', 'c': 'cv'}
    assert {x['sym']: x['scope'] for x in st['fields']} == {'s': 'xsound', 'c': 'xkit', 'arr': 'xtrack'}
    plain = ds.Base(a4, {s: (room[s], 0, 1) for s in store.SCOPES}, FID, [0x1234], (), (), 0,
                    {t: 32 for t in ds.TABLES})
    q = place(plain, st, mod('k', f('k', 'kit', 8, lock=True)))
    assert q.bytes[4:6] == b'\x00\x02'


def a4base(keeps=('perf', 'step'), flashed_keys=None):
    """An A4 build with extension storage whose core keeps perf- and step-scope fields (core-a4mk2 0.14)."""
    room = {'sound': 32, 'kit': 128, 'global': 64, 'track': 16, 'pattern': 32, 'project': 18224}
    ext = {'used': {xs: 0 for xs in store.XSCOPES}, 'gen': {xs: 1 for xs in store.XSCOPES}, 'ram': 0x47b00000,
           'bytes': 0, 'sectors': store.EXT_SECTORS}
    b = ds.Base('analog-four-mk2', {s: (room[s], 0, 1) for s in store.SCOPES}, FID, [0x1234], (), (), 0,
                {t: 32 for t in ds.TABLES}, ext=ext, keeps=keeps, flashed_keys=flashed_keys)
    b.room[store.FIELDS_TABLE] = 64
    return b


def test_perf_and_step_fields_are_keyed_arrays_flagged_for_the_core():
    """A loaded mod's "scope": "perf" or "step" field is placed as the flashed linker lays it out (a kit array of
    12, a track array of 64), its key in the .store record's fourth byte, and its core_ext_fields entry carries the
    key's flag and the element width, so the core moves it with stock's perf and step operations."""
    m = mod('ks', f('pm', 'perf', 6), f('st', 'step', 3))
    p = place(a4base(), None, m)
    fs = {x['sym']: x for x in p.state['fields']}
    assert (fs['pm']['scope'], fs['pm']['count'], fs['pm']['key']) == ('xkit', store.SCENE_ELEMS, 'perf')
    assert (fs['st']['scope'], fs['st']['count'], fs['st']['key']) == ('xtrack', store.STEP_ELEMS, 'step')
    words = sorted(int.from_bytes(e[:4], 'big') for e in p.field_entries)
    assert words == sorted([store.SCOPE_NUM['xkit'] << 28 | store.KIND_ARRAY << 24 | store.PERF_FLAG | 6,
                            store.SCOPE_NUM['xtrack'] << 28 | store.KIND_ARRAY << 24 | store.STEP_FLAG | 3])
    st = ds.decode(p.bytes)
    assert st == p.state and ds.encode(st) == p.bytes
    again = place(a4base(), st, m)
    assert again.bytes == p.bytes


def test_a_parked_keyed_field_loses_its_flag_and_gets_it_back():
    m = mod('ks', f('st', 'step', 3))
    p = place(a4base(), None, m)
    q = place(a4base(), ds.decode(p.bytes))
    assert [x['sym'] for x in q.state['parked']] == ['st'] and q.state['parked'][0]['key'] == 'step'
    assert [int.from_bytes(e[:4], 'big') & store.STEP_FLAG for e in q.field_entries] == [0]
    r = place(a4base(), ds.decode(q.bytes), m)
    assert r.state['fields'][0]['offset'] == p.state['fields'][0]['offset']
    assert int.from_bytes(r.field_entries[0][:4], 'big') & store.STEP_FLAG


def test_a_key_the_core_does_not_keep_is_refused():
    for key, keeps in (('scene', ('perf', 'step')), ('step', ('perf',)), ('perf', ())):
        try:
            place(a4base(keeps=keeps), None, mod('k', f('x', key, 4)))
        except ModError as e:
            assert ('a %s-scope field' % key) in str(e), e
        else:
            raise AssertionError(key)


def test_keyed_fields_count_against_the_core_s_room_after_the_flashed_ones():
    b = a4base(flashed_keys={'scene': 0, 'perf': 31, 'sample': 0, 'step': 0})
    need = {r[0]: r[1:3] for r in ds._needs(b, ds.Want([mod('k', f('a', 'perf', 1), f('b', 'perf', 1))]))}
    assert need['perf-fields'] == (2, 1) and need['step-fields'] == (0, store.MAX_SCENE_FIELDS)


def test_keyed_fields_take_no_count_lock_or_inline():
    for extra in ({'count': 12}, {'lock': True}, {'inline': True}):
        w = mod('k', dict(f('x', 'perf', 4), **extra))
        try:
            place(a4base(), None, w)
        except ModError:
            pass
        else:
            raise AssertionError(extra)


if __name__ == '__main__':
    n = 0
    for name, fn in sorted(globals().items()):
        if name.startswith('test_') and callable(fn):
            fn()
            n += 1
    print('%d tests passed' % n)
