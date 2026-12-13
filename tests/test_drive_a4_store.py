# SPDX-License-Identifier: GPL-2.0-or-later
"""drive-loader-a4mk2's own store (mods/drive-loader-a4mk2/store.c), built for the computer and run
over a card in RAM (tests/drive_a4_store_host.c): files of every size written and read back in odd
chunks, a failed write and a cut directory write leaving the store as it was, a torn newer copy
falling back to the older, folders three deep, moves of files and folders, the route's reservations
and commits, runs that never share a sector, TELOS's FORMAT, and no write outside 0x3000..0x7a000;
and FORMAT +DRIVE leaving the store alone (0.5: no ev_drive_format handler).

    python tests/test_drive_a4_store.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-a4mk2')


def run(*defs):
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'a4store')
        subprocess.run(['cc', '-O1', '-Wall', '-Wno-format-truncation', '-DDL_HOST', *defs, '-I', SRC, '-o', exe,
                        os.path.join(HERE, 'drive_a4_store_host.c'), os.path.join(SRC, 'store.c')], check=True)
        return subprocess.run([exe], capture_output=True, text=True)


def test_a4_store():
    r = run()
    assert r.returncode == 0 and r.stdout.rstrip().endswith('PASSED'), r.stdout


def test_a4_store_test_folder():
    """The same with the unit-run test folder (-DDL_TEST_DIR, `/~T MODS`)."""
    r = run('-DDL_TEST_DIR')
    assert r.returncode == 0 and r.stdout.rstrip().endswith('PASSED'), r.stdout


def test_drive_format_keeps_the_store():
    """FORMAT +DRIVE leaves the store alone (decided 2026-12-09): the loader takes no ev_drive_format,
    and no call empties the store but TELOS's FORMAT (ds_clear)."""
    import json
    with open(os.path.join(SRC, 'mod.json')) as f:
        mod = json.load(f)
    assert 'ev_drive_format' not in [s['event'] for s in mod.get('subscribe', [])]
    for name in os.listdir(SRC):
        if name.endswith(('.c', '.h')):
            with open(os.path.join(SRC, name)) as f:
                assert 'ds_format' not in f.read(), name


# drive-loader-ar2's files the A4 loader carries unchanged (decided 2026-11-14: a separate mod, no
# shared source; later Rytm fixes are ported by hand). A difference here is a fix to port, or a
# change to make on purpose: then take the file off this list. dstore.c, dstore.h and dlink.c left it
# for the A4's lock codes per track kind and its CV track (tests/test_drive_a4_dstore_host.py); park.c
# and park.h for the store's format 2 (tests/test_drive_a4_park.py); names.inc for /mods/.units
# (drive-loader-ar2 0.15's, shared with the A4 loader).
SAME_AS_RYTM = ('json.c', 'json.h', 'sha256.c')


def test_portable_files_are_the_rytms():
    rytm = os.path.join(os.path.dirname(SRC), 'drive-loader-ar2')
    for name in SAME_AS_RYTM:
        with open(os.path.join(SRC, name), 'rb') as a, open(os.path.join(rytm, name), 'rb') as b:
            assert a.read() == b.read(), name


if __name__ == '__main__':
    for t in (test_a4_store, test_a4_store_test_folder, test_drive_format_keeps_the_store,
              test_portable_files_are_the_rytms):
        t()
        print('ok', t.__name__)
