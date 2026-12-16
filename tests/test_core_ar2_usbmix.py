# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's USB return level (0.35): the calls (mods/core-ar2/usbmix.c), built for the computer with
tests/core_ar2_usbmix_host.c against a made-up instruction: the hold's rules and the held coefficient
against a 64-bit product; and the site (usbmix.s, mod.json): one jsr over the two stores after the
return mixer's coefficient load, whose stub uses no EMAC register, makes the two stores 4 bytes up
and changes only %d6 besides them.

    python tests/test_core_ar2_usbmix.py

Needs a C compiler (cc). The site's stock bytes are checked with the stock file in
tests/test_rytm_mk2.py (test_core_ar2_usb_mix)."""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CORE = os.path.join(ROOT, 'mods', 'core-ar2')
INC = os.path.join(ROOT, 'elekloader', 'sdk', 'include')


def check_site():
    with open(os.path.join(CORE, 'mod.json'), encoding='utf-8') as fh:
        j = json.load(fh)
    assert tuple(int(x) for x in j['version'].split('.')) >= (0, 35)
    assert 'usbmix.c' in j['sources'] and 'usbmix.s' in j['sources']
    sites = [x for x in j['sites'] if x.get('target') == 'core_usb_mix_site']
    assert sites == [{'addr': '0x4010edb4', 'len': 8,
                      'stock_sha256': 'd1a8de9fa79472041a6818065d4c2d849043e28e839e6781d9192b3d0a8bf6b7',
                      'op': 'jsr', 'target': 'core_usb_mix_site'}], sites
    with open(os.path.join(CORE, 'usbmix.s'), encoding='utf-8') as fh:
        asm = fh.read()
    stub = asm.split('\ncore_usb_mix_site:', 1)[1]
    code = [ln.split('|')[0].split() for ln in stub.splitlines() if ln.split('|')[0].strip()]
    code = [c[1:] if c[0].endswith(':') else c for c in code]
    code = [c for c in code if c]
    ops = [c[0] for c in code]
    assert not any(o.startswith(('mac', 'msac', 'movclr')) or '%acc' in ' '.join(c) for o, c in zip(ops, code)), ops
    dests = [c[-1].split(',')[-1] for c in code if c[0] in ('move.l',)]
    assert dests == ['0x54(%sp)', '0x50(%sp)', '%d6'], dests
    assert code[0] == ['move.l', '%a0,', '0x54(%sp)'] and code[1] == ['move.l', '%a1,', '0x50(%sp)'], code
    assert ops[-1] == 'rts'
    with open(os.path.join(CORE, 'usbmix.c'), encoding='utf-8') as fh:
        assert '0x4010edae' in fh.read()


def run_host():
    with tempfile.TemporaryDirectory() as work:
        exe = os.path.join(work, 'usbmix_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-I', INC, '-o', exe,
                        os.path.join(HERE, 'core_ar2_usbmix_host.c')], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        return r.returncode


def test_core_ar2_usbmix():
    check_site()
    assert run_host() == 0


def main():
    check_site()
    print('ok site')
    return run_host()


if __name__ == '__main__':
    sys.exit(main())
