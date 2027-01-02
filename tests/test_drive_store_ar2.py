# SPDX-License-Identifier: GPL-2.0-or-later
"""drive-loader-ar2's own store (mods/drive-loader-ar2/store.c, 0.21) and the first boot's move off
ekFS (migrate.c), built for the computer and run over a card in RAM and a made-up ekFS
(tests/drive_store_ar2_host.c): files of every size written and read back, seeks, a failed write
and a cut directory write leaving the store as it was, a torn newer copy falling back to the
older, a failed read leaving the store unread, folders, batches, and the move: a failed copy or
store write leaving both sides as they were, every file moved byte for byte, ekFS DL_DIR deleted
only after, deletes that fail part way finished at a later boot, and no write outside
00608000..0a23e000.

    python tests/test_drive_store_ar2.py

Needs a C compiler (cc)."""
import os
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-ar2')


def run(*defs):
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'ar2store')
        subprocess.run(['cc', '-O1', '-Wall', '-Wno-format-truncation', '-DDL_HOST', *defs, '-I', SRC, '-o', exe,
                        os.path.join(HERE, 'drive_store_ar2_host.c'), os.path.join(SRC, 'store.c'),
                        os.path.join(SRC, 'migrate.c')], check=True)
        return subprocess.run([exe], capture_output=True, text=True)


def test_ar2_store():
    r = run()
    assert r.returncode == 0 and r.stdout.rstrip().endswith('PASSED'), r.stdout


def test_ar2_store_test_folder():
    """The same with the unit-run test folder (-DDL_TEST_DIR, `/~T MODS`)."""
    r = run('-DDL_TEST_DIR')
    assert r.returncode == 0 and r.stdout.rstrip().endswith('PASSED'), r.stdout


def test_ar2_ekfs_size():
    """ekfs.c's file size, which the move copies by: stock's size call given the File object."""
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'ar2ekfs')
        subprocess.run(['cc', '-O1', '-Wall', '-DDL_HOST', '-I', SRC, '-o', exe,
                        os.path.join(HERE, 'drive_ekfs_ar2_host.c'), os.path.join(SRC, 'ekfs.c')], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
    assert r.returncode == 0 and r.stdout.rstrip().endswith('PASSED'), r.stdout


if __name__ == '__main__':
    for t in (test_ar2_store, test_ar2_store_test_folder, test_ar2_ekfs_size):
        t()
        print('ok', t.__name__)
