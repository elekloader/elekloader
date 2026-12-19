# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's extension (mods/core-ar2/ext.c, 0.28), built for the computer with tests/core_ar2_ext_host.c:
fields back after ticks, a save and a power cycle; a power cut at any write of a save, torn or not, reading
the new values, the old ones or defaults and never a mix; a torn tick write costing its own sector; a field
set while its sector is written; records grown or a scope added between builds; a generation's repack; stamps;
handles shared, held and foreign; (0.37) handles with no field, the header sector alone; loads and pastes read in runs, with and without the run calls; and
ext_geo_from's layout against store.ext_geometry. And the cold blobs
(mods/core-ar2/cold.c, 0.29) with tests/core_ar2_cold_host.c: the overlay, saves, SAVE AS, pastes, the boot's
carry, and a power cut at any write of each, torn or not. And the sample scope (mods/core-ar2/slots.c, 0.30) with
tests/core_ar2_slots_host.c: identities taken, a changed slot's fields cleared and no other's.

    python tests/test_core_ar2_ext.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
from elekloader import store  # noqa: E402

SRC = os.path.join(ROOT, 'mods', 'core-ar2', 'ext.c')
DEV = 'analog-rytm-mk2'


def build(work):
    exe = os.path.join(work, 'core_ar2_ext_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_ext_host.c'), SRC],
                   check=True)
    return exe


def build_cold(work):
    exe = os.path.join(work, 'core_ar2_cold_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_cold_host.c'),
                    os.path.join(ROOT, 'mods', 'core-ar2', 'cold.c'), SRC], check=True)
    return exe


def build_slots(work):
    exe = os.path.join(work, 'core_ar2_slots_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_slots_host.c')], check=True)
    return exe


def geometry_cases():
    """lockfiles with extension fields of several widths: ext_geo_from must give store.ext_geometry's layout"""
    F = lambda m, s, sc, b: (m, s, sc, b)   # noqa: E731
    yield [F('a', 's', 'xsound', 32), F('a', 'k', 'xkit', 7)]
    yield [F('a', 's', 'xsound', 1), F('b', 't', 'xtrack', 20), F('b', 'p', 'xpattern', 9), F('b', 'j', 'xproject', 32),
           F('b', 'g', 'xglobal', 32)]
    yield [F('a', 'f%d' % i, 'xsound', 32) for i in range(31)] + [F('a', 'k%d' % i, 'xkit', 32) for i in range(250)] \
        + [F('a', 'p%d' % i, 'xpattern', 32) for i in range(192)] + [F('a', 't%d' % i, 'xtrack', 32) for i in range(24)]


def check_geometry(exe):
    bad = 0
    for decls in geometry_cases():
        lock, _ = store.allocate(None, decls, DEV, '0.28')
        syms, _ = store.symbols(lock, DEV)
        geo = store.ext_geometry(lock, DEV)
        args = [str(syms[k]) for k in store.EXT_GEO_SYMS]
        out = subprocess.run([exe, 'geo'] + args, capture_output=True, text=True, check=True).stdout.split('\n')
        got = [tuple(int(v) for v in ln.split()) for ln in out[:6]]
        want = [(geo['record'][s], geo['count'][s], geo['at'][s]) for s in store.EXT_ORDER]
        if got != want or int(out[6]) != geo['sectors'] or int(out[7]) != geo['packed']:
            bad += 1
            print('FAIL geometry %s: got %s %s, want %s %s' % (decls[:2], got, out[6], want, geo['sectors']))
    if not bad:
        print('ok ext_geo_from gives store.ext_geometry\'s layout')
    return bad


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = build(work)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        bad = r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        bad += check_geometry(exe)
        r = subprocess.run([build_cold(work)], capture_output=True, text=True)
        print(r.stdout, end='')
        bad += r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        r = subprocess.run([build_slots(work)], capture_output=True, text=True)
        print(r.stdout, end='')
        bad += r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        print('%s' % ('all passed' if not bad else '%d failed' % bad))
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
