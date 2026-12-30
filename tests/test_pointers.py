# SPDX-License-Identifier: GPL-2.0-or-later
"""The Rytm's and the A4's functions that return a pointer to another mod give it in %d0 and %a0.

m68k-linux-gnu gcc reads a returned pointer from %a0; m68k-elf gcc reads it from %d0 and sets only %d0.
With core built by the second and a mod by the first, core_current_kit_item() gave the mod whatever
%a0 held, and what it kept in the kit was gone after a restart.

Every such function in the headers mods include is either in its owner's pointers.s with its argument
count (mods/core/pointers.inc), its C definition named NAME_in_d0 (pointers.h), or written in assembly
that sets both registers.

    python tests/test_pointers.py"""
import glob
import json
import os
import re

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
POINTER = re.compile(r'^(?:const |volatile |unsigned |struct )*\w+ \*+(\w+)\(([^;()]*)\);', re.M)
OWNERS = {'analog-rytm-mk2': (('core_', 'core-ar2'), ('smpl_', 'smpl-machines'), ('drive_', 'drive-loader-ar2')),
          'analog-four-mk2': (('core_', 'core-a4mk2'), ('drive_', 'drive-loader-a4mk2'))}


def read(path):
    with open(path, encoding='utf-8') as fh:
        return fh.read()


def in_d0_only(include, prefix, mod):
    """-> (the functions of `mod` that don't return in both registers, how many the headers declare)"""
    folder = os.path.join(ROOT, 'mods', mod)
    want = {}
    for path in glob.glob(os.path.join(ROOT, 'elekloader', 'sdk', 'include', include, '*.h')):
        for name, args in POINTER.findall(read(path)):
            if name.startswith(prefix):
                want[name] = 0 if args.strip() == 'void' else args.count(',') + 1
    sources = json.loads(read(os.path.join(folder, 'mod.json')))['sources']
    asm = {s: read(os.path.join(folder, s)) for s in sources if s.endswith('.s')}
    code = '\n'.join(read(os.path.join(folder, s)) for s in sources if s.endswith('.c'))
    both = {n: int(a) for n, a in re.findall(r'^\s+both\s+(\w+), (\d+)$', asm.get('pointers.s', ''), re.M)}
    missing = []
    for name, args in sorted(want.items()):
        by_hand = [m for t in asm.values() for m in re.findall(r'^%s:\n(.*?\brts\b)' % name, t, re.M | re.S)]
        label = code.find('PTR_IN_BOTH(%s);' % name)
        if by_hand:
            ok = re.search(r'movea\.l\s+%d0,\s*%a0\s+rts$', by_hand[0])   # a C one of the name wouldn't link
        else:
            ok = both.get(name) == args and 0 <= label < code.find('{', label)
        if not ok:
            missing.append(name)
    return missing, len(want)


def test_pointers_come_back_in_both_registers():
    bad = {}
    for include, owners in OWNERS.items():
        for prefix, mod in owners:
            missing, n = in_d0_only(include, prefix, mod)
            assert n, (mod, 'no pointer-returning function found in the headers')
            if missing:
                bad[mod] = missing
    assert not bad, 'returned in %%d0 alone: %s' % bad


def test_the_wrapper_sets_both():
    macro = read(os.path.join(ROOT, 'mods', 'core', 'pointers.inc'))
    assert re.search(r'jsr\s+\\name\\\(\)_in_d0\n.*movea\.l %d0,%a0\n\s+rts\n', macro, re.S)


if __name__ == '__main__':
    for t in (test_pointers_come_back_in_both_registers, test_the_wrapper_sets_both):
        t()
        print('ok', t.__name__)
