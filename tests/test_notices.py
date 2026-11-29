# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""Every core source, SDK header and kit source names its licence, its authors and elekloader at the top
(NOTICE, "The cores"; docs/CORES.md, "Using the cores in another project"). Needs no firmware (pytest, or
run with python)."""
import glob
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCES = ('.s', '.c', '.h', '.inc', '.py', '.ts')


def files():
    out = []
    for d in glob.glob(os.path.join(ROOT, 'mods', 'core')) + glob.glob(os.path.join(ROOT, 'mods', 'core-*')):
        out += [os.path.join(d, f) for f in os.listdir(d) if f.endswith(SOURCES)]
    for d in ('elekloader/sdk/include', 'js/src'):
        out += [f for f in glob.glob(os.path.join(ROOT, d, '**', '*'), recursive=True)
                if os.path.isfile(f) and f.endswith(SOURCES)]
    return sorted(out)


def problems():
    bad = []
    for f in files():
        with open(f, encoding='utf-8') as fh:
            head = [fh.readline() for _ in range(5)]
        rel = os.path.relpath(f, ROOT)
        if 'SPDX-License-Identifier:' not in head[0]:
            bad.append(rel + ': the first line is not its SPDX-License-Identifier')
        if not any('Copyright (C)' in line for line in head[:3]):
            bad.append(rel + ': no "Copyright (C) <year> <authors> and the elekloader contributors." line')
        if not any('Part of elekloader, https://github.com/elekloader/elekloader' in line for line in head[:4]):
            bad.append(rel + ': no "Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE)." line')
    return bad


def test_notices():
    assert len(files()) > 250
    bad = problems()
    assert not bad, 'missing file notices (copy the three lines from mods/core/core.s):\n' + '\n'.join(bad)


if __name__ == '__main__':
    test_notices()
    print('ok: %d files carry their notices' % len(files()))
