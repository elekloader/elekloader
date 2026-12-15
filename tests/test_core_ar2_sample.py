# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2 0.23's sample-layer code, run in unicorn (ColdFire V4e): ev_sample_intake's site
(mods/core-ar2/intake.s, intake.c) with the render's side of 0x40121134 and a stub for stock's
intake, and the mute in the slot loop's h1 and h2 (sample.s) on a slot struct in RAM at stock's
addresses (tests/fixtures/core-ar2-sample); and (0.34) the one test both slot sites make first, on
core_skip_line, and the silent-voice skip's site (idle.s) around it. Needs the m68k-linux-gnu toolchain (or ELEKLOADER_CROSS)
and the unicorn module; without them every test is skipped, not passed."""
import os
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
CORE = os.path.join(ROOT, 'mods', 'core-ar2')
FIX = os.path.join(ROOT, 'tests', 'fixtures', 'core-ar2-sample')
INCLUDE = os.path.join(ROOT, 'elekloader', 'sdk', 'include')
CROSS = os.environ.get('ELEKLOADER_CROSS', 'm68k-linux-gnu-')
BASE = 0x10000
STACK = 0x80000
SLOT = 0x80005b30               # slot 0's struct; + 0x5c x slot
OUT = 0x800067f8                # + 0x80 x slot
AFTER_RESAMPLE, NEXT_SLOT = 0x4011ccc2, 0x4011cf5e

try:
    import unicorn
    from unicorn import m68k_const as R
except ImportError:          # pragma: no cover
    unicorn = None


def _tools():
    return unicorn is not None and shutil.which(CROSS + 'gcc') and shutil.which(CROSS + 'ld')


class Image:
    """sources assembled or compiled with core-ar2's flags (devices/analog_rytm_mk2.py), linked
    at BASE; symbols from nm"""

    def __init__(self, sources, defsym=()):
        self.dir = tempfile.mkdtemp()
        objs = []
        for s in sources:
            o = os.path.join(self.dir, os.path.basename(s) + '.o')
            if s.endswith('.c'):
                cmd = [CROSS + 'gcc', '-mcpu=54455', '-std=gnu17', '-O2', '-ffreestanding', '-fno-builtin',
                       '-nostdlib', '-I', INCLUDE, '-c', s, '-o', o]
            else:
                cmd = [CROSS + 'as', '-mcpu=54455', '-I', CORE] + \
                      [a for k, v in defsym for a in ('--defsym', '%s=%s' % (k, v))] + ['-o', o, s]
            subprocess.run(cmd, check=True, capture_output=True)
            objs.append(o)
        elf = os.path.join(self.dir, 'img.elf')
        subprocess.run([CROSS + 'ld', '-Ttext=0x%x' % BASE, '-Tdata=0x%x' % (BASE + 0x8000),
                        '-Tbss=0x%x' % (BASE + 0xc000), '-e', '_start', '-o', elf] + objs,
                       check=True, capture_output=True)
        out = subprocess.run([CROSS + 'nm', elf], check=True, capture_output=True, text=True).stdout
        self.sym = {}
        for line in out.splitlines():
            p = line.split()
            if len(p) == 3:
                self.sym[p[2]] = int(p[0], 16)
        self.secs = []
        for sec in ('.text', '.data'):
            b = os.path.join(self.dir, sec[1:] + '.bin')
            subprocess.run([CROSS + 'objcopy', '-O', 'binary', '-j', sec, elf, b], check=True, capture_output=True)
            with open(b, 'rb') as fh:
                self.secs.append((BASE if sec == '.text' else BASE + 0x8000, fh.read()))

    def machine(self):
        uc = unicorn.Uc(unicorn.UC_ARCH_M68K, unicorn.UC_MODE_BIG_ENDIAN)
        uc.ctl_set_cpu_model(R.UC_CPU_M68K_CFV4E)
        uc.mem_map(0, 0x100000)
        for at, data in self.secs:
            uc.mem_write(at, data)
        uc.reg_write(R.UC_M68K_REG_A7, STACK)
        return uc

    def stock(self, uc):
        """stock's RAM the slot loop's sites read, and `bra.s .` at the two places they go on at"""
        uc.mem_map(0x4011c000, 0x1000)
        uc.mem_map(0x40291000, 0x1000)
        uc.mem_map(0x80000000, 0x10000)
        for a in (AFTER_RESAMPLE, NEXT_SLOT):
            uc.mem_write(a, b'\x60\xfe')

    def run(self, uc, start='_start', until='done'):
        uc.emu_start(self.sym[start], self.sym[until], count=20000)

    def put(self, uc, name, *words, off=0):
        uc.mem_write(self.sym[name] + off, struct.pack('>%dI' % len(words), *words))

    def get(self, uc, name, n=1, off=0):
        w = struct.unpack('>%dI' % n, bytes(uc.mem_read(self.sym[name] + off, 4 * n)))
        return w if n > 1 else w[0]


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class SampleIntake(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(FIX, 'harness.s'), os.path.join(CORE, 'intake.s'),
                         os.path.join(CORE, 'intake.c'), os.path.join(FIX, 'handlers.c')])

    def go(self, handlers, starts, stops):
        img = self.img
        uc = img.machine()
        img.put(uc, 'ev_sample_intake', *([img.sym[h] for h in handlers] + [0] * (4 - len(handlers))))
        img.put(uc, 'in_starts', starts)
        img.put(uc, 'in_stops', stops)
        uc.reg_write(R.UC_M68K_REG_D2, 0x2222)
        uc.reg_write(R.UC_M68K_REG_D4, 0x4444)
        uc.reg_write(R.UC_M68K_REG_A2, 0xa2a2)
        img.run(uc)
        self.assertEqual(img.get(uc, 'out_sp'), STACK)
        self.assertEqual(img.get(uc, 'seen_calls'), 1)
        for r, v in ((R.UC_M68K_REG_D2, 0x2222), (R.UC_M68K_REG_D4, 0x4444), (R.UC_M68K_REG_A2, 0xa2a2)):
            self.assertEqual(uc.reg_read(r), v)
        return img, uc

    def test_no_handler_is_stocks_call(self):
        img, uc = self.go([], 0x111, 0x2)
        self.assertEqual((img.get(uc, 'seen_starts'), img.get(uc, 'seen_stops')), (0x111, 0x2))
        self.assertEqual(img.get(uc, 'out_d3', 4), (0x111, 0x2, 0x111, 0x2))

    def test_a_handler_changes_both_registers_and_both_pushed_copies(self):
        img, uc = self.go(['a'], 0x111, 0x2)           # voice 4 starts; a takes it
        self.assertEqual((img.get(uc, 'seen_starts'), img.get(uc, 'seen_stops')), (0x101, 0x12))
        self.assertEqual(img.get(uc, 'out_d3', 4), (0x101, 0x12, 0x101, 0x12))

    def test_handlers_run_in_order_each_seeing_the_last(self):
        img, uc = self.go(['a', 'b'], 0x111, 0x2)
        self.assertEqual(img.get(uc, 'b_saw', 2), (0x101, 0x12))
        self.assertEqual((img.get(uc, 'seen_starts'), img.get(uc, 'seen_stops')), (0x105, 0x12))
        self.assertEqual(img.get(uc, 'out_d3', 4), (0x105, 0x12, 0x105, 0x12))


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class SampleMute(unittest.TestCase):
    """h1's mute (0.23): ahead of the skip's tests, a set core_sample_mute byte is used once,
    clears the slot's +0x28 and filter history and takes the skip's path; h2 then writes the
    gain word and the zeros"""

    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(FIX, 'slot.s'), os.path.join(CORE, 'sample.s'),
                         os.path.join(CORE, 'hot.s')])

    def slot(self, v, muted, playing=1, want=0, hold=1):
        img = self.img
        uc = img.machine()
        img.stock(uc)
        a3 = SLOT + 0x5c * v
        uc.mem_write(a3, bytes(range(1, 0x5d)))         # every word nonzero
        uc.mem_write(a3 + 0x0c, struct.pack('>i', 0x12345))  # the rate
        uc.mem_write(a3 + 0x28, bytes([playing, playing]))  # playing, and fading if so
        uc.mem_write(OUT + 0x80 * v, b'\x55' * 0x80)
        uc.mem_write(0x40291138 + v, bytes([v]))        # owner track
        uc.mem_write(0x8000f7ca + 0x54 * v + 0x0c, struct.pack('>hh', 0, 100))  # no loop, level 100
        if muted:
            uc.mem_write(img.sym['core_sample_mute'] + v, b'\x01')
        uc.mem_write(img.sym['core_sample_skip_want'], bytes([want]))
        img.put(uc, 'core_voice_skip_hold', hold)
        uc.reg_write(R.UC_M68K_REG_A3, a3)
        uc.reg_write(R.UC_M68K_REG_A0, 0x1000)
        sp = STACK - 0x80
        uc.mem_write(sp, struct.pack('>I', v).rjust(0x5c, b'\0'))  # the frame: 0x58 the slot
        uc.reg_write(R.UC_M68K_REG_A7, sp)
        return uc, a3

    def go(self, uc, start):
        uc.emu_start(self.img.sym[start], 0xffffffff, count=400)
        return uc.reg_read(R.UC_M68K_REG_PC)

    def test_a_muted_slot_stops_clears_its_history_and_its_byte_and_skips(self):
        img = self.img
        for v in (0, 3, 7):
            uc, a3 = self.slot(v, True)
            self.assertEqual(self.go(uc, 'call_h1'), AFTER_RESAMPLE, v)
            self.assertEqual(uc.reg_read(R.UC_M68K_REG_A7), STACK - 0x80, v)   # its return address dropped
            st = bytes(uc.mem_read(a3, 0x5c))
            self.assertEqual(st[0x28:0x2a], b'\0\0', v)      # stock's stopped state
            self.assertEqual(st[0x2c:0x5c], bytes(48), v)
            self.assertEqual(bytes(uc.mem_read(img.sym['core_sample_mute'], 8)), bytes(8), v)
            self.assertEqual(img.get(uc, 'core_sample_mutes'), 1)
            self.assertEqual(img.get(uc, 'core_sample_skips'), 0)
            # the phase: + rate << 10 over (0 : +0x1c), as the skip writes it
            lo = (0x1d1e1f20 + (0x12345 << 10)) & 0xffffffff
            hi = (0x12345 >> 22) + ((0x1d1e1f20 + (0x12345 << 10)) >> 32)
            self.assertEqual(struct.unpack('>I', st[0x1c:0x20])[0], lo)
            self.assertEqual(struct.unpack('>I', st[0x20:0x24])[0], hi)
            # h2 for the same slot: the gain word for a stopped slot, and the zeros
            uc.reg_write(R.UC_M68K_REG_A7, STACK - 0x80)
            self.assertEqual(self.go(uc, 'call_h2'), NEXT_SLOT, v)
            self.assertEqual(bytes(uc.mem_read(OUT + 0x80 * v, 0x80)), bytes(0x80), v)
            self.assertEqual(struct.unpack('>i', bytes(uc.mem_read(a3 + 0x10, 4)))[0], 100 * 100 * 2)

    def test_the_mute_ignores_the_hold_and_the_setting_and_only_its_own_slot(self):
        img = self.img
        for want, hold in ((0, 0), (1, 0), (0, 3), (1, 3)):
            uc, a3 = self.slot(5, True, want=want, hold=hold)
            uc.mem_write(img.sym['core_sample_mute'] + 2, b'\x01')   # another slot's
            self.assertEqual(self.go(uc, 'call_h1'), AFTER_RESAMPLE, (want, hold))
            self.assertEqual(bytes(uc.mem_read(img.sym['core_sample_mute'], 8)), b'\0\0\1\0\0\0\0\0')

    def test_an_unmuted_playing_slot_runs_stocks_instructions(self):
        img = self.img
        for want, hold in ((0, 0), (1, 0), (1, 1)):
            uc, a3 = self.slot(2, False, want=want, hold=hold)
            self.assertEqual(self.go(uc, 'call_h1'), img.sym['back'])
            self.assertEqual(uc.reg_read(R.UC_M68K_REG_D0), 0x25262728)      # move.l 0x24(%a3),%d0
            self.assertEqual(uc.reg_read(R.UC_M68K_REG_A0), 0x1000 + 2 * 0x25262728 & 0xffffffff)
            self.assertEqual(bytes(uc.mem_read(a3 + 0x28, 1)), b'\x01')
            self.assertEqual(img.get(uc, 'core_sample_mutes'), 0)


    def test_a_quiet_slot_is_still_skipped_and_counted_as_a_skip(self):
        img = self.img
        uc, a3 = self.slot(6, False, playing=0, want=1, hold=0)
        uc.mem_write(a3 + 0x2c, bytes(48))
        uc.mem_write(0x80005868, bytes(8))              # no trig this block or the last
        self.assertEqual(self.go(uc, 'call_h1_mac'), AFTER_RESAMPLE)
        self.assertEqual((img.get(uc, 'core_sample_skips'), img.get(uc, 'core_sample_mutes')), (1, 0))

    def test_nothing_wanted_is_stocks_instructions_and_no_store(self):
        img = self.img
        uc, a3 = self.slot(4, False, playing=0, want=0, hold=0)
        line = bytes(uc.mem_read(img.sym['core_skip_line'], 16))
        self.assertEqual(line, bytes(16))
        self.assertEqual(img.sym['core_skip_line'] % 16, 0)
        self.assertEqual(self.go(uc, 'call_h1'), img.sym['back'])
        self.assertEqual(uc.reg_read(R.UC_M68K_REG_D0), 0x25262728)
        self.assertEqual(bytes(uc.mem_read(a3, 0x5c))[0x2c:0x30], bytes(range(0x2d, 0x31)))
        self.assertEqual(bytes(uc.mem_read(img.sym['core_skip_line'], 16)), bytes(16))

    def test_h2_uses_the_skip_once(self):
        """h1's skip sets core_sample_skip_now; h2 for the same slot clears it, so the next
        slot's h2, after an h1 that found nothing wanted, is stock's"""
        img = self.img
        uc, a3 = self.slot(1, True)
        self.assertEqual(self.go(uc, 'call_h1'), AFTER_RESAMPLE)
        uc.reg_write(R.UC_M68K_REG_A7, STACK - 0x80)
        self.assertEqual(self.go(uc, 'call_h2'), NEXT_SLOT)
        self.assertEqual(bytes(uc.mem_read(img.sym['core_sample_skip_now'], 1)), b'\0')
        uc.reg_write(R.UC_M68K_REG_A7, STACK - 0x80)
        self.assertEqual(self.go(uc, 'call_h1'), img.sym['back'])         # nothing wanted now
        uc.reg_write(R.UC_M68K_REG_A7, STACK - 0x80)
        self.assertEqual(self.go(uc, 'call_h2'), img.sym['back'])
        self.assertEqual(uc.reg_read(R.UC_M68K_REG_A0), a3 + 0x2c)


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class VoiceSite(unittest.TestCase):
    """idle.s's site (0.34): nothing in core_skip_line's voice long is stock's two instructions
    and no store; on marks the watch dirty; off with it dirty clears all 8 slots' watch once"""

    @classmethod
    def setUpClass(cls):
        cls.img = Image([os.path.join(FIX, 'voice.s'),
                         os.path.join(CORE, 'idle.s'), os.path.join(CORE, 'sample.s'),
                         os.path.join(CORE, 'hot.s')])

    def site(self, want=0, hold=0, dirty=0, due=0, ptr=0x12340, slot=3):
        img = self.img
        uc = img.machine()
        uc.mem_map(0x80000000, 0x10000)
        uc.mem_write(img.sym['core_voice_skip_want'], bytes([want, due, dirty]))
        img.put(uc, 'core_voice_skip_hold', hold)
        img.put(uc, 'core_voice_state', *range(1, 17))
        tab = 0x40000
        uc.mem_write(tab + 4 * slot, struct.pack('>I', ptr))
        uc.reg_write(R.UC_M68K_REG_A5, tab)
        uc.reg_write(R.UC_M68K_REG_D4, 4 * slot)
        uc.reg_write(R.UC_M68K_REG_D2, slot)
        uc.reg_write(R.UC_M68K_REG_D0, 5)
        uc.emu_start(img.sym['call_voice'], img.sym['voice_done'], count=2000)
        self.assertEqual(img.get(uc, 'out_sp'), STACK)
        self.assertEqual(img.get(uc, 'out_a1'), ptr)
        return img, uc

    def test_nothing_wanted_leaves_the_watch_and_calls_nothing(self):
        img, uc = self.site()
        self.assertEqual(img.get(uc, 'core_voice_state', 16), tuple(range(1, 17)))
        self.assertEqual((img.get(uc, 'quiet_calls'), img.get(uc, 'off_calls')), (0, 0))

    def test_off_and_dirty_clears_every_slots_watch_once(self):
        img, uc = self.site(want=1, hold=2, dirty=1)
        self.assertEqual(img.get(uc, 'core_voice_state', 16), (0,) * 16)
        self.assertEqual(bytes(uc.mem_read(img.sym['core_voice_dirty'], 1)), b'\0')
        self.assertEqual(img.get(uc, 'quiet_calls'), 0)

    def test_off_and_clean_leaves_the_watch(self):
        img, uc = self.site(want=1, hold=2)
        self.assertEqual(img.get(uc, 'core_voice_state', 16), tuple(range(1, 17)))

    def test_on_marks_the_watch_dirty(self):
        img, uc = self.site(want=1)
        self.assertEqual(bytes(uc.mem_read(img.sym['core_voice_dirty'], 1)), b'\1')
        # the gain words at 0x80007000 are 0 here: a quiet slot, so idle.c is asked
        self.assertEqual(img.get(uc, 'quiet_calls'), 1)


@unittest.skipUnless(_tools(), 'needs unicorn and the m68k-linux-gnu toolchain')
class MuteCheckMod(unittest.TestCase):
    """examples/sample-mute-check-ar2 against a model of the sample player that follows SKIPS.md:
    a muted slot is cleared, stopped and silent; otherwise a start sets the slot up a block later.
    A correct player gives no violations and every B window's trig sounding; a player that
    ignores the mute gives violations."""

    def play(self, honour, period=60, blocks=1200, slots=(0, 4)):
        img = Image([os.path.join(FIX, 'mutecheck.s'),
                     os.path.join(ROOT, 'examples', 'sample-mute-check-ar2', 'mute.c')])
        uc = img.machine()
        img.stock(uc)
        last = 0
        for b in range(blocks):
            starts = sum(1 << v for v in slots if b % period == 7 * v % period)
            img.put(uc, 'masks', starts, 0)
            uc.emu_start(img.sym['call_smc'], img.sym['back'], count=20000)
            mute = bytes(uc.mem_read(img.sym['core_sample_mute'], 8))
            for v in range(8):
                a3 = SLOT + 0x5c * v
                if last >> v & 1:                       # the setup from MASK_LAST
                    uc.mem_write(a3 + 0x28, b'\x01\x00')
                if mute[v] and honour:
                    uc.mem_write(img.sym['core_sample_mute'] + v, b'\0')
                    uc.mem_write(a3 + 0x28, b'\0\0')
                    img.put(uc, 'core_sample_mutes', img.get(uc, 'core_sample_mutes') + 1)
                playing = bytes(uc.mem_read(a3 + 0x28, 1))[0]
                uc.mem_write(OUT + 0x80 * v, (b'\0\0\0\x07' if playing else b'\0' * 4) * 32)
            last = starts
        words = img.get(uc, 'smc', 5 + 8 * 9)
        return words[:5], [words[5 + 9 * v:14 + 9 * v] for v in range(8)]

    def test_a_player_that_honours_the_mute_passes(self):
        head, slots = self.play(True)
        self.assertEqual(head[0], 0x534d4331)
        muted = 0
        for v in (0, 4):
            starts, a, b, mb, bad, res, miss, loud, _ = slots[v]
            self.assertEqual((bad, miss), (0, 0), v)
            self.assertTrue(starts >= 19 and a >= 6 and b >= 6 and res >= 5 and loud > 0, slots[v])   # 3 starts a cycle: A, B open, B close
            muted += mb
        self.assertEqual(head[3] - head[2], muted - head[4])
        self.assertEqual(slots[1][:8], (0,) * 8)

    def test_a_player_that_ignores_it_is_caught(self):
        _, slots = self.play(False)
        self.assertTrue(all(slots[v][4] > 0 for v in (0, 4)), slots)


if __name__ == '__main__':
    unittest.main()
