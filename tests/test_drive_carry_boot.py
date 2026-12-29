# SPDX-License-Identifier: GPL-2.0-or-later
"""Mod storage carried between built in and loaded, through whole builds and boots (docs/DRIVE-CARRY.md, "Places the flashed
build keeps"): made-up Analog Rytm MKII and Analog Four MKII builds from link.link, their boot linkers
(mods/drive-loader-ar2, mods/drive-loader-a4mk2: dlink.c, dstore.c) built for the computer, against the twin
(elekloader/drive.py). A mod with fields of every kind, lock codes, a pool id and (on the Rytm) a machine slot is
built in, taken out and loaded, and built in again with the unit's .store given: its places, codes, pool id and slot
stay the same, and the layout IDs know each other.

    python tests/test_drive_carry_boot.py

Needs a C compiler (cc)."""
import copy
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

from elekloader import desc, drive, drive_store as ds, link, store                 # noqa: E402
from test_link_refusals import Bench                                                # noqa: E402
import test_drive as TD                                                             # noqa: E402
from test_drive_abs16 import A4, AR2, build_host as build_a4                         # noqa: E402
from test_drive_link import build_host as build_ar2                                  # noqa: E402
from test_drive_link_store import boot, compare, storage_mod                         # noqa: E402

POOL = 'mach'


class Built:
    """A flashed build of core, a loader (with drive_layout, unless not layout), a pool's framework and more."""

    def __init__(self, B, more=(), lock=None, state=None, layout=True):
        rytm = B.dev.key == 'analog-rytm-mk2'
        docs = TD.flashed(B, store=True, ext=True, cold=True, stage_top=True, collections=True, offsets=True, layout=layout,
                          payload_skip=not rytm, abs16=not rytm)
        if rytm:                                    # the core's own LFO destination fields, for "lfo" fields
            docs[0]['imports'] += [store.LOCK_DST, store.FX_LOCK_DST]
        names = ['drive_id_pools'] + ['drive_machines'] * rytm
        docs[1]['symbols'].update({n: ['abs', 1] for n in names})
        docs[1]['exports'] += names
        fw = B.other('framework')
        fw['id_pools'] = {POOL: [0, 9]}
        out = link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in docs + [fw] + list(more)], B.img, lock, drive=state)
        self.B, self.out = B, out
        self.build = drive.load_build(out.image)
        ddr_base, run_end = out.layout['ddr']
        o = out.layout['run_load'] - B.dev.main_load
        self.ram_base = ddr_base
        self.ram = bytes(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']


def mod(B, ident, fields, pools=0, machines=()):
    """A mod with storage that is the same file built in and loaded."""
    d = storage_mod(B, {'id': ident, 'storage': fields})
    if pools:
        d['pool_ids'] = {POOL: pools}
        d['imports'] = d['imports'] + ['__pool_' + POOL]
        d['relocs'] = d['relocs'] + [['.run', 0, 'abs32', 'sym:__pool_' + POOL, 0]]
        d['sections'] = {'.run': dict(d['sections']['.run'])}
        n = d['sections']['.run']['len']
        d['relocs'][-1][1] = n
        d['sections']['.run'].update(len=n + 4, parts=[['hex', '00' * (n + 4)]])
    if machines:
        d['machine_knobs'] = list(machines)
        d['imports'] = d['imports'] + ['__machines']
        n = d['sections']['.run']['len']
        d['relocs'] = d['relocs'] + [['.run', n + 4 * i, 'abs32', 'sym:__machines', i] for i in range(len(machines))]
        n += 4 * len(machines)
        d['sections']['.run'].update(len=n, parts=[['hex', '00' * n]])
    return d


def places(fields, mid):
    return {f['sym']: (f['scope'], f['offset'], f['bits'], f.get('count'), f.get('bytes')) for f in fields if f['mod'] == mid}


def codes(rows, mid):
    return {c['sym']: (c.get('kind'), c['code']) for c in rows if c['mod'] == mid}


def device(work, check, key):
    rytm = key == 'analog-rytm-mk2'
    exe = build_ar2(work) if rytm else build_a4(work, A4, 'drive_link_host_carry_a4')
    with Bench(key) as B:
        def alike(what, F, mods, prev=None):
            sm, ram, st = boot(exe, F, mods, prev, work)
            r = drive.link(F.build, [(m['id'] + '.elemod', TD_raw(m)) for m in mods], prev)
            check('%s: %s: C and twin agree' % (key, what), not compare(F, sm, ram, st, r), compare(F, sm, ram, st, r))
            check('%s: %s: every mod loads' % (key, what), all(c.code == 0 for c in r.choices),
                  [(c.id, c.code, c.detail) for c in r.choices])
            cm, _r, _s = boot(exe, F, mods, prev, work, check=True)
            check('%s: %s: the MODS page check agrees' % (key, what), all(x['code'] == 0 for x in cm['status']), cm['status'])
            return st, r

        M = mod(B, 'carry', [
            {'sym': 'c_in', 'scope': 'sound', 'bits': 7, 'lock': True, 'inline': True, 'init': 5,
             **({'lfo': True} if rytm else {})},
            {'sym': 'c_kit', 'scope': 'kit', 'bits': 6, 'lock': True},
            {'sym': 'c_out', 'scope': 'sound', 'bits': 9, 'inline': False},
            {'sym': 'c_arr', 'scope': 'track', 'bits': 7, 'count': 64},
            {'sym': 'c_proj', 'scope': 'project', 'bits': 12},
            {'sym': 'c_blob', 'scope': 'project', 'bytes': 700},
            {'sym': 'c_cold', 'scope': 'project', 'bytes': 260096, 'cold': True}], pools=1, machines=[1] if rytm else ())
        N = mod(B, 'next', [{'sym': 'n_in', 'scope': 'sound', 'bits': 5, 'lock': True},
                            {'sym': 'n_cold', 'scope': 'project', 'bytes': 9000, 'cold': True}], pools=1,
                machines=[1] if rytm else ())

        # built in, then loaded: every place, the code, the pool id and the slot are the flashed ones
        F1 = Built(B, [M])
        L1 = F1.out.store
        F2 = Built(B, lock=L1)
        L2 = F2.out.store
        check(key + ': the descriptor says so, ABI 1.5', F2.build.d['abi'] == (1, 5) and F2.build.d['flags'] & desc.F_LAYOUT
              and 'kept places taken back' in desc.dump(F2.build.d), F2.build.d['abi'])
        st, r = alike('built in, then loaded', F2, [M, N])
        got = r.placed.state
        check(key + ': loaded where it was built in', places(got['fields'], 'carry') == places(L1['fields'], 'carry'),
              (places(got['fields'], 'carry'), places(L1['fields'], 'carry')))
        check(key + ': its lock codes', codes(got['codes'], 'carry') == codes(L1['codes'], 'carry'),
              (got['codes'], L1['codes']))
        pid = [x['id'] for x in L1['pool_ids'] if x['mod'] == 'carry']
        check(key + ': its pool id', r.pool_ids[POOL]['carry'] == pid, (r.pool_ids, pid))
        if rytm:
            slot = [x['slot'] for x in L1['machines'] if x['mod'] == 'carry']
            check(key + ': its machine slot', r.machines['carry'] == slot, (r.machines, slot))
        st0, r0 = alike('loaded alone', F2, [M])
        check(key + ': loaded alone, the layout is the flashed one', r0.placed.id == F2.build.base.flashed_id
              and ds.decode(st0)['fields'] == [], (hex(r0.placed.id), ds.decode(st0)))
        # taken out and back, another mod there all along
        st1, _r = alike('taken out', F2, [N], st)
        st2, r2 = alike('and back', F2, [M, N], st1)
        check(key + ': back in the same places', places(r2.placed.state['fields'], 'carry') == places(L1['fields'], 'carry'))

        # loaded first, then built in with the unit's .store given: the build takes the loader's places
        E = Built(B)
        s1, q1 = alike('loaded on a build that never had it', E, [M, N])
        G = Built(B, [M], lock=E.out.store, state=ds.decode(s1))
        L3 = G.out.store
        check(key + ': built in at the places the loader gave', places(L3['fields'], 'carry')
              == places(q1.placed.state['fields'], 'carry') and codes(L3['codes'], 'carry') == codes(q1.placed.state['codes'], 'carry'),
              (places(L3['fields'], 'carry'), places(q1.placed.state['fields'], 'carry')))
        check(key + ': and at its pool id', [x['id'] for x in L3['pool_ids'] if x['mod'] == 'carry'] == q1.pool_ids[POOL]['carry'],
              (L3['pool_ids'], q1.pool_ids))
        if rytm:
            check(key + ': and its machine slot', [x['slot'] for x in L3['machines'] if x['mod'] == 'carry']
                  == q1.machines['carry'], (L3['machines'], q1.machines))
        check(key + ': the +Drive\'s layout is an ancestor', '0x%08x' % q1.placed.id in L3['ancestors'], L3['ancestors'])
        # the next boot of that build: the other mod keeps its places, from the .store and without it
        for what, prev in (('with its .store', s1), ('the .store gone', None)):
            _s, q = alike('the other mod after the build, ' + what, G, [N], prev)
            check('%s: the other mod stays, %s' % (key, what), places(q.placed.state['fields'], 'next')
                  == places(q1.placed.state['fields'], 'next') and codes(q.placed.state['codes'], 'next')
                  == codes(q1.placed.state['codes'], 'next') and q.pool_ids[POOL]['next'] == q1.pool_ids[POOL]['next'],
                  (places(q.placed.state['fields'], 'next'), places(q1.placed.state['fields'], 'next')))
        # and out of the build again: loaded, everything where it was from the start
        H = Built(B, lock=L3)
        _s, q = alike('out of the build again', H, [M, N], s1)
        check(key + ': out of the build again, the same places', places(q.placed.state['fields'], 'carry')
              == places(q1.placed.state['fields'], 'carry') and q.pool_ids == q1.pool_ids and q.machines == q1.machines,
              (q.pool_ids, q1.pool_ids, q.machines, q1.machines))

        # the same where the loader has repacked scopes since: the build takes their generations too, and its first
        # boot repacks nothing
        old = ds.decode(s1)
        for s, g in (('sound', 8), ('xtrack', 3), ('cproject', 2)):
            old['scopes'][s]['gen'] = g
        old['ids'] = [0x1000 + i for i in range(15)]        # and a full list of earlier layouts, none a flashed one
        s8, q8 = alike('loaded, scopes repacked before', E, [M, N], ds.encode(old))
        G = Built(B, [M], lock=E.out.store, state=ds.decode(s8))
        gens = G.out.store['generation']
        check(key + ': a repacked .store carries over', G.out.drive_carry['ok'] and (gens['sound'], gens['xtrack'],
              gens['cproject'], gens['kit']) == (8, 3, 2, 1), (G.out.drive_carry, gens))
        check(key + ': at the places the loader gave', places(G.out.store['fields'], 'carry')
              == places(q8.placed.state['fields'], 'carry'))
        for what, more in (('alone', []), ('beside the other mod', [N])):
            _s, q = alike('the first boot after it, ' + what, G, more, s8)
            check('%s: no scope repacked, %s' % (key, what), q.placed.generations == q8.placed.generations
                  and q8.placed.id in q.placed.ancestors and E.build.base.flashed_id in G.build.base.ancestors and q.placed.id == G.build.base.flashed_id, q.placed.notes)

        # the build's first extension field, with no .store given: only the scope it is in repacks
        R = mod(B, 'rows', [{'sym': 'r_arr', 'scope': 'track', 'bits': 7, 'count': 64}])
        s1, q1 = alike('a mod with extension fields loaded', E, [R])
        S = Built(B, [mod(B, 'first', [{'sym': 'f_blob', 'scope': 'project', 'bytes': 80}])], lock=E.out.store)
        check(key + ': the first extension field', S.out.store['generation']['xtrack'] == 1
              and 'xtrack' not in E.out.store['generation'], S.out.store['generation'])
        for what, more in (('loaded', [R]), ('parked', [])):
            _s, q = alike('after the first extension field, ' + what, S, more, s1)
            check('%s: its fields stay, %s' % (key, what), q.placed.generations['xtrack'] == 0
                  and places(q.placed.state['fields'] + q.placed.state['parked'], 'rows') == places(q1.placed.state['fields'], 'rows')
                  and q1.placed.id in [q.placed.id] + q.placed.ancestors, q.placed.notes)

        # a flashed mod's "on_request" field, asked for only by a loaded mod: the build places it, and with the unit's
        # .store given it takes no bits of the loaded mod's
        own = {'sym': 's_own', 'scope': 'sound', 'bits': 5}
        tempo = {'sym': 's_tempo', 'scope': 'project', 'bits': 16, 'count': 127, 'on_request': True}
        C = dict(mod(B, 'client', [{'sym': 'cl_blob', 'scope': 'project', 'bytes': 700}]),
                 storage_requests=['smpl:s_tempo'])
        P = Built(B, [mod(B, 'smpl', [own])])
        s1, q1 = alike('a client loaded, the field not in the build', P, [C])
        Q = Built(B, [mod(B, 'smpl', [own, tempo])], lock=P.out.store, state=ds.decode(s1))
        check(key + ': the field nobody flashed asks for is placed', Q.out.map['s_tempo'] != 0, Q.out.store_notes)
        _s, q = alike('a client loaded, the field in the build', Q, [C], s1)
        check(key + ': the client keeps its place, no scope repacked', places(q.placed.state['fields'], 'client')
              == places(q1.placed.state['fields'], 'client') and q.placed.generations == q1.placed.generations
              and q1.placed.id in q.placed.ancestors, (q.placed.state['fields'], q.placed.notes))

        # a loader without drive_layout: no record, ABI 1.4 as before, new places and the codes only kept clear of
        O = Built(B, lock=L2, layout=False)
        check(key + ': a loader without drive_layout: ABI 1.4', O.build.d['abi'] == (1, 4) and O.build.layout is None
              and not O.build.d['flags'] & desc.F_LAYOUT, O.build.d['abi'])
        alike('a loader without drive_layout', O, [N])


def TD_raw(m):
    import json
    return (json.dumps(m, indent=1) + '\n').encode()


def main():
    fails = []

    def check(name, cond, info=''):
        print('%s %s %s' % ('ok  ' if cond else 'FAIL', name, info if not cond else ''))
        if not cond:
            fails.append(name)
    work = tempfile.mkdtemp()
    for key in ('analog-rytm-mk2', 'analog-four-mk2'):
        device(work, check, key)
    print('all passed' if not fails else '%d failed: %s' % (len(fails), '; '.join(fails)))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
