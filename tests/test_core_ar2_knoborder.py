# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's SRC page knob order (mods/core-ar2/knoborder.c), built for the computer with
tests/core_ar2_knoborder_host.c: an entry whose A..G show indices 10..16 in a hidden machine's
order (as 40, 41 and 42 do), or in a TEST machine's, is written as 10..16 on A..G and LEV on H;
a slot with fewer records, or an entry with an index twice, gets the entry's empty value where
an index has no record.

    python tests/test_core_ar2_knoborder.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'mods', 'core-ar2', 'knoborder.c')


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_knoborder_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe,
                        os.path.join(HERE, 'core_ar2_knoborder_host.c'), SRC], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        return 0 if r.returncode == 0 and r.stdout.strip().endswith('ok') else 1


if __name__ == '__main__':
    sys.exit(main())
