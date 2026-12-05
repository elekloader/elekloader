# SPDX-License-Identifier: GPL-2.0-or-later
"""The Octatrack: its file family (elek.py), its profile, whole builds (pytest,
or run with python).

Needs the stock files, which never go in the repo, named by environment
variables; a test whose inputs are missing is skipped, not passed:
  ELEKLOADER_OT_SYX   OCTATRACK_OS1.40C.syx
  ELEKLOADER_OT_BIN   OCTATRACK_OS1.40C.bin
Building mods/core-ot also needs the cross assembler (m68k-linux-gnu-as).
"""
import glob
import shutil
import json
import re
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from elekloader import devices, dsp, elek, elemod, formats, link, mkmod, patch   # noqa: E402
from elekloader.elemod import sha                                           # noqa: E402

SYX = os.environ.get('ELEKLOADER_OT_SYX', '')
BIN = os.environ.get('ELEKLOADER_OT_BIN', '')
DEV = [d for d in devices.devices() if d.key == 'octatrack'][0]
REL = DEV.releases['1.40C']


class Skip(Exception):
    pass


def need(p):
    if not p or not os.path.exists(p):
        raise Skip('missing %s' % (p or 'ELEKLOADER_OT_SYX/BIN'))
    with open(p, 'rb') as fh:
        return fh.read()


_c = {}


def stock():
    if 'st' not in _c:
        raw = need(SYX)
        _c['st'], dev, rel = formats.load(raw)
        assert dev is DEV and rel == REL
        _c['img'] = formats.main_image(_c['st'], DEV)
    return _c['st'], _c['img']


def expect(fn, *words):
    try:
        fn()
    except (elek.ElekError, formats.FormatError, elemod.ModError, patch.PatchError) as e:
        for w in words:
            assert w in str(e), 'expected %r in: %s' % (w, e)
        return str(e)
    raise AssertionError('not refused')


def bundle(sites=(), blob=b'', version=None, extra=None):
    """A format-1 mod for the Octatrack: data `sites` [(addr, new)], a blob."""
    st, img = stock()
    doc = {'elemod': 1, 'id': 'ot-test', 'version': '1', 'target': devices.target_of(DEV, REL),
           'sites': []}
    for addr, new in sites:
        o = addr - DEV.main_load
        doc['sites'].append({'addr': '0x%08x' % addr, 'len': len(new), 'kind': 'data',
                             'stock_sha256': sha(img[o:o + len(new)]), 'new': new.hex()})
    if blob:
        doc['blob'] = {'load': '0x%08x' % DEV.image_end(REL), 'len': len(blob),
                       'sha256': sha(blob), 'parts': [['hex', blob.hex()]]}
    if version:
        doc['ele3_version'] = version
    doc.update(extra or {})
    return doc


def write_mod(tmp, doc, name='ot-test.elemod'):
    p = os.path.join(tmp, name)
    with open(p, 'w') as fh:
        json.dump(doc, fh)
    return p


# ---- the file family ------------------------------------------------------------------


def test_stock_files_parse_and_agree():
    st, img = stock()
    b = formats.parse(need(BIN), DEV)
    assert st.kind == 'syx' and b.kind == 'bin' and st.device_id == 0x05
    assert st.build == '0178' and st.version == '1.40C' == b.version
    assert b.stored[3] == st.stored[3]
    assert len(img) == REL.main_len and sha(img) == REL.main_sha256


def test_the_zip_elektron_publishes_loads_as_its_os_file():
    import io
    import zipfile
    syx_raw, bin_raw = need(SYX), need(BIN)
    for members in ((('OCTATRACK_OS1.40C_dist/OCTATRACK_OS1.40C.bin', bin_raw),
                     ('OCTATRACK_OS1.40C_dist/OCTATRACK_OS1.40C.syx', syx_raw),
                     ('OCTATRACK_OS1.40C_dist/readme.txt', b'notes')),
                    (('OCTATRACK_OS1.40C.bin', bin_raw),)):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED) as z:
            for name, data in members:
                z.writestr(name, data)
        f, dev, rel = formats.load(buf.getvalue())
        assert dev is DEV and rel == REL
        assert f.kind == ('syx' if len(members) > 1 else 'bin')     # the .syx is preferred
        assert formats.main_image(f, DEV) == stock()[1]


def test_rebuilds_both_stock_files_byte_for_byte():
    syx_raw, bin_raw = need(SYX), need(BIN)
    for src in (syx_raw, bin_raw):
        f = formats.parse(src, DEV)
        out = formats.write(f, f.stored[3], DEV)
        assert out['syx'] == syx_raw and out['bin'] == bin_raw


def test_corruption_is_caught():
    raw = bytearray(need(SYX))
    raw[1000] ^= 0x01                                 # a payload bit: the checksum fails
    expect(lambda: elek.ElekFile(bytes(raw)))
    b = bytearray(need(BIN))
    b[5000] ^= 0x10                                   # a cipher bit: the card checksum fails
    expect(lambda: elek.ElekFile(bytes(b)), 'checksum')


# ---- whole builds ---------------------------------------------------------------------------


def test_data_site_and_blob_build_and_verify():
    st, img = stock()
    blob = b'\x4e\x75' + bytes(range(256)) * 4        # stands in for a loader and its payloads
    site = (0x400b5839, b'OS UPDATE!')                # the "OS UPGRADE" text, same length
    with tempfile.TemporaryDirectory() as tmp:
        p = write_mod(tmp, bundle([site], blob, version='ELEK TEST'))
        need(SYX)
        outputs, man = patch.build(SYX, [p], log=lambda *a: None)
    assert set(outputs) == {'syx', 'bin'}
    o = formats.parse(outputs['syx'], DEV)
    ob = formats.parse(outputs['bin'], DEV)
    new = formats.main_image(o, DEV)
    assert new == formats.main_image(ob, DEV)
    assert new[site[0] - DEV.main_load:][:10] == site[1]
    assert new[len(img):] == blob and len(new) == len(img) + len(blob)
    assert o.version == 'ELEK TEST' and o.build == '0178'
    assert man['output']['main']['inplace_min_gap'] is None


def test_refuses_the_protected_bootloader_copy():
    lo, hi, _why = DEV.protected[0]
    with tempfile.TemporaryDirectory() as tmp:
        p = write_mod(tmp, bundle([(0x400e18f1, b'X')]))   # the bootloader's strings
        need(SYX)
        expect(lambda: patch.build(SYX, [p], version='x', log=lambda *a: None),
               'protected')
    st, img = stock()
    bad = bytearray(img)
    bad[lo - DEV.main_load] ^= 1
    stored = formats.pack_main(bytes(bad), DEV)
    outputs = formats.write(st, stored, DEV, 'x')
    expect(lambda: formats.verify(outputs, st, bytes(bad), DEV, 'x'), 'not stock')


def test_the_kept_bytes_follow_the_stock_delays_table():
    """The profile's `keep`, against the stock image: the 16 bytes at 0x400d24d0 read zero, so
    they look free, but they follow the stock DELAY's 508-word coefficient table, which it
    reads as 0x400d1ce0 + 4 * (x >> 6) (lsr/asr #6, then lea 0x400d1ce0, twice). An index
    of 508 or more reads them (octabam #771, measured under octabam's emulator port)."""
    st, img = stock()
    (lo, hi, _why), = DEV.keep

    def at(a, n):
        return img[a - DEV.main_load:a - DEV.main_load + n]
    assert at(lo, hi - lo) == bytes(hi - lo)
    assert 0x400d1ce0 + 4 * 508 == lo and at(lo - 4, 4) != bytes(4)    # the table's last word
    assert at(0x40003528, 8).hex() == 'ec8843f9400d1ce0'      # lsr.l #6,d0; lea 0x400d1ce0,a1
    assert at(0x40003542, 8).hex() == 'ec8047f9400d1ce0'      # asr.l #6,d0; lea 0x400d1ce0,a3


def test_a_build_leaves_the_kept_bytes_stock():
    """A whole build that writes any of the kept bytes is refused, with the range and the
    reason; the same write 16 bytes on builds and verifies. A main OS whose kept bytes
    changed some other way fails the verify."""
    (lo, hi, why), = DEV.keep
    need(SYX)
    with tempfile.TemporaryDirectory() as tmp:
        for at, n in ((lo, 1812), (hi - 4, 4), (lo - 4, 8)):
            p = write_mod(tmp, bundle([(at, b'\xff' * n)]))
            expect(lambda: patch.build(SYX, [p], version='x', log=lambda *a: None),
                   'site 0x%08x writes into 0x400d24d0-0x400d24e0, which stays stock on the '
                   'Octatrack: %s' % (at, why))
        p = write_mod(tmp, bundle([(hi, b'\xff' * 1812)]))
        outputs, _man = patch.build(SYX, [p], version='x', log=lambda *a: None)
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    assert new[hi - DEV.main_load:][:1812] == b'\xff' * 1812
    assert new[lo - DEV.main_load:hi - DEV.main_load] == bytes(hi - lo)
    st, img = stock()
    bad = bytearray(img)
    bad[hi - 1 - DEV.main_load] = 1
    outputs = formats.write(st, formats.pack_main(bytes(bad), DEV), DEV, 'x')
    expect(lambda: formats.verify(outputs, st, bytes(bad), DEV, 'x'),
           '0x400d24d0-0x400d24e0', 'is not stock')


def test_fixed_code_past_the_kept_bytes_links():
    """sdk.build refuses `fixed` code over the kept bytes, with the reason. 16 bytes on, the
    same code builds, links with core-ot and verifies, and the kept bytes stay stock. A
    format-2 mod that carries a site over them anyway (as the shop's octabam-synth 363861e
    does, 1,812 bytes at 0x400d24d0) is refused by the linker."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'as'):
        raise Skip('no m68k cross assembler to build mods/core-ot')
    (lo, hi, why), = DEV.keep
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)

        def fixed(addr):
            d = os.path.join(tmp, 'kp')
            os.makedirs(d, exist_ok=True)
            with open(os.path.join(d, 'kp.s'), 'w') as fh:
                fh.write('        .text\n        moveq   #1,%d0\n        rts\n'
                         '        .long   0x4b454550\n')
            with open(os.path.join(d, 'mod.json'), 'w') as fh:
                json.dump({'id': 'kp', 'version': '1', 'device': 'octatrack', 'os': '1.40C',
                           'fixed': [{'source': 'kp.s', 'addr': '0x%08x' % addr,
                                      'symbol': 'kp_start'}], 'requires': ['core']}, fh)
            return build.build(d, SYX, tmp)
        try:
            fixed(lo)
        except build.BuildError as e:
            assert '0x400d24d0-0x400d24d8 writes into 0x400d24d0-0x400d24e0, which stays stock ' \
                   'on the Octatrack: %s' % why in str(e), str(e)
        else:
            raise AssertionError('fixed code over the kept bytes was built')
        kp, m = fixed(hi)
        assert [(s['addr'], s['len']) for s in m.sites] == [(hi, 8)]
        outputs, _man = patch.build(SYX, [core, kp], version='KEEP TEST', log=lambda *a: None)
        with open(kp) as fh:
            doc = json.load(fh)
        doc['sites'][0]['addr'] = '0x%08x' % lo           # the same zeros' hash: only the place
        moved = write_mod(tmp, doc, 'kp-moved.elemod')
        expect(lambda: patch.build(SYX, [core, moved], version='x', log=lambda *a: None),
               'kp 1 site 0x400d24d0 writes into 0x400d24d0-0x400d24e0, which stays stock on '
               'the Octatrack')
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    assert new[hi - DEV.main_load:][:8].hex() == '70014e754b454550'
    assert new[lo - DEV.main_load:hi - DEV.main_load] == bytes(hi - lo)


def test_relocatable_data_is_reached_only_through_its_references():
    """The profile's `relocatable` facts, against the stock image: the data lies in a
    protected range, each reference holds its address, and no other four bytes outside
    the protected ranges point into it, at any alignment."""
    st, img = stock()
    base = DEV.main_load
    assert DEV.relocatable
    for lo, n, refs, what in DEV.relocatable:
        assert any(plo <= lo and lo + n <= phi for plo, phi, _w in DEV.protected), what
        found = []
        for o in range(len(img) - 3):
            a = base + o
            if lo <= int.from_bytes(img[o:o + 4], 'big') < lo + n \
                    and not any(plo <= a < phi for plo, phi, _w in DEV.protected):
                found.append(a)
        assert found == list(refs), (what, [hex(a) for a in found])


def test_version_field():
    st, img = stock()
    stored = st.stored[3]
    for v in ('1', '1.40C-ELEK'):
        out = formats.write(st, stored, DEV, v)
        assert formats.parse(out['syx'], DEV).version == v
        formats.verify(out, st, img, DEV, v)
    expect(lambda: formats.write(st, stored, DEV, '1.40C-ELEKX'), '1 to 10')


def test_verify_refuses_a_changed_header():
    st, img = stock()
    out = formats.write(st, st.stored[3], DEV)
    f = formats.parse(out['syx'], DEV)
    cont = bytearray(f.container)
    cont[5] ^= 1                                       # the build code
    bad = {'syx': elek.encode_syx(bytes(cont), 5), 'bin': out['bin']}
    expect(lambda: formats.verify(bad, st, img, DEV), 'header')


# ---- linkable mods and the core -------------------------------------------------------------

PAGE, PAGES, STOCK_PAGES = 6144, 1707, 14602
PURGE_BANKS_END = 0x400254F8


def test_linkable_mods_need_the_octatrack_core():
    """The Octatrack links format-2 mods in the arena's bottom pages, with its
    own core (mods/core-ot)."""
    assert DEV.linkable() and DEV.ddr == (0x40A955E0, 0x40A955E0 + PAGE * PAGES)
    site = (0x400b5839, b'OS UPDATE!')
    st, img = stock()
    o = site[0] - DEV.main_load
    doc = {'elemod': 2, 'id': 'x', 'version': '1', 'target': devices.target_of(DEV, REL),
           'sections': {}, 'requires': ['core'],
           'sites': [{'addr': '0x%08x' % site[0], 'len': len(site[1]), 'kind': 'data',
                      'stock_sha256': sha(img[o:o + len(site[1])]), 'new': site[1].hex()}]}
    problems = link.check([link.Mod2(doc, 'x')], img)
    assert any('requires core' in p for p in problems), problems


def test_the_core_moves_the_arena_past_its_reserve():
    """Every arena write in mods/core-ot follows from one number, the pages it
    takes: the base and base + one page move up by the reserve; the page
    count, the fill limit and the clear length (one page more than the count)
    shrink by it. From 0.3 the linker computes them (the profile's `reserve`):
    each site names the value it carries, the profile's formula gives the
    stock value at 0 pages, and at 1,707 pages the bytes core 0.2 wrote. Each
    stock value is checked against the stock image."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    lo, hi = DEV.ddr
    moved = {lo: hi, lo + PAGE: hi + PAGE,                  # core 0.2's 1,707 pages
             STOCK_PAGES: STOCK_PAGES - PAGES, STOCK_PAGES + 1: STOCK_PAGES + 1 - PAGES,
             (STOCK_PAGES + 1) * PAGE: (STOCK_PAGES + 1 - PAGES) * PAGE}
    named = {lo: ('arena_base', 0), lo + PAGE: ('arena_base', PAGE),
             STOCK_PAGES: ('__arena_pages', 0), STOCK_PAGES + 1: ('__arena_fill', 0),
             (STOCK_PAGES + 1) * PAGE: ('__arena_clear', 0)}
    unit, names = DEV.reserve
    assert unit == PAGE and set(names) == {t for t, _a in named.values()}
    st, img = stock()
    seen = {}
    for s in j['sites']:
        o = int(s['addr'], 16) - DEV.main_load
        old = bytes.fromhex(s['stock'])
        assert img[o:o + len(old)] == old, s['addr']
        if s['op'] == 'ptr' and s['target'] != 'core_copy' and not s['target'].startswith(('core_wave_', 'ot_lfo_waves', 'ot_ptn_rows', 'ot_track_rows', 'ot_midi_rows', 'ot_pers_')):   # 0.11's copies and 0.28's LFO waves are not the arena
            v = int(s['stock'], 16)
            t, add = named[v]
            assert (s['target'], s.get('addend', 0)) == (t, add), s['addr']
            a, b = names[t]
            assert (a + add) & 0xFFFFFFFF == v                        # 0 pages: stock
            assert (a + b * PAGES + add) & 0xFFFFFFFF == moved[v]     # 1,707: core 0.2's
            seen[v] = seen.get(v, 0) + 1
    assert seen == {lo: 22, lo + PAGE: 1, STOCK_PAGES: 2, STOCK_PAGES + 1: 1,
                    (STOCK_PAGES + 1) * PAGE: 1}
    # The literal's 23rd use is not the arena: `cmpa.l #0x40a955e0,a2` at 0x400254f8
    # ends PURGE SAMPLES' walk over the 16 banks, which end where the arena starts
    # only by layout. Moved, the walk never ends and the unit freezes (octabam #753).
    o = PURGE_BANKS_END - DEV.main_load
    assert img[o:o + 6] == bytes.fromhex('b5fc40a955e0')
    assert all(int(s['addr'], 16) != PURGE_BANKS_END + 2 for s in j['sites'])
    calls = {s['target']: int(s['addr'], 16) for s in j['sites'] if s['op'] in ('jsr', 'jmp')}
    assert calls.pop('boot') == 0x4000050c
    mutes = {'core_mute_0x%08x' % m[0] for m in _mute_sites()}
    entries = {t for tab in ENTRY_TABLES for t in tab}
    assert set(calls) == (set(BUS_SITES) | set(STORE_SITES) | set(VOICE_SITES) | set(EDIT_SITES) | mutes
                          | entries | {'core_copy'} | {'core_note_0x%08x' % a for a in NOTE_SITES}
                          | {v[1] for v in TICK_SITES.values()} | {v[1] for v in PATTERN_SITES.values()}
                          | set(DIAL2_SITES) | {'core_trig_box'}
                          | {v[1] for v in LFO_CODE.values()} | {'core_popup'}
                          | {v[1] for v in RATE_SITES.values()} | {'core_pers_count', 'core_tstretch'} | set(FILE_SITES.values())
                          | {v[1] for v in OPENS_SITES.values()} | {v[1] for v in GUARD_SITES.values()}
                          | {'core_boot_frame', 'core_dsp_state3'} | {v[1] for v in MAP041_SITES.values()} | {v[1] for v in MAP042_SITES.values()} | {v[1] for v in START_SITES.values()}
                          | {v[1] for v in MAP043_SITES.values()}), calls


def reserve_docs(img, bss, fixed=False):
    """A core that sizes its reserve (two of core-ot's arena writes, against the linker's
    reserve symbols) or, `fixed`, one that exports arena_base as core 0.2 does; and a mod
    with `bss` bytes of RAM."""
    tgt = devices.target_of(DEV, REL)

    def site(addr, sym):
        o = addr - DEV.main_load
        return {'addr': '0x%08x' % addr, 'len': 4, 'kind': 'data', 'new': '00000000',
                'stock_sha256': sha(img[o:o + 4]), 'relocs': [[0, 'abs32', 'sym:' + sym, 0]]}
    core = {'elemod': 2, 'id': 'core', 'version': '0', 'target': tgt,
            'sections': {'.boot': {'len': 2, 'parts': [['hex', '4e75']]}},
            'sites': [site(0x4000045e, 'arena_base'), site(0x40096f82, '__arena_pages')],
            'imports': ['arena_base', '__arena_pages']}
    if fixed:
        core['symbols'] = {'arena_base': ['abs', DEV.ddr[1]]}
        core['exports'] = ['arena_base']
        core['imports'] = ['__arena_pages']
    mod = {'elemod': 2, 'id': 'ram', 'version': '0', 'target': tgt, 'requires': ['core'],
           'sections': {'.bss': {'size': bss}}}
    return core, mod


def test_the_reserve_fits_the_mods():
    """The linker sizes the reserve to the mods' RAM, in pages, for a core that imports the
    profile's reserve symbols: at least one page, and the arena's values follow. A core
    that exports arena_base (a fixed reserve, core 0.2) gets none of them, and a link
    without a sized core is as before."""
    st, img = stock()
    lo = DEV.ddr[0]
    for bss, pages in ((0, 1), (PAGE - 200, 1), (PAGE * 3, 3), (PAGE * 3 + 4, 4),
                      (PAGE * PAGES - 300, PAGES)):
        core, mod = reserve_docs(img, bss)
        ln = link.link([link.Mod2(core, 'core'), link.Mod2(mod, 'ram')], img)
        assert ln.layout['reserve'] == {'units': pages, 'end': lo + pages * PAGE}, (bss, ln.layout)
        assert ln.map['arena_base'] == lo + pages * PAGE
        assert ln.map['__arena_pages'] == STOCK_PAGES - pages
        o = 0x40096f82 - DEV.main_load
        assert struct.unpack('>I', ln.image[o:o + 4])[0] == STOCK_PAGES - pages
        o = 0x4000045e - DEV.main_load
        assert struct.unpack('>I', ln.image[o:o + 4])[0] == lo + pages * PAGE
    core, mod = reserve_docs(img, PAGE * PAGES + 4)        # past the most it may take
    expect(lambda: link.link([link.Mod2(core, 'core'), link.Mod2(mod, 'ram')], img),
           'the mods need RAM to 0x%08x, past 0x%08x' % (DEV.ddr[1] + 4, DEV.ddr[1]))
    core, mod = reserve_docs(img, 64, fixed=True)
    mods = [link.Mod2(core, 'core'), link.Mod2(mod, 'ram')]
    expect(lambda: link.link(mods, img), 'core 0 imports __arena_pages, which no given mod '
           'exports')
    core['imports'], core['sites'] = [], core['sites'][:1]
    core['sites'][0]['relocs'][0][2] = 'sym:arena_base'
    ln = link.link([link.Mod2(core, 'core'), link.Mod2(mod, 'ram')], img)
    assert 'reserve' not in ln.layout and '__arena_pages' not in ln.map
    assert ln.map['arena_base'] == DEV.ddr[1]               # the fixed core's own


def test_the_run_hash_is_the_images_and_only_the_core_boot_names_it():
    """`__run_hash`, the hash a core takes of its copy of the RAM image (core-ot 0.7.1): the
    linker computes it over exactly the bytes `.boot` copies (a rolling x33 over the 32-bit
    words from 5381), it changes with any byte of them, and the core's `.boot` is where it is
    resolved: a `.run` section or a table entry that refers to it is refused, because it is
    part of what the hash covers; a site is not, and may name it."""
    st, img = stock()
    tgt = devices.target_of(DEV, REL)
    o = 0x4000045e - DEV.main_load

    def docs(run, run_reloc=False, entry=False, site=False):
        core = {'elemod': 2, 'id': 'core', 'version': '0', 'target': tgt,
                'sections': {'.boot': {'align': 4, 'parts': [['hex', '00000000' + '4e75']]}},
                'relocs': [['.boot', 0, 'abs32', 'sym:__run_hash', 0]],
                'imports': ['__run_hash'], 'collections': {'ev_t': {'entry': 4}}}
        mod = {'elemod': 2, 'id': 'ram', 'version': '0', 'target': tgt, 'requires': ['core'],
               'sections': {'.run': {'align': 4, 'parts': [['hex', run.hex()]]}},
               'symbols': {'t': ['.run', 0]}}
        if run_reloc:
            mod['relocs'] = [['.run', 4, 'abs32', 'sym:__run_hash', 0]]
        if entry:
            mod['contribute'] = [{'to': 'ev_t', 'data': '00000000',
                                  'relocs': [[0, 'abs32', 'sym:__run_hash', 0]]}]
        if site:
            mod['sites'] = [{'addr': '0x4000045e', 'len': 4, 'kind': 'data', 'new': '00000000',
                             'stock_sha256': sha(img[o:o + 4]),
                             'relocs': [[0, 'abs32', 'sym:__run_hash', 0]]}]
        return [link.Mod2(core, 'core'), link.Mod2(mod, 'ram')]

    def hash_of(ln):                                    # written out again, not link.run_hash
        at = ln.layout['run_load'] - DEV.main_load
        h = 5381
        for i in range(at, at + ln.layout['ddr'][1] - ln.layout['ddr'][0], 4):
            h = (h * 33 + int.from_bytes(ln.image[i:i + 4], 'big')) % 2 ** 32
        return h
    seen = set()
    for run in (bytes(8), bytes(7) + b'', b'' + bytes(7), bytes(range(1, 9)) * 5):
        ln = link.link(docs(run), img)
        h = ln.map['__run_hash']
        assert h == hash_of(ln), run
        at = ln.layout['boot'][0] - DEV.main_load
        assert ln.image[at:at + 4] == struct.pack('>I', h)           # the immediate .boot compares with
        assert h not in seen
        seen.add(h)
    # the core alone: the image is its tables' zero entry
    ln = link.link(docs(bytes(4))[:1], img)
    assert ln.layout['ddr'][1] - ln.layout['ddr'][0] == 4 and ln.map['__run_hash'] == hash_of(ln)
    # a .run and a table entry that name it are refused; a site that names it links
    expect(lambda: link.link(docs(bytes(8), run_reloc=True), img),
           'ram 0: .run+0x4 refers to __run_hash, which nothing defines')
    expect(lambda: link.link(docs(bytes(8), entry=True), img),
           'ram 0: an entry of ev_t refers to __run_hash, which nothing defines')
    ln = link.link(docs(bytes(8), site=True), img)
    assert ln.image[o:o + 4] == struct.pack('>I', ln.map['__run_hash'])


# The hook bus (core-ot 0.2): each site, the instruction it replaces, and its event.
BUS_SITES = {
    'core_tick': (0x40061e94, '4eb940031970', 'ev_tick'),        # jsr 0x40031970, sys loop kind 5
    'core_draw_gate': (0x40013cae, '2a79400b9710', 'ev_draw'),   # movea.l 0x400b9710,a5, compositor
    'core_key': (0x40061dc8, '4eb940031734', 'ev_key'),          # jsr key(code, pressed), kind 1
    'core_enc': (0x40061e00, '4eb940031944', 'ev_enc'),          # jsr enc(encoder, delta), kind 2
    'core_midi': (0x40005572, '20720c004e90', 'ev_midi'),        # the MIDI thread's handler call
    'core_frame': (0x4000d94e, '4ab946104d08', 'ev_frame'),      # tst.l 0x46104d08, frame interrupt
    # core-ot 0.4: jmp sites (each stub replays what it displaced and goes back to stock itself)
    'core_frame_end': (0x4000d9a6, '4cd77fff4fef00fc', 'ev_frame_end'),       # the frame interrupt's epilogue
    'core_midi_out': (0x40010bd0, '246f001c4ab9460ba978', 'ev_midi_out'),     # midi_send past its prologue
    'core_midi_out_rt': (0x400108c4, '40c246fc2700', 'ev_midi_out_rt'),       # the priority sender
    # core-ot 0.5: the frame's head, the transport, main's end, the 120 Hz tick
    'core_frame_begin': (0x4000aad0, '4fefff0448d77fff', 'ev_frame_begin'),   # the frame interrupt's entry
    'core_t_start': (0x4009c3d4, '23c0800065b8', 'ev_transport'),             # move.l d0,PLAYING (1): start
    'core_t_resume': (0x4009c4d4, '23c0800065b8', 'ev_transport'),            # the same, resume
    'core_t_stop': (0x4009f5c6, '23c0800065b8', 'ev_transport'),              # the same (2), the STOP routine
    'core_main_end': (0x4001fc96, '4eb940098a2c', 'ev_boot_done'),            # main's last init call
    'core_tick120': (0x40055966, '4e92588f60f0', 'ev_tick120'),               # the key-repeat task's step
}
# The sites that are jmps (a stub replays what it displaced and goes back to stock itself); the
# others are jsrs. ev_idle shares core_main_end's site with ev_boot_done, so it is no site's event.
JMP_SITES = {'core_frame_end', 'core_midi_out', 'core_midi_out_rt', 'core_frame_begin', 'core_t_start',
             'core_t_resume', 'core_t_stop', 'core_tick120'}
# Where each jmp stub goes back to: the instruction after the site. The same numbers are mod.json's
# defsym, so the stubs and the sites cannot drift apart.
JMP_BACK = {'T_START_NEXT': 'core_t_start', 'T_RESUME_NEXT': 'core_t_resume', 'T_STOP_NEXT': 'core_t_stop',
            'FRAME_BEGIN_NEXT': 'core_frame_begin'}
# The project's lifecycle (core-ot 0.6, store.s): each site, the bytes it displaces, its event, and
# where its stub goes back to (a jmp site; the jsr site and the one that ends in the rts it displaces
# have none). The census and the displaced bytes are octabam's STORE module's (MIT).
STORE_SITES = {
    'core_job_switch': (0x4008485e, '7192722db280', None, 'JOB_SWITCH_NEXT'),     # mvz.b (a2),d0 ; moveq ; cmp
    'core_job_loop': (0x4008484e, '4879460d17ce', 'ev_project', 'JOB_LOOP_NEXT'),  # pea the engine queue
    'core_loadall': (0x40090504, '4feffeb848d77cfc', 'ev_banks_load', 'LOADALL_NEXT'),
    'core_loadmask': (0x400905d4, '4feffeb848d77cfc', 'ev_banks_load', 'LOADMASK_NEXT'),
    'core_bankw': (0x400917c8, '4e56febc48d73cfc', 'ev_banks_write', 'BANKW_NEXT'),
    'core_bankw_mid': (0x400918aa, '45f9400e21e0', 'ev_banks_write', 'BANKW_MID_NEXT'),
    'core_pstore': (0x4008ee74, '4e56fdd048d73cfc', 'ev_project_store', 'PSTORE_NEXT'),
    'core_preload': (0x4008f180, '4e56fdd048d73cfc', 'ev_project_reload', 'PRELOAD_NEXT'),
    'core_tocs1': (0x4000faf0, '2f0a2f022f3c0008ed80', 'ev_cs1_bank', 'TOCS1_NEXT'),
    'core_fromcs1': (0x40025808, '4eb94000fbb4', 'ev_cs1_bank', None),
    'core_partsaved': (0x4004a9c4, '4cd70c1c4fef00144e75', 'ev_part_saved', None),
    'core_partclear': (0x4004a9d0, '4feffff048d70c0c', 'ev_part_cleared', 'PARTCLEAR_NEXT'),
}
STORE_TABLES = ('core_projdata', 'core_carddata', 'ot_sram', 'ot_settings')

# Instructions the converted octabam mods of irpina/octabam2elemod v1.0 hook in the same
# routines (TUNER, CC FEEDBACK, CC MAP, the USB audio mods, USB MIDI): the bus keeps clear
# of every one, so those files link with core 0.2 as they did with 0.1.
V10_NEIGHBOURS = ((0x40056c72, 6), (0x4000d99a, 6), (0x4000d9a0, 6), (0x4005595c, 6),
                  (0x400d64a0, 4), (0x4001e606, 6), (0x40059ef0, 6), (0x40010bc8, 8), (0x400108b0, 6),
                  (0x4000b2c8, 6))      # SYNTH's po_stop: not a transport stop, but its bytes (0.5 keeps clear)


def test_the_core_bus_sites():
    """core-ot 0.2's hook bus: each site replaces whole stock instructions, has the
    collection for its event, keeps clear of the v1.0 conversions' sites, and the
    draw site goes through the gate placed in a free image area (the OS composes
    the screen twice before the boot site, before .run is in the reserve)."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    sites = {s['target']: s for s in j['sites'] if s['op'] in ('jsr', 'jmp') and s['target'] != 'boot'}
    for target, (addr, stock_hex, event) in BUS_SITES.items():
        s = sites[target]
        n = len(stock_hex) // 2
        assert (int(s['addr'], 16), s['stock']) == (addr, stock_hex), target
        assert s['op'] == ('jmp' if target in JMP_SITES else 'jsr'), target
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, target
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (target, note)
        assert j['collections'][event] == 4, event
        for a, m in V10_NEIGHBOURS:
            assert not (a < addr + n and addr < a + m), (target, hex(a))
    # ev_idle is called by the stub that calls ev_boot_done; every other event has a site of its own
    assert sorted(j['collections']) == sorted({e for _a, _s, e in BUS_SITES.values()} | {'ev_idle'}
                                              | V043_EVENTS | {k for k in j.get('std', {}).values() if k.startswith('std_')}
                                              | {v[2] for v in STORE_SITES.values() if v[2]}
                                              | set(STORE_TABLES) | {v[2] for v in VOICE_SITES.values()}
                                              | {v[2] for v in EDIT_SITES.values()} | {'ev_mute'}
                                              | {v[2] for tab in ENTRY_TABLES for v in tab.values()}
                                              | {'ev_copy', 'ev_midi_note_sent', 'ev_track_length', 'ev_pattern_wrap',
                                                 'ev_rec_length', 'ev_track_pattern', 'ev_card_cmd', 'ev_task_switch',
                                                 'ev_track_tab_draw', 'ev_card_done', 'ev_settings_load',
                                                 'ev_lfo_step', 'ev_trig_box_draw', 'ev_bank_copied',
                                                 'ot_lfo_waves', 'ev_popup', 'ev_play_increment',
                                                 'ot_ptn_rows', 'ot_track_rows', 'ot_midi_rows',
                                                 'ot_pers_label', 'ot_pers_get', 'ot_pers_set', 'ev_tstretch', 'ev_file', 'ev_track_double',
                                                 'ev_setup_open', 'ev_pattern_check', 'ev_fx_choose',
                                                 'ev_boot_frame', 'ev_track_start', 'ev_dsp_feed1', 'ev_engine_job', 'ev_tempo', 'ev_scene_load', 'ev_card', 'ev_usb_disk', 'ev_preview', 'ev_rec_cmd', 'ev_page', 'ev_track_select', 'ev_window', 'ev_crossfader', 'ev_tempo_set', 'ev_pattern_select', 'ev_pattern_edited', 'ev_arr_mode', 'ev_arr_row', 'ev_track_play'})
    assert j['collections']['ev_idle'] == 4
    for sym, target in JMP_BACK.items():       # a jmp stub goes back to the instruction after its site
        addr, stock_hex, _ev = BUS_SITES[target]
        assert int(j['defsym'][sym], 16) == addr + len(stock_hex) // 2, sym
    # the key-repeat site displaces `jsr (a2) ; addq.l #4,sp ; bra.s loop`: its stub goes to the loop head
    addr, stock_hex, _ev = BUS_SITES['core_tick120']
    assert bytes.fromhex(stock_hex[:8]) == bytes.fromhex('4e92588f') and stock_hex[8:10] == '60'
    disp = int(stock_hex[10:12], 16) - 256
    assert int(j['defsym']['TICK120_LOOP'], 16) == addr + 6 + disp
    assert int(j['defsym']['IDLE_INIT'], 16) == int(BUS_SITES['core_main_end'][1][4:], 16)   # replayed
    assert int(j['defsym']['PLAYING'], 16) == 0x800065b8
    (fx,) = j['fixed']
    at = int(fx['addr'], 16)
    assert any(a <= at and at + 24 <= b for a, b in DEV.image_free)
    assert at + 24 == DEV.image_free[0][1]          # the run's end: its start is octabam's SPECTRUM's


def test_the_core_store_sites():
    """core-ot 0.6's lifecycle sites: each displaces whole stock instructions, no branch in the
    image lands inside one, a jmp stub goes back to the instruction after its site, and none meets
    the v1.0 conversions' bytes, the intercepts' or the bus's. Every reference to a wrapped routine
    is a jsr's operand: a wrapper keeps one return slot, and an indirect entry would pass it by."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        icpt = [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(fh)['sites']]
    st, img = stock()
    sites = {s['target']: s for s in j['sites'] if s['op'] in ('jsr', 'jmp')}
    taken = [(a, len(h) // 2) for a, h, _e in BUS_SITES.values()] + icpt + list(V10_NEIGHBOURS)
    inside = {}
    for target, (addr, stock_hex, event, back) in STORE_SITES.items():
        s, n = sites[target], len(stock_hex) // 2
        assert (int(s['addr'], 16), s['stock']) == (addr, stock_hex), target
        assert s['op'] == ('jsr' if target == 'core_fromcs1' else 'jmp'), target
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, target
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (target, note)
        if back:
            assert int(j['defsym'][back], 16) == addr + n, target
        if event:
            assert j['collections'][event] == 4, event
        for a, m in taken:
            assert not (a < addr + n and addr < a + m), (target, hex(a))
        for t in range(addr + 1, addr + n):
            inside[t] = target
    assert int(j['defsym']['JOB_LOOP'], 16) == STORE_SITES['core_job_loop'][0]
    assert int(j['defsym']['ENGINE_Q'], 16) == 0x460d17ce
    assert int(j['defsym']['FROMCS1_FN'], 16) == int(STORE_SITES['core_fromcs1'][1][4:], 16)
    for t in STORE_TABLES:
        assert j['collections'][t] == 4, t
    for o in range(0, len(img) - 6, 2):         # bra/bsr/bcc, jmp/jsr absolute or pc-relative
        w = struct.unpack('>H', img[o:o + 2])[0]
        pc, tgt = DEV.main_load + o, None
        if w & 0xf000 == 0x6000:
            d8 = w & 0xff
            if d8 == 0:
                tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            elif d8 == 0xff:
                tgt = pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
            else:
                tgt = pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
        elif w in (0x4ef9, 0x4eb9):
            tgt = struct.unpack('>I', img[o + 2:o + 6])[0]
        elif w in (0x4efa, 0x4eba):
            tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
        assert tgt not in inside, (hex(pc), hex(tgt), inside.get(tgt))
    for target in ('core_loadall', 'core_loadmask', 'core_bankw', 'core_pstore', 'core_preload'):
        pat, k, refs = struct.pack('>I', STORE_SITES[target][0]), 0, 0
        while True:
            k = img.find(pat, k)
            if k < 0:
                break
            assert img[k - 2:k] == bytes.fromhex('4eb9'), (target, hex(DEV.main_load + k))
            refs += 1
            k += 1
        assert refs, target


# The voice events (core-ot 0.7, voice.s): each site, the bytes it displaces, its event and where its stub
# goes back to. Every site is a jmp whose stub replays what it displaced. The routines are octabam's
# (SYNTH, MUTE MODES, TEMPO SYNC, PLOCKS P2, the recorder fixes; MIT); each site is the instruction beside
# the one they detour where irpina/octabam2elemod v1.0's SYNTH and FLEX SEEKBIND hold it.
VOICE_SITES = {
    'core_v_start': (0x4000c63c, '41f946104d0c', 'ev_voice_start', 'V_START_NEXT'),      # lea 0x46104d0c,a0
    'core_v_release': (0x4000b4f6, '183980001828' '1f440076', 'ev_voice_release', 'V_REL_NEXT'),
    'core_v_kill': (0x40006862, '2001e7882040', 'ev_voice_kill', 'V_KILL_NEXT'),        # move.l d1,d0 ; lsl.l #3,d0 ; movea.l d0,a0
    'core_v_bind': (0x4000f4dc, '254d0004' '254c0008', 'ev_voice_bind', 'V_BIND_NEXT'),  # move.l a5,4(a2) ; move.l a4,8(a2)
    'core_v_seek': (0x4000f82c, '266f0032' '27480038', 'ev_voice_seek', 'V_SEEK_BUMP'),  # movea.l 50(sp),a3 ; move.l a0,56(a3)
    'core_v_trig': (0x4000c59e, '200c44c06b70', 'ev_trig_apply', 'V_TRIG_LONG'),        # move.l a4,d0 ; move.w d0,ccr ; bmi
    'core_dsp_trig': (0x40004c72, '7003c0816738', 'ev_dsp_trig', 'V_FLAGS_TRIG'),       # moveq #3,d0 ; and.l d1,d0 ; beq
    'core_dsp_record': (0x40004d40, '14280dbc' '4882' '35420038', 'ev_dsp_record', 'V_REC_NEXT'),
}
# What v1.0's SYNTH (po_retrig, po_rel, po_kill, po_assign, po_machwin, po_machlist) and FLEX SEEKBIND
# (the counter, the same-sample test) write in the same routines: the voice events keep clear of every byte.
V10_VOICE = ((0x4000c634, 8), (0x4000b51a, 8), (0x4000685c, 6), (0x400795ba, 8), (0x40079816, 8),
             (0x4005a848, 8), (0x4000f834, 8), (0x4000f8cc, 6))
# What the stubs and voice.s's comments rely on in the stock image: the track and the flags in the
# registers and frame slots the stubs read, and where they go back to.
VOICE_FACTS = (
    (0x4000c634, '226f0072' '10309800'),     # a1 = the track, d0 = the command byte (what octabam's po_retrig replaces)
    (0x4000c642, '11809800'),                # the start stub goes back here: move.b d0,0x46104d0c(a1.l)
    (0x4000b4dc, '242f0072' '20312c00' '08000006' '660c'),  # d2 = the track, d0 = its mailbox word, bit 6 set
    (0x4000b500, '1a398000' '1829'),         # the release bytes are read next (after the stub)
    (0x40006824, '222f000c'),                # d1 = the track (the argument of the routine at 0x40006820)
    (0x40006844, '40c2' '46fc2700'),         # the routine raises the interrupt level to 7 ...
    (0x4000685c, '4200' '13808800'),         # ... clears the voice's byte in the CF voice array (SYNTH's site)
    (0x40006868, '45f01a01'),                # the kill stub goes back here
    (0x4000f474, '222f0040'),                # the binder: 64(sp) is the track
    (0x4000f478, '243c000000a8'),            # the voice struct is 168 bytes
    (0x4000f484, 'd5fc800049d8'),            # at 0x800049d8
    (0x4000f568, '1f440037'),                # 55(sp) is the same-sample flag
    (0x4000f834, '52aa0090' '25480098'),     # the counter's bump (FLEX SEEKBIND's site) follows the seek stub
    (0x4000f83c, '202f0038'),                # a veto goes back here
    (0x4000c42c, '200c' '08000006' '6600016a'),   # a4 = the trig's flags: bit 6 skips the restore
    (0x4000c5a4, '222f0072'),                # the join's long continuation reads the track from 114(sp)
    (0x4000c614, '220c' '08010001'),         # and the short one goes on
    (0x40004c70, '7315'),                    # d1 = the byte at (a5)
    (0x40004cb0, '44c1' '660a'),             # the no-trig exit tests d1's bit 2
    (0x40004d38, '2044' 'd1fc80000110'),     # a0 = 0x80000110 + the track (d4)
    (0x40004d4a, '2045' '7110'),             # the writer goes on
)


def test_the_core_voice_sites():
    """core-ot 0.7's voice events: each site displaces whole stock instructions, no branch in the image
    lands inside one, its stub goes back to the instruction after, and none meets a byte the v1.0
    conversions (SYNTH, FLEX SEEKBIND), the bus, the store or the intercepts write. voice.s relies on
    registers and frame slots whose stock instructions are checked here."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        icpt = [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(fh)['sites']]
    st, img = stock()
    sites = {s['target']: s for s in j['sites'] if s['op'] in ('jsr', 'jmp')}
    taken = ([(a, len(h) // 2) for a, h, _e in BUS_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in STORE_SITES.values()] + icpt + list(V10_NEIGHBOURS)
             + list(V10_VOICE))
    inside = {}
    for target, (addr, stock_hex, event, back) in VOICE_SITES.items():
        s, n = sites[target], len(stock_hex) // 2
        assert (int(s['addr'], 16), s['stock']) == (addr, stock_hex), target
        assert s['op'] == 'jmp', target
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, target
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (target, note)
        assert j['collections'][event] == 4, event
        assert int(j['defsym'][back], 16) == addr + n, target
        for a, m in taken:
            assert not (a < addr + n and addr < a + m), (target, hex(a))
        for t in range(addr + 1, addr + n):
            inside[t] = target
    events = [v[2] for v in VOICE_SITES.values()]
    assert len(set(events)) == len(events) == 8                          # each event has a site of its own
    # the stubs that go somewhere else than past their site
    d = {k: int(v, 16) for k, v in j['defsym'].items()}
    assert d['V_SEEK_NEXT'] == d['V_SEEK_BUMP'] + 8                       # the counter's pair of stores
    assert d['V_TRIG_SKIP'] == 0x4000c59e + 4 + 2 + 0x70                  # the bmi's target
    assert d['V_FLAGS_NONE'] == 0x40004c72 + 4 + 2 + 0x38                 # the beq's target
    assert d['DSPCMD'] == 0x46104d15
    for addr, h in VOICE_FACTS:
        o = addr - DEV.main_load
        assert img[o:o + len(h) // 2].hex() == h, hex(addr)
    for o in range(0, len(img) - 6, 2):         # bra/bsr/bcc, jmp/jsr absolute or pc-relative
        w = struct.unpack('>H', img[o:o + 2])[0]
        pc, tgt = DEV.main_load + o, None
        if w & 0xf000 == 0x6000:
            d8 = w & 0xff
            if d8 == 0:
                tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            elif d8 == 0xff:
                tgt = pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
            else:
                tgt = pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
        elif w in (0x4ef9, 0x4eb9):
            tgt = struct.unpack('>I', img[o + 2:o + 6])[0]
        elif w in (0x4efa, 0x4eba):
            tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
        assert tgt not in inside, (hex(pc), hex(tgt), inside.get(tgt))
    # core.h's voice locations are ones the image uses as absolute addresses
    with open(os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack', 'core.h')) as fh:
        src = fh.read().lower()
    for a in (0x46104d15, 0x46c80354, 0x800049d8):
        assert ('0x%08xu' % a) in src or ('0x%xu' % a) in src, hex(a)
        pat = struct.pack('>I', a)
        assert any(img[i:i + 4] == pat and (img[i - 1] & 0x3f) == 0x39 for i in range(2, len(img) - 3)), hex(a)


def test_the_voice_probe_links():
    """tests/fixtures/octatrack-voice with core-ot 0.7: its handlers are the entries of the eight voice
    tables (two on ev_voice_start, in order); core-ot alone has none."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', 'octatrack-voice'), SYX, tmp)
        assert not m.imports, m.imports
        alone = link.link([core], img)
        ln = link.link([core, elemod.load_any(probe)], img)

    def table(ln, name, n):
        o = ln.layout['run_load'] + (ln.tables[name][0] - DEV.ddr[0]) - DEV.main_load
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    for _a, _s, t, _b in VOICE_SITES.values():
        assert alone.tables[t][1] == core_own().get(t, 0), t
    assert mods_words(ln, 'ev_voice_start') == [ln.map['pr_start'], ln.map['pr_start2']]
    for t, fn in (('ev_voice_release', 'pr_release'), ('ev_voice_kill', 'pr_kill'), ('ev_voice_bind', 'pr_bind'),
                  ('ev_voice_seek', 'pr_seek'), ('ev_trig_apply', 'pr_trig'), ('ev_dsp_trig', 'pr_dsp_trig'),
                  ('ev_dsp_record', 'pr_dsp_record')):
        assert table(ln, t, 2) == (ln.map[fn], 0), t


# core-ot 0.8 (edit.s, screen.s, and one site each in voice.s and bus.s): each site, the bytes it
# displaces, its event and the defsym its stub goes back to (None: it returns, or goes elsewhere).
# The routines are octabam's (KITS, PLOCKS P2, VARISPEED, CXOSC, BATCH BUGFIXES, MIDI SCENES, MIDI PART
# STATE, BRAIN, BUFFER SAVER, STORE, MUTE MODES, BOOT TRACE, REC THRESHOLD, REC TRIG MUTE, SCENES P2; MIT).
DIAL_BYTES = '206b00304a88660641f9400479b4'    # movea.l 48(a3),a0 ; tst.l a0 ; bne.s ; lea 0x400479b4,a0
EDIT_SITES = {
    'core_clip_pcopy': (0x40026eb0, '202f0004223c00008ed8', 'ev_clip', 'CL_PCOPY_NEXT'),
    'core_clip_psnap': (0x40026ef0, '202f000841ef0004', 'ev_clip', 'CL_PSNAP_NEXT'),
    'core_clip_pstore': (0x4002b9b0, '4feffff048d7041c', 'ev_clip', 'CL_PSTORE_NEXT'),
    'core_clip_tcopy': (0x40029754, '4fefffe448d73c1c', 'ev_clip', 'CL_TCOPY_NEXT'),
    'core_clip_tstore': (0x4002b654, '4fefffbc48d77cfc', 'ev_clip', 'CL_TSTORE_NEXT'),
    'core_partsave': (0x4004a908, '4fefffec48d70c1c', 'ev_part_saving', 'PARTSAVE_NEXT'),
    'core_partreload': (0x4004aab4, '4fefffe048d70c3c', 'ev_part_reload', 'PARTRELOAD_NEXT'),
    'core_psel_begin': (0x400621da, '4eb940020898', 'ev_part_select', None),       # jsr memcpy
    'core_psel_done': (0x40062216, '4eb9400326a0' '42a7' '4eb940078850', 'ev_part_select', 'PSEL_NEXT'),
    'core_pinit': (0x40005638, '4fefffa848d77cfc', 'ev_part_init', 'PINIT_NEXT'),
    'core_pinit_end': (0x40005a38, '2f4a005c4cd77cfc', 'ev_part_init', 'PINIT_END_NEXT'),
    'core_projinit': (0x400909d8, '2f0a42a74eb94000fd34', 'ev_project_init', 'PROJINIT_NEXT'),
    'core_v_reset': (0x40006820, '2f0a2f02222f000c', 'ev_voice_reset', 'V_RESET_NEXT'),
    'core_boot_early': (0x40000512, '4eb94000f938', 'ev_boot_early', None),        # jsr the SRAM init
    'core_icon': (0x4004bee2, '41f9400c0cb8', 'ev_track_icon', 'ICON_NEXT'),
    'core_icon_draw': (0x4004c00c, '7003b08c6618', 'ev_track_icon_draw', None),
    'core_dial_fx2': (0x4003786a, DIAL_BYTES + '2f032f132f09', 'ev_setup_dial', 'DIAL_FX2_NEXT'),
    'core_dial_fx1': (0x40037c06, DIAL_BYTES + '2f032f132f09', 'ev_setup_dial', 'DIAL_FX1_NEXT'),
    'core_dial_amp': (0x4003690c, DIAL_BYTES + '2f052f132f09', 'ev_setup_dial', 'DIAL_AMP_NEXT'),
}
# core-ot 0.22: the same widget call in SRC / NOTE SETUP (record in a4) and MIDI ARP SETUP (flags 0).
DIAL2_SITES = {
    'core_dial_src': (0x40036698, '206c00304a88660641f9400479b4' '2f052f142f09', 0x400366ac, '7183'),   # mvz.b d3,d0
    'core_dial_arp': (0x4007a1ec, DIAL_BYTES + '2f062f1342a7', 0x4007a200, '7184'),                    # mvz.b d4,d0
    'core_dial_ctrl': (0x4004e382, '226effcc206900304a88660441fa9624', 0x4004e392, '4879'),         # 0.26: pea canvas
}
EDIT_JSR = ('core_psel_begin', 'core_boot_early')
# Routines a 0.8 stub wraps (a return slot each: entered again before they return, the slot is lost).
EDIT_WRAPPED = ('core_clip_pcopy', 'core_clip_psnap', 'core_clip_pstore', 'core_clip_tcopy', 'core_clip_tstore',
                'core_partreload')
# What v1.0's conversions write in the same routines or their callers: SCENES P2's two page-2 loads beside
# the FX dials, MIDI SCENES' Part Save and Reload calls. The 0.8 sites keep clear of every byte.
V10_EDIT = ((0x40037840, 8), (0x40037bdc, 8), (0x4002dcd4, 6), (0x4002dd12, 6), (0x4002dd56, 6),
            (0x4005e05a, 6))
# What the stubs rely on in the stock image.
EDIT_FACTS = (
    (0x4002ba76, '2f02' '4879460bf218' '4ebaff30'),     # the pattern undo pushes two longs, calls the store ...
    (0x4002ba94, '4280' '241f' '4e75'),                 # ... whose return is CL_PUNDO_RET; its "nothing" exit
    (0x4002baaa, '2f2f0004' '4879460c8122' '4ebafefa' '7001'),   # the pattern paste: two longs, then d0 = 1
    (0x4002b95e, '2f022f03' '4879460bf218' '4ebafcea'), # the track undo pushes three longs (return CL_TUNDO_RET)
    (0x4002b980, '4280' '241f' '261f' '4e75'),          # its "nothing" exit
    (0x4002b996, '2f2f00082f2f0008' '4879460c8122' '4ebafcae' '7001'),   # the track paste
    (0x40029936, '6000fe1c'),                           # the track snapshot reaches the copy by a bra
    (0x4004aad4, '4280'), (0x4004abbe, '7001'),         # Part Reload: d0 0 with no saved copy, 1 reloaded
    (0x400621a6, '528a' '7312'),                        # a2 -> the new Part's number
    (0x400621d6, '486efff7'),                           # the old Part's machines go to -9(fp)
    (0x40062224, '588f'),                               # the long pushed for the page refresh is dropped here
    (0x40005a20, '6716'),                               # the initialiser's only way to its end site
    (0x40006830, '45faffee'),                           # the voice reset recurses through its own entry
    (0x4000050c, '4eb940001e50'),                       # core's boot site, the instruction before
    (0x4004bede, '49f18a00'),                           # a4 = the box's state
    (0x4004c012, '486a0031' '2f0b'),                    # state 3's glyph at (a3, 49(a2))
    (0x4004c024, '4e95' '4fef0010'),                    # the blit, through a5
    (0x40037846, '1c10'), (0x40037be2, '1c10'),         # d6 = the FX2 and FX1 knob's value
    (0x4003787e, '7d06' '2f06' '2f04'), (0x40037c1a, '7d06' '2f06' '2f04'), (0x40036920, '7d06' '2f06' '2f04'),
)


def test_the_core_edit_sites():
    """core-ot 0.8's sites: each displaces whole stock instructions, no branch from outside it lands
    inside, its stub goes back past it, and none meets a byte of the v1.0 conversions, the bus, the
    store, the voice events or the intercepts. Every reference to a routine a stub wraps is a call
    or a branch to its entry. The stubs' stock facts are checked."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        icpt = [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(fh)['sites']]
    st, img = stock()
    sites = {s['target']: s for s in j['sites'] if s['op'] in ('jsr', 'jmp')}
    taken = ([(a, len(h) // 2) for a, h, _e in BUS_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in STORE_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in VOICE_SITES.values()]
             + icpt + list(V10_NEIGHBOURS) + list(V10_VOICE) + list(V10_BUILDERS) + list(V10_EDIT))
    inside, owner = {}, {}
    for target, (addr, stock_hex, event, back) in EDIT_SITES.items():
        s, n = sites[target], len(stock_hex) // 2
        assert (int(s['addr'], 16), s['stock']) == (addr, stock_hex), target
        assert s['op'] == ('jsr' if target in EDIT_JSR else 'jmp'), target
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, target
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (target, note)
        assert j['collections'][event] == 4, event
        if back:
            assert int(j['defsym'][back], 16) == addr + n, target
        for a, m in taken:
            assert not (a < addr + n and addr < a + m), (target, hex(a))
        for t in range(addr, addr + n):
            owner[t] = target
            if t > addr:
                inside[t] = target
    d = {k: int(v, 16) for k, v in j['defsym'].items()}
    assert (d['CL_PUNDO_RET'], d['CL_PUNDO_NONE']) == (0x4002ba82, 0x4002ba94)
    assert (d['CL_TUNDO_RET'], d['CL_TUNDO_NONE']) == (0x4002b96c, 0x4002b980)
    assert d['ICON_GLYPH3'] == 0x4004c012 and d['ICON_DONE'] == 0x4004c02a == 0x4004c00c + 6 + 0x18
    assert d['ICON_CACHE'] == int(EDIT_SITES['core_icon'][1][4:], 16)
    assert d['DIAL_WIDGET'] == int(DIAL_BYTES[-8:], 16)
    for sym, site, k in (('PSEL_MEMCPY', 'core_psel_begin', 0), ('PSEL_REDRAW', 'core_psel_done', 0),
                         ('PSEL_PAGE', 'core_psel_done', 8), ('PROJINIT_FN', 'core_projinit', 4),
                         ('BOOT_SRAM_INIT', 'core_boot_early', 0)):
        h = EDIT_SITES[site][1]
        assert h[2 * k:2 * k + 4] == '4eb9' and d[sym] == int(h[2 * k + 4:2 * k + 12], 16), sym
    for addr, h in EDIT_FACTS:
        o = addr - DEV.main_load
        assert img[o:o + len(h) // 2].hex() == h, hex(addr)
    wrapped = {EDIT_SITES[t][0]: t for t in EDIT_WRAPPED}
    for o in range(0, len(img) - 6, 2):         # bra/bsr/bcc, jmp/jsr absolute or pc-relative
        w = struct.unpack('>H', img[o:o + 2])[0]
        pc, tgt = DEV.main_load + o, None
        if w & 0xf000 == 0x6000:
            d8 = w & 0xff
            if d8 == 0:
                tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            elif d8 == 0xff:
                tgt = pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
            else:
                tgt = pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
        elif w in (0x4ef9, 0x4eb9):
            tgt = struct.unpack('>I', img[o + 2:o + 6])[0]
        elif w in (0x4efa, 0x4eba) or w & 0xf1ff == 0x41fa or w == 0x487a:
            tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            assert not (tgt in wrapped and (w & 0xf1ff == 0x41fa or w == 0x487a)), (hex(pc), wrapped.get(tgt))
        if tgt in inside:                       # a site's own branches (a dial's bne) go with it
            assert owner.get(pc) == inside[tgt], (hex(pc), hex(tgt), inside[tgt])
    for addr, t in wrapped.items():
        pat, k = struct.pack('>I', addr), 0
        while True:
            k = img.find(pat, k)
            if k < 0:
                break
            assert img[k - 2:k] == bytes.fromhex('4eb9'), (t, hex(DEV.main_load + k))
            k += 1


def test_the_edit_probe_links():
    """tests/fixtures/octatrack-edit with core-ot 0.8: its handlers are the entries of the eleven 0.8
    tables; core-ot alone has none. (The probe's runs in ot_emu are in the pull request.)"""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', 'octatrack-edit'), SYX, tmp)
        assert not m.imports, m.imports
        alone = link.link([core], img)
        ln = link.link([core, elemod.load_any(probe)], img)

    def table(ln, name, n):
        o = ln.layout['run_load'] + (ln.tables[name][0] - DEV.ddr[0]) - DEV.main_load
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    events = sorted({v[2] for v in EDIT_SITES.values()})
    assert len(events) == 11
    for t in events:
        assert alone.tables[t][1] == 0, t
    for t, fn in (('ev_clip', 'ed_clip'), ('ev_part_saving', 'ed_part_saving'), ('ev_part_reload', 'ed_part_reload'),
                  ('ev_part_select', 'ed_part_select'), ('ev_part_init', 'ed_part_init'),
                  ('ev_project_init', 'ed_project_init'), ('ev_voice_reset', 'ed_voice_reset'),
                  ('ev_boot_early', 'ed_boot_early'), ('ev_track_icon', 'ed_track_icon'),
                  ('ev_track_icon_draw', 'ed_track_icon_draw'), ('ev_setup_dial', 'ed_setup_dial')):
        assert table(ln, t, 2) == (ln.map[fn], 0), t


# core-ot 0.9 (mute.s): every copy of a live mute word into the Part, `move.l dN,0x100b14d4` (audio)
# or `0x100b14d8` (MIDI), but the project load's range check (0x4000fe6c, 0x4000fe82: a constant) and
# the project init's two clears (0x40025ac2, 0x40025ac8).
MUTE_NOT = (0x4000fe6c, 0x4000fe82)


def _mute_sites():
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mute.s')) as fh:
        return [(int(a, 16), int(r[1]), int(k), int(d, 16))
                for a, r, k, d in re.findall(r'MUTE\s+(0x[0-9a-f]+), (d\d), (\d), (0x[0-9a-f]+)', fh.read())]


def test_the_core_mute_sites():
    """core-ot 0.9's ev_mute: its 30 sites are every copy of a live mute word into the Part in the image
    (each right after the live store, in the same register), each a whole 6-byte instruction no branch
    lands inside, clear of every other site of core, its companions and the v1.0 conversions."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        icpt = [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(fh)['sites']]
    st, img = stock()
    sites = _mute_sites()
    assert len(sites) == 30 and len({a for a, *_ in sites}) == 30
    assert j['collections']['ev_mute'] == 4
    js = {int(s['addr'], 16): s for s in j['sites'] if s['target'].startswith('core_mute_')}
    assert sorted(js) == sorted(a for a, *_ in sites)
    found = set()
    for dst in (0x100b14d4, 0x100b14d8):        # the census: move.l dN,abs.l to a Part copy
        pat = struct.pack('>I', dst)
        k = 0
        while True:
            k = img.find(pat, k)
            if k < 0:
                break
            op = struct.unpack('>H', img[k - 2:k])[0]
            if op & 0xf1ff == 0x21c0 or op & 0xfff8 == 0x23c0:
                found.add(DEV.main_load + k - 2)
            k += 1
    assert found - set(MUTE_NOT) == set(js), sorted(hex(a) for a in found ^ set(js))
    taken = ([(a, len(h) // 2) for a, h, _e in BUS_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in STORE_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in VOICE_SITES.values()]
             + [(a, len(h) // 2) for a, h, _e, _b in EDIT_SITES.values()]
             + icpt + list(V10_NEIGHBOURS) + list(V10_VOICE) + list(V10_BUILDERS) + list(V10_EDIT))
    inside = {}
    for addr, reg, kind, dst in sites:
        stock_hex = '%04x%08x' % (0x23c0 | reg, dst)
        assert js[addr]['stock'] == stock_hex and js[addr]['op'] == 'jmp', hex(addr)
        assert js[addr]['target'] == 'core_mute_0x%08x' % addr
        assert (dst == 0x100b14d8) == (kind == 1)
        o = addr - DEV.main_load
        assert img[o:o + 6].hex() == stock_hex, hex(addr)
        live = img[o - 6:o].hex()                # the live store just before, the same register
        assert (live == '%04x%08x' % (0x23c0 | reg, 0x8000000c if kind else 0x80000008)
                or img[o - 2:o].hex() == '%04x' % (0x2480 | reg)), (hex(addr), live)   # or move.l dN,(a2)
        ok, note = elemod.insn_check(img, addr, 6, DEV)
        assert ok, (hex(addr), note)
        for a, m in taken:
            assert not (a < addr + 6 and addr < a + m), (hex(addr), hex(a))
        for t in range(addr + 1, addr + 6):
            inside[t] = addr
    for o in range(0, len(img) - 6, 2):         # no branch lands inside a site
        w = struct.unpack('>H', img[o:o + 2])[0]
        pc, tgt = DEV.main_load + o, None
        if w & 0xf000 == 0x6000:
            d8 = w & 0xff
            if d8 == 0:
                tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            elif d8 == 0xff:
                tgt = pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
            else:
                tgt = pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
        elif w in (0x4ef9, 0x4eb9):
            tgt = struct.unpack('>I', img[o + 2:o + 6])[0]
        assert tgt not in inside, (hex(pc), hex(tgt))


# core-ot 0.10 (seq.s): four routines' entries, each an observer whose stub replays the entry and goes on.
SEQ_SITES = {
    'core_part_apply': (0x40009e00, '4fefffb448d77cfc', 'ev_part_apply'),     # lea -76(sp) ; movem.l
    'core_chain_add': (0x4009c634, '2f02242f0008', 'ev_chain_add'),          # move.l d2,-(sp) ; move.l 8(sp),d2
    'core_seq_reset': (0x400a10c8, '4fefffdc48d77c3c', 'ev_seq_reset'),
    'core_midi_panic': (0x4009f288, '4fefffec48d70c1c', 'ev_midi_panic'),
    'core_ui_tick': (0x40056c28, '2039460d1e6c', 'ev_ui_tick'),               # 0.15: move.l 0x460d1e6c,d0
    'core_part_apply_heavy': (0x40009094, '4fefff9848d77cfc', 'ev_part_apply'),   # 0.21
    'core_tempo_open': (0x40059ef8, '487aca3648780005', 'ev_tempo_open'),     # 0.21: pea (pc) ; pea 5
    'core_knob_draw': (0x400467a4, '4fefffd048d70cfc', 'ev_knob_draw'),       # 0.23
    'core_leds': (0x400136a8, '4fefffec48d73c04', 'ev_leds'),                 # 0.24: the LED flush
}
# core-ot 0.25: the trig mode box drawer's one way out (movem.l (sp) ; lea 44(sp) ; rts).
TRIG_BOX_SITE = (0x400453f8, '4cd77cfc4fef002c')


def _branch_target(img, o):
    """The target of a bra/bsr/bcc, an absolute jmp/jsr, or a pc-relative jmp/jsr/lea/pea at offset o."""
    w = struct.unpack('>H', img[o:o + 2])[0]
    pc = DEV.main_load + o
    if w & 0xf000 == 0x6000:
        d8 = w & 0xff
        if d8 == 0:
            return pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
        if d8 == 0xff:
            return pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
        return pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
    if w in (0x4ef9, 0x4eb9):
        return struct.unpack('>I', img[o + 2:o + 6])[0]
    if w in (0x4efa, 0x4eba) or w == 0x487a or w & 0xf1ff == 0x41fa:
        return pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
    return None


def _branch_into(img, o, inside):
    """The site a real branch at offset o lands inside, or None. A raw word scan also reads operand
    words; a hit counts only if o starts an instruction (elemod.insn_check's sweeps land on it)."""
    tgt = _branch_target(img, o)
    if tgt not in inside:
        return None
    pc = DEV.main_load + o
    isa = DEV.decoder()
    n = isa.decode(isa.reader(img, DEV.main_load)(pc), pc).length
    ok, _note = elemod.insn_check(img, pc, n, DEV)
    return inside[tgt] if ok else None


def _taken_before_seq():
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        icpt = [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(fh)['sites']]
    return ([(a, len(h) // 2) for a, h, _e in BUS_SITES.values()]
            + [(a, len(h) // 2) for a, h, _e, _b in STORE_SITES.values()]
            + [(a, len(h) // 2) for a, h, _e, _b in VOICE_SITES.values()]
            + [(a, len(h) // 2) for a, h, _e, _b in EDIT_SITES.values()]
            + [(m[0], 6) for m in _mute_sites()]
            + icpt + list(V10_NEIGHBOURS) + list(V10_VOICE) + list(V10_BUILDERS) + list(V10_EDIT))


def check_entry_sites(table, source):
    """Sites at a routine's whole entry: stock bytes, whole instructions, the stub replays them and
    jumps past, clear of every other site, no branch inside. (A reference to the entry itself, a call
    or a `lea` for an indirect one, reaches the stub: these are observers, not wrappers.)"""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    src = ''
    for f in sorted(glob.glob(os.path.join(ROOT, 'mods', 'core-ot', '*.s'))):   # a stub may live in any of them
        with open(f) as fh:
            src += fh.read()
    st, img = stock()
    sites = {s['target']: s for s in j['sites']}
    taken = _taken_before_seq() + [(a, len(h) // 2) for t2 in ENTRY_TABLES if t2 is not table
                                   for a, h, _e in t2.values()]
    inside = {}
    for target, (addr, stock_hex, event) in table.items():
        n = len(stock_hex) // 2
        s = sites[target]
        assert (int(s['addr'], 16), s['stock'], s['op']) == (addr, stock_hex, 'jmp'), target
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, target
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (target, note)
        assert j['collections'][event] == 4, event
        body = src[src.index(target + ':'):].split('.globl')[0]
        assert re.search(r'jmp\s+0x%08x' % (addr + n), body), target
        for a, m in taken:
            assert not (a < addr + n and addr < a + m), (target, hex(a))
        for t in range(addr + 1, addr + n):
            inside[t] = target
    for o in range(0, len(img) - 6, 2):
        assert _branch_into(img, o, inside) is None, hex(DEV.main_load + o)


def test_the_core_seq_sites():
    """core-ot 0.10's sites (seq.s): each a routine's whole entry; its stub replays it and goes on past it; clear of every other site."""
    check_entry_sites(SEQ_SITES, 'seq.s')


def probe_tables(fixture, pairs):
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', fixture), SYX, tmp)
        assert not m.imports, m.imports
        alone = link.link([core], img)
        ln = link.link([core, elemod.load_any(probe)], img)
    own = core_own()
    for t, fn in pairs:
        assert alone.tables[t][1] == own.get(t, 0), t
        assert mods_words(ln, t) == [ln.map[fn]], t


def test_the_seq_probe_links():
    """tests/fixtures/octatrack-seq with core-ot 0.12: its handlers are the entries of the six tables."""
    probe_tables('octatrack-seq', (('ev_part_apply', 'sq_part_apply'), ('ev_chain_add', 'sq_chain_add'),
                                   ('ev_seq_reset', 'sq_seq_reset'), ('ev_midi_panic', 'sq_midi_panic'),
                                   ('ev_track_length', 'sq_track_length'), ('ev_pattern_wrap', 'sq_pattern_wrap'),
                                   ('ev_rec_length', 'sq_rec_length'), ('ev_track_pattern', 'sq_track_pattern'),
                                   ('ev_ui_tick', 'sq_ui_tick'), ('ev_card_cmd', 'sq_card_cmd'),
                                   ('ev_task_switch', 'sq_task_switch'), ('ev_track_tab_draw', 'sq_tab_draw'),
                                   ('ev_card_done', 'sq_card_done'), ('ev_settings_load', 'sq_settings_load'),
                                   ('ev_lfo_step', 'sq_lfo_step'), ('ev_bank_copied', 'sq_bank_copied')))


# core-ot 0.11 (held.s): the held-step editor's entry, the pattern data's copies (octabam EVENTS' 22
# places: 11 `jsr memcpy`, 11 `lea memcpy,aN` whose operand becomes core_copy) and the MIDI tracks' notes.
HELD_SITES = {
    'core_edit_held': (0x400508e4, '4fefffb048d77cfc', 'ev_edit_held'),
    'core_scene_knob': (0x40053498, '4fefffdc48d71cfc', 'ev_scene_knob'),    # 0.20
    'core_arp_knob': (0x4007a2ec, '4fefffdc48d71cfc', 'ev_arp_knob'),        # 0.21
}
NOTE_SITES = {0x4009fbb2: 1, 0x4009fcfa: 0}          # mvs.b 0x400d807c,dN after midi_send
COPY_JSR = (0x400267e8, 0x40026884, 0x40026ece, 0x40026f5e, 0x40027764, 0x40027834, 0x4002924c, 0x40029280,
            0x40029316, 0x40029352, 0x40029980)
COPY_LEA = {0x40029550: 4, 0x4002a426: 4, 0x40029652: 4, 0x4002978e: 4, 0x4002b370: 2, 0x4002b42e: 2,
            0x4002b4b2: 4, 0x4002b692: 4, 0x4002b9da: 2, 0x4003de14: 3, 0x4003e036: 3}
MEMCPY = 0x40020898


def test_the_core_dial2_sites():
    """core-ot 0.22: two more SETUP windows' widget calls become ev_setup_dial sites: stock bytes, the
    stub goes on to the value's push (the register it writes back), no branch inside, clear of every
    other site. Every call of the stock widget with this shape in the image is now a site."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {x['target']: x for x in j['sites']}
    inside = {}
    for t, (a, h, nxt, valpush) in DIAL2_SITES.items():
        n = len(h) // 2
        o = a - DEV.main_load
        assert img[o:o + n].hex() == h and a + n == nxt, t
        assert img[o + n:o + n + 2].hex() == valpush, t
        assert (int(by[t]['addr'], 16), by[t]['stock'], by[t]['op']) == (a, h, 'jmp')
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, (t, note)
        for k in range(a + 1, a + n):
            inside[k] = t
    widget = [DEV.main_load + k - 2 for k in range(len(img) - 4) if img[k:k + 4] == bytes.fromhex('400479b4')
              and img[k - 2:k] == bytes.fromhex('41f9')]
    sites = {v[0] for v in EDIT_SITES.values() if v[2] == 'ev_setup_dial'} | {v[0] for v in DIAL2_SITES.values()}
    covered = {a + 8 for a in sites}                            # the lea is 8 bytes into each site
    assert set(widget) - covered == {0x4003ce40, 0x4003f5ee}, sorted(map(hex, set(widget) - covered))
    o = 0x4004e38e - DEV.main_load                              # the CTRL pages' widget is a pc-relative lea
    assert img[o:o + 4].hex() == '41fa9624' and _branch_target(img, o) == 0x400479b4
    for o in range(0, len(img) - 6, 2):
        hit = _branch_into(img, o, inside)
        assert hit is None or inside.get(DEV.main_load + o) == hit, hex(DEV.main_load + o)   # its own bne


def test_the_core_trig_box_site():
    """core-ot 0.25: the trig mode box drawer (0x40044920, its prologue saves the same registers) leaves
    only through 0x400453f8 (restore, lea, rts); the site is stock, whole, not entered past its start,
    and clear of every other site."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    a, h = TRIG_BOX_SITE
    o = a - DEV.main_load
    assert img[o:o + 10].hex() == h + '4e75'
    assert img[0x40044920 - DEV.main_load:0x40044928 - DEV.main_load].hex() == '4fefffd448d77cfc'
    by = {int(x['addr'], 16): x for x in j['sites']}
    assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, 'core_trig_box')
    assert j['collections']['ev_trig_box_draw'] == 4
    taken = _taken_before_seq() + [(b, len(x) // 2) for t2 in ENTRY_TABLES for b, x, _e in t2.values()]
    for b, m in taken:
        assert not (b < a + 8 and a < b + m), hex(b)
    inside = {k: 'trig_box' for k in range(a + 1, a + 8)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)


def test_the_core_held_sites():
    """core-ot 0.11's sites: the held editor's entry (as the 0.10 entries; its six encoder records point
    at it); the copies: each `jsr memcpy` and each `lea memcpy,aN` (whose register the routine calls)
    is stock and becomes core_copy; the two note sites are `mvs.b 0x400d807c,dN` right after
    `jsr midi_send`, whole, with no branch inside, clear of every other site."""
    check_entry_sites(HELD_SITES, 'held.s')
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(s['addr'], 16): s for s in j['sites']}
    recs = [k for k in range(len(img) - 3) if img[k:k + 4] == struct.pack('>I', 0x400508e4)]
    assert [DEV.main_load + k for k in recs] == [0x400beddc + 22 * n for n in range(6)]
    recs = [k for k in range(len(img) - 3) if img[k:k + 4] == struct.pack('>I', 0x40053498)]
    assert [DEV.main_load + k for k in recs] == [0x400bae86 + 22 * n for n in range(7)]
    refs = [DEV.main_load + k for k in range(2, len(img) - 3) if img[k:k + 4] == struct.pack('>I', 0x400467a4)]
    code = [a - 2 for a in refs if a < 0x400d3000]
    assert code == [0x4002fa1a, 0x4002faba, 0x4002fb58]       # RECORDING SETUP: two jsr, one lea (then jsr (a3))
    assert all(0x400d3000 <= a < 0x400d6000 for a in refs if a >= 0x400d3000) and len(refs) - 3 >= 20   # descriptors
    recs = [k for k in range(len(img) - 3) if img[k:k + 4] == struct.pack('>I', 0x4007a2ec)]
    assert [DEV.main_load + k for k in recs] == [0x400cfbca + 22 * n for n in range(7)]
    o = 0x40053a5c - DEV.main_load                           # the scene knob returns nothing (this exit, or a tail jmp)
    assert img[o:o + 10].hex() == '4cd71cfc' '4fef0024' '4e75'
    for a in COPY_JSR:
        o = a - DEV.main_load
        assert img[o:o + 6].hex() == '4eb940020898', hex(a)
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jsr', '4eb940020898', 'core_copy')
    for a, reg in COPY_LEA.items():
        o = a - DEV.main_load
        assert img[o:o + 6].hex() == '%04x40020898' % (0x41f9 | reg << 9), hex(a)
        s = by[a + 2]
        assert (s['op'], s['stock'], s['target']) == ('ptr', '40020898', 'core_copy'), hex(a)
        call = '%04x' % (0x4e90 | reg)               # jsr (aN) follows in the routine
        assert img[o + 6:o + 400].hex().find(call) >= 0, hex(a)
    assert j['collections']['ev_copy'] == 4 and j['collections']['ev_midi_note_sent'] == 4
    taken = _taken_before_seq() + [(a, len(h) // 2) for t2 in ENTRY_TABLES for a, h, _e in t2.values()]
    inside = {}
    for a, reg in NOTE_SITES.items():
        o = a - DEV.main_load
        stock_hex = '%04x400d807c' % (0x7139 | reg << 9)
        assert img[o:o + 6].hex() == stock_hex and img[o - 6:o].hex() == '4eb940010bc8', hex(a)
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', stock_hex, 'core_note_0x%08x' % a)
        ok, note = elemod.insn_check(img, a, 6, DEV)
        assert ok, (hex(a), note)
        for t in range(a + 1, a + 6):
            inside[t] = a
    for a in list(COPY_JSR) + [x + 2 for x in COPY_LEA] + list(NOTE_SITES):
        n = 4 if a - 2 in COPY_LEA else 6
        for b, m in taken:
            assert not (b < a + n and a < b + m), (hex(a), hex(b))
    for o in range(0, len(img) - 6, 2):
        assert _branch_into(img, o, inside) is None, hex(DEV.main_load + o)


def test_the_held_probe_links():
    """tests/fixtures/octatrack-held with core-ot 0.11: its handlers are the entries of the three tables."""
    probe_tables('octatrack-held', (('ev_edit_held', 'hd_edit_held'), ('ev_copy', 'hd_copy'),
                                    ('ev_midi_note_sent', 'hd_note_sent'), ('ev_scene_knob', 'hd_scene_knob'),
                                    ('ev_tempo_open', 'hd_tempo_open'), ('ev_arp_knob', 'hd_arp_knob'),
                                    ('ev_knob_draw', 'hd_knob_draw'), ('ev_leds', 'hd_leds'),
                                    ('ev_trig_box_draw', 'hd_trig_box')))


# core-ot 0.12 (seq.s): the sequencer tick's per-track advance (the length a track wraps at) and the
# master pattern's wrap. Each site replays its instructions and goes on past them.
TICK_SITES = {
    0x400a3d88: ('73817100b081', 'core_tlen_0x400a3d88', 'ev_track_length'),   # mvz.b d1 ; mvs.b d0 ; cmp.l d1,d0
    0x400a3ea8: ('73817100b081', 'core_tlen_0x400a3ea8', 'ev_track_length'),
    0x400a44f4: ('43f980006634', 'core_pattern_wrap', 'ev_pattern_wrap'),       # lea 0x80006634,a1
    0x40006e18: ('262f00806706', 'core_rec_length', 'ev_rec_length'),         # move.l 128(sp),d3 ; beq.s (0.13)
    0x40015284: ('72ffb2806606', 'core_card_cmd', 'ev_card_cmd'),             # moveq #-1,d1 ; cmp.l ; bne.s (0.16)
    0x40000566: ('203980006900', 'core_task_switch', 'ev_task_switch'),       # move.l 0x80006900,d0 (0.16)
    0x40040146: ('7004b08c667a', 'core_tab_draw', 'ev_track_tab_draw'),       # moveq #4,d0 ; cmp.l a4,d0 ; bne.s (0.17)
    0x40015632: ('42b9460bae18', 'core_card_done', 'ev_card_done'),           # clr.l 0x460bae18 (0.18)
    0x4001f338: ('4fef000c241f', 'core_setload_0x4001f338', 'ev_settings_load'),   # lea 12(sp) ; move.l (sp)+,d2
    0x4001f3d4: ('4fef000c241f', 'core_setload_0x4001f3d4', 'ev_settings_load'),
    0x40003c2e: ('dcab0018a184', 'core_lfo_0x40003c2e', 'ev_lfo_step'),      # add.l 24(a3),d6 ; move.l acc,d4 (0.19)
    0x4000cfc8: ('dcab0018a184', 'core_lfo_0x4000cfc8', 'ev_lfo_step'),
    0x4008ee48: ('4fef000c4a80', 'core_bankcopy_0x4008ee48', 'ev_bank_copied'),   # lea 12(sp) ; tst.l d0 (0.27)
    0x4008f154: ('4fef000c4a80', 'core_bankcopy_0x4008f154', 'ev_bank_copied'),
}


# core-ot 0.28 (lfo.s): LFO waves mods add. Slots 19-31 of the wave table, both WAVE counts, the
# label formatter's entry and the WAVE cell's icon test.
LFO_TABLE, LFO_COUNTS = 0x400d6210, (0x400d38ac, 0x400d4218)
LFO_CODE = {
    0x4003be4c: ('202f00087213', 'core_wave_label'),        # move.l 8(sp),d0 ; moveq #19,d1 (the entry)
    0x4004693c: ('7013b08265000166', 'core_wave_cell'),     # moveq #19,d0 ; cmp.l d2,d0 ; bcs.w
}


def test_the_core_lfo_wave_sites():
    """core-ot 0.28's sites: slots 19-31 are SAW's padding and only data sites; both counts are 19 and
    data; the two code sites are stock, whole, entered only at their start; with no wave contributed
    the linked counts stay 19, with the probe's two they are 21 and slots 19-20 run core's stubs."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    word = lambda a: struct.unpack('>I', img[a - DEV.main_load:a - DEV.main_load + 4])[0]
    assert [word(LFO_TABLE + 4 * k) for k in range(19, 32)] == [0x400038bc] * 13
    assert len({word(LFO_TABLE + 4 * k) for k in range(19)}) > 10        # stock's own waves
    for k in range(19, 32):
        s = by[LFO_TABLE + 4 * k]
        assert (s['op'], s['target'], s['stock']) == ('ptr', 'core_wave_%d' % k, '400038bc')
    for a in LFO_COUNTS:
        assert word(a) == 19
        assert (by[a]['op'], by[a]['target'], by[a]['addend']) == ('ptr', 'ot_lfo_waves_n', 19)
    inside = {}
    for a, (stock_hex, target) in LFO_CODE.items():
        n = len(stock_hex) // 2
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', stock_hex, target)
        o = a - DEV.main_load
        assert img[o:o + n].hex() == stock_hex
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, (target, note)
        for k in range(a + 1, a + n):
            inside[k] = target
    for o in range(0, len(img) - 6, 2):
        assert _branch_into(img, o, inside) is None, hex(DEV.main_load + o)
    assert j['collections']['ot_lfo_waves'] == 4
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-lfo-wave'), SYX, tmp)[0])
    for mods, n in (([core], 19), ([core, probe], 21)):
        ln = link.link(mods, img)
        lw = lambda a: struct.unpack('>I', ln.image[a - DEV.main_load:a - DEV.main_load + 4])[0]
        assert [lw(a) for a in LFO_COUNTS] == [n, n]
        assert [lw(LFO_TABLE + 4 * k) for k in range(19, 32)] == [ln.map['core_wave_%d' % k] for k in range(19, 32)]


# core-ot 0.29 (popup.s, popup.c): ev_popup at the popup list opener's entry.
POPUP_SITE = (0x4006d94c, '4fefffdc48d71cfc')   # lea -36(sp) ; movem.l d2-d7/a2-a4,(sp)


def test_the_core_popup_site():
    """core-ot 0.29's site: the opener's whole first two instructions, stock, entered only at its start
    (17 jsr callers and one lea a0 caller, every one at the entry); no octabam v1.0 or other OT mod byte
    there; the body continues past it; the probe subscribes and links."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    a, h = POPUP_SITE
    n = len(h) // 2
    s = {int(x['addr'], 16): x for x in j['sites']}[a]
    assert (s['op'], s['stock'], s['target']) == ('jmp', h, 'core_popup')
    o = a - DEV.main_load
    assert img[o:o + n].hex() == h
    ok, note = elemod.insn_check(img, a, n, DEV)
    assert ok, note
    assert img.count(bytes.fromhex('4eb94006d94c')) == 17 and img.count(bytes.fromhex('41f94006d94c')) == 1
    inside = {k: 'core_popup' for k in range(a + 1, a + n)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    for x in V10_NEIGHBOURS:
        assert not (x[0] < a + n and a < x[0] + x[1]), hex(x[0])
    import re
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'popup.s')).read()
    assert re.search(r'jmp\s+0x%08x' % (a + n), src)
    assert j['collections']['ev_popup'] == 4
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-popup'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    at = ln.tables['ev_popup'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['pp_popup'], 0)


# core-ot 0.30 (rate.s, rate.c): ev_play_increment beside REPITCH's 0x40004100.
RATE_SITES = {
    0x40004072: ('202b002460000090', 'core_inc_reuse'),    # move.l 36(a3),d0 ; bra.w 0x40004108
    0x40004108: ('287980001c80', 'core_inc'),              # movea.l 0x80001c80,a4 (both paths meet)
}
REPITCH_RATE = (0x40004100, 8)                              # octabam REPITCH v1.0's, and Modwerk's site


def test_the_core_rate_sites():
    """core-ot 0.30's sites: stock, whole, the reuse path's branch landing on the meeting site's start,
    nothing branching inside either, both clear of REPITCH's 8 bytes (the shop's v1.0 mod); the probe
    links."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    inside = {}
    for a, (h, target) in RATE_SITES.items():
        n = len(h) // 2
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        o = a - DEV.main_load
        assert img[o:o + n].hex() == h
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, (target, note)
        r, m = REPITCH_RATE
        assert not (r < a + n and a < r + m), hex(a)
        for k in range(a + 1, a + n):
            inside[k] = target
    o = 0x40004076 - DEV.main_load                          # the reuse path's bra.w lands on core_inc's site
    assert _branch_target(img, o) == 0x40004108
    o = REPITCH_RATE[0] - DEV.main_load                     # REPITCH's bytes: movclr ; asr ; the store
    assert img[o:o + 8].hex() == 'a1c0eca027400024'
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    assert j['collections']['ev_play_increment'] == 4
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-rate'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    at = ln.tables['ev_play_increment'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['rp_inc'], 0)


# core-ot 0.31: PATTERN SETTINGS' panes as tables. Each pane's 28-byte header: +0 the row count,
# +24 the rows (24 bytes each); core contributes stock's six rows to each table.
PSET_PANES = {'ot_ptn_rows': ([0x400d0f44], 0x400d1228),
              'ot_track_rows': ([0x400d0f60 + 28 * t for t in range(8)], 0x400d12b8),
              'ot_midi_rows': ([0x400d105c + 28 * t for t in range(8)], 0x400d1420)}


def test_the_core_pattern_settings_rows():
    """core-ot 0.31: every pane header's count (6) and rows pointer are ptr sites on its table; core's
    own entries are stock's rows byte for byte, first; linked alone each table holds stock's six at the
    headers' new pointer, and with the probe the audio panes count 7."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    word = lambda im, a: struct.unpack('>I', im[a - DEV.main_load:a - DEV.main_load + 4])[0]
    for tab, (headers, rows) in PSET_PANES.items():
        assert j['collections'][tab] == 24
        for h in headers:
            assert word(img, h) == 6 and word(img, h + 24) == rows
            assert (by[h]['op'], by[h]['target']) == ('ptr', tab + '_n')
            assert (by[h + 24]['op'], by[h + 24]['target']) == ('ptr', tab)
        mine = [c for c in j['contribute'] if c['to'] == tab]
        assert [bytes.fromhex(c['data']) for c in mine] == [
            img[rows + 24 * i - DEV.main_load:rows + 24 * (i + 1) - DEV.main_load] for i in range(6)]
        assert all(c['order'] == -1000000 for c in mine)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-pset'), SYX, tmp)[0])
    for mods, extra in (([core], 0), ([core, probe], 1)):
        ln = link.link(mods, img)
        for tab, (headers, rows) in PSET_PANES.items():
            n = 6 + (extra if tab == 'ot_track_rows' else 0)
            at = ln.tables[tab][0]
            o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
            assert ln.image[o:o + 144] == img[rows - DEV.main_load:rows + 144 - DEV.main_load], tab
            for h in headers:
                assert (word(ln.image, h), word(ln.image, h + 24)) == (n, at), (tab, hex(h))


# core-ot 0.32 (pers.s): PERSONALIZE's three parallel arrays as tables, their operands ptr sites.
PERS_ARRAYS = {'ot_pers_label': (0x400b2a34, [0x40068efe]), 'ot_pers_get': (0x400b2a74, [0x40068f0a]),
               'ot_pers_set': (0x400b2ac0, [0x40069022, 0x4006903e, 0x40069056])}
PERS_COUNT = (0x40068fb2, '720f92802f01')            # moveq #15,d1 ; sub.l d0,d1 ; move.l d1,-(sp)


def test_the_core_personalize_rows():
    """core-ot 0.32: every operand naming one of the arrays is a ptr site on its table and the only
    reference; core's entries are stock's 16, first; the count site is stock, whole, not branched into;
    linked alone the tables hold stock's arrays where the operands now point."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    word = lambda im, a: struct.unpack('>I', im[a - DEV.main_load:a - DEV.main_load + 4])[0]
    dis = DEV.decoder()
    for tab, (arr, ops) in PERS_ARRAYS.items():
        assert j['collections'][tab] == 4
        for a in ops:
            assert word(img, a) == arr and (by[a]['op'], by[a]['target']) == ('ptr', tab)
        assert img.count(struct.pack('>I', arr)) == len(ops), tab
        mine = [c for c in j['contribute'] if c['to'] == tab]
        assert [bytes.fromhex(c['data']) for c in mine] == [
            img[arr + 4 * i - DEV.main_load:arr + 4 * i + 4 - DEV.main_load] for i in range(16)]
        assert all(c['order'] == -1000000 for c in mine)
    a, h = PERS_COUNT
    assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, 'core_pers_count')
    assert img[a - DEV.main_load:a - DEV.main_load + 6].hex() == h
    ok, note = elemod.insn_check(img, a, 6, DEV)
    assert ok, note
    inside = {k: 'core_pers_count' for k in range(a + 1, a + 6)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'pers.s')).read()
    assert re.search(r'jmp\s+0x%08x' % (a + 6), src)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-pers'), SYX, tmp)[0])
    for mods, n in (([core], 16), ([core, probe], 17)):
        ln = link.link(mods, img)
        for tab, (arr, ops) in PERS_ARRAYS.items():
            at = ln.tables[tab][0]
            assert ln.tables[tab][1] == n
            o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
            assert ln.image[o:o + 64] == img[arr - DEV.main_load:arr + 64 - DEV.main_load], tab
            assert all(word(ln.image, x) == at for x in ops)


# core-ot 0.33 (tstretch.s): ev_tstretch in the time-stretch helper task's track loop.
TSTRETCH_SITE = (0x40098b2c, '2053b1ef00bc672a')     # movea.l (a3),a0 ; cmpa.l 188(sp),a0 ; beq.s 0x40098b5e


def test_the_core_tstretch_site():
    """core-ot 0.33's site: stock, whole, nothing branching inside, its beq landing where the stub goes,
    the task's next-track join where a taker goes; the probe links."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    a, h = TSTRETCH_SITE
    s = {int(x['addr'], 16): x for x in j['sites']}[a]
    assert (s['op'], s['stock'], s['target']) == ('jmp', h, 'core_tstretch')
    o = a - DEV.main_load
    assert img[o:o + 8].hex() == h
    ok, note = elemod.insn_check(img, a, 8, DEV)
    assert ok, note
    assert _branch_target(img, o + 6) == 0x40098b5e
    o = 0x40098b26 - DEV.main_load                          # tst.b d0 ; bne.w 0x40098cc8 just before
    assert img[o:o + 6].hex() == '4a006600019e' and _branch_target(img, o + 2) == 0x40098cc8
    inside = {k: 'core_tstretch' for k in range(a + 1, a + 8)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'tstretch.s')).read()
    for x in (0x40098b34, 0x40098b5e, 0x40098cc8):
        assert re.search(r'jmp\s+0x%08x' % x, src), hex(x)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-tstretch'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    at = ln.tables['ev_tstretch'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['ts_track'], 0)


# Firmware calls in octatrack/core.h: the UI tick's timers and the interrupt vector table.
FW_CALLS = {0x40031a0c: '2f0a2f02226f000c41f9460d5a30',   # timer start: move.l a2,-(sp) ... lea 0x460d5a30
            0x40031abc: '2f02242f00082002e98841f9460d5a28',   # timer cancel
            0x40000d50: '202f00042079400b966843ef0008',   # vector set: table = *0x400b9668
            0x40000d64: '202f00042079400b966820300c004e75'}   # vector get: d0 = table[n]


def test_the_timer_and_vector_calls():
    """The four routines core.h names are what it says, the timer tick is core's ev_tick routine (its clock
    at 0x40031972) and the vector setter has 15 callers; the probe builds and links."""
    st, img = stock()
    for a, h in FW_CALLS.items():
        o = a - DEV.main_load
        assert img[o:o + len(h) // 2].hex() == h, hex(a)
        assert re.search(r'0x%08xu' % a, open(os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack',
                                                             'core.h')).read()), hex(a)
    o = 0x40031970 - DEV.main_load
    assert img[o:o + 8].hex() == '2f0a52b9460d1e0c'
    assert img.count(bytes.fromhex('4eb940000d50')) == 15
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-timer'), SYX, tmp)[0])
    assert link.link([core, probe], img).map['tm_boot']


# core-ot 0.34 (file.s, file.c): ev_file at the card file layer's four entries.
FILE_SITES = {0x40016864: 'core_file_open', 0x40016564: 'core_file_read', 0x400166b8: 'core_file_write',
              0x4001677c: 'core_file_close'}


def test_the_core_file_sites():
    """core-ot 0.34's sites: each routine's first 8 bytes, stock, whole, entered only at the start, each
    stub replaying them and going on past them; core's own store.c calls the same four; the probe links."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'file.s')).read()
    store = open(os.path.join(ROOT, 'mods', 'core-ot', 'store.c')).read()
    inside = {}
    for a, target in FILE_SITES.items():
        s = by[a]
        assert (s['op'], s['target']) == ('jmp', target) and len(s['stock']) == 16
        o = a - DEV.main_load
        assert img[o:o + 8].hex() == s['stock']
        ok, note = elemod.insn_check(img, a, 8, DEV)
        assert ok, note
        body = src[src.index(target + ':'):]
        assert re.search(r'jmp\s+0x%08x' % (a + 8), body[:400]), target
        assert '0x%08x' % a in store, hex(a)
        for k in range(a + 1, a + 8):
            inside[k] = target
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-file'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    at = ln.tables['ev_file'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['fp_file'], 0)


# core-ot 0.35 (opens.s): what a double-tapped track and a SETUP key open.
OPENS_SITES = {0x40083afc: ('4eb940033970', 'core_track_double', 0x40083b02),        # jsr 0x40033970 (MIDI mode?)
               0x40032228: ('202f00044ab9400c0c48', 'core_setup_open', 0x40032232)}  # the opener's entry


def test_the_core_opens_sites():
    """core-ot 0.35's sites: stock, whole, nothing branching inside (the opener's two callers enter at its
    start), each stub going on where its bytes end; the page-key kind table is SRC 0, AMP 2, LFO 1, FX1 3;
    the probe links."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'opens.s')).read()
    inside = {}
    for a, (h, target, nxt) in OPENS_SITES.items():
        n = len(h) // 2
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        o = a - DEV.main_load
        assert img[o:o + n].hex() == h and a + n == nxt
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, note
        assert re.search(r'jmp\s+0x%08x' % nxt, src)
        for k in range(a + 1, a + n):
            inside[k] = target
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    o = 0x400a7280 - DEV.main_load
    assert struct.unpack('>4I', img[o:o + 16]) == (0, 2, 1, 3)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-opens'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    for ev, fn in (('ev_track_double', 'op_double'), ('ev_setup_open', 'op_setup')):
        o = ln.layout['run_load'] + (ln.tables[ev][0] - DEV.ddr[0]) - DEV.main_load
        assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map[fn], 0)


# core-ot 0.36 (guard.s, guard.c): the pattern validator's entry and the FX choosers' YES handlers.
GUARD_SITES = {0x4009a670: ('4fefffd448d77cfc', 'core_pattern_check', 0x4009a678),
               0x400526e4: ('4fefffbc48d77cfc', 'core_fx1_choose', 0x400526ec),
               0x40052474: ('4fefffbc48d77cfc', 'core_fx2_choose', 0x4005247c)}


def test_the_core_guard_sites():
    """core-ot 0.36's sites: stock, whole, entered only at the start (the validator's boot loop takes its
    address by lea; the choosers' are keymap entries for YES), each stub going on past them; the probe
    links."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'guard.s')).read()
    inside = {}
    for a, (h, target, nxt) in GUARD_SITES.items():
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        o = a - DEV.main_load
        assert img[o:o + 8].hex() == h
        ok, note = elemod.insn_check(img, a, 8, DEV)
        assert ok, note
        assert ('0x%08x' % nxt) in src
        for k in range(a + 1, a + 8):
            inside[k] = target
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    for keymap, handler in ((0x400bc14a, 0x400526e4), (0x400bc374, 0x40052474)):   # YES -> the select
        o = keymap - DEV.main_load
        assert img[o - 2:o].hex() == '3100' and struct.unpack('>I', img[o:o + 4])[0] == handler
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-guard'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    for ev, fn in (('ev_pattern_check', 'gp_pattern'), ('ev_fx_choose', 'gp_choose')):
        o = ln.layout['run_load'] + (ln.tables[ev][0] - DEV.ddr[0]) - DEV.main_load
        assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map[fn], 0)


# core-ot 0.37 (bootart.s): ev_boot_frame at the start-up animation's frame start.
BOOT_FRAME = (0x400559c6, '4878ffff42a7')            # pea -1 ; clr.l -(sp)


def test_the_core_boot_frame_site():
    """core-ot 0.37's site: stock, whole, the loop's own branch landing on its start and nothing inside;
    a taker goes to the flush, whose LED part reads d3 = frame - 192 as stock's drawing leaves it."""
    import re
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    a, h = BOOT_FRAME
    s = {int(x['addr'], 16): x for x in j['sites']}[a]
    assert (s['op'], s['stock'], s['target']) == ('jmp', h, 'core_boot_frame')
    o = a - DEV.main_load
    assert img[o:o + 6].hex() == h
    ok, note = elemod.insn_check(img, a, 6, DEV)
    assert ok, note
    assert _branch_target(img, 0x40055b7a - DEV.main_load) == a                 # ble.w: the next frame
    o = 0x400559d4 - DEV.main_load
    assert img[o:o + 8].hex() == '26020683ffffff40'                              # d3 = d2 - 192
    o = 0x40055aa2 - DEV.main_load
    assert img[o:o + 8].hex() == '4eb940013abc2003'                              # flush ; move.l d3,d0
    inside = {k: 'core_boot_frame' for k in range(a + 1, a + 6)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'bootart.s')).read()
    assert re.search(r'jmp\s+0x40055aa2', src) and re.search(r'jmp\s+0x400559cc', src)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-bootart'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    o = ln.layout['run_load'] + (ln.tables['ev_boot_frame'][0] - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['ba_frame'], 0)


# core-ot 0.38 (start.s, rmeter.s): the START a trig calls, and each track's renderer time.
START_SITES = {0x4000d47e: ('20714c004a88', 'core_track_start', None),       # movea.l (a1,d4.l*4),a0 ; tst.l a0
               0x4000d43e: ('4e904fef0010', 'core_render_a', 0x4000d444),    # jsr (a0) ; lea 16(sp),sp
               0x4000d52c: ('4e901012780f', 'core_render_b', 0x4000d532)}    # jsr (a0) ; move.b (a2),d0 ; moveq #15,d4


def test_the_core_start_and_render_sites():
    """core-ot 0.38's sites: stock, whole, nothing branching inside; clear of trig-events-ot's 0x4000d496;
    the START stub goes on to the call (0x4000d486) or past it (0x4000d4d2) as stock's beq does; both
    renderer calls push the track in d3 last; the probes link."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'start.s')).read() + open(
        os.path.join(ROOT, 'mods', 'core-ot', 'rmeter.s')).read()
    inside = {}
    for a, (h, target, nxt) in START_SITES.items():
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        o = a - DEV.main_load
        assert img[o:o + 6].hex() == h
        ok, note = elemod.insn_check(img, a, 6, DEV)
        assert ok, note
        assert not (a < TT_SITE + 6 and TT_SITE < a + 6)
        assert ('0x%08x' % (nxt or 0x4000d486)) in src
        for k in range(a + 1, a + 6):
            inside[k] = target
    assert _branch_target(img, 0x4000d484 - DEV.main_load) == 0x4000d4d2 and '0x4000d4d2' in src
    for a in (0x4000d43a, 0x4000d52a):                       # move.l d3,-(sp): the track, the call's first word
        assert img[a - DEV.main_load:a - DEV.main_load + 2].hex() == '2f03'
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probes = [elemod.load_any(build.build(os.path.join(HERE, 'fixtures', f), SYX, tmp)[0])
                  for f in ('octatrack-start', 'octatrack-rmeter')]
    ln = link.link([core] + probes, img)
    o = ln.layout['run_load'] + (ln.tables['ev_track_start'][0] - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['sp_start'], 0)
    assert 'ot_render_meter' in ln.map


# core-ot 0.39 (dsp1.s, dsp1.c): one more block a frame to DSP core 1, at the frame chain's state 3.
DSP1_SITE = 0x400049ca                  # clr.b d0 ; move.b d0,0xfc0a400c (state 3: host port to core 0)


def test_the_core_dsp_feed1_site():
    """core-ot 0.39's site: stock, whole, nothing branching inside; it is state 3's entry in the frame
    chain's jump table; the stub goes on at 0x400049d2 (stock's next instruction) and leaves for the
    chain's return at 0x40004bc8; the probe links and subscribes."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    s = {int(x['addr'], 16): x for x in j['sites']}[DSP1_SITE]
    assert (s['op'], s['stock'], s['target']) == ('jmp', '420013c0fc0a400c', 'core_dsp_state3')
    o = DSP1_SITE - DEV.main_load
    assert img[o:o + 8].hex() == s['stock']
    ok, note = elemod.insn_check(img, DSP1_SITE, 8, DEV)
    assert ok, note
    tab = 0x400ab61a - DEV.main_load
    assert DSP1_SITE in struct.unpack('>8I', img[tab:tab + 32])
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'dsp1.s')).read()
    assert '0x400049d2' in src and '0x40004bc8' in src
    inside = {k: 'core_dsp_state3' for k in range(DSP1_SITE + 1, DSP1_SITE + 8)}
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-dsp1'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    o = ln.layout['run_load'] + (ln.tables['ev_dsp_feed1'][0] - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['d1_feed'], 0)
    assert 'ot_dsp1_fed' in ln.map and 'ot_dsp_feed1' in ln.map


def test_the_core_engine_job_event():
    """core-ot 0.40: ev_engine_job sits in core's own job switch (no new site): the stub skips types above
    45 and an empty list, the job's end calls the handlers with msg 0; job 16's case (0x400858b8) is the
    sample render/commit Modwerk's base hooks at 0x400858c0; the probe links and subscribes."""
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'store.s')).read()
    sw = src[src.index('core_job_switch:'):src.index('core_job_loop:')]
    assert 'tst.l   ev_engine_job' in sw and 'bcs.s   2f' in sw and 'jsr     ots_job_start' in sw
    c = open(os.path.join(ROOT, 'mods', 'core-ot', 'store.c')).read()
    end = c[c.index('void ots_job_end(void)'):]
    assert '(*f)((unsigned)job, 0)' in end[:end.index('switch (job)')]
    st, img = stock()
    o = 0x40084870 - DEV.main_load + 2 * 16
    assert 0x40084870 + struct.unpack('>h', img[o:o + 2])[0] == 0x400858b8
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-job'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    o = ln.layout['run_load'] + (ln.tables['ev_engine_job'][0] - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['jp_job'], 0)


# core-ot 0.41 (tempo.s, card.s, preview.s): moments from the routine map (framework/unmapped-ot).
MAP041_SITES = {
    0x4009c592: ('23c080001814', 'core_tempo', 0x4009c598),                  # move.l d0,0x80001814
    0x40002f3a: ('4cd77cfc4fef0034', 'core_scene_load', 0x40002f42),         # movem.l (sp),.. ; lea 52(sp),sp
    0x40061734: ('4cd70c044fef000c', 'core_card_exit', 0x4006173c),          # movem.l (sp),d2/a2-a3 ; lea 12(sp),sp
    0x40061740: ('42b9460d1cb8', 'core_card_remount', 0x40061746),           # clr.l 0x460d1cb8 (the remount's entry)
    0x4007ebd4: ('4eb94006d4a8', 'core_usb_on', 0x4007ebda),                 # jsr 0x4006d4a8 (job 21's reply)
    0x4007ec18: ('4eb94004abcc', 'core_usb_off', 0x4007ec1e),                # jsr 0x4004abcc (after the remount)
    0x40094324: ('23c6400d7c44', 'core_preview_static', 0x4009432a),         # move.l d6,0x400d7c44
    0x40096f14: ('23c6400d7c48', 'core_preview_flex', 0x40096f1a),           # move.l d6,0x400d7c48
    0x40093eb2: ('41f946c80354', 'core_preview_static_stop', 0x40093eb8),    # lea 0x46c80354,a0
    0x40096ac6: ('41f946c80354', 'core_preview_flex_stop', 0x40096acc),      # lea 0x46c80354,a0
    0x40005178: ('4feffff448d7001c', 'core_rec_cmd', 0x40005180),            # lea -12(sp),sp ; movem.l d2-d4,(sp)
}


def test_the_core_map041_sites():
    """core-ot 0.41's sites: stock, whole instructions, nothing branching inside (a branch to the first
    byte is the routine's own path), clear of every other site; each stub goes on where stock does; the
    four probes link and subscribe."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    src = ''.join(open(os.path.join(ROOT, 'mods', 'core-ot', f)).read() for f in ('tempo.s', 'card.s', 'preview.s'))
    others = [(a, len(x['stock']) // 2) for a, x in by.items() if a not in MAP041_SITES]
    for d in glob.glob(os.path.join(ROOT, 'mods', '*-ot', 'mod.json')):
        if 'core-ot' not in d:
            others += [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(open(d)).get('sites', [])]
    inside = {}
    for a, (h, target, nxt) in MAP041_SITES.items():
        n = len(h) // 2
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        assert img[a - DEV.main_load:a - DEV.main_load + n].hex() == h
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, note
        assert not any(c < a + n and a < c + m for c, m in others), hex(a)
        assert ('0x%08x' % nxt) in src or target == 'core_card_remount', target
        for k in range(a + 1, a + n):
            inside[k] = target
    assert '0x40061746' in src                    # the remount's body, called
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    from elekloader.sdk import build
    fx = ('octatrack-tempo', 'octatrack-scene', 'octatrack-card', 'octatrack-preview')
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probes = [elemod.load_any(build.build(os.path.join(HERE, 'fixtures', f), SYX, tmp)[0]) for f in fx]
    ln = link.link([core] + probes, img)
    for ev, fn in (('ev_tempo', 'tp_tempo'), ('ev_scene_load', 'sc_load'), ('ev_card', 'cd_card'),
                   ('ev_usb_disk', 'cd_usb'), ('ev_preview', 'pv_preview'), ('ev_rec_cmd', 'pv_rec')):
        o = ln.layout['run_load'] + (ln.tables[ev][0] - DEV.ddr[0]) - DEV.main_load
        assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map[fn], 0), ev


# core-ot 0.42 (ui.s, moments.s, held.s): from the event sweep (ot-event-candidates).
MAP042_SITES = {
    0x40052e98: ('4fefffe048d70cfc', 'core_scene_knob_b', 0x40052ea0, 'held.s'),
    0x400554ec: ('23c3460d1684', 'core_page', 0x400554f2, 'ui.s'),
    0x40083bf8: ('2f0a2f02242f000c', 'core_track_select', 0x40083c00, 'ui.s'),
    0x400555d8: ('13c1100b14cc', 'core_track_toggle', 0x400555de, 'ui.s'),
    0x40058382: ('200a4cd73c7c', 'core_window_create', 0x40058388, 'ui.s'),
    0x40055db4: ('2f0a246f0008', 'core_window_destroy', 0x40055dba, 'ui.s'),
    0x40061e2e: ('23c2460d16c8', 'core_xfade_panel', 0x40061e34, 'ui.s'),
    0x400626a8: ('23c4460d16c8', 'core_xfade_midi', 0x400626ae, 'ui.s'),
    0x4009c72e: ('40c346fc2700', 'core_tempo_set0', 0x4009c734, 'moments.s'),
    0x4009c822: ('40c346fc2700', 'core_tempo_set1', 0x4009c828, 'moments.s'),
    0x40005c4a: ('23c080001814', 'core_tempo_clock', 0x40005c50, 'moments.s'),
    0x400a1030: ('42a74878ffff', 'core_pattern_select', 0x400a1036, 'moments.s'),
    0x4009e4be: ('4cd77cfc4fef0090', 'core_pattern_edited', None, 'moments.s'),   # ends in its own rts
    0x4005200c: ('2f0a4ab9460d1aec', 'core_arr_enter', 0x40052014, 'moments.s'),
    0x40055fcc: ('4eb9400131c8', 'core_arr_leave', 0x40055fd2, 'moments.s'),
    0x4004a658: ('70ff4fef0014', 'core_arr_row', 0x4004a65e, 'moments.s'),
    0x40005030: ('4fefffe848d7047c', 'core_track_play', 0x40005038, 'moments.s'),
}


def test_the_core_map042_sites():
    """core-ot 0.42's sites: stock, whole instructions, nothing branching inside, clear of every other site;
    each stub goes on where stock does; ARRANGEMENT's entry replays the tst.l last, for stock's bne; the
    probe links and subscribes to all eleven events."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    others = [(a, len(x['stock']) // 2) for a, x in by.items() if a not in MAP042_SITES]
    for d in glob.glob(os.path.join(ROOT, 'mods', '*-ot', 'mod.json')):
        if 'core-ot' not in d:
            others += [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(open(d)).get('sites', [])]
    inside = {}
    for a, (h, target, nxt, f) in MAP042_SITES.items():
        n = len(h) // 2
        src = open(os.path.join(ROOT, 'mods', 'core-ot', f)).read()
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        assert img[a - DEV.main_load:a - DEV.main_load + n].hex() == h
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, note
        assert not any(c < a + n and a < c + m for c, m in others), hex(a)
        assert nxt is None or ('0x%08x' % nxt) in src, target
        for k in range(a + 1, a + n):
            inside[k] = target
    for k in range(0, len(img) - 6, 2):
        assert _branch_into(img, k, inside) is None, hex(DEV.main_load + k)
    m = open(os.path.join(ROOT, 'mods', 'core-ot', 'moments.s')).read()
    enter = m[m.index('core_arr_enter:'):m.index('core_arr_leave:')]
    tail = [w for w in (ln.split('|')[0].split() for ln in enter.splitlines()) if w][-3:]
    assert tail == [['1:', 'move.l', '%a2,', '-(%sp)'], ['tst.l', '0x460d1aec'], ['jmp', '0x40052014']], tail
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-ui42'), SYX, tmp)[0])
    ln = link.link([core, probe], img)
    for ev, fn in (('ev_page', 'u_page'), ('ev_track_select', 'u_track'), ('ev_window', 'u_window'),
                   ('ev_crossfader', 'u_xfade'), ('ev_tempo_set', 'u_tempo'), ('ev_pattern_select', 'u_psel'),
                   ('ev_pattern_edited', 'u_pedit'), ('ev_arr_mode', 'u_arrmode'), ('ev_arr_row', 'u_arrrow'),
                   ('ev_track_play', 'u_play'), ('ev_scene_knob', 'u_scene')):
        assert mods_words(ln, ev) == [ln.map[fn]], ev



# core-ot 0.43 (stdev.s, std.c): ev_crash and ev_seq_tick, and std1 through a "std" map.
MAP043_SITES = {
    0x4003af94: ('4fefffd448d7040c', 'core_crash', 'jmp', 0x4003af9c),     # lea -44(sp),sp ; movem.l d2-d3/a2,(sp)
    0x400a1e68: ('4ab946107568', 'core_seq_tick', 'jsr', None),            # tst.l 0x46107568 (replayed last)
}
V043_SOURCES = {'stdev.s', 'std.c'}
V043_EVENTS = {'ev_crash', 'ev_seq_tick'}
STD1_H = os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'std1.h')
STD_CHECK_OT = os.path.join(ROOT, 'examples', 'std-check-ot')
STD_UNMAPPED_OT = {'ev_usb', 'ev_settings', 'ev_param_turn', 'ev_param_set', 'ev_seq_midi', 'ev_voice_end'}


def core_ot_042():
    """mods/core-ot as 0.42 had it: a copy of the folder whose mod.json is 0.43's without its sources,
    sites, tables, subscriptions and std map. -> the copy."""
    d = os.path.join(tempfile.mkdtemp(), 'core-ot')
    shutil.copytree(os.path.join(ROOT, 'mods', 'core-ot'), d, ignore=shutil.ignore_patterns('out', '*.work'))
    with open(os.path.join(d, 'mod.json')) as fh:
        m = json.load(fh)
    m['version'] = '0.42'
    m['sources'] = [x for x in m['sources'] if x not in V043_SOURCES]
    m['sites'] = [x for x in m['sites'] if int(x['addr'], 16) not in MAP043_SITES]
    m['collections'] = {k: v for k, v in m['collections'].items()
                        if k not in V043_EVENTS and not k.startswith('std_')}
    for k in ('subscribe', 'std'):
        m.pop(k, None)
    for f in V043_SOURCES:
        os.remove(os.path.join(d, f))
    with open(os.path.join(d, 'mod.json'), 'w') as fh:
        json.dump(m, fh)
    return d


def _built_cores():
    """-> (core-ot 0.43's .elemod, a 0.42 build's), built once."""
    if 'cores043' not in _c:
        stock()
        if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
            raise Skip('no m68k cross compiler')
        from elekloader.sdk import build
        tmp = tempfile.mkdtemp()
        new = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, os.path.join(tmp, 'new'))[0]
        old = build.build(core_ot_042(), SYX, os.path.join(tmp, 'old'))[0]
        _c['cores043'] = (new, old)
    return _c['cores043']


def _table_words(ln, table):
    """-> the pointers a linked table holds, up to its 0."""
    o = ln.layout['run_load'] + (ln.tables[table][0] - DEV.ddr[0]) - DEV.main_load
    out = []
    while True:
        w = struct.unpack('>I', ln.image[o:o + 4])[0]
        if w == 0:
            return out
        out.append(w)
        o += 4


def core_own():
    """-> {event: how many handlers core-ot subscribes to it itself} (0.43's std thunks)."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        subs = json.load(fh).get('subscribe', [])
    out = {}
    for x in subs:
        out[x['event']] = out.get(x['event'], 0) + 1
    return out


def mods_words(ln, table):
    """-> the pointers a linked table holds, up to its 0, less core-ot's own std thunks."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        own = {ln.map[x['fn']] for x in json.load(fh).get('subscribe', [])}
    return [w for w in _table_words(ln, table) if w not in own]


def test_core_ot_0_43_is_0_42_and_more():
    """0.42's sites, tables, symbols, .boot, .bss and .run kept as the first part of 0.43's; two sites,
    two events and the std tables added; .run grows at its end (std.c and stdev.s are in .sdata.*)."""
    pn, po = _built_cores()
    st, img = stock()
    with open(pn) as fh:
        new = json.load(fh)
    with open(po) as fh:
        old = json.load(fh)
    assert new['version'] == '0.43' and old['version'] == '0.42'
    n = len(old['sites'])
    assert new['sites'][:n] == old['sites'] and len(new['sites']) == n + 2
    stds = {k for k in new['collections'] if k.startswith('std_')}
    assert len(stds) == 12
    assert set(new['collections']) == set(old['collections']) | V043_EVENTS | stds
    assert all(new['collections'][k] == v for k, v in old['collections'].items())
    assert set(old['exports']) <= set(new['exports'])
    assert all(new['symbols'][k] == v for k, v in old['symbols'].items())
    mo, mn = link.Mod2(old, 'old'), link.Mod2(new, 'new')
    sec = lambda m, k: elemod.parts_bytes(m.sections[k]['parts'], img, DEV)
    run_old, run_new = sec(mo, '.run'), sec(mn, '.run')
    body = run_old.rstrip(b'\x00')             # 0.42's alignment padding, which 0.43's code fills
    assert run_new[:len(body)] == body and len(run_new) > len(run_old)
    assert sec(mn, '.boot') == sec(mo, '.boot')
    assert mn.sections['.bss'] == mo.sections['.bss']


def test_the_core_map043_sites():
    """core-ot 0.43's two sites: stock, whole instructions, nothing branching inside, clear of every
    other site of core-ot, its companions and the shop's v1.0 conversions; each stub replays them; the
    fault routine is the one the vectors' default handler calls."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    others = [(a, len(x['stock']) // 2) for a, x in by.items() if a not in MAP043_SITES]
    for d in glob.glob(os.path.join(ROOT, 'mods', '*-ot', 'mod.json')):
        if 'core-ot' not in d:
            others += [(int(x['addr'], 16), len(x['stock']) // 2) for x in json.load(open(d)).get('sites', [])]
    others += list(V10_NEIGHBOURS) + list(V10_VOICE) + list(V10_BUILDERS) + list(V10_EDIT)
    src = open(os.path.join(ROOT, 'mods', 'core-ot', 'stdev.s')).read()
    inside = {}
    for a, (h, target, op, nxt) in MAP043_SITES.items():
        k = len(h) // 2
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == (op, h, target)
        assert img[a - DEV.main_load:a - DEV.main_load + k].hex() == h
        ok, note = elemod.insn_check(img, a, k, DEV)
        assert ok, note
        assert not any(c < a + k and a < c + m for c, m in others), hex(a)
        assert nxt is None or ('0x%08x' % nxt) in src, target
        for i in range(a + 1, a + k):
            inside[i] = target
    assert 'tst.l   0x46107568' in src and 'movem.l %d2-%d3/%a2, (%sp)' in src
    word = lambda a: struct.unpack('>I', img[a - DEV.main_load:a - DEV.main_load + 4])[0]
    assert word(0x40000d88) == 0x460ba970                     # moveal 0x460ba970,a0 ; ... jsr (a0)
    assert word(0x40000daa) == 0x460ba970                     # the setter stores its argument there
    for a in (0x40040b84, 0x40040b9c):                        # pea 0x4003af94 (pc-relative) ; jsr 0x40000da4
        assert img[a - DEV.main_load:a - DEV.main_load + 2].hex() == '487a'
        assert a + 2 + struct.unpack('>h', img[a + 2 - DEV.main_load:a + 4 - DEV.main_load])[0] == 0x4003af94
        assert word(a + 6) == 0x40000da4
    for i in range(0, len(img) - 6, 2):
        assert _branch_into(img, i, inside) is None, hex(DEV.main_load + i)


def test_the_std_map_names_only_the_cores_tables():
    """core-ot's "std" map: every key a std1.h event, every value a table the core declares; the
    native ones are core events with the same prototype; each std_ table is walked by a thunk of
    std.c's on a core event (core's own subscriptions); the rest of std1's events are unmapped."""
    with open(STD1_H) as fh:
        events = set(re.findall(r'\(\*std1_(ev_\w+)_fn\)', fh.read()))
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    std = j['std']
    assert set(std) <= events and len(std) == 23
    assert all(v in j['collections'] for v in std.values())
    native = {'ev_boot': 'ev_boot_early', 'ev_boot_done': 'ev_boot_done', 'ev_idle': 'ev_idle',
              'ev_tick': 'ev_tick', 'ev_crash': 'ev_crash', 'ev_enc': 'ev_enc', 'ev_draw': 'ev_draw',
              'ev_seq_tick': 'ev_seq_tick', 'ev_project': 'ev_project', 'ev_clip': 'ev_clip',
              'ev_render_in': 'ev_frame_begin'}
    assert {k: v for k, v in std.items() if not v.startswith('std_')} == native
    csrc = open(os.path.join(ROOT, 'mods', 'core-ot', 'std.c')).read()
    for k, v in std.items():
        if v.startswith('std_'):
            assert v == 'std_' + k[3:] and re.search(r'extern const fn_\w+ %s\[\];' % v, csrc), k
            assert re.search(r'\b%s\[0\]' % v, csrc) or re.search(r'= %s;' % v, csrc), k
    assert {s['event'] for s in j['subscribe']} <= set(j['collections'])
    assert all(re.search(r'STD_FN \w+ \*?%s\(' % s['fn'], csrc) for s in j['subscribe'])
    assert events - set(std) == STD_UNMAPPED_OT


def test_std_check_ot_links_with_0_43_and_not_0_42():
    """examples/std-check-ot (a std1 mod, one handler per mapped event) builds, links with core 0.43,
    each handler in the table the map names, and is refused with 0.42 (no std map)."""
    pn, po = _built_cores()
    from elekloader.sdk import build
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        ex = build.build(STD_CHECK_OT, SYX, tmp)[0]
        with open(os.path.join(STD_CHECK_OT, 'mod.json')) as fh:
            subs = json.load(fh)['subscribe']
        with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
            std = json.load(fh)['std']
        assert {s['event'] for s in subs} == set(std)
        ln = link.link([elemod.load_any(pn), elemod.load_any(ex)], img)
        for s in subs:
            assert ln.map[s['fn']] in _table_words(ln, std[s['event']]), s
        expect(lambda: link.link([elemod.load_any(po), elemod.load_any(ex)], img), 'maps none')

# seqrows-ot: CONTROL > SEQUENCER rows, a companion (QUANTIZER v1.0 owns the same places).
SEQ_ARRAYS = {'ot_seq_label': (0x400b27d0, [0x40065bd8]), 'ot_seq_get': (0x400b27dc, [0x40065bde]),
              'ot_seq_set': (0x400b282c, [0x40065cc4, 0x40065d3e, 0x40065d58, 0x40065d72])}


def test_the_seqrows_companion():
    """seqrows: its operands are the arrays' only references, its entries stock's 3, its two code sites
    stock and whole; none of core's sites is among them; with core and the probe the arrays hold 4."""
    with open(os.path.join(ROOT, 'mods', 'seqrows-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        core_sites = [(int(s['addr'], 16), len(s['stock']) // 2) for s in json.load(fh)['sites']]
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    word = lambda im, a: struct.unpack('>I', im[a - DEV.main_load:a - DEV.main_load + 4])[0]
    for tab, (arr, ops) in SEQ_ARRAYS.items():
        for a in ops:
            assert word(img, a) == arr and (by[a]['op'], by[a]['target']) == ('ptr', tab)
        assert img.count(struct.pack('>I', arr)) == len(ops), tab
        mine = [c for c in j['contribute'] if c['to'] == tab]
        assert [bytes.fromhex(c['data']) for c in mine] == [
            img[arr + 4 * i - DEV.main_load:arr + 4 * i + 4 - DEV.main_load] for i in range(3)]
    for a, n in ((0x40065c7c, 8), (0x40065bca, 6)):
        assert img[a - DEV.main_load:a - DEV.main_load + n].hex() == by[a]['stock']
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, note
    for a, n in [(int(s['addr'], 16), len(s['stock']) // 2) for s in j['sites']]:
        assert not any(c < a + n and a < c + m for c, m in core_sites), hex(a)
    from elekloader.sdk import build
    with tempfile.TemporaryDirectory() as tmp:
        mods = [elemod.load_any(build.build(os.path.join(ROOT, d), SYX, tmp)[0])
                for d in ('mods/core-ot', 'mods/seqrows-ot', 'tests/fixtures/octatrack-seqrows')]
    ln = link.link(mods, img)
    for tab, (arr, ops) in SEQ_ARRAYS.items():
        assert ln.tables[tab][1] == 4
        assert all(word(ln.image, x) == ln.tables[tab][0] for x in ops)


def test_the_core_tick_sites():
    """core-ot 0.12's sites: stock, whole, a bgt right after each compare (it tests what the stub's
    compare leaves), the sequencer's tick an interrupt handler, no branch inside, clear of every
    other site."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    o = 0x400a1e0c - DEV.main_load
    assert img[o:o + 4].hex() == '46fc2700'                  # the tick: move #0x2700,sr
    for a in (0x4001f332, 0x4001f3ce):                       # the settings: memcpy(0x80000070, record, 100) before
        o = a - DEV.main_load
        assert img[o - 16:o + 6].hex() == '48780064' '4879100fff00' '487980000070' '4eb940020898'
    assert img.count(bytes.fromhex('dcab0018a184')) == 2       # the LFO step: these two places only
    for a in (0x4008ee42, 0x4008f14e):                       # the bank copies: copy(dst, src, 0) just before
        assert img[a - 6 - DEV.main_load:a + 6 - DEV.main_load].hex() == '42a72f072f05' '4eb940016388'
    o = 0x4001568a - DEV.main_load                           # the card's interrupt ends in rte
    assert img[o:o + 2].hex() == '4e73'
    o = 0x4004013c - DEV.main_load                           # the tab's letter: ot_blit, then the site
    assert img[o:o + 10].hex() == '4eb9400128a8' '4fef0010'
    o = 0x40000550 - DEV.main_load                           # the switch: mask, a0 aside, registers saved
    assert img[o:o + 22].hex() == '46fc2700' '23c880006900' '2079800068fc' '48e8ffff000c'
    o = 0x40015280 - DEV.main_load                           # the dispatcher's handlers join here
    assert img[o:o + 4].hex() == '4fef0010' and img[o + 10:o + 16].hex() == '42b9460bae18'
    o = 0x400068e4 - DEV.main_load                           # the recorder: track = 136(sp) after it
    assert img[o:o + 8].hex() == '4fefff7c48d77cfc'          # lea -132(sp) ; movem.l (11 registers... 44 B)
    o = 0x40006e18 - DEV.main_load
    assert img[o + 6:o + 12].hex() == '2f4400406006' and img[o + 12:o + 14].hex() == 'd484'   # e1e / e24
    taken = (_taken_before_seq() + [(a, len(h) // 2) for t2 in ENTRY_TABLES for a, h, _e in t2.values()]
             + [(a, 6) for a in COPY_JSR] + [(a + 2, 4) for a in COPY_LEA] + [(a, 6) for a in NOTE_SITES])
    inside = {}
    for a, (h, target, event) in TICK_SITES.items():
        o = a - DEV.main_load
        assert img[o:o + 6].hex() == h, hex(a)
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        assert j['collections'][event] == 4
        ok, note = elemod.insn_check(img, a, 6, DEV)
        assert ok, (hex(a), note)
        if event == 'ev_track_length':
            assert img[o + 6] == 0x6e, hex(a)                 # bgt.s
        for b, m in taken:
            assert not (b < a + 6 and a < b + m), (hex(a), hex(b))
        for t in range(a + 1, a + 6):
            inside[t] = a
    for o in range(0, len(img) - 6, 2):
        assert _branch_into(img, o, inside) is None, hex(DEV.main_load + o)


# core-ot 0.14 (seq.s): where stock passes the playing pattern to a track's step routine.
PATTERN_SITES = {
    0x400a2d76: ('2f032f2f0056', 'core_tpat_atick', 0x4009d1e8),       # the tick's audio pass
    0x400a39c0: ('2f042f032f07', 'core_tpat_mtick', 0x4009cf4c),       # its MIDI pass
    0x4009dc8c: ('7939800065be2f04', 'core_tpat_arebuild', None),     # the rebuild, audio
    0x4009e3e2: ('7539800065be2f02', 'core_tpat_mrebuild', None),     # its MIDI branch
}


def test_the_core_pattern_sites():
    """core-ot 0.14's sites: stock, whole, each tick site followed by the step routine's call within a
    few instructions, no branch inside, clear of every other site."""
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    by = {int(x['addr'], 16): x for x in j['sites']}
    assert j['collections']['ev_track_pattern'] == 4
    taken = (_taken_before_seq() + [(a, len(h) // 2) for t2 in ENTRY_TABLES for a, h, _e in t2.values()]
             + [(a, 6) for a in COPY_JSR] + [(a + 2, 4) for a in COPY_LEA] + [(a, 6) for a in NOTE_SITES]
             + [(a, 6) for a in TICK_SITES])
    inside = {}
    for a, (h, target, step_fn) in PATTERN_SITES.items():
        n = len(h) // 2
        o = a - DEV.main_load
        assert img[o:o + n].hex() == h, hex(a)
        assert (by[a]['op'], by[a]['stock'], by[a]['target']) == ('jmp', h, target)
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, (hex(a), note)
        if step_fn:                                    # the step routine's call, a few words on
            assert any(_branch_target(img, k) == step_fn and img[k:k + 2].hex() == '4eba'
                       for k in range(o + n, o + n + 12, 2)), hex(a)
        for b, m in taken:
            assert not (b < a + n and a < b + m), (hex(a), hex(b))
        for t in range(a + 1, a + n):
            inside[t] = a
    for o in range(0, len(img) - 6, 2):
        assert _branch_into(img, o, inside) is None, hex(DEV.main_load + o)


ENTRY_TABLES = [SEQ_SITES, HELD_SITES]


def test_the_mute_probe_links():
    """tests/fixtures/octatrack-mute with core-ot 0.9: its handler is ev_mute's entry; core-ot alone
    has none."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', 'octatrack-mute'), SYX, tmp)
        assert not m.imports, m.imports
        alone = link.link([core], img)
        ln = link.link([core, elemod.load_any(probe)], img)
    assert alone.tables['ev_mute'][1] == core_own()['ev_mute']
    assert mods_words(ln, 'ev_mute') == [ln.map['mu_mute']]


def test_the_store_probe_links():
    """tests/fixtures/octatrack-store with core-ot 0.6: its blocks, its CS1 claim and its
    handlers are the entries of core's tables; core-ot alone has none."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', 'octatrack-store'), SYX, tmp)
        assert sorted(m.imports) == ['core_carddata_dirty', 'core_projdata_dirty', 'ot_engine_post'], m.imports
        alone = link.link([core], img)
        ln = link.link([core, elemod.load_any(probe)], img)

    def table(ln, name, n):
        o = ln.layout['run_load'] + (ln.tables[name][0] - DEV.ddr[0]) - DEV.main_load
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    for t in STORE_TABLES + ('ev_project', 'ev_banks_load', 'ev_part_saved'):
        assert alone.tables[t][1] == 0, t
    assert table(ln, 'core_projdata', 2) == (ln.map['stp_proj'], 0)
    assert table(ln, 'core_carddata', 2) == (ln.map['stp_card'], 0)
    assert table(ln, 'ot_sram', 2) == (ln.map['stp_sram'], 0)
    assert table(ln, 'ev_project', 2) == (ln.map['stp_project'], 0)
    assert table(ln, 'ev_banks_write', 2) == (ln.map['stp_banks_write'], 0)
    assert ln.tables['ot_settings'][1] == 0


def test_the_settings_companion():
    """mods/settings-ot: its two sites are the MAIN MENU root's rows pointer (the one reference to
    the stock root rows) and its row count (4 -> 5); with core-ot 0.6 and the probe's three
    settings it links, the settings are ot_settings' entries in order, and the root points at the
    companion's rows. It needs core 0.6."""
    import shutil
    from elekloader.sdk import build
    with open(os.path.join(ROOT, 'mods', 'settings-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    rows_ptr, count = j['sites']
    assert (rows_ptr['addr'], rows_ptr['stock'], rows_ptr['op'], rows_ptr['target']) == \
        ('0x400cbda4', '400cc698', 'ptr', 'ots_root_rows')
    assert (count['addr'], count['stock'], count['op'], count['new']) == ('0x400cbd8c', '00000004', 'bytes', '00000005')
    for s in j['sites']:
        o = int(s['addr'], 16) - DEV.main_load
        assert img[o:o + 4].hex() == s['stock'], s['addr']
    assert img.count(struct.pack('>I', 0x400cc698)) == 1          # only the rows pointer
    assert 0x400cbda4 - 0x400cbd8c == 0x18                        # the descriptor's rows field
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        sets = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'settings-ot'), SYX, tmp)[0])
        probe = elemod.load_any(build.build(os.path.join(HERE, 'fixtures', 'octatrack-settings'), SYX, tmp)[0])
        ln = link.link([core, sets, probe], img)
    o = ln.layout['run_load'] + (ln.tables['ot_settings'][0] - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>4I', ln.image[o:o + 16]) == (ln.map['sts_s1'], ln.map['sts_s2'], ln.map['sts_s3'], 0)
    assert ln.tables['core_carddata'][1] == 1 and ln.tables['core_projdata'][1] == 1
    assert ln.tables['ot_sram'][1] == 1
    o = 0x400cbda4 - DEV.main_load
    assert struct.unpack('>I', ln.image[o:o + 4])[0] == ln.map['ots_root_rows']
    o = 0x400cbd8c - DEV.main_load
    assert struct.unpack('>I', ln.image[o:o + 4])[0] == 5
    # 0.2: rows that aren't settings (TELOS's card mods) come from ot_mod_rows, built again at the
    # card's mount (ev_card, core 0.41)
    assert j['resources']['core'] == '0.41'
    assert j['collections'] == {'ot_mod_rows': 4}
    assert {'event': 'ev_card', 'fn': 'ots_settings_card', 'order': 90} in j['subscribe']
    assert 'ot_mod_rows' in ln.tables


def _c_defs(path):
    """name -> int for the `#define NAME 0x...u` lines of a C source"""
    import re
    with open(path) as fh:
        src = fh.read()
    out = {}
    for m in re.finditer(r'^#define\s+(\w+)\s+(.*)$', src, re.M):
        n = re.search(r'0x[0-9a-fA-F]+|(?<!\w)[0-9]+', m.group(2))
        if n:
            out[m.group(1)] = int(n.group(0), 0)
    return out


def test_page2_write_follows_the_stock_editors():
    """core-ot 0.5's ot_page2_write (exports.c) makes the stores of the four page-2 editors: each
    page's Part offset, its battery-backed copy, its live lane, the dirty flags, the bank pointer and
    the Part size are the immediates in the stock image's editors (PLAYBACK 0x4003a474, AMP 0x4003adec,
    FX1 0x4003abe4, FX2 0x4003a9dc), at the places the editors make each store."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'exports.c')) as fh:
        src = fh.read()
    d = _c_defs(os.path.join(ROOT, 'mods', 'core-ot', 'exports.c'))
    rows = re.findall(r'\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*(\d)\s*\},\s*/\*\s*(\w+)', src)
    pages = {name: (int(store, 16), int(lane, 16), int(kind)) for store, lane, kind, name in rows}
    assert sorted(pages) == ['AMP', 'FX1', 'FX2', 'PLAYBACK'], pages
    # where each editor stores: `addal #off,a0` (the Part), `addal #mirror+off,a1` (its copy) and
    # `lea 0x80000810+lane,a0` (the engine's lane)
    at = {'PLAYBACK': (0x4003a5b4, 0x4003a5bc, 0x4003a60a), 'AMP': (0x4003aeb4, 0x4003aebc, 0x4003af0a),
          'FX1': (0x4003acac, 0x4003acb4, 0x4003ad02), 'FX2': (0x4003aaa4, 0x4003aaac, 0x4003aafa)}
    kinds = {'PLAYBACK': 0, 'AMP': 2, 'FX1': 3, 'FX2': 4}                 # the resolver's page kinds

    def bytes_at(a, n=6):
        o = a - DEV.main_load
        return img[o:o + n]
    for name, (store, lane, kind) in pages.items():
        a_store, a_shadow, a_lane = at[name]
        assert kind == kinds[name], name
        assert bytes_at(a_store) == bytes.fromhex('d1fc') + struct.pack('>I', store), name
        assert bytes_at(a_shadow) == bytes.fromhex('d3fc') + struct.pack('>I', d['MIRROR'] + store), name
        assert bytes_at(a_lane) == bytes.fromhex('41f9') + struct.pack('>I', d['LANE'] + lane), name
    # the flags every editor sets, the pointer and the size it indexes by (FX2's editor)
    fx2 = bytes_at(0x4003a9e0, 0x140)
    for const, opcode in ((d['DIRTY_PARTS'], '207c'), (d['DIRTY_BANK'], '203c'),
                          (d['DIRTY_PARTS_CS1'], '13c1'), (d['DIRTY_PROJECT'], '23c1'),
                          (d['PART_SIZE'], '223c'), (d['DB'], '2279'), (d['REDRAW'], '41f9')):
        assert bytes.fromhex(opcode) + struct.pack('>I', const) in fx2, hex(const)
    # the resolver the descriptors come from (its first two instructions), where a descriptor keeps a
    # knob's range (minimums from byte 0x6a, counts from 0x9a, four bytes a knob, page 2's are 6-11),
    # and the Part byte it takes the machine from
    assert bytes_at(d['RESOLVE'], 8) == bytes.fromhex('4feffff048d7003c')
    assert bytes.fromhex('22342c6a') in bytes_at(0x4003ac60, 0x20)        # movel a4@(0x6a,d2.l*4),d1
    assert bytes.fromhex('d2a8009a') in bytes_at(0x4003ac78, 0x10)        # addl a0@(154),d1
    assert bytes.fromhex('d1fc') + struct.pack('>I', d['MACHINE'] + 0) in bytes_at(0x40031e20, 0x10)


def test_core_h_names_the_places_the_image_uses():
    """core.h's context: each location is read or written by the stock image as an absolute address
    (an `abs.l` operand: the opcode word's low six bits are 0x39), and the meter's struct is the
    layout bus.s keeps (meter.inc)."""
    import re
    st, img = stock()
    h = os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack', 'core.h')
    with open(h) as fh:
        src = fh.read()
    for a in (0x100b14cc, 0x100b14ce, 0x100b14cf, 0x80000000, 0x80000002, 0x80000003, 0x80000004,
              0x8000182a, 0x80001832, 0x800065b8, 0x46c82456, 0xfc07c00c, 0x46104d00, 0x100fff00,
              0x80000070, 0x80000008, 0x8000000c, 0x100b14d4, 0x100b14d8, 0x8000654e, 0x46c76de0):
        assert ('0x%08x' % a) in src.lower(), hex(a)
        pat = struct.pack('>I', a)
        hits = [i for i in range(2, len(img) - 3) if img[i:i + 4] == pat and (img[i - 1] & 0x3f) == 0x39]
        assert hits, hex(a)
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'meter.inc')) as fh:
        inc = dict((k, int(v)) for k, v in re.findall(r'\.equ\s+(\w+),\s*(\d+)', fh.read()))
    fields = re.search(r'struct ot_frame_meter \{(.*?)\};', src, re.S).group(1)
    names = re.findall(r'uint32_t\s+(\w+)(\[\d+\])?;', fields)
    public = [n for n, arr in names if not arr]
    assert public == ['frames', 'last', 'worst', 'overruns', 'late', 'tpf', 'total'], public
    offsets = [inc[k] for k in ('M_FRAMES', 'M_LAST', 'M_WORST', 'M_OVER', 'M_LATE', 'M_TPF', 'M_TOTAL')]
    assert offsets == [4 * i for i in range(7)]
    assert inc['OT_METER_SIZE'] == 4 * (len(public) + 4)                 # the private_[4] after them
    assert (inc['M_T0'], inc['M_PREV'], inc['M_WIN'], inc['M_WINN']) == (28, 32, 36, 40)
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        j = json.load(fh)
    assert re.search(r'OT_FRAME_COUNTS\s+%su' % j['defsym']['FRAME_COUNTS'], src)     # one number, twice


def test_the_intercepts_replay_their_sites():
    """mods/intercepts-ot: each event's site is whole stock instructions, its stub's stock path
    replays them as they are (the stock words, a short branch at the end as the same branch
    to its absolute target), then goes back to the instruction after the site (a jmp event)
    or returns (a jsr event); the converter's INTERCEPTS names the same sites, kinds and lengths."""
    import re
    from elekloader.sdk import octabam
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'mod.json')) as fh:
        j = json.load(fh)
    with open(os.path.join(ROOT, 'mods', 'intercepts-ot', 'intercepts.s')) as fh:
        src = fh.read()
    blocks = dict(re.findall(r'^\s+INTERCEPT\s+(\w+),\s*\w+\n(.*?)(?=^\s+INTERCEPT\s|\Z)', src, re.M | re.S))
    assert len(j['sites']) == len(blocks) == len(octabam.INTERCEPTS) == 20
    for s in j['sites']:
        ev, addr, n = s['target'][len('intercept_'):], int(s['addr'], 16), len(s['stock']) // 2
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == s['stock'], ev
        assert octabam.INTERCEPTS[addr] == (ev, s['op'], n), ev
        assert j['collections'][ev] == 8, ev                      # {claims, entry}
        lines = [x.split('|')[0].strip() for x in blocks[ev].splitlines()]
        lines = [x for x in lines if x]
        words = b''
        while lines and lines[0].startswith('.word'):
            words += b''.join(int(w, 16).to_bytes(2, 'big') for w in lines.pop(0)[5:].split(','))
        assert img[o:o + len(words)] == words, ev                # the stock words, unchanged
        rest = img[o + len(words):o + n]
        after = addr + n
        if s['op'] == 'jsr':
            assert rest == b'' and lines == ['rts'], ev
            continue
        if not rest:                                              # straight on
            assert lines == ['jmp     0x%08x' % after], (ev, lines)
            continue
        assert len(rest) == 2 and rest[0] & 0xf0 == 0x60, ev    # a short branch ends the site
        cc, disp = rest[0] & 0x0f, rest[1] - (256 if rest[1] & 0x80 else 0)
        target = addr + n + disp                                  # from the branch's end
        if cc == 0:                                               # bra.s
            assert lines == ['jmp     0x%08x' % target], (ev, lines)
            continue
        inverse = {0x6: 'beq.s', 0x7: 'bne.s', 0xd: 'bge.s', 0xf: 'bgt.s'}[cc]  # bne, beq, blt, ble
        assert lines == ['%s   2f' % inverse, 'jmp     0x%08x' % target,
                         '2:      jmp     0x%08x' % after], (ev, lines)


def test_a_site_can_add_to_its_target():
    """sdk.build's `addend`: a site's relocation carries it (no toolchain needed:
    a mod of sites only). Only a site with a target takes one."""
    from elekloader.sdk import build
    need(SYX)
    with tempfile.TemporaryDirectory() as tmp:
        d = os.path.join(tmp, 'm')
        os.makedirs(d)
        site = {'addr': '0x400d64a0', 'stock': '4000e79c', 'op': 'ptr', 'target': 'arena_base',
                'addend': 8}
        doc = {'id': 'addend', 'version': '1', 'device': 'octatrack', 'os': '1.40C',
               'sites': [site], 'requires': ['core']}
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump(doc, fh)
        path, m = build.build(d, SYX, tmp)
        assert m.sites[0]['relocs'] == [(0, 'abs32', 'sym:arena_base', 8)], m.sites[0]['relocs']
        assert m.imports == ['arena_base']
        doc['sites'] = [{'addr': '0x400d64a0', 'stock': '4000e79c', 'op': 'bytes',
                         'new': '00000000', 'addend': 8}]
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump(doc, fh)
        try:
            build.build(d, SYX, tmp)
        except build.BuildError as e:
            assert 'addend needs a target' in str(e)
        else:
            raise AssertionError('an addend without a target was built')


def test_fixed_code_is_a_site_with_absolute_symbols():
    """sdk.build's `fixed`: code at an address in a free image area becomes a site
    over the zeros there, its labels absolute symbols; the linker needs nothing new.
    Refused outside a free area, over bytes that are not zero, or with anything but
    .text."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'objcopy'):
        raise Skip('no m68k cross binutils')
    st, img = stock()

    def attempt(tmp, addr, text, sym='fx_start'):
        d = os.path.join(tmp, 'fx')
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, 'fx.s'), 'w') as fh:
            fh.write(text)
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump({'id': 'fx', 'version': '1', 'device': 'octatrack', 'os': '1.40C',
                       'fixed': [{'source': 'fx.s', 'addr': addr, 'symbol': sym}],
                       'requires': ['core']}, fh)
        return build.build(d, SYX, tmp)

    # A destination operand stays absolute with every assembler (a bare-metal one turns
    # a source operand naming its own label into a PC-relative one), so the relocations
    # are the same whichever builds it.
    code = ('        .text\n        .globl  fx_loop, fx_word\nfx_loop: move.l  %d0,fx_word\n'
            '        jsr     arena_base\n        rts\nfx_word: .long   0\n')
    with tempfile.TemporaryDirectory() as tmp:
        path, m = attempt(tmp, '0x400d64e0', code)
        s = m.sites[0]
        assert (s['addr'], s['len'], s['kind']) == (0x400d64e0, 18, 'data')
        assert s['stock_sha256'] == sha(bytes(18))
        assert m.symbols['fx_start'] == ('abs', 0x400d64e0) == m.symbols['fx_loop']
        assert m.symbols['fx_word'] == ('abs', 0x400d64ee)
        assert (2, 'abs32', 'abs', 0x400d64ee) in s['relocs'], s['relocs']   # move.l d0,fx_word
        assert (8, 'abs32', 'sym:arena_base', 0) in s['relocs']            # jsr arena_base
        assert not m.size('.run') and m.imports == ['arena_base']
        for addr, text, words in (('0x400d2000', code, 'not inside a free area'),
                                  ('0x400d7c30', code, 'not inside a free area'),
                                  ('0x40000400', code, 'not inside a free area'),
                                  ('0x400d64e0', code + '        .data\n        .long 1\n',
                                   'only have .text')):
            try:
                attempt(tmp, addr, text)
            except build.BuildError as e:
                assert words in str(e), (words, str(e))
            else:
                raise AssertionError('built: %s' % words)
    dev0 = [d for d in devices.devices() if d.key == 'digitakt-mk1'][0]
    assert dev0.image_free == ()                    # other devices declare none: unchanged


def test_core_builds_and_links():
    """mods/core-ot with a mod that puts a marker in .run: the boot site calls
    .boot at the end of the image, and the run image the linker placed after
    .boot is what .boot copies to the reserve."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'as'):
        raise Skip('no m68k cross assembler to build mods/core-ot')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        d = os.path.join(tmp, 'marker')
        os.makedirs(d)
        with open(os.path.join(d, 'marker.s'), 'w') as fh:
            fh.write('        .section .run, "ax"\n        .globl  otmarker\n'
                     'otmarker: .ascii "ELEKLOADER MARKER"\n        .balign 4\n'
                     '        .section .bss\n        .balign 4\notbss:  .skip   64\n')
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump({'id': 'ot-marker', 'version': '1', 'device': 'octatrack', 'os': '1.40C',
                       'sources': ['marker.s'], 'requires': ['core']}, fh)
        marker, m2 = build.build(d, SYX, tmp)
        m1 = elemod.load_any(core)
        outputs, man = patch.build(SYX, [core, marker], version='CORE TEST',
                                   log=lambda *a: None)
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    end = DEV.image_end(REL)
    boot = DEV.main_load + len(img)
    assert end == boot
    o = 0x4000050c - DEV.main_load
    assert new[o:o + 6] == b'\x4e\xb9' + struct.pack('>I', boot)
    assert new[len(img):].find(b'ELEKLOADER MARKER') > 0
    # the arena's base, past the pages the mods fill: their run images and RAM (core-ot 0.6's store
    # keeps about 100 KB of buffers, so core alone takes more than one page from 0.6)
    need_bytes = sum(m.size('.run') + m.size('.bss') for m in (m1, m2))
    units = man['link']['layout']['reserve']['units']
    assert units * PAGE >= need_bytes > (units - 1) * PAGE - 64 * units, (units, need_bytes)
    o = 0x4000045e - DEV.main_load
    assert new[o:o + 4] == struct.pack('>I', DEV.ddr[0] + units * PAGE)
    assert man['link']['layout']['reserve'] == {'units': units, 'end': DEV.ddr[0] + units * PAGE}
    # the draw site calls the gate in the image (tst.b core_up, PC-relative: the same 22 bytes
    # from m68k-linux-gnu-as and m68k-elf-as, as released in 0.42), whose flag starts clear
    gate = 0x400c46ea
    o = 0x40013cae - DEV.main_load
    assert new[o:o + 6] == b'\x4e\xb9' + struct.pack('>I', gate)
    o = gate - DEV.main_load
    assert new[o:o + 4] == b'\x4a\x3a\x00\x12'          # tst.b (gate + 20, pc)
    assert new[o + 20] == 0


def test_the_example_subscribes_to_the_bus():
    """examples/hello-marker-ot with core-ot: its handler is the one entry of the ev_draw
    table, in the run image .boot copies to the reserve; the other events have none."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        ex, m = build.build(os.path.join(ROOT, 'examples', 'hello-marker-ot'), SYX, tmp)
        assert 'hello_draw' in m.exports and not m.imports, m.imports
        ln = link.link([elemod.load_any(core), elemod.load_any(ex)], img)
    own = core_own()
    counts = {t: ln.tables[t][1] - own.get(t, 0) for t in ln.tables
              if t not in V043_EVENTS and not t.startswith('std_')}
    assert counts == {'ev_draw': 1, 'ev_enc': 0, 'ev_frame': 0, 'ev_key': 0, 'ev_midi': 0,
                      'ev_tick': 0, 'ev_frame_end': 0, 'ev_midi_out': 0, 'ev_midi_out_rt': 0,
                      'ev_frame_begin': 0, 'ev_transport': 0, 'ev_boot_done': 0, 'ev_idle': 0,
                      'ev_tick120': 0, 'ev_project': 0, 'ev_banks_load': 0, 'ev_banks_write': 0,
                      'ev_project_store': 0, 'ev_project_reload': 0, 'ev_cs1_bank': 0, 'ev_part_saved': 0,
                      'ev_part_cleared': 0, 'core_projdata': 0, 'core_carddata': 0, 'ot_sram': 0,
                      'ot_settings': 0, 'ev_voice_start': 0, 'ev_voice_release': 0, 'ev_voice_kill': 0,
                      'ev_voice_bind': 0, 'ev_voice_seek': 0, 'ev_trig_apply': 0, 'ev_dsp_trig': 0,
                      'ev_dsp_record': 0, 'ev_clip': 0, 'ev_part_saving': 0, 'ev_part_reload': 0,
                      'ev_part_select': 0, 'ev_part_init': 0, 'ev_project_init': 0, 'ev_voice_reset': 0,
                      'ev_boot_early': 0, 'ev_track_icon': 0, 'ev_track_icon_draw': 0, 'ev_setup_dial': 0,
                      'ev_mute': 0, 'ev_part_apply': 0, 'ev_chain_add': 0, 'ev_seq_reset': 0,
                      'ev_midi_panic': 0, 'ev_edit_held': 0, 'ev_copy': 0, 'ev_midi_note_sent': 0,
                      'ev_track_length': 0, 'ev_pattern_wrap': 0, 'ev_rec_length': 0,
                      'ev_track_pattern': 0, 'ev_ui_tick': 0, 'ev_card_cmd': 0, 'ev_task_switch': 0,
                      'ev_track_tab_draw': 0, 'ev_card_done': 0, 'ev_settings_load': 0,
                      'ev_lfo_step': 0, 'ev_scene_knob': 0, 'ev_tempo_open': 0, 'ev_arp_knob': 0,
                      'ev_knob_draw': 0, 'ev_leds': 0, 'ev_trig_box_draw': 0,
                      'ev_bank_copied': 0, 'ot_lfo_waves': 0, 'ev_popup': 0, 'ev_play_increment': 0,
                      'ot_ptn_rows': 6, 'ot_track_rows': 6, 'ot_midi_rows': 6,
                      'ot_pers_label': 16, 'ot_pers_get': 16, 'ot_pers_set': 16, 'ev_tstretch': 0, 'ev_file': 0, 'ev_track_double': 0,
                      'ev_setup_open': 0, 'ev_pattern_check': 0, 'ev_fx_choose': 0,
                      'ev_boot_frame': 0, 'ev_track_start': 0, 'ev_dsp_feed1': 0, 'ev_engine_job': 0, 'ev_tempo': 0, 'ev_scene_load': 0, 'ev_card': 0, 'ev_usb_disk': 0, 'ev_preview': 0, 'ev_rec_cmd': 0, 'ev_page': 0, 'ev_track_select': 0, 'ev_window': 0, 'ev_crossfader': 0, 'ev_tempo_set': 0, 'ev_pattern_select': 0, 'ev_pattern_edited': 0, 'ev_arr_mode': 0, 'ev_arr_row': 0, 'ev_track_play': 0}, counts
    at = ln.tables['ev_draw'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['hello_draw'], 0)


# ---- seq-events (the Octatrack's step fire as events) ------------------------------------

# The sequencer builds each track's next step with two routines, builder(track, bank, pattern,
# step, n): the audio tracks' at 0x4009d1e8 and the MIDI tracks' at 0x4009cf4c. seq-events-ot
# hooks each one's entry (a jmp over two instructions, replayed) and the trig condition's answer.
SEQ_OT_SITES = {
    0x4009d1e8: ('4fefff9848d77cfc', 'jmp', 'sq_site_abuild'),
    0x4009d354: ('4fef00104a80', 'jsr', 'sq_site_acond'),
    0x4009cf4c: ('4fefffd848d73cfc', 'jmp', 'sq_site_mbuild'),
    0x4009d036: ('4fef00104a80', 'jsr', 'sq_site_mcond'),
}
# Every site of the 34 v1.0 conversions (irpina/octabam2elemod) in the two builders and their
# neighbourhood, 0x4009cc00-0x4009e500: MIDI SCENES' `plock`, the MIDI builder's last
# instructions. The builder returns through sq_tramp, so that conversion works beside it.
V10_BUILDERS = ((0x4009d1de, 10),)


def seq_ot_asm():
    with open(os.path.join(ROOT, 'mods', 'seq-events-ot', 'seq.s')) as fh:
        return fh.read()


def test_seq_events_ot_sites():
    """mods/seq-events-ot: each site replaces the whole stock instructions it names, the entries
    replay them from the stock words and go on at the instruction after, the condition sites
    follow the stock condition's call and precede the branch that reads its flags, the frames the
    C relies on are the stock code's, and no site overlaps the v1.0 conversions' or any
    companion's."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'seq-events-ot', 'mod.json')) as fh:
        j = json.load(fh)
    src = seq_ot_asm()
    assert len(j['sites']) == len(SEQ_OT_SITES) == 4
    for s in j['sites']:
        addr = int(s['addr'], 16)
        stock_hex, op, target = SEQ_OT_SITES[addr]
        assert (s['stock'], s['op'], s['target']) == (stock_hex, op, target), hex(addr)
        o = addr - DEV.main_load
        assert img[o:o + len(stock_hex) // 2].hex() == stock_hex, hex(addr)
    # the condition: jsr 0x400a5164 (track, step, condition, immediate), then lea 16(sp),sp;
    # tst.l d0 (the site), then bne.w
    for addr in (0x4009d354, 0x4009d036):
        o = addr - DEV.main_load
        assert img[o - 6:o] == bytes.fromhex('4eb9400a5164'), hex(addr)
        assert img[o + 6:o + 8] == b'\x66\x00', hex(addr)
    # the entries: the stock words, replayed, then on at the third instruction
    for label, addr, frame_hex, arg0 in (('sq_site_abuild', 0x4009d1e8, '4fefff9848d77cfc', '2e2f006c'),
                                         ('sq_site_mbuild', 0x4009cf4c, '4fefffd848d73cfc', '262f002c')):
        block = re.search(r'^%s:\n(.*?)(?=^\S|\Z)' % label, src, re.M | re.S).group(1)
        words = b''.join(int(w, 16).to_bytes(2, 'big')
                         for line in block.splitlines() if line.strip().startswith('.word')
                         for w in line.split('|')[0].strip()[5:].split(','))
        assert words.hex() == frame_hex, label
        assert re.search(r'jmp\s+0x%08x' % (addr + 8), block), label
        # the instruction after loads the first argument, at the frame's size + the return address
        o = addr - DEV.main_load
        assert img[o + 8:o + 12].hex() == arg0, label
    # the condition stub frees the call's four words and returns the flags of tst.l d0; it finds the
    # builder's return address above the builder's frame (the prologue's size), the call's four
    # words and its own return
    block = re.search(r'\.macro  COND name, retslot\n(.*?)\.endm', src, re.S).group(1)
    assert 'lea     16(%sp), %sp' in block and 'tst.l   %d0' in block
    for label, addr in (('sq_site_acond', 0x4009d1e8), ('sq_site_mcond', 0x4009cf4c)):
        frame = -struct.unpack('>h', img[addr - DEV.main_load + 2:addr - DEV.main_load + 4])[0]    # lea -N(sp),sp
        m = re.search(r'^\s+COND\s+%s,\s*(\d+)' % label, src, re.M)
        assert int(m.group(1)) == 4 + 16 + frame, label
    # the layout dev.h hard-codes, from the builders' own immediates
    for addr, hexs in ((0x4009d1fc, '223c0009b340'), (0x4009d208, 'd7fc400e21e0'),   # bank stride, base
                       (0x4009d212, '263c00008ed8'), (0x4009d2d8, '203c0000091a'),   # pattern, audio track
                       (0x4009cf68, '223c0009b340'), (0x4009cf74, 'd5fc400e21e0'),   # the MIDI builder's
                       (0x4009cfd2, '203c000008b0')):                                # a MIDI track
        o = addr - DEV.main_load
        assert img[o:o + 6].hex() == hexs, hex(addr)
    # clear of the v1.0 conversions' sites, core's, and the companions'
    others = list(V10_BUILDERS)
    for mod in ('core-ot', 'intercepts-ot', 'dspbus-ot'):
        with open(os.path.join(ROOT, 'mods', mod, 'mod.json')) as fh:
            for s in json.load(fh).get('sites', []):
                others.append((int(s['addr'], 16), len(s['stock']) // 2))
    for addr, (stock_hex, _op, _t) in SEQ_OT_SITES.items():
        n = len(stock_hex) // 2
        for a, m in others:
            assert not (a < addr + n and addr < a + m), (hex(addr), hex(a))
    tables = ['ev_fire_step', 'ev_gen_trig', 'ev_fire_trig', 'ev_fire_cond', 'ev_gen_notes', 'ev_fire_notes',
              'ev_fire_vel', 'ev_fire_locks', 'ev_step_built']
    assert sorted(j['collections']) == sorted(tables) and all(v == 4 for v in j['collections'].values())
    assert [(x['event'], x['fn'], x['order']) for x in j['subscribe']] == [
        ('ev_tick', 'sq_tick', 10), ('ev_tick', 'sq_tick_end', 90)]
    assert j['requires'] == ['core']


def test_seq_events_ot_builds_and_links():
    """mods/seq-events-ot and examples/euclid-ot with core-ot: the build calls no library
    function (it imports only its eight tables), the example names no firmware address, the
    handler lands in its table, the lot takes at most one reserve unit more than core alone,
    and linked with core alone the mod changes only its four sites: each is the jmp (padded)
    or jsr the SDK promises."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    tables = ['ev_fire_step', 'ev_gen_trig', 'ev_fire_trig', 'ev_fire_cond', 'ev_gen_notes', 'ev_fire_notes',
              'ev_fire_vel', 'ev_fire_locks', 'ev_step_built']
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        sq, m = build.build(os.path.join(ROOT, 'mods', 'seq-events-ot'), SYX, tmp)
        ex, e = build.build(os.path.join(ROOT, 'examples', 'euclid-ot'), SYX, tmp)
        assert os.path.basename(sq) == 'seq-events-0.2.elemod'
        assert sorted(m.imports) == sorted(tables), m.imports
        for name in ('sq_clock', 'sq_track_info', 'sq_stored', 'sq_rearm', 'sq_tick', 'sq_tick_end',
                     'sq_site_abuild', 'sq_site_mbuild', 'sq_site_acond', 'sq_site_mcond', 'sq_tramp0',
                     'sq_tramp1', 'sq_tramp2'):
            assert name in m.symbols, name
        assert not e.imports and not e.sites and 'euclid_trig' in e.exports       # no firmware address
        mods = [elemod.load_any(p) for p in (core, ex, sq)]
        assert link.check(mods, img) == []
        ln = link.link(mods, img)
        alone = link.link([elemod.load_any(core)], img)
        core_sites = [(s['addr'] - DEV.main_load, s['len']) for s in elemod.load_any(core).sites]
        # the lot takes at most one reserve unit past core's own (core 0.5 and later grow it)
        assert ln.layout['reserve']['units'] <= alone.layout['reserve']['units'] + 1, \
            (ln.layout['reserve'], alone.layout['reserve'])
    own = core_own()
    counts = {t: ln.tables[t][1] - own.get(t, 0) for t in ln.tables}
    assert counts['ev_gen_trig'] == 1 and counts['ev_tick'] == 2, counts
    assert all(counts[t] == 0 for t in tables if t != 'ev_gen_trig'), counts
    at = ln.tables['ev_gen_trig'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['euclid_trig'], 0)
    # only the four sites differ from core alone, in the stock image's own bytes; and core's
    # own sites when the reserve differs, since they hold the arena's place past it
    windows = [(a - DEV.main_load, len(h) // 2) for a, (h, _op, _t) in SEQ_OT_SITES.items()]
    if ln.layout['reserve'] != alone.layout['reserve']:
        windows += core_sites
    for i in range(len(img)):
        if ln.image[i] != alone.image[i]:
            assert any(w <= i < w + k for w, k in windows), hex(i + DEV.main_load)
    for addr, (hexs, op, target) in SEQ_OT_SITES.items():
        o = addr - DEV.main_load
        want = (b'\x4e\xf9' if op == 'jmp' else b'\x4e\xb9') + struct.pack('>I', ln.map[target])
        if op == 'jmp':
            want += b'\x4e\x71'                                             # the pad over the 8 bytes
        assert ln.image[o:o + len(want)] == want, hex(addr)


# The record a build stages (ev_step_built, mods/seq-events-ot/dev.h `dev_staged`): the arrays the two builders write
# and the sequencer's tick copies out and clears. The immediates in the stock image, by what they are.
STAGED = (
    # (what, address, the instruction's stock bytes, the dev.h names whose value its immediate is)
    ('audio builder: kind word', 0x4009d422, '41f946c7a810', ('ST_KIND',)),
    ('audio builder: length index', 0x4009d458, '41f946c7a14c', ('ST_LENGTH',)),
    ('audio builder: time', 0x4009d3f2, '41f946c7a830', ('ST_TIME',)),
    ('audio builder: span', 0x4009d4d0, '41f946c77bfa', ('ST_SPAN',)),
    ('audio builder: recorder flags', 0x4009d9fa, '41f946c7a6c0', ('ST_REC',)),
    ('audio builder: recorder time', 0x4009d9e0, '41f946c7a9de', ('ST_REC_TIME',)),
    ('audio builder: staging lock rows (n = -1)', 0x4009d234, '41f946c7aa24', ('ST_ALOCKS',)),
    ('audio builder: staging slide steps (n = -1)', 0x4009d23e, '43f946c77c32', ('ST_ADELTAS',)),
    ('audio builder: 256 bytes a pending slot (lsl #8)', 0x4009d256, 'e188', ()),
    ('audio builder: pending lock rows', 0x4009d25a, 'd3fc46c7ab30', ('PEND_ALOCKS',)),
    ('audio builder: pending slide steps, 256 bytes a slot', 0x4009d264, '068046c76ac0', ('PEND_ADELTAS',)),
    ('audio builder: 32 bytes a track in the slide steps', 0x4009d704, '2807eb8c', ()),
    ('MIDI builder: kind word', 0x4009d0f4, '41f946c7a810', ('ST_KIND',)),
    ('MIDI builder: length index', 0x4009d126, '41f946c7a14c', ('ST_LENGTH',)),
    ('MIDI builder: time', 0x4009d0e6, '41f946c7a830', ('ST_TIME',)),
    ('MIDI builder: span', 0x4009d16c, '41f946c77bfa', ('ST_SPAN',)),
    ('MIDI builder: staging lock rows (n = -1)', 0x4009cf7a, '4bf946c7a6f0', ('ST_MLOCKS',)),
    ('MIDI builder: 256 bytes a pending slot (lsl #8)', 0x4009cf88, 'e188', ()),
    ('MIDI builder: pending lock rows', 0x4009cf8c, 'dbfc46c78960', ('PEND_MLOCKS',)),
    # the tick copies a build's words out right after it, then clears the kind and recorder words: a kind of 0
    # after a build is "nothing staged"
    ('tick: copies the kind word to the pending slot', 0x400a2e1c, '41f946c7a810', ('ST_KIND',)),
    ('tick: copies the time', 0x400a2e02, '41f946c7a830', ('ST_TIME',)),
    ('tick: copies the length index', 0x400a3342, '41f946c7a14c', ('ST_LENGTH',)),
    ('tick: copies the span', 0x400a335a, '41f946c77bfa', ('ST_SPAN',)),
    ('tick: clears the kind word (audio)', 0x400a336e, '41f946c7a81042b0d800', ('ST_KIND',)),
    ('tick: clears the recorder flags (audio)', 0x400a3420, '41f946c7a6c042b0d800', ('ST_REC',)),
    ('tick: clears the kind word (MIDI)', 0x400a3bc8, '41f946c7a81042b0d800', ('ST_KIND',)),
)


def test_seq_events_ot_staged_record():
    """ev_step_built's pointers (mods/seq-events-ot/dev.h dev_staged) are the arrays the builders write and the tick
    copies out: each immediate is in the stock image where the comment says, the names in dev.h have those values, and
    struct sq_built (octatrack/seq.h) has the eight pointers dev_staged fills, in its order."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'seq-events-ot', 'dev.h')) as fh:
        dev_h = fh.read()
    defs = {m.group(1): int(m.group(2), 16)
            for m in re.finditer(r'^#define\s+((?:ST|PEND)_\w+)\s+(0x[0-9a-fA-F]+)u?\b', dev_h, re.M)}
    assert sorted(defs) == sorted(['ST_KIND', 'ST_LENGTH', 'ST_SPAN', 'ST_TIME', 'ST_REC', 'ST_REC_TIME', 'ST_ALOCKS',
                                   'ST_ADELTAS', 'PEND_ALOCKS', 'PEND_ADELTAS', 'ST_MLOCKS', 'PEND_MLOCKS']), sorted(defs)
    seen = set()
    for what, addr, hexs, names in STAGED:
        o = addr - DEV.main_load
        assert img[o:o + len(hexs) // 2].hex() == hexs, (what, hex(addr))
        for nm in names:
            assert '%08x' % defs[nm] in hexs, (what, nm)
            seen.add(nm)
    assert seen == set(defs), sorted(set(defs) - seen)
    # a pending slot is 256 bytes (8 tracks of 32), the staging row (n = -1) just before slot 0
    assert 0 < defs['PEND_ALOCKS'] - defs['ST_ALOCKS'] < 256 + 32
    # struct sq_built: the order dev_staged fills
    with open(os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack', 'seq.h')) as fh:
        hdr = fh.read()
    body = re.search(r'struct sq_built \{(.*?)\n\};', hdr, re.S).group(1)
    members = re.findall(r'^\s+\w+\s+\*(\w+);', body, re.M)
    assert members == ['locks', 'deltas', 'kind', 'length', 'span', 'time', 'recorder', 'rec_time'], members
    assert 'sizeof(struct sq_built) == 32' in dev_h
    # nothing but the stock builders' own arrays: the tick's other staging words are not offered
    assert 'ev_step_built_fn' in hdr and 'const struct sq_built *rec' in hdr


def test_seq_events_ot_step_built_links():
    """The ev_step_built probe (tests/fixtures/octatrack-step-built) subscribes to the new table: one entry, the
    handler, and no site of its own; with a step-stage example beside seq-events the lot still takes at most one
    reserve unit more than core alone (the event's code did not push the mod over another page)."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        sq, m = build.build(os.path.join(ROOT, 'mods', 'seq-events-ot'), SYX, tmp)
        pb, p = build.build(os.path.join(ROOT, 'tests', 'fixtures', 'octatrack-step-built'), SYX, tmp)
        ex, _e = build.build(os.path.join(ROOT, 'examples', 'euclid-ot'), SYX, tmp)
        assert not p.imports and not p.sites and 'bp_built' in p.exports
        mods = [elemod.load_any(x) for x in (core, sq, pb)]
        assert link.check(mods, img) == []
        ln = link.link(mods, img)
        small = link.link([elemod.load_any(x) for x in (core, sq, ex)], img)
        alone = link.link([elemod.load_any(core)], img)
    assert ln.tables['ev_step_built'][1] == 1 and ln.tables['ev_gen_trig'][1] == 0
    at = ln.tables['ev_step_built'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>II', ln.image[o:o + 8]) == (ln.map['bp_built'], 0)
    assert small.layout['reserve']['units'] <= alone.layout['reserve']['units'] + 1, \
        (small.layout['reserve'], alone.layout['reserve'])


def test_seq_events_ot_beside_the_companions():
    """seq-events-ot links beside the Octatrack's other companions (intercepts, the DSP bus)."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        built = [build.build(os.path.join(ROOT, 'mods', d), SYX, tmp)[0]
                 for d in ('core-ot', 'seq-events-ot', 'intercepts-ot', 'dspbus-ot')]
        mods = [elemod.load_any(p) for p in built]
        assert link.check(mods, img) == []
        link.link(mods, img)


# ---- trig-events (the machine trig dispatch in the frame interrupt) -----------------------

# The frame interrupt goes through the audio tracks (d3 = 0..7, 0x4000d3fc-0x4000d55e). For a track
# with a trig (bit 4 of the flag byte at 0x46104d0c + d3) it takes the track's machine's function
# from the table at 0x400d6454 and calls it, pushing three words (0x4000d490, 0x4000d498,
# 0x4000d49a); the three are popped at 0x4000d4ce. trig-events-ot hooks the three instructions at
# 0x4000d496 (mvz.b (a1),d0; move.l d0,-(sp); move.l d3,-(sp)).
TT_SITE = 0x4000d496
TT_STOCK = '71912f002f03'
# What the stock image has around it, which the stub relies on: (address, bytes)
TT_CONTEXT = (
    (0x4000d3da, '45f946104d0c'),       # lea 0x46104d0c,a2: the flag bytes
    (0x4000d3ea, '2e3c80000eb4'),       # move.l #0x80000eb4,d7: the machine bytes
    (0x4000d3f0, '2c3c400d6454'),       # move.l #0x400d6454,d6: the machines' functions
    (0x4000d47a, '79012246'),           # mvs.b d1,d4; movea.l d6,a1
    (0x4000d47e, '20714c00'),           # movea.l (0,a1,d4.l*4),a0
    (0x4000d490, '2f00226f00ac'),       # move.l d0,-(sp); movea.l 172(sp),a1
    (0x4000d49c, '4e90'),               # jsr (a0)
    (0x4000d49e, '2239800000e0'),       # move.l 0x800000e0,d1: after the call, d1 is reloaded
    (0x4000d4ce, '4fef000c'),           # lea 12(sp),sp: the caller pops the three words
)
# What the 34 v1.0 conversions (irpina/octabam2elemod) hook in the interrupt's loop and its
# neighbourhood, 0x4000d3e0-0x4000d570: nothing. Octabam's newer modules (sambanks/octabam b085c4d)
# are not in the shop: LOAD METER 0x4000d310 (6), MUTE MODES 0x4000d498 (6), cxosc 0x4000d514 (8), EUCLID 0x4000d562 (6).
# trig-events takes MUTE MODES' bytes on purpose (its hook is this event); the other three it clears.
TT_V10 = ()
TT_UPSTREAM = ((0x4000d310, 6), (0x4000d514, 8), (0x4000d562, 6))
TT_MUTE_MODES = (0x4000d498, 6)

# trig-events 0.2: STOP's tail kill, in the record builder (0x40004bd4). For a track d4 in the held
# mask (the byte at 0x8000184b, read into the stack word sp@(50) at 0x40004bf2) the builder tests
# the halfword at +56 of the track's record (a2) against stock's three reverbs and zeroes their
# tails; trig-events-ot hooks the two instructions at 0x40004d0c that load it.
TK_SITE = 0x40004d0c
TK_STOCK = '302a00380680ffffffec'
TK_CONTEXT = (
    (0x40004bf2, '2f410032'),               # move.l d1,sp@(50): the held mask, from the byte below
    (0x40004bec, '73b98000184b'),           # mvz.b 0x8000184b,d1
    (0x40004d04, '242f0032'),               # move.l sp@(50),d2
    (0x40004d08, '09026722'),               # btst d4,d2; beq.s 0x40004d2e: not held, past the test
    (0x40004d16, '71c07202b2806510'),       # mvz.w d0,d0; moveq #2,d1; cmp.l d0,d1; bcs.s 0x40004d2e
    (0x40004d1e, '42423542001835420022'),   # clr.w d2; move.w d2,24(a2); move.w d2,34(a2)
    (0x40004d28, '420015400035'),           # clr.b d0; move.b d0,53(a2)
)
# the shop's v1.0 conversions (octabam 363861e) have nothing in 0x40004cf0-0x40004d30; octabam's newer
# BBD (b085c4d, not in the shop) detours these ten bytes, on purpose (its kill is this event).
TK_V10 = ()
TK_UPSTREAM_SAME = (0x40004d0c, 10)


def tt_asm():
    with open(os.path.join(ROOT, 'mods', 'trig-events-ot', 'trig.s')) as fh:
        return fh.read()


def test_trig_events_ot_site():
    """mods/trig-events-ot: its one site replaces three whole stock instructions, the stub replays
    them and goes on at the call (or, vetoed, after it), the stock image has the loop the stub
    relies on, the stub keeps to the registers it saves and touches no EMAC state, and the site
    clears the v1.0 conversions, the companions and the upstream modules around it but for the
    one hook it is the event of (MUTE MODES')."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'trig-events-ot', 'mod.json')) as fh:
        j = json.load(fh)
    assert len(j['sites']) == 2
    s = [x for x in j['sites'] if int(x['addr'], 16) == TT_SITE][0]
    assert (int(s['addr'], 16), s['stock'], s['op'], s['target']) == (TT_SITE, TT_STOCK, 'jmp', 'tt_site')
    assert j['collections'] == {'ev_track_trig': 4, 'ev_tail_kill': 4} and j['requires'] == ['core'] and 'subscribe' not in j
    for addr, hexs in TT_CONTEXT:
        o = addr - DEV.main_load
        assert img[o:o + len(hexs) // 2].hex() == hexs, hex(addr)
    o = TT_SITE - DEV.main_load
    assert img[o:o + 6].hex() == TT_STOCK
    # three whole two-byte instructions, then the call at the site's end; no 32-bit word of the image
    # (a jmp or jsr target) aims at the site's inside
    assert img[o + 6:o + 8].hex() == '4e90'
    assert all(struct.pack('>I', TT_SITE + k) not in img for k in (2, 4))
    # the stub: its code without comments, whitespace squeezed
    src = tt_asm()
    body = re.search(r'^tt_site:\n(.*)', src, re.M | re.S).group(1).split('| ---- the tail kill')[0]
    code = [re.sub(r'\s+', ' ', l.split('|')[0]).strip() for l in body.splitlines()]
    code = [c for c in code if c]
    assert code[:4] == ['.word 0x7191', 'move.l %d0, -(%sp)', 'move.l %d3, -(%sp)', 'tst.l ev_track_trig'], code[:4]
    jumps = [m.group(1) for m in (re.match(r'(?:\d+: )?jmp (\S+)$', c) for c in code) if m]
    assert jumps == ['0x4000d49c', '0x4000d49e', '0x4000d49c']      # the call; vetoed, past it; the call
    # registers: d0-d1 and a0-a2 are saved and put back, d3 is only pushed, nothing else is named
    assert set(re.findall(r'%([da][0-7]|sp)', ' '.join(code))) == {'d0', 'd1', 'd3', 'a0', 'a2', 'sp'}      # a1 as a0-a2
    assert [c for c in code if '%d3' in c] == ['move.l %d3, -(%sp)'] * 2
    # no EMAC instruction or register: the interrupt's mode (MACSR) and accumulators are not touched
    emac = re.compile(r'\b(mac|macl|macw|msac|msacl|msacw|movclr|mov[a-z]*\.l .*%(macsr|acc|mask))|%(macsr|acc|accext|mask)', re.I)
    assert not [c for c in code if emac.search(c)], code
    # clear of the other mods' sites
    others = [('v1.0', a, n) for a, n in TT_V10] + [('upstream', a, n) for a, n in TT_UPSTREAM]
    for mod in ('core-ot', 'intercepts-ot', 'dspbus-ot', 'seq-events-ot'):
        with open(os.path.join(ROOT, 'mods', mod, 'mod.json')) as fh:
            for x in json.load(fh).get('sites', []):
                others.append((mod, int(x['addr'], 16), len(x['stock']) // 2))
    for who, a, n in others:
        assert not (a < TT_SITE + 6 and TT_SITE < a + n), (who, hex(a))
    a, n = TT_MUTE_MODES
    assert a < TT_SITE + 6 and TT_SITE < a + n                      # the one hook it is the event of


def test_trig_events_ot_tail_kill_site():
    """mods/trig-events-ot 0.2: the tail kill's site replaces two whole stock instructions (the load
    of the FX2 id and the subtraction the reverb test starts with), the stub calls each handler with
    (record, track) as the C convention has it, keeps the interrupt's live registers and the EMAC, replays
    the two instructions after the handlers and goes on at the next instruction; the stock image has
    the held-mask test the site sits behind, and the site clears every other mod's, the companions'
    and the v1.0 conversions' but for octabam's newer BBD, whose kill it is the event of."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'trig-events-ot', 'mod.json')) as fh:
        j = json.load(fh)
    s = [x for x in j['sites'] if int(x['addr'], 16) == TK_SITE][0]
    assert (s['stock'], s['op'], s['target']) == (TK_STOCK, 'jmp', 'tk_site')
    o = TK_SITE - DEV.main_load
    assert img[o:o + 10].hex() == TK_STOCK
    for addr, hexs in TK_CONTEXT:
        q = addr - DEV.main_load
        assert img[q:q + len(hexs) // 2].hex() == hexs, hex(addr)
    ok, note = elemod.insn_check(img, TK_SITE, 10, DEV)
    assert ok, note
    # no 32-bit word of the image (a jmp or jsr target) aims at the site's inside
    assert all(struct.pack('>I', TK_SITE + k) not in img for k in (2, 4, 6, 8))
    # the stub
    src = tt_asm()
    body = src.split('| ---- the tail kill')[1]
    body = body[body.index('tk_site:') + len('tk_site:'):]
    code = [re.sub(r'^\d+: ', '', re.sub(r'\s+', ' ', l.split('|')[0]).strip()) for l in body.splitlines()]
    code = [c for c in code if c]
    assert code[:2] == ['tst.l ev_tail_kill', 'beq.s 2f'], code[:2]
    assert code[-3:] == ['.word 0x302a, 0x0038', '.word 0x0680, 0xffff, 0xffec', 'jmp 0x40004d16'], code[-3:]
    assert bytes.fromhex(TK_STOCK) == b''.join(
        int(w, 16).to_bytes(2, 'big') for c in code[-3:-1] for w in c[5:].split(','))
    # arguments, pushed right to left: the track (d4) and then the record (a2)
    k = code.index('move.l %d4, -(%sp)')
    assert code[k:k + 4] == ['move.l %d4, -(%sp)', 'move.l %a2, -(%sp)', 'movea.l %d0, %a0', 'jsr (%a0)'], code[k:k + 4]
    assert 'addq.l #8, %sp' in code
    # a3 walks the table and survives the handlers (callee-saved): it is saved; d2-d7, a2, a4-a6 are never named
    names = set(re.findall(r'%([da][0-7]|sp)', ' '.join(code)))
    assert names == {'d0', 'd1', 'd4', 'a0', 'a1', 'a2', 'a3', 'sp'}, names
    assert [c for c in code if c.startswith('movem.l')] == ['movem.l %d0-%d1/%a0-%a1/%a3, (%sp)', 'movem.l (%sp), %d0-%d1/%a0-%a1/%a3']
    emac = re.compile(r'\b(mac|macl|macw|msac|msacl|msacw|movclr|mov[a-z]*\.l .*%(macsr|acc|mask))|%(macsr|acc|accext|mask)', re.I)
    assert not [c for c in code if emac.search(c)], code
    # clear of every other site
    others = [('v1.0', a, n) for a, n in TK_V10]
    for mod in ('core-ot', 'intercepts-ot', 'dspbus-ot', 'seq-events-ot', 'usb-ot', 'machines-ot', 'settings-ot'):
        with open(os.path.join(ROOT, 'mods', mod, 'mod.json')) as fh:
            for x in json.load(fh).get('sites', []):
                others.append((mod, int(x['addr'], 16), len(x['stock']) // 2))
    for who, a, n in others:
        assert not (a < TK_SITE + 10 and TK_SITE < a + n), (who, hex(a))
    a, n = TK_UPSTREAM_SAME
    assert (a, n) == (TK_SITE, 10)                                  # BBD's bytes, exactly


def test_trig_events_ot_header_names_what_the_dispatch_reads():
    """octatrack/trig.h's absolute addresses are the ones the stock interrupt uses."""
    import re
    st, img = stock()
    with open(os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack', 'trig.h')) as fh:
        h = fh.read()
    for name, (addr, word) in {'OT_TRIG_FLAGS': (0x4000d3da, 0x46104d0c), 'OT_FRAME_KIND': (0x4000d3ea, 0x80000eb4),
                               'OT_FRAME_SIDE': (0x4000d460, 0x800000e0)}.items():
        m = re.search(r'#define %s\s+.*?(0x[0-9a-f]+)' % name, h)
        assert m and int(m.group(1), 16) == word, name
        o = addr - DEV.main_load
        assert struct.pack('>I', word) in img[o:o + 6], name                 # the immediate the interrupt loads
    assert 'OT_TRIG_TRACKS 8' in h


def test_trig_events_ot_builds_and_links():
    """mods/trig-events-ot with core-ot: no library call, the probe's two handlers land in its table
    in order, the lot needs at most one reserve unit more than core alone, and linked with core alone the mod changes
    only its site: the jmp the SDK promises, with the stub behind it."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        tt, m = build.build(os.path.join(ROOT, 'mods', 'trig-events-ot'), SYX, tmp)
        pr, p = build.build(os.path.join(ROOT, 'tests', 'fixtures', 'octatrack-track-trig'), SYX, tmp)
        assert os.path.basename(tt) == 'trig-events-0.2.elemod'
        assert sorted(m.imports) == ['ev_tail_kill', 'ev_track_trig'] and {'tt_site', 'tk_site'} <= set(m.symbols)
        assert not p.imports and not p.sites
        mods = [elemod.load_any(x) for x in (core, tt, pr)]
        assert link.check(mods, img) == []
        ln = link.link(mods, img)
        alone = link.link([elemod.load_any(core), elemod.load_any(tt)], img)
        only_core = link.link([elemod.load_any(core)], img)
        core_sites = [(s['addr'] - DEV.main_load, s['len']) for s in elemod.load_any(core).sites]
        # the lot is small: at most the one 6 KB unit that core's own end spills into (core-ot 0.22
        # fills its last unit, so the lot no longer always fits it)
        assert ln.layout['reserve']['units'] - only_core.layout['reserve']['units'] in (0, 1), \
            (ln.layout['reserve'], only_core.layout['reserve'])
        assert ln.layout['reserve']['end'] - only_core.layout['reserve']['end'] <= 6144
    assert ln.tables['ev_track_trig'][1] == 2 and alone.tables['ev_track_trig'][1] == 0
    at = ln.tables['ev_track_trig'][0]
    o = ln.layout['run_load'] + (at - DEV.ddr[0]) - DEV.main_load
    assert struct.unpack('>III', ln.image[o:o + 12]) == (ln.map['tp_handler_a'], ln.map['tp_handler_b'], 0)
    # the alone table is just its zero word, which is all the stub tests
    o = alone.layout['run_load'] + (alone.tables['ev_track_trig'][0] - DEV.ddr[0]) - DEV.main_load
    assert alone.image[o:o + 4] == b'\0\0\0\0'
    # only the site differs from core alone, in the stock image's own bytes; and core's own
    # sites when the reserve differs, since they hold the arena's place past it
    w = TT_SITE - DEV.main_load
    w2 = TK_SITE - DEV.main_load
    windows = [(w, 6), (w2, 10)]
    # core's pointers at its own tables (0.31's PATTERN SETTINGS panes) follow where the tables land
    with open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')) as fh:
        windows += [(int(s['addr'], 16) - DEV.main_load, 4) for s in json.load(fh)['sites']
                    if s['op'] == 'ptr' and (s['target'] in PSET_PANES or s['target'] in PERS_ARRAYS)]
    if alone.layout['reserve'] != only_core.layout['reserve']:
        windows += core_sites
    for i in range(len(img)):
        if alone.image[i] != only_core.image[i]:
            assert any(a <= i < a + n for a, n in windows), hex(i + DEV.main_load)
    assert alone.image[w:w + 6] == b'\x4e\xf9' + struct.pack('>I', alone.map['tt_site'])
    assert alone.image[w2:w2 + 6] == b'\x4e\xf9' + struct.pack('>I', alone.map['tk_site'])
    assert alone.image[w2 + 6:w2 + 10] == b'\x4e\x71\x4e\x71'           # the ten bytes: the jmp, two nops
    assert ln.tables['ev_tail_kill'][1] == 0 and alone.tables['ev_tail_kill'][1] == 0
    # the stubs are small: the no-handler paths are a few of these bytes, the walks the rest
    assert m.sections['.run']['len'] <= 192, m.sections['.run']['len']


def test_trig_events_ot_beside_the_companions():
    """trig-events-ot links beside the Octatrack's other companions (seq-events, intercepts, the DSP bus)."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        built = [build.build(os.path.join(ROOT, 'mods', d), SYX, tmp)[0]
                 for d in ('core-ot', 'trig-events-ot', 'seq-events-ot', 'intercepts-ot', 'dspbus-ot')]
        mods = [elemod.load_any(p) for p in built]
        assert link.check(mods, img) == []
        link.link(mods, img)


# ---- USB (usb-ot and its functions) ------------------------------------------------------


def test_the_usb_companion_sites():
    """mods/usb-ot: each site is whole stock instructions of the USB stack (and from 0.3 the frame
    transfer's state 7) and keeps clear of core-ot's bus; the stock device descriptor has one
    reference, the site that serves usb-ot's copy through the uncached alias."""
    with open(os.path.join(ROOT, 'mods', 'usb-ot', 'mod.json')) as fh:
        j = json.load(fh)
    st, img = stock()
    assert j['id'] == 'usb' and j['collections'] == {'ot_usb_functions': 4, 'ev_dsp_feed': 4}
    assert j['resources']['names'] == ['usb:stack'] and j['requires'] == ['core']
    for s in j['sites']:
        addr, n = int(s['addr'], 16), len(s['stock']) // 2
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == s['stock'], s['addr']
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (s['addr'], note)
        for a, h, _e in BUS_SITES.values():
            assert not (a < addr + n and addr < a + len(h) // 2), s['addr']
    assert img.count(struct.pack('>I', 0x400e2000)) == 1
    (dev,) = [s for s in j['sites'] if s['op'] == 'keep2']
    assert (dev['addr'], dev['target'], dev['addend']) == ('0x4001d82c', 'otu_dev', 0x08000000)
    core = {int(s['addr'], 16): len(s['stock']) // 2 for s in json.load(open(os.path.join(ROOT, 'mods', 'core-ot', 'mod.json')))['sites']}
    assert not any(a < S7_SITE + 8 and S7_SITE < a + n for a, n in core.items())


S7_SITE = 0x40004bc0            # the transfer chain's state 7: moveq #1,%d1 ; move.b %d1,0xfc04801d


def test_the_transfer_chains_state_7():
    """usb-ot 0.3's DSP feed: eDMA channel 0's interrupt (0x40004840) saves d0-d1/a0-a1, clears the
    request and jumps by the state at 0x46104d3e through the table at 0x400ab61a, whose entry 7 is
    the site; stock's state 7 unmasks the frame interrupt (INTC0 CIMR <- 1) and goes to the restore
    and rte without moving the state on, so a transfer started there comes back to it. The channel's
    interrupt is level 6, the frame interrupt's 5 (the levels usb-audio's ENDPTCTRL3 guard is for)."""
    st, img = stock()

    def at(a, n):
        return img[a - DEV.main_load:a - DEV.main_load + n]
    assert at(0x40004840, 26).hex() == '4feffff048d70303420013c0fc04401c20394610' \
                                       '4d3e41f9400a'
    assert at(0x4000485a, 8).hex() == 'b61a20700c004ed0'               # lea 0x400ab61a ; movea (a0,d0*4) ; jmp (a0)
    assert struct.unpack('>I', at(0x400ab61a + 4 * 7, 4))[0] == S7_SITE
    assert at(S7_SITE, 8).hex() == '720113c1fc04801d'
    assert at(S7_SITE + 8, 10).hex() == '4cd703034fef00104e73'            # the restore, rte
    assert img.count(bytes.fromhex('52b946104d3e')) == 7 and img.count(bytes.fromhex('42b946104d3e')) == 1
    assert at(0x400097bc, 8).hex() == '740613c2fc048048'               # ICR8 (eDMA 0) <- 6
    assert at(0x4001fc2e, 8).hex() == '700513c0fc048041'               # ICR1 (the frame) <- 5
    with open(os.path.join(ROOT, 'mods', 'usb-ot', 'mod.json')) as fh:
        (site,) = [x for x in json.load(fh)['sites'] if int(x['addr'], 16) == S7_SITE]
    assert (site['op'], site['target'], site['stock']) == ('jmp', 'otu_seam_state7', '720113c1fc04801d')
    ok, note = elemod.insn_check(img, S7_SITE, 8, DEV)
    assert ok, note


def test_usb_midi_is_a_usb_function():
    """usb-ot alone has an empty function table; with usb-midi-ot its record is the one
    entry and its handlers are on ev_midi_out and ev_midi_out_rt. The device descriptor's
    reference serves usb-ot's copy, uncached. A function needs usb-ot, and core-ot 0.4."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, usb, midi = (elemod.load_any(build.build(os.path.join(ROOT, 'mods', d), SYX, tmp)[0])
                           for d in ('core-ot', 'usb-ot', 'usb-midi-ot'))
        alone = link.link([core, usb], img)
        ln = link.link([core, usb, midi], img)

    def table(ln, name, n):
        o = ln.layout['run_load'] + (ln.tables[name][0] - DEV.ddr[0]) - DEV.main_load
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    assert alone.tables['ot_usb_functions'][1] == 0 and table(alone, 'ot_usb_functions', 1) == (0,)
    assert ln.tables['ot_usb_functions'][1] == 1
    assert table(ln, 'ot_usb_functions', 2) == (ln.map['usb_midi'], 0)
    assert mods_words(ln, 'ev_midi_out') == [ln.map['usbmidi_out']]
    assert mods_words(ln, 'ev_midi_out_rt') == [ln.map['usbmidi_out_rt']]
    o = 0x4001d82c - DEV.main_load
    assert ln.image[o:o + 6] == b'\x48\x79' + struct.pack('>I', ln.map['otu_dev'] + 0x08000000)
    assert any('requires usb' in p for p in link.check([core, midi], img))


def test_usb_audio_is_a_usb_function_with_its_layout_a_setting():
    """mods/usb-audio-ot, one mod: its record is in ot_usb_functions (ABI 2: the last word, `enabled`,
    is set; USB MIDI's record is ABI 1 and has none), its producer on core-ot's ev_frame_end and its
    layout in ot_settings as an early card option (OFF, MAIN, M+C, MSTR, TRKS, ALL: labels short
    enough for the menu's value column; the default ALL). It links with and without settings-ot,
    beside USB MIDI whatever the order the mods come in (MIDI's record first by order: its interfaces
    1-2, audio's 3-4), and hooks no stock code. It needs usb-ot; the four folders of 0.1's other
    layouts are gone."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, usb, midi, sets, audio = (elemod.load_any(build.build(os.path.join(ROOT, 'mods', d), SYX, tmp)[0])
                                        for d in ('core-ot', 'usb-ot', 'usb-midi-ot', 'settings-ot', 'usb-audio-ot'))
    assert not [d for d in os.listdir(os.path.join(ROOT, 'mods'))
                if d.startswith('usb-audio-') and d not in ('usb-audio-ot', 'usb-audio-in-ot')]

    def at(ln, addr):
        return ln.layout['run_load'] + (addr - DEV.ddr[0]) - DEV.main_load

    def table(ln, name, n):
        o = at(ln, ln.tables[name][0])
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    def string(ln, addr):
        o = at(ln, addr)
        return ln.image[o:ln.image.index(b'\0', o)].decode()

    assert audio.id == 'usb-audio' and not audio.sites and audio.names == ['usb:ep3-in']
    assert audio.version == '0.3' and usb.version == '0.3' and audio.weak == {'usba_in'}
    ln = link.link([core, usb, audio], img)
    # without audio in, its record is core's zeros (abi 0)
    refs = [(o, add) for sec, o, t, g, add in audio.relocs if g == 'sym:usba_in']
    run = ln.layout['sections']['usb-audio .run']
    assert refs and all(struct.unpack('>I', ln.image[at(ln, run + o):][:4])[0] == ln.map['core_zero'] + add
                        for o, add in refs)
    assert table(ln, 'ot_usb_functions', 2) == (ln.map['usb_audio'], 0)
    assert table(ln, 'ev_frame_end', 2) == (ln.map['usba_frame'], 0)
    assert table(ln, 'ot_settings', 2) == (ln.map['usba_setting'], 0)
    both = link.link([core, usb, audio, midi], img)
    assert table(both, 'ot_usb_functions', 3) == (both.map['usb_midi'], both.map['usb_audio'], 0)
    full = link.link([core, usb, audio, sets, midi], img)
    assert table(full, 'ot_settings', 2) == (full.map['usba_setting'], 0)
    assert link.check([core, usb, midi, sets, audio], img) == []

    defs = _c_defs(os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'octatrack', 'usb.h'))
    assert (defs['OT_USB_ABI'], defs['OT_USB_ABI_1']) == (2, 1)
    rec = struct.unpack('>13I', both.image[at(both, both.map['usb_audio']):][:52])
    assert rec[0] == 2 and rec[12] != 0                              # abi, enabled
    old = struct.unpack('>13I', both.image[at(both, both.map['usb_midi']):][:52])
    assert old[0] == 1 and old[12] == 0                              # abi 1: always on

    o = at(ln, ln.map['usba_setting'])
    abi, tag, key_kind_scope, group, name, lo, hi, labels, var, dflt, changed =         struct.unpack('>IIIIIiiIIiI', ln.image[o:o + 44])
    assert (abi, tag) == (1, int.from_bytes(b'USBA', 'big'))
    assert (key_kind_scope >> 16, (key_kind_scope >> 8) & 0xff, key_kind_scope & 0xff) == (1, 1, 0x80)   # key 1, OPTION, CARD | EARLY
    assert (string(ln, group), string(ln, name)) == ('USB AUDIO', 'LAYOUT') and group == ln.map['usba_group']
    assert (lo, hi, dflt, changed) == (0, 5, 5, 0)
    names = [string(ln, struct.unpack('>I', ln.image[at(ln, labels) + 4 * k:][:4])[0]) for k in range(6)]
    assert names == ['OFF', 'MAIN', 'M+C', 'MSTR', 'TRKS', 'ALL'], names
    assert all(len(n) <= 4 for n in names)                           # the menu's value column
    o = at(ln, var)
    assert struct.unpack('>i', ln.image[o:o + 4])[0] == 5            # the default, until the companion sets it
    assert any('requires usb' in p for p in link.check([core, audio], img))


def test_usb_audio_in_is_an_add_on():
    """mods/usb-audio-in-ot: usb-audio's audio in, a mod of its own because its DSP side needs the DSP
    bus. usb-audio's weak import of its record resolves to it; its feed is usb-ot's one ev_dsp_feed
    handler, its inject an ev_dsp_rx handler whose words are dsp_asm's for where it lands; its setting
    IN (OFF, AB, CD, ABCD; OFF by default, early, on the card) follows LAYOUT under usb-audio's
    heading. It claims EP3 OUT and the feed, hooks no stock code itself, and is refused without
    usb-audio, without the DSP bus, and beside a second feeder."""
    import shutil
    import subprocess
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    asm = os.environ.get('ELEKLOADER_DSP_ASM', '')
    if not os.path.isfile(asm):
        raise Skip('ELEKLOADER_DSP_ASM (octabam\'s dsp_asm) not given')
    st, img = stock()
    ex = os.path.join(ROOT, 'mods', 'usb-audio-in-ot')
    with tempfile.TemporaryDirectory() as tmp:
        core, usb, sets, audio, bus, ain = (elemod.load_any(build.build(os.path.join(ROOT, 'mods', d), SYX, tmp)[0])
                                            for d in ('core-ot', 'usb-ot', 'settings-ot', 'usb-audio-ot', 'dspbus-ot',
                                                      'usb-audio-in-ot'))
    assert ain.id == 'usb-audio-in' and not ain.sites and sorted(ain.names) == ['dsp:feed', 'usb:ep3-out']
    assert ain.requires == ['core', 'usb', 'usb-audio', 'dspbus']
    ln = link.link([core, usb, audio, bus, ain, sets], img)

    def at(addr):
        return ln.layout['run_load'] + (addr - DEV.ddr[0]) - DEV.main_load

    def long(addr):
        return struct.unpack('>I', ln.image[at(addr):][:4])[0]

    def table(name, n):
        return tuple(long(ln.tables[name][0] + 4 * k) for k in range(n))

    def string(addr):
        o = at(addr)
        return ln.image[o:ln.image.index(b'\0', o)].decode()

    refs = [(o, add) for sec, o, t, g, add in audio.relocs if g == 'sym:usba_in']
    assert refs and all(long(ln.layout['sections']['usb-audio .run'] + o) == ln.map['usba_in'] + add for o, add in refs)
    rec = struct.unpack('>5I', ln.image[at(ln.map['usba_in']):][:20])
    assert rec[0] == 1 and all(rec[1:])                              # USBA_IN_ABI, four calls
    assert table('ev_dsp_feed', 2) == (ln.map['usbi_feed'], 0)
    assert table('ot_settings', 3) == (ln.map['usba_setting'], ln.map['usbi_setting'], 0)
    o = at(ln.map['usbi_setting'])
    abi, tag, kks, group, name, lo, hi, labels, var, dflt, changed = struct.unpack('>IIIIIiiIIiI', ln.image[o:o + 44])
    assert (abi, tag, kks) == (1, int.from_bytes(b'USBI', 'big'), 1 << 16 | 1 << 8 | 0x80)    # key 1, OPTION, CARD | EARLY
    assert group == ln.map['usba_group'] and string(name) == 'IN'
    assert (lo, hi, dflt, changed) == (0, 3, 0, 0) and ln.layout['bss'][0] <= var < ln.layout['bss'][1]   # 0: OFF
    assert [string(long(labels + 4 * k)) for k in range(4)] == ['OFF', 'AB', 'CD', 'ABCD']
    # the state-7 site is usb-ot's: a jmp to its seam, nop-padded
    s7 = S7_SITE - DEV.main_load
    assert ln.image[s7:s7 + 8] == b'\x4e\xf9' + struct.pack('>I', ln.map['otu_seam_state7']) + b'\x4e\x71'
    # the inject, where the linker put it: dsp_asm's own words for that address, after the bus's table
    w = ln.layout['dsp']['A']['sections']['usb-audio-in .dsp.A']
    with tempfile.TemporaryDirectory() as tmp:
        blob = os.path.join(tmp, 'inject.bin')
        subprocess.run([asm, '-in', os.path.join(ex, 'inject.asm'), '-org', '%x' % w, '-out', blob],
                       check=True, capture_output=True)
        with open(blob, 'rb') as fh:
            want = fh.read()
    o = AREA + 3 * (w - 0xaa8) - DEV.main_load
    assert ln.image[o:o + len(want)] == want
    rx, n_rx, _e = ln.tables['ev_dsp_rx']
    assert n_rx == 1 and words(ln.image, AREA + 3 * (rx - 0xaa8), 5) == [0x627000, 0x000204, 0x0bf080, w, 0x0c]
    # refused without what it needs, and beside another feeder
    assert any('requires usb-audio' in p for p in link.check([core, usb, bus, ain], img))
    assert any('requires dspbus' in p for p in link.check([core, usb, audio, ain], img))
    twin = link.Mod2(dict(json.loads(json.dumps(ain.doc)), id='usb-audio-in2'), 'twin')
    assert any('dsp:feed' in p for p in link.check([core, usb, audio, bus, ain, twin], img))


def test_the_machines_sites():
    """mods/machines-ot: its 35 sites are stock, whole instructions, and none is core-ot's or the
    intercepts'; the two places that enter machines.c with the caller's stack (the Part validator
    and the FLEX renderer) are the prologues seams.s replays; the page resolver keeps the
    registers the hooks after it read."""
    st, img = stock()

    def sites(name):
        with open(os.path.join(ROOT, 'mods', name, 'mod.json')) as fh:
            return json.load(fh)['sites']
    mine = sites('machines-ot')
    assert len(mine) == 35
    for s in mine:
        a, n = int(s['addr'], 16), len(s['stock']) // 2
        o = a - DEV.main_load
        assert img[o:o + n].hex() == s['stock'], s['addr']
        assert s['op'] in ('jmp', 'keep2'), s['addr']
        ok, note = elemod.insn_check(img, a, n, DEV)
        assert ok, (s['addr'], note)
    others = [(int(s['addr'], 16), len(s['stock']) // 2) for m in ('core-ot', 'intercepts-ot') for s in sites(m)]
    for s in mine:
        a, n = int(s['addr'], 16), len(s['stock']) // 2
        assert not any(b < a + n and a < b + m for b, m in others), s['addr']
    with open(os.path.join(ROOT, 'mods', 'machines-ot', 'seams.s')) as fh:
        src = fh.read()
    for site, stub, back in ((0x40002318, 'otm_stock_validate', 0x40002320), (0x40004008, 'ot_stock_render', 0x40004010)):
        o = site - DEV.main_load
        frame = struct.unpack('>h', img[o + 2:o + 4])[0]
        assert img[o:o + 2] == b'\x4f\xef' and img[o + 4:o + 8] == b'\x48\xd7\x7c\xfc', hex(site)
        body = src.split('%s:\n' % stub, 1)[1].split('\n\n', 1)[0]
        assert 'lea     %d(%%sp), %%sp' % frame in body and 'jmp     %#x' % back in body, stub
    # the page resolver's case 0 calls C, then goes on to the PLAYBACK load (0x40031ece), where
    # SYNTH MACHINE's and OCTA303's hooks read the part (d1) and the bank (a1): it keeps both
    body = src.split('otm_resolve:\n', 1)[1].split('\n\n', 1)[0]
    at = [body.find(x) for x in ('movem.l %d1/%a1, (%sp)', 'jsr     otm_page', 'movem.l (%sp), %d1/%a1',
                                 'jmp     0x40031ece')]
    assert -1 not in at and at == sorted(at), at


# machines-ot 0.2's three seams: the site, the bytes, the stub and where it goes back to.
MACHINES_02 = {
    'otm_tick_seam': (0x4005221e, '4ebaff1c' '4eb94007e940', 0x40052228),       # jsr 0x4005213c ; jsr 0x4007e940
    'otm_chooser_level': (0x400788c4, '7190' '7401' 'b480', 0x400788ca),       # mvz.b (a0),d0 ; moveq #1,d2 ; cmp.l
    'otm_slot_commit': (0x40079520, '7910' '1082' 'd089', 0x40079526),         # mvs.b (a0),d4 ; move.b d2,(a0) ; add.l
}
MACHINES_02_FACTS = (
    (0x40052214, '6708'),                   # the beq that lands on the tick site's first byte
    (0x40052228, '4eb9400316a0'),           # the screen's builders come after it
    (0x400788ca, '55c0' '7100' '5280' '23c0460e739a'),   # the window's level from the compare
    (0x40079510, '4c030800'),               # d0 = part * 6322 (d3 the Part)
    (0x40079514, '41f20800' 'd1c9' 'd1fc0008eda2'),      # a0 = bank (a2) + d0 + track (a1) + Part 0 + 0x22
    (0x40079526, '41f9100a4ef0' '11820800'),  # then stock stores d2 in the battery copy
)


def test_the_machines_02_seams():
    """machines-ot 0.2's tick, chooser level and slot commit: each site is its mod.json's, whole
    stock instructions that no branch from outside lands inside; its stub in seams.s goes back to
    the instruction after; no other Octatrack core, companion or v1.0 conversion takes its bytes;
    and the registers the stubs read are what the stock code leaves there."""
    st, img = stock()
    with open(os.path.join(ROOT, 'mods', 'machines-ot', 'mod.json')) as fh:
        mine = {s['target']: s for s in json.load(fh)['sites']}
    with open(os.path.join(ROOT, 'mods', 'machines-ot', 'seams.s')) as fh:
        src = fh.read()
    others = []
    for m in os.listdir(os.path.join(ROOT, 'mods')):
        if m.endswith('-ot') and m != 'machines-ot':
            with open(os.path.join(ROOT, 'mods', m, 'mod.json')) as fh:
                others += [(int(x['addr'], 16), len(x.get('stock', '')) // 2 or 4) for x in json.load(fh).get('sites', [])]
    others += list(V10_NEIGHBOURS) + list(V10_VOICE) + list(V10_BUILDERS)
    inside = {}
    for stub, (addr, stock_hex, back) in MACHINES_02.items():
        s, n = mine[stub], len(stock_hex) // 2
        assert (int(s['addr'], 16), s['stock'], s['op']) == (addr, stock_hex, 'jmp'), stub
        o = addr - DEV.main_load
        assert img[o:o + n].hex() == stock_hex, stub
        ok, note = elemod.insn_check(img, addr, n, DEV)
        assert ok, (stub, note)
        body = src.split('%s:\n' % stub, 1)[1].split('\n\n', 1)[0]
        assert 'jmp     %#x' % back in body and back == addr + n, stub
        for a, m in others:
            assert not (a < addr + n and addr < a + m), (stub, hex(a))
        for t in range(addr + 1, addr + n):
            inside[t] = stub
    for addr, h in MACHINES_02_FACTS:
        o = addr - DEV.main_load
        assert img[o:o + len(h) // 2].hex() == h, hex(addr)
    for o in range(0, len(img) - 6, 2):         # bra/bsr/bcc, jmp/jsr absolute or pc-relative
        w = struct.unpack('>H', img[o:o + 2])[0]
        pc, tgt = DEV.main_load + o, None
        if w & 0xf000 == 0x6000:
            d8 = w & 0xff
            if d8 == 0:
                tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
            elif d8 == 0xff:
                tgt = pc + 2 + struct.unpack('>i', img[o + 2:o + 6])[0]
            else:
                tgt = pc + 2 + (d8 - 256 if d8 & 0x80 else d8)
        elif w in (0x4ef9, 0x4eb9):
            tgt = struct.unpack('>I', img[o + 2:o + 6])[0]
        elif w in (0x4efa, 0x4eba):
            tgt = pc + 2 + struct.unpack('>h', img[o + 2:o + 4])[0]
        assert tgt not in inside, (hex(pc), hex(tgt), inside.get(tgt))
    # the tick site's first instruction is pc-relative: the stub calls its target absolutely
    o = 0x4005221e - DEV.main_load
    assert 0x4005221e + 2 + struct.unpack('>h', img[o + 2:o + 4])[0] == 0x4005213c
    assert 'jsr     0x4005213c' in src.split('otm_tick_seam:\n', 1)[1].split('\n\n', 1)[0]


def test_the_machine_probe_links():
    """tests/fixtures/octatrack-machine-probe with machines-ot 0.2: its record is ot_machines' entry
    and its handler ev_machine_set's; machines-ot alone has an empty ev_machine_set and no ev_tick
    handler (0.2 runs the machines' ui_tick from its own tick seam)."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        mach = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'machines-ot'), SYX, tmp)[0])
        probe, m = build.build(os.path.join(HERE, 'fixtures', 'octatrack-machine-probe'), SYX, tmp)
        alone = link.link([core, mach], img)
        ln = link.link([core, mach, elemod.load_any(probe)], img)

    def table(ln, name, n):
        o = ln.layout['run_load'] + (ln.tables[name][0] - DEV.ddr[0]) - DEV.main_load
        return struct.unpack('>%dI' % n, ln.image[o:o + 4 * n])

    assert alone.tables['ev_machine_set'][1] == 0 and alone.tables['ot_machines'][1] == 0
    assert alone.tables['ev_tick'][1] == core_own()['ev_tick']
    assert table(ln, 'ev_machine_set', 2) == (ln.map['mp_machine_set'], 0)
    assert table(ln, 'ot_machines', 2) == (ln.map['mp_machine'], 0)


def test_the_machines_companion_lists_a_machine():
    """mods/machines-ot with examples/crush-machine-ot: ot_machines holds CRUSH's record, whose fields
    sit where version 1 of the record has them; the grown name and page tables start as stock's;
    the FLEX renderer and the Part validator go to machines.c."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'gcc'):
        raise Skip('no m68k cross compiler')
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        core, _m = build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)
        mach, m = build.build(os.path.join(ROOT, 'mods', 'machines-ot'), SYX, tmp)
        crush, c = build.build(os.path.join(ROOT, 'examples', 'crush-machine-ot'), SYX, tmp)
        assert {'ot_stock_render', 'ot_part', 'ot_track_machine', 'ot_machine_row'} <= set(m.exports)
        assert set(c.imports) == {'ot_stock_render'}, c.imports
        ln = link.link([elemod.load_any(p) for p in (core, mach, crush)], img)
    run = ln.layout['run_load'] - DEV.main_load

    def ram(addr, n):
        o = run + (addr - DEV.ddr[0])
        return ln.image[o:o + n]
    at, count, _entry = ln.tables['ot_machines']
    assert count == 1
    rec = ln.map['crush_machine']
    assert struct.unpack('>II', ram(at, 8)) == (rec, 0)
    r = ram(rec, 80)
    assert struct.unpack('>I', r[0:4])[0] == 1 and r[4:8] == b'CR\x01\x01'      # abi, sig, versions
    label = struct.unpack('>I', r[8:12])[0]
    assert ram(label, 6) == b'CRUSH\0'
    assert struct.unpack('>III', r[12:24]) == (1, 0, 0x400d320c)                # PROTECT, FLEX's page, FLEX's defaults
    assert struct.unpack('>I', r[64:68])[0] == ln.map['crush_render']           # render
    assert r[24:64] == bytes(40) and r[68:80] == bytes(12)
    names, pages = ln.map['otm_names'], ln.map['otm_pages']
    o = 0x400a78c8 - DEV.main_load
    assert ram(names, 20) == img[o:o + 20]
    o = 0x400d5f38 - DEV.main_load
    assert ram(pages, 32) == img[o:o + 32]
    for site, fn in ((0x40004008, 'otm_render'), (0x40002318, 'otm_validate')):
        o = site - DEV.main_load
        assert ln.image[o:o + 8] == b'\x4e\xf9' + struct.pack('>I', ln.map[fn]) + b'\x4e\x71', fn


# ---- DSP code ---------------------------------------------------------------------------

HOOK = 0x400ef758               # payload A's P:0x88, move r2,x:>$204 (627000 000204)
AREA = 0x400f1771               # payload A's P:0xaa8, SPATIALIZER's first word
AREA_B = 0x401046c2             # payload B's P:0x868, SPATIALIZER's first word on core 1 (dspload-ot)


def le24(*ws):
    return b''.join(bytes((w & 0xFF, (w >> 8) & 0xFF, w >> 16)) for w in ws)


def words(b, at, n):
    o = at - DEV.main_load
    return [dsp.w24(b, o + 3 * i) for i in range(n)]


def dsp_docs(img):
    """(a bare core, a DSP bus, a mod with DSP code) as documents. The bus frees SPATIALIZER's
    words, declares ev_dsp_rx (the instruction it displaces, the entries, rts) and makes P:0x88
    `jsr >ev_dsp_rx`. The other mod has four words, the third the address of the fourth, and
    adds `jsr >its second word` to the table."""
    tgt = devices.target_of(DEV, REL)
    core = {'elemod': 2, 'id': 'core', 'version': '0', 'target': tgt,
            'sections': {'.boot': {'len': 2, 'parts': [['hex', '4e75']]}},
            'symbols': {'core_x': ['.boot', 0]}, 'exports': ['core_x']}
    o = HOOK - DEV.main_load
    hook = img[o:o + 6]
    bus = {'elemod': 2, 'id': 'dspbus', 'version': '0', 'target': tgt, 'sections': {},
           'requires': ['core'], 'resources': {'names': ['dsp:harvest:SPATIALIZER']},
           'collections': {'ev_dsp_rx': {'entry': 6, 'space': 'dsp.A', 'head': hook.hex(),
                                         'end': le24(0x00000c).hex()}},
           'imports': ['ev_dsp_rx'],
           'sites': [{'addr': '0x%08x' % HOOK, 'len': 6, 'kind': 'data', 'stock_sha256': sha(hook),
                      'new': (le24(0x0bf080) + bytes(3)).hex(),
                      'relocs': [[3, 'dsp24', 'sym:ev_dsp_rx', 0]]}]}
    sub = {'elemod': 2, 'id': 'dsptest', 'version': '0', 'target': tgt, 'requires': ['core'],
           'sections': {'.dsp.A': {'len': 12, 'parts': [['hex', le24(0, 0x60f400, 0, 0x0c).hex()]]}},
           'symbols': {'tst': ['.dsp.A', 0]},
           'relocs': [['.dsp.A', 6, 'dsp24', 'sec:.dsp.A', 3]],
           'contribute': [{'to': 'ev_dsp_rx', 'order': 50, 'data': (le24(0x0bf080) + bytes(3)).hex(),
                           'relocs': [[3, 'dsp24', 'sym:tst', 1]]}]}
    return core, bus, sub


def test_dsp_payloads_parse():
    """Both payloads walk to their end; P:0x88 and SPATIALIZER's words are where the profile
    and the bus expect them."""
    st, img = stock()
    for tag, (at, n) in DEV.dsp_payloads.items():
        recs = dsp.records(img, DEV, tag)
        assert recs and all(sp in (0, 1, 2) for sp, _a, _c, _w in recs), tag
    assert dsp.p_span(img, DEV, 'A', 0x88, 0x8a) == HOOK
    assert img[HOOK - DEV.main_load:HOOK - DEV.main_load + 6] == le24(0x627000, 0x000204)
    for tag, lo, hi, _nm, _w in DEV.dsp_areas:
        assert dsp.p_span(img, DEV, tag, lo, hi) == {'A': AREA, 'B': AREA_B}[tag]
    expect(lambda: dsp.p_span(img, DEV, 'A', 0x0, 0x100000), 'does not load P:0x00000-0xfffff')
    expect(lambda: dsp.records(img, DEV, 'C'), 'has no DSP payload C')


def test_dsp_code_links_into_the_area_a_mod_frees():
    st, img = stock()
    core, bus, sub = dsp_docs(img)
    mods = [link.Mod2(d, d['id']) for d in (core, bus, sub)]
    ln = link.link(mods, img)
    assert ln.layout['dsp'] == {'A': {'area': [0xaa8, 0xbad], 'used': [0xaa8, 0xab1],
                                      'name': 'dsp:harvest:SPATIALIZER',
                                      'sections': {'dsptest .dsp.A': 0xaa8},
                                      'tables': {'ev_dsp_rx': 0xaac}}}, ln.layout['dsp']
    assert 'dsptest .dsp.A' not in ln.layout['sections']
    assert ln.map['dsptest:tst'] == 0xaa8 and ln.map['ev_dsp_rx'] == 0xaac
    assert ln.tables['ev_dsp_rx'] == (0xaac, 1, 6) and ln.map['ev_dsp_rx_n'] == 1
    assert words(ln.image, HOOK, 2) == [0x0bf080, 0xaac]
    assert words(ln.image, AREA, 10) == [0, 0x60f400, 0xaab, 0x0c,          # the code, relocated
                                         0x627000, 0x000204, 0x0bf080, 0xaa9, 0x0c,  # the table
                                         words(img, AREA + 27, 1)[0]]       # then stock
    changed = [i for i in range(len(img)) if ln.image[i] != img[i]]
    assert all(HOOK <= DEV.main_load + i < HOOK + 6 or AREA <= DEV.main_load + i < AREA + 27
               for i in changed), hex(DEV.main_load + changed[0])
    # the bus alone: P:0x88 runs the displaced instruction and returns, as stock does
    ln = link.link(mods[:2], img)
    assert words(ln.image, AREA, 3) == [0x627000, 0x000204, 0x0c]
    assert ln.tables['ev_dsp_rx'] == (0xaa8, 0, 6)


def test_dsp_code_is_refused_where_it_cannot_go():
    st, img = stock()

    def refused(docs, *msgs):
        mods = [link.Mod2(d, d['id']) for d in docs]
        return expect(lambda: link.link(mods, img), *msgs)
    core, bus, sub = dsp_docs(img)
    refused([core, sub], 'dsptest 0 adds to table ev_dsp_rx, which no given mod declares',
            'dsptest 0 has DSP code for payload A, which needs a mod that frees DSP memory '
            'there (one that claims dsp:harvest:SPATIALIZER)')
    big = json.loads(json.dumps(sub))
    big['sections']['.dsp.A'] = {'len': 3 * 300, 'parts': [['hex', '00' * 900]]}
    refused([core, bus, big], 'the DSP code for payload A needs P words to 0x00bd9, past the '
            '261 words dsp:harvest:SPATIALIZER frees (44 over)')
    cf = json.loads(json.dumps(sub))
    cf['contribute'][0]['relocs'][0][2] = 'sym:core_x'
    refused([core, bus, cf], 'dsptest 0: an entry of ev_dsp_rx is a DSP reference to a '
            'ColdFire address')
    back = json.loads(json.dumps(sub))
    back['sections']['.run'] = {'len': 4, 'parts': [['hex', '00000000']]}
    back['relocs'].append(['.run', 0, 'abs32', 'sym:tst', 0])
    refused([core, bus, back], 'dsptest 0: .run+0x0 is a ColdFire reference to a DSP address')
    wide = json.loads(json.dumps(sub))                  # a DSP word is 24 bits: 0xffffff links, one more does not
    wide['relocs'][0] = ['.dsp.A', 6, 'dsp24', 'abs', 0x1000000]
    refused([core, bus, wide], '.dsp.A+0x6: a DSP address out of range (0x1000000)')
    wide['relocs'][0][4] = 0xffffff
    link.link([link.Mod2(d, d['id']) for d in (core, bus, wide)], img)
    ent = json.loads(json.dumps(sub))
    ent['contribute'][0]['relocs'] = [[0, 'abs32', 'sym:tst', 0], [1, 'dsp24', 'sym:tst', 0]]
    refused([core, bus, ent], 'an entry for ev_dsp_rx has a abs32 relocation at +0; a DSP '
            "table's entries take dsp24, at whole words",
            'an entry for ev_dsp_rx has a dsp24 relocation at +1')
    cft = json.loads(json.dumps(core))
    cft['collections'] = {'ev_cf': {'entry': 4}}
    ent = json.loads(json.dumps(sub))
    ent['contribute'].append({'to': 'ev_cf', 'data': '00000000',
                              'relocs': [[0, 'dsp24', 'sym:tst', 0]]})
    refused([cft, bus, ent], 'an entry for ev_cf has a dsp24 relocation at +0; dsp24 is for '
            'DSP tables')
    site = json.loads(json.dumps(sub))
    o = AREA + 3 - DEV.main_load
    site['sites'] = [{'addr': '0x%08x' % (AREA + 3), 'len': 3, 'kind': 'data', 'new': '000000',
                      'stock_sha256': sha(img[o:o + 3])}]
    refused([core, bus, site], 'dspbus 0 DSP area dsp:harvest:SPATIALIZER (payload A '
            'P:0x0aa8-0x0bac) and dsptest 0 site 0x400f1774 overlap')
    # what each mod alone may hold
    for change, msg in [
            (lambda d: d['sections']['.dsp.A'].update(len=10, parts=[['hex', '00' * 10]]),
             'not whole 24-bit DSP words'),
            (lambda d: d['symbols'].update(tst=['.dsp.A', 1]), 'DSP symbol tst is not at a whole word'),
            (lambda d: d['relocs'][0].__setitem__(2, 'abs32'), 'a abs32 relocation in .dsp.A'),
            (lambda d: d['relocs'][0].__setitem__(1, 7), 'a dsp24 relocation in .dsp.A'),
            (lambda d: d.update(collections={'t': {'entry': 6, 'space': 'dsp.Q'}}),
             "table t in space 'dsp.Q', which the Octatrack lacks"),
            (lambda d: d.update(collections={'t': {'entry': 6, 'space': 'dsp.A', 'head': '00'}}),
             'DSP table t is not whole 24-bit words'),
            (lambda d: d['sections'].update({'.dsp.B2': d['sections']['.dsp.A']}),
             'unknown section .dsp.B2')]:
        d = json.loads(json.dumps(sub))
        change(d)
        expect(lambda: link.Mod2(d, 'm'), msg)
    dt = [x for x in devices.devices() if x.key == 'digitakt-mk1'][0]
    d = json.loads(json.dumps(sub))
    d['target'] = devices.target_of(dt, dt.releases['1.53'])
    expect(lambda: link.Mod2(d, 'm'), 'unknown section .dsp.A')       # no DSP code in its OS


def dsp_mod_dirs(tmp, img, source):
    """mod.json folders for dsp_docs' bus and a mod with the DSP source `source`."""
    o = HOOK - DEV.main_load
    hook = img[o:o + 6].hex()
    bus, sub = os.path.join(tmp, 'bus'), os.path.join(tmp, 'sub')
    for d in (bus, sub):
        os.makedirs(d)
    with open(os.path.join(bus, 'mod.json'), 'w') as fh:
        json.dump({'id': 'dspbus', 'version': '0', 'device': 'octatrack', 'os': '1.40C',
                   'resources': {'names': ['dsp:harvest:SPATIALIZER']},
                   'collections': {'ev_dsp_rx': {'entry': 6, 'space': 'dsp.A', 'head': hook,
                                                 'end': le24(0x0c).hex()}},
                   'sites': [{'addr': '0x%08x' % HOOK, 'stock': hook, 'op': 'dsp_jsr',
                              'target': 'ev_dsp_rx'}],
                   'requires': ['core']}, fh)
    with open(os.path.join(sub, 'test.asm'), 'w') as fh:
        fh.write(source)
    with open(os.path.join(sub, 'mod.json'), 'w') as fh:
        json.dump({'id': 'dsptest', 'version': '0', 'device': 'octatrack', 'os': '1.40C',
                   'dsp': [{'source': 'test.asm', 'payload': 'A'}],
                   'subscribe_dsp': [{'event': 'ev_dsp_rx', 'fn': 'tst', 'addend': 1}],
                   'requires': ['core']}, fh)
    return bus, sub


def test_sdk_builds_dsp_code():
    """sdk.build's "dsp", dsp_jsr sites, DSP tables and subscribe_dsp: built from mod.json, the
    bus and the mod link as dsp_docs' do. The assembler is a stand-in that evaluates each line
    at the origin, so the two-origin rule is tested without octabam's dsp_asm."""
    from elekloader.sdk import build
    st, img = stock()
    real_run, old = build.run, os.environ.get('ELEKLOADER_DSP_ASM')

    def fake_run(cmd):
        if cmd[0] != os.environ['ELEKLOADER_DSP_ASM']:
            return real_run(cmd)
        a = dict(zip(cmd[1::2], cmd[2::2]))
        org, ws, labels = int(a['-org'], 16), [], {}
        with open(a['-in']) as fh:
            for line in fh:
                t = line.split(';')[0].strip()
                if t.endswith(':'):
                    labels[t[:-1]] = org + len(ws)
                elif t:
                    ws.append(eval(t, {'org': org}))
        with open(a['-out'], 'wb') as fh:
            fh.write(le24(*ws))
        with open(a['-sym'], 'w') as fh:
            fh.write(''.join('%s %x\n' % kv for kv in labels.items()))
        return ''
    with tempfile.TemporaryDirectory() as tmp:
        fake = os.path.join(tmp, 'dsp_asm')
        open(fake, 'w').close()
        os.environ['ELEKLOADER_DSP_ASM'] = fake
        build.run = fake_run
        try:
            bus, sub = dsp_mod_dirs(tmp, img, 'tst:\n0\n0x60f400\norg + 3   ; an address\n0x0c\n')
            bp, bm = build.build(bus, SYX, tmp)
            sp, sm = build.build(sub, SYX, tmp)
            assert sm.symbols == {'tst': ('.dsp.A', 0)}, sm.symbols
            assert sm.relocs == [('.dsp.A', 6, 'dsp24', 'sec:.dsp.A', 3)], sm.relocs
            core = link.Mod2(dsp_docs(img)[0], 'core')
            ln = link.link([core, bm, sm], img)
            want = link.link([link.Mod2(d, d['id']) for d in dsp_docs(img)], img)
            assert ln.image == want.image and ln.layout == want.layout
            # an address the linker cannot place, a payload the device lacks, a short hook
            with open(os.path.join(sub, 'test.asm'), 'w') as fh:
                fh.write('tst:\n0\n(org + 3) >> 4\n')
            expect_build = lambda d, *w: _expect_build(build, d, tmp, *w)
            expect_build(sub, 'word 1 (+0x1) holds an address the linker cannot place')
            with open(os.path.join(sub, 'test.asm'), 'w') as fh:
                fh.write('tst:\n0\ntst_end:\n0x0c\n')
            expect_build(sub, 'test.asm:3: the label tst is part of a longer word here')
            with open(os.path.join(sub, 'mod.json')) as fh:
                doc = json.load(fh)
            doc['dsp'][0]['payload'] = 'Q'
            with open(os.path.join(sub, 'mod.json'), 'w') as fh:
                json.dump(doc, fh)
            expect_build(sub, "payload 'Q'; the Octatrack has A, B")
            with open(os.path.join(bus, 'mod.json')) as fh:
                doc = json.load(fh)
            doc['sites'][0]['stock'] = doc['sites'][0]['stock'][:8]
            with open(os.path.join(bus, 'mod.json'), 'w') as fh:
                json.dump(doc, fh)
            expect_build(bus, 'a dsp_jsr replaces one two-word DSP instruction (6 bytes)')
            doc['sites'][0].update(addr='0x4000050c', stock=img[0x10c:0x112].hex())
            with open(os.path.join(bus, 'mod.json'), 'w') as fh:
                json.dump(doc, fh)
            expect_build(bus, "site 0x4000050c: a dsp_jsr goes in the DSP code the Octatrack's "
                         'OS uploads (0x400e2324 +0x136cb, 0x400f59ef +0x12d05)')
            os.environ['ELEKLOADER_DSP_ASM'] = os.path.join(tmp, 'absent')
            doc['dsp'] = [{'source': 'x.asm', 'payload': 'A'}]
            doc['sites'] = []
            with open(os.path.join(bus, 'mod.json'), 'w') as fh:
                json.dump(doc, fh)
            expect_build(bus, 'is not installed: DSP code is assembled with octabam\'s dsp_asm')
        finally:
            build.run = real_run
            if old is None:
                os.environ.pop('ELEKLOADER_DSP_ASM', None)
            else:
                os.environ['ELEKLOADER_DSP_ASM'] = old


def _expect_build(build, d, out, *words):
    try:
        build.build(d, SYX, out)
    except build.BuildError as e:
        for w in words:
            assert w in str(e), 'expected %r in: %s' % (w, e)
        return
    raise AssertionError('built')


def test_sdk_dsp_with_octabams_assembler():
    """With octabam's dsp_asm (ELEKLOADER_DSP_ASM): a loop's end address becomes the one
    relocation, and the linked words are what dsp_asm writes for that origin itself."""
    import subprocess
    from elekloader.sdk import build
    asm = os.environ.get('ELEKLOADER_DSP_ASM', '')
    if not os.path.isfile(asm):
        raise Skip('ELEKLOADER_DSP_ASM (octabam\'s dsp_asm) not given')
    st, img = stock()
    src = ('tst:\n        move    r2,x:>$204\n        move    x:>$202,r1\n'
           '        do      #4,loop_end\n        nop\n        nop\nloop_end:\n        rts\n')
    with tempfile.TemporaryDirectory() as tmp:
        bus, sub = dsp_mod_dirs(tmp, img, src)
        bp, bm = build.build(bus, SYX, tmp)
        sp, sm = build.build(sub, SYX, tmp)
        n = sm.size('.dsp.A') // 3
        end = sm.symbols['loop_end'][1] // 3
        assert [(o, t, g) for _s, o, t, g, _a in sm.relocs] == [(15, 'dsp24', 'sec:.dsp.A')]
        assert sm.relocs[0][4] == end - 1                       # do's operand: the last word
        ln = link.link([link.Mod2(dsp_docs(img)[0], 'core'), bm, sm], img)
        blob = os.path.join(tmp, 'at.bin')
        subprocess.run([asm, '-in', os.path.join(sub, 'test.asm'), '-org', 'aa8', '-out', blob],
                       check=True, capture_output=True)
        with open(blob, 'rb') as fh:
            want = fh.read()
    o = AREA - DEV.main_load
    assert len(want) == 3 * n and ln.image[o:o + 3 * n] == want


def test_the_dsp_bus_takes_spatializer_off_both_menus():
    """mods/dspbus-ot (no code, so no toolchain): the FX1 and FX2 lists its six `lea`s load
    are stock's without SPATIALIZER; in both id->row tables every row below SPATIALIZER's moves
    up one (its own is 0 on FX1 and stays on FX2, as octabam's build writes them); its dispatch
    words are stock's null stubs; and with a core alone, the frame runs the displaced
    instruction and returns."""
    from elekloader.sdk import build
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        _p, bus = build.build(os.path.join(ROOT, 'mods', 'dspbus-ot'), SYX, tmp)
    assert bus.names == ['dsp:harvest:SPATIALIZER'] and 'ev_dsp_rx' in bus.dsp_tables
    ln = link.link([link.Mod2(dsp_docs(img)[0], 'core'), bus], img)
    new, B = ln.image, DEV.main_load

    def long(b, a):
        return struct.unpack('>I', b[a - B:a - B + 4])[0]

    def chooser(b, a):
        out = []
        while long(b, a):
            out.append(long(b, a))
            a += 4
        return out
    spat = 0x400d4904 + 0x38                        # SPATIALIZER's descriptor, as the lists hold it
    for stock_at, refs in ((0x400d6060, (0x40037990, 0x40052706, 0x40059bd2)),     # FX1
                           (0x400d6090, (0x400375f4, 0x40052496, 0x40059a42))):    # FX2
        assert {long(img, r) for r in refs} == {stock_at}
        at = {long(new, r) for r in refs}
        assert len(at) == 1, at
        assert spat in chooser(img, stock_at)
        assert chooser(new, at.pop()) == [d for d in chooser(img, stock_at) if d != spat]
    for table, own in ((0x400d60d0, 0), (0x400d6150, 7)):   # FX1's and FX2's id -> row
        rows = [long(img, table + 4 * i) for i in range(32)]
        assert rows[5] == 7                         # SPATIALIZER, id 5: row 7 on both
        assert [long(new, table + 4 * i) for i in range(32)] == [
            own if i == 5 else r - 1 if r > 7 else r for i, r in enumerate(rows)]
    x215, x235 = words(img, 0x400e2345, 1)[0], words(img, 0x400e23a5, 1)[0]
    assert (x215, x235) == (0x7c8, 0x7c9)           # what stock gives an unused id
    assert words(new, 0x400e2354, 1) == [x215] and words(new, 0x400e23b4, 1) == [x235]
    assert words(new, HOOK, 2) == [0x0bf080, 0xaa8]
    assert words(new, AREA, 3) == [0x627000, 0x000204, 0x0c]


def test_the_dsp_tone_example():
    """examples/dsp-tone-ot with the bus: its handler is the one entry of ev_dsp_rx, and its
    words are what dsp_asm writes for P:0xaa8 itself."""
    import subprocess
    from elekloader.sdk import build
    asm = os.environ.get('ELEKLOADER_DSP_ASM', '')
    if not os.path.isfile(asm):
        raise Skip('ELEKLOADER_DSP_ASM (octabam\'s dsp_asm) not given')
    st, img = stock()
    ex = os.path.join(ROOT, 'examples', 'dsp-tone-ot')
    with tempfile.TemporaryDirectory() as tmp:
        _p, bus = build.build(os.path.join(ROOT, 'mods', 'dspbus-ot'), SYX, tmp)
        _p, tone = build.build(ex, SYX, tmp)
        blob = os.path.join(tmp, 'at.bin')
        subprocess.run([asm, '-in', os.path.join(ex, 'tone.asm'), '-org', 'aa8', '-out', blob],
                       check=True, capture_output=True)
        with open(blob, 'rb') as fh:
            want = fh.read()
    ln = link.link([link.Mod2(dsp_docs(img)[0], 'core'), bus, tone], img)
    n = len(want) // 3
    assert ln.tables['ev_dsp_rx'] == (0xaa8 + n, 1, 6)
    o = AREA - DEV.main_load
    assert ln.image[o:o + len(want)] == want
    assert words(ln.image, AREA + 3 * n, 5) == [0x627000, 0x000204, 0x0bf080, 0xaa8, 0x0c]


def test_the_dsp_loader():
    """mods/dspload-ot: payload B's SPATIALIZER (P:0x868-0x96c, its dispatch words X:0x21a and
    X:0x23a, both read from the stock payload) is freed for the copier, payload B's frame head
    P:0x76 calls ev_dsp_b, and the dispatcher is an entry of ev_dsp_rx."""
    from elekloader.sdk import build
    if not os.path.isfile(os.environ.get('ELEKLOADER_DSP_ASM', '')):
        raise Skip("ELEKLOADER_DSP_ASM (octabam's dsp_asm) not given")
    st, img = stock()

    def word(tag, space, addr):
        for sp, a, cnt, at in dsp.records(img, DEV, tag):
            if sp == space and a <= addr < a + cnt:
                return dsp.w24(img, at + 3 * (addr - a) - DEV.main_load), at + 3 * (addr - a)
    init, init_at = word('B', 1, 0x21a)
    proc, proc_at = word('B', 1, 0x23a)
    assert (init, proc) == (0x868, 0x872)               # SPATIALIZER on core 1, as on core 0 (0xaa8, 0xab2)
    assert word('B', 1, 0x215)[0] == 0x588 and word('B', 1, 0x235)[0] == 0x589   # the null stubs
    assert word('B', 1, 0x221)[0] == 0x96d             # the next effect's init starts right after it
    assert word('B', 0, 0x96c)[0] == 0x00000c           # SPATIALIZER's last word is its rts
    hook, hook_at = word('B', 0, 0x76)
    assert (hook, word('B', 0, 0x77)[0]) == (0x667000, 0x000207)    # move r6,x:>$207
    j = json.load(open(os.path.join(ROOT, 'mods', 'dspload-ot', 'mod.json')))
    sites = {int(x['addr'], 16): x for x in j['sites']}
    assert sites[hook_at]['stock'] == le24(0x667000, 0x000207).hex()
    assert sites[init_at]['new'] == le24(0x588).hex() and sites[proc_at]['new'] == le24(0x589).hex()
    assert j['collections']['ev_dsp_b']['head'] == le24(0x667000, 0x000207).hex()
    with tempfile.TemporaryDirectory() as tmp:
        core = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'core-ot'), SYX, tmp)[0])
        bus = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'dspbus-ot'), SYX, tmp)[0])
        ld = elemod.load_any(build.build(os.path.join(ROOT, 'mods', 'dspload-ot'), SYX, tmp)[0])
    ln = link.link([core, bus, ld], img)
    assert ln.layout['dsp']['B']['area'] == [0x868, 0x96d]
    assert ln.tables['ev_dsp_b'][1] == 1 and ln.tables['ev_dsp_rx'][1] == 1
    assert words(ln.image, hook_at, 2) == [0x0bf080, ln.map['ev_dsp_b']]   # jsr >ev_dsp_b
    assert words(ln.image, init_at, 1) == [0x588] and words(ln.image, proc_at, 1) == [0x589]



def test_dsp_load():
    """mod.json "dsp_load" (dspload-ot 0.2): the SDK assembles the source into a struct ot_dsp_blob and
    adds it to dspload's ot_dsp_blobs table; and pump.c's guard stub is what dsp_asm makes of
    mods/dspload-ot/stub.asm, with the four addresses it fills in at 1, 7, 13 and 18."""
    from elekloader.sdk import build
    if not os.path.isfile(os.environ.get('ELEKLOADER_DSP_ASM', '')):
        raise Skip("ELEKLOADER_DSP_ASM (octabam's dsp_asm) not given")
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        words, labels, rels = build.dsp_assemble(os.path.join(ROOT, 'mods', 'dspload-ot', 'stub.asm'), tmp)
        assert not rels                                  # relative branches only: the same words anywhere
        src = open(os.path.join(ROOT, 'mods', 'dspload-ot', 'pump.c')).read()
        body = src.split('static const uint32_t stub[] = {')[1].split('};')[0]
        pump = [0xc0ffee if w.strip() == 'GUARD' else int(w, 0) for w in body.split(',') if w.strip()]
        fill = {1: 0x123456, 7: 0x234567, 13: 0x345678, 18: 0x033da3}
        assert [fill.get(i, w) for i, w in enumerate(pump)] == words
        d = os.path.join(tmp, 'tone')
        os.makedirs(d)
        shutil.copy(os.path.join(ROOT, 'examples', 'dsp-tone-ot', 'tone.asm'), d)
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump({'id': 'tone-load', 'version': '0.1', 'title': 'TONE', 'category': 'Test', 'author': 'test',
                       'license': 'GPL-2.0-or-later', 'device': 'octatrack', 'os': '1.40C',
                       'requires': ['core', 'dspload'],
                       'dsp_load': [{'source': 'tone.asm', 'entry': 'tone', 'name': 'tone_dsp'}]}, fh)
        mods = [elemod.load_any(build.build(p, SYX, tmp)[0]) for p in (
            os.path.join(ROOT, 'mods', 'core-ot'), os.path.join(ROOT, 'mods', 'dspbus-ot'),
            os.path.join(ROOT, 'mods', 'dspload-ot'), d)]
        gen = open(os.path.join(tmp, 'tone-load.work', 'dsp-load-0.c')).read()
        tw, tl, tr = build.dsp_assemble(os.path.join(d, 'tone.asm'), tmp)
        for i, off in tr:
            tw[i] = off
        assert ', '.join('0x%06x' % w for w in tw) in gen
        assert '{tone_dsp_w, %d, %d, tone_dsp_r, %d}' % (len(tw), tl['tone'], len(tr)) in gen
    ln = link.link(mods, img)
    assert ln.tables['ot_dsp_blobs'][1] == 1 and 'tone_dsp' in ln.map


AREA_MOD = {'id': 'area', 'version': '0.1', 'title': 'AREA', 'category': 'Framework', 'author': 'test',
            'license': 'GPL-2.0-or-later', 'device': 'octatrack', 'os': '1.40C', 'sources': ['area.s'],
            'requires': ['core'], 'resources': {'core': '0.41'}}
AREA_S = """
        .data
        .long   core_desc
        .bss
        .align  16
        .globl  drive_area
drive_area:
        .skip   0x200000
        .globl  drive_area_size
        .set    drive_area_size, 0x200000
"""


def test_a_loaders_own_area_on_the_octatrack():
    """A loader that keeps its own area (TELOS for the Octatrack, github.com/elekloader/telos):
    a build with one names that area in its descriptor (ABI 1.2), carries the stock bytes of every
    range the flashed build writes (the shadow, at +0x58), and lists the reserve's arena_base with
    core's exports."""
    from elekloader import desc
    from elekloader.sdk import build
    st, img = stock()
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, 'area')
        os.makedirs(src)
        with open(os.path.join(src, 'mod.json'), 'w') as fh:
            json.dump(AREA_MOD, fh)
        with open(os.path.join(src, 'area.s'), 'w') as fh:
            fh.write(AREA_S)
        mods = [elemod.load_any(build.build(p, SYX, tmp)[0])
                for p in (os.path.join(ROOT, 'mods', 'core-ot'), os.path.join(ROOT, 'mods', 'settings-ot'), src)]
    ln = link.link(mods, img)
    d = desc.decode(ln.image, desc.find(ln.image)[0])
    assert d['abi'] >= (1, 2)                  # the area is ABI 1.2's
    lo = ln.map['drive_area']
    assert d['area'][1:3] == (lo, lo + 2 * 1024 * 1024)
    sites = sorted(s['addr'] for m in mods for s in m.sites
                   if DEV.main_load <= s['addr'] < DEV.main_load + len(img))
    assert sites and [a for a, _b in d['shadow']] == sites
    for a, b in d['shadow']:
        assert b == img[a - DEV.main_load:a - DEV.main_load + len(b)]
    assert 'arena_base' in dict(d['modules'][0]['exports'])


def test_mkmod_diff_round_trip():
    st, img = stock()
    blob = bytes(range(200))
    changed = bytearray(img)
    o = 0x400b5839 - DEV.main_load
    changed[o:o + 10] = b'OS UPDATE!'
    changed[0x40050000 - DEV.main_load] ^= 0xFF
    changed += blob
    built = formats.write(st, formats.pack_main(bytes(changed), DEV), DEV, 'BUILD 1')
    with tempfile.TemporaryDirectory() as tmp:
        bp = os.path.join(tmp, 'built.syx')
        with open(bp, 'wb') as fh:
            fh.write(built['syx'])
        meta = os.path.join(tmp, 'meta.json')
        with open(meta, 'w') as fh:
            json.dump({'id': 'diffed', 'title': 'a diffed build'}, fh)
        out = os.path.join(tmp, 'diffed.elemod')
        sp = os.path.join(tmp, 'stock.syx')
        with open(sp, 'wb') as fh:
            fh.write(need(SYX))
        rc = mkmod.main(['--stock', sp, '--build', bp, '--diff', '--meta', meta, '--out', out])
        assert rc == 0
        m = elemod.load_any(out)
        assert m.blob['len'] == len(blob) and len(m.sites) == 2
        assert elemod.apply([m], img) == bytes(changed)
        outputs, man = patch.build(sp, [out], log=lambda *a: None)
        assert man['bundle_matches_build'] and formats.parse(outputs['syx'], DEV).version == 'BUILD 1'


if __name__ == '__main__':
    import traceback
    ok = skipped = failed = 0
    for n in sorted(k for k in globals() if k.startswith('test_')):
        try:
            globals()[n]()
            print('ok      %s' % n)
            ok += 1
        except Skip as e:
            print('SKIP    %s (%s)' % (n, e))
            skipped += 1
        except Exception:
            print('FAIL    %s' % n)
            traceback.print_exc()
            failed += 1
    print('%d passed, %d failed, %d skipped' % (ok, failed, skipped))
    sys.exit(1 if failed else 0)
