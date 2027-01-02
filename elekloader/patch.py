# SPDX-License-Identifier: GPL-2.0-or-later
"""Your stock OS file + .elemod files -> a custom firmware (the command line).

    python -m elekloader.patch --stock Digitakt_OS1.53.syx \
        --mod core-2.1.elemod --mod sysinfo-2.0a.elemod ... --out CUSTOM.syx \
        [--version 2.0a] [--check] [--lockfile FILE] [--lockfile-from OLD.syx]
        [--drive-store FILE|none] [--drive-units FILE]

In this order, stopping at the first failure:
  1. the stock file must be a release elekloader knows (by its sha256), and
     its main OS the known image;
  2. every mod must be made for that release, and every site's stock bytes
     must hash to what the mod expects;
  3. the static conflict check (elemod.check, link.check), including the
     device's protected ranges;
  4. apply the sites, or link the mods;
  5. repack the main OS and rebuild the OS file: only the main OS, optional
     profiled SHARC section 7, and the version field change;
  6. verify every output with independent code (formats.verify): the rest
     of the file is stock, every checksum, the main OS depacks to the
     patched image (in place, where the device's bootloader staging is
     known), the protected ranges are stock, the flash budget;
  7. write the .syx and, for a device with a card file (the Octatrack), the
     .bin beside it; OUT.json (a manifest with every hash); and, for linked
     mods, OUT.map.json (every symbol's address).

A core with mod storage (core-ar2 0.2) places the mods' fields from a
lockfile (elekloader/store.py): --lockfile FILE, by default DEVICE.lock.json
in the output's folder (analog-rytm-mk2.lock.json), so every build written
there shares it. Keep it, and give it to every later build: a build without
it packs the fields afresh, and when the mods have changed since, the unit
loads every project's mod data at defaults. It is written back after each
build, and copies go in the manifest and in the build itself: --lockfile-from
OLD.syx takes it out of an earlier build when the lockfile is lost.

A unit with the Drive Loader keeps its +Drive mods' storage in /mods/.store
(docs/DRIVE.md, "+Drive storage"). --drive-store FILE reads that file
(`elekloader mods get .store`), and a mod now built in keeps the places, codes
and ids the loader gave it, so its saved data stays (docs/DRIVE-CARRY.md); the
build keeps the other lock codes and CCs it holds free and says which scopes
the loader repacks at the next boot. The lockfile keeps it for later builds, until another .store replaces it, or
--drive-store none drops it. A loader with per-project mods keeps the CCs in
/mods/.units instead (mods/drive-loader-ar2/PROJECTS.md, "The files"): give that file
too with --drive-units FILE (`elekloader mods get .units`).

--check stops after step 4 and writes nothing. Nothing here talks to a
device: you flash the file yourself, as with any OS update, and the stock
file recovers the unit because the bootloader is never changed.
"""
import argparse
import json
import os
import sys
import time

from . import container, desc, devices, drive_store, elemod, formats, link, store
from .elemod import sha


class PatchError(Exception):
    pass


def build(stock_path, mod_paths, version=None, check_only=False, log=print, lock=None, drive=None,
          converter=None):
    """-> (outputs {'syx': bytes[, 'bin': bytes]} or None, manifest dict).
    lock: the mod-storage lockfile (a dict), or None for a new one; the new
    one is the manifest's 'store'. drive: what the unit's +Drive keeps
    (read_drive_state), None to keep the lockfile's, False to drop it; given one, the
    manifest's 'drive_carry' says whether its mod data carries over (link.link). With drive None, a
    lockfile and a Drive Loader, its 'drive_new' has the titles of the mods with a field new to the
    lockfile (store.gained), if any.
    converter: a key of the device's converters ('taktone'): a build for
    it, its needs checked (Device.for_converter). Raises PatchError."""
    try:
        stock, dev, rel = formats.load(stock_path)
    except OSError as e:
        raise PatchError('cannot read %s: %s' % (stock_path, e))
    except (devices.UnknownFirmware, formats.FormatError) as e:
        raise PatchError('%s: %s' % (stock_path, e))
    img0 = formats.main_image(stock, dev)
    if sha(img0) != rel.main_sha256:
        raise PatchError('its main OS is not the known %s %s image' % (dev.name, rel.version))
    log('stock: %s OS %s (%s)' % (dev.name, rel.version, stock.sha256))
    mods = []
    for p in mod_paths:
        try:
            m = elemod.load_any(p)
        except (OSError, elemod.ModError) as e:
            raise PatchError(str(e))
        if m.dev.key != dev.key or m.rel != rel:
            raise PatchError('%s is made for %s %s; your stock firmware is %s %s'
                             % (m.label(), m.dev.name, m.rel.version, dev.name, rel.version))
        log('mod %-24s %d sites%s  (file sha256 %s)'
            % (m.label(), len(m.sites), ', blob %d bytes' % m.blob['len'] if m.blob else '',
               m.sha256[:16]))
        mods.append(m)
    if not mods:
        raise PatchError('no mods given')
    if converter:
        try:
            dev = dev.for_converter(converter, rel)
        except devices.UnknownFirmware as e:
            raise PatchError(str(e))
        mods = elemod.with_device(mods, dev)
        log('for %s: %s' % (dev.converter.name, dev.converter.convert))
    dev_conv = dev.converter.key if hasattr(dev.converter, 'key') else dev.converter
    for m in mods:
        if m.converter and m.converter != dev_conv:
            raise PatchError('%s: requires converter %r (target is %s)'
                             % (m.label(), m.converter, dev_conv or 'stock'))
    v2 = [m for m in mods if isinstance(m, link.Mod2)]
    linked = None
    try:
        if v2:
            if len(v2) != len(mods):
                raise elemod.ModError('a whole-build bundle (format 1) cannot be combined '
                                      'with separate mods (format 2)')
            dsp = stock.section(rel.sharc['section']) if any(m.sharc or m.sharc_raw for m in v2) else None
            linked = link.link(mods, img0, lock, sharc_stream=dsp, drive=drive)
            img = linked.image
        else:
            img = elemod.apply(mods, img0)
    except elemod.ModError as e:
        raise PatchError(str(e))
    log('the mods combine: no overlaps, stock bytes as expected, code sites whole instructions')
    if linked:
        L = linked.layout
        log('linked %s: RAM 0x%08x-0x%08x (%d bytes spare), .fast to 0x%08x (%d spare), '
            'blob %d bytes' % (', '.join(linked.order), L['ddr'][0], L['bss'][1],
                               L['ddr_spare'], L['fast'][1], L['fast_spare'], L['blob_len']))
        if L.get('payload'):
            log('payloads: 0x%08x-0x%08x (%d bytes); room for %d more'
                % (L['payload'][0], L['payload'][1], L['payload'][1] - L['payload'][0], L['ddr_spare']))
    man = {
        'patcher': 'elekloader', 'device': dev.key,
        **({'converter': {'key': dev.converter.key, 'name': dev.converter.name,
                          'convert': dev.converter.convert, 'recovery': dev.converter.recovery,
                          'url': dev.converter.url}}
           if dev.converter else {}),
        'stock': {'path': os.path.abspath(stock_path), 'sha256': stock.sha256,
                  'os': rel.version, 'main_sha256': sha(img0)},
        'mods': [{'id': m.id, 'version': m.version, 'file': m.name, 'sha256': m.sha256,
                  'format': 2 if isinstance(m, link.Mod2) else 1, 'sites': len(m.sites),
                  'regions': [{'name': g['name'], 'lo': '0x%08x' % g['lo'],
                               'hi': '0x%08x' % g['hi'], 'area': g['area']} for g in m.regions],
                  'names': m.names} for m in mods],
        'main_sha256': sha(img),
        'main_len': len(img),
    }
    if linked:
        man['link'] = {'order': linked.order, 'layout': linked.layout,
                       'tables': {c: {'at': '0x%08x' % a, 'entries': n, 'entry': e}
                                  for c, (a, n, e) in sorted(linked.tables.items())}}
        man['_map'] = linked.map
        if linked.store is not None:
            man['store'] = linked.store
            for n in linked.store_notes:
                log('storage: ' + n)
        if linked.drive_carry is not None:
            man['drive_carry'] = linked.drive_carry
        if lock is not None and drive is None and any(desc.SYM in m.imports for m in v2):
            new = store.gained(lock, linked.store)
            new = [m.doc.get('title', m.id) for m in v2 if m.id != 'core' and m.id in new]
            if new:
                man['drive_new'] = new
        if linked.knobs:
            man['knobs'] = linked.knobs
        for n in linked.knob_notes:
            log('knobs: ' + n)
        if linked.machines:
            man['machines'] = linked.machines
        for n in linked.machine_notes:
            log('machines: ' + n)
        if linked.pool_ids:
            man['pool_ids'] = linked.pool_ids
        for n in linked.pool_notes:
            log('id pools: ' + n)
        if linked.pages:
            man['pages'] = linked.pages
    if len(mods) == 1 and not v2 and (mods[0].doc.get('build') or {}).get('section3_sha256'):
        want = mods[0].doc['build'].get('section3_sha256')
        man['bundle_matches_build'] = want == sha(img)
        if want != sha(img):
            raise PatchError('the bundle does not reproduce its build\'s main OS')
        log('the main OS matches the build the bundle came from (sha256 %s)' % sha(img)[:16])
    if check_only:
        return None, man
    if version is None:
        vs = {m.doc.get('ele3_version') for m in mods} - {None}
        if not vs and dev.version_optional:
            vs = {stock.version}
        if len(vs) != 1:
            raise PatchError('give --version (%s): the mods name %s'
                             % ('%d characters' % dev.version_len
                                if dev.container in devices.SYX_FAMILIES
                                else 'up to %d characters' % dev.version_len,
                                sorted(vs) or 'no version'))
        version = vs.pop()
    try:
        formats.check_version(dev, version)
    except formats.FormatError as e:
        raise PatchError(str(e))
    t = time.time()
    stored = formats.pack_main(img, dev)
    log('packed the main OS: %d -> %d bytes (%.1f s)' % (len(img), len(stored), time.time() - t))
    try:
        outputs = formats.write(stock, stored, dev, version,
                                stored_sharc=linked.sharc_stored if linked else None)
        facts = formats.verify(outputs, stock, img, dev, version,
                               want_sharc=linked.sharc_stream if linked else None)
    except formats.FormatError as e:
        raise PatchError('the output failed verification: %s' % e)
    gap = facts['main'].get('inplace_min_gap')
    log('verified: %s; the main OS depacks to the patched image%s; flash ends %s (%d bytes spare)'
        % ('; '.join(facts['untouched']),
           ' in place (min gap %d bytes)' % gap if gap is not None else '',
           facts['flash_end'], facts['flash_headroom']))
    man['version'] = version
    man['output'] = facts
    return outputs, man


def companion(path, kind):
    """The path of a second output next to `path` (the .bin beside a .syx)."""
    root, ext = os.path.splitext(path)
    return (root if ext.lower() == '.syx' else path) + '.' + kind


def save(outputs, man, path):
    """Write the .syx at `path` (and the .bin beside it), and the manifest
    (and symbol map) next to it. -> the paths written."""
    written = []
    for kind, data in outputs.items():
        p = path if kind == 'syx' else companion(path, kind)
        tmp = p + '.part'
        with open(tmp, 'wb') as fh:
            fh.write(data)
        os.replace(tmp, p)
        written.append(p)
    man['output']['path'] = os.path.abspath(path)
    if 'bin' in outputs:
        man['output']['bin_path'] = os.path.abspath(companion(path, 'bin'))
    smap = man.pop('_map', None)
    if smap is not None:
        with open(path + '.map.json', 'w') as fh:
            json.dump({k: '0x%08x' % v for k, v in sorted(smap.items())}, fh, indent=0)
        man['map'] = os.path.basename(path) + '.map.json'
    with open(path + '.json', 'w') as fh:
        json.dump(man, fh, indent=1)
    return written


def lock_from_build(path):
    """An earlier build's OS file -> the mod-storage lockfile it carries, or None."""
    with open(path, 'rb') as fh:
        raw = fh.read()
    for dev in devices.devices():
        if not store.supports(dev.key):
            continue
        try:
            image = formats.main_image(formats.parse(raw, dev), dev)
        except Exception:                      # not this family's file
            continue
        lock = store.from_image(image)
        if lock is not None:
            return lock
    return None


def _read_store_file(path):
    try:
        with open(path, 'rb') as fh:
            raw = fh.read()
    except OSError as e:
        raise PatchError('cannot read %s: %s' % (path, e))
    if raw[:4] == container.MAGIC.to_bytes(4, 'big'):
        try:
            raw = container.parse(raw)[1]
        except elemod.ModError as e:
            raise PatchError('%s: %s' % (path, e))
    if drive_store.decode(raw) is None:
        raise PatchError('%s is not a .store or .units the Drive Loader wrote (its magic, format, size or CRC); '
                         'the loader places afresh from such a file' % path)
    return raw


def read_drive_state(path, units=None):
    """The unit's /mods/.store (as `elekloader mods get .store` writes it, or in its data container), and
    its /mods/.units when the loader keeps one (per-project layouts) -> what the +Drive keeps, its state
    (drive_store.decode), for build(drive=...). Raises PatchError."""
    raw = _read_store_file(path)
    if units:
        raw = drive_store.merge_units(raw, _read_store_file(units))
    return drive_store.decode(raw)


def read_drive_store(path, units=None):
    """read_drive_state's, as drive_store.reserve sums it up: a build given this keeps its codes, CCs, ids and slots
    off the +Drive's, and takes none of its places."""
    return drive_store.reserve(read_drive_state(path, units))


def default_lockfile(stock_path, out, converter=None):
    """The lockfile a build keeps when --lockfile is not given: DEVICE.lock.json
    (CONVERTER.lock.json for a converter's build: another unit) in the output's
    folder; None when the stock file can't be read (the build then says why)."""
    try:
        _, dev, _ = formats.load(stock_path)
    except (OSError, devices.UnknownFirmware, formats.FormatError):
        return None
    return os.path.join(os.path.dirname(os.path.abspath(out)), (converter or dev.key) + '.lock.json')


def warn_drive_new(man):
    """Say what a build without the unit's .store may cost the +Drive's mods (docs/DRIVE-CARRY.md)."""
    if man.get('drive_new'):
        print('WARNING: new project data in this build: %s. If you ran any mods from the +Drive, do not flash it: '
              'what they saved may read as empty. Build again with the unit\'s .store and .units (--drive-store, '
              '--drive-units) and the lockfile from before this build (--lockfile-from the .syx on the unit, with '
              '--lockfile naming a new file).' % ', '.join(man['drive_new']))


def main(argv=None):
    ap = argparse.ArgumentParser(prog='elekloader.patch', description=__doc__.split('\n')[0])
    ap.add_argument('--stock', required=True, help='your stock OS file (.syx, or the '
                                                   'Octatrack\'s .bin)')
    ap.add_argument('--mod', action='append', default=[], help='a .elemod (repeat for more)')
    ap.add_argument('--out', help='the .syx to write (a .bin is written beside it for devices '
                                  'that have a card file)')
    ap.add_argument('--version', help='what the unit shows as its OS version: 4 characters on '
                                      'a Digitakt, up to 10 on an Octatrack (default: the mod\'s)')
    ap.add_argument('--check', action='store_true', help='check the mods combine; write nothing')
    ap.add_argument('--lockfile', help='the mod-storage lockfile, read and written back '
                                       '(default: DEVICE.lock.json in the output\'s folder)')
    ap.add_argument('--lockfile-from', metavar='OLD', help='when the lockfile does not exist: '
                    'take it from this earlier build (.syx)')
    ap.add_argument('--drive-store', metavar='FILE', help='the unit\'s /mods/.store (elekloader mods get '
                    '.store): keep the mod data its +Drive mods saved, and their lock codes and CCs '
                    'free; "none" drops the lockfile\'s')
    ap.add_argument('--drive-units', metavar='FILE', help='with --drive-store: the unit\'s /mods/.units '
                    '(elekloader mods get .units), which holds the CCs on a loader with per-project mods')
    ap.add_argument('--converter', metavar='KEY', help='build for a converter to another product: '
                    'taktone (a Digitakt 1.53/1.54 build Taktone puts on a Digitone)')
    a = ap.parse_args(argv)
    if not a.check and not a.out:
        ap.error('--out is required (or --check)')
    if a.out and os.path.exists(a.stock) and os.path.exists(a.out) \
            and os.path.samefile(a.stock, a.out):
        ap.error('--out is the stock file')
    lockpath = a.lockfile or (default_lockfile(a.stock, a.out, a.converter) if a.out else None)
    readpath = lockpath
    if not a.lockfile and lockpath and not os.path.exists(lockpath) \
            and os.path.exists(a.out + '.lock.json'):
        readpath = a.out + '.lock.json'           # the default before DEVICE.lock.json
    lock = None
    if readpath and os.path.exists(readpath):
        if a.lockfile_from:
            print('IGNORED --lockfile-from %s: the lockfile %s exists (move it away to take the '
                  'build\'s)' % (a.lockfile_from, readpath))
        try:
            with open(readpath) as fh:
                lock = json.load(fh)
        except (OSError, ValueError) as e:
            print('REFUSED: cannot read the lockfile %s: %s' % (readpath, e))
            return 1
        if readpath != lockpath:
            print('READ the lockfile %s; it is kept as %s from now on' % (readpath, lockpath))
    elif a.lockfile_from:
        try:
            lock = lock_from_build(a.lockfile_from)
        except (OSError, elemod.ModError, formats.FormatError) as e:
            print('REFUSED: cannot take the lockfile from %s: %s' % (a.lockfile_from, e))
            return 1
        if lock is None:
            print('REFUSED: %s carries no lockfile (built without mod storage, or before '
                  'elekloader kept one in the build)' % a.lockfile_from)
            return 1
        print('READ the lockfile (layout ID %s) from %s' % (lock['id'], a.lockfile_from))
    drive = None
    if a.drive_store == 'none':
        drive = False
    elif a.drive_store:
        try:
            drive = read_drive_state(a.drive_store, a.drive_units)
        except PatchError as e:
            print('REFUSED: %s (--drive-store none builds without it)' % e)
            return 1
        held = drive_store.reserve(drive)
        print('READ the +Drive\'s .store (layout ID %s) from %s: %d lock codes, %d CCs'
              % (held['id'], a.drive_store, store.drive_codes(held), len(held['ccs'])))
    try:
        outputs, man = build(a.stock, a.mod, a.version, a.check, lock=lock, drive=drive, converter=a.converter)
    except PatchError as e:
        print('REFUSED: %s' % e)
        return 1
    if a.check:
        print('OK: the mods combine (nothing written)')
        warn_drive_new(man)
        return 0
    for p in save(outputs, man, a.out):
        print('WROTE %s' % p)
    if man.get('store') is not None:
        with open(lockpath + '.part', 'w') as fh:
            fh.write(store.dumps(man['store']))
        os.replace(lockpath + '.part', lockpath)
        print('WROTE %s (keep it for your next build)' % lockpath)
    print('  sha256 %s, version %s, %d bytes' % (man['output']['sha256'], man['version'],
                                                 man['output']['bytes']))
    if man.get('converter'):
        t = man['converter']
        print('NEXT for %s: %s (%s)' % (t['name'], t['convert'], t['url']))
    warn_drive_new(man)
    return 0


if __name__ == '__main__':
    sys.exit(main())
