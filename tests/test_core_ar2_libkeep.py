# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2 0.30's sound library records (libkeep.c), built for the computer with
tests/core_ar2_libkeep_host.c: records kept by slot and checksum through a fake eMMC (rename, tags,
overwrite, torn writes, layouts, the host's swap, copy and paste, delete).

    python tests/test_core_ar2_libkeep.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'core_ar2_libkeep_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe,
                        os.path.join(HERE, 'core_ar2_libkeep_host.c')], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
    print(r.stdout, end='')
    lines = r.stdout.splitlines()
    fails = max(sum(not ln.startswith('ok ') for ln in lines), 1 if r.returncode else 0)
    print('%d failed' % fails if fails else '%d passed' % len(lines))
    return 1 if fails else 0


def test_core_ar2_libkeep():
    assert main() == 0


if __name__ == '__main__':
    sys.exit(main())
