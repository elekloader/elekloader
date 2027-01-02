# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes js/test/drivestore-vectors.json and js/test/drivestore-a4-vectors.json: what elekloader's
+Drive storage allocator (elekloader/drive_store.py) does through runs of sets, on made-up Analog Rytm
MKII builds and Analog Four MKII builds (lock codes per track kind), so test/drivestore.test.ts can check
drivestore.ts places the same fields, writes the same /mods/.store bytes and says the same notes. Each
device's Drive Loader host test reads its file. Run from the repository root:

    python js/tools/drivestore_vectors.py
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT)
sys.path.insert(0, os.path.join(ROOT, 'tests'))

from elekloader import drive_store as ds, store            # noqa: E402
from elekloader.elemod import ModError                     # noqa: E402
import test_drive_store as T                               # noqa: E402


A4 = 'analog-four-mk2'
A4_ROOM = {'sound': 32, 'kit': 128, 'global': 64, 'track': 16, 'pattern': 32, 'project': 18224}


def base_json(used=None, gen=None, codes=(), ccs=(), inits=0, spare=32, fid=T.FID, live=False, dev=T.DEV, requests=()):
    used, gen = used or {}, gen or {}
    room = A4_ROOM if dev == A4 else T.ROOM
    out = {'device': dev, 'scopes': {s: [room[s], used.get(s, 0), gen.get(s, 1)] for s in store.SCOPES},
           'flashed_id': fid, 'ancestors': [0x1234], 'codes': [list(c) for c in codes],
           'ccs': [list(c) for c in ccs], 'inits': inits, 'room': {t: spare for t in ds.TABLES}}
    if live:                                    # a core with its LFO destinations' fields live (core_lfo_dsts)
        out['live_dst'] = True
    if requests:                                # the flashed modules' storage requests ('?mod:sym' exports)
        out['requests'] = [list(r) for r in requests]
    return out


def xbase_json(xused=None, xgen=None, nfields=0, fspare=64, keeps=None, **kw):
    """A build that keeps extension storage (core-ar2 0.28): its descriptor's extension record."""
    out = base_json(**kw)
    xused, xgen = xused or {}, xgen or {}
    out['ext'] = {'used': {xs: xused.get(xs, 0) for xs in store.XSCOPES},
                  'gen': {xs: xgen.get(xs, 1) for xs in store.XSCOPES}, 'ram': 0x47b00000, 'bytes': 0,
                  'sectors': store.EXT_SECTORS}
    out['nfields'] = nfields
    out['room'][store.FIELDS_TABLE] = fspare
    if keeps is not None:                       # the keyed scopes the core keeps for loaded mods (its exports)
        out['keeps'] = list(keeps)
    return out


def cbase_json(cused=None, cgen=None, **kw):
    """A build that keeps cold storage too (core-ar2 0.29): its extension record's cold rows."""
    out = xbase_json(**kw)
    cused, cgen = cused or {}, cgen or {}
    out['cold'] = {'used': {cs: cused.get(cs, 0) for cs in store.CSCOPES},
                   'gen': {cs: cgen.get(cs, 1) for cs in store.CSCOPES}}
    return out


def kbase_json(keeps=('scene', 'perf', 'sample', 'step'), fkeys=None, **kw):
    """A build whose core keeps keyed fields for loaded mods: the keys, and its flashed entries' keys."""
    out = cbase_json(**kw)
    out['keeps'] = list(keeps)
    out['flashed_keys'] = {k: (fkeys or {}).get(k, 0) for k in ds.KEYS}
    return out


def make_base(j):
    return ds.Base(j['device'], j['scopes'], j['flashed_id'], j['ancestors'], j['codes'], j['ccs'], j['inits'],
                   j['room'], live_dst=j.get('live_dst', False), ext=j.get('ext'), nfields=j.get('nfields', 0),
                   cold=j.get('cold'), keeps=j.get('keeps', ()), flashed_keys=j.get('flashed_keys'),
                   requests=[tuple(r) for r in j.get('requests', ())])


M = {'duck': T.DUCK, 'lfo': T.LFO, 'fx': T.FX, 'vdac': T.VDAC, 'a': T.A4, 'b': T.B4,
     'small': T.mod('small', T.f('sm', 'kit', 8)),
     'one': T.mod('one', T.f('o1', 'sound', 1, lock=True)),
     'two': T.mod('two', T.f('t1', 'sound', 1, lock=True), T.f('t2', 'sound', 1, lock=True)),
     's': T.mod('s', T.f('s1', 'sound', 1, lock=True, cc=True)),
     'kitcc': T.mod('kitcc', T.f('kc', 'kit', 1, lock=True, cc=True)),
     'sidecar': T.mod('sidecar', T.f('sc_h', 'project', 16, handle=True)),
     'rough': T.mod('rough', T.f('rg', 'sound', 3, lock=True, smooth=False, mod=True, init=2)),
     'duck2': T.mod('duck', T.f('duck_src', 'kit', 5, lock=True, cc=True), T.f('duck_amt', 'kit', 28, lock=True, init=5)),
     'utf': T.mod('écho', T.f('ec', 'global', 3)),
     'klfo': T.KLFO,
     'zed': T.mod('zed', T.f('zz', 'global', 2)),
     # core-ar2 0.28: "prefer" (the default), "inline": false, an array and a byte blob
     'xpref': T.mod('xpref', T.f('xa', 'sound', 12), T.f('xb', 'sound', 12), T.f('xk', 'kit', 30, lock=True)),
     'xoff': T.mod('xoff', T.f('xc', 'sound', 4, inline=False, init=3), T.f('xarr', 'sound', 4, count=200),
                   {'sym': 'xblob', 'scope': 'project', 'bytes': 700}),
     # an array and a keyed field with a default
     'xinit': T.mod('xi', T.f('xi_a', 'kit', 7, count=40, init=100), T.f('xi_p', 'project', 32, count=2, init=0xFFFFFFFF)),
     'kinit': T.mod('ki', T.f('ki_s', 'scene', 7, init=5), T.f('ki_t', 'step', 3, init=2)),
     'xon': T.mod('xon', T.f('xi', 'sound', 16, inline=True)),
     'xbig': T.mod('xbig', {'sym': 'huge', 'scope': 'project', 'bytes': store.MAX_BLOB}),
     'xone': T.mod('xone', T.f('xq', 'kit', 2, count=40)),
     'xoff2': T.mod('xoff', T.f('xblob', 'project', 4, inline=True), T.f('xarr', 'sound', 4, count=200)),
     # core-ar2 0.29: cold blobs, and the same blob not cold
     'cpj': T.mod('cm', {'sym': 'cd', 'scope': 'project', 'bytes': 53000, 'cold': True},
                  {'sym': 'cg', 'scope': 'global', 'bytes': 100, 'cold': True}),
     'cwarm': T.mod('cm', {'sym': 'cd', 'scope': 'project', 'bytes': 53000}),
     'cg2': T.mod('cz', {'sym': 'cz', 'scope': 'global', 'bytes': 2000, 'cold': True}),
     # keyed fields: scene, perf, step and sample scopes
     'keyed': T.KEYED,
     'khand': T.mod('kh', T.f('kh_s', 'kit', 7, count=12), T.f('kh_t', 'track', 3, count=64)),
     'kkeyed': T.mod('kh', T.f('kh_s', 'scene', 7), T.f('kh_t', 'step', 3)),
     'kscn': T.mod('ks', *[T.f('ks%d' % i, 'scene', 1) for i in range(3)]),
     'ksmp': T.mod('kt', T.f('kt_a', 'sample', 12)),
     # a field's "offset": in its record, in the item's bits ("inline": true, and "prefer" where they are free), a
     # cold blob's; one moved, two on the same bits, one across a sector
     'pwide': T.mod('pw', T.f('pw_a', 'project', 7), T.f('pw_w', 'project', 32, inline=False, offset=70000)),
     'pin': T.mod('pn', T.f('pn_i', 'kit', 8, inline=True, offset=16), T.f('pn_p', 'sound', 4, offset=8),
                  T.f('pn_q', 'kit', 6), T.f('pn_far', 'sound', 4, offset=600)),
     'pin2': T.mod('pn', T.f('pn_i', 'kit', 8, inline=True, offset=32), T.f('pn_p', 'sound', 4, offset=8),
                   T.f('pn_q', 'kit', 6), T.f('pn_far', 'sound', 4, offset=600)),
     'pclash': T.mod('pz', T.f('pz_i', 'kit', 4, inline=True, offset=20)),
     'ptop': T.mod('pt', T.f('pt_i', 'kit', 8, inline=True, offset=T.ROOM['kit'] - 8)),
     'ppage': T.mod('pp', T.f('pp_x', 'sound', 8, inline=False, offset=8 * store.EXT_PAYLOAD - 2)),
     # FORGET DATA of an extension field: the next field goes above its bits, a pinned one on them repacks
     'xtold': T.mod('xt', T.f('xt_t', 'project', 16, inline=False)),
     'xtnew': T.mod('xn', T.f('xn_n', 'project', 8, inline=False)),
     'xtpin': T.mod('xp', T.f('xp_n', 'project', 8, inline=False, offset=4)),
     'pcold': T.mod('pc', {'sym': 'pc_b', 'scope': 'project', 'bytes': 100, 'cold': True, 'offset': 8 * 4000},
                    {'sym': 'pc_x', 'scope': 'project', 'bytes': 12, 'offset': 8 * 2000}),
     # "on_request" fields: placed only while a mod of the set (or the flashed build) asks for them
     'smpl': T.mod('smpl', T.f('sm_own', 'global', 5), T.f('sm_tempo', 'project', 16, on_request=True)),
     'client': dict(T.mod('client', T.f('cl_x', 'global', 1)), storage_requests=['smpl:sm_tempo', 'smpl:nope']),
     'zreq': dict(T.mod('zreq', T.f('zr_a', 'project', 8)), storage_requests=['smpl:sm_tempo'])}
LFO_CODES = [(1 << 28 | 3 << 22, 42 | store.LFO_FLAG)]
MANY = [(1 << 28, c) for c in range(42, 126)]
TAKEN = [(0, cc) for cc in store.DEVICES[T.DEV]['ccs'] if cc not in (84, 85)]

# (name, [(base, step)]): a step is ['place', [mod keys]], ['forget', mod id] or ['fit', [mod keys]];
# each place goes on from the state before it
RUNS = [
    ('fresh, nothing', [(base_json(), ['place', []])]),
    ('on_request: asked for, parked, back, forgotten, flashed requester, a requester refused for room',
     [(base_json(), ['place', ['smpl']]), (base_json(), ['place', ['smpl', 'client']]), (base_json(), ['place', ['smpl']]),
      (base_json(), ['place', ['client', 'smpl']]), (base_json(), ['place', ['smpl']]), (base_json(), ['forget', 'smpl']),
      (base_json(), ['place', ['smpl', 'client']]), (base_json(requests=[('smpl', 'sm_tempo')]), ['place', ['smpl']]),
      (base_json(used={'project': 3760}), ['fit', ['smpl', 'zreq']]),
      (base_json(used={'project': 3760}), ['fit', ['smpl', 'client', 'zreq']])]),
    ('fresh, two mods', [(base_json(used={'sound': 20, 'kit': 8}), ['place', ['duck', 'lfo']])]),
    ('park and return', [(base_json(), ['place', ['duck', 'lfo']]), (base_json(), ['place', ['lfo']]),
                         (base_json(), ['place', ['lfo', 'small']]), (base_json(), ['place', ['duck', 'lfo', 'small']])]),
    ('run out, repack', [(base_json(), ['place', ['duck']]), (base_json(), ['place', []]),
                         (base_json(), ['place', ['fx']]), (base_json(), ['place', ['fx', 'lfo', 'duck2']])]),
    ('forget', [(base_json(), ['place', ['duck', 'lfo']]), (base_json(), ['place', ['lfo']]),
                (base_json(), ['forget', 'duck']), (base_json(), ['place', ['lfo', 'duck']])]),
    ('flashed growth', [(base_json(), ['place', ['a', 'b']]), (base_json(), ['place', ['a']]),
                        (base_json(used={'sound': 50}), ['place', ['a']]),
                        (base_json(used={'sound': 50}, gen={'sound': 2}), ['place', ['a']])]),
    ('flashed repack', [(base_json(), ['place', ['duck', 'lfo']]), (base_json(gen={'kit': 2}), ['place', ['duck', 'lfo']]),
                        (base_json(gen={'kit': 2, 'global': 3}, fid=0x0badcafe), ['place', ['duck']])]),
    ('codes', [(base_json(codes=[(1 << 28, 42), (1 << 28, 120)]), ['place', ['duck', 'lfo', 'rough']]),
               (base_json(codes=[(1 << 28, 42), (1 << 28, 120), (1 << 28, 126)]), ['place', ['duck', 'lfo', 'rough']]),
               (base_json(codes=LFO_CODES), ['place', ['lfo']])]),
    ('codes run out', [(base_json(codes=MANY), ['place', ['two']]), (base_json(codes=MANY), ['place', ['one']]),
                       (base_json(codes=MANY), ['fit', ['one', 'two']])]),
    ('ccs', [(base_json(ccs=[(0, 119)]), ['place', ['duck', 's']]), (base_json(ccs=TAKEN), ['place', ['kitcc']]),
             (base_json(spare=0, ccs=[]), ['fit', ['vdac']])]),
    ('fit', [(base_json(), ['fit', ['duck', 'fx']]), (base_json(), ['fit', ['fx', 'lfo', 'vdac']]),
             (base_json(spare=0), ['fit', ['lfo']]), (base_json(), ['place', ['duck', 'fx']])]),
    ('LFO fields on demand', [(base_json(live=True), ['place', ['duck', 'lfo']]),
                              (base_json(live=True), ['place', ['duck']]),
                              (base_json(live=True), ['place', ['duck', 'lfo']]),
                              (base_json(live=True, codes=LFO_CODES), ['place', ['lfo']]),
                              (base_json(live=True), ['place', ['klfo', 'lfo']]),
                              (base_json(live=True), ['fit', ['lfo', 'vdac']]),
                              (base_json(), ['fit', ['lfo', 'vdac']])]),
    ('names and handles', [(base_json(), ['place', ['utf', 'zed', 'sidecar', 'vdac']]),
                           (base_json(), ['place', ['zed', 'sidecar']])]),
    # core-ar2 0.28: the extension
    ('ext prefer and false', [(xbase_json(used={'sound': 40}, xused={'xsound': 16}), ['place', ['xpref', 'xoff']]),
                              (xbase_json(used={'sound': 40}, xused={'xsound': 16}), ['place', ['xpref', 'xoff']]),
                              (xbase_json(used={'sound': 40}, xused={'xsound': 16}), ['place', ['xpref']]),
                              (xbase_json(used={'sound': 40}, xused={'xsound': 16}), ['place', ['xpref', 'xoff']])]),
    ('ext inline true pushes prefer out', [(xbase_json(used={'sound': 30}), ['place', ['xpref']]),
                                           (xbase_json(used={'sound': 30}), ['place', ['xpref', 'xon']])]),
    ('ext flashed growth', [(xbase_json(), ['place', ['xoff']]),
                            (xbase_json(xused={'xsound': 8}), ['place', ['xoff']]),
                            (xbase_json(xused={'xsound': 8}, xgen={'xproject': 4}), ['place', ['xoff']])]),
    ('ext budget and table', [(xbase_json(), ['fit', ['xoff', 'xbig']]), (xbase_json(fspare=1), ['fit', ['xoff']]),
                              (xbase_json(nfields=3), ['place', ['xoff', 'xpref']])]),
    ('ext parked wide past the table', [(xbase_json(fspare=2), ['place', ['xoff']]),
                                        (xbase_json(fspare=2), ['place', ['xone']]),
                                        (xbase_json(fspare=2), ['place', ['xoff']])]),
    ('ext a name live and parked', [(xbase_json(), ['place', ['xoff']]), (xbase_json(), ['place', ['xoff2']]),
                                    (xbase_json(), ['place', ['xoff']])]),
    ('ext arrays with inits park and return', [(kbase_json(inits=1), ['place', ['xinit', 'kinit', 'duck']]),
                                               (kbase_json(inits=1), ['place', ['duck']]),
                                               (kbase_json(inits=1), ['place', ['xinit', 'kinit', 'duck']])]),
    ('ext then none', [(xbase_json(), ['place', ['xoff', 'duck']]), (base_json(), ['place', ['duck']])]),
    ('none then ext', [(base_json(), ['place', ['duck', 'xpref']]), (xbase_json(), ['place', ['duck', 'xpref', 'xoff']])]),
    # core-ar2 0.29: cold blobs
    ('cold park and return', [(cbase_json(cused={'cproject': 800}, nfields=2), ['place', ['cpj', 'duck', 'xoff']]),
                              (cbase_json(cused={'cproject': 800}, nfields=2), ['place', ['duck']]),
                              (cbase_json(cused={'cproject': 800}, nfields=2), ['place', ['cpj', 'duck']])]),
    ('cold turns', [(cbase_json(), ['place', ['cwarm']]), (cbase_json(), ['place', ['cpj']]),
                    (cbase_json(), ['place', ['cwarm']])]),
    ('cold room', [(cbase_json(cused={'cglobal': 8 * 30000}), ['fit', ['cpj', 'cg2']]),
                   (cbase_json(cused={'cglobal': 8 * 30000}), ['place', ['cpj']]),
                   (cbase_json(fspare=1), ['fit', ['cpj']])]),
    ('cold flashed growth', [(cbase_json(), ['place', ['cpj']]), (cbase_json(cused={'cproject': 8000}), ['place', ['cpj']]),
                             (cbase_json(cused={'cproject': 8000}, cgen={'cglobal': 3}), ['place', ['cpj']])]),
    ('cold then none', [(cbase_json(), ['place', ['cpj', 'duck']]), (xbase_json(), ['place', ['duck']])]),
    ('none then cold', [(xbase_json(), ['place', ['duck', 'xoff']]), (cbase_json(), ['place', ['duck', 'xoff', 'cpj']])]),
    # keyed fields: placed and flagged, the core's sample identities, parked and back, hand-declared and keyed
    ('keyed park and return', [(kbase_json(nfields=2), ['place', ['keyed', 'duck']]),
                               (kbase_json(nfields=2), ['place', ['duck']]),
                               (kbase_json(nfields=2), ['place', ['keyed', 'duck']])]),
    ('keyed from hand arrays', [(kbase_json(), ['place', ['khand']]), (kbase_json(), ['place', ['kkeyed']]),
                                (kbase_json(), ['place', ['khand']])]),
    ('keyed flashed identities', [(kbase_json(fkeys={'sample': 1}), ['place', ['ksmp', 'keyed']])]),
    ('keyed room and cores', [(kbase_json(fkeys={'scene': 30}), ['fit', ['keyed', 'kscn']]),
                              (kbase_json(keeps=('scene', 'perf', 'sample')), ['place', ['keyed']]),
                              (cbase_json(), ['place', ['ksmp']]),
                              (kbase_json(fspare=6), ['fit', ['ksmp', 'keyed']])]),
    # a field's "offset": placed there, parked and back, moved; refused only for bits that are not there
    ('offset park, return and move', [(xbase_json(), ['place', ['pwide', 'pin', 'duck']]),
                                      (xbase_json(), ['place', ['pwide', 'duck']]),
                                      (xbase_json(), ['place', ['pwide', 'pin', 'duck']]),
                                      (xbase_json(), ['place', ['pwide', 'pin2', 'duck']])]),
    ('offset refusals', [(xbase_json(used={'kit': 20}), ['fit', ['pin', 'duck']]),
                         (xbase_json(), ['fit', ['pin', 'pclash']]), (xbase_json(), ['fit', ['ppage', 'pwide']]),
                         (xbase_json(xused={'xproject': 70008}), ['fit', ['pwide']]),
                         (xbase_json(used={'sound': 10}), ['place', ['pin']])]),
    ('offset on held bits repacks', [(xbase_json(), ['place', ['duck']]), (xbase_json(), ['place', ['duck', 'ptop']]),
                                     (xbase_json(), ['place', ['pwide']]),
                                     (xbase_json(xused={'xproject': 70008}), ['place', ['duck']])]),
    ('offset without the extension', [(base_json(), ['place', ['ptop', 'duck']]), (base_json(), ['fit', ['pwide']])]),
    ('ext forget leaves the bits unused', [(xbase_json(), ['place', ['xtold', 'duck']]),
                                           (xbase_json(), ['place', ['duck']]), (xbase_json(), ['forget', 'xt']),
                                           (xbase_json(), ['place', ['duck', 'xtnew']]),
                                           (xbase_json(), ['place', ['duck', 'xtnew', 'xtpin']])]),
    ('offset of a cold blob', [(cbase_json(), ['place', ['pcold', 'cpj']]),
                               (cbase_json(cused={'cproject': 8 * 4050}), ['fit', ['pcold', 'cpj']])]),
]


def a4(**kw):
    return base_json(dev=A4, **kw)


def xa4(**kw):
    return xbase_json(dev=A4, **kw)


def ca4(**kw):
    """core-a4mk2 0.15: the extension with perf and step fields kept, and cold storage too (format 8)"""
    return cbase_json(dev=A4, keeps=KA4, **kw)


SYN, FXT, CVT = 1 << 28, 2 << 28, 2 << 28                    # a flashed entry's scope: synth, FX and CV
A4M = {'dist': T.mod('dist', T.f('dist_dig', 'sound', 1, lock=True), T.f('dist_chr', 'sound', 2, lock=True),
                     *[T.f('dist_' + x, 'sound', 7, lock=True, mod=True, cc=True) for x in ('drv', 'bit', 'srr', 'lev')],
                     T.f('dist_sld_f', 'sound', 1)),
       'wave': T.mod('wave', T.f('wave_mode', 'sound', 2, lock=True),
                     T.f('wave_chord', 'sound', 4, lock=True, mod=True, cc=True, smooth=False)),
       'reslim': T.mod('res-limit', T.f('res_lim', 'kit', 4)),
       'kfx': T.mod('kfx', T.f('kf_a', 'kit', 8, lock=True, mod=True, cc=True), T.f('kf_b', 'kit', 3, lock=True)),
       'kcv': T.mod('kcv', T.f('kc_a', 'kit', 8, lock=True, cc=True, track='cv', init=3)),
       'kcv2': T.mod('kcv', T.f('kc_a', 'kit', 8, lock=True, cc=True, init=3)),     # the same field, now the FX track's
       'syn1': T.mod('syn1', T.f('y1', 'sound', 1, lock=True)),
       'syn2': T.mod('syn2', T.f('y2', 'sound', 1, lock=True), T.f('y3', 'sound', 1, lock=True)),
       'hand': T.mod('hand', T.f('hd', 'project', 16, handle=True), T.f('hg', 'global', 3, init=5)),
       # core-a4mk2 0.16: extension fields beside lock codes per track kind (format 7)
       'xa4': T.mod('xa4', T.f('xa_p', 'sound', 12), T.f('xa_o', 'sound', 6, inline=False),
                    T.f('xa_k', 'kit', 8, lock=True, inline=False), T.f('xa_arr', 'track', 7, count=64),
                    {'sym': 'xa_blob', 'scope': 'project', 'bytes': 40}),
       # core-a4mk2 0.15: cold blobs beside a lockable extension field and a step field (format 8)
       'ca4': T.mod('ca4', {'sym': 'cd', 'scope': 'project', 'bytes': 53000, 'cold': True},
                    {'sym': 'cg', 'scope': 'global', 'bytes': 100, 'cold': True}, T.f('ca_t', 'step', 3),
                    T.f('ca_l', 'sound', 4, lock=True, inline=False)),
       'ca4z': T.mod('ca4z', {'sym': 'cz', 'scope': 'global', 'bytes': 31950, 'cold': True}),
       'xa4b': T.mod('xa4b', T.f('xb_s', 'sound', 4, lock=True, inline=False), T.f('xb_c', 'kit', 8, lock=True,
                                                                                    track='cv', inline=False)),
       # core-a4mk2 0.14: perf- and step-scope fields, the kit and track arrays the core moves with stock's
       'kperf': T.mod('kperf', T.f('kp_m', 'perf', 6), T.f('kp_n', 'perf', 1)),
       'kstep': T.mod('kstep', T.f('ks_s', 'step', 3)),
       'kscene': T.mod('kscene', T.f('kz', 'scene', 4)),
       # a field's "offset": in its record, in the item's bits ("inline": true, and "prefer" where they are free), a
       # cold blob's; one moved, two on the same bits, one across a sector; a lockable one of the CV tracks
       'pwide': T.mod('pw', T.f('pw_a', 'project', 7), T.f('pw_w', 'project', 32, inline=False, offset=70000)),
       'pin': T.mod('pn', T.f('pn_i', 'kit', 8, inline=True, offset=16), T.f('pn_p', 'sound', 4, offset=8),
                    T.f('pn_q', 'kit', 6), T.f('pn_far', 'sound', 4, offset=600)),
       'pin2': T.mod('pn', T.f('pn_i', 'kit', 8, inline=True, offset=32), T.f('pn_p', 'sound', 4, offset=8),
                     T.f('pn_q', 'kit', 6), T.f('pn_far', 'sound', 4, offset=600)),
       'pclash': T.mod('pz', T.f('pz_i', 'kit', 4, inline=True, offset=20)),
       'ppage': T.mod('pp', T.f('pp_x', 'sound', 8, inline=False, offset=8 * store.EXT_PAYLOAD - 2)),
       'xinit': T.mod('xi', T.f('xi_a', 'kit', 7, count=40, init=100),       # arrays and a keyed field with a default
                      T.f('xi_p', 'project', 32, count=2, init=0xFFFFFFFF), T.f('xi_t', 'step', 3, init=2)),
       # FORGET DATA of an extension field: the next field goes above its bits, a pinned one on them repacks
       'xtold': T.mod('xt', T.f('xt_t', 'project', 16, inline=False)),
       'xtnew': T.mod('xn', T.f('xn_n', 'project', 8, inline=False)),
       'xtpin': T.mod('xp', T.f('xp_n', 'project', 8, inline=False, offset=4)),
       'pcold': T.mod('pc', {'sym': 'pc_b', 'scope': 'project', 'bytes': 100, 'cold': True, 'offset': 8 * 4000},
                      {'sym': 'pc_x', 'scope': 'project', 'bytes': 12, 'offset': 8 * 2000}),
       'pcv': T.mod('pv', T.f('pv_c', 'kit', 8, lock=True, cc=True, track='cv', inline=True, offset=48),
                    T.f('pv_x', 'kit', 8, lock=True, inline=False, offset=64))}
KA4 = ('perf', 'step')                                     # core-a4mk2 0.14 exports core_perf_moved, core_step_moved
A4_FLASHED = [(SYN, 0x70), (SYN | 1, 0x71), (FXT, 0x70), (CVT | 2, 0x70 | store.CV_FLAG)]
A4_SYN_FULL = [(SYN | i, c) for i, c in enumerate(range(0x70, 0x7f))]         # 15 synth codes: one left

A4_RUNS = [
    ('a4 fresh, nothing', [(a4(), ['place', []])]),
    ('a4 the AE mods', [(a4(used={'kit': 40}), ['place', ['wave', 'reslim']]),
                        (a4(used={'kit': 40}), ['fit', ['dist', 'wave', 'reslim']]),
                        (a4(used={'kit': 40}), ['place', ['dist', 'reslim']]),
                        (a4(used={'kit': 40}), ['place', ['wave', 'reslim']])]),
    ('a4 kinds', [(a4(codes=A4_FLASHED), ['place', ['wave', 'kfx', 'kcv']]),
                  (a4(codes=A4_FLASHED), ['place', ['wave', 'kfx', 'kcv2']]),
                  (a4(codes=A4_FLASHED), ['place', ['wave', 'kcv']]),
                  (a4(codes=A4_FLASHED), ['place', ['wave', 'kfx', 'kcv']])]),
    ('a4 flashed takes a code', [(a4(), ['place', ['wave', 'kfx']]),
                                 (a4(codes=[(SYN, 0x7f), (FXT, 0x7f)]), ['place', ['wave', 'kfx']])]),
    ('a4 codes run out', [(a4(codes=A4_SYN_FULL), ['place', ['syn2']]), (a4(codes=A4_SYN_FULL), ['place', ['syn1']]),
                          (a4(codes=A4_SYN_FULL), ['fit', ['syn1', 'syn2', 'kfx']]),
                          (a4(codes=A4_SYN_FULL), ['place', ['syn1', 'kfx']])]),
    ('a4 park, forget, return', [(a4(), ['place', ['dist', 'kcv']]), (a4(), ['place', ['kcv']]),
                                 (a4(), ['forget', 'dist']), (a4(), ['place', ['kcv', 'dist']])]),
    ('a4 ccs', [(a4(ccs=[(0, 101)]), ['place', ['wave', 'kfx', 'kcv']]),
                (a4(spare=0), ['fit', ['hand', 'wave']])]),
    ('a4 handles and inits', [(a4(inits=2), ['place', ['hand', 'kcv']])]),
    # core-a4mk2 0.16: the extension, format 7
    ('a4 ext prefer, false, arrays, blobs', [(xa4(used={'sound': 24}), ['place', ['xa4']]),
                                            (xa4(used={'sound': 24}), ['place', ['xa4', 'xa4b', 'wave']]),
                                            (xa4(used={'sound': 24}), ['place', ['xa4b']]),
                                            (xa4(used={'sound': 24}), ['place', ['xa4', 'xa4b']])]),
    ('a4 ext kinds and flashed growth', [(xa4(codes=A4_FLASHED), ['place', ['xa4b', 'kcv']]),
                                         (xa4(codes=A4_FLASHED, xused={'xkit': 16}), ['place', ['xa4b', 'kcv']])]),
    ('a4 ext arrays with inits park and return', [(xa4(keeps=KA4, inits=1), ['place', ['xinit', 'kcv']]),
                                                  (xa4(keeps=KA4, inits=1), ['place', ['kcv']]),
                                                  (xa4(keeps=KA4, inits=1), ['place', ['xinit', 'kcv']])]),
    ('a4 ext then none', [(xa4(), ['place', ['xa4', 'wave']]), (a4(), ['place', ['wave']])]),
    ('a4 none then ext', [(a4(), ['place', ['wave', 'kcv']]), (xa4(), ['place', ['wave', 'kcv', 'xa4']])]),
    ('a4 ext budget and table', [(xa4(fspare=1), ['fit', ['xa4', 'xa4b']]), (xa4(nfields=2), ['place', ['xa4']])]),
    ('a4 perf and step fields', [(xa4(keeps=KA4), ['place', ['kperf', 'kstep', 'xa4']]),
                                 (xa4(keeps=KA4), ['place', ['kperf', 'xa4']]),
                                 (xa4(keeps=KA4), ['place', ['kperf', 'kstep', 'xa4']]),
                                 (xa4(keeps=KA4), ['place', ['kperf', 'kscene']]),
                                 (xa4(keeps=('perf',)), ['place', ['kperf', 'kstep']]),
                                 (xa4(keeps=KA4, nfields=1), ['place', ['kstep']])]),
    # core-a4mk2 0.15: cold blobs, format 8; a build without cold storage drops the cold scopes
    ('a4 cold park and return', [(ca4(cused={'cproject': 800}), ['place', ['ca4', 'kcv']]), (ca4(), ['place', ['kcv']]),
                                 (ca4(), ['place', ['kcv', 'ca4']]), (ca4(), ['fit', ['ca4', 'ca4z']])]),
    ('a4 cold then none', [(ca4(), ['place', ['ca4', 'wave']]), (xa4(keeps=KA4), ['place', ['wave']])]),
    # a field's "offset": placed there, parked and back, moved; refused only for bits that are not there
    ('a4 offset park, return and move', [(xa4(codes=A4_FLASHED), ['place', ['pwide', 'pin', 'pcv', 'kcv']]),
                                         (xa4(codes=A4_FLASHED), ['place', ['pwide', 'kcv']]),
                                         (xa4(codes=A4_FLASHED), ['place', ['pwide', 'pin', 'pcv', 'kcv']]),
                                         (xa4(codes=A4_FLASHED), ['place', ['pwide', 'pin2', 'pcv', 'kcv']])]),
    ('a4 offset refusals', [(xa4(used={'kit': 20}), ['fit', ['pin', 'wave']]), (xa4(), ['fit', ['pin', 'pclash']]),
                            (xa4(), ['fit', ['ppage', 'pwide']]), (xa4(xused={'xproject': 70008}), ['fit', ['pwide']]),
                            (a4(), ['fit', ['pwide']])]),
    ('a4 offset on held bits repacks', [(xa4(), ['place', ['reslim', 'kfx']]), (xa4(), ['place', ['reslim', 'kfx', 'pin']]),
                                        (xa4(xused={'xproject': 70008}), ['place', ['kfx']])]),
    ('a4 ext forget leaves the bits unused', [(xa4(), ['place', ['xtold', 'kcv']]), (xa4(), ['place', ['kcv']]),
                                              (xa4(), ['forget', 'xt']), (xa4(), ['place', ['kcv', 'xtnew']]),
                                              (xa4(), ['place', ['kcv', 'xtnew', 'xtpin']])]),
    ('a4 offset of a cold blob', [(ca4(), ['place', ['pcold', 'ca4']]),
                                  (ca4(cused={'cproject': 8 * 4050}), ['fit', ['pcold', 'ca4']])]),
]


def run(steps, mods=M):
    out, st = [], None
    for bj, (op, arg) in steps:
        b = make_base(bj)
        if op == 'fit':
            out.append({'fit': [list(r) for r in ds.fit(b, ds.Want([mods[k] for k in arg], b.requests))]})
        elif op == 'forget':
            st, changed = ds.forget(st, arg)
            out.append({'store': ds.encode(st).hex(), 'changed': changed})
        else:
            try:
                p = ds.allocate(b, st, ds.Want([mods[k] for k in arg], b.requests))
            except ModError as e:
                out.append({'error': str(e)})
                continue
            st = ds.decode(p.bytes)
            assert st is not None and ds.encode(st) == p.bytes
            out.append(p.summary())
    return out


def main():
    for name, mods, runs in (('drivestore-vectors.json', M, RUNS), ('drivestore-a4-vectors.json', A4M, A4_RUNS)):
        data = {'mods': mods, 'runs': [{'name': n, 'steps': [[bj, s] for bj, s in steps],
                                        'results': run(steps, mods)} for n, steps in runs]}
        path = os.path.join(ROOT, 'js', 'test', name)
        with open(path, 'w', newline='\n') as fh:
            json.dump(data, fh, indent=1, sort_keys=True)
            fh.write('\n')
        print('wrote %s: %d runs' % (path, len(runs)))


if __name__ == '__main__':
    main()
