# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's per-step fields (mods/core-ar2/stepx.c), built for the computer with tests/core_ar2_stepx_host.c:
a step's snapshot taken from and given to a track record for fields of 1 to 63 bits; the side store's put,
get, drop and copy against a memmove of step records, apart and overlapping; a full store dropping and counting.

    python tests/test_core_ar2_stepx.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CORE = os.path.join(ROOT, 'mods', 'core-ar2')


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_stepx_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_stepx_host.c'),
                        os.path.join(CORE, 'stepx.c'), os.path.join(CORE, 'ext.c')], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        bad = r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        print('all passed' if not bad else '%d failed' % bad)
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
