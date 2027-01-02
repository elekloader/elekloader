# SPDX-License-Identifier: GPL-2.0-or-later
"""Parked data on the A4's MODS page: mods/drive-loader-a4mk2/park.c, built for the computer by
tests/drive_a4_park_host.c, reads /mods/.store in the A4's formats 2 and 3 (lock codes per track kind,
elekloader/drive_store.py FORMAT_KINDS), 7 (with the extension scopes) and 8 (and the cold scopes,
core-a4mk2 0.15), with the pool ids' flag, as drive_store.decode does, and FORGET DATA rewrites it byte
for byte as drive_store.forget then encode. A format 1 file is one the A4's boot drops (dstore.c
DS_FORMAT), so nothing in it is parked. tests/drive_a4_page_host.c stubs park.c; this is its test.

    python tests/test_drive_a4_park.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from elekloader import drive_store as ds  # noqa: E402
from elekloader import store  # noqa: E402

MOD = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-a4mk2')
SDK = os.path.join(os.path.dirname(HERE), 'elekloader', 'sdk', 'include')


def field(mod, sym, scope, offset, bits, init=0):
    f = {'mod': mod, 'sym': sym, 'scope': scope, 'offset': offset, 'bits': bits}
    if init:
        f['init'] = init
    return f


def state(kinded=True):
    """A store with live fields and codes, and three parked mods: one with fields in two scopes and a
    synth code, one with only an FX and a CV code kept, one with a field and a CC."""
    return {
        'flashed_id': 0x1dc23152, 'id': 0x0badcafe,
        'next_code': {'synth': 0x30, 'fx': 0x12, 'cv': 0x05} if kinded else 0x30,
        'scopes': {s: {'fgen': 1, 'gen': 2, 'low': 64} for s in store.SCOPES},
        'ids': [0x11111111, 0x22222222],
        'fields': [field('~T live', 'gain', 'sound', 0, 7)],
        'parked': [field('~T ae-cover', 'depth', 'sound', 8, 7, 3), field('~T rand', 'seed', 'kit', 0, 16),
                   field('~T ae-cover', 'mode', 'global', 4, 2), field('~T cc-mod', 'amt', 'track', 2, 5)],
        'codes': [dict({'mod': '~T live', 'sym': 'gain', 'code': 0x20}, **({'kind': 'synth'} if kinded else {}))],
        'freed_codes': [dict({'mod': m, 'sym': s, 'code': c}, **({'kind': k} if kinded else {}))
                        for m, s, c, k in (('~T ae-cover', 'depth', 0x21, 'synth'),
                                           ('~T rand', 'seed', 0x10, 'fx'), ('~T rand', 'seed', 0x03, 'cv'))],
        'ccs': [{'mod': '~T live', 'sym': 'gain', 'cc': 70}],
        'freed_ccs': [{'mod': '~T cc-mod', 'sym': 'amt', 'cc': 71}],
    }


def far_state(cold=True):
    """state() with the extension scopes and, with cold, the cold scopes (formats 7 and 8): a parked
    extension field and array, and a parked cold blob in each cold scope."""
    st = state()
    far = store.XSCOPES + (store.CSCOPES if cold else ())
    st['scopes'].update({s: {'fgen': 1, 'gen': 1, 'low': 0} for s in far})
    st['knobs'], st['freed_knobs'], st['next_knob'] = [], [], 0
    st['parked'] += [field('~T xa', 'wide', 'xsound', 0, 9), dict(field('~T xa', 'arr', 'xkit', 64, 3, 5), count=40)]
    if cold:
        st['parked'] += [dict(field('~T cold', 'cp', 'cproject', 800, 8), bytes=5300),
                         dict(field('~T cold', 'cg', 'cglobal', 0, 8), bytes=100)]
    return st


def parked_mods(st):
    out = []
    for k in ('parked', 'freed_codes', 'freed_ccs'):
        for f in st[k]:
            if f['mod'] not in out:
                out.append(f['mod'])
    return out


class Park(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, 'drive_a4_park_host')
        subprocess.run(['cc', '-O1', '-Wall', '-I', SDK, '-I', MOD, '-include', os.path.join(MOD, 'dl.h'),
                        '-o', cls.exe, os.path.join(HERE, 'drive_a4_park_host.c')], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def ask(self, raw, *requests):
        r = subprocess.run([self.exe], capture_output=True, text=True, check=True,
                           input='\n'.join(['store ' + raw.hex()] + list(requests)) + '\n')
        return r.stdout.splitlines()

    def test_the_store_is_format_2(self):
        raw = ds.encode(state())
        self.assertEqual(raw[4:6], bytes([0, ds.FORMAT_KINDS]))
        self.assertIsNotNone(ds.decode(raw))

    def test_a_format_2_store_lists_its_parked_mods(self):
        st = state()
        out = self.ask(ds.encode(st), 'count', 'list')
        mods = parked_mods(st)
        self.assertEqual(out[0], 'COUNT %d' % len(mods))
        self.assertEqual(out[1], 'LIST %d' % len(mods))
        for line, m in zip(out[2:], mods):
            bits = [sum(f['bits'] for f in st['parked'] if f['mod'] == m and f['scope'] == s)
                    for s in store.SCOPES]
            want = [sum(1 for f in st['parked'] if f['mod'] == m),
                    sum(1 for c in st['freed_codes'] if c['mod'] == m),
                    sum(1 for c in st['freed_ccs'] if c['mod'] == m)] + bits
            self.assertEqual(line, 'PARK %s %s' % (m, ' '.join(map(str, want))))

    def test_store_has_any_live_or_parked_mod(self):
        raw = ds.encode(state())
        out = self.ask(raw, 'has ~T live', 'has ~T ae-cover', 'has ~T rand', 'has ~T cc-mod', 'has ~T other',
                       'has ~T liv', 'hasp ~T liv', 'hasp ~T x')
        self.assertEqual(out, ['HAS 1', 'HAS 1', 'HAS 1', 'HAS 1', 'HAS 0', 'HAS 0', 'HAS 1', 'HAS 0'])
        self.assertEqual(self.ask(raw[:-1], 'has ~T live'), ['HAS 0'])   # a bad file keeps nothing

    def test_forget_matches_drive_store(self):
        st = state()
        raw = ds.encode(st)
        mods = parked_mods(st) + ['nobody']
        asks = [[m] for m in mods] + [mods]
        got = self.ask(raw, *['forget ' + '|'.join(a) for a in asks])
        for a, g in zip(asks, got):
            want = st
            for m in a:
                want, _ch = ds.forget(want, m)
            self.assertEqual(g, 'FORGET ' + ds.encode(want).hex(), a)
            self.assertIsNotNone(ds.decode(bytes.fromhex(g[7:])))

    def test_a_format_3_store_keeps_its_knob_runs(self):
        """With +Drive knob runs (format 3): the same mods listed, and FORGET DATA as drive_store's,
        the runs kept."""
        st = dict(state(), knobs=[{'mod': 'ka', 'first': 0x4000, 'count': 4}],
                  freed_knobs=[{'mod': 'a-gone-mod', 'first': 0x4004, 'count': 2}], next_knob=0x4006)
        raw = ds.encode(st)
        self.assertEqual(raw[4:6], bytes([0, ds.FORMAT_KNOBS]))
        self.assertEqual(self.ask(raw, 'count')[0], 'COUNT %d' % len(parked_mods(st)))
        mods = parked_mods(st)
        g = self.ask(raw, 'forget ' + '|'.join(mods))[0]
        want = st
        for m in mods:
            want, _ch = ds.forget(want, m)
        self.assertEqual(g, 'FORGET ' + ds.encode(want).hex())
        self.assertEqual(ds.decode(bytes.fromhex(g[7:]))['knobs'], st['knobs'])

    def test_formats_7_and_8_list_and_forget_as_drive_store(self):
        """With the extension scopes (format 7) and the cold scopes (format 8): an extension field's bits
        count in its item's scope (an array's and a blob's whole span), and FORGET DATA as drive_store's."""
        for cold, fmt in ((False, ds.FORMAT_EXT_KINDS), (True, ds.FORMAT_COLD_KINDS)):
            st = far_state(cold)
            raw = ds.encode(st)
            self.assertEqual(raw[4:6], bytes([0, fmt]))
            mods = parked_mods(st)
            out = self.ask(raw, 'list')
            self.assertEqual(out[0], 'LIST %d' % len(mods))
            span = {'~T xa': {'sound': 9, 'kit': 120}, '~T cold': {'project': 8 * 5300, 'global': 8 * 100}}
            for line, m in zip(out[1:], mods):
                bits = [sum(f['bits'] for f in st['parked'] if f['mod'] == m and f['scope'] == s)
                        + span.get(m, {}).get(s, 0) for s in store.SCOPES]
                want = [sum(1 for f in st['parked'] if f['mod'] == m),
                        sum(1 for c in st['freed_codes'] if c['mod'] == m),
                        sum(1 for c in st['freed_ccs'] if c['mod'] == m)] + bits
                self.assertEqual(line, 'PARK %s %s' % (m, ' '.join(map(str, want))), (fmt, m))
            for a in [[m] for m in mods] + [mods]:
                g = self.ask(raw, 'forget ' + '|'.join(a))[0]
                want = st
                for m in a:
                    want, _ch = ds.forget(want, m)
                self.assertEqual(g, 'FORGET ' + ds.encode(want).hex(), (fmt, a))
                self.assertIsNotNone(ds.decode(bytes.fromhex(g[7:])))

    def test_a_store_with_pool_ids_keeps_them(self):
        """With +Drive pool ids (the header's flags bit 0; the GD1K gate bug, 2026-12-06): the same mods listed, and FORGET
        DATA as drive_store's, the runs and pool ids kept."""
        pooled = dict(pool_ids=[{'pool': 'smpl_machines', 'mod': 'gridslice', 'index': 0, 'id': 29}],
                      freed_pool_ids=[{'pool': 'smpl_machines', 'mod': 'a-gone-mod', 'index': 0, 'id': 28}])
        for st in (dict(state(), **pooled), dict(state(), knobs=[{'mod': 'ka', 'first': 0x4000, 'count': 4}],
                                                 freed_knobs=[], next_knob=0x4004, **pooled)):
            raw = ds.encode(st)
            self.assertEqual(raw[4:8], bytes([0, ds.FORMAT_KNOBS, 0, ds.FLAG_POOLS]))
            mods = parked_mods(st)
            self.assertEqual(self.ask(raw, 'count')[0], 'COUNT %d' % len(mods))
            g = self.ask(raw, 'forget ' + '|'.join(mods))[0]
            want = st
            for m in mods:
                want, _ch = ds.forget(want, m)
            self.assertEqual(g, 'FORGET ' + ds.encode(want).hex())
            out = ds.decode(bytes.fromhex(g[7:]))
            self.assertEqual((out['pool_ids'], out['freed_pool_ids']), (st['pool_ids'], st['freed_pool_ids']))

    def test_formats_7_and_8_with_pool_ids_keep_them(self):
        """Pool ids ride on the extension and cold formats (the header's flags bit 0): listed and forgotten
        as drive_store's, the ids kept whole."""
        pooled = dict(pool_ids=[{'pool': 'smpl_machines', 'mod': 'temposlice', 'index': 0, 'id': 29}],
                      freed_pool_ids=[{'pool': 'smpl_machines', 'mod': 'a-gone-mod', 'index': 0, 'id': 28}])
        for cold, fmt in ((False, ds.FORMAT_EXT_KINDS), (True, ds.FORMAT_COLD_KINDS)):
            st = dict(far_state(cold), **pooled)
            raw = ds.encode(st)
            self.assertEqual(raw[4:8], bytes([0, fmt, 0, ds.FLAG_POOLS]))
            self.assertEqual(ds.encode(ds.decode(raw)), raw)
            mods = parked_mods(st)
            self.assertEqual(self.ask(raw, 'list')[0], 'LIST %d' % len(mods))
            g = self.ask(raw, 'forget ' + '|'.join(mods))[0]
            want = st
            for m in mods:
                want, _ch = ds.forget(want, m)
            self.assertEqual(g, 'FORGET ' + ds.encode(want).hex(), fmt)
            out = ds.decode(bytes.fromhex(g[7:]))
            self.assertEqual((out['pool_ids'], out['freed_pool_ids']), (st['pool_ids'], st['freed_pool_ids']))

    def test_an_unknown_flag_reads_as_none(self):
        """A flag bit other than 0, or the pool ids' flag in a format without the knob runs, reads as no file."""
        import struct
        import zlib
        for st, flags in ((dict(far_state(True), pool_ids=[], freed_pool_ids=[]), 2), (state(), 1)):
            raw = bytearray(ds.encode(st))
            struct.pack_into('>H', raw, 6, flags)
            struct.pack_into('>I', raw, 0x0c, 0)
            struct.pack_into('>I', raw, 0x0c, zlib.crc32(bytes(raw)) & 0xFFFFFFFF)
            self.assertIsNone(ds.decode(bytes(raw)), flags)

    def test_nothing_parked_after_forgetting_all(self):
        st = state()
        g = self.ask(ds.encode(st), 'forget ' + '|'.join(parked_mods(st)))[0]
        self.assertEqual(self.ask(bytes.fromhex(g[7:]), 'count'), ['COUNT 0'])

    def test_a_format_1_store_is_dropped(self):
        raw = ds.encode(state(kinded=False))
        self.assertEqual(raw[4:6], bytes([0, ds.FORMAT]))
        self.assertEqual(self.ask(raw, 'count', 'forget ~T rand'), ['COUNT -1', 'FORGET -1'])

    def test_a_bad_store_parks_nothing(self):
        raw = bytearray(ds.encode(state()))
        raw[-1] ^= 1                                       # the CRC no longer matches
        self.assertEqual(self.ask(bytes(raw), 'count', 'forget ~T rand'), ['COUNT -1', 'FORGET -1'])
        self.assertEqual(self.ask(bytes(raw[:-4]), 'count'), ['COUNT -1'])   # cut short


if __name__ == '__main__':
    unittest.main()
