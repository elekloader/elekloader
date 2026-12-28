# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes js/test/drivecarry-vectors.json: every call tests/test_drive_carry.py's tests make to the engine (a build
given the unit's .store: drive_store.carry, store.place and store.allocate; a boot on a build that lists its kept
places: drive_store.fit and allocate), its random switches cut to a few seeds, with what it gave; and
tests/test_drive_carry_boot.py's whole builds (link.link given a lockfile and a .store) with their descriptors and
what drive.check says of files on them, and what the live check says of the .store (gui.LoaderModel.check).
test/drivecarry.test.ts checks store.ts, drivestore.ts, link.ts, desc.ts and
drive.ts give the same. Run from the repository root:

    python js/tools/drivecarry_vectors.py [SEEDS OUT]
"""
import hashlib
import json
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT)
sys.path.insert(0, os.path.join(ROOT, 'tests'))

from elekloader import desc, drive, drive_store as ds, gui, store   # noqa: E402
from elekloader.elemod import ModError                     # noqa: E402
import test_drive_carry as T                               # noqa: E402
import test_drive_carry_boot as TB                         # noqa: E402
from test_link_refusals import Bench                       # noqa: E402

SEEDS = 3                                       # of the random switches' 120
calls, seen = [], set()


def rows(d):
    return [list(k) + [v] for k, v in (d or {}).items()]


def alloc_args(kw):
    return {'locks': kw.get('locks', ()), 'ccs': kw.get('ccs', ()), 'inits': rows(kw.get('inits')),
            'cvs': kw.get('cvs', ()), 'drive': kw.get('drive'), 'pins': rows(kw.get('pins')),
            'moves': kw.get('moves', False), 'counts': rows(kw.get('counts')), 'blobs': rows(kw.get('blobs'))}


def base_json(b):
    return {'device': b.device, 'scopes': b.scopes, 'flashed_id': b.flashed_id, 'ancestors': b.ancestors,
            'codes': b.codes, 'ccs': b.ccs, 'inits': b.inits, 'room': b.room, 'live_dst': b.live_dst, 'ext': b.ext,
            'nfields': b.nfields, 'cold': b.cold, 'keeps': sorted(b.keeps), 'flashed_keys': b.flashed_keys,
            'layout': b.layout}


def record(owner, name, given, gave):
    real = getattr(owner, name)

    def call(*a, **kw):
        row = json.loads(json.dumps(dict(given(*a, **kw), call=name if owner is ds else 'store.' + name)))
        try:
            out = real(*a, **kw)
        except ModError as e:
            row['error'] = str(e)
            raise
        else:
            row['out'] = json.loads(json.dumps(gave(out)))
            return out
        finally:
            key = json.dumps(row, sort_keys=True)
            if key not in seen:
                seen.add(key)
                calls.append(row)
    setattr(owner, name, call)


def page(B, mods, lock, state):
    """What the live check says of the lockfile and the .store (gui.LoaderModel.check's "drive_..."), and the mods the
    .store has data of."""
    with tempfile.TemporaryDirectory() as tmp:
        m = gui.LoaderModel(None, tmp, settings=os.path.join(tmp, 'settings.json'))
        m.stock, m.dev, m.rel, m.img = {'ok': True}, B.dev, B.rel, B.img
        paths = [os.path.join(tmp, d['id'] + '.elemod') for d in mods]
        for p, d in zip(paths, mods):
            with open(p, 'wb') as fh:
                fh.write(TB.TD_raw(d))
        c = m.check(paths, lock, state)
    assert c['ok'], c
    return dict({k: v for k, v in c.items() if k.startswith('drive_')}, mods=None if state is None else ds.mods_of(state))


def builds(key):
    """A mod built in, taken out, loaded, and built in again with the unit's .store given (a bad one, and one for a
    loader without drive_layout, too): each build's image, descriptor, lockfile and notes, and drive.check's word."""
    rows, rytm = [], key == 'analog-rytm-mk2'
    with Bench(key) as B:
        def build(name, more=(), lock=None, state=None, layout=True):
            made, real = {}, TB.link.link

            def link(mods, image, lock=None, **kw):
                made['docs'] = [m.doc for m in mods]
                return real(mods, image, lock, **kw)
            TB.link.link = link
            try:
                b = TB.Built(B, more, lock, state, layout)
            finally:
                TB.link.link = real
            at = desc.find(b.out.image)[0]
            blk = b.out.image[at:at + desc.decode(b.out.image, at)['size']]
            rows.append({'name': name, 'docs': made['docs'], 'lock': lock, 'state': None if state is None else ds.encode(state).hex(),
                         'image_sha256': hashlib.sha256(b.out.image).hexdigest(), 'desc': blk.hex(),
                         'store': store.dumps(b.out.store), 'notes': b.out.store_notes, 'carry': b.out.drive_carry,
                         'page': page(B, made['docs'], lock, state), 'checks': []})
            return b

        def check(*mods):                           # drive.ts takes no storage: the mods' ids and slots alone
            files = [(m['id'] + '.elemod', TB.TD_raw(m)) for m in mods]
            r = drive.check(drive.load_build(bytes.fromhex(rows[-1]['desc'])), files)
            rows[-1]['checks'].append({'files': [[n, raw.decode()] for n, raw in files], 'summary': drive.summary(r)})
        M = TB.mod(B, 'carry', [{'sym': 'c_in', 'scope': 'sound', 'bits': 7, 'lock': True, 'inline': True, 'init': 5},
                                {'sym': 'c_arr', 'scope': 'track', 'bits': 7, 'count': 64},
                                {'sym': 'c_cold', 'scope': 'project', 'bytes': 260096, 'cold': True}], pools=1,
                   machines=[1] if rytm else ())
        N = TB.mod(B, 'next', [{'sym': 'n_in', 'scope': 'kit', 'bits': 5, 'lock': True}], pools=9)
        bare = [TB.mod(B, 'carry', [], pools=1, machines=[1] if rytm else ()), TB.mod(B, 'next', [], pools=9),
                TB.mod(B, 'more', [], pools=10)]
        one = build('built in', [M])
        build('taken out', lock=one.out.store)
        check(*bare[:2])
        check(bare[0], bare[2])                     # one id short
        first = build('a build that never had it')
        st = ds.decode(ds.encode(drive.link(first.build, [(m['id'] + '.elemod', TB.TD_raw(m)) for m in (M, N)], None).placed.state))
        build('built in with the .store', [M], first.out.store, st)
        check(*bare[1:2])
        build('a loader without drive_layout', [M], first.out.store, st, False)
        build('the .store of another lockfile', [M], one.out.store, st)
        # a flashed mod that gains an "on_request" field nothing flashed asks for: placed, as the build has a loader
        own = {'sym': 's_own', 'scope': 'sound', 'bits': 5}
        tempo = {'sym': 's_tempo', 'scope': 'project', 'bits': 16, 'count': 127, 'on_request': True}
        was = build('without the field', [TB.mod(B, 'smpl', [own])])
        build('a new "on_request" field', [TB.mod(B, 'smpl', [own, tempo])], was.out.store)
        release = {'version': B.rel.version, 'syxSha256': B.rel.syx_sha256, 'mainSha256': B.rel.main_sha256,
                   'mainLen': B.rel.main_len}
    return {'device': key, 'release': release, 'cases': rows}


def main():
    whole = [builds('analog-rytm-mk2'), builds('analog-four-mk2')]
    # store.allocate's own calls from store.place are not recorded: place's result says enough
    record(ds, 'carry', lambda lock, st, dev, core=None: {'lock': lock, 'store': ds.encode(st).hex(), 'device': dev, 'core': core},
           lambda o: [None if o[0] is None else store.dumps(o[0]), o[1], o[2]])
    record(ds, 'fit', lambda b, w: {'base': base_json(b), 'mods': docs(w)}, lambda o: [list(r) for r in o])
    record(ds, 'allocate', lambda b, prev, w: {'base': base_json(b), 'prev': None if prev is None else ds.encode(prev).hex(),
                                               'mods': docs(w)}, lambda p: p.summary())
    place, allocate = store.place, store.allocate
    record(store, 'place', lambda lock, decls, where, dev, cid, core=None, cold=(), **kw: dict(
        alloc_args(kw), lock=lock, decls=decls, where=rows(where), device=dev, core=core, cold=sorted(cold)), list)
    record(store, 'allocate', lambda lock, decls, dev, core=None, carried=False, **kw: dict(
        alloc_args(kw), lock=lock, decls=decls, device=dev, core=core, carried=carried), lambda o: [store.dumps(o[0]), o[1]])
    rec_place, rec_allocate = store.place, store.allocate

    def quiet(*a, **kw):                        # place calls store.allocate over and over: those stay out
        store.allocate = allocate
        try:
            return rec_place(*a, **kw)
        finally:
            store.allocate = rec_allocate
    store.place = quiet
    init = ds.Want.__init__

    def want(self, mods=(), requests=()):
        init(self, mods, requests)
        self.docs = [dict(m) for m in mods]
    ds.Want.__init__ = want
    global SEEDS
    path = os.path.join(ROOT, 'js', 'test', 'drivecarry-vectors.json')
    if len(sys.argv) == 3:
        SEEDS, path = int(sys.argv[1]), sys.argv[2]
    T.range = lambda *a: range(SEEDS) if a == (120,) else range(*a)
    for name, fn in sorted(vars(T).items()):
        if name.startswith('test_') and callable(fn):
            try:
                fn()
            except AssertionError:              # the random switches count over all their seeds
                assert name == 'test_random_switches_keep_every_value', name
    with open(path, 'w', newline='\n') as fh:
        fh.write('{"builds":%s,\n"calls":[\n%s\n]}\n' % (
            json.dumps(whole, separators=(',', ':')), ',\n'.join(json.dumps(c, separators=(',', ':')) for c in calls)))
    n = {}
    for c in calls:
        n[c['call']] = n.get(c['call'], 0) + 1
    print('wrote %s: %s' % (path, ', '.join('%d %s' % (v, k) for k, v in sorted(n.items()))))


def docs(w):
    return w.docs


if __name__ == '__main__':
    main()
