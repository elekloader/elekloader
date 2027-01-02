# SPDX-License-Identifier: GPL-2.0-or-later
"""Per-project mods and storage on the Analog Four MKII (mods/drive-loader-a4mk2/PROJECTS.md): proj.c's pure half,
built for the computer by tests/drive_a4_proj_host.c, against tests/drive_projects_model.py, and the
.store / .units split (dstore.c ds_units_split and ds_units_merge, drive_store.split_units and
merge_units).

- the entry: encode and decode both ways, a bad CRC refused;
- the known index: add, replace, drop, byte for byte with the model;
- the converter: a known ID moves bits, an ancestor ID reads through its descendant's map, an unknown
  ID or another generation is left alone (core zeroes it), parked targets keep values, flashed bits
  stay, random layouts against the model;
- FORGET DATA's new ID: the model's, the old ID first among the ancestors;
- the prompt's symbols;
- .units: CCs and knob runs leave .store, come back at the merge, and a field keeps its CC across two
  layouts (allocate from layout A, then from layout B with the same .units).

    python tests/test_drive_proj.py

Needs a C compiler (cc)."""
import os
import random
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
from elekloader import drive_store as ds  # noqa: E402
import drive_projects_model as pm  # noqa: E402

pm.BYTES = {'sound': 4, 'kit': 16}   # the A4's sound keeps 32 bits, its kit 128 (core-a4mk2 store.c)
KINDS = ('synth', 'fx', 'cv')

MOD = os.path.join(os.path.dirname(HERE), "mods", "drive-loader-a4mk2")
SDK = os.path.join(os.path.dirname(HERE), "elekloader", "sdk", "include")


def layout(lid, fields, parked=(), ids=(), gens=None, flashed=0x11111111, fgen=1):
    gens = gens or {}
    return {'flashed_id': flashed, 'id': lid, 'ids': list(ids), 'next_code': {k: 127 for k in KINDS},
            'scopes': {s: {'fgen': fgen, 'gen': gens.get(s, 1), 'low': 32 if s == 'sound' else 128 if s == 'kit' else 64}
                       for s in ('sound', 'kit', 'global', 'track', 'pattern', 'project')},
            'fields': [dict(f) for f in fields], 'parked': [dict(f) for f in parked],
            'codes': [], 'freed_codes': [], 'ccs': [], 'freed_ccs': []}


def F(mod, sym, off, bits, scope='sound', init=0):
    f = {'mod': mod, 'sym': sym, 'scope': scope, 'offset': off, 'bits': bits}
    if init:
        f['init'] = init
    return f


class Host(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, "drive_a4_proj_host")
        subprocess.run(["cc", "-O1", "-Wall", "-DDL_HOST", "-I", MOD, "-I", SDK, "-o", cls.exe,
                        os.path.join(HERE, "drive_a4_proj_host.c"), os.path.join(MOD, "proj.c"),
                        os.path.join(MOD, "dstore.c"), os.path.join(MOD, "sha256.c"), os.path.join(MOD, "dlink.c"),
                        os.path.join(MOD, "json.c")], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def ask(self, *lines):
        r = subprocess.run([self.exe], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True)
        return r.stdout.splitlines()


class Entry(Host):
    def test_round_trip(self):
        lines = [('.lib/duck.elemod', 0x1234abcd), ('.lib/x-0.2.elemod', 0xdeadbeef)]
        want = pm.entry_encode(7, 0xcafef00d, lines)
        got = self.ask("encode 7 0xcafef00d 2 .lib/duck.elemod 1234abcd .lib/x-0.2.elemod deadbeef")[0]
        self.assertEqual(got, want.hex())
        self.assertEqual(self.ask("decode " + want.hex())[0],
                         "7 3405705229 2 .lib/duck.elemod 1234abcd .lib/x-0.2.elemod deadbeef")
        bad = bytearray(want)
        bad[-2] ^= 1
        self.assertEqual(self.ask("decode " + bytes(bad).hex())[0], "BAD")
        self.assertEqual(self.ask("decode " + pm.entry_encode(3, 1, []).hex())[0], "3 1 0")

    def test_image_record(self):
        rec = pm.entry_encode(9, 0x2222, [], pm.IMAGE)
        self.assertEqual(self.ask("encode %d 0x2222 0" % (9 | pm.IMAGE << 8))[0], rec.hex())
        self.assertEqual(self.ask("decode " + rec.hex())[0], "%d 8738 0" % (9 | pm.IMAGE << 8))
        self.assertEqual(self.ask("decode " + pm.entry_encode(9, 0x2222, [], 2).hex())[0], "BAD")   # unknown flag


class Known(Host):
    A = layout(0xa, [F('duck', 'amt', 20, 6), F('duck', 'k', 100, 4, 'kit', init=3)], [F('old', 'p', 8, 8)],
               ids=[0x9, 0x8])
    B = layout(0xb, [F('duck', 'amt', 14, 6)], ids=[0xa])

    def test_add_drop(self):
        a, b = ds.encode(self.A), ds.encode(self.B)
        ix1 = self.ask("add - " + a.hex())[0]
        self.assertEqual(ix1, pm.known_index([self.A]).hex())
        ix2 = self.ask("add %s %s" % (ix1, b.hex()))[0]
        self.assertEqual(ix2, pm.known_index([self.A, self.B]).hex())
        again = self.ask("add %s %s" % (ix2, a.hex()))[0]   # a layout replaces its own record
        self.assertEqual(again, pm.known_index([self.B, self.A]).hex())
        self.assertEqual(self.ask("count " + ix2)[0], "2")
        self.assertEqual(self.ask("drop %s 0xa" % ix2)[0], pm.known_index([self.B]).hex())
        self.assertEqual(self.ask("drop %s 0xa" % pm.known_index([self.B]).hex())[0], pm.known_index([self.B]).hex())
        bad = bytearray.fromhex(ix2)
        bad[20] ^= 1
        self.assertEqual(self.ask("count " + bad.hex())[0], "-1")


class Convert(Host):
    LIVE = layout(0x77, [F('duck', 'amt', 20, 6), F('gone', 'x', 30, 4, 'kit')],
                  [F('duck', 'old', 12, 3)], ids=[0x76])
    SRC = layout(0x55, [F('duck', 'amt', 24, 6), F('duck', 'old', 10, 3), F('nope', 'y', 30, 2)],
                 [F('gone', 'x', 110, 4, 'kit')], ids=[0x54, 0x53])

    def conv(self, known, live, scope, item, gen, bits, used=(8, 8), listed=None, fgen=(1, 1), build=()):
        ix = pm.known_index(known).hex()
        lay = '-' if listed is None else ' '.join(
            [str(len(listed)), str(fgen[0]), str(fgen[1]), str(len(build))] + [str(i) for i in build]
            + ['%d %d %d %d %s %s' % (1 if f['scope'] == 'sound' else 2, f['offset'], f['bits'], f.get('init', 0),
                                      f['mod'], f['sym']) for f in listed])
        got = self.ask("convert %s %s %d %d %s %d %d %d %s" % (ix, ds.encode(live).hex(), used[0], used[1], lay,
                                                         1 if scope == 'sound' else 2, item, gen, bits.hex()))[0]
        want = pm.convert(known, live, {'sound': used[0], 'kit': used[1]}, scope, item, gen, bits,
                          listed, {'sound': fgen[0], 'kit': fgen[1]}, build)
        self.assertEqual(got, 'NONE' if want is None else '%s %s' % (want[0].hex(), want[1].hex()))
        return want and want[0]

    def test_mask(self):
        bits = bytes([0xA5, 0x20, 0, 0xff])
        ix = pm.known_index([self.SRC]).hex()
        got = self.ask("convert %s %s 8 8 - 1 %d 1 %s" % (ix, ds.encode(self.LIVE).hex(), 0x55, bits.hex()))[0]
        mask = bytes.fromhex(got.split()[1])
        # the flashed byte, old at 12..14 and amt at 20..25: the bits the adopt handler sets, no others
        self.assertEqual(mask, bytes([0xff, 0x0e, 0x0f, 0xc0]))

    def test_design_cases(self):
        bits = bytes([0xA5, 0x20, 0, 0xfc])               # flashed byte, old's top bit at 10, amt at 24..29
        out = self.conv([self.SRC], self.LIVE, 'sound', 0x55, 1, bits)
        self.assertEqual(out[0], 0xA5)                    # the flashed build's bits stay
        self.assertEqual((out[2] & 0x0f, out[3] & 0xc0), (0x0f, 0xc0))   # amt moved to 20..25
        self.assertEqual(out[1] & 0x0e, 0x08)             # old moved to the parked place 12..14
        self.assertIsNotNone(self.conv([self.SRC], self.LIVE, 'sound', 0x53, 1, bits))   # an ancestor
        self.assertIsNone(self.conv([self.SRC], self.LIVE, 'sound', 0x99, 1, bits))      # unknown
        self.assertIsNone(self.conv([self.SRC], self.LIVE, 'sound', 0x55, 2, bits))      # another generation
        self.assertIsNone(self.conv([self.SRC], self.LIVE, 'sound', 0, 1, bits))
        kit = bytes([0] * 13 + [0x03, 0xc0, 0])             # gone at 110..113
        out = self.conv([self.SRC], self.LIVE, 'kit', 0x54, 1, kit)
        self.assertEqual((out[3] & 3, out[4] & 0xc0), (3, 0xc0))   # a parked source field to its live place 30..33
        other = layout(0x55, self.SRC['fields'], flashed=0x2222)
        out = self.conv([other], self.LIVE, 'sound', 0x55, 1, bits)
        self.assertEqual(out[0], 0)                       # another flashed build: its bits aren't known

    def test_places_the_build_keeps(self):
        """A build that lists its places (docs/DRIVE-CARRY.md, "Places the flashed build keeps"): a loaded field on one is in
        no layout file, and its bits stay; one another layout had elsewhere moves to it."""
        listed = [F('flash', 'f', 0, 6), F('duck', 'amt', 24, 6), F('duck', 'late', 16, 4)]
        live = layout(0x77, [F('b', 'q', 10, 2)], ids=[0x11111111, 0x4444])
        # the same flashed build: every listed bit stays, bits that no field has are dropped
        src = layout(0x55, [F('b', 'q', 30, 2)])
        bits = bytes([0xff] * 4)
        out = self.conv([src], live, 'sound', 0x55, 1, bits, listed=listed)
        self.assertEqual(out.hex(), 'fc30f0fc')
        # a layout from before, with duck's field at 8..13: it moves to the kept place, over what was there
        old = layout(0x56, [F('duck', 'amt', 8, 6)])
        out = self.conv([old], live, 'sound', 0x56, 1, bytes([0, 0xa8, 0, 0x54]), listed=listed)
        self.assertEqual(out[3], 0xa8)
        out = self.conv([old], live, 'sound', 0x56, 1, bytes([0, 0, 0, 0xfc]), listed=listed)
        self.assertEqual(out[3], 0)
        # a layout of a build this one descends from: its bits stay, but not where one of its loaded fields was
        anc = layout(0x57, [F('x', 'y', 16, 4)], flashed=0x4444)
        out = self.conv([anc], live, 'sound', 0x57, 1, bits, listed=listed)
        self.assertEqual((out[0], out[2], out[3]), (0xfc, 0, 0xfc))
        # not after the flashed build repacked the scope, and not one it doesn't descend from
        out = self.conv([anc], live, 'sound', 0x57, 1, bits, listed=listed, fgen=(2, 1))
        self.assertEqual(out, bytes(4))
        # but where that is a repack of the loader's that the build took over: one before the live layout ran at it
        now = layout(0x77, [F('b', 'q', 10, 2)], ids=[0x58, 0x4444], gens={'sound': 8}, fgen=8)
        ran = layout(0x58, [], ids=[0x57], gens={'sound': 8}, flashed=0x4444)
        out = self.conv([anc, ran], now, 'sound', 0x57, 1, bits, listed=listed, fgen=(8, 1))
        self.assertEqual((out[0], out[2], out[3]), (0xfc, 0, 0xfc))
        self.assertEqual(self.conv([anc, dict(ran, id=0x59)], now, 'sound', 0x57, 1, bits, listed=listed, fgen=(8, 1)), bytes(4))
        # 15 earlier live layouts, none a flashed build's: the build's own IDs say where it comes from
        full = layout(0x77, [F('b', 'q', 10, 2)], ids=list(range(0x101, 0x110)), gens={'sound': 8}, fgen=8)
        for gen in (8, 9):                                  # and after another repack of the loader's
            now = dict(full, scopes=dict(full['scopes'], sound=dict(full['scopes']['sound'], gen=gen)))
            out = self.conv([anc, ran], now, 'sound', 0x57, 1, bits, listed=listed, fgen=(8, 1), build=(0x99, 0x58, 0x4444))
            self.assertEqual((out[0], out[2]), (0xfc, 0))
            out = self.conv([anc, ran], now, 'sound', 0x57, 1, bits, listed=listed, fgen=(8, 1), build=(0x99, 0x58))
            self.assertFalse(any(out))
        # two builds, each of which took over a repack: 0x4444 (1, the loader at 2), 0x4445 (2, at 3), 0x4446 (3)
        one = layout(0x5a, [], gens={'sound': 2}, flashed=0x4444)
        two = layout(0x5b, [], gens={'sound': 3}, flashed=0x4445, fgen=2)
        now = layout(0x77, [F('b', 'q', 10, 2)], ids=[0x101], gens={'sound': 3}, flashed=0x4446, fgen=3)
        build = (0x4446, 0x5b, 0x4445, 0x5a, 0x4444)
        out = self.conv([one, anc, two], now, 'sound', 0x57, 1, bits, listed=listed, fgen=(3, 1), build=build)
        self.assertEqual((out[0], out[2]), (0xfc, 0))
        for known in ([one, anc], [anc, two]):              # and not with one of them unknown
            self.assertFalse(any(self.conv(known, now, 'sound', 0x57, 1, bits, listed=listed, fgen=(3, 1), build=build)))
        out = self.conv([layout(0x57, [], flashed=0x5555)], live, 'sound', 0x57, 1, bits, listed=listed)
        self.assertEqual(out, bytes(4))

    def test_random(self):
        rnd = random.Random(5)
        names = [('m%d' % i, 's%d' % j) for i in range(3) for j in range(4)]

        def rnd_layout(lid):
            fields, parked, used = [], [], set()
            for m, s in rnd.sample(names, rnd.randint(0, 8)):
                scope = rnd.choice(('sound', 'kit'))
                bits = rnd.randint(1, 6)
                off = rnd.randint(8, 32 - bits if scope == 'sound' else 128 - bits)
                (fields if rnd.random() < .7 else parked).append(F(m, s, off, bits, scope, init=rnd.choice((0, 1))))
            return layout(lid, fields, parked, ids=[lid + 1000, lid + 2000],
                          flashed=rnd.choice((0x11111111, 0x11111111, 1099, 0x33)), fgen=rnd.choice((1, 1, 2)))
        for _ in range(200):
            known = [rnd_layout(i) for i in range(1, rnd.randint(2, 4))]
            live = rnd_layout(99)
            live['ids'] += [k['id'] for k in known if rnd.random() < .5]
            pick = rnd.choice(known)
            scope = rnd.choice(('sound', 'kit'))
            bits = bytes(rnd.getrandbits(8) for _ in range(4 if scope == 'sound' else 16))
            self.conv(known, live, scope, rnd.choice((pick['id'], pick['id'] + 1000, 5555)), 1, bits,
                      used=(rnd.randint(0, 16), rnd.randint(0, 16)),
                      listed=[dict(f) for f in rnd_layout(0)['fields']] if rnd.random() < .6 else None,
                      fgen=(rnd.choice((1, 2)), 1), build=[99999] + [i for k in known for i in (k['id'], k['flashed_id'])
                                                                              if rnd.random() < .3])


class Rekey(Host):
    def test_rekey(self):
        lay = ds.encode(layout(0x42, [F('a', 'b', 20, 4)], ids=list(range(1, 16))))
        got = bytes.fromhex(self.ask("rekey " + lay.hex())[0])
        self.assertEqual(got, pm.rekey(lay))
        st = ds.decode(got)
        self.assertEqual(st['ids'][0], 0x42)
        self.assertEqual(len(st['ids']), 15)
        self.assertNotEqual(st['id'], 0x42)


class Diff(Host):
    def test_symbols(self):
        want = [('.lib/a.elemod', 1), ('.lib/b.elemod', 2), ('.lib/c.elemod', 3), ('.lib/d.elemod', 4),
                ('.lib/e.elemod', 5)]
        run = [('.lib/a.elemod', 1), ('.lib/b.elemod', 9), ('.lib/z.elemod', 7)]
        lib = {'.lib/a.elemod': 1, '.lib/b.elemod': 2, '.lib/c.elemod': 3, '.lib/d.elemod': 8, '.lib/z.elemod': 7}

        def words(v):
            return "%d %s" % (len(v), " ".join("%s %x" % (n, c) for n, c in v))
        got = self.ask("diff %s %s %s" % (words(want), words(run), words(list(lib.items()))))[0]
        self.assertEqual(got.split('|'), pm.diff(want, run, lib))
        self.assertEqual(got, "~ b.elemod|+ c.elemod|! d.elemod|? e.elemod|- z.elemod")
        self.assertEqual(self.ask("same %s %s" % (words(run), words(run[::-1])))[0], "1")
        self.assertEqual(self.ask("same %s %s" % (words(run), words(want)))[0], "0")


class Units(Host):
    def store(self):
        st = layout(0x31, [F('duck', 'amt', 20, 6)], [F('old', 'p', 10, 3)])
        st['ccs'] = [{'mod': 'duck', 'sym': 'amt', 'cc': 119}]
        st['freed_ccs'] = [{'mod': 'old', 'sym': 'p', 'cc': 118}]
        st['knobs'] = [{'mod': 'duck', 'first': 0x4000, 'count': 3}]
        st['freed_knobs'] = []
        st['next_knob'] = 0x4003
        return st

    def test_split_merge(self):
        st = self.store()
        whole = ds.encode(st)
        lay, units = ds.split_units(whole)
        self.assertEqual(ds.decode(lay)['ccs'], [])
        self.assertNotIn('knobs', ds.decode(lay))
        self.assertEqual(lay[4:6], b'\0\2')                   # format 2: codes per track kind
        u = ds.decode(units)
        self.assertEqual((u['fields'], u['parked'], u['ccs'], u['knobs']), ([], [], st['ccs'], st['knobs']))
        self.assertEqual(ds.merge_units(lay, units), whole)
        self.assertEqual(ds.merge_units(whole, None), whole)    # a .store from before the split
        self.assertEqual(ds.merge_units(None, units), units)
        self.assertIsNone(ds.merge_units(None, None))
        # the loader's: the same bytes
        self.assertEqual(self.ask("split " + whole.hex())[0], "%s %s" % (lay.hex(), units.hex()))
        self.assertEqual(self.ask("merge %s %s" % (lay.hex(), units.hex()), "merge %s -" % whole.hex(),
                                  "merge - %s" % units.hex(), "merge - -"),
                         [whole.hex(), whole.hex(), units.hex(), "BAD"])
        no_knobs = dict(st, knobs=[], next_knob=0)
        self.assertEqual(self.ask("split " + ds.encode(no_knobs).hex())[0].split(),
                         [x.hex() for x in ds.split_units(ds.encode(no_knobs))])

    def test_cc_kept_across_layouts(self):
        """A field keeps its CC by name in another project's layout: two layouts placed apart, the second
        merged with the first's .units, give the same CCs to the same fields."""
        import test_drive_store as tds
        b = ds.Base('analog-four-mk2', {sc: (dict(tds.ROOM, sound=32, kit=128)[sc], 0, 1) for sc in tds.store.SCOPES},
                    tds.FID, [0x1234], (), (), 0, {t: 32 for t in ds.TABLES})
        snd = tds.mod('snd', tds.f('s_a', 'sound', 7, lock=True, cc=True))
        a = tds.place(b, None, tds.DUCK, snd)
        _lay_a, units = ds.split_units(a.bytes)
        other = tds.place(b, None, tds.mod('solo', tds.f('s1', 'sound', 3, lock=True, cc=True)))
        lay_b, units_b = ds.split_units(other.bytes)
        again = tds.place(b, ds.decode(ds.merge_units(lay_b, units)), snd, tds.DUCK)

        def ccs(p):
            return {(c['mod'], c['sym']): c['cc'] for c in ds.decode(p.bytes)['ccs']}
        self.assertNotEqual(ccs(other), {})
        self.assertTrue(ccs(a))
        for k, v in ccs(a).items():
            self.assertEqual(ccs(again)[k], v)
        # with B's own CCs (the solo field's CC freed, kept for it) the same set places them otherwise:
        # the CCs come from .units, not from the layout
        elsewhere = tds.place(b, ds.decode(ds.merge_units(lay_b, units_b)), snd, tds.DUCK)
        self.assertNotEqual(ccs(elsewhere), ccs(a))


if __name__ == "__main__":
    unittest.main()
