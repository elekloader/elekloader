# SPDX-License-Identifier: GPL-2.0-or-later
"""Extension storage through the A4's whole boot link (core-a4mk2 0.16, drive-loader-a4mk2 0.6): the A4
Drive Loader's linker (mods/drive-loader-a4mk2/dlink.c, dstore.c) built for the computer and run on a
made-up Analog Four MKII build of the A4 loader's kind whose core keeps extension storage, step by step
with /mods/.store carried from one boot to the next, against the twin (elekloader/drive.py): the same
verdicts, area bytes, tables, core_store_gens, core_ext_layout, grown extension RAM and .store bytes
(format 7: codes per track kind beside the extension scopes), and the MODS page's check of each set; and
perf- and step-scope fields (core-a4mk2 0.15) on loaded mods as flashed, a scene field refused; and cold blobs
(core-a4mk2 0.15, drive-loader-a4mk2 0.6) placed, parked and refused past a part as on the Rytm, in .store format 8.

    python tests/test_drive_a4_link_store.py

Needs a C compiler (cc). test_drive_link_store.py is the Rytm's."""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

from elekloader import drive, drive_store as ds, link                       # noqa: E402
from test_link_refusals import Bench                                         # noqa: E402
import test_drive as TD                                                      # noqa: E402
from test_drive_abs16 import A4, build_host                                  # noqa: E402
from test_drive_link_store import boot, twin, compare, storage_mod           # noqa: E402


class Built:
    """The A4 loader's kind of flashed build (staged at the top, payload skip, abs16, +Drive collections),
    keeping +Drive storage and, with ext, extension storage."""

    def __init__(self, B, ext=True, keyed=False, cold=False):
        mods = TD.flashed(B, store=True, stage_top=True, payload_skip=True, abs16=True, collections=True, ext=ext,
                          keyed='a4' if keyed else False, cold=cold)
        out = link.link([link.Mod2(d, d['id']) for d in mods], B.img)
        self.B, self.out = B, out
        self.build = drive.load_build(out.image)
        ddr_base, run_end = out.layout['ddr']
        o = out.layout['run_load'] - B.dev.main_load
        self.ram_base = ddr_base
        self.ram = bytes(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']


def main():
    work = tempfile.mkdtemp()
    exe = build_host(work, A4, 'drive_a4_link_host')
    fails = []

    def check(name, ok, detail=''):
        print('%s %s%s' % ('ok  ' if ok else 'FAIL', name, '' if ok else ': %s' % (detail,)))
        if not ok:
            fails.append(name)

    with Bench('analog-four-mk2') as B:
        F = Built(B)
        check('the made-up A4 build keeps extension storage', F.build.ext is not None
              and F.build.base.ext is not None and F.build.base.kinds)
        xa = storage_mod(B, {'id': 'xa', 'storage': [
            {'sym': 'xa_blob', 'scope': 'sound', 'bytes': 300},
            {'sym': 'xa_arr', 'scope': 'track', 'bits': 7, 'count': 64},
            {'sym': 'xa_p', 'scope': 'sound', 'bits': 4}]})
        xb = storage_mod(B, {'id': 'xb', 'storage': [
            {'sym': 'xb_out', 'scope': 'pattern', 'bits': 12, 'inline': False, 'init': 5},
            {'sym': 'xb_s', 'scope': 'sound', 'bits': 4, 'lock': True, 'inline': False},
            {'sym': 'xb_cv', 'scope': 'kit', 'bits': 8, 'lock': True, 'track': 'cv', 'inline': False},
            {'sym': 'xb_in', 'scope': 'global', 'bits': 3, 'inline': True}]})
        xbig = storage_mod(B, {'id': 'xz', 'storage': [{'sym': 'xz_b', 'scope': 'project', 'bytes': 1 << 21}]})
        prev = None
        for name, chosen in (('extension fields placed, the RAM grown', [xa, xb]),
                             ('xa out: its extension fields park', [xb]),
                             ('xa back to its places', [xa, xb]),
                             ('a 2 MiB project blob on top', [xa, xb, xbig]),
                             ('nothing chosen: every field parks', [])):
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            check(name + ': C and twin agree', not bad, '; '.join(bad))
            cm, _r, _s = boot(exe, F, chosen, prev, work, check=True)
            got = [(x['code'], x['detail']) for x in cm['status']]
            check(name + ': the MODS page check agrees with the boot',
                  got == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace'))
                          for c in r.choices], got)
            if st is not None:
                fmt = int.from_bytes(st[4:6], 'big')
                check(name + ': .store is format 7', fmt == ds.FORMAT_EXT_KINDS, fmt)
            if name.startswith('extension fields'):
                p = r.placed
                check('extension fields: outside their items, table entries for the blob and the array',
                      p.ext_ram > 0 and len(p.field_entries) == 2, (p.ext_ram, len(p.field_entries)))
                kinds = {c['sym']: c['kind'] for c in p.state['codes']}
                check('extension fields: lock codes per track kind', kinds == {'xb_s': 'synth', 'xb_cv': 'cv'},
                      kinds)
            print('    %s: ext_ram %d, loads %s' % (name, r.placed.ext_ram if r.placed else -1,
                                                    [c.id for c in r.live]))
            prev = st
    # core-a4mk2 0.15: perf- and step-scope fields on loaded mods, as flashed: expanded, flagged in their
    # core_ext_fields entries; no scenes on the A4, so a scene field is refused for its mod
    with Bench('analog-four-mk2') as B:
        F = Built(B, keyed=True)
        check('the made-up A4 build keeps perf and step fields', F.build.base.keeps == {'perf', 'step'},
              F.build.base.keeps)
        ka = storage_mod(B, {'id': 'ka', 'storage': [
            {'sym': 'ka_p', 'scope': 'perf', 'bits': 6, 'init': 2},
            {'sym': 'ka_t', 'scope': 'step', 'bits': 5},
            {'sym': 'ka_x', 'scope': 'kit', 'bits': 2}]})
        kb = storage_mod(B, {'id': 'kb', 'storage': [{'sym': 'kb_t', 'scope': 'step', 'bits': 3}]})
        ks = storage_mod(B, {'id': 'ks', 'storage': [{'sym': 'ks_s', 'scope': 'scene', 'bits': 4}]})
        prev = None
        for name, chosen in (('keyed fields placed', [ka, kb]),
                             ('ka out: its keyed fields park', [kb]),
                             ('ka back to its places', [ka, kb]),
                             ('a scene field: refused, the others load', [ka, kb, ks]),
                             ('nothing chosen: every keyed field parks', [])):
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            check(name + ': C and twin agree', not bad, '; '.join(bad))
            cm, _r, _s = boot(exe, F, chosen, prev, work, check=True)
            got = [(x['code'], x['detail']) for x in cm['status']]
            check(name + ': the MODS page check agrees with the boot',
                  got == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in r.choices],
                  (got, [(c.code, c.detail) for c in r.choices]))
            if st is not None:
                fmt = int.from_bytes(st[4:6], 'big')
                check(name + ': .store is format 7', fmt == ds.FORMAT_EXT_KINDS, fmt)
            if name.startswith('keyed fields placed'):
                flags = sorted(int.from_bytes(e[:4], 'big') & (15 << 20) for e in r.placed.field_entries)
                check('keyed fields placed: one entry each flagged (step x2, perf)',
                      flags == [1 << 20, 1 << 20, 1 << 21], [hex(f) for f in flags])
            if name.startswith('a scene field'):
                why = {c.id: drive.CODES[c.code][0] for c in r.choices}
                check('a scene field: ks refused, ka and kb load', why['ka'] == why['kb'] == 'ok' and why['ks'] != 'ok',
                      why)
            print('    %s: loads %s, codes %s' % (name, [c.id for c in r.live],
                                                  [(c.id, drive.CODES[c.code][0], c.detail) for c in r.choices]))
            prev = st
    # core-a4mk2 0.15 / drive-loader-a4mk2 0.6: cold blobs on loaded mods, as flashed: placed in their cold parts,
    # parked, back, refused past a part, .store format 8 (format 7 with the cold scopes)
    with Bench('analog-four-mk2') as B:
        F = Built(B, keyed=True, cold=True)
        check('the made-up A4 build keeps cold storage', F.build.cold_at is not None and F.build.base.cold is not None,
              F.build.base.cold)
        ca = storage_mod(B, {'id': 'ca', 'storage': [
            {'sym': 'ca_d', 'scope': 'project', 'bytes': 53000, 'cold': True},
            {'sym': 'ca_g', 'scope': 'global', 'bytes': 100, 'cold': True},
            {'sym': 'ca_p', 'scope': 'sound', 'bits': 4}]})
        cb = storage_mod(B, {'id': 'cb', 'storage': [{'sym': 'cb_g', 'scope': 'global', 'bytes': 31000, 'cold': True},
                                                     {'sym': 'cb_t', 'scope': 'step', 'bits': 3}]})
        cz = storage_mod(B, {'id': 'cz', 'storage': [{'sym': 'cz_g', 'scope': 'global', 'bytes': 2000, 'cold': True}]})
        prev = None
        for name, chosen in (('cold blobs placed', [ca]),
                             ('ca out: its cold blobs park', [cb]),
                             ('ca back to its places', [ca, cb]),
                             ('cz past cglobal: refused for room', [ca, cb, cz]),
                             ('nothing chosen: every cold blob parks', [])):
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            check(name + ': C and twin agree', not bad, '; '.join(bad))
            cm, _r, _s = boot(exe, F, chosen, prev, work, check=True)
            got = [(x['code'], x['detail']) for x in cm['status']]
            check(name + ': the MODS page check agrees with the boot',
                  got == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in r.choices],
                  (got, [(c.code, c.detail) for c in r.choices]))
            if st is not None:
                fmt = int.from_bytes(st[4:6], 'big')
                check(name + ': .store is format 8', fmt == ds.FORMAT_COLD_KINDS, fmt)
                check(name + ': .store reads back', ds.decode(st) is not None and ds.encode(ds.decode(st)) == st)
            if name.startswith('cold blobs placed'):
                p = r.placed
                check('cold blobs placed: kind 3 entries with their x scope, the cold layout written',
                      [e[:4].hex() for e in p.field_entries] == ['c3000000', '93000000']
                      and p.cold_layout[0] == 53000 and p.cold_layout[1] & 0xFFFF == 100,
                      ([e.hex() for e in p.field_entries], p.cold_layout))
            if name.startswith('cz past'):
                why = {c.id: (drive.CODES[c.code][0], c.detail) for c in r.choices}
                check('cz past cglobal: ca and cb load, cz refused for cglobal',
                      why == {'ca': ('ok', ''), 'cb': ('ok', ''), 'cz': ('store', 'cglobal 264800 256000')}, why)
            print('    %s: cold_layout %s, loads %s, codes %s' % (name, r.placed.cold_layout if r.placed else None,
                                                               [c.id for c in r.live],
                                                               [(c.id, drive.CODES[c.code][0], c.detail) for c in r.choices]))
            prev = st
    if fails:
        print('%d failed' % len(fails))
        return 1
    print('all passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
