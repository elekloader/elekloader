#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""drive-loader-ar2's boot skips (boot.c), run on the computer: tests/drive_boot_skip_host.c
builds boot.c over a made-up /mods and runs the boot as far as a skip.

[NO] held with the crash guard's flag (/mods/.armed) there removes the flag, so the next boot
links as ever; and every boot that skips the link while the +Drive placed fields before (a
.store or .units there) turns core's guard_auto on, so a save on it keeps the project's mod
data as saved (decided 2026-12-10, after T635)."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
AR2 = os.path.join(HERE, '..', 'mods', 'drive-loader-ar2')
KEY, ARMED = 1, 2                         # dl.h DL_SKIP_KEY, DL_SKIP_ARMED


class BootSkip(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, 'drive_boot_skip_host')
        subprocess.run(['cc', '-O1', '-w', '-no-pie', '-DDL_HOST', '-DDL_HOST_HEAP', '-DDL_HOST_BOOT',
                        '-o', cls.exe, os.path.join(HERE, 'drive_boot_skip_host.c'),
                        '-Wl,--unresolved-symbols=ignore-all'], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def boot(self, key, *files):
        out = subprocess.run([self.exe, str(key), *files], check=True, capture_output=True,
                             text=True).stdout.split()
        if out[1] == 'past':
            return 'past'
        return int(out[1]), int(out[3]), int(out[5])

    def test_no_held_over_a_left_flag_removes_it_and_keeps_the_data(self):
        self.assertEqual(self.boot(1, '.armed', '.store'), (KEY, 0, 1))
        self.assertEqual(self.boot(1, '.armed', '.units'), (KEY, 0, 1))

    def test_no_held_over_a_left_flag_with_no_layout_turns_no_guard_on(self):
        self.assertEqual(self.boot(1, '.armed'), (KEY, 0, 0))

    def test_no_held_with_no_flag_links_the_layout_alone_as_before(self):
        self.assertEqual(self.boot(1, '.store'), 'past')
        self.assertEqual(self.boot(1), (KEY, 0, 0))

    def test_the_crash_guards_skip_removes_the_flag_and_keeps_the_data(self):
        self.assertEqual(self.boot(0, '.armed', '.store'), (ARMED, 0, 1))
        self.assertEqual(self.boot(0, '.armed'), (ARMED, 0, 0))

    def test_a_boot_with_no_flag_goes_past_the_skips(self):
        self.assertEqual(self.boot(0, '.store'), 'past')


if __name__ == '__main__':
    sys.exit(0 if unittest.main(exit=False, verbosity=1).result.wasSuccessful() else 1)
