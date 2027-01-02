# SPDX-License-Identifier: GPL-2.0-or-later
"""+Drive machine slots (docs/DRIVE-MACHINES.md): the Rytm's boot linker (dlink.c, DL_MACHINES) gives each
+Drive mod's "machine_knobs" hidden machine slots, of the slots the flashed build leaves (claims of kind 7, each
with the knobs it has records for), never one a living mod claims by number, kept from boot to boot in
/mods/.store (the header's flags bit 1) as store.machines keeps a lockfile's. Its descriptor says so (F_MACHINES,
the loader's export drive_machines), so the host twin (elekloader/drive.py) does the same on that build only. A
build given the unit's .store (`--drive-store`) gives new flashed slots past the +Drive's.

Built for the computer and run on a made-up Analog Rytm MKII build against the twin, with /mods/.store carried
from one boot to the next: the same records, area bytes, tables and .store.

    python tests/test_drive_machines.py

Needs a C compiler (cc)."""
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
from test_drive_abs16 import AR2, build_host                                        # noqa: E402
from test_drive_knobs import boot, compare, raw                                     # noqa: E402


def machine_mod(B, ident, ks=(), slot_at=None):
    """A flashed mod with "machine_knobs" ks, one core_machines entry per machine naming __machines+i at +0;
    slot_at: one entry naming that slot itself, a claim by number."""
    d = B.other(ident)
    n = len(ks) if slot_at is None else 1
    d['sections']['.run'] = {'align': 4, 'len': 4 * n,
                             'parts': [['hex', ('%08x' % slot_at) if slot_at is not None else '00' * 4 * n]]}
    d['symbols'] = {'e_%s_%d' % (ident.replace('-', '_'), i): ['.run', 4 * i] for i in range(n)}
    if slot_at is None:
        d['machine_knobs'] = list(ks)
        d['imports'] = ['core_fn', '__machines']
        d['relocs'] = [['.run', 4 * i, 'abs32', 'sym:__machines', i] for i in range(n)]
    d['contribute'] = [{'to': 'core_machines', 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:e_%s_%d' % (ident.replace('-', '_'), i), 0]]} for i in range(n)]
    return d


def flashed(B, machines=True):
    """The Rytm loader's kind of build: core_machines (19 entries at most, as core-ar2's), a flashed mod with one
    3-knob machine by count (slot 34) and one claiming slot 51 by number, and (machines) a loader exporting
    drive_machines."""
    mods = TD.flashed(B, store=True, stage_top=True, payload_skip=True, abs16=True, collections=True)
    mods[0]['collections']['core_machines'] = {'entry': 4, 'spare': 19, 'max': 19}
    if machines:
        mods[1]['symbols']['drive_machines'] = ['abs', 1]
        mods[1]['exports'].append('drive_machines')
    return mods + [machine_mod(B, 'flash-mach', [3]), machine_mod(B, 'flash-direct', slot_at=51)]


class Built:
    def __init__(self, B, machines=True, lock=None, drive_keep=None):
        out = link.link([link.Mod2(d, d['id']) for d in flashed(B, machines)], B.img, lock, drive=drive_keep)
        self.B, self.out = B, out
        self.build = drive.load_build(out.image)
        ddr_base, run_end = out.layout['ddr']
        o = out.layout['run_load'] - B.dev.main_load
        self.ram_base = ddr_base
        self.ram = bytes(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']


def mm(B, ident, ks=(), refs=None, names=None):
    """A +Drive mod with machine_knobs ks: .run is 12 bytes of code, then a 4-byte descriptor per machine naming
    __machines+i (abs32) and an abs16 to __machines+0, each machine a core_machines entry."""
    d = TD.dmod(B, ident)
    n = len(ks)
    d['sections']['.run'] = {'align': 4, 'len': 16 + 4 * n,
                             'parts': [['hex', '4e714e714e750000' + '00' * (8 + 4 * n)]]}
    if n:
        d['machine_knobs'] = list(ks)
        d['imports'] = d['imports'] + ['__machines']
        d['symbols'].update({'m_%s_%d' % (ident, i): ['.run', 12 + 4 * i] for i in range(n)})
        d['relocs'] = d['relocs'] + (refs if refs is not None else
                                     [['.run', 12 + 4 * i, 'abs32', 'sym:__machines', i] for i in range(n)]
                                     + [['.run', 12 + 4 * n, 'abs16', 'sym:__machines', 0]])
        d['contribute'] = [{'to': 'core_machines', 'data': '00000000',
                            'relocs': [[0, 'abs32', 'sym:m_%s_%d' % (ident, i), 0]]} for i in range(n)]
    if names:
        d['resources'] = {'names': list(names)}
    return d


def run_slots(F, r, ram, ident, n):
    """The slots ident's descriptors hold, and its abs16."""
    o = r.base[(ident, '.run')] + 12 - F.ram_base
    return list(struct.unpack('>%dI' % n, ram[o:o + 4 * n])), struct.unpack('>H', ram[o + 4 * n:o + 4 * n + 2])[0]


def device(work, check):
    exe = build_host(work, AR2, 'drive_link_host_machines')
    with Bench('analog-rytm-mk2') as B:
        F = Built(B)
        b = F.build
        free = {s: k for s, k in B.dev.machine_slots_for('1').items() if s not in (34, 51)}
        check('drive_machines sets F_MACHINES, the slots the build leaves as claims of kind 7',
              b.d['flags'] & desc.F_MACHINES and b.machines and b.machine_slots == free, (b.d['flags'], b.machine_slots))
        check('the descriptor\'s text names them', '+Drive machine slots' in desc.dump(b.d)
              and 'claim machine slot by module 0: 0x23 0x8' in desc.dump(b.d))

        def alike(what, mods, prev=None, build=F):
            sm, ram, st = boot(exe, build, mods, prev, work)
            r = drive.link(build.build, [(m['id'] + '.elemod', raw(m)) for m in mods], prev)
            bad = compare(build, sm, ram, st, r)
            check('%s: C and twin agree' % what, not bad, bad)
            return sm, ram, st, r

        def why(r):
            return {c.id: (drive.CODES[c.code][0] if c.code else 'ok', c.detail) for c in r.choices}

        # boot 1: the fewest knobs that are enough, then the lowest slot; relocated as slots, not sums
        sm, ram, st1, r = alike('boot 1', [mm(B, 'ma', [1, 1]), mm(B, 'mb', [8])])
        check('boot 1: all load', all(x['state'] == 1 for x in sm['status']), why(r))
        check('boot 1: ma 45 and 48, mb 35', r.machines == {'ma': [45, 48], 'mb': [35]}, r.machines)
        check('boot 1: __machines relocated as slots', run_slots(F, r, ram, 'ma', 2) == ([45, 48], 45)
              and run_slots(F, r, ram, 'mb', 1) == ([35], 35), (run_slots(F, r, ram, 'ma', 2), run_slots(F, r, ram, 'mb', 1)))
        s1 = ds.decode(st1)
        check('boot 1: the .store has the machines\' flag and the slots', st1[6:8] == bytes([0, ds.FLAG_MACHINES])
              and s1['machines'] == [{'mod': 'mb', 'index': 0, 'slot': 35, 'knobs': 8},
                                     {'mod': 'ma', 'index': 0, 'slot': 45, 'knobs': 1},
                                     {'mod': 'ma', 'index': 1, 'slot': 48, 'knobs': 1}], s1.get('machines'))
        check('a build given this .store keeps the +Drive\'s slots', ds.reserve(s1).get('machines') == [35, 45, 48],
              ds.reserve(s1))

        # boot 2: mb keeps its slot, ma's are freed and kept for it, mc takes a new one past them
        sm, ram, st2, r = alike('boot 2', [mm(B, 'mb', [8]), mm(B, 'mc', [4])], st1)
        check('boot 2: mb keeps 35, mc gets 49', r.machines == {'mb': [35], 'mc': [49]}, r.machines)
        check('boot 2: ma\'s slots freed, kept', [(x['mod'], x['slot']) for x in ds.decode(st2)['freed_machines']]
              == [('ma', 45), ('ma', 48)], ds.decode(st2))

        # boot 3: ma back in its slots
        sm, ram, st3, r = alike('boot 3', [mm(B, 'ma', [1, 1]), mm(B, 'mb', [8]), mm(B, 'mc', [4])], st2)
        check('boot 3: ma back at 45 and 48', r.machines == {'ma': [45, 48], 'mb': [35], 'mc': [49]}, r.machines)

        # a machine needing more knobs than its slot has moves; a slot a living mod claims by number is given up
        sm, ram, st, r = alike('a bigger machine moves', [mm(B, 'ma', [5, 1]), mm(B, 'mb', [8])], st3)
        check('a bigger machine moves: ma 0 to 43', r.machines == {'ma': [43, 48], 'mb': [35]}, r.machines)
        sm, ram, st, r = alike('a claim by number', [mm(B, 'ma', [1, 1]), mm(B, 'mb', [8]),
                                                     mm(B, 'md', names=['machine:45'])], st3)
        check('a claim by number: ma leaves 45 (49 kept for mc)', r.machines == {'ma': [43, 48], 'mb': [35]}, r.machines)

        # refusals: no slot with that many knobs, the slots run out (the later mod in id order)
        sm, ram, st, r = alike('refusals', [mm(B, 'r1', [16]), mm(B, 'r2', [8] * 10), mm(B, 'r3', [8])])
        check('refusals: details', why(r) == {'r1': ('machines', '16 knobs: none free'), 'r2': ('ok', ''),
                                              'r3': ('machines', '8 knobs: none free')}, why(r))
        check('refusals: r2 has the ten 8-knob slots', r.machines == {'r2': [35, 36, 37, 38, 39, 40, 41, 42, 44, 46]},
              r.machines)

        # form: __machines only abs32/abs16 below its count; its own symbol; bad machine_knobs; too many in all
        bad_add = mm(B, 'f1', [1], refs=[['.run', 12, 'abs32', 'sym:__machines', 1]])
        bad_pc = mm(B, 'f2', [1], refs=[['.run', 12, 'pc16', 'sym:__machines', 0]])
        own_sym = mm(B, 'f3', [1])
        own_sym['symbols']['__machines'] = ['abs', 40]
        bad_k = mm(B, 'f4', [1])
        bad_k['machine_knobs'] = [17]
        bad_s = mm(B, 'f5', [1])
        bad_s['machine_knobs'] = ['1']
        bad_l = mm(B, 'f6', [1])
        bad_l['machine_knobs'] = 1
        sm, ram, st, r = alike('form', [bad_add, bad_pc, own_sym, bad_k, bad_s, bad_l])
        check('form: refused', [why(r)['f%d' % i][0] for i in range(1, 7)] == ['format'] * 6, why(r))
        many = [mm(B, 'z%d' % i, [0] * 16) for i in range(5)]
        sm, ram, st, r = alike('too many machines in all', many)
        check('too many machines in all: the fifth file refused (limit)', why(r)['z4'][0] == 'limit', why(r))

        # nothing asks: every slot freed and kept; a bad .store reads as none
        sm, ram, st4, r = alike('no askers', [mm(B, 'z')], st3)
        s4 = ds.decode(st4)
        check('no askers: the slots freed, kept', s4['machines'] == []
              and sorted(x['slot'] for x in s4['freed_machines']) == [35, 45, 48, 49], s4)
        sm, ram, st, r = alike('a bad .store', [mm(B, 'mb', [8])], st1[:-1] + bytes([st1[-1] ^ 1]))
        check('a bad .store: a fresh slot', r.machines == {'mb': [35]}, r.machines)

        # a later flashed build that takes a +Drive slot: the +Drive's machine moves
        lock = dict(F.out.store, machines=[{'mod': 'flash-mach', 'index': 0, 'slot': 45, 'knobs': 3}])
        G = Built(B, lock=lock)
        check('a build whose lockfile holds 45 leaves +Drive mods the rest', 45 not in G.build.machine_slots
              and 34 in G.build.machine_slots, sorted(G.build.machine_slots))
        sm, ram, st, r = alike('the flashed build took 45', [mm(B, 'ma', [1, 1]), mm(B, 'mb', [8])], st3, build=G)
        check('the flashed build took 45 and left 34: ma 0 moves to 34', r.machines == {'ma': [34, 48], 'mb': [35]},
              r.machines)

        # a build without drive_machines: no F_MACHINES; a mod's __machines is an import nothing gives
        N = Built(B, machines=False)
        check('without drive_machines: no F_MACHINES, no slot claims', not N.build.d['flags'] & desc.F_MACHINES
              and not N.build.machines and not any(k == desc.CLAIM_MACHINE for k, _m, _n in N.build.d['claims']))
        sm, ram, st, r = alike('without drive_machines', [mm(B, 'ma', [1])], build=N)
        check('without drive_machines: refused as an import', why(r)['ma'] == ('import', '__machines'), why(r))


def flash_side(check):
    """The flash linker with the unit's +Drive slots (--drive-store): new slots skip them until none else is left."""
    slots = {34: 3, 35: 8, 36: 8}
    got, notes = store.machines({}, {'a': [3, 3]}, slots, avoid=[34])
    check('flash: new slots skip the +Drive\'s', got == {'a': [35, 36]}, (got, notes))
    got, notes = store.machines({}, {'a': [3, 3, 3]}, slots, avoid=[34])
    check('flash: the +Drive\'s last, with a note', got == {'a': [35, 36, 34]}
          and any('the +Drive holds' in n for n in notes), (got, notes))
    try:
        store.machines({}, {'a': [3] * 4}, slots)
        check('no slot raises with the mod', False)
    except ModError as e:
        check('no slot raises with the mod and its knobs', (e.mod, e.knobs) == ('a', 3))
    drv = {'id': '0x00000001', 'low': {s: 0 for s in store.SCOPES}, 'codes': [], 'ccs': [], 'machines': [34, 45]}
    store.check_drive(drv, 'analog-rytm-mk2')
    try:
        store.check_drive(dict(drv, machines=[45, 34]), 'analog-rytm-mk2')
        check('the lockfile\'s "drive" "machines" is checked', False)
    except ModError:
        check('the lockfile\'s "drive" "machines" is checked', True)
    with Bench('analog-rytm-mk2') as B:
        out = link.link([link.Mod2(d, d['id']) for d in flashed(B)], B.img, drive=drv)
        check('flash: a build with the .store\'s slots keeps them free', out.machines['flash-mach'] == [48]
              and out.store['drive']['machines'] == [34, 45], (out.machines, (out.store or {}).get('drive')))
        b = drive.load_build(out.image)
        check('flash: ... and leaves them to the +Drive', 34 in b.machine_slots and 48 not in b.machine_slots,
              sorted(b.machine_slots))


def main():
    work = tempfile.mkdtemp()
    fails = []

    def check(name, cond, info=''):
        print('%s %s %s' % ('ok  ' if cond else 'FAIL', name, info if not cond else ''))
        if not cond:
            fails.append(name)

    flash_side(check)
    device(work, check)
    print('all passed' if not fails else '%d failed' % len(fails))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
