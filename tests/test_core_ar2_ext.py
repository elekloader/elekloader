# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's extension (mods/core-ar2/ext.c, 0.28), built for the computer with tests/core_ar2_ext_host.c:
fields back after ticks, a save and a power cycle; a power cut at any write of a save, torn or not, reading
the new values, the old ones or defaults and never a mix; a torn tick write costing its own sector; a field
set while its sector is written; records grown or a scope added between builds; a generation's repack; stamps;
handles shared, held and foreign; loads and pastes read in runs, with and without the run calls; and
ext_geo_from's layout against store.ext_geometry. Twice: built as core-ar2 builds it (the Rytm), and as
core-a4mk2 builds its own copy (mods/core-a4mk2/ext.c), with its mod.json's cflags (6 tracks a pattern, an
11-bit sound handle, a pasted extension's new stamp).

    python tests/test_core_ar2_ext.py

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


def a4_cflags():
    with open(os.path.join(ROOT, 'mods', 'core-a4mk2', 'mod.json')) as f:
        return [c for c in json.load(f)['cflags'] if c.startswith('-D')]


# (device, core version, extra cflags, the core's folder: its ext.c and ext.h)
BUILDS = (('analog-rytm-mk2', '0.28', [], 'core-ar2'), ('analog-four-mk2', '0.14', a4_cflags(), 'core-a4mk2'))


def build(work, dev, flags, core='core-ar2'):
    exe = os.path.join(work, 'core_ar2_ext_host-' + dev)
    d = os.path.join(ROOT, 'mods', core)
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-I', d] + flags
                   + ['-o', exe, os.path.join(HERE, 'core_ar2_ext_host.c'), os.path.join(d, 'ext.c')], check=True)
    return exe


def geometry_cases():
    """lockfiles with extension fields of several widths: ext_geo_from must give store.ext_geometry's layout"""
    F = lambda m, s, sc, b: (m, s, sc, b)   # noqa: E731
    yield [F('a', 's', 'xsound', 32), F('a', 'k', 'xkit', 7)]
    yield [F('a', 's', 'xsound', 1), F('b', 't', 'xtrack', 20), F('b', 'p', 'xpattern', 9), F('b', 'j', 'xproject', 32),
           F('b', 'g', 'xglobal', 32)]
    yield [F('a', 'f%d' % i, 'xsound', 32) for i in range(31)] + [F('a', 'k%d' % i, 'xkit', 32) for i in range(250)] \
        + [F('a', 'p%d' % i, 'xpattern', 32) for i in range(192)] + [F('a', 't%d' % i, 'xtrack', 32) for i in range(24)]


def check_geometry(exe, dev, core):
    bad = 0
    for decls in geometry_cases():
        lock, _ = store.allocate(None, decls, dev, core)
        syms, _ = store.symbols(lock, dev)
        geo = store.ext_geometry(lock, dev)
        args = [str(syms[k]) for k in store.EXT_GEO_SYMS]
        out = subprocess.run([exe, 'geo'] + args, capture_output=True, text=True, check=True).stdout.split('\n')
        got = [tuple(int(v) for v in ln.split()) for ln in out[:6]]
        want = [(geo['record'][s], geo['count'][s], geo['at'][s]) for s in store.EXT_ORDER]
        if got != want or int(out[6]) != geo['sectors'] or int(out[7]) != geo['packed']:
            bad += 1
            print('FAIL geometry %s: got %s %s, want %s %s' % (decls[:2], got, out[6], want, geo['sectors']))
    if not bad:
        print('ok ext_geo_from gives store.ext_geometry\'s layout (%s)' % dev)
    return bad


def main():
    bad = 0
    with tempfile.TemporaryDirectory() as work:
        for dev, core, flags, cdir in BUILDS:
            print('-- %s (core %s)' % (dev, core))
            exe = build(work, dev, flags, cdir)
            r = subprocess.run([exe], capture_output=True, text=True)
            print(r.stdout, end='')
            bad += r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
            bad += check_geometry(exe, dev, core)
        print('%s' % ('all passed' if not bad else '%d failed' % bad))
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
