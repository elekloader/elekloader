# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes js/test/store-vectors.json: what elekloader's store.py (mod storage: the lockfile and the
allocator) gives for a run of builds, so test/store.test.ts can check store.ts says the same. Run from
the repository root:

    python js/tools/store_vectors.py
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT)

from elekloader import store                                   # noqa: E402
from elekloader.elemod import ModError                         # noqa: E402

DEV = 'analog-rytm-mk2'


def F(mod, sym, scope, bits):
    return [mod, sym, scope, bits]


EVERY = [F('a', 'a_snd', 'sound', 8), F('a', 'a_kit', 'kit', 12), F('a', 'a_glo', 'global', 5),
         F('a', 'a_trk', 'track', 3), F('a', 'a_pat', 'pattern', 9), F('a', 'a_prj', 'project', 32),
         F('b', 'b_trk', 'track', 4), F('b', 'b_snd', 'sound', 16)]
RUNS = {
    'grow, drop, resize, keep': [EVERY, EVERY + [F('c', 'c_kit', 'kit', 32)],
                                 [d for d in EVERY if d[0] != 'b'] + [F('c', 'c_kit', 'kit', 32)],
                                 [d for d in EVERY if d[0] != 'b'] + [F('c', 'c_kit', 'kit', 30)],
                                 [d for d in EVERY if d[0] != 'b'] + [F('c', 'c_kit', 'kit', 30)]],
    'a scope runs out': [[F('a', 'k1', 'kit', 32), F('a', 'k2', 'kit', 30)], [F('a', 'k1', 'kit', 32), F('b', 'k3', 'kit', 32)]],
    'the split grows': [[F('a', 't1', 'track', 16), F('a', 'p1', 'pattern', 8), F('a', 'j1', 'project', 8)],
                        [F('a', 't1', 'track', 16), F('a', 't2', 'track', 9), F('a', 'p1', 'pattern', 8),
                         F('a', 'j1', 'project', 8)],
                        [F('a', 't1', 'track', 16), F('a', 't2', 'track', 9), F('a', 'p1', 'pattern', 8),
                         F('a', 'p2', 'pattern', 32), F('a', 'p3', 'pattern', 32), F('a', 'j1', 'project', 8)]],
    'too big': [[F('a', 't%d' % i, 'track', 32) for i in range(8)]],
    'tracks need too much': [[F('a', 't%d' % i, 'track', 32) for i in range(17)]],
    'one field, two mods': [[F('a', 'x', 'kit', 1), F('b', 'x', 'kit', 1)]],
    'sound full': [[F('a', 's', 'sound', 48), F('b', 's2', 'sound', 9)]],
    'sound past 24 bits': [[F('a', 's', 'sound', 24)], [F('a', 's', 'sound', 24), F('b', 's2', 'sound', 32)]],
    'ancestors': [[F('a', 'f%d' % j, 'global', 1) for j in range(i + 1)] for i in range(18)],
    'nothing': [[], []],
    'off and on': [[F('a', 'x', 'track', 4), F('b', 'y', 'track', 4)], [F('b', 'y', 'track', 4)],
                   [F('a', 'x', 'track', 4), F('b', 'y', 'track', 4)], [F('b', 'y', 'track', 4)],
                   [F('a', 'x', 'track', 4), F('b', 'y', 'track', 4)]],
    'resized and back': [[F('a', 'x', 'kit', 8)], [F('a', 'x', 'kit', 9)], [F('a', 'x', 'kit', 8)]],
    'off while its scope repacks': [[F('a', 'x', 'kit', 32), F('b', 'y', 'kit', 30)],
                                    [F('b', 'y', 'kit', 30), F('c', 'z', 'kit', 4)]],
    'patterns grow, tracks stay': [[F('a', 't', 'track', 4), F('a', 'p', 'pattern', 32)],
                                   [F('a', 't', 'track', 4), F('a', 'p', 'pattern', 32),
                                    F('a', 'q', 'pattern', 8)]],
}
# runs with the build's core's version given (store.allocate's core): each scope's room is that core's
CORE_RUNS = {
    'core 0.2: sound full': ('0.2', [[F('a', 's', 'sound', 24), F('b', 's2', 'sound', 1)]]),
    'core 0.3: sound past 24 bits': ('0.3', [[F('a', 's', 'sound', 24)],
                                             [F('a', 's', 'sound', 24), F('b', 's2', 'sound', 32)]]),
    # core-ar2 0.28: extension fields (the linker gives a field its scope's extension unless it is inline), the core's
    # handles and stamp inline, then a pattern's and a track's, then one dropped
    'core 0.28: extension fields': ('0.28', [
        [F('a', 's', 'xsound', 32), F('a', 'k', 'kit', 4), F('core', 'core_xh_sound', 'sound', 12),
         F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
        [F('a', 's', 'xsound', 32), F('a', 'k', 'kit', 4), F('b', 't', 'xtrack', 20), F('b', 'p', 'xpattern', 9),
         F('b', 'j', 'xproject', 32), F('core', 'core_xh_pattern', 'pattern', 8), F('core', 'core_xh_sound', 'sound', 12),
         F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
        [F('b', 't', 'xtrack', 20), F('b', 'p', 'xpattern', 9), F('core', 'core_xh_pattern', 'pattern', 8),
         F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)]]),
    # a record past a descriptor's 16-bit offset: the fields from bit 65536 are wide (core_ext_fields)
    'core 0.28: wide fields': ('0.28', [[F('a', 'w%04d' % i, 'xproject', 32) for i in range(2050)]
                                        + [F('a', 'g', 'xglobal', 9)]]),
    # the scopes share the 2 MiB: 128 bytes a sound (past a quarter sector) fits, 256 bytes a sound (a sector each)
    # with a project field passes it
    'core 0.28: the scopes share the extension': ('0.28', [
        [F('a', 's%02d' % i, 'xsound', 32) for i in range(32)],
        [F('a', 's%02d' % i, 'xsound', 32) for i in range(64)] + [F('a', 'j', 'xproject', 32)]]),
}
# runs on another device (each scope's room is that device's): the Analog Four MKII (core-a4mk2)
DEV_RUNS = {
    'a4: every scope': ('analog-four-mk2', [EVERY + [F('c', 'c_kit', 'kit', 32), F('c', 'c_glo', 'global', 32)]]),
    'a4: room': ('analog-four-mk2', [[F('a', 's', 'sound', 32), F('a', 'k%d' % i, 'kit', 32)] for i in range(1)]
                 + [[F('a', 's', 'sound', 32)] + [F('a', 'k%d' % i, 'kit', 32) for i in range(4)]]
                 + [[F('a', 's', 'sound', 32)] + [F('a', 'k%d' % i, 'kit', 32) for i in range(5)]]),
    # core-a4mk2 0.14: the A4's extension (6 tracks a pattern, an 11-bit sound handle)
    'a4: extension fields': ('analog-four-mk2', [
        [F('a', 's', 'xsound', 8), F('core', 'core_xh_sound', 'sound', 11),
         F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
        [F('a', 's', 'xsound', 8), F('b', 't', 'xtrack', 20), F('core', 'core_xh_sound', 'sound', 11),
         F('core', 'core_xh_pattern', 'pattern', 8), F('core', 'core_x_id', 'project', 32),
         F('core', 'core_x_count', 'project', 32)]]),
    'a4: the split grows': ('analog-four-mk2', [[F('a', 't1', 'track', 16)],
                                                [F('a', 't1', 'track', 16), F('a', 't2', 'track', 9)],
                                                [F('a', 't1', 'track', 16), F('a', 't2', 'track', 9),
                                                 F('a', 't3', 'track', 32), F('a', 't4', 'track', 32)]]),
}
# a lockfile a core 0.3 build made, with a sound field past bit 24, then built with core 0.2
LATE = {'core 0.3 then 0.2': ([F('a', 's', 'sound', 24), F('b', 's2', 'sound', 8)],
                              '0.2', [F('b', 's2', 'sound', 8)]),
        'core 0.3 then 0.2, too big': ([F('a', 's', 'sound', 24), F('b', 's2', 'sound', 8)],
                                       '0.2', [F('a', 's', 'sound', 24), F('b', 's2', 'sound', 8)]),
        'core 0.3 then 0.2, fits': ([F('a', 's', 'sound', 8), F('b', 's2', 'sound', 8)],
                                    '0.2', [F('a', 's', 'sound', 8), F('b', 's2', 'sound', 8)])}
# the same, from a lockfile several core 0.3 builds made: a field freed, and a new one past bit 24, then the
# same mods built with core 0.2, so the repack alone changes the layout (and its ID)
LATE_STEPS = {'core 0.3 then 0.2, a repack alone': ([[F('a', 's', 'sound', 24)], [F('b', 's2', 'sound', 8)]],
                                                    '0.2', [F('b', 's2', 'sound', 8)])}
# runs with lockable fields (core-ar2 0.8): each step is (decls, [[mod, sym], ...] lockable)
SL = [F('a', 'x', 'sound', 7), F('a', 'y', 'sound', 8), F('b', 'z', 'sound', 3)]
LOCK_RUNS = {
    'codes: give, keep, free, back': [(SL, [['a', 'x'], ['b', 'z']]), (SL, [['a', 'x'], ['b', 'z']]),
                                      (SL[:1], [['a', 'x']]), (SL, [['a', 'x'], ['b', 'z']]),
                                      (SL, [['a', 'x'], ['a', 'y'], ['b', 'z']]), (SL, [['b', 'z']])],
    'codes: none keeps the ID': [([F('a', 'x', 'kit', 4)], []), ([F('a', 'x', 'kit', 4)], [])],
    'codes: resized': [(SL, [['a', 'x']]), ([F('a', 'x', 'sound', 9)], [['a', 'x']])],
    'codes: run out': [([F('m', 'f%02d' % i, 'sound', 1) for i in range(50)],
                        [['m', 'f%02d' % i] for i in range(50)])],
}
# runs with CCs (core-ar2 0.8): each step is (decls, lockable, [[mod, sym], ...] with a CC)
SC = [F('a', 'x', 'sound', 7), F('b', 'z', 'sound', 3)]
XZ = [['a', 'x'], ['b', 'z']]
MANY = [F('m', 'f%02d' % i, 'sound', 1) for i in range(35)]
CC_RUNS = {
    'ccs: give, keep, free, back': [(SC, XZ, XZ), (SC, XZ, XZ), (SC[:1], XZ[:1], XZ[:1]), (SC, XZ, XZ),
                                    (SC, XZ, [['b', 'z']])],
    'ccs: a resized field keeps its CC': [(SC, XZ, XZ), ([F('a', 'x', 'sound', 9), SC[1]], XZ, XZ)],
    'ccs: run out, then reuse a freed one': [(MANY[:34], [[f[0], f[1]] for f in MANY[:34]],
                                              [[f[0], f[1]] for f in MANY[:34]]),
                                             (MANY[1:35], [[f[0], f[1]] for f in MANY[1:35]],
                                              [[f[0], f[1]] for f in MANY[1:35]])],
}
# runs with inits (core-ar2 0.10): each step is (decls, lockable, [[mod, sym, init], ...])
SI = [F('a', 'frq', 'sound', 7), F('a', 'dep', 'sound', 7), F('a', 'p', 'sound', 3), F('b', 'k', 'kit', 7)]
FD = [['a', 'frq'], ['a', 'dep']]
INIT_RUNS = {
    'inits: give, keep, change, drop, back': [
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 127], ['b', 'k', 100]]),
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 127], ['b', 'k', 100]]),
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 64], ['b', 'k', 100]]),
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 64]]),
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 64], ['b', 'k', 100]]),
        (SI[:2], FD, [['a', 'frq', 127], ['a', 'dep', 64]]),
        (SI, FD, [['a', 'frq', 127], ['a', 'dep', 0], ['b', 'k', 100]])],
    'inits: none keeps format 1': [(SI, FD, []), (SI, FD, [['a', 'p', 0]])],
    'inits: too many': [([F('m', 'g%02d' % i, 'project', 1) for i in range(64)], [],
                         [['m', 'g%02d' % i, 1] for i in range(64)])],
}
LOCKS = {
    'not a dict': [1], 'not ours': {'x': 1}, 'newer': {'elekloader_store': 3},
    'init in format 1': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0,
                                                        'bits': 4, 'init': 3}], next=dict(store.fresh(DEV)['next'], kit=4)),
    'init past its bits': dict(store.fresh(DEV), elekloader_store=2,
                               fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4, 'init': 16}],
                               next=dict(store.fresh(DEV)['next'], kit=4)),
    'init 0 written': dict(store.fresh(DEV), elekloader_store=2,
                           fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4, 'init': 0}],
                           next=dict(store.fresh(DEV)['next'], kit=4)),
    'format 2 with an init': dict(store.fresh(DEV), elekloader_store=2,
                                  fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4, 'init': 15}],
                                  next=dict(store.fresh(DEV)['next'], kit=4)),
    'device': dict(store.fresh(DEV), device='digitakt-mk1'),
    'id 0': dict(store.fresh(DEV), id='0x0'), 'id text': dict(store.fresh(DEV), id='abc'),
    'moves in format 1': dict(store.fresh(DEV), moves=[{'mod': 'a', 'sym': 'x', 'scope': 'sound', 'offset': 0, 'bits': 4, 'generation': 1, 'split': {'track': 2, 'pattern': 4}}]),
    'moves: generation 0': dict(store.fresh(DEV), elekloader_store=3, moves=[dict({'mod': 'a', 'sym': 'x', 'scope': 'sound', 'offset': 0, 'bits': 4, 'generation': 1, 'split': {'track': 2, 'pattern': 4}}, generation=0)]),
    'moves: an extension scope': dict(store.fresh(DEV), elekloader_store=3, moves=[dict({'mod': 'a', 'sym': 'x', 'scope': 'sound', 'offset': 0, 'bits': 4, 'generation': 1, 'split': {'track': 2, 'pattern': 4}}, scope='xsound')]),
    'split': dict(store.fresh(DEV), split={'track': 2}),
    'split too big': dict(store.fresh(DEV), split={'track': 3, 'pattern': 4}),
    'generation 0': dict(store.fresh(DEV), generation=dict(store.fresh(DEV)['generation'], kit=0)),
    'next past': dict(store.fresh(DEV), next=dict(store.fresh(DEV)['next'], sound=57)),
    'bad field': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0}]),
    'field past': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0,
                                                  'bits': 4}]),
    'next_code': dict(store.fresh(DEV), codes=[], freed_codes=[], next_code=41),
    'code past next': dict(store.fresh(DEV), codes=[], freed_codes=[{'mod': 'a', 'sym': 'x', 'code': 50}],
                           next_code=43),
    'code for no field': dict(store.fresh(DEV), codes=[{'mod': 'a', 'sym': 'x', 'code': 42}], freed_codes=[],
                              next_code=43),
    'cc not in the pool': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 64}]),
    'cc twice': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 8},
                                                           {'mod': 'a', 'sym': 'y', 'cc': 8}]),
    'cc for no code': dict(store.fresh(DEV), ccs=[{'mod': 'a', 'sym': 'x', 'cc': 8}], freed_ccs=[]),
    'freed cc kept': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 9}]),
    # a kit field (the FX track's) with a CC stock uses on the FX channel
    'kit cc taken': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4}],
                         codes=[{'mod': 'a', 'sym': 'x', 'code': 42}], freed_codes=[], next_code=43,
                         ccs=[{'mod': 'a', 'sym': 'x', 'cc': 84}], freed_ccs=[],
                         next=dict(store.fresh(DEV)['next'], kit=4)),
    # an older lockfile, with an ID not from a hash: kept while nothing changes
    'random id': dict(store.fresh(DEV), id='0x5a17c0de', ancestors=['0x00000007']),
}
DECLS = {
    'ok': {'storage': [{'sym': 'a_b1', 'scope': 'kit', 'bits': 3}]},
    'not a list': {'storage': {}}, 'not a field': {'storage': [1]},
    'extra key': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 1, 'x': 2}]},
    'sym': {'storage': [{'sym': '1a', 'scope': 'kit', 'bits': 1}]},
    'sym type': {'storage': [{'sym': 5, 'scope': 'kit', 'bits': 1}]},
    'scope': {'storage': [{'sym': 'a', 'scope': 'song', 'bits': 1}]},
    'bits': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 33}]},
    'bits bool': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': True}]},
    'lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True}]},
    'lock kit': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'cc': True, 'lfo': True}]},
    'lock global': {'storage': [{'sym': 'a', 'scope': 'global', 'bits': 3, 'lock': True}]},
    'mod kit': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'mod': True}]},
    'lock type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': 1}]},
    'cc': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': True},
                       {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': False}]},
    'cc without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'cc': True}]},
    'cc type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': 'yes'}]},
    'lfo': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': True},
                        {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': False}]},
    'lfo without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lfo': True}]},
    'lfo type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': 1}]},
    'smooth': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': False},
                           {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': True},
                           {'sym': 'c', 'scope': 'sound', 'bits': 3, 'lock': True}]},
    'mod': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': True},
                        {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': False},
                        {'sym': 'c', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': True, 'mod': True}]},
    'mod without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'mod': True}]},
    'mod type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': 1}]},
    'smooth without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'smooth': False}]},
    'smooth type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': 0}]},
    'init': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 7, 'lock': True, 'init': 127},
                         {'sym': 'b', 'scope': 'kit', 'bits': 3, 'init': 0}, {'sym': 'c', 'scope': 'kit', 'bits': 3}]},
    'init past its bits': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'init': 8}]},
    'init negative': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'init': -1}]},
    'init type': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'init': True}]},
    'init text': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'init': '1'}]},
    'twice': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 1}, {'sym': 'a', 'scope': 'kit', 'bits': 2}]},
    'handle': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 16, 'handle': True},
                           {'sym': 'b', 'scope': 'project', 'bits': 32, 'handle': False},
                           {'sym': 'c', 'scope': 'track', 'bits': 12, 'handle': True, 'init': 0}]},
    'handle type': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 16, 'handle': 1}]},
    'handle lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 16, 'lock': True, 'handle': True}]},
    'handle init': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 16, 'handle': True, 'init': 3}]},
}
# core-ar2 0.11: the same declarations with and without handles, and which fields core_handles lists
HANDLE_RUNS = {
    'handles': [[['a', 'a_k', 'kit', 16], ['a', 'a_p', 'project', 32], ['b', 'b_t', 'track', 12]],
                [['a', 'a_p'], ['b', 'b_t']]],
    'none': [[['a', 'a_k', 'kit', 16]], []],
}
# runs with codes per track kind (core-a4mk2 0.5, the Analog Four MKII): each step is (decls, lockable, CV fields)
A4 = 'analog-four-mk2'
AK = [F('a', 's1', 'sound', 7), F('a', 's2', 'sound', 8), F('a', 'k1', 'kit', 7), F('b', 'k2', 'kit', 4),
      F('b', 'c1', 'kit', 6)]
AL = [['a', 's1'], ['a', 's2'], ['a', 'k1'], ['b', 'k2'], ['b', 'c1']]
KIND_RUNS = {
    'kinds: each from 0x70, keep, free, back': [(AK, AL, [['b', 'c1']]), (AK, AL, [['b', 'c1']]),
                                                (AK[:3] + AK[4:], AL[:3] + AL[4:], [['b', 'c1']]),
                                                (AK, AL, [['b', 'c1']])],
    'kinds: FX to CV is a new code': [(AK, AL, []), (AK, AL, [['b', 'k2'], ['b', 'c1']])],
    'kinds: 16 a kind, then a freed one, then refused': [
        ([F('m', 'f%02d' % i, 'kit', 1) for i in range(17)], [['m', 'f%02d' % i] for i in range(16)], []),
        ([F('m', 'f%02d' % i, 'kit', 1) for i in range(17)], [['m', 'f%02d' % i] for i in range(1, 17)], []),
        ([F('m', 'f%02d' % i, 'kit', 1) for i in range(17)], [['m', 'f%02d' % i] for i in range(17)], []),
        ([F('m', 'f%02d' % i, 'kit', 1) for i in range(17)] + [F('m', 's', 'sound', 1)],
         [['m', 'f%02d' % i] for i in range(1, 17)] + [['m', 's']], [['m', 'f16']])],
    # core-a4mk2 0.5: a fourth list, the fields with a CC: the synth fields take the CCs the FX and CV tables map, a kit
    # field (FX or CV) only those every kind leaves free
    'kinds: CCs, synth first, kits past the FX and CV tables': [
        (AK, AL, [['b', 'c1']], [['a', 's1'], ['a', 'k1'], ['b', 'c1']]),
        (AK, AL, [['b', 'c1']], [['a', 's1'], ['a', 's2'], ['a', 'k1'], ['b', 'c1']]),
        (AK[1:], AL[1:], [['b', 'c1']], [['a', 's2'], ['a', 'k1'], ['b', 'c1']])],
}
KL = dict(store.fresh(A4), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4}],
          next=dict(store.fresh(A4)['next'], kit=4))
KIND_LOCKS = {
    'a4 next_code a number': dict(KL, codes=[], freed_codes=[], next_code=112),
    'a4 next_code a kind short': dict(KL, codes=[], freed_codes=[], next_code={'synth': 112, 'fx': 112}),
    'a4 next_code below': dict(KL, codes=[], freed_codes=[], next_code={'synth': 111, 'fx': 112, 'cv': 112}),
    'a4 code without kind': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 112}], freed_codes=[],
                                 next_code={'synth': 112, 'fx': 113, 'cv': 112}),
    'a4 code past its kind': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 112, 'kind': 'cv'}], freed_codes=[],
                                  next_code={'synth': 112, 'fx': 113, 'cv': 112}),
    'a4 kit field synth': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 112, 'kind': 'synth'}], freed_codes=[],
                               next_code={'synth': 113, 'fx': 112, 'cv': 112}),
    'a4 same code two kinds': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 112, 'kind': 'fx'}],
                                   freed_codes=[{'mod': 'a', 'sym': 'y', 'code': 112, 'kind': 'cv'}],
                                   next_code={'synth': 112, 'fx': 113, 'cv': 113}),
    'a4 same code one kind': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 112, 'kind': 'fx'}],
                                  freed_codes=[{'mod': 'a', 'sym': 'y', 'code': 112, 'kind': 'fx'}],
                                  next_code={'synth': 112, 'fx': 113, 'cv': 112}),
    'a4 rytm code': dict(KL, codes=[{'mod': 'a', 'sym': 'x', 'code': 42, 'kind': 'fx'}], freed_codes=[],
                         next_code={'synth': 112, 'fx': 113, 'cv': 112}),
}
# the device checks of a build's lockable fields' flags: (device, {mod\0sym: scope}, lfos, routes, cvs, ccs)
FLAGS = {
    'rytm: ok': ('analog-rytm-mk2', {'m\0a': 'sound', 'm\0k': 'kit'}, [['m', 'a'], ['m', 'k']], [['m', 'a']], [],
                 [['m', 'a']]),
    'rytm: mod on a kit field': ('analog-rytm-mk2', {'m\0k': 'kit'}, [], [['m', 'k']], [], []),
    'rytm: a CV field': ('analog-rytm-mk2', {'m\0k': 'kit'}, [], [], [['m', 'k']], []),
    'a4: ok': (A4, {'m\0a': 'sound', 'm\0k': 'kit'}, [], [['m', 'a'], ['m', 'k']], [['m', 'k']], []),
    'a4: lfo': (A4, {'m\0a': 'sound'}, [['m', 'a']], [], [], []),
    'a4: cc': (A4, {'m\0a': 'sound'}, [], [], [], [['m', 'a']]),
}
LOCKS = {
    'not a dict': [1], 'not ours': {'x': 1}, 'newer': {'elekloader_store': 2},
    'device': dict(store.fresh(DEV), device='digitakt-mk1'),
    'id 0': dict(store.fresh(DEV), id='0x0'), 'id text': dict(store.fresh(DEV), id='abc'),
    'split': dict(store.fresh(DEV), split={'track': 2}),
    'split too big': dict(store.fresh(DEV), split={'track': 3, 'pattern': 4}),
    'generation 0': dict(store.fresh(DEV), generation=dict(store.fresh(DEV)['generation'], kit=0)),
    'next past': dict(store.fresh(DEV), next=dict(store.fresh(DEV)['next'], sound=57)),
    'bad field': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0}]),
    'field past': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0,
                                                  'bits': 4}]),
    'next_code': dict(store.fresh(DEV), codes=[], freed_codes=[], next_code=41),
    'code past next': dict(store.fresh(DEV), codes=[], freed_codes=[{'mod': 'a', 'sym': 'x', 'code': 50}],
                           next_code=43),
    'code for no field': dict(store.fresh(DEV), codes=[{'mod': 'a', 'sym': 'x', 'code': 42}], freed_codes=[],
                              next_code=43),
    'cc not in the pool': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 64}]),
    'cc twice': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 8},
                                                           {'mod': 'a', 'sym': 'y', 'cc': 8}]),
    'cc for no code': dict(store.fresh(DEV), ccs=[{'mod': 'a', 'sym': 'x', 'cc': 8}], freed_ccs=[]),
    'freed cc kept': dict(store.fresh(DEV), ccs=[], freed_ccs=[{'mod': 'a', 'sym': 'x', 'cc': 9}]),
    # a kit field (the FX track's) with a CC stock uses on the FX channel
    'kit cc taken': dict(store.fresh(DEV), fields=[{'mod': 'a', 'sym': 'x', 'scope': 'kit', 'offset': 0, 'bits': 4}],
                         codes=[{'mod': 'a', 'sym': 'x', 'code': 42}], freed_codes=[], next_code=43,
                         ccs=[{'mod': 'a', 'sym': 'x', 'cc': 84}], freed_ccs=[],
                         next=dict(store.fresh(DEV)['next'], kit=4)),
    # an older lockfile, with an ID not from a hash: kept while nothing changes
    'random id': dict(store.fresh(DEV), id='0x5a17c0de', ancestors=['0x00000007']),
    # core-ar2 0.28: extension scopes need format 3
    'extension in format 2': dict(store.fresh(DEV), elekloader_store=2,
                                  generation=dict(store.fresh(DEV)['generation'], **{x: 1 for x in store.XSCOPES}),
                                  next=dict(store.fresh(DEV)['next'], **{x: 0 for x in store.XSCOPES})),
    'extension in format 3': dict(store.fresh(DEV), elekloader_store=3,
                                  generation=dict(store.fresh(DEV)['generation'], **{x: 1 for x in store.XSCOPES}),
                                  next=dict(store.fresh(DEV)['next'], **{x: 0 for x in store.XSCOPES})),
    'extension scope without its keys': dict(store.fresh(DEV), elekloader_store=3,
                                             fields=[{'mod': 'a', 'sym': 'x', 'scope': 'xkit', 'offset': 0, 'bits': 4}]),
    # core-ar2 0.29: cold scopes need format 4, and a cold field is a byte blob
    'cold scopes in format 3': dict(store.fresh(DEV), elekloader_store=3,
                                    generation=dict(store.fresh(DEV)['generation'], cproject=1, cglobal=1),
                                    next=dict(store.fresh(DEV)['next'], cproject=0, cglobal=0)),
    'cold scopes': dict(store.fresh(DEV), elekloader_store=4,
                        generation=dict(store.fresh(DEV)['generation'], cproject=1, cglobal=1),
                        next=dict(store.fresh(DEV)['next'], cproject=64, cglobal=0),
                        fields=[{'mod': 'a', 'sym': 'b', 'scope': 'cproject', 'offset': 0, 'bits': 8, 'bytes': 8}]),
    'cold field not a blob': dict(store.fresh(DEV), elekloader_store=4,
                                  generation=dict(store.fresh(DEV)['generation'], cproject=1, cglobal=1),
                                  next=dict(store.fresh(DEV)['next'], cproject=8, cglobal=0),
                                  fields=[{'mod': 'a', 'sym': 'b', 'scope': 'cproject', 'offset': 0, 'bits': 8}]),
}
DECLS = {
    'ok': {'storage': [{'sym': 'a_b1', 'scope': 'kit', 'bits': 3}]},
    'not a list': {'storage': {}}, 'not a field': {'storage': [1]},
    'extra key': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 1, 'x': 2}]},
    'sym': {'storage': [{'sym': '1a', 'scope': 'kit', 'bits': 1}]},
    'sym type': {'storage': [{'sym': 5, 'scope': 'kit', 'bits': 1}]},
    'scope': {'storage': [{'sym': 'a', 'scope': 'song', 'bits': 1}]},
    'bits': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 33}]},
    'bits bool': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': True}]},
    'lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True}]},
    'lock kit': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'cc': True, 'lfo': True}]},
    'lock global': {'storage': [{'sym': 'a', 'scope': 'global', 'bits': 3, 'lock': True}]},
    'mod kit': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'mod': True}]},
    'track cv': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'mod': True, 'track': 'cv'},
                             {'sym': 'b', 'scope': 'kit', 'bits': 3, 'lock': True}]},
    'track fx': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'lock': True, 'track': 'fx'}]},
    'track sound': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'track': 'cv'}]},
    'track unlocked': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 3, 'track': 'cv'}]},
    'lock type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': 1}]},
    'cc': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': True},
                       {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': False}]},
    'cc without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'cc': True}]},
    'cc type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'cc': 'yes'}]},
    'lfo': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': True},
                        {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': False}]},
    'lfo without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lfo': True}]},
    'lfo type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': 1}]},
    'smooth': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': False},
                           {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': True},
                           {'sym': 'c', 'scope': 'sound', 'bits': 3, 'lock': True}]},
    'mod': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': True},
                        {'sym': 'b', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': False},
                        {'sym': 'c', 'scope': 'sound', 'bits': 3, 'lock': True, 'lfo': True, 'mod': True}]},
    'mod without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'mod': True}]},
    'mod type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'mod': 1}]},
    'smooth without lock': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'smooth': False}]},
    'smooth type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'lock': True, 'smooth': 0}]},
    'twice': {'storage': [{'sym': 'a', 'scope': 'kit', 'bits': 1}, {'sym': 'a', 'scope': 'kit', 'bits': 2}]},
    'offset': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 10, 'offset': 30},
                           {'sym': 'b', 'scope': 'sound', 'bits': 14, 'offset': 0}, {'sym': 'c', 'scope': 'kit', 'bits': 3}]},
    'offset negative': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'offset': -1}]},
    'offset type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'offset': '30'}]},
    'offset bool': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'offset': True}]},
    'inline': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'inline': True},
                           {'sym': 'b', 'scope': 'kit', 'bits': 3, 'inline': False}, {'sym': 'c', 'scope': 'kit', 'bits': 3}]},
    'inline type': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 3, 'inline': 1}]},
    'count': {'storage': [{'sym': 'a', 'scope': 'track', 'bits': 7, 'count': 64}, {'sym': 'b', 'scope': 'sound', 'bits': 3}]},
    'count range': {'storage': [{'sym': 'a', 'scope': 'track', 'bits': 7, 'count': 0}]},
    'count lockable': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 7, 'count': 4, 'lock': True}]},
    'count inline': {'storage': [{'sym': 'a', 'scope': 'sound', 'bits': 7, 'count': 4, 'inline': True}]},
    'bytes': {'storage': [{'sym': 'a', 'scope': 'project', 'bytes': 300}, {'sym': 'b', 'scope': 'sound', 'bits': 3}]},
    'bytes and bits': {'storage': [{'sym': 'a', 'scope': 'project', 'bytes': 30, 'bits': 8}]},
    'bytes lockable': {'storage': [{'sym': 'a', 'scope': 'sound', 'bytes': 30, 'lock': True}]},
    'bytes offset': {'storage': [{'sym': 'a', 'scope': 'project', 'bytes': 30, 'offset': 12}]},
    'cold': {'storage': [{'sym': 'a', 'scope': 'project', 'bytes': 3000, 'cold': True},
                         {'sym': 'g', 'scope': 'global', 'bytes': 40, 'cold': True},
                         {'sym': 'h', 'scope': 'project', 'bytes': 40, 'cold': False}]},
    'cold without bytes': {'storage': [{'sym': 'a', 'scope': 'project', 'bits': 8, 'cold': True}]},
    'cold in a sound': {'storage': [{'sym': 'a', 'scope': 'sound', 'bytes': 8, 'cold': True}]},
    'cold type': {'storage': [{'sym': 'a', 'scope': 'project', 'bytes': 8, 'cold': 1}]},
    # core-ar2 0.30: a sample-scope field is the project array or blob of 127 it lays out as
    'sample scope': {'storage': [{'sym': 'a', 'scope': 'sample', 'bits': 15},
                                 {'sym': 'b', 'scope': 'sample', 'bytes': 600, 'cold': True},
                                 {'sym': 'c', 'scope': 'project', 'bits': 4}]},
    'sample with a count': {'storage': [{'sym': 'a', 'scope': 'sample', 'bits': 4, 'count': 2}]},
    'sample lockable': {'storage': [{'sym': 'a', 'scope': 'sample', 'bits': 4, 'lock': True}]},
    'sample blob too big': {'storage': [{'sym': 'a', 'scope': 'sample', 'bytes': 16514}]},
}

# pinned fields ("offset"): each run is steps of [decls, pins ([mod, sym, offset]), core]
PS = [F('sc', 'arp', 'sound', 10), F('sc', 'tag', 'sound', 14)]
PP = [['sc', 'arp', 30], ['sc', 'tag', 42]]
# core-ar2 0.28 with core_ext_moves: fields moved into the extension, or off the handle's pinned bits, keep
# where they were ("moves"); [decls, pins, core] a step, allocate's moves on
XP = [['core', 'core_xh_sound', 0], ['core', 'core_xh_kit', 0]]
# core-ar2 0.28 "inline": each step [decls with their own scopes, [[mod, sym, true|false|"prefer"]]]: store.place,
# then allocate with its decls and the core's pins, moves on
# core-ar2 0.28 arrays: each step [decls, [[mod, sym, elements]]], allocate with counts
ARRAY_RUNS = {
    'arrays: one a payload, one past it from a payload start, a field after': [
        [[F('a', 'arr', 'xtrack', 20), F('a', 'x', 'xtrack', 8), F('a', 'big', 'xproject', 31),
          F('a', 'j', 'xproject', 5)], [['a', 'arr', 64], ['a', 'big', 300]]],
        [[F('a', 'arr', 'xtrack', 20), F('a', 'x', 'xtrack', 8), F('a', 'big', 'xproject', 31),
          F('a', 'j', 'xproject', 5)], [['a', 'arr', 65], ['a', 'big', 300]]]],
    'an array only in an extension scope': [[[F('a', 'arr', 'sound', 4)], [['a', 'arr', 3]]]],
    # byte blobs: [decls, counts, blobs]
    'a byte blob across sectors, fields after it on a byte or not': [
        [[F('a', 'x', 'xproject', 3), F('a', 'blob', 'xproject', 8), F('a', 'y', 'xproject', 7)], [],
         [['a', 'blob', 1000]]],
        [[F('a', 'x', 'xproject', 3), F('a', 'blob', 'xproject', 8), F('a', 'y', 'xproject', 7),
          F('a', 'b2', 'xkit', 8)], [], [['a', 'blob', 1000], ['a', 'b2', 7]]]],
    'a byte blob only in an extension scope': [[[F('a', 'b', 'kit', 8)], [], [['a', 'b', 3]]]],
    # core-ar2 0.29: cold blobs, beside an extension field, then a global one; then one no longer cold
    'cold blobs: the project part, then a global slot': [
        [[F('a', 'x', 'xproject', 3), F('a', 'big', 'cproject', 8)], [], [['a', 'big', 3000]]],
        [[F('a', 'x', 'xproject', 3), F('a', 'big', 'cproject', 8), F('a', 'g', 'cglobal', 8)], [],
         [['a', 'big', 3000], ['a', 'g', 1200]]],
        [[F('a', 'big', 'cproject', 8), F('a', 'g', 'cglobal', 8)], [], [['a', 'big', 3000], ['a', 'g', 1200]]]],
    'a cold field is a byte blob': [[[F('a', 'b', 'cproject', 8)], [], []]],
    'a cold blob past its room': [[[F('a', 'b', 'cglobal', 8)], [], [['a', 'b', 32001]]]],
}
PLACE_RUNS = {
    # core-ar2 0.29: a cold field goes to its cold scope whatever "inline" says (allocate, given no bytes, says so)
    'a cold field takes its cold scope': [
        [[F('a', 's1', 'sound', 20), F('a', 'big', 'project', 8), F('a', 'g', 'global', 8)], [['a', 'big', False]],
         [['a', 'big'], ['a', 'g']]]],
    'prefer fills the spare bits, then the extension; true evicts a prefer field': [
        [[F('a', 's1', 'sound', 20), F('a', 's2', 'sound', 20), F('a', 's3', 'sound', 20), F('a', 'k', 'kit', 8),
          F('a', 'x', 'kit', 4)], [['a', 'x', False]]],
        [[F('a', 's2', 'sound', 20), F('a', 's3', 'sound', 20), F('a', 'k', 'kit', 8), F('a', 'x', 'kit', 4)],
         [['a', 'x', False]]],
        [[F('a', 's1', 'sound', 20), F('a', 's2', 'sound', 20), F('a', 's3', 'sound', 20), F('a', 'k', 'kit', 8),
          F('a', 'x', 'kit', 4), F('b', 't', 'sound', 20)], [['a', 'x', False], ['b', 't', True]]],
        [[F('b', 't', 'sound', 60)], [['b', 't', True]]]],
    'an "inline": true field moves the last prefer field out': [
        [[F('a', 's1', 'sound', 20), F('a', 's2', 'sound', 20), F('a', 'x', 'kit', 4)], [['a', 'x', False]]],
        [[F('a', 's1', 'sound', 20), F('a', 's2', 'sound', 20), F('a', 'x', 'kit', 4), F('b', 't', 'sound', 20)],
         [['a', 'x', False], ['b', 't', True]]]],
    'nothing past the spare bits: no extension': [
        [[F('a', 'p', 'pattern', 8), F('a', 'j', 'project', 32)], [['a', 'j', 'prefer']]]],
}
MOVE_RUNS = {
    'every scope a field leaves is repacked': [
        [[F('a', 'g', 'global', 5), F('a', 't', 'track', 3), F('a', 'k', 'kit', 8), F('a', 'p', 'pattern', 4)],
         [['a', 'k', 20]], '0.28'],
        [[F('a', 'g', 'xglobal', 5), F('a', 't', 'xtrack', 3), F('a', 'k', 'xkit', 8), F('a', 'p', 'xpattern', 4),
          F('core', 'core_xh_kit', 'kit', 9), F('core', 'core_xh_pattern', 'pattern', 8),
          F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
         [['core', 'core_xh_kit', 0], ['core', 'core_xh_pattern', 0], ['core', 'core_x_id', 0],
          ['core', 'core_x_count', 32]], '0.28']],
    'inline to the extension, and displaced': [
        [[F('a', 'x', 'sound', 4), F('a', 'y', 'sound', 6), F('a', 'k', 'kit', 8), F('a', 'p', 'pattern', 3),
          F('a', 'j', 'project', 16)], [], '0.28'],
        [[F('a', 'x', 'xsound', 4), F('a', 'y', 'sound', 6), F('a', 'k', 'xkit', 8), F('a', 'p', 'pattern', 3),
          F('a', 'j', 'xproject', 16), F('core', 'core_xh_sound', 'sound', 12), F('core', 'core_xh_kit', 'kit', 9),
          F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
         XP + [['core', 'core_x_id', 0], ['core', 'core_x_count', 32]], '0.28'],
        [[F('a', 'x', 'xsound', 5), F('a', 'y', 'sound', 6), F('a', 'k', 'xkit', 8), F('a', 'p', 'pattern', 3),
          F('a', 'j', 'xproject', 16), F('core', 'core_xh_sound', 'sound', 12), F('core', 'core_xh_kit', 'kit', 9),
          F('core', 'core_x_id', 'project', 32), F('core', 'core_x_count', 'project', 32)],
         XP + [['core', 'core_x_id', 0], ['core', 'core_x_count', 32]], '0.28']],
}
PIN_RUNS = {
    # sidecar-mods' sound fields on their old build's bits; other mods fill the gaps, and a repack keeps the pins
    'pins, gaps, a repack': [[PS, PP, '0.19'], [PS + [F('o', 'x', 'sound', 8)], PP, '0.19'],
                             [PS + [F('o', 'x', 'sound', 8), F('o', 'y', 'sound', 20)], PP, '0.19'],
                             [PS + [F('o', 'y', 'sound', 20), F('o', 'w', 'sound', 9)], PP, '0.19'],
                             [PS + [F('o', 'y', 'sound', 20), F('o', 'w', 'sound', 9), F('o', 'v', 'sound', 2)], PP,
                              '0.19']],
    'kit words': [[[F('fx', 'w%d' % i, 'kit', 16) for i in range(4)], [['fx', 'w%d' % i, 16 * i] for i in range(4)],
                   None]],
    'a pin on a placed field repacks': [[[F('a', 'z', 'sound', 8)], [], '0.19'],
                                        [[F('a', 'z', 'sound', 8)] + PS, [['sc', 'arp', 0], ['sc', 'tag', 42]], '0.19']],
    'a pin on freed bits repacks': [[[F('a', 'z', 'sound', 8), F('a', 'q', 'sound', 4)], [], '0.19'],
                                    [[F('a', 'q', 'sound', 4)], [], '0.19'],
                                    [[F('a', 'q', 'sound', 4)] + PS, [['sc', 'arp', 2], ['sc', 'tag', 42]], '0.19']],
    'a pin that moves': [[PS, PP, '0.19'], [PS, [['sc', 'arp', 16], ['sc', 'tag', 42]], '0.19'],
                         [PS, [['sc', 'tag', 42]], '0.19']],
    'pins that overlap': [[PS, [['sc', 'arp', 30], ['sc', 'tag', 35]], '0.19']],
    'a pin past the room of an older core': [[PS, PP, '0.2']],
    'a pin past the room': [[PS, [['sc', 'arp', 30], ['sc', 'tag', 50]], '0.19']],
    'pins leave too little room': [[PS + [F('o', 'x', 'sound', 8), F('o', 'y', 'sound', 30)], PP, '0.19'],
                                   [PS + [F('o', 'x', 'sound', 8), F('o', 'y', 'sound', 23)], PP, '0.19']],
    'pins, then the widest first': [[PS + [F('o', 'a', 'sound', 2), F('o', 'b', 'sound', 29)], PP, '0.19']],
    'pins in a pattern track': [[[F('a', 'p', 'track', 4)], [['a', 'p', 12]], None],
                                [[F('a', 'p', 'track', 4), F('b', 'r', 'track', 7)], [['a', 'p', 12]], None]],
}


# knob ids (store.knobs): each run is steps of [want ({mod: count}), first, fixed, top], from {} or a fresh lockfile
KNOB_RUNS = {
    'from 555 past fixed ids, kept, freed and back': [
        [{'b': 4, 'a': 2}, 555, [[560, 573]], 0xFFFF], [{'b': 4, 'a': 2}, 555, [[560, 573]], 0xFFFF],
        [{'b': 4}, 555, [[560, 573]], 0xFFFF], [{'b': 4, 'c': 1}, 555, [[560, 573]], 0xFFFF],
        [{'a': 2, 'b': 6, 'c': 1}, 555, [[560, 573]], 0xFFFF], [{'a': 2, 'b': 5, 'c': 1}, 555, [[560, 573]], 0xFFFF],
        [{'a': 2, 'b': 5, 'c': 1}, 555, [[540, 556]], 0xFFFF]],
    'run out, then the freed runs again': [
        [{'a': 4, 'b': 4}, 10, [], 20], [{'b': 4}, 10, [], 20], [{'b': 4, 'c': 4}, 10, [], 20],
        [{'b': 4, 'c': 4, 'd': 30}, 10, [], 20]],
}
KNOB_LOCKS = {
    'next_knob below a run': {'next_knob': 556, 'knobs': [{'mod': 'a', 'first': 555, 'count': 2}], 'freed_knobs': []},
    'overlapping runs': {'next_knob': 560, 'knobs': [{'mod': 'a', 'first': 555, 'count': 2},
                                                    {'mod': 'b', 'first': 556, 'count': 2}], 'freed_knobs': []},
    'one mod twice': {'next_knob': 560, 'knobs': [{'mod': 'a', 'first': 555, 'count': 1},
                                                 {'mod': 'a', 'first': 557, 'count': 1}], 'freed_knobs': []},
    'freed not a list': {'next_knob': 560, 'knobs': [], 'freed_knobs': {}},
    'a count of 0': {'next_knob': 560, 'knobs': [{'mod': 'a', 'first': 555, 'count': 0}], 'freed_knobs': []},
    'good': {'next_knob': 560, 'knobs': [{'mod': 'a', 'first': 555, 'count': 2}],
             'freed_knobs': [{'mod': 'b', 'first': 557, 'count': 3}]},
}

# machine slots (store.machines): each run is steps of [want ({mod: [knobs, ...]}), slots ({slot: knobs}), direct]
SL = {'34': 3, '35': 8, '36': 8, '43': 5, '45': 4}
MACHINE_RUNS = {
    'best fit past direct claims, kept, freed, back and given again': [
        [{'a': [8, 4], 'b': [5]}, SL, [36]], [{'b': [5], 'c': [3]}, SL, [36]],
        [{'b': [5], 'c': [3], 'd': [8]}, SL, [36]], [{'b': [8]}, SL, []], [{'b': [8], 'a': [8, 4]}, SL, [43]],
        [{'e': [9]}, SL, []]],
    'a claim by number on a held slot': [[{'a': [8]}, SL, []], [{'a': [8]}, SL, [35]]],
}
MACHINE_LOCKS = {
    'one slot twice': {'machines': [{'mod': 'a', 'index': 0, 'slot': 35, 'knobs': 8},
                                    {'mod': 'b', 'index': 0, 'slot': 35, 'knobs': 8}], 'freed_machines': []},
    'one machine twice': {'machines': [{'mod': 'a', 'index': 0, 'slot': 35, 'knobs': 8},
                                       {'mod': 'a', 'index': 0, 'slot': 36, 'knobs': 8}], 'freed_machines': []},
    'freed not a list': {'machines': [], 'freed_machines': {}},
    'no knobs': {'machines': [{'mod': 'a', 'index': 0, 'slot': 35}], 'freed_machines': []},
    'good': {'machines': [{'mod': 'a', 'index': 0, 'slot': 35, 'knobs': 8}],
             'freed_machines': [{'mod': 'b', 'index': 1, 'slot': 36, 'knobs': 2}]},
}

# id pools (store.pool_ids): each run is steps of [pool, want ({mod: n}), [first, last]]
POOL_RUNS = {
    'lowest ids, kept, freed, back and given again': [
        ['smpl', {'a': 2, 'b': 1}, [1, 4]], ['other', {'a': 1}, [10, 10]], ['smpl', {'b': 1, 'c': 1}, [1, 4]],
        ['smpl', {'b': 1, 'c': 1, 'a': 2}, [1, 4]], ['smpl', {'b': 1, 'c': 1, 'd': 1}, [1, 4]],
        ['smpl', {'e': 5}, [1, 4]]],
}
POOL_LOCKS = {
    'one id twice': {'pool_ids': [{'pool': 's', 'mod': 'a', 'index': 0, 'id': 1},
                                  {'pool': 's', 'mod': 'b', 'index': 0, 'id': 1}], 'freed_pool_ids': []},
    'one index twice': {'pool_ids': [{'pool': 's', 'mod': 'a', 'index': 0, 'id': 1},
                                     {'pool': 's', 'mod': 'a', 'index': 0, 'id': 2}], 'freed_pool_ids': []},
    'freed not a list': {'pool_ids': [], 'freed_pool_ids': {}},
    'no pool': {'pool_ids': [{'mod': 'a', 'index': 0, 'id': 1}], 'freed_pool_ids': []},
    'good': {'pool_ids': [{'pool': 's', 'mod': 'a', 'index': 0, 'id': 1}, {'pool': 't', 'mod': 'a', 'index': 0, 'id': 1}],
             'freed_pool_ids': [{'pool': 's', 'mod': 'b', 'index': 1, 'id': 2}]},
}


def main():
    out = {'runs': {}, 'lock_runs': {}, 'cc_runs': {}, 'init_runs': {}, 'handle_runs': {}, 'kind_runs': {},
           'locks': {}, 'kind_locks': {}, 'flags': {}, 'decls': {}, 'knob_runs': {}, 'knob_locks': {},
           'machine_runs': {}, 'machine_locks': {}, 'pool_runs': {}, 'pool_locks': {}, 'pin_runs': {}, 'move_runs': {}, 'place_runs': {}, 'array_runs': {}}
    def run(lock, steps, core, dev=DEV):
        res = []
        for decls in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], dev, core)
                syms, tab = store.symbols(lock, dev)
                res.append({'lock': lock, 'notes': notes, 'symbols': syms, 'ids': [t.hex() for t in tab],
                            'fields_table': [t.hex() for t in store.field_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        return res
    for name, steps in RUNS.items():
        out['runs'][name] = {'steps': steps, 'core': None, 'results': run(None, steps, None)}
    for name, (core, steps) in CORE_RUNS.items():
        out['runs'][name] = {'steps': steps, 'core': core, 'results': run(None, steps, core)}
    for name, (dev, steps) in DEV_RUNS.items():
        out['runs'][name] = {'steps': steps, 'core': None, 'device': dev, 'results': run(None, steps, None, dev)}
    for name, (first, core, then) in LATE.items():
        lock, _ = store.allocate(None, [tuple(d) for d in first], DEV, '0.3')
        out['runs'][name] = {'start': lock, 'steps': [then], 'core': core, 'results': run(lock, [then], core)}
    for name, (firsts, core, then) in LATE_STEPS.items():
        lock = None
        for first in firsts:
            lock, _ = store.allocate(lock, [tuple(d) for d in first], DEV, '0.3')
        out['runs'][name] = {'start': lock, 'steps': [then], 'core': core, 'results': run(lock, [then], core)}
    for name, steps in LOCK_RUNS.items():
        lock, res = None, []
        for decls, locks in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, None, [tuple(k) for k in locks])
                res.append({'lock': lock, 'notes': notes, 'codes': [t.hex() for t in store.code_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['lock_runs'][name] = {'steps': [[d, k] for d, k in steps], 'results': res}
    for name, steps in CC_RUNS.items():
        lock, res = None, []
        for decls, locks, ccs in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, None, [tuple(k) for k in locks],
                                             [tuple(k) for k in ccs])
                res.append({'lock': lock, 'notes': notes, 'codes': [t.hex() for t in store.code_entries(lock)],
                            'lfo_codes': [t.hex() for t in store.code_entries(lock, [tuple(k) for k in ccs])],
                            'rough_codes': [t.hex() for t in store.code_entries(lock, [tuple(k) for k in ccs][:1],
                                                                                [tuple(k) for k in ccs][1:])],
                            'route_codes': [t.hex() for t in store.code_entries(lock, (), [tuple(k) for k in ccs][1:],
                                                                                [tuple(k) for k in ccs][:2])],
                            'ccs': [t.hex() for t in store.cc_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['cc_runs'][name] = {'steps': [list(st) for st in steps], 'results': res}
    for name, steps in INIT_RUNS.items():
        lock, res = None, []
        for decls, locks, inits in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, None, [tuple(k) for k in locks], (),
                                             inits={(m, s): v for m, s, v in inits})
                syms, tab = store.symbols(lock, DEV)
                res.append({'lock': lock, 'notes': notes, 'symbols': syms, 'codes': [t.hex() for t in store.code_entries(lock)],
                            'inits': [t.hex() for t in store.init_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['init_runs'][name] = {'steps': [list(st) for st in steps], 'results': res}
    for name, steps in PIN_RUNS.items():
        lock, res = None, []
        for decls, pins, core in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, core,
                                             pins={(m, s): v for m, s, v in pins})
                syms, tab = store.symbols(lock, DEV)
                res.append({'lock': lock, 'notes': notes, 'symbols': syms, 'ids': [t.hex() for t in tab],
                            'fields_table': [t.hex() for t in store.field_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['pin_runs'][name] = {'steps': [list(st) for st in steps], 'results': res}
    for name, steps in MOVE_RUNS.items():
        lock, res = None, []
        for decls, pins, core in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, core,
                                             pins={(m, s): v for m, s, v in pins}, moves=True)
                syms, tab = store.symbols(lock, DEV)
                res.append({'lock': lock, 'notes': notes, 'symbols': syms, 'ids': [t.hex() for t in tab],
                            'moves_table': [t.hex() for t in store.move_entries(lock)],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['move_runs'][name] = {'steps': [list(st) for st in steps], 'results': res}
    for name, steps in ARRAY_RUNS.items():
        lock, res = None, []
        for decls, counts, *blobs in steps:
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], DEV, '0.28',
                                             counts={(m, s): n for m, s, n in counts},
                                             blobs={(m, s): n for m, s, n in (blobs[0] if blobs else [])})
                syms, _tab = store.symbols(lock, DEV)
                res.append({'lock': lock, 'notes': notes, 'symbols': syms,
                            'fields_table': [t.hex() for t in store.field_entries(lock)],
                            'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['array_runs'][name] = {'steps': steps, 'results': res}
    for name, steps in PLACE_RUNS.items():
        lock, res = None, []
        for decls, where, *cold in steps:
            try:
                d, pnotes = store.place(lock, [tuple(x) for x in decls], {(m, s): w for m, s, w in where}, DEV,
                                        'core', '0.28', moves=True, cold=[tuple(x) for x in (cold[0] if cold else [])])
                lock, notes = store.allocate(lock, d, DEV, '0.28', pins=store.ext_pins(d, {}, 'core'), moves=True)
                res.append({'decls': [list(x) for x in d], 'place_notes': pnotes, 'lock': lock, 'notes': notes})
            except ModError as e:
                res.append({'error': str(e)})
        out['place_runs'][name] = {'steps': [[list(x) for x in st] for st in steps], 'results': res}
    for name, (decls, handles) in HANDLE_RUNS.items():
        lock, notes = store.allocate(None, [tuple(d) for d in decls], DEV)
        out['handle_runs'][name] = {'decls': decls, 'handles': handles, 'lock': lock,
                                    'handles_table': [t.hex() for t in store.handle_entries(lock, [tuple(h) for h in handles])],
                                    'layout_id': store.layout_id(lock)}
    for name, steps in KIND_RUNS.items():
        lock, res = None, []
        for st in steps:
            decls, locks, cvs = st[:3]
            ccs = st[3] if len(st) > 3 else []
            try:
                lock, notes = store.allocate(lock, [tuple(d) for d in decls], A4, None, [tuple(k) for k in locks],
                                             [tuple(k) for k in ccs], cvs=[tuple(k) for k in cvs])
                res.append({'lock': lock, 'notes': notes, 'codes': [t.hex() for t in store.code_entries(lock)],
                            'ccs': [t.hex() for t in store.cc_entries(lock)],
                            'route_codes': [t.hex() for t in store.code_entries(lock, (), (), [tuple(k) for k in locks])],
                            'json': store.dumps(lock), 'layout_id': store.layout_id(lock)})
            except ModError as e:
                res.append({'error': str(e)})
        out['kind_runs'][name] = {'steps': [list(st) for st in steps], 'results': res}
    for name, lock in KIND_LOCKS.items():
        try:
            same, _ = store.allocate(lock, [], A4)
            out['kind_locks'][name] = {'lock': lock, 'error': None, 'result': same}
        except ModError as e:
            out['kind_locks'][name] = {'lock': lock, 'error': str(e)}
    for name, (dev, scopes, lfos, routes, cvs, ccs) in FLAGS.items():
        try:
            store.check_flags(dev, {tuple(k.split('\0')): v for k, v in scopes.items()}, [tuple(k) for k in lfos],
                              [tuple(k) for k in routes], [tuple(k) for k in cvs], [tuple(k) for k in ccs])
            err = None
        except ModError as e:
            err = str(e)
        out['flags'][name] = {'device': dev, 'scopes': scopes, 'lfos': lfos, 'routes': routes, 'cvs': cvs,
                              'ccs': ccs, 'error': err}
    for name, lock in LOCKS.items():
        try:
            same, _ = store.allocate(lock, [], DEV)
            out['locks'][name] = {'lock': lock, 'error': None, 'result': same}
        except ModError as e:
            out['locks'][name] = {'lock': lock, 'error': str(e)}
    for name, doc0 in DECLS.items():
        try:
            doc, samples = store.expand_samples(doc0)
            out['decls'][name] = {'doc': doc0, 'samples': samples, 'ok': store.parse_decls(doc), 'locks': store.parse_locks(doc),
                                  'ccs': store.parse_ccs(doc), 'lfos': store.parse_lfos(doc),
                                  'rough': store.parse_rough(doc), 'routes': store.parse_routes(doc),
                                  'cvs': store.parse_cvs(doc), 'inits': store.parse_inits(doc), 'handles': store.parse_handles(doc),
                                  'inline': store.parse_inline(doc), 'counts': store.parse_counts(doc),
                                  'blobs': store.parse_blobs(doc), 'cold': store.parse_cold(doc),
                                  'offsets': store.parse_offsets(doc)}
        except ModError as e:
            out['decls'][name] = {'doc': doc0, 'error': str(e)}
    # core-ar2 0.30: a sample-scope field's core_ext_fields entry carries SAMPLE_FLAG
    lock, _ = store.allocate(None, [('m', 'a', 'xproject', 15), ('m', 'b', 'cproject', 8), ('m', 'c', 'xproject', 4),
                                    ('core', store.SAMPLE_IDS, 'xproject', 8)], DEV, '0.29',
                             counts={('m', 'a'): 127, ('m', 'c'): 3},
                             blobs={('m', 'b'): 76200, ('core', store.SAMPLE_IDS): store.SAMPLE_IDS_BYTES})
    out['sample_fields'] = {'lock': lock, 'samples': [['m', 'a'], ['m', 'b']],
                            'fields_table': [t.hex() for t in store.field_entries(lock, [('m', 'a'), ('m', 'b')])]}
    for name, steps in KNOB_RUNS.items():
        for start in ('none', 'fresh'):
            lock, res = ({} if start == 'none' else store.fresh(DEV)), []
            for want, first, fixed, top in steps:
                try:
                    base, notes = store.knobs(lock, want, first, [tuple(f) for f in fixed], top)
                    res.append({'lock': json.loads(json.dumps(lock)), 'base': base, 'notes': notes,
                                'layout_id': store.layout_id(lock) if start == 'fresh' else None})
                except ModError as e:
                    res.append({'error': str(e)})
            out['knob_runs']['%s (%s)' % (name, start)] = {'start': start, 'steps': steps, 'results': res}
    for name, extra in KNOB_LOCKS.items():
        lock = dict(store.fresh(DEV), **extra)
        try:
            store.check_lock(lock, DEV)
            out['knob_locks'][name] = {'lock': lock, 'error': None}
        except ModError as e:
            out['knob_locks'][name] = {'lock': lock, 'error': str(e)}
    for name, steps in MACHINE_RUNS.items():
        for start in ('none', 'fresh'):
            lock, res = ({} if start == 'none' else store.fresh(DEV)), []
            for want, slots, direct in steps:
                try:
                    got, notes = store.machines(lock, want, {int(k): v for k, v in slots.items()}, direct)
                    res.append({'lock': json.loads(json.dumps(lock)), 'slots': got, 'notes': notes,
                                'layout_id': store.layout_id(lock) if start == 'fresh' else None})
                except ModError as e:
                    res.append({'error': str(e)})
            out['machine_runs']['%s (%s)' % (name, start)] = {'start': start, 'steps': steps, 'results': res}
    for name, extra in MACHINE_LOCKS.items():
        lock = dict(store.fresh(DEV), **extra)
        try:
            store.check_lock(lock, DEV)
            out['machine_locks'][name] = {'lock': lock, 'error': None}
        except ModError as e:
            out['machine_locks'][name] = {'lock': lock, 'error': str(e)}
    for name, steps in POOL_RUNS.items():
        for start in ('none', 'fresh'):
            lock, res = ({} if start == 'none' else store.fresh(DEV)), []
            for pool, want, span in steps:
                try:
                    got, notes = store.pool_ids(lock, pool, want, span)
                    res.append({'lock': json.loads(json.dumps(lock)), 'ids': got, 'notes': notes,
                                'layout_id': store.layout_id(lock) if start == 'fresh' else None})
                except ModError as e:
                    res.append({'error': str(e)})
            out['pool_runs']['%s (%s)' % (name, start)] = {'start': start, 'steps': steps, 'results': res}
    for name, extra in POOL_LOCKS.items():
        lock = dict(store.fresh(DEV), **extra)
        try:
            store.check_lock(lock, DEV)
            out['pool_locks'][name] = {'lock': lock, 'error': None}
        except ModError as e:
            out['pool_locks'][name] = {'lock': lock, 'error': str(e)}
    path = os.path.join(ROOT, 'js', 'test', 'store-vectors.json')
    with open(path, 'w') as fh:
        json.dump(out, fh, indent=1)
        fh.write('\n')
    print('wrote', path)


if __name__ == '__main__':
    main()
