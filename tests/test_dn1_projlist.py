# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""core-dn1 5.5's project data list (mods/core-dn1/projlist.c), built and run on the host: no stock image or
cross toolchain needed, only a C compiler (skips without one)."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class ProjList(unittest.TestCase):
    def test_shared_list(self):
        cc = shutil.which('cc') or shutil.which('gcc')
        if not cc:
            raise unittest.SkipTest('no host C compiler')
        with tempfile.TemporaryDirectory() as tmp:
            exe = str(Path(tmp) / 'projlist')
            subprocess.run([cc, '-std=c99', '-Wall', '-Wextra', '-Werror',
                            str(Path(__file__).with_suffix('.c')), '-o', exe], check=True)
            subprocess.run([exe], check=True)


if __name__ == '__main__':
    unittest.main()
