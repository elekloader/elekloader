# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's scene- and perf-scope fields (mods/core-ar2/scenekeep.c, 0.28), built for the computer with
tests/core_ar2_scenekeep_host.c: copy, paste and undo across kits, clear with undo, a stale clipboard record,
a refused paste, perf and scene fields apart, clear one and all, and the host's list write (option C).

    python tests/test_core_ar2_scenekeep.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_scenekeep_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_scenekeep_host.c')],
                       check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
    print(r.stdout, end='')
    fails = [ln for ln in r.stdout.splitlines() if not ln.startswith('ok ')]
    if r.returncode or fails:
        print('%d failed' % max(len(fails), 1))
        return 1
    print('%d passed' % len(r.stdout.splitlines()))
    return 0


if __name__ == '__main__':
    sys.exit(main())
