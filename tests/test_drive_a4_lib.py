# SPDX-License-Identifier: GPL-2.0-or-later
"""The hidden mod library on the A4 MKII (drive-loader-a4mk2 0.3, lib.c), drive-loader-ar2 0.14's over the
A4's own store (store.c): every mod
stored once in /mods/.lib, the folders holding pointers to it, /mods/active naming the entries. The
boot moves each mod file into the library (same-name files with the same bytes merge, others become
<name>-2, ... with their pointer keeping the original name), fixes active's lines and sweeps the entries
nothing names; a pointer's delete takes its entry with it once no pointer, no line of active and no
running mod holds it. tests/drive_a4_lib_host.c builds lib.c and store.c for the computer over a card
in RAM.

    python tests/test_drive_a4_lib.py

Needs a C compiler (cc)."""
import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
A4 = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-a4mk2')


class LibTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, 'drive_a4_lib_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Wno-format-truncation', '-DDL_HOST', '-o', cls.exe,
                        os.path.join(HERE, 'drive_a4_lib_host.c'), os.path.join(A4, 'lib.c'), os.path.join(A4, 'store.c')],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def run_(self, tree, *requests):
        r = subprocess.run([self.exe], capture_output=True, text=True, check=True,
                           input='\n'.join(list(tree) + ['--'] + list(requests)) + '\n')
        return r.stdout.splitlines()

    @staticmethod
    def files(line):
        """'TREE a=x b/ ...' -> {path: text} (folders left out)"""
        out = {}
        for item in line.split(' ')[1:]:
            if '=' in item:
                k, v = item.split('=', 1)
                out[k] = v
        return out

    def test_the_first_boot_moves_every_mod_into_the_library(self):
        tree = ['a.elemod=AAA', 'drums/a.elemod=AAA', 'drums/b.elemod=BBB', 'fx/a.elemod=OTHER',
                'fx/deep/c.elemod=CCC', 'notes.txt=n', 'active=drums/b.elemod 1|fx/a.elemod 2|a.elemod 3|']
        stats, tree_after, active = self.run_(tree, 'boot', 'tree', 'cat active')
        self.assertEqual(stats, 'STATS 3 1 1 0 0')                 # a, b, c moved; a merged; a-2 renamed
        got = self.files(tree_after)
        self.assertEqual({k: v for k, v in got.items() if k.startswith('.lib/')},
                         {'.lib/a.elemod': 'AAA', '.lib/b.elemod': 'BBB', '.lib/a-2.elemod': 'OTHER',
                          '.lib/c.elemod': 'CCC'})
        self.assertEqual(got['a.elemod'], 'LIB:')                   # the entry of its own name
        self.assertEqual(got['drums/a.elemod'], 'LIB:')
        self.assertEqual(got['fx/a.elemod'], 'LIB:a-2.elemod')      # the original name kept, naming a-2
        self.assertEqual(got['fx/deep/c.elemod'], 'LIB:')
        self.assertEqual(got['notes.txt'], 'n')                     # no .elemod: left alone
        self.assertEqual(active, 'CAT # names the library\'s entries|.lib/b.elemod 00000001|'
                                 '.lib/a-2.elemod 00000002|.lib/a.elemod 00000003|')

    def test_a_second_boot_changes_nothing(self):
        tree = ['a.elemod=AAA', 'fx/a.elemod=OTHER', 'active=a.elemod 3|']
        first, t1, again, t2 = self.run_(tree, 'boot', 'tree', 'boot', 'tree')
        self.assertEqual((first, again), ('STATS 1 0 1 0 0', 'STATS 0 0 0 0 0'))
        self.assertEqual(t2, t1)

    def test_an_update_waiting_goes_with_its_file(self):
        got = self.files(self.run_(['m/x.elemod=OLD', 'm/x.elemod.new=NEW', 'active=m/x.elemod 1|'], 'boot', 'tree')[1])
        self.assertEqual((got.get('.lib/x.elemod'), got.get('.lib/x.elemod.new')), ('OLD', 'NEW'))
        self.assertNotIn('m/x.elemod.new', got)

    def test_the_sweep_takes_entries_nothing_names(self):
        tree = ['.lib/', '.lib/kept.elemod=K', '.lib/chosen.elemod=C', '.lib/lost.elemod=L', '.lib/lost.elemod.new=N',
                'f/kept.elemod=LIB:', 'active=.lib/chosen.elemod 1|']
        stats, after = self.run_(tree, 'boot', 'tree')
        self.assertEqual(stats, 'STATS 0 0 0 1 0')
        got = self.files(after)
        self.assertIn('.lib/kept.elemod', got)
        self.assertIn('.lib/chosen.elemod', got)                   # no pointer, but in the build
        self.assertNotIn('.lib/lost.elemod', got)
        self.assertNotIn('.lib/lost.elemod.new', got)

    def test_an_empty_mods_folder_is_left_alone(self):
        self.assertEqual(self.run_([], 'boot', 'tree'), ['STATS 0 0 0 0 0', 'TREE'])

    def test_entries_and_links(self):
        tree = ['.lib/', '.lib/a.elemod=A', '.lib/a-2.elemod=B', 'x/a.elemod=LIB:', 'y/z.elemod=LIB:a.elemod',
                'y/a.elemod=LIB:a-2.elemod', 'loose.elemod=a mod not in the library yet', 'bad.elemod=LIB:../up.elemod']
        got = self.run_(tree, 'entry x/a.elemod', 'entry y/z.elemod', 'entry y/a.elemod', 'entry loose.elemod',
                        'entry bad.elemod', 'links .lib/a.elemod', 'links .lib/a-2.elemod', 'unlink .lib/a.elemod',
                        'tree')
        self.assertEqual(got[:8], ['ENTRY 1 .lib/a.elemod', 'ENTRY 1 .lib/a.elemod', 'ENTRY 1 .lib/a-2.elemod',
                                   'ENTRY 0 loose.elemod', 'ENTRY 0 bad.elemod', 'LINKS 2', 'LINKS 1', 'LINKS 2'])
        after = self.files(got[8])
        self.assertNotIn('x/a.elemod', after)
        self.assertNotIn('y/z.elemod', after)
        self.assertIn('y/a.elemod', after)

    def test_an_entry_goes_with_its_last_pointer_unless_chosen_or_in_use(self):
        tree = ['.lib/', '.lib/a.elemod=A', '.lib/b.elemod=B', '.lib/c.elemod=C', '.lib/d.elemod=D',
                '.lib/a.elemod.new=N', 'x/b.elemod=LIB:', 'active=.lib/c.elemod 1|']
        got = self.run_(tree, 'inuse .lib/d.elemod', 'release .lib/a.elemod', 'release .lib/b.elemod',
                        'release .lib/c.elemod', 'release .lib/d.elemod', 'tree')
        self.assertEqual(got[:4], ['RELEASE 1', 'RELEASE 0', 'RELEASE 0', 'RELEASE 0'])
        after = self.files(got[4])
        self.assertNotIn('.lib/a.elemod', after)
        self.assertNotIn('.lib/a.elemod.new', after)
        self.assertTrue({'.lib/b.elemod', '.lib/c.elemod', '.lib/d.elemod'} <= set(after))

    def test_an_active_naming_folder_paths_names_their_entries(self):
        tree = ['.lib/', '.lib/a.elemod=A', '.lib/a-2.elemod=B', 'x/a.elemod=LIB:', 'y/a.elemod=LIB:a-2.elemod',
                'active=# from a computer|x/a.elemod 1|y/a.elemod 2|.lib/a.elemod 3|gone.elemod 4|']
        got = self.run_(tree, 'fix', 'cat active')
        self.assertEqual(got[0], 'FIX 0')
        self.assertEqual(got[1],
                         "CAT # names the library's entries|.lib/a.elemod 00000001|.lib/a-2.elemod 00000002|"
                         'gone.elemod 00000004|')                   # one line an entry; a missing file kept


    def test_a_full_directory_leaves_the_file_where_it_was(self):
        """The A4's store holds DS_MAX entries (fs.h): a move with no room for its pointer goes back,
        so the sweep can't take a mod nothing would name."""
        tree = ['a.elemod=AAA', 'b.elemod=BBB', 'active=b.elemod 1|']
        stats, after, active = self.run_(tree, 'fill 1019', 'boot', 'tree', 'cat active')
        got = self.files(after)
        self.assertEqual(stats, 'STATS 0 0 0 0 2')                 # both failed, nothing lost
        self.assertEqual((got['a.elemod'], got['b.elemod']), ('AAA', 'BBB'))
        self.assertEqual(active, 'CAT b.elemod 1|')


if __name__ == '__main__':
    unittest.main()
