# SPDX-License-Identifier: GPL-2.0-or-later
"""smpl-machines 0.5: its list order and group resolution on the host (tests/smpl_groups_host.c, the
mod's smpl.c included whole), and, with a stock file (ELEKLOADER_AR2_SYX) and the cross compiler,
that core-ar2 0.34, smpl-machines 0.5, the Drive Loader and the examples that use them
(stockplay-check, groups-check, prompt-check) build and link in one build whose descriptor leaves
smpl-machines' tables open to +Drive machines, within the id pool's 30. A test whose tools or files
are missing is skipped, not passed."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
SYX = os.environ.get('ELEKLOADER_AR2_SYX', '')
CROSS = os.environ.get('ELEKLOADER_CROSS', 'm68k-linux-gnu-')


class Groups(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'needs a host C compiler')
    def test_list_order_and_groups(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, 'smpl_groups_host')
            subprocess.run(['cc', '-w', '-I', os.path.join(ROOT, 'elekloader', 'sdk', 'include'),
                            os.path.join(HERE, 'smpl_groups_host.c'), '-Wl,--unresolved-symbols=ignore-all',
                            '-o', exe], check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stdout)


class Revert(unittest.TestCase):
    """smpl-machines 0.10: NO in the machine list puts every knob back (tests/smpl_revert_host.c)."""

    @unittest.skipUnless(shutil.which('cc'), 'needs a host C compiler')
    def test_no_restores_the_knobs(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, 'smpl_revert_host')
            subprocess.run(['cc', '-w', '-I', os.path.join(ROOT, 'elekloader', 'sdk', 'include'),
                            os.path.join(HERE, 'smpl_revert_host.c'), '-Wl,--unresolved-symbols=ignore-all',
                            '-o', exe], check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stdout)


class Tempo(unittest.TestCase):
    """smpl-machines 0.8: the slot tempo table (tests/smpl_tempo_host.c), placed and not placed."""

    def _run(self, *flags):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, 'smpl_tempo_host')
            subprocess.run(['cc', '-w', '-O2', *flags, '-I', os.path.join(ROOT, 'elekloader', 'sdk', 'include'),
                            os.path.join(HERE, 'smpl_tempo_host.c'), '-Wl,--unresolved-symbols=ignore-all',
                            '-o', exe], check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stdout)

    @unittest.skipUnless(shutil.which('cc'), 'needs a host C compiler')
    def test_placed(self):
        self._run('-DPLACED')

    @unittest.skipUnless(shutil.which('cc') and sys.platform.startswith('linux'), 'needs a host C compiler and GNU ld')
    def test_not_placed(self):
        self._run('-no-pie', '-Wl,--defsym=smpl_tempo=0')

    def test_mod_json(self):
        import json
        with open(os.path.join(ROOT, 'mods', 'smpl-machines', 'mod.json')) as f:
            m = json.load(f)
        field = [f for f in m['storage'] if f['sym'] == 'smpl_tempo']
        self.assertEqual(field, [{'sym': 'smpl_tempo', 'scope': 'sample', 'bits': 16, 'on_request': True}])
        self.assertTrue({'smpl_slot_tempo', 'smpl_slot_tempo_set', 'smpl_tempo_kept'} <= set(m['exports']))
        self.assertEqual(m['collections']['smpl_tempo_watch'], 4)


class TempoPlacement(unittest.TestCase):
    """smpl-machines 0.8's own "storage", linked on the made-up Rytm of test_link_refusals: smpl_tempo is not
    placed, its symbol 0 and no core_sample_ids, without a requester; with one (TempoSlice's request) it is the
    project array of 127 sixteen-bit elements a sample-scope field lays out as, and core_sample_ids comes with it."""

    def test_placed_only_with_a_requester(self):
        import copy
        import json
        sys.path.insert(0, HERE)
        from test_link_refusals import Bench, keeper
        from elekloader import link
        with open(os.path.join(ROOT, 'mods', 'smpl-machines', 'mod.json')) as f:
            storage = json.load(f)['storage']
        with Bench('analog-rytm-mk2') as B:
            core = keeper(B)
            core['imports'] = core['imports'] + ['__ext_ram', '__xcold1', '__xcold2', 'core_sample_ids']
            core['collections']['core_ext_fields'] = {'entry': 12}
            core['sections']['.bss'] = {'align': 4, 'size': 8}
            smpl = B.other('smpl-machines', storage=storage)
            client = B.other('temposlice', storage_requests=['smpl-machines:smpl_tempo'])

            def build(*docs, lock=None):
                return link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in (core,) + docs], B.img, lock)
            alone = build(smpl)
            self.assertEqual(alone.map['smpl_tempo'], 0)
            syms = {f['sym'] for f in alone.store['fields']}
            self.assertIn('smpl_choice', syms)
            self.assertFalse({'smpl_tempo', 'core_sample_ids'} & syms, syms)
            asked = build(smpl, client, lock=alone.store)
            got = {f['sym']: (f['scope'], f.get('count'), f.get('bits')) for f in asked.store['fields']}
            self.assertEqual(got['smpl_tempo'], ('xproject', 127, 16), got)
            self.assertIn('core_sample_ids', got)
            self.assertNotEqual(asked.map['smpl_tempo'], 0)
            left = build(smpl, lock=asked.store)
            self.assertEqual(left.map['smpl_tempo'], 0)
            self.assertIn('smpl_tempo', [f['sym'] for f in left.store['freed']])
            back = build(smpl, client, lock=left.store)
            self.assertEqual(back.map['smpl_tempo'], asked.map['smpl_tempo'])


@unittest.skipUnless(SYX and os.path.exists(SYX) and shutil.which(CROSS + 'gcc'),
                     'needs ELEKLOADER_AR2_SYX (OS 1.74) and the m68k-linux-gnu toolchain')
class Stack(unittest.TestCase):
    def test_the_stack_links(self):
        from elekloader import desc, patch
        from elekloader.sdk import build as sdkbuild
        with tempfile.TemporaryDirectory() as tmp:
            mods = [sdkbuild.build(os.path.join(ROOT, d), SYX, os.path.join(tmp, os.path.basename(d)))[0]
                    for d in ('mods/core-ar2', 'mods/smpl-machines', 'mods/drive-loader-ar2',
                              'examples/stockplay-check-ar2', 'examples/groups-check-ar2',
                              'examples/prompt-check-ar2')]
            out, _man = patch.build(SYX, mods, version='T050', log=lambda *a: None)
            img = desc._main_image(out['syx'], 'analog-rytm-mk2')
            d = desc.decode(img, desc.find(img)[0])
        tables = {t['name']: t for t in d['tables']}
        names = {m['name'] for m in d['modules']}
        self.assertTrue({'core', 'smpl-machines', 'stockplay-check', 'groups-check'} <= names, names)
        for t in ('smpl_machines', 'smpl_groups', 'smpl_tempo_srcs', 'core_sound_rows', 'ev_sample_slot'):
            self.assertGreater(tables[t]['capacity'], tables[t]['count'], tables[t])
        self.assertLessEqual(tables['smpl_machines']['capacity'], 30)
        self.assertEqual(tables['core_sound_rows']['count'], 1)   # the SMPL MACH row, through core


if __name__ == '__main__':
    unittest.main()
