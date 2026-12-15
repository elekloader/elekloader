# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2 0.27's ev_fx_sends, run in unicorn (ColdFire V4e): the delay's site (mods/core-ar2/fx.s,
core_fx_delay_site) with the FX block's side of 0x4010e7c4, fx.c's routines as stubs and the send
buses in RAM at stock's addresses (tests/fixtures/core-ar2-fx-sends); and (0.34) both sites with the
skip off, which call stock's delay and reverb themselves. Needs the m68k-linux-gnu
toolchain (or ELEKLOADER_CROSS) and the unicorn module; without them every test is skipped, not
passed."""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_core_ar2_sample import CORE, ROOT, STACK, Image, R, _tools      # noqa: E402

FIX = os.path.join(ROOT, 'tests', 'fixtures', 'core-ar2-fx-sends')
DELAY_BUS, REVERB_BUS, DELAY_REV = 0x80007a44, 0x80007b44, 0x8000fbb6
# MACSR, ACC0..3, ACCext01, ACCext23, MASK: the FX block's MACSR (0x4010e6c4), and words no
# routine would leave by chance
MAC = (0xa0, 0x11112222, 0x80000001, 0x7ffffffe, 0x00c0ffee, 0x12345678, 0x9abcdef0, 0xffff0f0f)
CLEAR = (0xa0, 0, 0, 0, 0, 0, 0, 0xffff0f0f)
DELAY, REVERB = 0x4010da24, 0x4010d434


def stock_stubs(img, uc):
    """stock's delay and reverb: a jmp to the harness's counters"""
    uc.mem_map(0x4010d000, 0x1000)
    for at, to in ((DELAY, 'stock_delay'), (REVERB, 'stock_reverb')):
        uc.mem_write(at, struct.pack('>HI', 0x4ef9, img.sym[to]))


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class FxSends(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(FIX, 'harness.s'), os.path.join(CORE, 'fx.s'),
                         os.path.join(CORE, 'hot.s'), os.path.join(FIX, 'handlers.c')])

    def go(self, handlers, delay0=0x1000, reverb0=0x2000):
        img = self.img
        uc = img.machine()
        uc.mem_map(0x80000000, 0x10000)
        stock_stubs(img, uc)
        uc.mem_write(img.sym['core_fx_skip_want'], b'\x01')       # on: core's routine
        uc.mem_write(DELAY_BUS, struct.pack('>I', delay0))
        uc.mem_write(REVERB_BUS, struct.pack('>I', reverb0))
        uc.mem_write(DELAY_REV, struct.pack('>H', 0x0155))
        img.put(uc, 'ev_fx_sends', *([img.sym[h] for h in handlers] + [0] * (4 - len(handlers))))
        img.put(uc, 'in_mac', *MAC)
        img.run(uc)
        self.assertEqual(img.get(uc, 'out_sp'), STACK)
        self.assertEqual(img.get(uc, 'delay_calls'), 1)             # core's routine, once, after the handlers
        self.assertEqual(img.get(uc, 'out_d3') & 0xffff, 0x0155)    # the instruction the site took with the call
        self.assertEqual((img.get(uc, 'out_d2'), img.get(uc, 'out_d4'), img.get(uc, 'out_a2')),
                         (0x2222, 0x4444, 0xa2a2))
        # the MAC unit, whatever the handlers did: the delay's, and the FX block's after the site
        self.assertEqual(img.get(uc, 'delay_mac', 8), MAC)
        self.assertEqual(img.get(uc, 'out_mac', 8), MAC)
        return img, uc

    def bus(self, uc, at, n=1):
        w = struct.unpack('>%di' % n, bytes(uc.mem_read(at, 4 * n)))
        return w if n > 1 else w[0]

    def test_no_handler_is_cores_call(self):
        img, uc = self.go([])
        self.assertEqual(img.get(uc, 'delay_saw', 2), (0x1000, 0x2000))
        self.assertEqual(img.get(uc, 'dirty_calls'), 0)

    def test_a_handler_adds_to_both_buses_before_the_delay(self):
        img, uc = self.go(['a'])
        self.assertEqual(img.get(uc, 'a_got', 2), (DELAY_BUS, REVERB_BUS))
        self.assertEqual(img.get(uc, 'delay_saw', 2), (0x1100, 0x2000 - 5))
        self.assertEqual(self.bus(uc, DELAY_BUS + 4 * 63), 7)       # the 32nd frame's R word

    def test_handlers_run_in_order_each_seeing_the_last(self):
        img, uc = self.go(['a', 'b'])
        self.assertEqual(img.get(uc, 'b_saw', 2), (0x1100, 0x2000 - 5))
        self.assertEqual(img.get(uc, 'delay_saw', 2), (0x1120, 0x2000 - 5))
        self.assertEqual(self.bus(uc, REVERB_BUS, 2), (0x2000 - 5, 9))

    def test_a_handler_gets_a_clear_mac_unit_and_may_leave_it_dirty(self):
        img, uc = self.go(['dirty', 'a'])
        self.assertEqual(img.get(uc, 'dirty_calls'), 1)
        self.assertEqual(img.get(uc, 'dirty_mac', 8), CLEAR)        # the block's MACSR and MASK, nothing summed
        left = img.get(uc, 'dirty_left', 8)                         # and it did leave another: go() saw it put back
        self.assertEqual((left[0] & 0xf0, left[7]), (0x40, 0xffff1234))    # MASK is 16 bits; the rest reads 1s
        self.assertTrue(all(left[1:5]), left)
        self.assertEqual(img.get(uc, 'delay_saw', 2), (0x1100, 0x2000 - 5))



@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class FxSkipOff(unittest.TestCase):
    """0.34: with the skip off each site calls stock's routine itself; fx.c's run only while on"""

    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(FIX, 'harness.s'), os.path.join(CORE, 'fx.s'),
                         os.path.join(CORE, 'hot.s'), os.path.join(FIX, 'handlers.c')])

    def run_site(self, start, want, rclear=0, hold=0, handlers=()):
        img = self.img
        uc = img.machine()
        uc.mem_map(0x80000000, 0x10000)
        stock_stubs(img, uc)
        uc.mem_write(DELAY_REV, struct.pack('>H', 0x0155))
        uc.mem_write(img.sym['core_fx_skip_want'], bytes([want]))
        uc.mem_write(img.sym['core_reverb_clear_want'], bytes([rclear]))
        img.put(uc, 'core_fx_skip_hold', hold)
        img.put(uc, 'ev_fx_sends', *([img.sym[h] for h in handlers] + [0] * (4 - len(handlers))))
        img.put(uc, 'in_mac', *MAC)
        img.run(uc, start=start)
        self.assertEqual(img.get(uc, 'out_sp'), STACK)
        return img, uc

    def test_delay_site_calls_stocks_delay_when_off(self):
        for want, hold in ((0, 0), (0, 2), (1, 1)):
            img, uc = self.run_site('_start', want, hold=hold)
            self.assertEqual((img.get(uc, 'stock_delay_calls'), img.get(uc, 'delay_calls')), (1, 0), (want, hold))
            self.assertEqual(img.get(uc, 'out_d3') & 0xffff, 0x0155)
            self.assertEqual((img.get(uc, 'out_d2'), img.get(uc, 'out_d4'), img.get(uc, 'out_a2')),
                             (0x2222, 0x4444, 0xa2a2))

    def test_delay_site_off_still_runs_the_handlers_first(self):
        img, uc = self.run_site('_start', 0, handlers=['a'])
        self.assertEqual(img.get(uc, 'a_got', 2), (DELAY_BUS, REVERB_BUS))
        self.assertEqual(img.get(uc, 'stock_delay_calls'), 1)
        self.assertEqual(img.get(uc, 'out_mac', 8), MAC)

    def test_delay_site_calls_cores_delay_when_on(self):
        img, uc = self.run_site('_start', 1)
        self.assertEqual((img.get(uc, 'stock_delay_calls'), img.get(uc, 'delay_calls')), (0, 1))

    def test_reverb_site_calls_cores_reverb_only_with_the_clear_on(self):
        for want, rclear, hold, core in ((0, 0, 0, 0), (1, 0, 0, 0), (0, 1, 0, 0), (1, 1, 1, 0), (1, 1, 0, 1)):
            img, uc = self.run_site('reverb_start', want, rclear, hold)
            self.assertEqual((img.get(uc, 'stock_reverb_calls'), img.get(uc, 'reverb_calls')), (1 - core, core),
                             (want, rclear, hold))
            self.assertEqual(img.get(uc, 'out_d4'), 0x1000)


if __name__ == '__main__':
    unittest.main()
