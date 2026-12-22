# SPDX-License-Identifier: GPL-2.0-or-later
"""+Drive storage through the whole boot link: the Drive Loader's linker (mods/drive-loader-ar2/dlink.c,
dstore.c) built for the computer and run on a made-up Analog Rytm MKII build whose core keeps +Drive
storage, step by step with /mods/.store carried from one boot to the next, against the twin
(elekloader/drive.py, `elekloader link --device-layout --store`): the same refusals, area bytes (each
storage import relocated to its field's descriptor), tables, core_store_gens, core_lfo_dsts and .store
bytes.

    python tests/test_drive_link_store.py

Needs a C compiler (cc). The mods are duck, fx-sends, lfo-rnd and voice-dac's storage declarations
(js/test/drivestore-vectors.json), whose only imports are their storage fields."""
import json
import os
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

from elekloader import drive, link, store as mstore                # noqa: E402
from test_link_refusals import Bench                               # noqa: E402
import test_drive as TD                                            # noqa: E402
from test_drive_link import build_host                             # noqa: E402

VECTORS = os.path.join(ROOT, 'js', 'test', 'drivestore-vectors.json')
TABLES = drive.STORE_TABLES


def storage_mod(B, doc, version='1'):
    """A +Drive mod with doc's storage: .run holds one word per field, each an abs32 to the field."""
    syms = [f['sym'] for f in doc['storage']]
    n = 4 * len(syms)
    return {'elemod': 2, 'id': doc['id'], 'version': version, 'target': B.target, 'requires': ['core'],
            'sections': {'.run': {'align': 4, 'len': n, 'parts': [['hex', '00' * n]]}},
            'symbols': {}, 'exports': [], 'imports': syms, 'storage': doc['storage'],
            'relocs': [['.run', 4 * i, 'abs32', 'sym:' + s, 0] for i, s in enumerate(syms)],
            **({'storage_requests': doc['storage_requests']} if 'storage_requests' in doc else {})}


class Built:
    def __init__(self, B, ext=False, stage_top=False, cold=False, keyed=False, offsets=True, more=()):
        # offsets: the loader places a field's "offset" (drive_offsets, F_OFFSETS), as drive-loader-ar2 does;
        # more: further flashed mods' documents
        out = link.link([link.Mod2(d, d['id']) for d in TD.flashed(B, store=True, ext=ext, stage_top=stage_top,
                                                                    cold=cold, keyed=keyed, offsets=offsets)
                         + list(more)], B.img)
        self.B, self.out = B, out
        self.build = drive.load_build(out.image)
        ddr_base, run_end = out.layout['ddr']
        o = out.layout['run_load'] - B.dev.main_load
        self.ram_base = ddr_base
        self.ram = bytes(out.image[o:o + run_end - ddr_base])
        self.desc_at = out.map['core_desc']


def desc_only(F):
    """The build as /mods/.build serves it: its descriptor's bytes alone, no tables' entries."""
    o = F.desc_at - F.ram_base
    n = int.from_bytes(F.ram[o + 8:o + 12], 'big')
    b = drive.load_build(F.ram[o:o + n])
    assert b.image is None and b.base.flashed_id is None      # allocate() alone refuses it
    return b


def verdicts(r):
    return [(c.id, c.code, c.detail) for c in r.choices]


def boot(exe, F, mods, prev, work, check=False):
    """One boot of the C linker: (summary, RAM after, .store after). With check, the MODS page's check of
    the set instead (dl_check, reading prev as the boot's .store): (summary, None, None)."""
    d = tempfile.mkdtemp(dir=work)
    lines = []
    for m in mods:
        name = m['id'] + '.elemod'
        data = (json.dumps(m, indent=1) + '\n').encode()
        with open(os.path.join(d, name), 'wb') as fh:
            fh.write(data)
        lines.append('%s %08x' % (name, zlib.crc32(data) & 0xFFFFFFFF))
    with open(os.path.join(d, 'active'), 'w') as fh:
        fh.write('\n'.join(lines) + '\n')
    if prev is not None:
        with open(os.path.join(d, '.store'), 'wb') as fh:
            fh.write(prev)
    ramf, stockf, outf = (os.path.join(d, x) for x in ('ram.bin', 'stock.bin', 'out.bin'))
    with open(ramf, 'wb') as fh:
        fh.write(F.ram)
    with open(stockf, 'wb') as fh:
        fh.write(F.B.img)
    env = dict(os.environ)
    env.pop('DL_HOST_TOP', None)
    env.pop('DL_HOST_CHECK', None)
    if F.build.stage_top:
        env['DL_HOST_TOP'] = '1'
    if check:
        env['DL_HOST_CHECK'] = '1'
    r = subprocess.run([exe, ramf, '0x%x' % F.ram_base, stockf, '0x%x' % F.B.dev.main_load, '0x%x' % F.desc_at,
                        d, outf], capture_output=True, text=True, env=env)
    if r.returncode:
        raise AssertionError('host linker failed: %s %s' % (r.stdout, r.stderr))
    if check:
        return json.loads(r.stdout), None, None
    with open(outf, 'rb') as fh:
        ram = fh.read()
    st = None
    if os.path.exists(outf + '.store'):
        with open(outf + '.store', 'rb') as fh:
            st = fh.read()
    return json.loads(r.stdout), ram, st


def twin(F, mods, prev):
    files = [(m['id'] + '.elemod', (json.dumps(m, indent=1) + '\n').encode()) for m in mods]
    return drive.link(F.build, files, prev)


def compare(F, sm, ram, st, r):
    """The C boot against the twin: -> [what differs]."""
    bad = []
    states = [(x['state'], x['code'], x['detail']) for x in sm['status']]
    want = [(c.state, c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in r.choices]
    if states != want:
        bad.append('status %s, twin %s' % (states, want))

    def at(a, n):
        return ram[a - F.ram_base:a - F.ram_base + n]
    if at(F.build.lo, len(r.area)) != r.area:
        bad.append('area')
    for name, t in r.tables.items():
        if at(t['address'], len(t['bytes'])) != t['bytes']:
            bad.append('table %s' % name)
    if r.placed is None or st != r.placed.bytes:
        bad.append('.store')
    if r.gens is None or at(F.build.gens_at, 6) != r.gens:
        bad.append('core_store_gens')
    if r.placed is not None:                    # the core's LFO fields the +Drive placed; else the .bss's 0
        for i, s in enumerate(('sound', 'kit')):
            d = r.placed.lfo_dsts.get(s, 0)
            if at(F.build.dsts_at + 4 * i, 4) != d.to_bytes(4, 'big'):
                bad.append('core_lfo_dsts %s' % s)
    if F.build.ext is not None:                 # core-ar2 0.28: the extension's layout and its grown RAM
        if r.ext_layout is None or at(F.build.ext_at, 24) != r.ext_layout:
            bad.append('core_ext_layout %s, twin %s' % (at(F.build.ext_at, 24).hex(),
                                                        r.ext_layout and r.ext_layout.hex()))
        if r.ext_grown and at(*r.ext_grown) != bytes(r.ext_grown[1]):
            bad.append('the grown extension RAM is not zero')
    sa = F.out.map.get('core_sample_field')    # core-ar2 0.30: the sample identities the boot placed, else the build's
    if sa is not None:
        d = r.placed.sample_ids if r.placed is not None and r.placed.sample_ids else None
        want = d.to_bytes(4, 'big') if d else F.ram[sa - F.ram_base:sa - F.ram_base + 4].ljust(4, b'\0')
        if at(sa, 4) != want:
            bad.append('core_sample_field %s, twin %s' % (at(sa, 4).hex(), want.hex()))
    if F.build.cold_at is not None:             # core-ar2 0.29: the cold layout, or the build's when the boot keeps it
        want = r.ext_cold if r.ext_cold is not None else F.ram[F.build.cold_at - F.ram_base:F.build.cold_at - F.ram_base + 8]
        if at(F.build.cold_at, 8) != want:
            bad.append('core_ext_cold %s, twin %s' % (at(F.build.cold_at, 8).hex(), want.hex()))
    return bad


def main():
    work = tempfile.mkdtemp()
    exe = build_host(work)
    M = json.load(open(VECTORS))['mods']
    fails = []

    def check(name, cond, info=''):
        print('%s %s %s' % ('ok  ' if cond else 'FAIL', name, info if not cond else ''))
        if not cond:
            fails.append(name)
    with Bench('analog-rytm-mk2') as B:
        F = Built(B)
        check('the made-up build keeps +Drive storage', F.build.store, F.build.d['storage'])
        mods = {k: storage_mod(B, M[k]) for k in ('duck', 'fx', 'lfo', 'vdac')}
        duck2 = storage_mod(B, M['duck2'], '1.2')
        steps = [
            ('all four: sound and kit run short', [mods['duck'], mods['fx'], mods['lfo'], mods['vdac']]),
            ('duck out: its fields park', [mods['lfo'], mods['vdac']]),
            ('duck back to its bits', [mods['duck'], mods['lfo']]),
            ('nothing chosen: everything parks', []),
            ('duck with a wider field', [duck2, mods['lfo']]),
            ('fx-sends alone: kit repacks', [mods['fx']]),
        ]
        prev = None
        for name, chosen in steps:
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            check(name + ': C and twin agree', not bad, '; '.join(bad))
            if name.startswith('all four'):
                why = {c.id: (drive.CODES[c.code][0], c.detail) for c in r.choices}
                check('all four: voice-dac then fx-sends refused for room',
                      why == {'duck': ('ok', ''), 'lfo-rnd': ('ok', ''), 'voice-dac': ('store', 'sound 69 56'),
                              'fx-sends': ('store', 'kit 81 64')}, why)
                d = r.placed.lfo_dsts.get('sound', 0)
                check('all four: core_lfo_dst placed for lfo-rnd, and its code an LFO destination',
                      set(r.placed.lfo_dsts) == {'sound'} and d >> 22 & 63 == 7
                      and all(int.from_bytes(e[4:], 'big') & mstore.LFO_FLAG for e in r.placed.code_entries
                              if e[:4] == r.placed.descriptors[('lfo-rnd', 'lr_a')].to_bytes(4, 'big')),
                      r.placed.lfo_dsts)
                check('all four: the host message', drive.message(29, 'sound 62 56')
                      == 'storage: sound needs 62 of 56', drive.message(29, 'sound 62 56'))
                at = F.build.tables[F.build.table['core_store_ids']]['address'] - F.ram_base
                check('all four: a new layout ID, the flashed one its ancestor',
                      ram[at:at + 4] != F.ram[at:at + 4] and ram[at + 4:at + 8] == F.ram[at:at + 4])
                d = r.placed.descriptors[('duck', 'duck_src')]
                lo = F.build.lo - F.ram_base
                check('all four: duck_src relocated to its descriptor',
                      ram[lo:lo + 4] == d.to_bytes(4, 'big') and d >> 28 == 2 and (d >> 22) & 63 == 4, hex(d))
            if name.startswith('duck out'):
                check('duck out: two parked fields', len(r.placed.state['parked']) == 2, r.placed.state['parked'])
            if name.startswith('nothing chosen'):
                check('nothing chosen: core_lfo_dst parks with lfo-rnd, and the core keeps none',
                      r.placed.lfo_dsts == {} and any(f['sym'] == mstore.LOCK_DST for f in r.placed.state['parked']))
            prev = st
        # a refusal in pass 1: a field the Rytm can't keep
        bad = storage_mod(B, {'id': 'cv', 'storage': [{'sym': 'cv1', 'scope': 'kit', 'bits': 4, 'lock': True,
                                                        'track': 'cv'}]})
        sm, ram, st = boot(exe, F, [bad, mods['lfo']], None, work)
        r = twin(F, [bad, mods['lfo']], None)
        check('a CV field is a format refusal, in C and twin',
              (sm['status'][0]['code'], r.choices[0].code) == (drive.CODE['format'],) * 2
              and not compare(F, sm, ram, st, r), sm['status'])
        # a pinned field ("offset"): placed at its bits, the others around it; kept there over the next boot
        pinned = storage_mod(B, {'id': 'pin', 'storage': [{'sym': 'pn1', 'scope': 'sound', 'bits': 4, 'offset': 40},
                                                           {'sym': 'pn2', 'scope': 'sound', 'bits': 6}]})
        sm, ram, st = boot(exe, F, [pinned, mods['lfo']], None, work)
        r = twin(F, [pinned, mods['lfo']], None)
        d = r.placed and r.placed.descriptors.get(('pin', 'pn1'))
        check('a pinned field is placed at its offset, in C and twin',
              (sm['status'][0]['code'], r.choices[0].code) == (0, 0) and not compare(F, sm, ram, st, r)
              and d is not None and d >> 28 == 1 and d & 0xFFFF == 40, (sm['status'], d and hex(d)))
        sm, ram, st2 = boot(exe, F, [pinned, mods['lfo'], mods['duck']], st, work)
        r = twin(F, [pinned, mods['lfo'], mods['duck']], st)
        check('a pinned field stays at its offset over a boot with another mod',
              not compare(F, sm, ram, st2, r) and r.placed.descriptors[('pin', 'pn1')] == d
              and r.placed.generations['sound'] == 1, sm['status'])
        # two fields pinned on the same bits: the later mod is refused, the first loads
        pin2 = storage_mod(B, {'id': 'pin2', 'storage': [{'sym': 'po1', 'scope': 'sound', 'bits': 4, 'offset': 42}]})
        sm, ram, st2 = boot(exe, F, [pinned, pin2], None, work)
        r = twin(F, [pinned, pin2], None)
        check('two fields pinned on the same bits: the later mod is refused for its offset, in C and twin',
              [(x['code'], x['detail']) for x in sm['status']] == [(0, ''), (drive.CODE['store'], 'offset 2 0')]
              and not compare(F, sm, ram, st2, r), sm['status'])
        cm, _r, _s = boot(exe, F, [pinned, pin2], None, work, check=True)
        check('the MODS page check refuses the same mod for its offset',
              [(x['code'], x['detail']) for x in cm['status']] == [(0, ''), (drive.CODE['store'], 'offset 2 0')],
              cm['status'])
        # a build whose loader does not place offsets (no drive_offsets): the twin refuses the key, as that loader
        F0 = Built(B, offsets=False)
        r = twin(F0, [pinned, mods['lfo']], None)
        check('a loader without drive_offsets: a pinned field is a format refusal in the twin',
              not F0.build.offsets and F.build.offsets and r.choices[0].code == drive.CODE['format'],
              [(c.id, c.code) for c in r.choices])
        # two mods with one storage symbol: an export clash
        clash = storage_mod(B, {'id': 'zz', 'storage': [{'sym': 'lr_a', 'scope': 'global', 'bits': 1}]})
        sm, ram, st = boot(exe, F, [mods['lfo'], clash], None, work)
        r = twin(F, [mods['lfo'], clash], None)
        check('one storage symbol in two mods: the later is refused (export)',
              sm['status'][1]['code'] == drive.CODE['export'] and not compare(F, sm, ram, st, r), sm['status'])
        # a bad .store reads as none
        sm, ram, st = boot(exe, F, [mods['lfo']], b'DLST' + bytes(80), work)
        r = twin(F, [mods['lfo']], b'DLST' + bytes(80))
        check('a bad .store is a fresh placement', not compare(F, sm, ram, st, r))
    # core-ar2 0.28: a core with extension storage; the +Drive mods' extension fields grow its RAM into the area
    for top in (False, True):                   # the files staged in the staging buffer, then in the area (as shipped)
      with Bench('analog-rytm-mk2') as B:
        F = Built(B, ext=True, stage_top=top)
        tag = ' (staged in the area)' if top else ''
        check('the made-up build keeps extension storage%s' % tag, F.build.ext is not None
              and F.build.base.ext is not None and F.build.stage_top == top
              and F.build.ram_end == F.build.ext['ram'] + F.build.ext['bytes'])
        D = desc_only(F)
        xa = storage_mod(B, {'id': 'xa', 'storage': [
            {'sym': 'xa_blob', 'scope': 'sound', 'bytes': 300},
            {'sym': 'xa_arr', 'scope': 'kit', 'bits': 7, 'count': 10},
            {'sym': 'xa_p', 'scope': 'sound', 'bits': 4}]})
        xb = storage_mod(B, {'id': 'xb', 'storage': [
            {'sym': 'xb_out', 'scope': 'pattern', 'bits': 12, 'inline': False, 'init': 5},
            {'sym': 'xb_in', 'scope': 'global', 'bits': 3, 'inline': True}]})
        xbig = storage_mod(B, {'id': 'xz', 'storage': [{'sym': 'xz_b', 'scope': 'project', 'bytes': 1 << 21}]})
        xfat = B.other('xy')
        xfat['sections']['.bss'] = {'size': 34 << 17}   # 4.25 MiB: fits the area, not past the grown RAM
        prev = None
        for name, chosen in (('extension fields placed, the RAM grown', [xa, xb]),
                             ('xa out: its extension fields park', [xb]),
                             ('xa back to its places', [xa, xb]),
                             ('a 2 MiB project blob on top', [xa, xb, xbig]),
                             ('a 4.25 MiB .bss after the grown RAM: refused for room', [xa, xb, xfat]),
                             ('nothing chosen: every field parks', [])):
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            check(name + tag + ': C and twin agree', not bad, '; '.join(bad))
            # the MODS page's check of the same set from the same .store: the boot's verdicts
            cm, _r, _s = boot(exe, F, chosen, prev, work, check=True)
            rc = drive.check(F.build, [(m['id'] + '.elemod', (json.dumps(m, indent=1) + chr(10)).encode())
                                       for m in chosen], store=prev)
            got = [(x['code'], x['detail']) for x in cm['status']]
            rd = drive.check(D, [(m['id'] + '.elemod', (json.dumps(m, indent=1) + chr(10)).encode())
                                 for m in chosen], store=prev)
            check(name + tag + ': the check on the descriptor alone (.build) gives the built image\'s verdicts and layout',
                  verdicts(rd) == verdicts(rc) and rd.end == rc.end and rd.base == rc.base,
                  (verdicts(rd), verdicts(rc), hex(rd.end), hex(rc.end)))
            check(name + tag + ': the MODS page check agrees with the boot and the twin',
                  got == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in rc.choices]
                  == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in r.choices],
                  (got, [(c.code, c.detail) for c in rc.choices]))
            if name.startswith('extension fields'):
                p = r.placed
                check('extension fields: the blob and the array outside their items, table entries for them',
                      p.ext_ram > 0 and len(p.field_entries) == 2 and r.end > F.build.lo
                      and min(v for k, v in r.base.items()) >= F.build.ext['ram'] + p.ext_ram,
                      (p.ext_ram, len(p.field_entries)))
                d = p.descriptors[('xb', 'xb_out')]
                check('extension fields: "inline": false in xpattern', d >> 28 == 11, hex(d))
            if name.startswith('a 4.25 MiB'):
                why = {c.id: drive.CODES[c.code][0] for c in r.choices}
                check('4.25 MiB .bss: xy refused for room, the extension mods load',
                      why == {'xa': 'ok', 'xb': 'ok', 'xy': 'room'}, why)
                r2 = twin(F, [xfat], None)
                check('4.25 MiB .bss alone: it loads (the room it lost went to the extension RAM)',
                      [c.id for c in r2.live] == ['xy'], [(c.id, c.why()) for c in r2.choices])
            print('    %s: ext_ram %d, loads %s, codes %s' % (name, r.placed.ext_ram if r.placed else -1,
                                                           [c.id for c in r.live],
                                                           [(c.id, drive.CODES[c.code][0], c.detail) for c in r.choices]))
            prev = st
        # a field with an "offset" in its extension record, past the 16-bit reach (store-check's sc_wide): placed
        # there with a core_ext_fields entry; one across a sector's payload is refused for its offset
        xw = storage_mod(B, {'id': 'xw', 'storage': [
            {'sym': 'xw_a', 'scope': 'project', 'bits': 7},
            {'sym': 'xw_wide', 'scope': 'project', 'bits': 32, 'inline': False, 'offset': 70000}]})
        xp = storage_mod(B, {'id': 'xx', 'storage': [
            {'sym': 'xx_p', 'scope': 'sound', 'bits': 8, 'inline': False, 'offset': 8 * mstore.EXT_PAYLOAD - 2}]})
        sm, ram, st = boot(exe, F, [xa, xw, xp], None, work)
        r = twin(F, [xa, xw, xp], None)
        bad = compare(F, sm, ram, st, r)
        f = r.placed and next((f for f in r.placed.state['fields'] if f['sym'] == 'xw_wide'), None)
        check('an extension field at its "offset" past bit 65535%s: C and twin agree, a table entry for it' % tag,
              not bad and f == {'mod': 'xw', 'sym': 'xw_wide', 'scope': 'xproject', 'offset': 70000, 'bits': 32}
              and r.placed.descriptors[('xw', 'xw_wide')] >> 28 == mstore.SC_TABLE
              and [(c.id, c.code, c.detail) for c in r.choices][1:] == [('xw', 0, ''), ('xx', drive.CODE['store'], 'offset 6 0')],
              '; '.join(bad) + ' %s %s' % (f, [(c.id, c.code, c.detail) for c in r.choices]))
    # core-ar2 0.29: cold blobs on +Drive, as flashed: placed in their cold parts, parked, back, refused past a part
    with Bench('analog-rytm-mk2') as B:
        F = Built(B, ext=True, stage_top=True, cold=True)
        check('the made-up build keeps cold storage', F.build.cold_at is not None and F.build.base.cold is not None,
              F.build.base.cold)
        D = desc_only(F)
        ca = storage_mod(B, {'id': 'ca', 'storage': [
            {'sym': 'ca_d', 'scope': 'project', 'bytes': 53000, 'cold': True},
            {'sym': 'ca_g', 'scope': 'global', 'bytes': 100, 'cold': True},
            {'sym': 'ca_p', 'scope': 'sound', 'bits': 4}]})
        cb = storage_mod(B, {'id': 'cb', 'storage': [{'sym': 'cb_g', 'scope': 'global', 'bytes': 31000, 'cold': True}]})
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
            rc = drive.check(F.build, [(m['id'] + '.elemod', (json.dumps(m, indent=1) + chr(10)).encode())
                                       for m in chosen], store=prev)
            got = [(x['code'], x['detail']) for x in cm['status']]
            rd = drive.check(D, [(m['id'] + '.elemod', (json.dumps(m, indent=1) + chr(10)).encode())
                                 for m in chosen], store=prev)
            check(name + ': the check on the descriptor alone (.build) gives the built image\'s verdicts and layout',
                  verdicts(rd) == verdicts(rc) and rd.end == rc.end and rd.base == rc.base,
                  (verdicts(rd), verdicts(rc), hex(rd.end), hex(rc.end)))
            check(name + ': the MODS page check agrees with the boot and the twin',
                  got == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in rc.choices]
                  == [(c.code, drive._cut(c.detail, drive.DETAIL).decode('utf-8', 'replace')) for c in r.choices],
                  (got, [(c.code, c.detail) for c in rc.choices]))
            if name.startswith('cold blobs placed'):
                p = r.placed
                check('cold blobs placed: kind 3 entries with their x scope, the cold layout written',
                      [e[:4].hex() for e in p.field_entries] == ['c3000000', '93000000']
                      and p.cold_layout[0] == 53000 and p.cold_layout[1] & 0xFFFF == 100 and st[4:6] == b'\x00\x06',
                      ([e.hex() for e in p.field_entries], p.cold_layout))
            if name.startswith('cz past'):
                why = {c.id: (drive.CODES[c.code][0], c.detail) for c in r.choices}
                check('cz past cglobal: ca and cb load, cz refused for cglobal',
                      why == {'ca': ('ok', ''), 'cb': ('ok', ''), 'cz': ('store', 'cglobal 264800 256000')}, why)
            print('    %s: cold_layout %s, loads %s, codes %s' % (name, r.placed.cold_layout if r.placed else None,
                                                               [c.id for c in r.live],
                                                               [(c.id, drive.CODES[c.code][0], c.detail) for c in r.choices]))
            prev = st
    # core-ar2 0.30: scene-, perf-, step- and sample-scope fields on loaded mods, as flashed: expanded, flagged
    # in their core_ext_fields entries, the core's sample identities placed with the first sample field
    with Bench('analog-rytm-mk2') as B:
        F = Built(B, ext=True, stage_top=True, cold=True, keyed=True)
        check('the made-up build keeps keyed fields', F.build.base.keeps == {'scene', 'perf', 'step', 'sample'},
              F.build.base.keeps)
        ka = storage_mod(B, {'id': 'ka', 'storage': [
            {'sym': 'ka_s', 'scope': 'scene', 'bits': 5},
            {'sym': 'ka_p', 'scope': 'perf', 'bits': 3, 'init': 2},
            {'sym': 'ka_t', 'scope': 'step', 'bits': 7},
            {'sym': 'ka_m', 'scope': 'sample', 'bits': 9}]})
        kb = storage_mod(B, {'id': 'kb', 'storage': [
            {'sym': 'kb_c', 'scope': 'sample', 'bytes': 300, 'cold': True},
            {'sym': 'kb_x', 'scope': 'kit', 'bits': 2},
            {'sym': 'kb_t', 'steps': True, 'bits': 3}]})     # the alias of "scope": "step"
        kbad = storage_mod(B, {'id': 'kc', 'storage': [{'sym': 'kc_s', 'scope': 'scene', 'bits': 4, 'count': 3}]})
        prev = None
        for name, chosen in (('keyed fields placed', [ka, kb]),
                             ('ka out: its keyed fields park', [kb]),
                             ('ka back to its places', [ka, kb]),
                             ('a scene field with a count: a format refusal', [ka, kbad]),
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
            if name.startswith('keyed fields placed'):
                p = r.placed
                flags = sorted(int.from_bytes(e[:4], 'big') & (15 << 20) for e in p.field_entries)
                check('keyed fields placed: one entry each flagged (step x2, perf, scene, sample x2 + the core\'s ids)',
                      flags == sorted([1 << 20, 1 << 20, 1 << 21, 1 << 22, 1 << 23, 1 << 23, 0])
                      and p.sample_ids and p.descriptors[('ka', 'ka_t')] >> 28 == mstore.SC_TABLE,
                      ([hex(f) for f in flags], p.sample_ids, hex(p.descriptors[('ka', 'ka_t')])))
            if name.startswith('a scene field'):
                why = {c.id: drive.CODES[c.code][0] for c in r.choices}
                check('a scene field with a count: kc refused (format), ka loads', why == {'ka': 'ok', 'kc': 'format'},
                      why)
            print('    %s: loads %s, codes %s' % (name, [c.id for c in r.live],
                                                  [(c.id, drive.CODES[c.code][0], c.detail) for c in r.choices]))
            prev = st
    # a cold blob on a build without cold storage: refused for it, as when flashed
    with Bench('analog-rytm-mk2') as B:
        F = Built(B, ext=True)
        ca = storage_mod(B, {'id': 'ca', 'storage': [{'sym': 'ca_g', 'scope': 'global', 'bytes': 100, 'cold': True}]})
        sm, ram, st = boot(exe, F, [ca, storage_mod(B, M['lfo'])], None, work)
        r = twin(F, [ca, storage_mod(B, M['lfo'])], None)
        check('no cold storage: a cold blob is refused, the others load',
              sm['status'][0]['code'] == drive.CODE['store'] and sm['status'][0]['detail'].startswith('cglobal')
              and not compare(F, sm, ram, st, r), sm['status'])
    # an array on a build without extension storage: refused for it (extension 1 0), the twin too
    with Bench('analog-rytm-mk2') as B:
        F = Built(B)
        ar = storage_mod(B, {'id': 'ar', 'storage': [{'sym': 'ar_a', 'scope': 'kit', 'bits': 3, 'count': 4}]})
        sm, ram, st = boot(exe, F, [ar, storage_mod(B, M['lfo'])], None, work)
        r = twin(F, [ar, storage_mod(B, M['lfo'])], None)
        check('no extension storage: an array is refused, the others load',
              (sm['status'][0]['code'], sm['status'][0]['detail']) == (drive.CODE['store'], 'extension 1 0')
              and not compare(F, sm, ram, st, r), sm['status'])
    # "on_request" fields (storage_requests): placed only while a living mod or the flashed build asks for them
    with Bench('analog-rytm-mk2') as B:
        F = Built(B)
        smpl = storage_mod(B, {'id': 'smpl', 'storage': [{'sym': 'sm_own', 'scope': 'global', 'bits': 5},
                                                         {'sym': 'sm_tempo', 'scope': 'project', 'bits': 16,
                                                          'on_request': True}]})
        client = storage_mod(B, {'id': 'client', 'storage': [{'sym': 'cl_x', 'scope': 'global', 'bits': 1}],
                                 'storage_requests': ['smpl:sm_tempo', 'smpl:sm_tempo']})
        lo = F.build.lo - F.ram_base

        def word(ram, i):                       # smpl's i-th relocated word (its .run is first: the longest file)
            return int.from_bytes(ram[lo + 4 * i:lo + 4 * i + 4], 'big')
        prev, seen = None, {}
        for name, chosen in (('alone, not asked for', [smpl]), ('with a requester', [smpl, client]),
                             ('requester out: parked', [smpl]), ('requester back', [smpl, client])):
            sm, ram, st = boot(exe, F, chosen, prev, work)
            r = twin(F, chosen, prev)
            bad = compare(F, sm, ram, st, r)
            d = r.placed.descriptors.get(('smpl', 'sm_tempo'))
            parked = [f['sym'] for f in r.placed.state['parked']]
            check('on_request, %s: C and twin agree' % name, not bad and all(x['code'] == 0 for x in sm['status']),
                  '; '.join(bad) or sm['status'])
            # smpl's file is the longer one with a requester's only when the layout puts it first: find it by value
            words = [word(ram, i) for i in range(4)]
            if name.startswith('alone'):
                check('on_request alone: not placed, its symbol 0', d is None and words[1] == 0
                      and words[0] == r.placed.descriptors[('smpl', 'sm_own')], [hex(w) for w in words])
            elif name.startswith('with'):
                check('on_request with a requester: placed, its symbol its descriptor',
                      d is not None and d >> 28 == 6 and d in words, (d and hex(d), [hex(w) for w in words]))
                seen['d'] = d
            elif name.startswith('requester out'):
                check('on_request, requester out: parked, values kept, its symbol 0',
                      d is None and 'sm_tempo' in parked and words[1] == 0, (parked, [hex(w) for w in words]))
            else:
                check('on_request, requester back: the same place', d == seen.get('d'), d and hex(d))
            prev = st
        # a flashed requester ('?smpl:sm_tempo' in the descriptor): a loaded smpl places the field alone
        req = B.other('flreq', storage_requests=['smpl:sm_tempo'])
        F2 = Built(B, more=[req])
        check('a flashed request is a "?mod:sym" export of its module in the descriptor',
              ('smpl', 'sm_tempo') in F2.build.base.requests, sorted(F2.build.base.requests))
        sm, ram, st = boot(exe, F2, [smpl], None, work)
        r = twin(F2, [smpl], None)
        bad = compare(F2, sm, ram, st, r)
        d = r.placed.descriptors.get(('smpl', 'sm_tempo'))
        check('on_request with a flashed requester: placed, in C and twin', not bad and d is not None,
              '; '.join(bad) or (d and hex(d)))
        # "on_request" on a lockable field, or a bad request: format refusals in C and twin
        for what, doc in (('a lockable on_request field', {'id': 'lk', 'storage': [
                              {'sym': 'lk_a', 'scope': 'sound', 'bits': 4, 'lock': True, 'on_request': True}]}),
                          ('a request that is not "mod:sym"', {'id': 'lk', 'storage': [
                              {'sym': 'lk_a', 'scope': 'global', 'bits': 1}], 'storage_requests': ['smpl-sm_tempo']})):
            bad = storage_mod(B, doc)
            sm, ram, st = boot(exe, F, [bad, smpl], None, work)
            r = twin(F, [bad, smpl], None)
            check('%s: a format refusal, in C and twin' % what,
                  (sm['status'][0]['code'], r.choices[0].code) == (drive.CODE['format'],) * 2
                  and not compare(F, sm, ram, st, r), sm['status'])
    # a build without +Drive storage still refuses it as a feature
    with Bench('analog-rytm-mk2') as B:
        out = link.link([link.Mod2(d, d['id']) for d in TD.flashed(B)], B.img)
        b = drive.load_build(out.image)
        r = drive.check(b, [('lfo.elemod', json.dumps(storage_mod(B, M['lfo'])).encode())])
        check('no +Drive storage: storage is a feature refusal', not b.store and
              (r.choices[0].code, r.choices[0].detail) == (drive.CODE['feature'], 'storage'), r.choices[0].why())
    if fails:
        print('%d failed' % len(fails))
        return 1
    print('all passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
