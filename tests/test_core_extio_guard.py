# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's and core-a4mk2's extension across the per-project guard (extio.c's core_ext_finish and
core_ext_unguard, store.c's core_store_guard; core-ar2 0.36, core-a4mk2 0.17), built for the computer with
tests/core_extio_guard_host.c: a guarded load keeps no extension, and lifting the guard starts it as the load would
have unguarded, so extension fields take writes again; a live extension keeps its records; a lift with the slot's
stamp loads its saved records.

    python tests/test_core_extio_guard.py

Needs a C compiler (cc) for x86-64 Linux: the harness maps the firmware's addresses (0x40000000.., 0xfc070000) and
is built non-PIE. Elsewhere it is skipped."""
import json
import os
import platform
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SYMS = ('__xsz1', '__xszg', '__xszp', '__xsz3', '__xgen1', '__xgen2', '__xcold1', '__xcold2')


def build(work, core, extra):
    d = os.path.join(ROOT, 'mods', core)
    with open(os.path.join(d, 'mod.json')) as f:
        defs = [c for c in json.load(f).get('cflags', []) if c.startswith('-D')]
    exe = os.path.join(work, core + '_extio_guard_host')
    subprocess.run(['cc', '-O1', '-no-pie', '-Wall', '-Werror', '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast',
                    '-Wno-unused-function', '-Wno-parentheses', '-DCORE_HOST'] + extra + defs
                   + ['-I' + d, '-Wl,' + ','.join('--defsym=%s=0' % s for s in SYMS), '-o', exe,
                      os.path.join(HERE, 'core_extio_guard_host.c'), os.path.join(d, 'ext.c'), os.path.join(d, 'cold.c')],
                   check=True)
    return exe


def main():
    if platform.system() != 'Linux' or platform.machine() not in ('x86_64', 'AMD64'):
        print('skipped: needs x86-64 Linux')
        return 0
    bad = 0
    with tempfile.TemporaryDirectory() as work:
        for core, extra in (('core-ar2', []), ('core-a4mk2', ['-DCORE_A4'])):
            out = subprocess.run([build(work, core, extra)], capture_output=True, text=True)
            for line in out.stdout.splitlines():
                print('%s: %s' % (core, line))
            if out.returncode or 'FAIL' in out.stdout or 'ok lock-balanced' not in out.stdout:
                bad += 1
    print('FAILED' if bad else 'all passed')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
