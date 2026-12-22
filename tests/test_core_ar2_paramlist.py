# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's scene and performance lists by track (mods/core-ar2/paramlist.h, 0.42), built for the computer with
tests/core_ar2_paramlist_host.c: random lists give every track and code the value the search of the whole list gives.

    python tests/test_core_ar2_paramlist.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'mods', 'core-ar2')


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_paramlist_host')
        subprocess.run(['cc', '-O2', '-Wall', '-Werror', '-I', SRC, '-o', exe,
                        os.path.join(HERE, 'core_ar2_paramlist_host.c')], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.strip())
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
