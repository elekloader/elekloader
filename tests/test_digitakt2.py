# SPDX-License-Identifier: GPL-2.0-or-later
"""The Digitakt II: its profile, its sealed file, whole builds
(pytest, or run with python).

Needs the stock file, which never goes in the repo, named by an environment
variable; a test whose input is missing is skipped, not passed:
  ELEKLOADER_DT2_SYX   Digitakt_II_OS1.17.syx
"""
import dataclasses
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from elekloader import devices, elemod, formats, link, patch, syx   # noqa: E402
from elekloader.codec import transport                              # noqa: E402
from elekloader.elemod import sha                                   # noqa: E402

SYX = os.environ.get('ELEKLOADER_DT2_SYX', '')
DEV = [d for d in devices.devices() if d.key == 'digitakt-mk2'][0]
REL = DEV.releases['1.17']


class Skip(Exception):
    pass


def need(p):
    if not p or not os.path.exists(p):
        raise Skip('missing %s' % (p or 'ELEKLOADER_DT2_SYX'))
    with open(p, 'rb') as fh:
        return fh.read()


_c = {}


def stock():
    if 'st' not in _c:
        _c['raw'] = need(SYX)
        _c['st'], dev, rel = formats.load(_c['raw'])
        assert dev is DEV and rel == REL
        _c['img'] = formats.main_image(_c['st'], DEV)
    return _c['st'], _c['img']


def expect(fn, *words):
    try:
        fn()
    except (formats.FormatError, elemod.ModError, patch.PatchError, syx.SyxError) as e:
        for w in words:
            assert w in str(e), 'expected %r in: %s' % (w, e)
        return str(e)
    raise AssertionError('not refused')


def bundle(sites=(), blob=b'', version=None):
    """A format-1 mod for the Digitakt II: data `sites` [(addr, new)], a blob."""
    st, img = stock()
    doc = {'elemod': 1, 'id': 'dt2-test', 'version': '1', 'target': devices.target_of(DEV, REL),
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
    return doc


def a_string_site(text=b'FACTORY RESET'):
    """(address, same-length replacement) for a string of the main OS."""
    st, img = stock()
    o = img.find(text)
    assert o > 0, text
    return DEV.main_load + o, text.lower()


def write_mod(tmp, doc, name='dt2-test.elemod'):
    p = os.path.join(tmp, name)
    with open(p, 'w') as fh:
        json.dump(doc, fh)
    return p


def reseal(st, container):
    """-> .syx bytes for `container` (an ELE3 container, trailer included)."""
    stream = (len(container).to_bytes(4, 'big')
              + transport.content_checksum(container).to_bytes(4, 'big') + container)
    return transport.encode_syx(stream, st.device_id, st.framing[0], st.framing[1])


# ---- the file ------------------------------------------------------------------------------

def test_stock_file_parses():
    st, img = stock()
    assert st.device_id == 0x14 and st.version == '1.17' and st.data_start == 0x90
    assert [t[0] for t in st.table] == [5, 2, 3, 4, 7, 8]
    assert len(img) == REL.main_len and sha(img) == REL.main_sha256


def test_the_seal_is_the_last_32_bytes_and_verifies():
    st, img = stock()
    end = max(off + n for _s, off, n, _d in st.table)
    assert st.total == end + (-end % 16) + syx.DIGEST
    import hashlib, hmac
    key = syx.seal_key(st, DEV)
    assert hmac.new(key, st.container[:-32], hashlib.sha256).digest() == st.container[-32:]


def test_writer_no_change_is_stock():
    st, img = stock()
    assert formats.write(st, st.stored[3], DEV)['syx'] == _c['raw']


def test_inplace_depack_from_the_stage():
    st, img = stock()
    out, gap = syx.inplace_depack(st.stored[3], DEV)
    assert out == img and gap > 0


def test_verify_refuses_a_broken_seal():
    """The check's other side: one trailer bit flipped, every checksum redone."""
    st, img = stock()
    bad = bytearray(st.container)
    bad[-1] ^= 1
    expect(lambda: syx.verify(reseal(st, bytes(bad)), st, img, DEV), 'HMAC')
    syx.verify(reseal(st, st.container), st, img, DEV)        # the unbroken one passes


def test_writer_refuses_a_stock_file_whose_seal_fails():
    st, img = stock()
    bad = bytearray(st.container)
    bad[-1] ^= 1
    broken = syx.Syx(reseal(st, bytes(bad)))
    expect(lambda: syx.write(broken, st.stored[3], DEV), 'seal')


def test_writer_refuses_a_device_whose_seed_is_not_in_the_bootstrap():
    st, img = stock()
    other = dataclasses.replace(DEV, hmac_key_from=(2, b'Multiplier'))    # the Digitone II's
    expect(lambda: syx.write(st, st.stored[3], other), 'seed')


# ---- whole builds ----------------------------------------------------------------------------

def test_whole_build_data_site_and_blob():
    st, img = stock()
    site = a_string_site()
    blob = bytes(range(256)) * 8
    with tempfile.TemporaryDirectory() as tmp:
        p = write_mod(tmp, bundle([site], blob, version='DT01'))
        outputs, man = patch.build(SYX, [p], log=lambda *a: None)
    assert set(outputs) == {'syx'}
    o = formats.parse(outputs['syx'], DEV)
    new = formats.main_image(o, DEV)
    assert new[site[0] - DEV.main_load:][:len(site[1])] == site[1]
    assert new[len(img):] == blob and len(new) == len(img) + len(blob)
    assert o.version == 'DT01'
    assert all(o.stored[k] == st.stored[k] for k in (5, 2, 4, 7, 8))   # the rest stays stock
    import hashlib, hmac
    assert hmac.new(syx.seal_key(st, DEV), o.container[:-32],
                    hashlib.sha256).digest() == o.container[-32:]
    assert man['output']['main']['inplace_min_gap'] > 0


def test_a_build_past_the_flash_store_is_refused():
    """The OS keeps a store at flash 0x380000: the container must end below
    it. A main OS grown with incompressible bytes past the room (a blob that
    big is refused before this, at the DDR area's size)."""
    st, img = stock()
    room = DEV.flash_limit - DEV.flash_at - st.total
    big = img + os.urandom(room + 0x1000)
    out = syx.write(st, syx.pack_main(big), DEV)
    expect(lambda: syx.verify(out, st, big, DEV), '0x380000')
    with tempfile.TemporaryDirectory() as tmp:
        p = write_mod(tmp, bundle([], os.urandom(DEV.ddr[1] - DEV.ddr[0] + 1), version='DT02'))
        expect(lambda: patch.build(SYX, [p], log=lambda *a: None), 'blob', 'allows')


def test_linkable_mods_need_the_digitakt_ii_core():
    """The Digitakt II links format-2 mods in its own DDR area, with its own
    core (mods/core-dt2)."""
    assert DEV.linkable() and DEV.ddr == (0x47F00000, 0x47F40000)
    assert DEV.fast_table == 'core_fast'           # core-dt2 declares and copies it
    addr, new = a_string_site()
    st, img = stock()
    o = addr - DEV.main_load
    doc = {'elemod': 2, 'id': 'x', 'version': '1', 'target': devices.target_of(DEV, REL),
           'sections': {}, 'requires': ['core'],
           'sites': [{'addr': '0x%08x' % addr, 'len': len(new), 'kind': 'data',
                      'stock_sha256': sha(img[o:o + len(new)]), 'new': new.hex()}]}
    problems = link.check([link.Mod2(doc, 'x')], img)
    assert any('requires core' in p for p in problems), problems


def test_the_areas_are_outside_what_the_os_clears_and_copies():
    """The boot copier runs before the OS clears 0x40312000-0x47E28470 and
    fills SRAM, so .run must lie above the clear, and SRAM is only free from
    the end of each half's copied data. Read from the reset code itself."""
    st, img = stock()
    def word(a):
        return int.from_bytes(img[a - DEV.main_load:a - DEV.main_load + 4], 'big')
    assert word(0x400004bc) == 0x40312000 and word(0x400004c2) == 0x47E28470   # the clear
    assert word(0x40000472) == 0x40318e80 and word(0x4000049a) == 0x4031ff60   # the copies' ends
    clear_end = word(0x400004c2)
    lo, hi = DEV.ddr
    assert clear_end <= lo and hi <= 0x48000000
    first = 0x80000000 + (0x40318e80 - 0x40312000)
    second = 0x80008000 + (0x4031ff60 - 0x40318e80)
    assert DEV.areas['sram-block'][0] >= first and DEV.areas['sram-block'][1] == 0x80008000
    assert DEV.areas['sram-tail'][0] >= second and DEV.areas['sram-tail'][1] == 0x80010000
    # ddr-low (fixed-address code, e.g. patchkit's expansion region): above the clear and the DSP's
    # buffers (their cached alias ends at 0x47E7AE80), below the linker's area
    lo, hi = DEV.areas['ddr-low']
    assert clear_end <= 0x47E7AE80 <= lo and hi == DEV.ddr[0]


def built(moddir, tmp):
    """-> the .elemod mod.json in `moddir` builds to (needs the cross toolchain)."""
    import shutil
    from elekloader.sdk import build
    need(SYX)
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'as'):
        raise Skip('no cross assembler (ELEKLOADER_CROSS)')
    return build.build(os.path.join(os.path.dirname(HERE), moddir), SYX, tmp)[0]


CORE_SITES = ((0x40000538, '4eb9400019b0'), (0x40032ad4, '4eb94011bc60'),
              (0x40032b3a, '4eb94011bc96'), (0x40033d94, '4eb940030bd0'),
              (0x40033dde, '4eb940030b64'), (0x400a5eac, '205248780002'),
              (0x4009e2a2, '4cef7c7c0018'),
              # 1.1: frames, LEDs, kit and project data, kit copies
              (0x4002e90c, '4eb9400d9508'), (0x400311a2, '4ebaf7ea2f02'),
              (0x400dbee4, '223cbacef00c'), (0x400db8be, '223cbacef00c'),
              (0x400df932, '26bcbeefbace'), (0x400df99c, '203cbeefbace'),
              (0x40136388, '226f0004206f0008202f000c'),
              # 1.2: the system's moments (system.s)
              (0x400cccbe, '23c042940a48'), (0x400ccd6c, '7040c0b94029eef0'),
              (0x40043a30, '4fefffcc48d77c1c'), (0x40046c38, '4fefffdc48d7043c'),
              (0x4011d4a2, '4eb940001986'), (0x40120006, '47f94021e5d2'),
              # 1.3: the firmware's moments (events.s, ../core-dn2/midi.s)
              (0x400cce4a, '4eb94003324e'),
              (0x400042e0, '23c0409659d8'),
              (0x40004336, '42b9409659d8'),
              (0x400d7b92, '4fefff6c48d77fff'),
              (0x4011f178, '20720c004e90'),
              (0x4011f1e2, '20721c004e90'),
              (0x4011f92e, '4ab9429368e6'),
              (0x40042a48, '2a2f0028b083'),
              (0x40121adc, '4feffff448d7001c'),
              (0x4011c08a, '4fefffd848d77c1c'),
              (0x4011ca80, '4e56ffd448d73c04'),
              (0x4011c36c, '4fefffd048d77c7c'),
              (0x4004df88, '4e56ffd048d73c7c'),
              (0x4003be06, '4e56ffd448d70cfc'),
              (0x400f5270, '4eb940136388'),
              (0x4002e43e, '7001e5a8206eff68'),
              (0x4006ce38, '2f032f0a206800ec'),
              (0x40047934, '4e56ffd848d71c1c'),
              (0x4004a572, '4e56ffc041eeffe8'),
              (0x4004a324, '4e56ffc841eefff0'))


def test_core_builds_links_and_verifies():
    """mods/core-dt2 built with the SDK, then a build with it alone: its
    forty sites, and nothing else in the image changed."""
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        outputs, man = patch.build(SYX, [core], version='DT03', log=lambda *a: None)
    st, img = stock()
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    changed = [i for i in range(len(img)) if new[i] != img[i]]
    for site, stock_bytes in CORE_SITES:
        a, n = site - DEV.main_load, len(stock_bytes) // 2
        assert img[a:a + n].hex() == stock_bytes
        assert new[a:a + 2] in (b'\x4e\xb9', b'\x4e\xf9') and new[a:a + 6] != img[a:a + 6], hex(site)
        assert new[a + 6:a + n] == b'\x4e\x71' * ((n - 6) // 2), hex(site)    # the rest NOP-padded
    sites = [(s - DEV.main_load, len(b) // 2) for s, b in CORE_SITES]
    assert all(any(s <= i < s + n for s, n in sites) for i in changed), [hex(DEV.main_load + i)
                                                                         for i in changed[:8]]
    assert man['link']['layout']['ddr'][0] == DEV.ddr[0]
    assert man['output']['main']['inplace_min_gap'] > 0


def test_the_example_links_with_core_and_fast_code_is_copied_by_core():
    """examples/hello-marker-dt2 with core; then the same mod with its
    handler moved to .fast: core_fast gets its entry, in the SRAM tail."""
    import json
    from elekloader import elemod
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        hello = built(os.path.join('examples', 'hello-marker-dt2'), tmp)
        outputs, man = patch.build(SYX, [core, hello], version='DT04', log=lambda *a: None)
        assert man['link']['tables']['ev_draw']['entries'] == 1
        with open(hello) as fh:
            doc = json.load(fh)
        doc['sections']['.fast'] = doc['sections'].pop('.run')
        doc['relocs'] = [[('.fast' if r[0] == '.run' else r[0])] + r[1:] for r in doc['relocs']]
        doc['symbols'] = {k: (['.fast', v[1]] if v[0] == '.run' else v)
                          for k, v in doc['symbols'].items()}
        doc['contribute'] = [dict(c, data=c['data'], relocs=[
            [r[0], r[1], r[2], r[3]] for r in c['relocs']]) for c in doc['contribute']]
        doc.pop('signature', None)
        fast = os.path.join(tmp, 'hello-fast.elemod')
        with open(fast, 'w') as fh:
            json.dump(doc, fh)
        outputs, man = patch.build(SYX, [core, fast], version='DT05', log=lambda *a: None)
    t = man['link']['tables']['core_fast']
    assert t['entries'] == 1 and t['entry'] == 16
    lo, hi = man['link']['layout']['fast']
    assert DEV.sram_code[0] <= lo < hi <= DEV.sram_code[1]


def test_kit_memo_links_with_core():
    """examples/kit-memo-dt2: one block in each of core 1.1's data tables and
    a value row, no sites of its own."""
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        memo = built(os.path.join('examples', 'kit-memo-dt2'), tmp)
        outputs, man = patch.build(SYX, [core, memo], version='DT11', log=lambda *a: None)
    tables = man['link']['tables']
    assert tables['core_kitdata']['entries'] == 1 and tables['core_projdata']['entries'] == 1
    assert tables['ev_personalize']['entries'] == 1
    st, img = stock()
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    changed = {i for i in range(len(img)) if new[i] != img[i]}
    assert changed <= {s - DEV.main_load + k for s, b in CORE_SITES for k in range(len(b) // 2)}


def test_perform_direct_links_with_core():
    """examples/perform-direct: one key handler, no sites of its own."""
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        pd = built(os.path.join('examples', 'perform-direct'), tmp)
        outputs, man = patch.build(SYX, [core, pd], version='DT10', log=lambda *a: None)
    tables = man['link']['tables']
    # ev_key: the mod's handler and core's own std1 thunk (1.3)
    assert tables['ev_key']['entries'] == 2 and tables['ev_personalize']['entries'] == 0
    st, img = stock()
    new = formats.main_image(formats.parse(outputs['syx'], DEV), DEV)
    changed = {i for i in range(len(img)) if new[i] != img[i]}
    sites = {s - DEV.main_load + k for s, b in CORE_SITES for k in range(len(b) // 2)}
    assert changed <= sites


# ---- raw SHARC payloads (sharc_raw: section-7 loads and L1 patches) ------------------------

RAW_LOAD = 0x2001ab80          # in the profile's owned L2
RAW_PATCH = 0x283827cc         # the start of the profile's L1 patch range


def stock_dsp(addr, n):
    """-> `n` bytes of the stock DSP stream's load at loader address `addr`."""
    from elekloader import sharc
    st, img = stock()
    stream = st.section(REL.sharc['section'])
    for r in sharc.parse(stream, REL.sharc):
        if r.flags == sharc.LOAD and r.target <= addr and addr + n <= r.target + r.count:
            return r.raw[16 + addr - r.target:16 + addr - r.target + n]
    raise AssertionError('no stock load at 0x%x' % addr)


def raw_mod(tmp, core, name, loads=(), patches=()):
    """A format-2 mod with only a sharc_raw payload: core's target, no code. A load's data is
    bytes, or a list of parts as the format has them."""
    with open(core) as fh:
        target = json.load(fh)['target']
    doc = {'elemod': 2, 'id': name, 'version': '1', 'target': target, 'sections': {},
           'requires': ['core'],
           'sharc_raw': {'loads': [{'addr': '0x%08x' % a, 'hex': d.hex()} if isinstance(d, bytes)
                                   else {'addr': '0x%08x' % a, 'parts': d} for a, d in loads],
                         'patches': [{'addr': '0x%08x' % a, 'stock': o.hex(), 'new': n.hex()}
                                     for a, o, n in patches]}}
    return write_mod(tmp, doc, name + '.elemod')


def test_raw_sharc_loads_and_patches_link_and_land_in_section_7():
    """A raw payload: one L2 load and one L1 instruction patch; the built
    section 7 holds both, and the main OS has only core's sites."""
    from elekloader import sharc
    old = stock_dsp(RAW_PATCH, 6)
    new = bytes(6) if old != bytes(6) else b'\x01' * 6
    data = bytes(range(16))
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        raw = raw_mod(tmp, core, 'raw-test', loads=[(RAW_LOAD, data)], patches=[(RAW_PATCH, old, new)])
        outputs, man = patch.build(SYX, [core, raw], version='DT11', log=lambda *a: None)
    built_st = formats.parse(outputs['syx'], DEV)
    recs = sharc.parse(built_st.section(REL.sharc['section']), REL.sharc)
    assert any(r.flags == sharc.LOAD and r.target == RAW_LOAD and r.raw[16:] == data for r in recs)
    at = [r for r in recs if r.flags == sharc.LOAD and r.target <= RAW_PATCH < r.target + r.count][0]
    assert at.raw[16 + RAW_PATCH - at.target:16 + RAW_PATCH - at.target + 6] == new


def test_a_raw_sharc_load_takes_stock_parts_from_the_users_file():
    """A load of ["hex"] and ["stock", addr, n] parts: the stock bytes come from the stock DSP
    stream at link time, so the mod does not carry them."""
    from elekloader import sharc
    stock_part = stock_dsp(RAW_PATCH, 8)
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        raw = raw_mod(tmp, core, 'raw-parts', loads=[(RAW_LOAD, [['hex', '01020304'],
                                                                 ['stock', '0x%08x' % RAW_PATCH, 8],
                                                                 ['hex', '05060708']])])
        outputs, man = patch.build(SYX, [core, raw], version='DT13', log=lambda *a: None)
        bad = raw_mod(tmp, core, 'raw-bad', loads=[(RAW_LOAD, [['stock', '0x200f0000', 8]])])
        expect(lambda: patch.build(SYX, [core, bad], version='DT13', log=lambda *x: None),
               'not inside one stock load')
    recs = sharc.parse(formats.parse(outputs['syx'], DEV).section(REL.sharc['section']), REL.sharc)
    want = bytes.fromhex('01020304') + stock_part + bytes.fromhex('05060708')
    assert any(r.flags == sharc.LOAD and r.target == RAW_LOAD and r.raw[16:] == want for r in recs)


def test_two_raw_sharc_patches_of_one_instruction_are_refused():
    """Two mods patching the same instruction: refused by name; either alone links."""
    old = stock_dsp(RAW_PATCH, 6)
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        a = raw_mod(tmp, core, 'raw-a', patches=[(RAW_PATCH, old, bytes(6))])
        b = raw_mod(tmp, core, 'raw-b', patches=[(RAW_PATCH + 2, old[2:6], bytes(4))])
        expect(lambda: patch.build(SYX, [core, a, b], version='DT12', log=lambda *x: None),
               'two raw SHARC patches overlap')
        patch.build(SYX, [core, b], version='DT12', log=lambda *x: None)


def raw_doc_mod(tmp, core, name, raw):
    """A format-2 mod whose only payload is the sharc_raw document `raw`."""
    with open(core) as fh:
        target = json.load(fh)['target']
    doc = {'elemod': 2, 'id': name, 'version': '1', 'target': target, 'sections': {},
           'requires': ['core'], 'sharc_raw': raw}
    return write_mod(tmp, doc, name + '.elemod')


def test_raw_sharc_objects_tables_and_relocated_patches_link_across_mods():
    """A relocatable object the linker places in the owned L2, a list and an indexed table, rows from
    another mod with a symbol of its own object in them, and a patch whose jump names a symbol: each
    lands with the address the linker chose. A row given twice, or a name no mod defines, is refused."""
    from elekloader import sharc
    old = stock_dsp(RAW_PATCH, 6)
    txt = lambda n: {'name': 'text', 'kind': 'text', 'align': 8, 'hex': '00' * n}
    a = {'objects': [{'name': 'a', 'sections': [txt(16)],
                      'symbols': [{'name': 'a_fn', 'section': 'text', 'value': 3, 'global': True}], 'relocs': []}],
         'tables': {'t_list': {'kind': 'list', 'row': 8, 'max': 4, 'end': '00' * 8},
                    't_ix': {'kind': 'indexed', 'row': 4, 'rows': 4, 'default': [['hex', 'eeeeeeee']]}},
         'patches': [{'addr': '0x%08x' % RAW_PATCH, 'stock': old.hex(), 'new': '3e0600000000',
                      'relocs': [[0, 'sharc.abs24', 'sym:a_fn', 0]]}]}
    b = {'objects': [{'name': 'b', 'sections': [txt(12), {'name': 'd', 'kind': 'data', 'align': 4, 'hex': '11223344'},
                                                {'name': 'z', 'kind': 'bss', 'align': 4, 'size': 64}],
                      'symbols': [{'name': 'b_fn', 'section': 'text', 'value': 0, 'global': True},
                                  {'name': 'b_data', 'section': 'd', 'value': 0, 'global': True}],
                      'relocs': [{'section': 'text', 'offset': 0, 'type': 'sharc.abs24', 'symbol': 'a_fn', 'addend': 0},
                                 {'section': 'text', 'offset': 3, 'type': 'sharc.abs32', 'symbol': 'b_data', 'addend': 0}]}],
         'contribute': [{'to': 't_list', 'parts': [['hex', '07000000' + '00000000']],
                         'relocs': [[4, 'le32', 'sym:b_fn', 0]]},
                        {'to': 't_ix', 'index': 2, 'parts': [['hex', '01020304']]}]}
    with tempfile.TemporaryDirectory() as tmp:
        core = built(os.path.join('mods', 'core-dt2'), tmp)
        ma, mb = raw_doc_mod(tmp, core, 'raw-a', a), raw_doc_mod(tmp, core, 'raw-b', b)
        outputs, man = patch.build(SYX, [core, ma, mb], version='DT14', log=lambda *x: None)
        dup = raw_doc_mod(tmp, core, 'raw-c', {'contribute': [{'to': 't_ix', 'index': 2, 'parts': [['hex', '00' * 4]]}]})
        expect(lambda: patch.build(SYX, [core, ma, mb, dup], version='DT14', log=lambda *x: None),
               'both give row 2')
        lost = raw_doc_mod(tmp, core, 'raw-d', {'patches': [{'addr': '0x%08x' % RAW_PATCH, 'stock': old.hex(),
                                                             'new': '3e0600000000',
                                                             'relocs': [[0, 'sharc.abs24', 'sym:nobody', 0]]}]})
        expect(lambda: patch.build(SYX, [core, lost], version='DT14', log=lambda *x: None),
               'defined by no mod')
    recs = sharc.parse(formats.parse(outputs['syx'], DEV).section(REL.sharc['section']), REL.sharc)
    lo = REL.sharc['owned_ranges'][0][0]
    new = {r.target: r.raw[16:] for r in recs if r.flags == sharc.LOAD and r.target >= lo}
    a_at = (lo + 7) // 8 * 8                                    # a's object: the first free, 8-aligned
    a_fn = 0xb80000 + (a_at - 0x20000000) // 2 + 3
    assert new[a_at] == bytes(16)
    b_at = a_at + 16                                            # then b's: text, data (bss reserved)
    blob = new[b_at]
    assert blob[2] == a_fn >> 16 and blob[4:6] == (a_fn & 0xffff).to_bytes(2, 'little')
    d_at = b_at + 12                                            # the data at its own 4-byte alignment
    assert blob[12:16] == bytes.fromhex('11223344')
    assert int.from_bytes(blob[8:10], 'little') << 16 | int.from_bytes(blob[10:12], 'little') == d_at
    lst = b_at + 12 + 4 + 64                                    # then the tables, by declaring mod
    b_fn = 0xb80000 + (b_at - 0x20000000) // 2
    assert new[lst] == bytes.fromhex('07000000') + b_fn.to_bytes(4, 'little') + bytes(8)   # the rows, the end
    ix = lst + 8 * 4 + 8
    assert new[ix] == bytes.fromhex('eeeeeeee' * 2 + '01020304' + 'eeeeeeee')
    at = [r for r in recs if r.flags == sharc.LOAD and r.target <= RAW_PATCH < r.target + r.count][0]
    got = at.raw[16 + RAW_PATCH - at.target:16 + RAW_PATCH - at.target + 6]
    assert got[2] == a_fn >> 16 and got[4:6] == (a_fn & 0xffff).to_bytes(2, 'little')


# ---- the flash: what the firmware reads and writes there (docs/DEVICES.md) ------------------

def calls_to(img, target):
    """-> addresses of every jsr/jmp abs.l, jsr/bsr.w pc-relative and bra.w to `target`."""
    out = []
    for i in range(0, len(img) - 6, 2):
        a = DEV.main_load + i
        op = img[i:i + 2]
        if op in (b'\x4e\xb9', b'\x4e\xf9') and int.from_bytes(img[i + 2:i + 6], 'big') == target:
            out.append(a)
        elif op in (b'\x4e\xba', b'\x61\x00', b'\x60\x00'):
            if a + 2 + int.from_bytes(img[i + 2:i + 4], 'big', signed=True) == target:
                out.append(a)
    return out


def word(img, addr, n=4):
    return int.from_bytes(img[addr - DEV.main_load:addr - DEV.main_load + n], 'big')


def test_the_bootstrap_stages_at_stage_from_flash_at():
    """The loader 0x80000596 (section 2 runs at 0x80000400, after a 4-byte
    prefix): pea stage ; ... addi.l #flash_at, d0 ; jsr flash read ; ...
    pea stage ; bsr depack (0x80000432)."""
    st, img = stock()
    boot = st.section(2)
    at = lambda a: a - 0x80000400 + 4
    assert boot[at(0x800005c6):at(0x800005c6) + 6] == bytes.fromhex('4879') + DEV.stage.to_bytes(4, 'big')
    assert boot[at(0x800005d4):at(0x800005d4) + 6] == bytes.fromhex('0680') + DEV.flash_at.to_bytes(4, 'big')
    assert boot[at(0x800005e6):at(0x800005e6) + 6] == bytes.fromhex('4879') + DEV.stage.to_bytes(4, 'big')
    bsr = at(0x800005ec)
    assert boot[bsr:bsr + 2] == b'\x4e\xba'
    assert 0x800005ee + int.from_bytes(boot[bsr + 2:bsr + 4], 'big', signed=True) == 0x80000432


def test_the_settings_store_is_the_flash_limit():
    """The OS reads a header at flash 0x380000 and erases 0x380000 and
    0x3c0000 (move.l #imm,-(sp) before each call): the container must end
    below it."""
    st, img = stock()
    push = lambda v: bytes.fromhex('2f3c') + v.to_bytes(4, 'big')
    assert img.count(push(0x380000)) == 26 and img.count(push(0x3c0000)) == 12
    assert DEV.flash_limit == 0x380000
    # every erase is a 64 KB or 256 KB unit from flash_at: one cannot cross the limit
    assert (DEV.flash_limit - DEV.flash_at) % 0x40000 == 0


def test_every_flash_write_and_erase_in_the_os_is_known():
    """The OS's SPI NOR driver: write 0x40137cbe, erase 0x40137d3a,
    0x40137da4 (256 KB) and 0x401373e6 (64 KB). Their only callers: the
    settings store (0x400ca6c0-0x400cab80), the factory console's upload
    (0x400caff0-0x400cb370: 'READY FOR OS', the container at 0x80000), and
    the in-OS upgrade (0x4013ac54: validated, then erase and write from
    0x80000). None writes from the main OS image, so no range of it is a
    bootstrap the OS could re-flash (unlike the Analog Rytm mk1's, #11)."""
    st, img = stock()
    known = [(0x400ca6c0, 0x400cab80), (0x400caff0, 0x400cb370), (0x4013ac54, 0x4013ad94),
             (0x40137cbe, 0x40137e10)]                 # the driver's own wrappers
    for routine in (0x40137cbe, 0x40137d3a, 0x40137da4, 0x401373e6, 0x40137468, 0x401370ee):
        for c in calls_to(img, routine):
            assert any(lo <= c < hi for lo, hi in known), (hex(routine), hex(c))
    assert word(img, 0x4013ac64 + 2) == 0x400d9fb0             # the validator runs first
    assert img[0x4013ac7e - DEV.main_load:][:6] == bytes.fromhex('267c00080000')   # a3 = 0x80000
    assert word(img, 0x400cb2f8 + 2) == DEV.flash_at


def test_the_version_the_unit_reports_is_the_containers():
    """The OS caches the container's first 0x20 bytes from flash 0x80000
    (0x4013641c) and reports its build and version fields from there
    (0x40124978, the version answer to Transfer): a build's own version
    field is what it shows."""
    st, img = stock()
    assert img[0x4013642e - DEV.main_load:][:10] == bytes.fromhex('2f3c000800004eb940136fc6')[:10]
    assert word(img, 0x40124978 + 2) == 0x40136468
    assert st.version == '1.17' and b'1.17' not in img


# ---- 1.3: the firmware's moments as events, and std1 (tests/mk2_std.py) ----------------------------

def mk2_tools():
    import shutil
    from elekloader import lint
    from elekloader.sdk import build as sdkbuild
    import mk2_std
    stock()
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'as'):
        raise Skip('no cross assembler (ELEKLOADER_CROSS)')
    return sdkbuild, lint, mk2_std


def test_core_1_3_is_1_2_and_more():
    """core 1.3: 1.2's sites, tables, exports, symbols, .boot, .bss and .run kept (1.2 built from the
    same mod.json without what 1.3 added); the new sites each a jsr or jmp over the image's own bytes; the
    events and the std tables added; .run growing at its end."""
    sdkbuild, _lint, m = mk2_tools()
    _st, img = stock()
    m.check_new_keeps_old(sdkbuild, link, elemod, m.CORE_DT2, SYX, DEV, img, '1.3', '1.2')


def test_the_std_map_names_only_the_cores_tables():
    _b, _l, m = mk2_tools()
    m.check_std_map(m.CORE_DT2)


def test_std_check_links_with_1_3_and_is_refused_by_1_2():
    sdkbuild, lint, m = mk2_tools()
    m.check_std_check(sdkbuild, lint, m.CORE_DT2, SYX, '1.2')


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
