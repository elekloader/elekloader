# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""voices-ar2's machine list sections (mods/voices-ar2/sections.c, from Modwerk's Rytm base), built for
the computer with a stand-in for stock's section table (tests/voices_ar2_sections_host.c): a hidden slot's
section from mw_machine_sections, the first entry for a slot, an unoffered section as 0, and the SY order
the two comparators keep (stock's three SY machines, then any mod's).

    python tests/test_voices_ar2_host.py

Needs a C compiler (cc, or CC); skipped without one."""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'voices_ar2_sections_host.c')


class Skip(Exception):
    pass


def test_sections_host():
    cc = os.environ.get('CC') or shutil.which('cc') or shutil.which('gcc')
    if not cc:
        raise Skip('no C compiler (cc)')
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, 'sections')
        subprocess.run([cc, '-std=c99', '-Wall', '-Werror', '-O1', '-o', exe, SRC], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        assert r.returncode == 0, r.stdout + r.stderr
        assert r.stdout.count('ok  ') == 15, r.stdout


if __name__ == '__main__':
    try:
        test_sections_host()
        print('1 passed')
    except Skip as e:
        print('SKIP    test_sections_host (%s)' % e)
