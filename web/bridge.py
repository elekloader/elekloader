# SPDX-License-Identifier: GPL-2.0-or-later
"""The web page's way into elekloader. It runs in Pyodide, in the page's
worker (worker.js), on Pyodide's in-memory file system: the files the page
hands over are written under /work, and nothing here reads anything else or
talks to a network.

The logic is elekloader's own, unchanged: gui.LoaderModel (the desktop
window's logic without Tk) for the stock file, the mod list and the live
check; gui.with_requirements for ticking; patch.build and patch.save for the
build, as the command line and the window do.

The worker calls call(name, args_json, data, progress) and gets JSON back.
"""
import base64
import hashlib
import json
import os
import shutil
import time

import elekloader
from elekloader import devices, drive_store, elemod, formats, gui, patch, splash

WORK = '/work'
STOCK, MODS, CORE, OUT, DRIVE = (os.path.join(WORK, d) for d in ('stock', 'mods', 'core', 'out', 'drive'))
for d in (STOCK, MODS, CORE, OUT, DRIVE):
    os.makedirs(d, exist_ok=True)

# the user's mods are the library; the site's cores are listed beside them,
# as the apps list their built-in cores
model = gui.LoaderModel(library=MODS, also=[CORE], settings=os.path.join(WORK, 'settings.json'))


def _name(name):
    """A file name from the page: its last part only."""
    n = os.path.basename(str(name).replace('\\', '/')).strip()
    if n in ('', '.', '..'):
        raise ValueError('no file name')
    # patch.save writes <name>.map.json and <name>.part beside it, and Pyodide's
    # file system cannot open or remove a name past 255 bytes (issue #406)
    stem, ext = os.path.splitext(n)
    while len((stem + ext).encode('utf-8')) > NAME_MAX_BYTES and stem:
        stem = stem[:-1]
    return stem + ext


NAME_MAX_BYTES = 200


def _fresh_out():
    """An empty OUT. A folder Pyodide cannot empty is moved aside instead,
    so one failed build does not stop every build after it (issue #406)."""
    try:
        shutil.rmtree(OUT)
    except OSError:
        n = 0
        while os.path.exists('%s-old%d' % (OUT, n)):
            n += 1
        os.rename(OUT, '%s-old%d' % (OUT, n))
    os.makedirs(OUT)


def _device(d, rel=None):
    return {'key': d.key, 'name': d.name, 'releases': sorted(d.releases),
            'container': d.container, 'version_len': d.version_len,
            'exact_len': d.container == 'ele3', 'recovery': d.recovery,
            'card_file': d.container == 'elek', 'linkable': d.linkable(),
            # its Drive Loader keeps loaded mods' data in /mods/.store: read_drive, check and build take it
            'drive_store': gui.has_drive(d),
            # builds for a converter to another product (Device.converters): the page offers each
            # as a device of its own, on this device's stock file and mods
            'converters': [{'key': c.key, 'name': c.name, 'oses': sorted(c.spans), 'convert': c.convert,
                            'recovery': c.recovery, 'url': c.url, 'notes': c.notes}
                           for c in d.converters.values()],
            # the window's default (gui.LoaderWindow.refresh_stock)
            'default_version': ((rel.version if rel else '') if d.version_optional
                                else '2.0a' if d.container == 'ele3'
                                else '%s ELEK' % rel.version if rel else '')}


def describe(path):
    d = model.describe(path)
    d['builtin'] = os.path.dirname(path) == CORE
    if 'error' not in d:
        d['os'] = model.mod(path).rel.version      # the OS version it is made for (the library's cards)
    return d


def info(args, data):
    return {'version': elekloader.__version__, 'supported': devices.supported(),
            'devices': [_device(d) for d in devices.devices()],
            'exts': list(elemod.EXTS),
            # what the Splash screen maker can make, and its limits
            'splash': {'targets': splash.targets(), 'max_frames': splash.MAX_FRAMES,
                       'max_sequence': splash.MAX_SEQUENCE, 'rate': splash.TICKS_PER_SECOND, 'intro': splash.INTRO_TICKS}}


def add_core(args, data):
    """A core the site carries (core/index.json names it, with its sha256)."""
    path = os.path.join(CORE, _name(args['name']))
    raw = data.to_bytes()
    if hashlib.sha256(raw).hexdigest() != args['sha256']:
        raise ValueError('%s is not the file the site lists' % args['name'])
    with open(path, 'wb') as fh:
        fh.write(raw)
    return describe(path)


def set_stock(args, data):
    """The stock OS file: known by its hash, or refused (and not kept)."""
    name = _name(args['name'])
    for n in os.listdir(STOCK):                    # one stock file at a time
        os.remove(os.path.join(STOCK, n))
    path = os.path.join(STOCK, name)
    with open(path, 'wb') as fh:
        fh.write(data.to_bytes())
    t = time.time()
    st = dict(model.set_stock(path), file=name, ms=round(1000 * (time.time() - t)))
    if st['ok']:
        st['dev'] = _device(model.dev, model.rel)
    else:
        os.remove(path)
        if 'Supported:' not in st.get('error', ''):
            st['supported'] = devices.supported()
    return st


def add_mod(args, data):
    """Add a mod to the library, as Install from file does: it must load. From
    the shop, it must also be the file the shop lists (args['sha256'])."""
    name = _name(args['name'])
    if not name.lower().endswith(elemod.EXTS):
        return {'ok': False, 'file': name, 'error': '%s is not a mod: the file name must end '
                '%s' % (name, ' or '.join(elemod.EXTS))}
    raw = data.to_bytes()
    if args.get('sha256') and hashlib.sha256(raw).hexdigest() != args['sha256']:
        return {'ok': False, 'file': name, 'error': '%s is not the file the shop lists' % name}
    path = os.path.join(MODS, name)
    with open(path, 'wb') as fh:
        fh.write(raw)
    # a file replaced under the same name is read again, not taken from the cache
    model._mods = {k: v for k, v in model._mods.items() if k[0] != path}
    try:
        elemod.load_any(path)
    except (OSError, elemod.ModError) as e:
        os.remove(path)
        return {'ok': False, 'file': name, 'error': str(e)}
    return {'ok': True, 'mod': describe(path)}


def make_splash(args, data):
    """The Splash screen maker: the page's frames (1024 bytes each, packed) and
    sequence -> the .elemod's text and its file name. The page adds it as it
    adds any file of yours (add_mod)."""
    raw = data.to_bytes() if data is not None else b''
    if len(raw) % splash.FRAME:
        return {'ok': False, 'error': 'the frames are not whole 1024-byte frames'}
    frames = [raw[i:i + splash.FRAME] for i in range(0, len(raw), splash.FRAME)]
    try:
        doc = splash.make(frames, args.get('sequence'), device=args['device'], os=args['os'],
                          title=args.get('title') or 'My splash', loop=bool(args.get('loop', True)),
                          author=args.get('author') or '', source=_name(args['source']) if args.get('source') else '')
    except splash.SplashError as e:
        return {'ok': False, 'error': str(e)}
    return {'ok': True, 'name': splash.file_name(args['device'], args['os']),
            'text': splash.dumps(doc).decode()}


def remove_mod(args, data):
    path = args['path']
    if os.path.dirname(path) != MODS:
        raise ValueError('only mods you added can be removed')
    if os.path.exists(path):
        os.remove(path)
    return {'ok': True}


def mods(args, data):
    if 'converter' in args:
        model.converter = args.get('converter') or None
    return [describe(p) for p in model.files()]


def tick(args, data):
    """Tick a mod, with the mods it requires (as the window does)."""
    if 'converter' in args:
        model.converter = args.get('converter') or None
    descs = {p: describe(p) for p in model.files()}
    return sorted(gui.with_requirements(descs, set(args['enabled']), args['path']))


def _drive(given):
    """The unit's /mods/.store, and its .units if it has one, as the page sends them ({'store', 'units'}, base64)
    -> their state (patch.read_drive_state), or None for none. Raises PatchError."""
    if not given:
        return None
    paths = [os.path.join(DRIVE, '.' + k) for k in ('store', 'units') if k == 'store' or given.get(k)]
    for p in paths:
        with open(p, 'wb') as fh:
            fh.write(base64.b64decode(given.get(os.path.basename(p)[1:]) or ''))
    try:
        return patch.read_drive_state(*paths)
    except patch.PatchError as e:
        raise patch.PatchError(str(e).replace(DRIVE + '/', 'the unit\'s '))


def read_drive(args, data):
    """What the unit's .store (args['drive'], as _drive takes it) keeps: its layout ID and the mods it has data of."""
    try:
        st = _drive(args['drive'])
    except patch.PatchError as e:
        return {'ok': False, 'error': str(e)}
    return {'ok': True, 'id': '0x%08x' % st['id'], 'mods': drive_store.mods_of(st)}


def check(args, data):
    """The live check; with the build's lockfile ('store') and the unit's .store ('drive') as build takes them, what
    the build will do with them (gui.LoaderModel.check's 'drive_...')."""
    model.converter = args.get('converter') or None
    try:
        drive = _drive(args.get('drive'))
    except patch.PatchError as e:
        return {'ok': False, 'headline': 'The unit\'s .store cannot be read', 'problems': [str(e)], 'status': {}}
    return model.check(sorted(args['enabled']), args.get('store'), drive)


def _version_problem(v):
    """What is wrong with the version field, or None. formats.check_version
    counts a non-ASCII character as one; the writers then refuse to encode it
    (they raise UnicodeEncodeError, not a refusal), so it is refused here,
    in check_version's words."""
    try:
        formats.check_version(model.dev, v)
    except formats.FormatError as e:
        return 'The OS version: %s.' % e
    if v and not v.isascii():
        return 'The OS version: the version is %s ASCII characters.' % (
            'exactly %d' % model.dev.version_len if model.dev.container == 'ele3'
            else '1 to %d' % model.dev.version_len)
    return None


def version(args, data):
    """The version field and a file name for the build."""
    v = args['version']
    bad = _version_problem(v) if model.dev is not None else None
    out = {'ok': False, 'error': bad} if bad else {'ok': True}
    out['name'] = gui.suggested_name([describe(p) for p in args['enabled']], v)
    return out


def build(args, data, progress=None):
    """Build, verify and save into OUT, as the window does. -> the facts the
    window shows, every file written, the log with its times."""
    if not model.stock['ok']:
        return {'ok': False, 'error': 'Choose your stock firmware first'}
    v = args['version']
    if v and not v.isascii():               # the one case patch.build crashes on (above)
        return {'ok': False, 'error': _version_problem(v)}
    _fresh_out()
    name = _name(args['name'])
    if not name.lower().endswith('.syx'):
        name += '.syx'
    log = []
    t0 = time.time()

    def say(*a):
        line = ' '.join(str(x) for x in a)
        log.append([round(time.time() - t0, 2), line])
        if callable(progress):              # (JavaScript's null arrives as JsNull, not None)
            progress(line)

    model.converter = args.get('converter') or None
    try:
        outputs, man = patch.build(model.stock['path'], sorted(args['enabled']),
                                   args['version'] or None, log=say, lock=args.get('store'),
                                   drive=_drive(args.get('drive')), converter=model.converter)
        patch.save(outputs, man, os.path.join(OUT, name))
    except patch.PatchError as e:
        return {'ok': False, 'error': str(e), 'log': log,
                'seconds': round(time.time() - t0, 2)}
    order = {'syx': 0, 'bin': 1, 'json': 2}
    files = []
    for n in sorted(os.listdir(OUT), key=lambda n: (order.get(n.rsplit('.', 1)[-1], 3), n)):
        p = os.path.join(OUT, n)
        with open(p, 'rb') as fh:
            raw = fh.read()
        files.append({'name': n, 'path': p, 'bytes': len(raw),
                      'sha256': hashlib.sha256(raw).hexdigest()})
    f = man['output']
    return {'ok': True, 'files': files, 'seconds': round(time.time() - t0, 2), 'log': log,
            'device': model.dev.name, 'os': model.rel.version,
            # what the window's "Firmware built" dialog shows (gui.LoaderModel.build)
            'sha256': f['sha256'], 'bytes': f['bytes'], 'version': man['version'],
            'flash_end': f['flash_end'], 'headroom': f['flash_headroom'],
            'gap': f['main'].get('inplace_min_gap'), 'inplace': f['main'].get('inplace', ''),
            'mods': [m['id'] + ' ' + m['version'] for m in man['mods']],
            'untouched': f['untouched'],
            'recovery': man['converter']['recovery'] if man.get('converter') else model.dev.recovery,
            'converter': man.get('converter'),
            # a core with mod storage: the lockfile to keep for the next build
            'store': man.get('store'),
            # whether the mod data of the unit's .store carries over (link.link's drive_carry), None without one
            'drive_carry': man.get('drive_carry')}


CALLS = {f.__name__: f for f in (info, add_core, set_stock, add_mod, make_splash, remove_mod, mods,
                                  tick, read_drive, check, version)}


def call(name, args_json, data=None, progress=None):
    args = json.loads(args_json) if args_json else {}
    if name == 'build':
        return json.dumps(build(args, data, progress))
    return json.dumps(CALLS[name](args, data))
