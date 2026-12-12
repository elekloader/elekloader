# SPDX-License-Identifier: GPL-2.0-or-later
"""core-a4mk2's cold blobs (mods/core-a4mk2/cold.c, 0.15), built for the computer with
tests/core_a4mk2_cold_host.c against its own ext.c and its mod.json's cflags: the overlay, saves into the
loaded slot and SAVE AS, pastes (also under the pasted project's new stamp), the boot's copy, the detach
before FORMAT +DRIVE, a power cut or a torn write at any write, a full pool and a failing device; and
cold_layout_from's layout against store.cold_geometry's symbols.

    python tests/test_core_a4mk2_cold.py

Needs a C compiler (cc)."""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CORE = os.path.join(ROOT, 'mods', 'core-a4mk2')
sys.path.insert(0, ROOT)
from elekloader import store  # noqa: E402


def cflags():
    with open(os.path.join(CORE, 'mod.json')) as f:
        return json.load(f).get('cflags', [])


def build(work):
    exe = os.path.join(work, 'core_a4mk2_cold_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-I', CORE] + cflags() +
                   ['-o', exe, os.path.join(HERE, 'core_a4mk2_cold_host.c'), os.path.join(CORE, 'cold.c'),
                    os.path.join(CORE, 'ext.c')], check=True)
    return exe


def check_room():
    """the linker's room for the A4's cold scopes is the area cold.h lays out"""
    with open(os.path.join(CORE, 'cold.h')) as f:
        h = f.read()
    def define(name):
        for line in h.splitlines():
            p = line.split()
            if p[:2] == ['#define', name]:
                return int(p[2])
        raise AssertionError(name)
    room = store.cold_spec('analog-four-mk2')['room']
    assert define('COLD_PAY') == store.COLD_PAYLOAD
    assert room['cproject'] == define('COLD_PSEC') * define('COLD_PAY') * 8, room
    assert room['cglobal'] == define('COLD_GSEC') * define('COLD_PAY') * 8, room
    assert store.cold_spec('analog-four-mk2', '0.14') is None


def test_core_a4mk2_cold():
    assert main() == 0


def main():
    check_room()
    with tempfile.TemporaryDirectory() as work:
        r = subprocess.run([build(work)], capture_output=True, text=True)
        print(r.stdout, end='')
        bad = r.stdout.count('FAIL') + (r.returncode != 0 and 'FAIL' not in r.stdout)
        print('all passed' if not bad else '%d failed' % bad)
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
