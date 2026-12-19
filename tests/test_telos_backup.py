# SPDX-License-Identifier: GPL-2.0-or-later
"""elekloader.telos_unit's backup() and restore() (TELOS protocol 3) against the Rytm loader's own
telos.c and lib.c, built for the computer by tests/drive_telos_host.c and driven a request at a time:
the mods, the MODS page's folders (pointers, empty folders, a pointer of another name), /mods/active's
order and .store come back after every mod was switched off and deleted.

    python tests/test_telos_backup.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

from elekloader import telos_unit as T  # noqa: E402

AR2 = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-ar2')


class HarnessPort:
    """A port onto the harness: send() feeds a request, receive() ticks until its reply is out."""

    def __init__(self, exe, setup):
        self.p = subprocess.Popen(['stdbuf', '-oL', exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        self.pending = []
        for line in setup:
            self._cmd(line)

    def _cmd(self, line):
        self.p.stdin.write(line + '\n')
        self.p.stdin.write('cat ~sentinel\n')
        self.p.stdin.flush()
        out = []
        while True:
            got = self.p.stdout.readline()
            assert got, 'the harness ended'
            got = got.rstrip('\n')
            if got.endswith('CAT none'):         # the check stub's CHECK line runs on over ticks
                if got[:-8]:
                    out.append(got[:-8])
                return out
            out.append(got)

    def send(self, raw):
        self.pending += [o for o in self._cmd('sx ' + bytes(raw).hex()) if o.startswith('OUT ')]

    def receive(self, timeout):
        for _ in range(200):
            if self.pending:
                return bytes.fromhex(self.pending.pop(0).split()[1])
            self.pending += [o for o in self._cmd('tick 1') if o.startswith('OUT ')]
        return None

    def run(self, line):
        return self._cmd(line)

    def close(self):
        self.p.stdin.close()
        self.p.wait()
        self.p.stdout.close()


STORE = b'DLST' + bytes(range(200))

SETUP = ['file .lib/kick.elemod KICKBYTES', 'file .lib/snare.elemod SNAREBYTES!', 'file .lib/hat.elemod H',
         'file .lib/' + 'long' * 12 + '.elemod LONGNAME', 'file .lib/k2.elemod K2',
         'file drums/kick.elemod LIB:', 'file drums/kicks/909/kick.elemod LIB:', 'file snare.elemod LIB:',
         'file drums/alt.elemod LIB:k2.elemod', 'file perc/hat.elemod LIB:',
         'file perc/' + 'long' * 12 + '.elemod LIB:', 'dir empty/inner', 'file notes/readme.txt hi',
         'file active .lib/snare.elemod %08x|.lib/kick.elemod %08x|' % (zlib.crc32(b'SNAREBYTES!'),
                                                                      zlib.crc32(b'KICKBYTES')),
         'file .store OLDSTORE']


class BackupTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, 'drive_telos_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Wno-unused-function', '-DDL_HOST', '-DDL_PAYLOAD_SKIP',
                        '-o', cls.exe, os.path.join(HERE, 'drive_telos_host.c'), os.path.join(AR2, 'telos.c'),
                        os.path.join(AR2, 'lib.c')], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def test_clear_and_restore_gives_everything_back(self):
        port = HarnessPort(self.exe, SETUP)
        try:
            u = T.Unit(port, timeout=1.0)
            self.assertEqual(u.info()['protocol'], 3)
            b = T.backup(u)
            self.assertEqual(sorted(b['mods']), sorted(['kick.elemod', 'snare.elemod', 'hat.elemod', 'k2.elemod',
                                                         'long' * 12 + '.elemod']))
            self.assertEqual(b['active'], ['snare.elemod', 'kick.elemod'])
            self.assertIn(('P', 'drums/alt.elemod', 'k2.elemod'), b['tree'])
            self.assertIn(('D', 'empty/inner/', None), b['tree'])
            self.assertIn(('F', 'notes/readme.txt', 2), b['tree'])
            before = port.run('tree')[0]
            # the run's clear: every mod off, then deleted (the pointers go with them)
            for e in u.entries():
                if e['on']:
                    u.set(e['name'], False)
            for e in u.entries():
                u.remove(e['name'])
            self.assertEqual(u.entries(), [])
            b['store'] = STORE                       # the harness's ds_decode takes DLST...
            diffs = T.restore(u, b)
            self.assertEqual(diffs, [])
            after = port.run('tree')[0].split()
            want = [w for w in before.split() if not w.startswith(('.store', 'active'))]
            got = [w for w in after if not w.startswith(('.store', 'active', 'transfers'))]
            self.assertEqual(got, want)              # the same files and folders, byte for byte
            self.assertIn('.store.new=%d' % len(STORE), after)
            self.assertIn('.store=8', after)         # the old one until the next boot
            self.assertEqual([w for w in after if w.startswith('transfers/')], ['transfers/'])
            # the uploads' pointers unlinked; the folder they made stays (no RMDIR), empty
            self.assertEqual(u.read_file('.store.new'), STORE)
        finally:
            port.close()

    def test_an_older_loader_refuses_backup(self):
        class Old(T.Unit):
            def info(self):
                self.protocol = 2
                return {'protocol': 2, 'entries': 0, 'all': 0}
        with self.assertRaises(T.ModError):
            T.backup(Old(None))


if __name__ == '__main__':
    unittest.main()
