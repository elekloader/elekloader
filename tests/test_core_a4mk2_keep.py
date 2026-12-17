# SPDX-License-Identifier: GPL-2.0-or-later
"""core-a4mk2 0.14's step-scope fields (stepkeep.c), perf-scope fields (perfkeep.c) and the sound library's
records (libkeep.c), each built for the computer with its tests/core_a4mk2_*_host.c: step moves inside and
between tracks and patterns (copy, paste, clear and undo of tracks, pages and trigs, shift, page to page,
FREEZE TRACK), perf entries copied, pasted and cleared one or all and the host's write of one entry, and
library records kept by slot and checksum through a fake eMMC (rename, overwrite, torn writes, layouts,
the clipboard).

    python tests/test_core_a4mk2_keep.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
HOSTS = ('core_a4mk2_stepkeep_host', 'core_a4mk2_perfkeep_host', 'core_a4mk2_libkeep_host')


def run(work, name):
    exe = os.path.join(work, name)
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, name + '.c')], check=True)
    return subprocess.run([exe], capture_output=True, text=True)


def main():
    fails, n = 0, 0
    with tempfile.TemporaryDirectory() as work:
        for name in HOSTS:
            r = run(work, name)
            print(r.stdout, end='')
            lines = r.stdout.splitlines()
            n += sum(ln.startswith('ok ') for ln in lines)
            fails += max(sum(not ln.startswith('ok ') for ln in lines), 1 if r.returncode else 0)
    print('%d failed' % fails if fails else '%d passed' % n)
    return 1 if fails else 0


def test_core_a4mk2_keep():
    assert main() == 0


if __name__ == '__main__':
    sys.exit(main())
