# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""Check one std1 mod on every device: build it for each stock file given, and link it with that
device's core.

    python -m elekloader.portable MODDIR --stock A.syx --stock B.syx ... [--stock-dir DIR]
                                         [--core core-x.elemod ...] [--json]

A mod that writes "events": "std1" in its mod.json names standard events (std1.h), which every core
that maps them serves with one prototype. Such a mod can run on more than one device without changes.
For each stock file (each device and OS), this copies the mod, points its copy at that device and OS,
builds it, and links it with the device's core: the --core file made for that device and OS, or the
core in this tree's mods/ built for it. It reports, per device:

  ok        it builds and links with the core
  missing   the core's std map lacks events the mod subscribes to (named)
  refused   it builds, but the link refuses it (the linker's reasons: a table that core has not,
            an area, a resource ...)
  build     it does not build for that device (the compiler's or the SDK's message)
  no core   no core for that device and OS (none given, none in mods/ that builds)

Linking is what it proves: the events, tables and resources line up. Whether the mod does the same
thing on each device is for that device's emulator or a unit. A device's own numbers (keys.h, leds.h,
params.h, ports.h) are the mod's to keep apart, as std1.h says.

The copy drops what names one device: "ports" (other OS versions of the first device) and the
"core" version in "resources" (each device's core has its own numbering). A mod that is not a std1 mod
is reported as such: its events are its core's own, so it is made for that device alone.
"""
import argparse
import contextlib
import copy
import glob
import io
import json
import os
import shutil
import sys
import tempfile

from . import devices, elemod, formats, lint
from .sdk import build as sdkbuild

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def stock_files(paths, dirs):
    """-> [(path, dev, rel)] for each file that is a stock OS elekloader knows, each device and OS once."""
    out, seen = [], set()
    cands = list(paths)
    for d in dirs:
        cands += sorted(glob.glob(os.path.join(d, '**', '*.syx'), recursive=True))
    for p in cands:
        try:
            _st, dev, rel = formats.load(p)
        except (OSError, formats.FormatError, devices.UnknownFirmware):
            if p in paths:
                raise SystemExit('%s: not a stock OS elekloader knows' % p)
            continue
        if (dev.key, rel.version) not in seen:
            seen.add((dev.key, rel.version))
            out.append((p, dev, rel))
    return out


def tree_cores():
    """-> {device key: mods/<dir>} for the cores in this tree (a mod named core* whose mod.json names the
    device and has a .boot, i.e. sources and no "requires")."""
    out = {}
    for mj in sorted(glob.glob(os.path.join(ROOT, 'mods', '*', 'mod.json'))):
        try:
            with open(mj) as fh:
                doc = json.load(fh)
        except (OSError, ValueError):
            continue
        if str(doc.get('id', '')).startswith('core') and not doc.get('requires') and doc.get('device'):
            out.setdefault(doc['device'], os.path.dirname(mj))
    return out


def given_cores(paths):
    """-> {(device key, OS version): path} of the --core files."""
    out = {}
    for p in paths:
        m = elemod.load_any(p)
        out[(m.dev.key, m.rel.version)] = p
    return out


def for_device(mod, dev, rel):
    """The mod's mod.json, pointed at this device and OS."""
    m = copy.deepcopy(mod)
    m['device'], m['os'] = dev.key, rel.version
    m.pop('ports', None)
    res = m.get('resources')
    if isinstance(res, dict):
        res.pop('core', None)
    return m


def std_map(core_path):
    with open(core_path) as fh:
        return json.load(fh).get('std') or {}


def quiet(fn, *a, **k):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        r = fn(*a, **k)
    return r, out.getvalue()


def check_one(mdir, mod, path, dev, rel, cores, tree, tmp):
    row = {'device': dev.key, 'name': dev.name, 'os': rel.version, 'stock': path}
    key = '%s-%s' % (dev.key, rel.version)
    core = cores.get((dev.key, rel.version))
    if not core and dev.key in tree:
        try:
            core, _m = quiet(sdkbuild.build, tree[dev.key], path, os.path.join(tmp, key, 'core'))[0]
        except sdkbuild.BuildError as e:
            row.update(result='no core', detail='%s does not build: %s' % (os.path.relpath(tree[dev.key], ROOT), e))
            return row
    if not core:
        row.update(result='no core', detail='no core given for %s %s, and none in mods/' % (dev.name, rel.version))
        return row
    row['core'] = os.path.basename(core)
    subs = [s.get('event') for s in mod.get('subscribe', [])]
    smap = std_map(core)
    missing = sorted(e for e in set(subs) if e not in smap)
    if missing:
        what = ('the core maps no std1 events yet (no "std" map)' if not smap
                else 'the core maps no %s' % ', '.join(missing))
        row.update(result='missing', detail=what, missing=missing, mapped=len(smap))
        return row
    src = os.path.join(tmp, key, 'mod')
    shutil.copytree(mdir, src, ignore=shutil.ignore_patterns('out', '*.work', '*.elemod'))
    with open(os.path.join(src, 'mod.json'), 'w') as fh:
        json.dump(for_device(mod, dev, rel), fh, indent=1)
    try:
        (built, _m), log = quiet(sdkbuild.build, src, path, os.path.join(tmp, key, 'out'))
    except sdkbuild.BuildError as e:
        lines = [x.strip() for x in str(e).strip().split('\n') if x.strip()]
        errs = [x for x in lines if 'error' in x.lower()]
        row.update(result='build', detail=(errs or lines or ['?'])[0][:300])
        return row
    except SystemExit as e:                 # the toolchain's own exit
        row.update(result='build', detail=str(e)[:300])
        return row
    rc, out = quiet(lint.main, [built, '--stock', path, '--with', core, '--json'])
    rep = json.loads(out[out.index('{'):]) if '{' in out else {'ok': False, 'problems': [out.strip()[:300]]}
    if rep.get('ok'):
        row.update(result='ok', detail='links: %s' % ' > '.join(rep.get('link', {}).get('order', [])))
    else:
        row.update(result='refused', detail='; '.join(rep.get('problems', []))[:600])
    return row


def check(mdir, stocks, core_paths=(), tmp=None):
    """-> (the mod's mod.json, [row per device and OS])."""
    with open(os.path.join(mdir, 'mod.json')) as fh:
        mod = json.load(fh)
    if mod.get('events') != 'std1':
        return mod, []
    cores, tree = given_cores(core_paths), tree_cores()
    own = tempfile.mkdtemp(prefix='portable-') if tmp is None else tmp
    try:
        return mod, [check_one(mdir, mod, p, dev, rel, cores, tree, own) for p, dev, rel in stocks]
    finally:
        if tmp is None:
            shutil.rmtree(own, ignore_errors=True)


def main(argv=None):
    ap = argparse.ArgumentParser(prog='elekloader.portable', description=__doc__.split('\n')[0])
    ap.add_argument('moddir', help='the folder with the std1 mod\'s mod.json')
    ap.add_argument('--stock', action='append', default=[], help='a stock OS file (repeatable)')
    ap.add_argument('--stock-dir', action='append', default=[], help='a folder searched for stock .syx files')
    ap.add_argument('--core', action='append', default=[], help='a core .elemod to use for its device and OS')
    ap.add_argument('--json', action='store_true', help='machine-readable output')
    a = ap.parse_args(argv)
    stocks = stock_files(a.stock, a.stock_dir)
    if not stocks:
        ap.error('no stock files: give --stock or --stock-dir')
    mod, rows = check(a.moddir, stocks, a.core)
    if mod.get('events') != 'std1':
        msg = ('%s subscribes to its core\'s own events, not std1 ("events": "std1" in mod.json), so it is '
               'made for %s alone' % (mod.get('id'), mod.get('device')))
        print(json.dumps({'std1': False, 'message': msg}) if a.json else msg)
        return 2
    if a.json:
        print(json.dumps({'std1': True, 'id': mod.get('id'), 'rows': rows}, indent=1))
    else:
        print('%s %s: %d std1 events' % (mod.get('id'), mod.get('version'), len(mod.get('subscribe', []))))
        for r in rows:
            print('  %-8s %-28s %s' % (r['result'], '%s %s' % (r['name'], r['os']), r.get('detail', '')))
        ok = sum(r['result'] == 'ok' for r in rows)
        print('%d of %d device and OS pairs link' % (ok, len(rows)))
    return 0 if rows and all(r['result'] == 'ok' for r in rows) else 1


if __name__ == '__main__':
    sys.exit(main())
