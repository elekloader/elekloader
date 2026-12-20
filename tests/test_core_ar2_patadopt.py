# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2 0.38's pattern calls (mods/core-ar2/patadopt.c), built for the computer with
tests/core_ar2_patadopt_host.c: core_pattern_locks_map moves a track's stock p-locks and their
fine parts by a permutation, only for the pattern being handed over, and refuses a map that is not
one; core_pattern_sound reads the pattern's kit.

    python tests/test_core_ar2_patadopt.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'mods', 'core-ar2', 'patadopt.c')


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_patadopt_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-DCORE_HOST', '-o', exe,
                        os.path.join(HERE, 'core_ar2_patadopt_host.c'), SRC], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        return 0 if r.returncode == 0 and r.stdout.strip().endswith('ok') else 1


if __name__ == '__main__':
    sys.exit(main())
