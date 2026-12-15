# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2 0.34's sample services, run in unicorn (ColdFire V4e): the span site
(samples.s, core_span_site) with core_sample_span_set and _clear, and ev_sample_slot from the
slot load (core_sample_load, drive.c's path) and the slot clear (core_sample_clear_seen, slots.c's
path) to core_samples_tick, on stand-ins for stock's slot calls and a fake project
(tests/fixtures/core-ar2-samples). Needs the m68k-linux-gnu toolchain (or ELEKLOADER_CROSS) and the
unicorn module; without them every test is skipped, not passed."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_core_ar2_sample import CORE, ROOT, STACK, Image, R, _tools      # noqa: E402

FIX = os.path.join(ROOT, 'tests', 'fixtures', 'core-ar2-samples')
BLOCK0 = 0x8000f776 + 0x54          # track 0's sound block (the span site's %a2)
VOICE_OF, VOICE_OWNER, VREC = 0x4025a3a0, 0x40291138, 0x80005b30
EMPTY = bytes(range(0xe0, 0xf0))    # the empty slot's reference, as the test sets it
ASSIGNED, CLEARED = 1, 2
STOCK = (0x57570000, 0x57570001)    # stock_span_stub's answer


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class Samples(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(CORE, 'samples.c'), os.path.join(CORE, 'samples.s'),
                         os.path.join(FIX, 'stubs.c')])

    def setUp(self):
        img = self.img
        uc = self.uc = img.machine()
        for at, size in ((0x4011b000, 0x1000), (0x400ae000, 0x1000), (0x40250000, 0x50000),
                         (0x419f2000, 0x1000), (0x80000000, 0x10000)):
            uc.mem_map(at, size)
        uc.mem_write(0x4011bf4c, b'\x4e\xf9' + struct.pack('>I', img.sym['stock_span_stub']))
        uc.mem_write(0x400ae492, b'\x4e\xf9' + struct.pack('>I', img.sym['app_project_stub']))
        uc.mem_write(0x419f28a8, struct.pack('>I', 1))               # the app exists
        uc.mem_write(0x4027c548, EMPTY)
        uc.mem_write(VOICE_OF, bytes([8] * 12))                      # no track has a voice
        pool = img.sym['proj_data'] + 0x58
        for s in range(128):
            uc.mem_write(pool + 16 * s, EMPTY)
        uc.reg_write(R.UC_M68K_REG_SR, 0x2000)

    def call(self, fn, *args, a2=None):
        uc, img = self.uc, self.img
        sp = STACK - 0x100 - 4 * (len(args) + 1)
        uc.mem_write(sp, struct.pack('>%dI' % (len(args) + 1), img.sym['done'], *[a & 0xffffffff for a in args]))
        uc.reg_write(R.UC_M68K_REG_A7, sp)
        if a2 is not None:
            uc.reg_write(R.UC_M68K_REG_A2, a2)
        uc.emu_start(img.sym[fn], img.sym['done'], count=200000)
        self.assertEqual(uc.reg_read(R.UC_M68K_REG_A7), sp + 4, fn + ': stack')
        return uc.reg_read(R.UC_M68K_REG_D0)

    def site(self, track, sta=10, end=100, frames=48000, off=0):
        uc = self.uc
        for r, v in ((R.UC_M68K_REG_D2, 0x2222), (R.UC_M68K_REG_D3, 0x3333), (R.UC_M68K_REG_A0, 0xa0a0),
                     (R.UC_M68K_REG_A1, 0xa1a1)):
            uc.reg_write(r, v)
        d0 = self.call('core_span_site', sta, end, frames, a2=BLOCK0 + 0x54 * track + off)
        for r, v in ((R.UC_M68K_REG_D2, 0x2222), (R.UC_M68K_REG_D3, 0x3333), (R.UC_M68K_REG_A0, 0xa0a0),
                     (R.UC_M68K_REG_A1, 0xa1a1), (R.UC_M68K_REG_A2, BLOCK0 + 0x54 * track + off)):
            self.assertEqual(uc.reg_read(r), v)
        return d0, uc.reg_read(R.UC_M68K_REG_D1)

    # ---- the span ----
    def test_no_span_is_stocks(self):
        self.assertEqual(self.site(3), STOCK)

    def test_a_set_span_replaces_stocks_answer(self):
        self.assertEqual(self.call('core_sample_span_set', 3, 1000, 5000), 0)
        self.assertEqual(self.site(3), (1000, 5000))
        self.assertEqual(self.site(4), STOCK)                         # only its own track

    def test_backwards_span(self):
        self.call('core_sample_span_set', 11, 5000, 1000)
        self.assertEqual(self.site(11), (5000, 1000))

    def test_every_track_and_no_other_block(self):
        for t in range(12):
            self.call('core_sample_span_set', t, 100 * t, 100 * t + 50)
        for t in range(12):
            self.assertEqual(self.site(t), (100 * t, 100 * t + 50))
        self.assertEqual(self.site(3, off=2), STOCK)                  # not a block's start
        self.assertEqual(self.site(12), STOCK)                        # past the last track

    def test_clear_gives_stock_back(self):
        self.call('core_sample_span_set', 3, 1000, 5000)
        self.call('core_sample_span_clear', 3)
        self.assertEqual(self.site(3), STOCK)

    def test_a_bad_track_is_refused(self):
        self.assertNotEqual(self.call('core_sample_span_set', 12, 0, 10), 0)

    def test_playing_inside_the_span(self):
        uc = self.uc
        self.call('core_sample_span_set', 3, 1000, 5000)
        uc.mem_write(VOICE_OF + 3, b'\x02')
        uc.mem_write(VOICE_OWNER + 2, b'\x03')
        rec = VREC + 0x5c * 2
        uc.mem_write(rec + 0x28, b'\x01')                             # playing
        uc.mem_write(rec + 4, struct.pack('>I', 2000))                # its position
        uc.mem_write(rec + 0x14, struct.pack('>I', 100000))           # the slot's frames
        self.assertEqual(self.site(3), (1000, 5000))

    # ---- ev_sample_slot ----
    def events(self):
        img, uc = self.img, self.uc
        uc.mem_write(img.sym['seen_n'], bytes(4))
        self.call('core_samples_tick', 0)
        n = img.get(uc, 'seen_n')
        if not n:
            return []
        slots = img.get(uc, 'seen_slot', max(n, 2))
        hows = img.get(uc, 'seen_how', max(n, 2))
        return list(zip(slots, hows))[:n]

    def load(self, ref, slot):
        img, uc = self.img, self.uc
        at = img.sym['ref_buf']
        uc.mem_write(at, ref)
        return self.call('core_sample_load', img.sym['fake_proj'], at, slot)

    def test_a_load_and_a_clear_send_ev_sample_slot(self):
        ref = bytes(range(16))
        self.assertEqual(self.load(ref, 5), 1)
        self.assertEqual(self.events(), [(5, ASSIGNED)])
        self.load(ref, 5)                                             # the same file again: no change
        self.assertEqual(self.events(), [])
        self.call('core_sample_clear_seen', self.img.sym['fake_proj'], 5)
        self.assertEqual(self.events(), [(5, CLEARED)])
        self.call('core_sample_clear_seen', self.img.sym['fake_proj'], 5)   # already empty
        self.assertEqual(self.events(), [])

    def test_a_load_into_the_first_free_slot(self):
        self.load(bytes(range(16)), 1)
        self.events()
        self.load(bytes(range(1, 17)), -1)                            # stock picks slot 2
        self.assertEqual(self.events(), [(2, ASSIGNED)])


if __name__ == '__main__':
    unittest.main()
