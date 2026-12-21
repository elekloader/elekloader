# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina, Iced-Cream and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""core-ar2's machine list categories (mods/core-ar2/machcat.c, 0.39), built for the computer with
stand-ins for stock's category table and the machine table's home bytes
(tests/core_ar2_machcat_host.c): a hidden slot's category from core_machine_sections' tables, the first
entry for a slot, an unoffered entry and a slot with none by the home rule (-1: category 15), and the SY
order the two comparators keep (stock's three SY machines, then any mod's).

    python tests/test_core_ar2_machcat_host.py

Needs a C compiler (cc, or CC); skipped without one."""
import os
import shutil
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'core_ar2_machcat_host.c')
INC = os.path.join(HERE, '..', 'elekloader', 'sdk', 'include')


class Skip(Exception):
    pass


def test_machcat_host():
    cc = os.environ.get('CC') or shutil.which('cc') or shutil.which('gcc')
    if not cc:
        raise Skip('no C compiler (cc)')
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, 'machcat')
        subprocess.run([cc, '-std=c99', '-Wall', '-Werror', '-O1', '-I', INC, '-o', exe, SRC], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout, end='')
        assert r.returncode == 0, r.stdout + r.stderr
        assert r.stdout.count('ok  ') == 21, r.stdout


if __name__ == '__main__':
    try:
        test_machcat_host()
        print('1 passed')
    except Skip as e:
        print('SKIP    test_machcat_host (%s)' % e)
