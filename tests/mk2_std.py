# SPDX-License-Identifier: GPL-2.0-or-later
"""What test_digitakt2 and test_digitone2 share for core-dt2 1.3 and core-dn2 0.6: the firmware's moments
as events (mods/core-dt2/events.s) and the standard events (std1) through a "std" map, which both cores
add to 1.2 and 0.5 (mods/core-dt2/README.md, "The firmware's moments (1.3)" and "Standard events
(1.3)"). Each older core is built from the newer mod.json without what the newer one added."""
import json
import os
import re
import shutil
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE_DT2 = os.path.join(ROOT, 'mods', 'core-dt2')
CORE_DN2 = os.path.join(ROOT, 'mods', 'core-dn2')
STD_CHECK = os.path.join(ROOT, 'examples', 'std-check-mk2')
STD1_H = os.path.join(ROOT, 'elekloader', 'sdk', 'include', 'std1.h')

# What 1.3 / 0.6 added: taken out to build 1.2 / 0.5.
NEW_DEFSYM = {'UI_SPAWN', 'USB_CONFIGURED', 'SEQ_TICK', 'SEQ_FRAME', 'PC_RECV', 'PC_CHAN', 'AUTO_CHAN', 'PC_EXIT',
              'MIDI_SEND', 'EDIT_STATE', 'PROJECT_PTR', 'SONG_GET', 'FW_PATTERN', 'PATTERNS',
              'PATTERN_SIZE', 'PARAM_TABLE', 'PARAM_COUNT', 'SLOT_LAST', 'TURN_SITE', 'TURN_TAKE', 'PTN_COPY', 'PTN_PASTE', 'PTN_CLEAR', 'VIEW_PUSH', 'VIEW_REPLACE', 'VIEW_POP', 'MUTE_SET', 'PARAM_SET', 'PARAM_SET_A3', 'NEW_COPY',
              'VOICE_PER_TRACK', 'VOICE_FREE', 'MIDI_LATE', 'LEDS_LATE', 'STR_NEW', 'LED_FN'}
NEW_TARGETS = {'core_boot_ui', 'core_usb_on', 'core_usb_off', 'core_seq_tick', 'core_midi_in_a', 'core_midi_in_b',
               'core_midi_pc', 'core_midi_out', 'core_view_push', 'core_view_replace', 'core_view_pop', 'core_mute',
               'core_param_set', 'core_project_new', 'core_voice_on', 'core_param_turn',
               'core_ptn_copy', 'core_ptn_paste', 'core_ptn_clear'}
NEW_EVENTS = {'ev_boot_ui', 'ev_idle', 'ev_usb', 'ev_seq_tick', 'ev_midi_in', 'ev_midi_pc', 'ev_midi_out', 'ev_view',
              'ev_mute', 'ev_param_set', 'ev_project_new', 'ev_voice_on', 'ev_param_turn',
              'ev_pattern_clip'}
# each core's own additions: the Digitakt II's CC router (core-dn2 has ev_midi_cc from 0.4), the
# Digitone II's key-LED frame (core-dt2 has ev_key_leds from 1.1) and voice frees
OWN = {'core-dt2': ({'core_midi_cc'}, {'ev_midi_cc'}, 20),
       'core-dn2': ({'core_key_leds', 'core_voice_free'}, {'ev_key_leds', 'ev_voice_free'}, 21)}
# the std map: native tables (the same prototype or its first part) and thunks (std.c)
NATIVE = {'ev_boot_done': 'ev_boot_ui', 'ev_idle': 'ev_idle', 'ev_tick': 'ev_tick', 'ev_crash': 'ev_crash',
          'ev_draw': 'ev_draw', 'ev_key_leds': 'ev_key_leds', 'ev_settings': 'ev_settings', 'ev_midi_cc': 'ev_midi_cc',
          'ev_midi_pc': 'ev_midi_pc', 'ev_seq_tick': 'ev_seq_tick', 'ev_voice_start': 'ev_voice_on',
          'ev_param_turn': 'ev_param_turn'}
THUNKS = {'ev_key', 'ev_enc', 'ev_usb', 'ev_view', 'ev_mute', 'ev_project', 'ev_midi_in', 'ev_sysex_in', 'ev_midi_out',
          'ev_mode', 'ev_pattern', 'ev_param_set', 'ev_clip'}
NOT_MAPPED = {'ev_boot', 'ev_seq_midi', 'ev_render_in'}


def old_dir(core, version):
    """The core's folder as `version` (1.2 / 0.5) had it: a temporary mod.json, sources made absolute."""
    with open(os.path.join(core, 'mod.json')) as fh:
        m = json.load(fh)
    own_t, own_e, _n = OWN[os.path.basename(core)]
    m['version'] = version
    m['sources'] = [os.path.normpath(os.path.join(core, x)) for x in m['sources']
                    if x not in NEW_ADDED[os.path.basename(core)]]
    m['defsym'] = {k: v for k, v in m['defsym'].items() if k not in NEW_DEFSYM}
    m['sites'] = [x for x in m['sites'] if x['target'] not in NEW_TARGETS | own_t]
    m['collections'] = {k: v for k, v in m['collections'].items()
                        if k not in NEW_EVENTS | own_e and not k.startswith('std_')}
    m['subscribe'] = [x for x in m.get('subscribe', []) if not x['fn'].startswith('core_std_')]
    if not m['subscribe']:
        del m['subscribe']
    m.pop('std', None)
    m.pop('cflags', None)
    d = tempfile.mkdtemp()
    if 'sharc' in m:                                    # core-dn2's bridge artifact, beside its mod.json
        shutil.copy(os.path.join(core, m['sharc']['artifact']), d)
    with open(os.path.join(d, 'mod.json'), 'w') as fh:
        json.dump(m, fh)
    return d


# the sources each core added, as its mod.json names them
NEW_ADDED = {'core-dt2': {'events.s', '../core-dn2/midi.s', 'std.c', 'stdui.s'},
             'core-dn2': {'../core-dt2/leds.s', '../core-dt2/events.s', '../core-dt2/std.c', '../core-dt2/stdui.s'}}


def check_new_keeps_old(build, link, elemod, core, syx, dev, img, new_v, old_v):
    """The newer core: the older one's sites, tables, exports, symbols, .boot, .bss and .run kept; the new
    sites each a jsr or jmp over the image's own bytes; .run growing at its end to a multiple of 4."""
    with open(os.path.join(core, 'mod.json')) as fh:
        doc = json.load(fh)
    with open(build.build(core, syx, tempfile.mkdtemp())[0]) as fh:
        new = json.load(fh)
    with open(build.build(old_dir(core, old_v), syx, tempfile.mkdtemp())[0]) as fh:
        old = json.load(fh)
    own_t, own_e, n_new = OWN[os.path.basename(core)]
    assert new['version'] == new_v and old['version'] == old_v
    n_old = len(old['sites'])
    assert new['sites'][:n_old] == old['sites']
    assert len(new['sites']) - n_old == n_new
    assert {x['target'] for x in doc['sites'][n_old:]} == NEW_TARGETS | own_t
    for x in doc['sites'][n_old:]:
        off = int(x['addr'], 16) - dev.main_load
        assert img[off:off + len(x['stock']) // 2].hex() == x['stock'], x
        assert x['op'] in ('jsr', 'jmp') and len(x['stock']) // 2 in (6, 8), x
    stds = {k for k in doc['collections'] if k.startswith('std_')}
    assert set(new['collections']) == set(old['collections']) | NEW_EVENTS | own_e | stds
    assert set(old['exports']) <= set(new['exports'])
    assert all(new['symbols'][k] == v for k, v in old['symbols'].items())
    assert new['sections']['.bss'] == old['sections']['.bss']        # the new code keeps its data in .run
    m_old, m_new = link.Mod2(old, 'old'), link.Mod2(new, 'new')
    run_old = elemod.parts_bytes(m_old.sections['.run']['parts'], img, dev)
    run_new = elemod.parts_bytes(m_new.sections['.run']['parts'], img, dev)
    body = run_old.rstrip(b'\x00')
    assert run_new[:len(body)] == body and len(run_new) > len(run_old) and len(run_new) % 4 == 0
    assert elemod.parts_bytes(m_new.sections['.boot']['parts'], img, dev) == \
        elemod.parts_bytes(m_old.sections['.boot']['parts'], img, dev)


def check_std_map(core):
    """The core's "std" map: every key a std1.h event, every value a table the core declares, a native
    table for the same prototype or its first part, else a std_ table std.c's thunks walk; the thunks
    are core's own subscriptions; ev_voice_end (ev_voice_free) on the Digitone II only."""
    with open(STD1_H) as fh:
        events = set(re.findall(r'\(\*std1_(ev_\w+)_fn\)', fh.read()))
    with open(os.path.join(CORE_DT2, 'std.c')) as fh:
        csrc = fh.read()
    with open(os.path.join(core, 'mod.json')) as fh:
        doc = json.load(fh)
    std = doc['std']
    native = dict(NATIVE, **({'ev_voice_end': 'ev_voice_free'} if core == CORE_DN2 else {}))
    assert set(std) <= events
    assert {e: t for e, t in std.items() if e not in THUNKS} == native
    assert set(std) - set(native) == THUNKS
    assert events - set(std) == NOT_MAPPED | ({'ev_voice_end'} if core == CORE_DT2 else set())
    for e, t in std.items():
        assert t in doc['collections'], e
        if e in THUNKS:
            assert t == 'std_' + e[3:], e
            assert re.search(r'^extern const \w+ %s\[\];' % t, csrc, re.M), e
    subs = {(x['event'], x['fn']) for x in doc['subscribe']}
    assert ('ev_key', 'core_std_key') in subs and ('ev_sysex', 'core_std_sysex_in') in subs
    assert ('ev_param_set', 'core_std_param_set') in subs
    assert ('ev_tick', 'core_std_tick') in subs and ('ev_tick', 'core_std_tick_end') in subs
    assert [os.path.basename(x) for x in doc['sources'][-3:]] == ['events.s' if core == CORE_DN2 else 'midi.s',
                                                                   'std.c', 'stdui.s']


def check_std_check(build, lint, core, syx, old_v):
    """examples/std-check-mk2, a std1 mod, builds and links with the newer core; with the older (no std
    map) it is refused."""
    new = build.build(core, syx, tempfile.mkdtemp())[0]
    old = build.build(old_dir(core, old_v), syx, tempfile.mkdtemp())[0]
    ex, _m = build.build(STD_CHECK, syx, tempfile.mkdtemp())
    with open(ex) as fh:
        m = json.load(fh)
    assert m['events'] == 'std1' and not m['sites']
    assert lint.main([ex, '--stock', syx, '--with', new]) == 0
    assert lint.main([ex, '--stock', syx, '--with', old]) != 0
