# SPDX-License-Identifier: GPL-2.0-or-later
"""The unit's .store handed to the app and the web page (docs/DRIVE-CARRY.md, "In the app and on the web page"): the
window's logic (gui.LoaderModel) and the page's calls (web/bridge.py), through whole builds of a made-up stock file for
the Analog Rytm MKII and the Analog Four MKII (made-up, so the image is written as it is: packing and verifying a .syx
is tests/test_units.py's). A mod is built in, taken out and loaded, and built in again with the
.store its Drive Loader wrote; and the cases that don't carry over, with what each says.

    python tests/test_drive_handover.py

Needs no firmware and no compiler. The window's own row is tested where there is Tk and a display."""
import base64
import contextlib
import importlib.machinery
import importlib.util
import io
import json
import os
import struct
import sys
import tempfile
import time
from dataclasses import replace
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

from elekloader import devices, drive, drive_store as ds, elemod, formats, gui, patch, syx          # noqa: E402
from elekloader.codec import transport                                          # noqa: E402
from test_link_refusals import Bench                                            # noqa: E402
from test_units import FRAMING0, FRAMING1, _container                           # noqa: E402
import test_drive_carry_boot as TB                                              # noqa: E402

DEVICES = ('analog-rytm-mk2', 'analog-four-mk2')
VERSION = '2.0a'


def stock_file(B, path):
    """The bench's image as a stock .syx, which its release then knows."""
    cont = _container([(5, 0, b'meta'), (3, B.dev.main_load, syx.pack_main(B.img))])
    stream = struct.pack('>II', len(cont), transport.content_checksum(cont)) + cont
    raw = transport.encode_syx(stream, B.dev.sysex_id, FRAMING0, FRAMING1)
    B.rel = B.dev.releases['SYN'] = replace(B.rel, syx_sha256=elemod.sha(raw))
    B.target = devices.target_of(B.dev, B.rel)
    with open(path, 'wb') as fh:
        fh.write(raw)
    return raw


def docs_of(B, more=(), layout=True):
    """A flashed build's mods, as TB.Built links them."""
    got = []
    with mock.patch.object(TB.link, 'link', side_effect=lambda mods, *a, **k: got.extend(m.doc for m in mods) or 1 / 0):
        with contextlib.suppress(ZeroDivisionError):
            TB.Built(B, more, layout=layout)
    return got


class Setup:
    """A made-up device, its stock file, and mod files: the flashed build's, `carry` with data, and an old loader's."""

    def __init__(self, B, tmp):
        self.B, self.tmp = B, tmp
        self.stock = os.path.join(tmp, 'stock.syx')
        self.raw = stock_file(B, self.stock)
        self.carry = TB.mod(B, 'carry', [{'sym': 'c_in', 'scope': 'sound', 'bits': 7, 'lock': True, 'inline': True},
                                         {'sym': 'c_proj', 'scope': 'project', 'bits': 12}])
        self.carry['title'] = 'Carry Me'
        self.other = TB.mod(B, 'next', [{'sym': 'n_in', 'scope': 'sound', 'bits': 5, 'lock': True}])
        self.docs = docs_of(B)
        self.old = next(d for d in docs_of(B, layout=False) if d['id'] == 'drive-loader')

    def write(self, folder, docs):
        """-> the paths of the files, each named by its mod's id."""
        os.makedirs(folder, exist_ok=True)
        out = []
        for d in docs:
            out.append(os.path.join(folder, d['id'] + '.elemod'))
            with open(out[-1], 'wb') as fh:
                fh.write(TB.TD_raw(d))
        return out

    def boot(self, syx_raw, mods):
        """The .store the Drive Loader writes at the first boot of that build with those mods on."""
        r = drive.link(drive.load_build(syx_raw), [(m['id'] + '.elemod', TB.TD_raw(m)) for m in mods], None)
        assert all(c.code == 0 for c in r.choices), [(c.id, c.code, c.detail) for c in r.choices]
        return ds.encode(r.placed.state)


FACTS = {'sha256': '', 'bytes': 0, 'flash_end': '0x0', 'flash_headroom': 0, 'main': {}, 'untouched': []}


@contextlib.contextmanager
def setup(key):
    with Bench(key) as B, tempfile.TemporaryDirectory() as tmp, \
            mock.patch.object(formats, 'pack_main', lambda img, dev: bytes(img)), \
            mock.patch.object(formats, 'write', lambda outputs, stored, *a, **k: {'syx': stored}), \
            mock.patch.object(formats, 'verify', lambda *a, **k: json.loads(json.dumps(FACTS))):
        yield Setup(B, tmp)


def read(path):
    with open(path, 'rb') as fh:
        return fh.read()


def places(fields, mid='carry'):
    return {f['sym']: (f['scope'], f['offset']) for f in fields if f['mod'] == mid}


def test_the_app_takes_the_units_store_for_the_next_build():
    for key in DEVICES:
        with setup(key) as S:
            base = S.write(os.path.join(S.tmp, 'lib'), S.docs)
            carry, = S.write(os.path.join(S.tmp, 'lib'), [S.carry])
            m = gui.LoaderModel(S.stock, os.path.join(S.tmp, 'lib'), settings=os.path.join(S.tmp, 'settings.json'))
            m.profile = 'Default'
            assert m.stock['ok'], m.stock
            c = m.check(base + [carry])
            assert c['ok'] and c['drive_new'] == ['Carry Me'] and c['drive_lock'] is False and c['drive_carry'] is None, c
            assert m.drive_words(c)[0] == 'hint' and 'no lockfile' in m.drive_words(c)[1]
            out = os.path.join(S.tmp, 'one.syx')
            assert m.build(base, VERSION, out)['drive_carry'] is None
            c = m.check(base + [carry])                                  # new to the build this profile made
            assert c['drive_new'] == ['Carry Me'] and c['drive_lock'] is True and c['drive_carry'] is None, c
            assert m.drive_words(c)[0] == 'hint' and 'choose the unit\'s .store' in m.drive_words(c)[1]
            assert m.drive_words(m.check(base)) is None

            # loaded on that build, then built in with its .store
            raw = S.boot(read(out), [S.carry, S.other])
            st = ds.decode(raw)
            lay, units = ds.split_units(raw)
            path = os.path.join(S.tmp, 'unit.store')
            with open(path, 'wb') as fh:
                fh.write(lay)
            with open(os.path.join(S.tmp, 'unit.units'), 'wb') as fh:
                fh.write(units)
            assert m.read_drive(path) == ['carry', 'next']
            assert m.drive_state() == st                                 # with the .units beside it
            c = m.check(base + [carry])
            assert c['drive_carry'] == {'ok': True, 'why': '', 'lockfile': True}, c
            assert m.drive_words(c)[0] == 'ok' and 'unit.store' in m.drive_words(c)[1]
            assert m.drive_words({'ok': False})[0] == 'hint'             # a check that found a conflict
            m.profile = 'Another'                                        # it is for that profile's unit only
            assert m.drive_state() is None and m.check(base + [carry])['drive_carry'] is None
            m.profile = 'Default'
            r = m.build(base + [carry], VERSION, os.path.join(S.tmp, 'two.syx'))
            assert r['drive_carry']['ok'], r
            assert places(m.store_lock()['fields']) == places(st['fields']) != {}
            assert json.loads(read(os.path.join(S.tmp, 'two.syx.json')))['drive_carry']['ok']
            assert m.drive_state() is None                               # done with: the lockfile has its places
            c = m.check(base + [carry])
            assert c['drive_new'] == [] and c['drive_carry'] is None, c
            assert m.drive_words(c) is None

            # dropped again, and files that are no .store
            m.read_drive(path)
            assert m.read_drive(None) == [] and m.drive_state() is None
            for bad, why in ((S.stock, 'is not a .store'), (os.path.join(S.tmp, 'unit.units'), 'choose its .store'),
                             (os.path.join(S.tmp, 'none.store'), 'cannot read')):
                try:
                    m.read_drive(bad)
                    raise AssertionError(bad)
                except patch.PatchError as e:
                    assert why in str(e), e
            assert m.drive_state() is None


def test_a_new_field_of_a_mod_already_built_in_asks_for_the_store():
    """A flashed mod that gains a field takes bits the loader may have given a loaded mod: the check asks for the
    unit's .store, and with it the loaded mod keeps its place."""
    for key in DEVICES:
        with setup(key) as S:
            own = {'sym': 's_own', 'scope': 'sound', 'bits': 5}
            tempo = {'sym': 's_tempo', 'scope': 'project', 'bits': 16, 'count': 127, 'on_request': True}
            lib = os.path.join(S.tmp, 'lib')
            base = S.write(lib, S.docs + [TB.mod(S.B, 'smpl', [own])])
            loaded = TB.mod(S.B, 'client', [{'sym': 'cl_blob', 'scope': 'project', 'bytes': 700}])
            m = gui.LoaderModel(S.stock, lib, settings=os.path.join(S.tmp, 'settings.json'))
            out = os.path.join(S.tmp, 'one.syx')
            m.build(base, VERSION, out)
            assert m.check(base)['drive_new'] == []
            st = ds.decode(S.boot(read(out), [loaded]))
            base = S.write(lib, S.docs + [dict(TB.mod(S.B, 'smpl', [own, tempo]), title='Smpl')])
            m = gui.LoaderModel(S.stock, lib, settings=os.path.join(S.tmp, 'settings.json'))
            c = m.check(base)
            assert c['drive_new'] == ['Smpl'], c
            assert m.drive_words(c)[0] == 'hint' and 'choose the unit\'s .store' in m.drive_words(c)[1]
            assert m.check(base, None, st)['drive_carry']['ok']

            # the command line: a warning after the build, none once the .store is given or nothing is new
            kept, unit = os.path.join(S.tmp, 'old.lock.json'), os.path.join(S.tmp, 'unit.store')
            with open(unit, 'wb') as fh:
                fh.write(ds.encode(st))

            def said(*more):
                with open(kept, 'w') as fh:
                    json.dump(m.store_lock(), fh)
                text = io.StringIO()
                with contextlib.redirect_stdout(text):
                    assert patch.main(['--stock', S.stock, '--version', VERSION, '--out', os.path.join(S.tmp, 'cli.syx'),
                                       '--lockfile', kept] + [x for p in base for x in ('--mod', p)] + list(more)) == 0
                return text.getvalue()
            for more in ((), ('--check',)):
                assert 'WARNING: new project data in this build: Smpl. ' in said(*more), said(*more)
            assert 'WARNING' not in said('--drive-store', unit) and 'WARNING' not in said('--drive-store', 'none')
            m.build(base, VERSION, os.path.join(S.tmp, 'two.syx'))
            assert 'WARNING' not in said()


def test_what_does_not_carry_over_says_why_and_whose_lockfile_it_is():
    for key in DEVICES:
        with setup(key) as S:
            base = S.write(os.path.join(S.tmp, 'lib'), S.docs)
            carry, = S.write(os.path.join(S.tmp, 'lib'), [S.carry])
            old, = S.write(os.path.join(S.tmp, 'old'), [S.old])
            m = gui.LoaderModel(S.stock, os.path.join(S.tmp, 'lib'), settings=os.path.join(S.tmp, 'settings.json'))
            m.build(base, VERSION, os.path.join(S.tmp, 'one.syx'))
            lock = m.store_lock()
            st = ds.decode(S.boot(read(os.path.join(S.tmp, 'one.syx')), [S.carry]))
            m.drives[m.store_name()] = ('unit.store', st)
            paths = base + [carry]
            m.settings['stores'] = {}
            c = m.check(paths, None, st)['drive_carry']                  # a profile that never built
            assert not c['ok'] and not c['lockfile'] and c['why'].startswith('it is a new lockfile'), c
            kind, text = m.drive_words({'drive_carry': c})
            assert kind == 'warn' and c['why'] in text and 'build with the profile' in text
            c = m.check(paths, lock, dict(st, flashed_id=1))['drive_carry']
            assert not c['ok'] and not c['lockfile'] and 'this lockfile does not know' in c['why'], c
            moved = dict(st, scopes=dict(st['scopes'], sound=dict(st['scopes']['sound'], gen=2)))
            assert m.check(paths, lock, moved)['drive_carry']['ok']      # the loader's repack carries over
            moved['scopes']['sound'] = dict(moved['scopes']['sound'], fgen=2)
            c = m.check(paths, lock, moved)['drive_carry']               # a build's does not
            assert not c['ok'] and c['lockfile'] and 'repacked' in c['why'], c
            assert 'build with the profile' not in m.drive_words({'drive_carry': c})[1]
            with_old = [old if os.path.basename(p) == 'drive-loader.elemod' else p for p in paths]
            c = m.check(with_old, lock, st)['drive_carry']
            assert not c['ok'] and c['lockfile'] and 'update it' in c['why'], c


def test_the_window_offers_it_and_says_what_it_does():
    try:
        import tkinter as tk
        from tkinter import filedialog
        tk.Tk().destroy()
    except Exception as e:                                               # no display, no Tk
        print('SKIP    the window: %s' % e)
        return
    with setup(DEVICES[0]) as S:
        lib = os.path.join(S.tmp, 'lib')
        base = S.write(lib, S.docs)
        carry, = S.write(lib, [S.carry])
        m = gui.LoaderModel(S.stock, lib, settings=os.path.join(S.tmp, 'settings.json'))
        root = tk.Tk()
        try:
            w = gui.LoaderWindow(root, m)

            def settle(paths=None):
                if paths is not None:
                    w.enabled = set(paths)
                    w.changed()
                w.result = None
                t = time.time()
                while w.result is None and time.time() - t < 60:
                    root.update()
                    time.sleep(0.02)
                root.update()
            settle(base)
            assert w.result['ok'] and not w.drv.winfo_ismapped()
            m.build(base, VERSION, os.path.join(S.tmp, 'one.syx'))
            settle(base + [carry])
            assert w.drv.winfo_ismapped() and 'Carry Me' in w.drv_text.cget('text') and not w.drv_drop.winfo_ismapped()
            path = os.path.join(S.tmp, 'unit.store')
            with open(path, 'wb') as fh:
                fh.write(S.boot(read(os.path.join(S.tmp, 'one.syx')), [S.carry]))
            with mock.patch.object(filedialog, 'askopenfilename', lambda **kw: path):
                w.choose_drive()
            settle()
            assert 'carries over' in w.drv_text.cget('text') and w.drv_drop.winfo_ismapped()
            shot = os.environ.get('ELEKLOADER_SHOT')                     # a picture of it, to look at
            if shot:
                os.system('import -window root %s' % shot)
            w.drv_drop.invoke()
            settle()
            assert m.drive_state() is None and 'Carry Me' in w.drv_text.cget('text')
        finally:
            root.destroy()


class Data:
    """What a Uint8Array from the page is in Pyodide."""
    def __init__(self, raw):
        self.raw = raw

    def to_bytes(self):
        return self.raw


def load_bridge(work):
    """web/bridge.py with its /work in `work`."""
    src = read(os.path.join(os.path.dirname(HERE), 'web', 'bridge.py')).decode().replace("WORK = '/work'", 'WORK = %r' % work)
    mod = importlib.util.module_from_spec(importlib.machinery.ModuleSpec('handover_bridge', None))
    exec(compile(src, 'bridge.py', 'exec'), mod.__dict__)
    return mod


def test_the_page_hands_over_what_it_read_as_base64():
    for key in DEVICES:
        with setup(key) as S:
            b = load_bridge(os.path.join(S.tmp, 'work'))

            def call(name, args, raw=None):
                return json.loads(b.call(name, json.dumps(args), None if raw is None else Data(raw)))
            assert {d['key'] for d in call('info', {})['devices'] if d['drive_store']} == set(DEVICES)
            st = call('set_stock', {'name': 'stock.syx'}, S.raw)
            assert st['ok'] and st['dev']['drive_store'] is True, st
            on = [call('add_mod', {'name': d['id'] + '.elemod'}, TB.TD_raw(d))['mod']['path'] for d in S.docs]
            built = call('build', {'enabled': on, 'version': VERSION, 'name': 'one'})
            assert built['ok'] and built['drive_carry'] is None, built
            raw = S.boot(read(built['files'][0]['path']), [S.carry])
            lay, units = ds.split_units(raw)
            files = {'store': base64.b64encode(lay).decode(), 'units': base64.b64encode(units).decode()}
            got = call('read_drive', {'drive': files})
            assert got == {'ok': True, 'id': '0x%08x' % ds.decode(raw)['id'], 'mods': ['carry']}, got
            assert call('read_drive', {'drive': dict(files, units=None)})['ok']       # a loader without .units
            on.append(call('add_mod', {'name': 'carry.elemod'}, TB.TD_raw(S.carry))['mod']['path'])
            c = call('check', {'enabled': on, 'store': built['store']})
            assert c['ok'] and c['drive_new'] == ['Carry Me'] and c['drive_lock'] and c['drive_carry'] is None, c
            args = {'enabled': on, 'store': built['store'], 'drive': files}
            assert call('check', args)['drive_carry'] == {'ok': True, 'why': '', 'lockfile': True}
            r = call('build', dict(args, version=VERSION, name='two'))
            assert r['ok'] and r['drive_carry']['ok'], r
            assert places(r['store']['fields']) == places(ds.decode(raw)['fields']) != {}
            r = call('build', dict(args, store=None, version=VERSION, name='three'))
            assert r['ok'] and not r['drive_carry']['ok'] and not r['drive_carry']['lockfile'], r

            for bad in ('AAAA', ''):
                broken = {'store': bad, 'units': None}
                r = call('read_drive', {'drive': broken})
                assert not r['ok'] and r['error'].startswith("the unit's .store is not a .store"), r
            broken = {'store': 'AAAA'}
            c = call('check', dict(args, drive=broken))
            assert not c['ok'] and c['headline'] == "The unit's .store cannot be read", c
            r = call('build', dict(args, drive=broken, version=VERSION, name='four'))
            assert not r['ok'] and 'is not a .store' in r['error'], r


def main():
    ok = 0
    for name, fn in sorted(globals().items()):
        if name.startswith('test_') and callable(fn):
            fn()
            print('ok      %s' % name)
            ok += 1
    print('%d tests passed' % ok)


if __name__ == '__main__':
    main()
