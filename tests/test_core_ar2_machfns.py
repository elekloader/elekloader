# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's machine texts and faces (mods/core-ar2/machfns.c), built for the computer with
tests/core_ar2_machfns_host.c: a stock record id is the knob of the machine filling its
slot (owner and sound index), and an entry with CORE_MACHINE_FNS answers its text and face by knob;
one without the flag, or without fns, answers neither.

    python tests/test_core_ar2_machfns.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'mods', 'core-ar2', 'machfns.c')


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_machfns_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-I', os.path.join(ROOT, 'elekloader', 'sdk', 'include'), '-o', exe,
                        os.path.join(HERE, 'core_ar2_machfns_host.c'), SRC], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        return 0 if r.returncode == 0 and r.stdout.strip().endswith('ok') else 1


if __name__ == '__main__':
    sys.exit(main())
