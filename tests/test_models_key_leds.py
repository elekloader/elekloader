# SPDX-License-Identifier: GPL-2.0-or-later
"""core-mc and core-ms 0.5's ev_key_leds, run in unicorn (ColdFire): the LED frame's site
(mods/core-mc/events.s, core_key_leds) with each Model's own addresses from its mod.json, the stock's
LED manager getter and views' routine as stubs there (tests/fixtures/models-key-leds). A handler
gets the LED manager first, then the views' container, so one written f(mgr) (std1's, core-dt2's
and Modwerk's Model:Cycles base's prototype) is called right. Needs the m68k-linux-gnu toolchain (or
ELEKLOADER_CROSS) and the unicorn module; without them every test is skipped, not passed."""
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_core_ar2_sample import INCLUDE, ROOT, STACK, Image, _tools      # noqa: E402

CROSS = os.environ.get('ELEKLOADER_CROSS', 'm68k-linux-gnu-')
FIX = os.path.join(ROOT, 'tests', 'fixtures', 'models-key-leds')
EVENTS = os.path.join(ROOT, 'mods', 'core-mc', 'events.s')
TEXT, DATA, BSS, RUN = 0x10000, 0x18000, 0x1c000, 0x20000
MGR, CONTAINER = 0x00e1e100, 0x00c0c0c0
NOTES = 0x30000                 # the stubs' notes: the getter's calls, the container the views got, the calls by then
IN = (0xd0d0d0d0, 0xd1d1d1d1, 0xd2d2d2d2, 0xd3d3d3d3, 0xd4d4d4d4, 0xd5d5d5d5, 0xd6d6d6d6, 0xd7d7d7d7,
      0x00a0a0a0, 0x00a1a1a1, 0x00a2a2a2, 0x00a3a3a3, 0x00a4a4a4, 0x00a5a5a5, 0x00a6a6a6)


class ModelImage(Image):
    """events.s with one Model's defsym, the harness and the handlers, linked with .run at RUN"""

    def __init__(self, core):
        with open(os.path.join(ROOT, 'mods', core, 'mod.json'), encoding='utf-8') as fh:
            self.defsym = json.load(fh)['defsym']
        self.dir = tempfile.mkdtemp()
        objs = []
        for s in (os.path.join(FIX, 'harness.s'), EVENTS, os.path.join(FIX, 'handlers.c')):
            o = os.path.join(self.dir, os.path.basename(s) + '.o')
            if s.endswith('.c'):
                cmd = [CROSS + 'gcc', '-mcpu=54455', '-std=gnu17', '-O2', '-ffreestanding', '-fno-builtin',
                       '-nostdlib', '-I', INCLUDE, '-c', s, '-o', o]
            else:
                cmd = [CROSS + 'as', '-mcpu=54455', '-I', os.path.dirname(EVENTS)] + \
                      [a for k, v in self.defsym.items() for a in ('--defsym', '%s=%s' % (k, v))] + ['-o', o, s]
            subprocess.run(cmd, check=True, capture_output=True)
            objs.append(o)
        elf = os.path.join(self.dir, 'img.elf')
        subprocess.run([CROSS + 'ld', '-Ttext=0x%x' % TEXT, '-Tdata=0x%x' % DATA, '-Tbss=0x%x' % BSS,
                        '--section-start=.run=0x%x' % RUN, '-e', '_start', '-o', elf] + objs,
                       check=True, capture_output=True)
        out = subprocess.run([CROSS + 'nm', elf], check=True, capture_output=True, text=True).stdout
        self.sym = {}
        for line in out.splitlines():
            p = line.split()
            if len(p) == 3:
                self.sym[p[2]] = int(p[0], 16)
        self.secs = []
        for sec, at in (('.text', TEXT), ('.data', DATA), ('.run', RUN)):
            b = os.path.join(self.dir, sec[1:] + '.bin')
            subprocess.run([CROSS + 'objcopy', '-O', 'binary', '-j', sec, elf, b], check=True, capture_output=True)
            with open(b, 'rb') as fh:
                self.secs.append((at, fh.read()))

    def stubs(self, uc):
        """the stock's two routines at this Model's addresses. LEDS_GET: count the call, leave the registers a C
        routine may use dirty, return the manager. VIEW_LEDS: note its argument and the handlers' calls by then."""
        get, view = int(self.defsym['LEDS_GET'], 16), int(self.defsym['VIEW_LEDS'], 16)
        for at in sorted({get & ~0xfff, view & ~0xfff}):
            uc.mem_map(at, 0x1000)
        uc.mem_write(get, bytes.fromhex('52b9') + struct.pack('>I', NOTES) +             # addq.l #1,NOTES
                     bytes.fromhex('223cdeadbeef' '207cdeadbeef' '227cdeadbeef') +       # d1, a0, a1
                     bytes.fromhex('203c') + struct.pack('>I', MGR) + bytes.fromhex('4e75'))
        uc.mem_write(view, bytes.fromhex('23ef0004') + struct.pack('>I', NOTES + 4) +    # move.l 4(sp),NOTES+4
                     bytes.fromhex('23f9') + struct.pack('>II', self.sym['calls'], NOTES + 8) +
                     bytes.fromhex('4e75'))


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class KeyLeds(unittest.TestCase):
    CORES = ('core-mc', 'core-ms')

    @classmethod
    def setUpClass(cls):
        cls.imgs = {core: ModelImage(core) for core in cls.CORES}

    def go(self, core, handlers):
        img = self.imgs[core]
        uc = img.machine()
        img.stubs(uc)
        img.put(uc, 'ev_key_leds', *([img.sym[h] for h in handlers] + [0] * (5 - len(handlers))))
        img.run(uc)
        self.assertEqual(img.get(uc, 'out_sp'), STACK, core)
        self.assertEqual(img.get(uc, 'out_regs', 15), IN, core)             # every register comes back as it went
        notes = struct.unpack('>3I', bytes(uc.mem_read(NOTES, 12)))
        self.assertEqual(notes[1], CONTAINER, core)                         # the views' call, with its argument
        return img, uc, notes

    def test_no_handler_is_the_views_call(self):
        for core in self.CORES:
            img, uc, notes = self.go(core, [])
            self.assertEqual((notes[0], notes[2]), (0, 0), core)            # the manager is not asked for

    def test_a_handler_gets_the_manager_then_the_container(self):
        for core in self.CORES:
            img, uc, notes = self.go(core, ['both'])
            self.assertEqual(img.get(uc, 'both_got', 3), (MGR, CONTAINER, 1), core)
            self.assertEqual((notes[0], notes[2]), (1, 1), core)            # asked for once; the views after it

    def test_a_handler_written_for_the_manager_alone_gets_it(self):
        for core in self.CORES:
            img, uc, notes = self.go(core, ['one', 'both'])
            self.assertEqual(img.get(uc, 'one_got', 2), (MGR, 1), core)     # not the container, not the stale push
            self.assertEqual(img.get(uc, 'both_got', 3), (MGR, CONTAINER, 2), core)
            self.assertEqual((notes[0], notes[2]), (1, 2), core)


if __name__ == '__main__':
    unittest.main()
