# SPDX-License-Identifier: GPL-2.0-or-later
"""The Model:Cycles: core-mc 0.2's firmware locations, 0.3's ev_boot and 0.4's TELOS pieces, and core-ms 0.4
(pytest, or run with python).

Needs a stock file, which never goes in the repo, named by an environment
variable; a test whose input is missing is skipped, not passed:
  ELEKLOADER_MC_SYX   Model_Cycles_OS1.13.syx
  ELEKLOADER_MS_SYX   Model_Samples_OS1.13.syx (the core-ms test)
Building the core and the example also needs the cross toolchain
(ELEKLOADER_CROSS, as for the other cores).

core-mc 0.2 is 0.1 and the firmware locations as exports (mods/core-mc/fw.s):
the same sites with the same bytes, the same tables, every symbol where it
was, the same code, and absolute symbols only. core-mc 0.3 is 0.2 and
ev_boot (mods/core-mc/boot.s): .boot invalidates the instruction and branch
caches, which the bootstrap leaves on, and then calls core_boot_init, before
the stock calls; .run grows at its end. Each older version is built from
the manifest without what the newer one added. core-mc 0.4 is 0.3 and what a mod
that links more mods on the unit needs (TELOS; mods/core-mc/system.s, tasks.s,
fw.s's 0.4 names): six more sites, five events, core_tasks. core-ms 0.4 builds
the same files with the Model:Samples' addresses.
"""
import json
import os
import re
import shutil
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from elekloader import devices, elemod, formats, lint, link   # noqa: E402
from elekloader.sdk import build                               # noqa: E402

SYX = os.environ.get('ELEKLOADER_MC_SYX', '')
MS_SYX = os.environ.get('ELEKLOADER_MS_SYX', '')
DEV = [d for d in devices.devices() if d.key == 'model-cycles'][0]
MS_DEV = [d for d in devices.devices() if d.key == 'model-samples'][0]
CORE_MC = os.path.join(ROOT, 'mods', 'core-mc')
CORE_MS = os.path.join(ROOT, 'mods', 'core-ms')
FW_S = os.path.join(CORE_MC, 'fw.s')
CORE_H = os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'model-cycles', 'core.h')
EXAMPLE = os.path.join(ROOT, 'examples', 'track-marker-mc')
BOOT_EXAMPLE = os.path.join(ROOT, 'examples', 'boot-marker-mc')
CACHE_OFF = bytes.fromhex('4e71203c000cc1004e7b00024e71')   # nop; move.l #BOOT_CACR,d0; movec d0,cacr; nop
# The exports that are routines: the OS's code calls each one (the others are data it names).
ROUTINES = {'fw_project', 'fw_project_tracks', 'fw_selection_active', 'fw_ui_states', 'fw_value_shown',
            'fw_trig_held', 'fw_key_held', 'fw_fill', 'fw_text', 'fw_font_make', 'fw_font_drop',
            'fw_view_redraw', 'fw_fs_lock', 'fw_fs_unlock', 'fw_fs_entry', 'fw_fs_read', 'fw_fs_find_id',
            'fw_fs_open', 'fw_fs_write', 'fw_fs_close', 'fw_fs_unlink', 'fw_fs_mkdir', 'fw_fs_rename',
            'fw_fs_stat', 'fw_sysex_send', 'fw_project_slot'}
# What 0.4 added (TELOS): taken out to build the older versions.
V04_SOURCES = {'system.s', 'tasks.s'}
V04_DEFSYM = {'FS_MOUNTED', 'BOOTFLAGS', 'CRASH_SET', 'SOFT_RESET', 'SYSEX_IN', 'PROJ_SAVE', 'PROJ_LOAD',
              'FW_FS_OPEN', 'FW_FS_WRITE', 'FW_FS_CLOSE', 'FW_FS_UNLINK', 'FW_FS_MKDIR', 'FW_FS_RENAME',
              'FW_FS_STAT', 'FW_SYSEX_SEND', 'FW_PROJECT_SLOT'}
V04_TARGETS = {'core_fs_ready', 'core_project_save', 'core_project_load', 'core_crash_install', 'core_sysex'}
V04_EVENTS = {'ev_fs_ready', 'ev_sysex', 'ev_crash', 'ev_project_saved', 'ev_project_loaded'}


class Skip(Exception):
    pass


_c = {}


def stock():
    if 'img' not in _c:
        if not SYX or not os.path.exists(SYX):
            raise Skip('missing %s' % (SYX or 'ELEKLOADER_MC_SYX'))
        st, dev, _rel = formats.load(SYX)
        assert dev is DEV
        _c['img'] = formats.main_image(st, DEV)
    return _c['img']


def toolchain():
    if not shutil.which(os.environ.get('ELEKLOADER_CROSS', DEV.toolchain['prefix']) + 'as'):
        raise Skip('no m68k cross assembler')


def fw_lines(v04=True):
    """-> [(name, defsym name)] of fw.s's FW lines (without 0.4's when v04 is false)."""
    with open(FW_S) as fh:
        pairs = re.findall(r'^\s+FW\s+(fw_\w+),\s+(FW_\w+)', fh.read(), re.M)
    return [p for p in pairs if v04 or p[1] not in V04_DEFSYM]


def built(mod_dir, tag):
    if tag not in _c:
        stock()
        toolchain()
        path, _m = build.build(mod_dir, SYX, tempfile.mkdtemp())
        with open(path) as fh:
            _c[tag] = (path, json.load(fh))
    return _c[tag]


def core_dir(version):
    """mods/core-mc as an older version had it: 0.3 without 0.4's TELOS pieces, 0.2 also without boot.s and
    ev_boot, 0.1 also without fw.s."""
    with open(os.path.join(CORE_MC, 'mod.json')) as fh:
        m = json.load(fh)
    m['version'] = version
    m['defsym'] = {k: v for k, v in m['defsym'].items() if k not in V04_DEFSYM}
    m['sites'] = [s for s in m['sites'] if s['target'] not in V04_TARGETS]
    m['collections'] = {k: v for k, v in m['collections'].items() if k not in V04_EVENTS}
    if version == '0.3':
        m['sources'] = [os.path.normpath(os.path.join(CORE_MC, s)) for s in m['sources'] if s not in V04_SOURCES]
    else:
        m['sources'] = [os.path.join(ROOT, 'mods', 'core', 'core.s')] + ([os.path.join(CORE_MC, 'fw.s')]
                                                                          if version == '0.2' else [])
        m['defsym'] = {k: v for k, v in m['defsym'].items()
                       if not k.startswith('BOOT_') and (version == '0.2' or not k.startswith('FW_'))}
        m['collections'] = {k: v for k, v in m['collections'].items() if k != 'ev_boot'}
    d = tempfile.mkdtemp()
    with open(os.path.join(d, 'mod.json'), 'w') as fh:
        json.dump(m, fh)
    return d


def v04_addrs(core):
    """-> the addresses of a core's 0.4 sites (six), as its mod.json gives them."""
    with open(os.path.join(core, 'mod.json')) as fh:
        sites = json.load(fh)['sites']
    out = {s['addr'] for s in sites if s['target'] in V04_TARGETS}
    assert len(out) == 6
    return out


def section(m, name):
    return elemod.parts_bytes(link.Mod2(m, 'x').sections[name]['parts'], stock(), DEV)


def test_the_names_agree():
    """fw.s exports what mod.json gives a value for, its comment table gives the same values, and
    core.h declares exactly those names (with its two inline helpers)."""
    with open(os.path.join(CORE_MC, 'mod.json')) as fh:
        defsym = json.load(fh)['defsym']
    pairs = fw_lines()
    assert pairs and all(d in defsym for _n, d in pairs)
    assert {d for d in defsym if d.startswith('FW_')} == {d for _n, d in pairs}
    with open(FW_S) as fh:
        table = dict(re.findall(r'^\|\s+(fw_\w+)\s+(0x[0-9a-f]+)', fh.read(), re.M))
    assert {n: int(table[n], 16) for n, _d in pairs} == {n: int(defsym[d], 16) for n, d in pairs}
    with open(CORE_H) as fh:
        names = set(re.findall(r'\b(fw_\w+)\b', fh.read())) - {'fw_active_track', 'fw_track_sound', 'fw_fs_file'}
    assert names == {n for n, _d in pairs}


def test_each_export_is_a_routine_or_data_the_os_names():
    """A routine export follows an rts or is the target of an absolute jsr; a data export is an
    operand of the OS's code."""
    img = stock()
    with open(os.path.join(CORE_MC, 'mod.json')) as fh:
        defsym = json.load(fh)['defsym']
    for name, d in fw_lines():
        addr = int(defsym[d], 16)
        word = struct.pack('>I', addr)
        if name in ROUTINES:
            off = addr - DEV.main_load
            assert addr % 2 == 0 and 2 <= off < len(img), name
            assert img[off - 2:off] == b'\x4e\x75' or img.count(b'\x4e\xb9' + word), name
        else:
            assert img.count(word), name


def test_core_mc_0_2_is_0_1_and_more():
    """The same sites, tables, symbols, relocations and code as 0.1; only absolute exports added."""
    _p, new = built(core_dir('0.2'), '0.2')
    _p, old = built(core_dir('0.1'), '0.1')
    assert old['version'] == '0.1' and new['version'] == '0.2'
    assert new['sites'] == old['sites'] and new['collections'] == old['collections']
    assert set(old['exports']) <= set(new['exports'])
    assert all(new['symbols'][k] == v for k, v in old['symbols'].items())
    added = set(new['exports']) - set(old['exports'])
    assert added == {n for n, _d in fw_lines(v04=False)}
    assert all(new['symbols'][n][0] == 'abs' for n in added)
    assert new['relocs'] == old['relocs']
    img = stock()
    m_old, m_new = link.Mod2(old, 'old'), link.Mod2(new, 'new')
    for s in ('.boot', '.run'):
        assert elemod.parts_bytes(m_new.sections[s]['parts'], img, DEV) == \
            elemod.parts_bytes(m_old.sections[s]['parts'], img, DEV), s


def test_core_mc_0_3_is_0_2_and_more():
    """0.2's sites, exports, symbols and .run kept; ev_boot added; .boot is 0.2's with the cache invalidated and
    core_boot_init called before the stock calls."""
    _p, new = built(core_dir('0.3'), '0.3')
    _p, old = built(core_dir('0.2'), '0.2')
    assert old['version'] == '0.2' and new['version'] == '0.3'
    assert new['sites'] == old['sites']
    assert new['collections'] == dict(old['collections'], ev_boot={'entry': 4})
    assert set(old['exports']) <= set(new['exports']) and 'core_boot_init' in new['exports']
    assert all(new['symbols'][k] == v for k, v in old['symbols'].items())
    run_old, run_new = section(old, '.run'), section(new, '.run')
    assert run_new[:len(run_old)] == run_old and len(run_new) > len(run_old)
    boot_old, boot_new = section(old, '.boot'), section(new, '.boot')
    tail = 12                                   # jsr VBR_FN ; jmp VBR_FN2
    head = len(boot_old) - tail
    assert boot_new[:head] == boot_old[:head] and boot_new[-tail:] == boot_old[-tail:]
    inserted = boot_new[head:-tail]
    assert inserted[:len(CACHE_OFF)] == CACHE_OFF and inserted[len(CACHE_OFF):len(CACHE_OFF) + 2] == b'\x4e\xb9'
    assert len(inserted) == len(CACHE_OFF) + 6


def test_core_mc_0_4_is_0_3_and_more():
    """0.3's sites, exports, symbols, .boot and .run kept; six sites, five events, the TELOS exports and the
    task table added, .run growing at its end."""
    _p, new = built(CORE_MC, 'new')
    _p, old = built(core_dir('0.3'), '0.3')
    assert old['version'] == '0.3' and new['version'] == '0.4'
    assert new['sites'][:len(old['sites'])] == old['sites']
    assert {s['addr'] for s in new['sites'][len(old['sites']):]} == v04_addrs(CORE_MC)
    assert new['collections'] == dict(old['collections'], **{e: {'entry': 4} for e in V04_EVENTS})
    assert set(old['exports']) <= set(new['exports'])
    assert {'core_tasks', 'core_restart', 'core_restart_now', 'fw_fs_open', 'fw_sysex_send'} <= set(new['exports'])
    assert all(new['symbols'][k] == v for k, v in old['symbols'].items())
    run_old, run_new = section(old, '.run'), section(new, '.run')
    body = run_old.rstrip(b'\x00')                # 0.3's .run ends in alignment padding, which 0.4's code fills
    assert run_new[:len(body)] == body and len(run_new) > len(run_old)
    assert section(new, '.boot') == section(old, '.boot')


def test_core_ms_0_4_builds_with_the_samples_routines():
    """core-ms 0.4 builds against the Model:Samples' stock, with core-mc's TELOS sites and events, and each
    routine it exports follows an rts or is the target of an absolute jsr in the Samples' image."""
    if not MS_SYX or not os.path.exists(MS_SYX):
        raise Skip('missing %s' % (MS_SYX or 'ELEKLOADER_MS_SYX'))
    toolchain()
    st, dev, _rel = formats.load(MS_SYX)
    assert dev is MS_DEV
    img = formats.main_image(st, MS_DEV)
    path, _m = build.build(CORE_MS, MS_SYX, tempfile.mkdtemp())
    with open(path) as fh:
        m = json.load(fh)
    with open(os.path.join(CORE_MS, 'mod.json')) as fh:
        defsym = json.load(fh)['defsym']
    assert m['version'] == '0.4'
    assert {s['addr'] for s in m['sites']} >= v04_addrs(CORE_MS) and V04_EVENTS <= set(m['collections'])
    exported = {n: d for n, d in fw_lines() if d in defsym}
    assert set(exported) <= set(m['exports']) and 'core_tasks' in m['exports']
    for name, d in exported.items():
        if name in ROUTINES:
            addr = int(defsym[d], 16)
            off = addr - MS_DEV.main_load
            assert addr % 2 == 0 and 2 <= off < len(img), name
            assert img[off - 2:off] == b'\x4e\x75' or img.count(b'\x4e\xb9' + struct.pack('>I', addr)), name


def test_the_example_needs_core_0_2():
    """examples/track-marker-mc names only core's exports: it links with the core, and 0.1 is refused."""
    new, _m = built(CORE_MC, 'new')
    old, _m = built(core_dir('0.1'), '0.1')
    ex, m = built(EXAMPLE, 'example')
    assert not m['sites'] and set(m['imports']) <= {n for n, _d in fw_lines()}
    assert lint.main([ex, '--stock', SYX, '--with', new]) == 0
    assert lint.main([ex, '--stock', SYX, '--with', old]) != 0


def test_the_boot_example_needs_core_0_3():
    """examples/boot-marker-mc subscribes to ev_boot: it links with 0.3, and 0.2 is refused."""
    new, _m = built(CORE_MC, 'new')
    old, _m = built(core_dir('0.2'), '0.2')
    ex, m = built(BOOT_EXAMPLE, 'boot-example')
    assert not m['sites'] and m['imports'] == ['fw_fill']
    assert lint.main([ex, '--stock', SYX, '--with', new]) == 0
    assert lint.main([ex, '--stock', SYX, '--with', old]) != 0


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
