# SPDX-License-Identifier: GPL-2.0-or-later
"""core-a4mk2's USB input gain (0.16): the calls (mods/core-a4mk2/usbin.c), built for the computer with
tests/core_a4mk2_usbin_host.c against a made-up table: the hold's rules as core-ar2's, the fine factor's
scaling and its limits; and the site (usbin.s, mod.json): one jsr at the USB mix's table load whose stub
uses no EMAC and changes only %a0.

    python tests/test_core_a4mk2_usbin.py

Needs a C compiler (cc). The site's stock bytes are checked with the stock file in
tests/test_analog_four_mk2.py (every site of core-a4mk2)."""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CORE = os.path.join(ROOT, 'mods', 'core-a4mk2')
INC = os.path.join(ROOT, 'elekloader', 'sdk', 'include')


def check_site():
    with open(os.path.join(CORE, 'mod.json'), encoding='utf-8') as fh:
        j = json.load(fh)
    assert j['version'] >= '0.16'
    assert 'usbin.c' in j['sources'] and 'usbin.s' in j['sources']
    sites = [x for x in j['sites'] if x.get('target') == 'core_usb_in_site']
    assert sites == [{'addr': '0x400fed40', 'len': 6,
                      'stock_sha256': '1b1043705bda3ff6d4266eaa1c122349cb40b969b4d08370ba810881596b1d16',
                      'op': 'jsr', 'target': 'core_usb_in_site'}], sites
    with open(os.path.join(CORE, 'usbin.s'), encoding='utf-8') as fh:
        asm = fh.read()
    stub = asm.split('\ncore_usb_in_site:', 1)[1]
    code = [ln.split('|')[0].split() for ln in stub.splitlines() if ln.split('|')[0].strip()]
    ops = [c[0] for c in code if not c[0].endswith(':')] + [c[1] for c in code if c[0].endswith(':') and len(c) > 1]
    assert not any(o.startswith(('mac', 'msac', 'mov.l %acc', 'movclr')) for o in ops), ops
    dests = [c[-1].split(',')[-1] for c in code if c[0] not in ('rts', 'beq.s', 'tst.l') and not c[0].endswith(':')]
    dests += [c[-1].split(',')[-1] for c in code if c[0].endswith(':') and len(c) > 1 and c[1] == 'lea']
    assert set(dests) == {'%a0'}, dests
    assert 'USB_IN_TABLE, 0x401b3f28' in asm


def run_host():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'usbin_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-I', INC, '-o', exe,
                        os.path.join(HERE, 'core_a4mk2_usbin_host.c'), '-lm'], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        return r.returncode


def test_core_a4mk2_usbin():
    check_site()
    assert run_host() == 0


def main():
    check_site()
    print('ok site')
    return run_host()


if __name__ == '__main__':
    sys.exit(main())
