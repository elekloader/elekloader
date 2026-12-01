# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""elekloader.portable: one std1 mod checked on every device (pytest, or run with python).

  ELEKLOADER_AR2_SYX   optional: the Analog Rytm MKII's 1.74 file
  ELEKLOADER_A4_SYX    optional: the Analog Four MKII's 1.56 file
Building needs the cross toolchain (m68k-linux-gnu-)."""
import json
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from elekloader import devices, portable          # noqa: E402


class Skip(Exception):
    pass


AR2 = os.environ.get('ELEKLOADER_AR2_SYX', '')
A4 = os.environ.get('ELEKLOADER_A4_SYX', '')


def test_the_copy_names_the_device_and_drops_what_names_another():
    dev = [d for d in devices.devices() if d.key == 'digitakt-mk1'][0]
    rel = list(dev.releases.values())[-1]
    mod = {'id': 'x', 'device': 'analog-rytm-mk2', 'os': '1.74', 'events': 'std1',
           'ports': {'1.75': {}}, 'resources': {'core': '0.17', 'names': ['settings:X']}}
    m = portable.for_device(mod, dev, rel)
    assert (m['device'], m['os']) == ('digitakt-mk1', rel.version)
    assert 'ports' not in m and m['resources'] == {'names': ['settings:X']}
    assert mod['device'] == 'analog-rytm-mk2' and mod['resources']['core'] == '0.17'   # the original stays


def test_a_mod_on_its_cores_own_events_is_not_checked_elsewhere():
    with tempfile.TemporaryDirectory() as tmp:
        with open(os.path.join(tmp, 'mod.json'), 'w') as fh:
            json.dump({'id': 'native', 'device': 'digitakt-mk1', 'os': '1.53', 'subscribe': []}, fh)
        mod, rows = portable.check(tmp, [])
        assert mod['id'] == 'native' and rows == []


def test_every_core_in_the_tree_is_found_by_its_device():
    tree = portable.tree_cores()
    for key in ('digitakt-mk1', 'digitone-mk1', 'analog-rytm-mk2', 'analog-four-mk2'):
        assert key in tree, sorted(tree)


def test_the_rytms_std_check_links_on_the_rytm_and_says_what_the_a4_lacks():
    """examples/std-check-ar2 is a std1 mod: on the Rytm it links with the tree's core-ar2; on the A4 it
    links too, or the row names the std1 events core-a4mk2's map lacks, each one the mod subscribes to."""
    if not (AR2 and os.path.exists(AR2)):
        raise Skip('missing ELEKLOADER_AR2_SYX')
    dev = [d for d in devices.devices() if d.key == 'analog-rytm-mk2'][0]
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', dev.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    paths = [AR2] + ([A4] if A4 and os.path.exists(A4) else [])
    src = os.path.join(ROOT, 'examples', 'std-check-ar2')
    mod, rows = portable.check(src, portable.stock_files(paths, []))
    subs = {s['event'] for s in mod['subscribe']}
    by = {r['device']: r for r in rows}
    assert by['analog-rytm-mk2']['result'] == 'ok', by['analog-rytm-mk2']
    if 'analog-four-mk2' in by:
        r = by['analog-four-mk2']
        assert r['result'] in ('ok', 'missing', 'refused'), r
        if r['result'] == 'missing':
            assert r['missing'] and set(r['missing']) <= subs, r


def test_std_hello_links_unchanged_on_the_rytm_and_the_a4():
    """examples/std-hello names nothing of one device: the same folder links on every device whose core maps
    its five events (the Rytm and the A4 here; the Digitakt and the Digitone once their cores map std1)."""
    if not (AR2 and os.path.exists(AR2) and A4 and os.path.exists(A4)):
        raise Skip('missing ELEKLOADER_AR2_SYX or ELEKLOADER_A4_SYX')
    dev = [d for d in devices.devices() if d.key == 'analog-rytm-mk2'][0]
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', dev.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    _mod, rows = portable.check(os.path.join(ROOT, 'examples', 'std-hello'), portable.stock_files([AR2, A4], []))
    assert [r['result'] for r in rows] == ['ok', 'ok'], rows


if __name__ == '__main__':
    import traceback
    ok = skipped = failed = 0
    for n in sorted(k for k in globals() if k.startswith('test_')):
        try:
            globals()[n]()
            print('ok      %s' % n)
            ok += 1
        except Skip as e:
            print('SKIP    %s (%s)' % (n, e))
            skipped += 1
        except Exception:
            print('FAIL    %s' % n)
            traceback.print_exc()
            failed += 1
    print('%d passed, %d failed, %d skipped' % (ok, failed, skipped))
    sys.exit(1 if failed else 0)
