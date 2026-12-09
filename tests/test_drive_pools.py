# SPDX-License-Identifier: GPL-2.0-or-later
"""+Drive id pools (docs/DRIVE.md, "Id pools on the +Drive"): the boot linker (dlink.c, both loaders) gives
each +Drive mod's "pool_ids" ids from a pool a flashed module or a living +Drive mod declares, from the
pool's top down past the ids the flashed modules hold, kept from boot to boot in /mods/.store (the header's
flags bit 0, after the knob runs), as store.pool_ids keeps a lockfile's. Its descriptor says so (F_POOLS, the loader's
export drive_id_pools; the pools as claims of kind 5, the flashed ids as claims of kind 6), so the host
twin (elekloader/drive.py) does the same on that build only. A build given the unit's .store
(`--drive-store`) gives new flashed ids past the +Drive's.

Built for the computer and run on made-up Analog Four MKII and Analog Rytm MKII builds against the twin,
with /mods/.store carried from one boot to the next: the same records, area bytes, tables and .store.

    python tests/test_drive_pools.py

Needs a C compiler (cc)."""
import json
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

from elekloader import desc, drive, drive_store as ds, link, store                 # noqa: E402
from elekloader.elemod import ModError                                              # noqa: E402
from test_link_refusals import Bench                                                # noqa: E402
import test_drive as TD                                                             # noqa: E402
from test_drive_abs16 import A4, AR2, build_host                                    # noqa: E402
from test_drive_knobs import boot, compare, raw                                     # noqa: E402

POOL = 'mach'                                   # the flashed framework's pool: ids 0..9


def flashed(B, pools=True):
    """The loaders' kind of build, keeping +Drive storage: a framework module declaring the pool mach
    (0..9), a flashed module holding two of its ids, and (pools) a loader exporting drive_id_pools."""
    mods = TD.flashed(B, store=True, stage_top=True, payload_skip=True, abs16=True, collections=True)
    loader = mods[1]
    if pools:
        loader['symbols']['drive_id_pools'] = ['abs', 1]
        loader['exports'].append('drive_id_pools')
    fw = B.other('framework')
    fw['id_pools'] = {POOL: [0, 9]}
    fu = B.other('flash-user')
    fu['sections']['.run'] = {'align': 4, 'len': 8, 'parts': [['hex', '00' * 8]]}
    fu['pool_ids'] = {POOL: 2}
    fu['imports'] = fu.get('imports', []) + ['__pool_' + POOL]
    fu['relocs'] = fu.get('relocs', []) + [['.run', 0, 'abs32', 'sym:__pool_' + POOL, 0],
                                           ['.run', 4, 'abs32', 'sym:__pool_' + POOL, 1]]
    return mods + [fw, fu]


class Built:
    def __init__(self, B, pools=True):
        out = link.link([link.Mod2(d, d['id']) for d in flashed(B, pools)], B.img)
        self.B, self.out = B, out
        self.build = drive.load_build(out.image)
        ddr_base, run_end = out.layout['ddr']
        o = out.layout['run_load'] - B.dev.main_load
        self.ram_base = ddr_base
        self.ram = bytes(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']


def pm(B, ident, n=0, pool=POOL, declare=None, refs=None):
    """A +Drive mod with 24 bytes of .run: with n, "pool_ids" {pool: n}, .run+12 an abs32 to __pool_<pool>
    (its first id) and .run+16 one to its last, .run+20 an abs16 to its first; declare: its "id_pools"."""
    d = TD.dmod(B, ident)
    d['sections']['.run'] = {'align': 4, 'len': 24, 'parts': [['hex', '4e714e714e750000' + '00' * 16]]}
    if n:
        d['pool_ids'] = {pool: n}
        d['imports'] = d['imports'] + ['__pool_' + pool]
        d['relocs'] = d['relocs'] + (refs if refs is not None else
                                     [['.run', 12, 'abs32', 'sym:__pool_' + pool, 0],
                                      ['.run', 16, 'abs32', 'sym:__pool_' + pool, n - 1],
                                      ['.run', 20, 'abs16', 'sym:__pool_' + pool, 0]])
    if declare:
        d['id_pools'] = declare
    return d


def run_ids(F, r, ram, ident):
    """The first id, last id and abs16 that ident's .run holds at +12."""
    o = r.base[(ident, '.run')] + 12 - F.ram_base
    return struct.unpack('>IIH', ram[o:o + 10])


def device(work, check, name, src):
    exe = build_host(work, src, 'drive_link_host_pools_' + name)
    key = 'analog-four-mk2' if name == 'a4' else 'analog-rytm-mk2'
    with Bench(key) as B:
        F = Built(B)
        b = F.build
        check(name + ': drive_id_pools sets F_POOLS, the pool a claim of kind 5, the flashed ids of kind 6',
              b.d['flags'] & desc.F_POOLS and b.id_pools and b.flashed_pools == {POOL: (0, 9, 'framework')}
              and b.pool_held == {POOL: [(0, 1, 'flash-user')]}, (b.d['flags'], b.flashed_pools, b.pool_held))
        check(name + ': the descriptor\'s text names it', '+Drive id pools' in desc.dump(b.d)
              and 'claim id pool by module' in desc.dump(b.d))

        def alike(what, mods, prev=None, build=F):
            sm, ram, st = boot(exe, build, mods, prev, work)
            r = drive.link(build.build, [(m['id'] + '.elemod', raw(m)) for m in mods], prev)
            bad = compare(build, sm, ram, st, r)
            check('%s: %s: C and twin agree' % (name, what), not bad, bad)
            return sm, ram, st, r

        def why(r):
            return {c.id: (drive.CODES[c.code][0] if c.code else 'ok', c.detail) for c in r.choices}

        # boot 1: ids from the pool's top down, past the flashed ones; relocated as ids, not sums
        sm, ram, st1, r = alike('boot 1', [pm(B, 'pa', 2), pm(B, 'pb', 1)])
        check(name + ': boot 1: all load', all(x['state'] == 1 for x in sm['status']), why(r))
        check(name + ': boot 1: pa 9 and 8, pb 7', r.pool_ids == {POOL: {'pa': [9, 8], 'pb': [7]}}, r.pool_ids)
        check(name + ': boot 1: __pool_mach relocated as ids', run_ids(F, r, ram, 'pa') == (9, 8, 9)
              and run_ids(F, r, ram, 'pb') == (7, 7, 7), (run_ids(F, r, ram, 'pa'), run_ids(F, r, ram, 'pb')))
        s1 = ds.decode(st1)
        check(name + ': boot 1: the .store has the pool ids\' flag and the ids', st1[6:8] == bytes([0, ds.FLAG_POOLS])
              and s1['pool_ids'] == [{'pool': POOL, 'mod': 'pb', 'index': 0, 'id': 7},
                                     {'pool': POOL, 'mod': 'pa', 'index': 1, 'id': 8},
                                     {'pool': POOL, 'mod': 'pa', 'index': 0, 'id': 9}], s1)
        check(name + ': a build given this .store keeps the +Drive\'s ids', ds.reserve(s1)['pool_ids'] == {POOL: [7, 8, 9]},
              ds.reserve(s1))

        # boot 2: pb keeps its id, pa's are freed and kept for it, pc takes a new one
        sm, ram, st2, r = alike('boot 2', [pm(B, 'pb', 1), pm(B, 'pc', 1)], st1)
        check(name + ': boot 2: pb keeps 7, pc gets 6', r.pool_ids == {POOL: {'pb': [7], 'pc': [6]}}, r.pool_ids)
        check(name + ': boot 2: pa\'s ids freed, kept', [(x['mod'], x['id']) for x in ds.decode(st2)['freed_pool_ids']]
              == [('pa', 8), ('pa', 9)], ds.decode(st2))

        # boot 3: pa back with its ids
        sm, ram, st3, r = alike('boot 3', [pm(B, 'pa', 2), pm(B, 'pb', 1), pm(B, 'pc', 1)], st2)
        check(name + ': boot 3: pa back at 9 and 8', r.pool_ids == {POOL: {'pa': [9, 8], 'pb': [7], 'pc': [6]}},
              r.pool_ids)

        # a pool a +Drive mod declares: the order of /mods/active doesn't matter; its declarer refused, its askers go
        own = {'own': [100, 103]}
        sm, ram, st, r = alike('a +Drive pool', [pm(B, 'u1', 2, 'own'), pm(B, 'decl', declare=own)], st3)
        check(name + ': a +Drive pool: ids from its top', r.pool_ids.get('own') == {'u1': [103, 102]}
              and why(r)['u1'] == ('ok', ''), (r.pool_ids, why(r)))
        gone = pm(B, 'decl', declare=own)
        gone['requires'] = ['core', 'missing-mod']
        sm, ram, st, r = alike('a +Drive pool\'s declarer refused', [pm(B, 'u1', 2, 'own'), gone], st3)
        check(name + ': its asker refused next', why(r)['u1'] == ('pool', 'own undeclared'), why(r))

        # refusals: a flashed pool declared again, a pool declared twice, a pool nothing declares, no id left
        sm, ram, st, r = alike('refusals', [pm(B, 'd1', declare={POOL: [0, 3]}), pm(B, 'd2', declare={'q': [0, 1]}),
                                            pm(B, 'd3', declare={'q': [5, 6]}), pm(B, 'a1', 1, 'nope'),
                                            pm(B, 'a2', 3, 'q'), pm(B, 'a3', 8)])
        check(name + ': refusals: details', why(r) == {
            'd1': ('pool', POOL + ' taken'), 'd2': ('ok', ''), 'd3': ('pool', 'q taken'),
            'a1': ('pool', 'nope undeclared'), 'a2': ('pool', 'q full'), 'a3': ('ok', '')}, why(r))
        sm, ram, st, r = alike('the pool runs out', [pm(B, 'a3', 8), pm(B, 'a4', 1)])
        check(name + ': the pool runs out: the later mod refused', why(r) == {'a3': ('ok', ''), 'a4': ('pool', POOL + ' full')},
              why(r))

        # form: __pool_ only abs32/abs16 below its count; a pool it asks nothing of; bad declarations
        bad_add = pm(B, 'r1', 2, refs=[['.run', 12, 'abs32', 'sym:__pool_' + POOL, 2]])
        bad_pc = pm(B, 'r2', 2, refs=[['.run', 12, 'pc16', 'sym:__pool_' + POOL, 0]])
        not_asked = pm(B, 'r3', 1, refs=[['.run', 12, 'abs32', 'sym:__pool_other', 0]])
        bad_decl = pm(B, 'r4', declare={'x': [5, 4]})
        bad_ask = pm(B, 'r5')
        bad_ask['pool_ids'] = {POOL: 0}
        own_sym = pm(B, 'r6', 1)
        own_sym['symbols']['__pool_' + POOL] = ['abs', 5]
        sm, ram, st, r = alike('form', [bad_add, bad_pc, not_asked, bad_decl, bad_ask, own_sym])
        check(name + ': form: refused', [why(r)[x][0] for x in ('r1', 'r2', 'r3', 'r4', 'r5', 'r6')] == ['format'] * 6,
              why(r))

        # nothing asks: every id freed and kept; a bad .store reads as none
        sm, ram, st4, r = alike('no askers', [pm(B, 'z')], st3)
        s4 = ds.decode(st4)
        check(name + ': no askers: the ids freed, kept', s4['pool_ids'] == []
              and sorted(x['id'] for x in s4['freed_pool_ids']) == [6, 7, 8, 9], s4)
        sm, ram, st, r = alike('a bad .store', [pm(B, 'pb', 1)], st1[:-1] + bytes([st1[-1] ^ 1]))
        check(name + ': a bad .store: a fresh id', r.pool_ids == {POOL: {'pb': [9]}}, r.pool_ids)

        # a build without drive_id_pools: no F_POOLS; an asker's __pool_ is an import nothing gives
        N = Built(B, pools=False)
        check(name + ': without drive_id_pools: no F_POOLS, no pool claims', not N.build.d['flags'] & desc.F_POOLS
              and not N.build.id_pools and not any(k in (desc.CLAIM_POOL, desc.CLAIM_POOL_IDS) for k, _m, _n in N.build.d['claims']))
        sm, ram, st, r = alike('without drive_id_pools', [pm(B, 'pa', 2)], build=N)
        check(name + ': without drive_id_pools: refused as an import', why(r)['pa'] == ('import', '__pool_' + POOL), why(r))


def flash_side(check):
    """The flash linker with the unit's +Drive ids (--drive-store): new ids skip them until none else is left."""
    lock = {}
    got, notes = store.pool_ids(lock, 'p', {'a': 3}, [0, 3], avoid=[1, 3])
    check('flash: new ids skip the +Drive\'s', got == {'a': [0, 2, 1]} and any('the +Drive holds' in n for n in notes),
          (got, notes))
    lock = {}
    got, _n = store.pool_ids(lock, 'p', {'a': 1, 'b': 1}, [0, 3])
    store.pool_ids(lock, 'p', {'b': 1}, [0, 3])
    got, notes = store.pool_ids(lock, 'p', {'b': 1, 'c': 1, 'd': 1}, [0, 3], avoid=[0, 3])
    check('flash: a freed id that is the +Drive\'s goes out again last, with a note',
          got == {'b': [1], 'c': [2], 'd': [0]} and any('d: id 0' in n and 'the +Drive holds' in n for n in notes),
          (got, notes))
    got, notes = store.pool_ids({}, 'p', {'a': 2}, [0, 3], taken=[3], down=True)
    check('+Drive: from the top down, past the taken', got == {'a': [2, 1]}, got)
    try:
        store.pool_ids({}, 'p', {'a': 5}, [0, 3])
        check('a pool too small raises with the mod', False)
    except ModError as e:
        check('a pool too small raises with the mod', e.mod == 'a')
    drv = {'id': '0x00000001', 'low': {s: 0 for s in store.SCOPES}, 'codes': [], 'ccs': [],
           'pool_ids': {'p': [2, 3]}}
    store.check_drive(drv, 'analog-rytm-mk2')
    try:
        store.check_drive(dict(drv, pool_ids={'p': [3, 2]}), 'analog-rytm-mk2')
        check('the lockfile\'s "drive" "pool_ids" is checked', False)
    except ModError:
        check('the lockfile\'s "drive" "pool_ids" is checked', True)
    with Bench('analog-rytm-mk2') as B:
        mods = [link.Mod2(d, d['id']) for d in flashed(B)]
        out = link.link(mods, B.img, drive=drv)
        check('flash: a build with the .store\'s ids keeps them free', out.pool_ids[POOL]['flash-user'] == [0, 1]
              and out.store['drive']['pool_ids'] == {'p': [2, 3]}, (out.pool_ids, out.store.get('drive')))
        drv2 = dict(drv, pool_ids={POOL: [0, 9]})
        out = link.link(mods, B.img, drive=drv2)
        check('flash: ... and gives new ids past them', out.pool_ids[POOL]['flash-user'] == [1, 2], out.pool_ids)


def main():
    work = tempfile.mkdtemp()
    fails = []

    def check(name, cond, info=''):
        print('%s %s %s' % ('ok  ' if cond else 'FAIL', name, info if not cond else ''))
        if not cond:
            fails.append(name)

    flash_side(check)
    device(work, check, 'a4', A4)
    device(work, check, 'rytm', AR2)
    print('all passed' if not fails else '%d failed' % len(fails))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
