# SPDX-License-Identifier: GPL-2.0-or-later
"""The Model:Cycles: core-mc 0.2's firmware locations, 0.3's ev_boot, 0.4's TELOS pieces and 0.5's events and std1
map, and core-ms 0.4 and 0.5 (pytest, or run with python).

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
the same files with the Model:Samples' addresses. core-mc 0.5 and core-ms 0.5 are
0.4 and the firmware's moments as events (mods/core-mc/events.s, at 24 more
sites, ../core/render.s for the render's), and the standard events (std1)
through a "std" map, with std.c's thunks and stdfw.s, and stdext.c and stdext.s's
ev_mode, ev_voice_end and ev_clip (15 more sites); examples/std-check-mc
is a std1 mod that builds for both Models.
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
# What 0.5 added (events and std1): taken out to build 0.4 and older.
V05_SOURCES = {'../core/render.s', 'events.s', 'std.c', 'stdfw.s', 'stdext.c', 'stdext.s'}
V05_DEFSYM = {'UI_SPAWN', 'IDLE_CALL', 'USB_CONFIGURED', 'SEQ_TICK', 'PATTERN_SWITCH', 'PC_IN', 'MIDI_SEND', 'RT_SEND',
              'MIDI_RESOLVE', 'MIDI_UP', 'ROUTER_EXIT', 'VIEW_PUSH', 'VIEW_REPLACE', 'VIEW_POP', 'MUTE_SET', 'VIEW_LEDS',
              'PARAM_CONT', 'PARAM_SET', 'NEW_PROJECT', 'NEW_PROJECT_D5', 'LEDS_GET', 'LED_SET', 'RENDER_FRAME',
              'OP_NEW', 'ITEM_CTOR', 'MENU_ADD', 'STR_CTOR', 'RENDER', 'UI_PTR', 'CLIP_SEL', 'MODEL_SAMPLES'}
V05_TARGETS = {'core_boot_ui', 'core_idle', 'core_usb_on', 'core_usb_off', 'core_seq_tick', 'core_pattern_switch',
               'core_midi_in', 'core_midi_cc', 'core_midi_pc', 'core_midi_out', 'core_midi_rt_out', 'core_view_push',
               'core_view_replace', 'core_view_pop', 'core_mute', 'core_key_leds', 'core_voice_on', 'core_render_in',
               'core_render_out', 'core_param_turn', 'core_param_set', 'core_project_new', 'core_settings'}
# stdext.s's: the render's call (ev_voice_end) and the clipboard routines' entries (ev_clip)
V05_STD_TARGETS = {'core_ext_voice_gate'} | {'core_clip_%s_%s' % (k, o) for k, ops in
                                               (('pat', 'cpx'), ('trk', 'cpx'), ('pg', 'cpx'), ('trig', 'cp'),
                                                ('snd', 'cpx'))
                                               for o in ({'c': 'copy', 'p': 'paste', 'x': 'clear'}[c] for c in ops)}
V05_EVENTS = {'ev_boot_ui', 'ev_idle', 'ev_usb', 'ev_seq_tick', 'ev_pattern_switch', 'ev_midi_in', 'ev_midi_cc',
              'ev_midi_pc', 'ev_midi_out', 'ev_view', 'ev_mute', 'ev_key_leds', 'ev_voice_on', 'ev_render_in',
              'ev_render_out', 'ev_param_turn', 'ev_param_set', 'ev_project_new', 'ev_settings'}
STD_CHECK = os.path.join(ROOT, 'examples', 'std-check-mc')
STD1_H = os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'std1.h')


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


def strip_05(m, core):
    """A core's mod.json without 0.5's events and std map: 0.4's (sources made absolute)."""
    m['sources'] = [os.path.normpath(os.path.join(core, x)) for x in m['sources']
                    if x not in V05_SOURCES and os.path.basename(x) not in V05_SOURCES]
    m['defsym'] = {k: v for k, v in m['defsym'].items() if k not in V05_DEFSYM and not k.startswith('CLIP_')}
    m['sites'] = [x for x in m['sites'] if x['target'] not in V05_TARGETS | V05_STD_TARGETS]
    m['collections'] = {k: v for k, v in m['collections'].items()
                        if k not in V05_EVENTS and not k.startswith('std_')}
    for k in ('subscribe', 'std'):
        m.pop(k, None)
    return m


def core_dir(version, core=CORE_MC):
    """A core as an older version had it: 0.4 without 0.5's events and std map, 0.3 also without 0.4's TELOS
    pieces, 0.2 also without boot.s and ev_boot, 0.1 also without fw.s (core-mc)."""
    with open(os.path.join(core, 'mod.json')) as fh:
        m = strip_05(json.load(fh), core)
    m['version'] = version
    if version == '0.4':
        d = tempfile.mkdtemp()
        with open(os.path.join(d, 'mod.json'), 'w') as fh:
            json.dump(m, fh)
        return d
    m['defsym'] = {k: v for k, v in m['defsym'].items() if k not in V04_DEFSYM}
    m['sites'] = [s for s in m['sites'] if s['target'] not in V04_TARGETS]
    m['collections'] = {k: v for k, v in m['collections'].items() if k not in V04_EVENTS}
    if version == '0.3':
        m['sources'] = [x for x in m['sources'] if os.path.basename(x) not in V04_SOURCES]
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
        names = set(re.findall(r'\b(fw_\w+)\b', fh.read())) - {'fw_active_track', 'fw_track_sound', 'fw_fs_file',
                                                                 'fw_leds', 'fw_led_set'}   # events.s's (0.5)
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
    _p, new = built(core_dir('0.4'), '0.4')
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


def test_core_ms_builds_with_the_samples_routines():
    """core-ms 0.5 builds against the Model:Samples' stock, with core-mc's TELOS sites and events, and each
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
    assert m['version'] == '0.5'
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



def stock_of(core):
    """-> (stock path, its device, its main image) for core-mc or core-ms."""
    if core == CORE_MS:
        if not MS_SYX or not os.path.exists(MS_SYX):
            raise Skip('missing %s' % (MS_SYX or 'ELEKLOADER_MS_SYX'))
        st, _dev, _rel = formats.load(MS_SYX)
        return MS_SYX, MS_DEV, formats.main_image(st, MS_DEV)
    return SYX, DEV, stock()


def test_core_0_5_is_0_4_and_more():
    """Both cores: 0.4's sites, tables, exports, symbols, .boot and .run kept; 24 more sites for the events and 15
    for std1's (each a jsr or a jmp over the stock bytes mod.json gives, which are the image's; a jmp's two
    instructions, or one of 6 bytes), 19 events and the std tables added, .run growing at its end to a multiple
    of 4."""
    for core, tag in ((CORE_MC, 'mc'), (CORE_MS, 'ms')):
        syx, dev, img = stock_of(core)
        toolchain()
        with open(os.path.join(core, 'mod.json')) as fh:
            doc = json.load(fh)
        with open(build.build(core, syx, tempfile.mkdtemp())[0]) as fh:
            new = json.load(fh)
        with open(build.build(core_dir('0.4', core), syx, tempfile.mkdtemp())[0]) as fh:
            old = json.load(fh)
        assert new['version'] == '0.5' and old['version'] == '0.4', tag
        n_old = len(old['sites'])
        assert new['sites'][:n_old] == old['sites'], tag
        assert len(new['sites']) - n_old == 24 + 15, tag
        assert {x['target'] for x in doc['sites'][n_old:n_old + 24]} == V05_TARGETS, tag
        assert {x['target'] for x in doc['sites'][n_old + 24:]} == V05_STD_TARGETS, tag
        for x in doc['sites'][n_old:]:
            off = int(x['addr'], 16) - dev.main_load
            assert img[off:off + len(x['stock']) // 2].hex() == x['stock'], (tag, x)
            assert x['op'] in ('jsr', 'jmp') and len(x['stock']) // 2 in ((6,) if x['op'] == 'jsr' else (6, 8)), (tag, x)
        stds = {k for k in doc['collections'] if k.startswith('std_')}
        assert set(new['collections']) == set(old['collections']) | V05_EVENTS | stds, tag
        assert set(old['exports']) <= set(new['exports']), tag
        assert all(new['symbols'][k] == v for k, v in old['symbols'].items()), tag
        m_old, m_new = link.Mod2(old, 'old'), link.Mod2(new, 'new')
        run_old = elemod.parts_bytes(m_old.sections['.run']['parts'], img, dev)
        run_new = elemod.parts_bytes(m_new.sections['.run']['parts'], img, dev)
        body = run_old.rstrip(b'\x00')         # 0.4's alignment padding, which 0.5's code fills
        assert run_new[:len(body)] == body and len(run_new) > len(run_old) and len(run_new) % 4 == 0, tag
        assert elemod.parts_bytes(m_new.sections['.boot']['parts'], img, dev) == \
            elemod.parts_bytes(m_old.sections['.boot']['parts'], img, dev), tag


def test_the_std_map_names_only_the_cores_tables():
    """Each core's "std" map: every key a std1.h event, every value a table the core declares, a native table
    for the same prototype or its first part, else a std_ table one of std.c's or stdext.c's thunks walks; ev_boot
    on the Model:Cycles only (core-ms has no .boot hook); the thunks are core's own subscriptions."""
    with open(STD1_H) as fh:
        events = set(re.findall(r'\(\*std1_(ev_\w+)_fn\)', fh.read()))
    csrc = ''
    for f in ('std.c', 'stdext.c'):
        with open(os.path.join(CORE_MC, f)) as fh:
            csrc += fh.read()
    native = {'ev_tick': 'ev_tick', 'ev_draw': 'ev_draw', 'ev_crash': 'ev_crash', 'ev_idle': 'ev_idle',
              'ev_boot_done': 'ev_boot_ui', 'ev_key_leds': 'ev_key_leds', 'ev_view': 'ev_view', 'ev_settings': 'ev_settings',
              'ev_param_turn': 'ev_param_turn', 'ev_midi_cc': 'ev_midi_cc', 'ev_midi_pc': 'ev_midi_pc',
              'ev_seq_tick': 'ev_seq_tick', 'ev_render_in': 'ev_render_in', 'ev_voice_start': 'ev_voice_on'}
    thunks = {'ev_key', 'ev_enc', 'ev_usb', 'ev_pattern', 'ev_mute', 'ev_param_set', 'ev_project', 'ev_midi_in',
              'ev_sysex_in', 'ev_midi_out', 'ev_mode', 'ev_voice_end', 'ev_clip'}
    for core, extra in ((CORE_MC, {'ev_boot': 'ev_boot'}), (CORE_MS, {})):
        with open(os.path.join(core, 'mod.json')) as fh:
            doc = json.load(fh)
        std = doc['std']
        assert set(std) <= events
        assert {e: t for e, t in std.items() if e not in thunks} == dict(native, **extra)
        assert set(std) - set(native) - set(extra) == thunks
        for e, t in std.items():
            assert t in doc['collections'], (core, e)
            if e in thunks:
                assert t == 'std_' + e[3:], e
                assert re.search(r'^extern const \w+ %s\[\];' % t, csrc, re.M), e
        subs = {(x['event'], x['fn']) for x in doc['subscribe']}
        assert ('ev_key', 'core_std_key') in subs and ('ev_sysex', 'core_std_sysex_in') in subs
        assert ('ev_tick', 'core_std_tick') in subs and ('ev_tick', 'core_std_tick_end') in subs
        assert ('ev_tick', 'core_ext_tick') in subs and ('ev_voice_on', 'core_ext_voice_on') in subs
        assert [os.path.basename(x) for x in doc['sources'][-6:]] == ['render.s', 'events.s', 'std.c', 'stdfw.s',
                                                                      'stdext.c', 'stdext.s']


def test_std_check_links_with_0_5_and_is_refused_by_0_4():
    """examples/std-check-mc, a std1 mod, builds for both Models and links with their 0.5 cores; with 0.4 (no std
    map) it is refused."""
    for core, tag in ((CORE_MC, 'mc'), (CORE_MS, 'ms')):
        syx, _dev, _img = stock_of(core)
        toolchain()
        new = build.build(core, syx, tempfile.mkdtemp())[0]
        old = build.build(core_dir('0.4', core), syx, tempfile.mkdtemp())[0]
        ex, _m = build.build(STD_CHECK, syx, tempfile.mkdtemp())
        with open(ex) as fh:
            m = json.load(fh)
        assert m['events'] == 'std1' and not m['sites'], tag
        assert lint.main([ex, '--stock', syx, '--with', new]) == 0, tag
        assert lint.main([ex, '--stock', syx, '--with', old]) != 0, tag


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
