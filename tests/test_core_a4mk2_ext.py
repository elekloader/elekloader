# SPDX-License-Identifier: GPL-2.0-or-later
"""core-a4mk2's extension (mods/core-a4mk2/ext.c, 0.14, its own copy of core-ar2 0.28's), built for the computer
with tests/core_a4mk2_ext_host.c and core-a4mk2's mod.json cflags (6 tracks a pattern, an 11-bit sound handle, a
pasted extension's new stamp): the same scenarios as tests/test_core_ar2_ext.py runs on the Rytm's, the restamp
of a pasted extension, and ext_geo_from's layout against store.ext_geometry for the A4.

    python tests/test_core_a4mk2_ext.py

Needs a C compiler (cc)."""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
from elekloader import store  # noqa: E402

CORE = os.path.join(ROOT, 'mods', 'core-a4mk2')
DEV = 'analog-four-mk2'


def cflags():
    with open(os.path.join(CORE, 'mod.json')) as f:
        return [c for c in json.load(f)['cflags'] if c.startswith('-D')]


def build(work):
    exe = os.path.join(work, 'core_a4mk2_ext_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror'] + cflags()
                   + ['-o', exe, os.path.join(HERE, 'core_a4mk2_ext_host.c'), os.path.join(CORE, 'ext.c')], check=True)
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
        lock, _ = store.allocate(None, decls, DEV, '0.14')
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
        print('ok ext_geo_from gives store.ext_geometry\'s layout (%s)' % DEV)
    return bad


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = build(work)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        bad = r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        bad += check_geometry(exe)
        print('%s' % ('all passed' if not bad else '%d failed' % bad))
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
