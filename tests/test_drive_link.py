# SPDX-License-Identifier: GPL-2.0-or-later
"""The Drive Loader's boot linker (mods/drive-loader-ar2/dlink.c), built for the computer and run
on a made-up Analog Rytm MKII build with a build descriptor: what it links, where, the tables it
rewrites, and each refusal.

    python tests/test_drive_link.py

Needs a C compiler (cc). The byte-for-byte comparison with `elekloader link --device-layout`
is in the emulator gate; this checks the loader's own rules on known inputs."""
import dataclasses
import json
import os
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from elekloader import desc, drive, link                         # noqa: E402
from test_link_refusals import Bench                             # noqa: E402

SRC = os.path.join(os.path.dirname(HERE), 'mods', 'drive-loader-ar2')
AREA = None                              # the build's +Drive area start, from its descriptor


def build_host(work):
    exe = os.path.join(work, 'drive_link_host')
    subprocess.run(['cc', '-O1', '-Wall', '-DDL_HOST', '-I' + SRC, '-o', exe, os.path.join(HERE, 'drive_link_host.c'),
                    os.path.join(SRC, 'dlink.c'), os.path.join(SRC, 'json.c'),
                    os.path.join(SRC, 'dstore.c'), os.path.join(SRC, 'sha256.c'),
                    os.path.join(SRC, 'skip.c')], check=True)   # payload skip (drive-loader 0.8)
    return exe


class Flashed:
    """A flashed build: core (tables ev_x, ev_y with one spare, ev_z with none and closed),
    the loader stub (imports core_desc) and a flashed mod `flm` on ev_x."""

    def __init__(self, B, orders=(50, 50), flm_sites=None):
        self.B = B
        core = B.core(version='0.11',
                      collections={'ev_x': {'entry': 4}, 'ev_y': {'entry': 4, 'spare': 1},
                                   'core_lock_codes': {'entry': 8}},
                      symbols={'core_fn': ['.boot', 0], 'core_zero': ['.boot', 0]},
                      exports=['core_fn', 'core_zero'])
        loader = {'elemod': 2, 'id': 'drive-loader', 'version': '0.1', 'target': B.target,
                  'requires': ['core'],
                  'sections': {'.run': {'align': 4, 'len': 4, 'parts': [['hex', '4e754e75']]}},
                  'symbols': {'dl_fn': ['.run', 0], 'drive_abs16': ['abs', 1]},   # abs16 (drive-loader 0.9)
                  'exports': ['dl_fn', 'drive_abs16'], 'imports': ['core_desc'],
                  'relocs': [[".run", 0, "abs32", "sym:core_desc", 0]],
                  'resources': {'names': ['settings:MODS']}}
        loader['sections']['.run'] = {'align': 4, 'len': 8, 'parts': [['hex', '0000000000000000']]}
        flm = B.mod('flm', exports=['fn_flm'],
                    contribute=[{'to': 'ev_x', 'order': orders[0], 'data': '00000000',
                                 'relocs': [[0, 'abs32', 'sym:fn_flm', 0]]},
                                {'to': 'ev_y', 'order': orders[1], 'data': '00000000',
                                 'relocs': [[0, 'abs32', 'sym:fn_flm', 0]]}])
        if flm_sites:
            flm['sites'] = flm_sites
        self.docs = [core, loader, flm]
        out = link.link([link.Mod2(d, d['id']) for d in self.docs], B.img)
        self.out = out
        dev = B.dev
        ddr_base, run_end = out.layout['ddr']
        run_load = out.layout['run_load']
        o = run_load - dev.main_load
        self.ram_base = ddr_base
        self.ram = bytearray(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']
        self.d = desc.decode(self.ram, self.desc_at - ddr_base)
        self.tables = {t['name']: t for t in self.d['tables']}

    def table_words(self, ram, name, n=None):
        t = self.tables[name]
        at = t['address'] - self.ram_base
        n = n if n is not None else t['capacity'] + 1
        return list(struct.unpack('>%dI' % n, bytes(ram[at:at + 4 * n])))


def drive_mod(B, ident, **extra):
    d = {'elemod': 2, 'id': ident, 'version': '1', 'target': B.target,
         'sections': {'.run': {'align': 4, 'len': 8, 'parts': [['hex', '4e714e714e714e75']]},
                      '.bss': {'size': 16}},
         'symbols': {'fn_' + ident: ['.run', 0], 'b_' + ident: ['.bss', 4]},
         'exports': ['fn_' + ident], 'imports': [], 'relocs': [],
         'contribute': [{'to': 'ev_x', 'order': 60, 'data': '00000000',
                         'relocs': [[0, 'abs32', 'sym:fn_' + ident, 0]]}]}
    d.update(extra)
    return d


def run(exe, F, mods, work, active=None, raw=None, extra_files=None, check=False, step=False, recheck=False,
        main_out=None):
    """Link `mods` (docs, in this /mods/active order). -> (summary, RAM after).
    With check, run the MODS page's dl_check instead of dl_link."""
    d = tempfile.mkdtemp(dir=work)
    lines = []
    for m in mods:
        name = m['id'] + '.elemod'
        data = raw.get(m['id']) if raw and m['id'] in raw else (json.dumps(m, indent=1) + '\n').encode()
        with open(os.path.join(d, name), 'wb') as fh:
            fh.write(data)
        lines.append('%s %08x' % (name, zlib.crc32(data) & 0xFFFFFFFF))
    for name, data in (extra_files or {}).items():
        with open(os.path.join(d, name), 'wb') as fh:
            fh.write(data)
    with open(os.path.join(d, 'active'), 'w') as fh:
        fh.write(active if active is not None else '\n'.join(lines) + '\n')
    ramf, stockf, outf = (os.path.join(d, x) for x in ('ram.bin', 'stock.bin', 'out.bin'))
    with open(ramf, 'wb') as fh:
        fh.write(F.ram)
    with open(stockf, 'wb') as fh:
        fh.write(F.B.img)
    r = subprocess.run([exe, ramf, '0x%x' % F.ram_base, stockf, '0x%x' % F.B.dev.main_load,
                        '0x%x' % F.desc_at, d, outf], capture_output=True, text=True,
                       env=dict(os.environ, DL_HOST_CHECK='1', **({'DL_HOST_STEP': '1' if step is True else step} if step else {}))
                       if check else dict(os.environ, DL_HOST_RECHECK='1') if recheck else None)
    if r.returncode:
        raise AssertionError('host linker failed: %s %s' % (r.stdout, r.stderr))
    if main_out is not None:
        with open(outf + '.main', 'rb') as fh:
            main_out[:] = fh.read()
    lines = r.stdout.splitlines()
    out = json.loads(lines[0])
    if recheck:
        out.update(json.loads(lines[1]))
    with open(outf, 'rb') as fh:
        return out, bytearray(fh.read())


def untouched(F, ram):
    """The host's RAM out is the flashed image followed by zeros."""
    return ram[:len(F.ram)] == F.ram and not any(ram[len(F.ram):])


def area(F, ram, n):
    at = AREA - F.ram_base
    return bytes(ram[at:at + n])


def main():
    work = tempfile.mkdtemp()
    exe = build_host(work)
    fails = []

    def check(name, cond, info=''):
        print('%s %s %s' % ('ok  ' if cond else 'FAIL', name, info if not cond else ''))
        if not cond:
            fails.append(name)

    with Bench('analog-rytm-mk2') as B:
        F = Flashed(B)
        global AREA
        AREA = F.d['area'][1]
        check("the area: the build's RAM end, from 4 KB, to core 0.11's top",
              F.d['area'][1:3] == (link._align(F.d['area'][0], 0x1000), 0x47FFF000), F.d['area'])
        flm_fn = F.out.map['flm:fn_flm']
        x0 = F.table_words(F.ram, 'ev_x')
        check('descriptor: ev_x has 1 entry and 16 spare', F.tables['ev_x']['count'] == 1
              and F.tables['ev_x']['capacity'] == 17, F.tables['ev_x'])

        # nothing chosen
        s, ram = run(exe, F, [], work)
        check('empty active: nothing loaded', s['loaded'] == 0 and not s['status'], s)
        check('empty active: tables as flashed', F.table_words(ram, 'ev_x') == x0)

        # the two test mods
        hello = drive_mod(B, 'drive-hello', contribute=[
            {'to': 'ev_x', 'order': 60, 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:fn_drive-hello', 0]]},
            {'to': 'ev_y', 'order': 10, 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:fn_drive-hello', 0]]}],
            symbols={'fn_drive-hello': ['.run', 0], 'drive_init': ['.run', 4], 'b': ['.bss', 0]})
        user = drive_mod(B, 'drive-hello-user', requires=['drive-hello'], imports=['fn_drive-hello', 'core_fn'],
                         sections={'.run': {'align': 16, 'len': 20, 'parts': [['hex', '00' * 16], ['stock', '0x40000500', 4]]},
                                   '.bss': {'size': 8, 'align': 8}},
                         relocs=[['.run', 0, 'abs32', 'sym:fn_drive-hello', 2],
                                 ['.run', 4, 'pc32', 'sym:fn_drive-hello-user', 0],
                                 ['.run', 8, 'pc16', 'sym:b_drive-hello-user', 0],
                                 ['.run', 10, 'abs32', 'sec:.bss', 4]],
                         contribute=[{'to': 'ev_x', 'order': 10, 'data': '0000000000000000',
                                      'relocs': [[0, 'abs32', 'sym:fn_drive-hello-user', 0],
                                                 [4, 'pc32', 'sym:fn_drive-hello', 0]]}])
        s, ram = run(exe, F, [user, hello], work)
        check('test mods: both load', s['loaded'] == 2 and [x['state'] for x in s['status']] == [1, 1], s)
        # id order: drive-hello first at the area start (.run 8 bytes), then -user aligned to 16
        h_run, u_run = AREA, AREA + 16
        h_bss = AREA + 36                      # after both .run, aligned 4
        u_bss = AREA + 56                      # after hello's 16, aligned 8
        a = area(F, ram, 64)
        check('hello .run at the area start', a[0:8] == bytes.fromhex('4e714e714e714e75'), a[:8].hex())
        w = struct.unpack('>I', a[16:20])[0]
        check('abs32 to an export of another +Drive mod (+2)', w == h_run + 2, hex(w))
        w = struct.unpack('>i', a[20:24])[0]
        check('pc32 to its own symbol', w == u_run - (u_run + 4), w)
        w = struct.unpack('>h', a[24:26])[0]
        check('pc16 to its own .bss symbol', w == (u_bss + 4) - (u_run + 8), w)
        w = struct.unpack('>I', a[26:30])[0]
        check('abs32 to sec:.bss + 4', w == u_bss + 4, hex(w))
        check('stock part copied', a[32:36] == bytes(B.img[0x100:0x104]))
        check('drive_init listed', s['inits'] == [h_run + 4], s['inits'])
        xs = F.table_words(ram, 'ev_x')
        check('ev_x merged by order: user(10, 2 words), flm(50), hello(60), 0',
              xs[:5] == [u_run, h_run - (F.tables['ev_x']['address'] + 4), flm_fn, h_run, 0], [hex(v) for v in xs[:6]])
        check('ev_x spare after the zero entry stays zero', not any(xs[5:]))
        ys = F.table_words(ram, 'ev_y')
        check('ev_y: hello(10) before flm(50)', ys == [h_run, flm_fn, 0], [hex(v) for v in ys])

        # equal order: ties by id string, flashed and +Drive mixed
        tie = drive_mod(B, 'flz', contribute=[{'to': 'ev_x', 'order': 50, 'data': '00000000',
                                               'relocs': [[0, 'abs32', 'sym:fn_flz', 0]]}])
        tia = drive_mod(B, 'fla', contribute=[{'to': 'ev_x', 'order': 50, 'data': '00000000',
                                               'relocs': [[0, 'abs32', 'sym:fn_fla', 0]]}])
        s, ram = run(exe, F, [tie, tia], work)
        xs = F.table_words(ram, 'ev_x', 4)
        check('ties: fla, flm (flashed), flz', xs[:3] == [AREA, flm_fn, AREA + 8], [hex(v) for v in xs])

        # refusals, one at a time, each next to a good mod
        good = drive_mod(B, 'good')

        def refused(name, bad, code, files=None, raw=None, active=None, detail=None, extra=()):
            mods = [good, bad] + list(extra)
            s, _ = run(exe, F, mods, work, raw=raw, active=active)
            st = {x['id']: x for x in s['status']}
            got = st.get(bad['id']) or st.get(bad['id'] + '.elemod', {})
            ok = got.get('state') in (2, 3) and got.get('code') == code and st['good']['state'] == 1
            if detail is not None:
                ok = ok and got.get('detail') == detail
            check('refuses ' + name, ok, s)
            # the MODS page's check: the same verdict without touching RAM, except a pass-2
            # refusal (pc16), which only the link sees
            c, cram = run(exe, F, mods, work, raw=raw, active=active, check=True)
            cst = {x['id']: x for x in c['status']}
            cgot = cst.get(bad['id']) or cst.get(bad['id'] + '.elemod', {})
            if code == 18:
                cok = cgot.get('state') == 1
            else:
                cok = (cgot.get('state') in (2, 3) and cgot.get('code') == code
                       and (detail is None or cgot.get('detail') == detail))
            cok = cok and cst['good']['state'] == 1 and untouched(F, cram) and c['boot_status_n'] == 0
            check('check agrees: ' + name, cok, c)
            b, _r = run(exe, F, mods, work, raw=raw, active=active, check=True, step='buf')
            check('stepped check of read files agrees: ' + name,
                  b['status'] == c['status'] and b['loaded'] == c['loaded'], (b, c))
            return s

        refused('a flashed id', drive_mod(B, 'flm'), 8, detail='flm')
        refused('a missing require', drive_mod(B, 'needy', requires=['nope']), 10, detail='nope')
        refused('a conflict with a flashed mod', drive_mod(B, 'cf', conflicts=['flm']), 11, detail='flm')
        refused('a conflicting pair (the later)', drive_mod(B, 'zz', conflicts=['good']), 11, detail='good')
        refused('an export clash with flashed', drive_mod(B, 'ex', symbols={'fn_ex': ['.run', 0], 'core_fn': ['.run', 4]},
                                                          exports=['fn_ex', 'core_fn']), 12, detail='core_fn')
        refused('a claimed name', drive_mod(B, 'cl', resources={'names': ['settings:MODS']}), 13, detail='settings:MODS')
        refused('an unresolved import', drive_mod(B, 'im', imports=['nothing_here']), 14, detail='nothing_here')
        refused('another device', drive_mod(B, 'tg', target=dict(B.target, device='digitakt-mk1')), 6)
        refused('a site over its stock bytes', drive_mod(B, 'st', sites=[dict(B.site(B.at(0x1000)), stock_sha256='0' * 64)]),
                30, detail='%08x' % B.at(0x1000))
        refused('a DSP collection', drive_mod(B, 'co', collections={'ev_mine': {'entry': 4, 'space': 'dsp'}}), 7,
                detail='collections')   # +Drive collections (drive-loader 0.8): test_drive_collections.py
        refused('.fast', drive_mod(B, 'fa', sections={'.run': {'len': 2, 'parts': [['hex', '4e75']]},
                                                      '.fast': {'len': 2, 'parts': [['hex', '4e75']]}}), 7, detail='.fast')
        refused('storage', drive_mod(B, 'sg', storage=[{'sym': 'x', 'scope': 'kit', 'bits': 1}]), 7, detail='storage')
        refused('a closed table', drive_mod(B, 'ct', contribute=[{'to': 'core_lock_codes', 'data': '00' * 8}]), 15,
                detail='core_lock_codes')
        refused('a newer core', drive_mod(B, 'nc', resources={'core': '0.12'}), 9, detail='0.12')
        refused('format 1', drive_mod(B, 'f1', elemod=1), 5)
        refused('a full table (the later)', drive_mod(B, 'zfull', contribute=[
            {'to': 'ev_y', 'order': 1, 'data': '00000000'}]), 16, detail='ev_y',
            extra=[drive_mod(B, 'afull', contribute=[{'to': 'ev_y', 'order': 1, 'data': '00000000'}])])
        refused('no room', drive_mod(B, 'zroom', sections={'.bss': {'size': F.d['area'][2] - AREA + 1}}), 17)
        refused('a pc16 out of range', drive_mod(B, 'pc', imports=['core_fn'],
                                                 relocs=[['.run', 0, 'pc16', 'sym:core_fn', 0]]), 18)
        refused('a changed file', drive_mod(B, 'chg'), 2,
                active='good.elemod %08x\nchg.elemod 00000000\n' % zlib.crc32(
                    (json.dumps(good, indent=1) + '\n').encode()))
        gcrc = zlib.crc32((json.dumps(good, indent=1) + '\n').encode())
        s, _ = run(exe, F, [good], work, active='good.elemod %08x\ngone.elemod 12345678\n' % gcrc)
        check('drops a missing file', s['status'][1]['state'] == 3 and s['status'][1]['code'] == 1
              and s['status'][1]['id'] == 'gone.elemod' and s['loaded'] == 1, s)
        # two files with one id: the first line's loads, the second's is refused
        twin = dict(good, version='2')
        tdata = (json.dumps(twin, indent=1) + '\n').encode()
        s, _ = run(exe, F, [good], work, raw={}, active='good.elemod %08x\ngood2.elemod %08x\n'
                   % (gcrc, zlib.crc32(tdata)), extra_files={'good2.elemod': tdata})
        check('refuses a second file with the same id', [(x['state'], x['code']) for x in s['status']]
              == [(1, 0), (2, 8)], s)
        s, _ = run(exe, F, [good], work, active=''.join('m%d.elemod 0\n' % i for i in range(257)))
        check('more than 256 lines: nothing', s.get('skip') == 'count', s)
        s, _ = run(exe, F, [good], work, active=''.join('m%d.elemod 0\n' % i for i in range(256)))
        check('256 lines: a record each', s.get('skip') == 0 and len(s['status']) == 256
              and all((x['state'], x['code']) == (3, 1) for x in s['status'])
              and s['status'][255]['id'] == 'm255.elemod', s.get('skip'))
        big = drive_mod(B, 'big')
        refused('a file over 512 KB', big, 3, raw={'big': (json.dumps(big) + ' ' * (512 * 1024)).encode()})
        refused('broken JSON', drive_mod(B, 'bj'), 4, raw={'bj': b'{"elemod": 2, "id": "bj",'})

        # the check reports each file's version and loads nothing
        c, cram = run(exe, F, [user, hello], work, check=True)
        check('check: both would load, versions reported, RAM untouched',
              c['loaded'] == 2 and [x['version'] for x in c['status']] == [user.get('version', ''), hello.get('version', '')]
              and untouched(F, cram) and c['boot_status_n'] == 0, c)

        # a require of a refused mod goes too; its dependant of a pc16 refusal in pass 2 as well
        base = drive_mod(B, 'base', imports=['core_fn'], relocs=[['.run', 0, 'pc16', 'sym:core_fn', 0]])
        dep = drive_mod(B, 'dep', requires=['base'], imports=['fn_base'],
                        relocs=[['.run', 0, 'abs32', 'sym:fn_base', 0]])
        s, ram = run(exe, F, [good, dep, base], work)
        st = {x['id']: x for x in s['status']}
        check('pass-2 refusal drops its dependant', st['base']['code'] == 18 and st['dep']['code'] == 10
              and st['good']['state'] == 1, s)
        check('after a restart the survivor sits at the area start', area(F, ram, 8) == bytes.fromhex('4e714e714e714e75'))
        check('a restart leaves no bytes of the refused mod', not any(area(F, ram, 4096)[8:]))
        s, ram = run(exe, F, [base], work)
        check('a pass-2 refusal with nothing loaded leaves the area zero',
              s['loaded'] == 0 and not any(area(F, ram, 4096)), s)

        # 256 mods, each importing the one before it (found through the symbols' buckets),
        # in reverse /mods/active order: all load, linked as the host twin links them
        chain = []
        for i in range(256):
            m = drive_mod(B, 'p%03d' % i, contribute=[],
                          sections={'.run': {'align': 4, 'len': 8, 'parts': [['hex', '4e714e7100000000']]},
                                    '.bss': {'size': 16}})
            if i:
                m['imports'] = ['fn_p%03d' % (i - 1)]
                m['relocs'] = [['.run', 4, 'abs32', 'sym:fn_p%03d' % (i - 1), 0]]
            chain.append(m)
        s, ram = run(exe, F, chain[::-1], work)
        runs = area(F, ram, 8 * 256)
        words = [struct.unpack('>I', runs[8 * i + 4:8 * i + 8])[0] for i in range(256)]
        check('256 mods load', s['loaded'] == 256 and all(x['state'] == 1 for x in s['status']), s.get('skip'))
        check('256 mods: each word is the one before it', list(words[1:]) == [AREA + 8 * i for i in range(255)])
        files = [(m['id'] + '.elemod', (json.dumps(m, indent=1) + '\n').encode()) for m in chain[::-1]]
        twin = drive.link(drive.load_build(F.out.image), files)
        check('256 mods: the twin writes the same area',
              twin.area == bytes(area(F, ram, len(twin.area))) and len(twin.live) == 256)

        # the check in steps (the MODS page's save) gives what the check gives, refusals included
        for name, mods in (('two that load', [user, hello]), ('a chain of 256', chain[::-1]),
                           ('a refused require', [dep, base])):
            a_, _r = run(exe, F, mods, work, check=True)
            b_, _r = run(exe, F, mods, work, check=True, step=True)
            check('stepped check = check: ' + name, a_ == b_, (a_, b_))
            c_, _r = run(exe, F, mods, work, check=True, step='buf')
            check('stepped check of read files = check: ' + name, a_ == c_, (a_, c_))

        # whole orders (descriptor ABI 1.1): a flashed build whose entries sit at -1000000 and
        # 1000000, as core-ar2 0.13's screen handlers do; +Drive entries land before, between,
        # tied with and after them, the same in the boot linker and its twin
        W = Flashed(B, orders=(-1000000, 1000000))
        check('ABI 1.1: the flashed orders read back whole', W.d['abi'] == desc.ABI
              and W.tables['ev_x']['entries'][0][0] == -1000000 and W.tables['ev_y']['entries'][0][0] == 1000000,
              (W.d['abi'], W.tables['ev_x']['entries'], W.tables['ev_y']['entries']))
        wfn = W.out.map['flm:fn_flm']

        def at(ident, order, to='ev_x'):
            return drive_mod(B, ident, contribute=[{'to': to, 'order': order, 'data': '00000000',
                                                    'relocs': [[0, 'abs32', 'sym:fn_' + ident, 0]]}])
        wm = [at('wa', -1000000), at('wz', -1000000), at('wlo', -2147483648), at('wb', -1000001),
              at('wc', 0), at('wd', 2147483646), at('we', 999999, 'ev_y'), at('wf', 1000001)]
        s, ram = run(exe, W, wm, work)
        ids = sorted(m['id'] for m in wm)
        fn = {i: AREA + 8 * k for k, i in enumerate(ids)}
        xs = W.table_words(ram, 'ev_x', 9)
        want = [fn['wlo'], fn['wb'], wfn, fn['wa'], fn['wz'], fn['wc'], fn['wf'], fn['wd'], 0]
        check('whole orders: ev_x by order, then id (flashed flm before wa and wz)',
              s['loaded'] == 8 and xs == want, ([hex(v) for v in xs], [hex(v) for v in want]))
        ys = W.table_words(ram, 'ev_y', 3)
        check('whole orders: ev_y we(999999) before flm(1000000)', ys == [fn['we'], wfn, 0], [hex(v) for v in ys])
        files = [(m['id'] + '.elemod', (json.dumps(m, indent=1) + '\n').encode()) for m in wm]
        twin = drive.link(drive.load_build(W.out.image), files)
        for t in ('ev_x', 'ev_y'):
            n = 4 * (W.tables[t]['capacity'] + 1)
            o = W.tables[t]['address'] - W.ram_base
            check('whole orders: the twin writes the same ' + t,
                  twin.tables[t]['bytes'] == bytes(ram[o:o + n]))
        for name, order in (('the linker\'s own order', '2147483647'), ('past 32 bits', '2147483648'),
                            ('under 32 bits', '-2147483649'), ('wrapping to 50', '4294967346'),
                            ('a string', '"50"')):
            bad = at('wbad', 0)
            raw = (json.dumps(bad, indent=1) + '\n').encode().replace(b'"order": 0', b'"order": ' + order.encode())
            s, _ = run(exe, W, [at('good', 0), bad], work, raw={'wbad': raw})
            st = {x['id']: x for x in s['status']}
            got = st.get('wbad') or st.get('wbad.elemod', {})
            tw = drive.check(drive.load_build(W.out.image),
                             [('good.elemod', (json.dumps(at('good', 0), indent=1) + '\n').encode()),
                              ('wbad.elemod', raw)])
            tst = [c for c in tw.choices if c.name == 'wbad.elemod'][0]
            check('whole orders: refuses an order ' + name + ', as the twin does',
                  got.get('code') == 5 and st['good']['state'] == 1 and tst.code == 5, (s, tst.code))

        # +Drive sites: the loader and its twin agree on every verdict and every byte written
        pre = (B.at(0x3000), B.at(0x3010), desc.PRE_CODE, 'test')
        B.dev.releases['SYN'] = B.rel = dataclasses.replace(B.rel, prelink=(pre,))
        S = Flashed(B, flm_sites=[B.jmp_site(B.at(0x2000), 'fn_flm')])
        sb = drive.load_build(S.out.image)
        check('sites: the build has a site map and the pre-link range', sb.main_hi == B.at(len(B.img))
              and sb.prelink == [(pre[0], pre[1], pre[2])], (hex(sb.main_hi), sb.prelink))

        def site_mod(ident, sites=None, copied=None, **extra):
            m = drive_mod(B, ident, contribute=[], **extra)
            if sites is not None:
                m['sites'] = sites
            if copied is not None:
                m['copied'] = copied
            return m
        jmp = B.jmp_site(B.at(0x1000), 'fn_sa')
        wide = B.site(B.at(0x1004), 4)
        block = {'lo': B.at(0x1000), 'hi': B.at(0x1100), 'to': 0}
        far = B.site(B.at(0x1200), 4, 'data', '00000000', [[0, 'abs32', 'sym:b_sa', 2]])
        cases = {
            'two that load, relocated': [site_mod('sa', [jmp, far])],
            'a code site with a pc16 out of range': [site_mod('sa', [B.site(B.at(0x1000), 2, 'code', '0000',
                                                                            [[0, 'pc16', 'sym:fn_sa', 0]])])],
            'over a flashed site': [site_mod('sa', [B.jmp_site(B.at(0x2002), 'fn_sa')])],
            'in a pre-link range': [site_mod('sa', [B.jmp_site(B.at(0x300c), 'fn_sa')])],
            'right after it': [site_mod('sa', [B.jmp_site(B.at(0x3010), 'fn_sa')])],
            'not its stock bytes': [site_mod('sa', [dict(jmp, stock_sha256='ab' * 32)])],
            'two mods on one byte': [site_mod('sz', [wide]), site_mod('sa', [jmp])],
            'a site in a copied block': [site_mod('sa', copied=[block]), site_mod('sz', [wide])],
            'two copied blocks': [site_mod('sa', copied=[block]), site_mod('sz', copied=[block])],
            'a copied block over a flashed site': [site_mod('sa', copied=[dict(block, lo=B.at(0x1f00), hi=B.at(0x2001))])],
            'a site outside the main OS': [site_mod('sa', [B.site(B.at(len(B.img)) - 2, 2)])],
            'an abs16 relocation': [site_mod('sa', [B.site(B.at(0x1000), 4, 'data', None, [[0, 'abs16', 'abs', 0]])])],
            'an empty copied block': [site_mod('sa', copied=[dict(block, hi=block['lo'])])],
        }
        for name, mods in cases.items():
            main = bytearray()
            s, ram = run(exe, S, mods, work, recheck=True, main_out=main)
            fl = [(m['id'] + '.elemod', (json.dumps(m, indent=1) + '\n').encode()) for m in mods]
            tb = drive.load_build(S.out.image)
            tw = drive.link(tb, fl)
            twin = [{'state': c.state, 'code': c.code, 'arg': c.arg, 'id': c.label,
                     'detail': c.detail_bytes().rstrip(b'\0').decode()} for c in tw.choices]
            check('sites, %s: the loader and the twin agree' % name, s['status'] == twin, (s['status'], twin))
            want = bytearray(B.img)
            for _i, _ln, a, new in tw.sites:
                want[a - B.dev.main_load:a - B.dev.main_load + len(new)] = new
            check('sites, %s: the same bytes over the main OS' % name, main == want
                  and [x[:2] for x in s['sites']] == [[a, len(new)] for _i, _ln, a, new in tw.sites],
                  (s['sites'], [(hex(a), new.hex()) for _i, _ln, a, new in tw.sites]))
            check('sites, %s: the same area' % name, bytes(area(S, ram, len(tw.area))) == tw.area)
            drive.apply_sites(tb, tw)
            again = drive.check(tb, fl)
            check('sites, %s: a check after the boot gives the boot\'s verdicts (pass 2\'s aside), as the twin\'s'
                  % name, s['codes'] == [c.code for c in again.choices]
                  and all(c.code in (b, 18) and b in (c.code, 0) for c, b in zip(tw.choices, s['codes'])),
                  (s, [c.why() for c in again.choices]))
        s, _r = run(exe, S, cases['two that load, relocated'], work)
        check('sites: both written, the jmp to the mod\'s code, the word to its .bss + 2',
              s['loaded'] == 1 and len(s['sites']) == 2, s)

        # the boot's time (dl.h, dl_bus_us): bus ticks at 132 MHz to ﾂｵs, across DTIM0's wrap
        src = os.path.join(work, 'bus_us.c')
        with open(src, 'w') as f:
            f.write('#include <stdio.h>\n#include "%s"\nint main(void) {\n'
                    '  printf("%%u %%u %%u %%u\\n", dl_bus_us(0, 131), dl_bus_us(1000, 1000 + 132 * 20000),\n'
                    '         dl_bus_us(0xFFFFFF00u, 0x00000184u), dl_bus_us(5, 5));\n  return 0;\n}\n'
                    % os.path.join(SRC, 'dl.h').replace('\\', '/'))
        exe2 = os.path.join(work, 'bus_us')
        subprocess.run(['cc', '-Wall', '-DDL_HOST', '-o', exe2, src], check=True)
        got = subprocess.run([exe2], capture_output=True, text=True, check=True).stdout.split()
        check('boot time: ticks to us, a wrap, zero', got == ['0', '20000', '4', '0'], got)

    if fails:
        print('%d failed' % len(fails))
        sys.exit(1)
    print('all passed')


if __name__ == '__main__':
    main()
