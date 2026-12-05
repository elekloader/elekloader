# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""Which shop mods load from the TELOS store: each mod against a TELOS build, with the boot linker's twin.

A TELOS build (core + TELOS, flashed once) links the mods in the unit's store at every boot. A mod it
refuses shows E<n> on the MODS page only after the restart (docs/FORMAT.md, "+Drive refusal codes").
This runs that check on the computer, for every mod of a list, so the shop can say it before:

- **loads**: the mod loads from the store on its own;
- **loads-with**: it loads with other mods from the list beside it in the store (`with`), which load too;
- **needs-flashed**: it loads from the store once the build also has `flash` flashed (a mod that can't
  be a store mod itself, such as one that declares tables);
- **refused**: it does not load: the code, its name and the reason (`why`).

Each check is drive.link() (pass 1, the checks, the layout and pass 2) on a fresh copy of the build,
the file alone in /mods/active (or after its companions), as the unit's boot does.

A target is the build to check against: a built image (its .syx or main OS image; or made here from a
stock OS file and the .elemod files, link.link, nothing packed) or a `.build` descriptor alone. With
an image the stock bytes under each site are checked (code 24); a descriptor alone leaves that to the
unit. `write_build` writes a target's descriptor with the stock shadow's bytes zeroed: the addresses
stay (code 22 needs them), no stock byte does, so it can be published (the shop's telos/ folder).

    python -m elekloader.telos_ready --targets targets.json --catalog index.json --files DIR --out report
    python -m elekloader.telos_ready --builds telos/ --catalog catalog.json --files DIR --out report
"""
import argparse
import hashlib
import json
import os
import sys

from . import desc, drive, elemod, formats, link
from .elemod import ModError, version_key

LOADS, WITH, NEEDS, REFUSED = 'loads', 'loads-with', 'needs-flashed', 'refused'
STATES = (LOADS, WITH, NEEDS, REFUSED)
# a refusal another list mod can answer: a required id, an import, a table to add to
ANSWERABLE = (drive.CODE['requires'], drive.CODE['import'], drive.CODE['table'])
ROUNDS = 6                              # companions a mod may bring along, through their own needs


class Item:
    """One list file: its catalog entry's fields, its bytes and its mod."""

    def __init__(self, entry, raw):
        self.entry, self.raw = entry, raw
        self.file = entry['file']
        self.sha256 = hashlib.sha256(raw).hexdigest()
        self.mod = _load(raw, self.file)
        self.id, self.version = self.mod.id, self.mod.version
        self.device, self.os = self.mod.dev.key, self.mod.rel.version
        v2 = isinstance(self.mod, link.Mod2)
        self.requires = [r for r in (self.mod.doc.get('requires') or []) if r != 'core']
        self.tables = set(self.mod.collections) if v2 else set()
        self.exports = set(self.mod.exports) if v2 else set()

    def label(self):
        return '%s %s' % (self.id, self.version)


def _load(raw, name):
    doc = json.loads(raw.decode('utf-8'))
    if elemod.format_of(doc) == 2:
        return link.Mod2(doc, name, raw)
    return elemod.Mod(doc, name, raw)


class Target:
    """A TELOS build to check against: its descriptor, its image (None for a descriptor alone), and
    the builds with more mods flashed (`variants`, by the extra mods' ids), or a way to make them."""

    def __init__(self, d, image=None, at=None, make=None):
        self.d, self.image, self.at = d, image, at
        self.device, self.os = d['device_key'], d['os']
        self.flashed = [m['name'] for m in d['modules']]
        self.variants = {}                      # frozenset(extra 'id@version') -> Target, or None
        self.errors = {}                        # frozenset(extra 'id@version') -> why it can't be built
        self.make = make                        # make(items) -> Target (raises ModError), or None

    def build(self):
        return drive.Build(self.d, self.image, self.at)

    def label(self):
        return self.build().label()

    def with_flashed(self, items):
        """This build with `items` flashed too -> Target, or None (no way to make it, or it does not
        link: errors says why)."""
        if not items:
            return self
        k = key(items)
        if k not in self.variants:
            self.variants[k] = None
            if self.make is not None:
                try:
                    self.variants[k] = self.make(items)
                except (ModError, elemod.ModError) as e:
                    self.errors[k] = str(e)
        return self.variants[k]


def key(items):
    """A flashed set's key: frozenset('id@version')."""
    return frozenset('%s@%s' % (i.id, i.version) for i in items)


def target_from_image(image, device=None, make=None):
    """A Target from a built image's bytes (.syx, main OS image, container) or a .build descriptor."""
    b = drive.load_build(image, device)
    if b.image is None:
        return Target(b.d, make=make)
    found = desc.find(bytes(b.image))
    return Target(b.d, bytes(b.image), found[0], make)


def target_from_stock(stock_path, mod_paths):
    """Build core + TELOS (+ more) from a stock OS file as `elekloader patch` links it (nothing packed),
    -> Target whose variants are made the same way."""
    stock, dev, rel = formats.load(stock_path)
    img0 = formats.main_image(stock, dev)
    base = [elemod.load_any(p) for p in mod_paths]

    def make(extra):
        mods = base + [i.mod for i in extra]
        img = link.link(mods, img0).image
        found = desc.find(img)
        if not found:
            raise ModError('the build has no build descriptor')
        return Target(desc.decode(img, found[0]), bytes(img), found[0], make if not extra else None)
    t = make([])
    t.make = make
    return t


def shareable(d):
    """A descriptor's bytes with the stock shadow's bytes zeroed (its addresses and lengths kept)."""
    d = dict(d, shadow=[(a, bytes(len(b))) for a, b in d.get('shadow') or []])
    return desc.encode(d)


def build_name(t, extra=()):
    return '%s-%s%s.build' % (t.device, t.os, ''.join('+' + x for x in sorted(extra)))


def write_build(t, folder, extra=()):
    """Write t's shareable descriptor as <device>-<os>[+<flashed id>...].build -> its path."""
    os.makedirs(folder, exist_ok=True)
    p = os.path.join(folder, build_name(t, extra))
    with open(p, 'wb') as fh:
        fh.write(shareable(t.d))
    return p


def targets_from_builds(folder):
    """The targets a folder of .build files names: <device>-<os>.build each, and each
    <device>-<os>+<id>@<version>[+...].build as that target's variant with those mods flashed."""
    out, more = {}, []
    for f in sorted(os.listdir(folder)):
        if not f.endswith('.build'):
            continue
        with open(os.path.join(folder, f), 'rb') as fh:
            raw = fh.read()
        b = drive.load_build(raw)
        t = Target(b.d)
        parts = f[:-len('.build')].split('+')
        if len(parts) == 1:
            out[(t.device, t.os)] = t
        else:
            more.append((frozenset(parts[1:]), t))
    for k, v in more:
        base = out.get((v.device, v.os))
        if base is not None:
            base.variants[k] = v
    return out


def _check(t, items):
    files = [(i.file, i.raw) for i in items]
    # pass 2 reads stock bytes for a mod's stock parts: with a descriptor alone, the checks and the layout
    return (drive.link if t.image is not None else drive.check)(t.build(), files)


def _provider(c, pool, have, it):
    """The list mod that answers a refusal (a required id, an import, a table), not one in `have`."""
    code, what = c.code, c.detail
    if code == drive.CODE['requires']:
        ok = lambda p: p.id == what
    elif code == drive.CODE['import']:
        ok = lambda p: what in p.exports
    elif code == drive.CODE['table']:
        ok = lambda p: what in p.tables
    else:
        return None
    got = [p for p in pool if ok(p) and p.id not in have and p.id != it.id]
    if not got:
        return None
    named = [p for p in got if p.id in it.requires]             # one the mod names first
    return max(named or got, key=lambda p: version_key(p.version))


def _needs(it, pool, seen=None):
    """`it` and the list mods it requires, theirs first (the newest of each id) -> [Item]."""
    seen = set() if seen is None else seen
    seen.add(it.id)
    out = []
    for r in it.requires:
        got = [p for p in pool if p.id == r]
        if got and r not in seen:
            out += _needs(max(got, key=lambda p: version_key(p.version)), pool, seen)
    return out + [it]


def verdict(t, it, pool):
    """Whether `it` loads from t's store (_verdict), and for a refusal, when t can make builds,
    whether it links flashed in t's build: 'flashed' None (it does) or why not (then the store's
    refusal is the core's or the build's, not TELOS's)."""
    v = _verdict(t, it, pool)
    if v['state'] == REFUSED and t.make is not None:
        k = key(_needs(it, pool))
        t.with_flashed(_needs(it, pool))
        v['flashed'] = t.errors.get(k)
    return v


def _verdict(t, it, pool):
    """Whether `it` loads from t's store -> {'state', and 'code', 'name', 'why' for a refusal,
    'with' (store companions), 'flash' (mods to flash), 'checked': whether a flashed build was
    checked (False: inferred, no build with them flashed at hand)}."""
    r = _check(t, [it]).choices[0]
    if r.state == drive.LOADED:
        return {'state': LOADS}
    first = {'state': REFUSED, 'code': r.code, 'name': drive.CODES[r.code][0], 'why': r.why()}
    if r.code not in ANSWERABLE:
        return first
    store, flash = [], []                       # companions: in the store, flashed
    for _ in range(ROUNDS):
        b = t.with_flashed(flash)
        if b is None:
            k = key(flash)
            if k in t.errors:
                return dict(first, why=first['why'] + '; with %s flashed the build does not link: %s'
                            % (', '.join(i.label() for i in flash), t.errors[k]))
            return dict(first, state=NEEDS, flash=[i.label() for i in flash], **{'with': [i.id for i in store]},
                        checked=False)
        res = _check(b, store + [it]).choices
        bad = next((c for c in res if c.state != drive.LOADED), None)
        if bad is None:
            if flash:
                return {'state': NEEDS, 'flash': [i.label() for i in flash], 'with': [i.id for i in store], 'checked': True,
                        'flashed_as': sorted(key(flash))}
            return {'state': WITH, 'with': [i.id for i in store]}
        i = res.index(bad)
        if i < len(store):                      # a companion that can't be a store mod: flash it, and
            for x in _needs(store.pop(i), pool):   # the mods it requires, which a flashed build needs too
                if x.id not in {y.id for y in flash}:
                    flash.append(x)
                    store = [y for y in store if y.id != x.id]
            continue
        p = _provider(bad, pool, {x.id for x in store + flash}, it)
        if p is None:
            out = {'state': REFUSED, 'code': bad.code, 'name': drive.CODES[bad.code][0], 'why': bad.why()}
            if store or flash:
                out['with'] = [x.id for x in store]
                out['flash'] = [x.label() for x in flash]
            return out
        store.insert(0, p)
    return first


def items_from(catalog, folder):
    """The list's mod files found in `folder` (any depth) by sha256 -> ([Item], [missing entries]).
    `catalog`: shop/index.json (a list) or catalog.json ({'items': [...]}, cores left out)."""
    entries = catalog['items'] if isinstance(catalog, dict) else catalog
    entries = [e for e in entries if e.get('kind', 'mod') != 'core' and e.get('available', True)]
    # a catalog.json item pinned at a commit names its file by its path alone
    entries = [e if 'file' in e else dict(e, file=e['path'].rsplit('/', 1)[-1]) for e in entries]
    have = {}
    for root, _dirs, files in os.walk(folder):
        for f in sorted(files):
            p = os.path.join(root, f)
            with open(p, 'rb') as fh:
                raw = fh.read()
            have.setdefault(hashlib.sha256(raw).hexdigest(), raw)
    out, missing = [], []
    for e in entries:
        raw = have.get(e['sha256'])
        if raw is None:
            missing.append(e)
            continue
        out.append(Item(e, raw))
    return out, missing


def report(targets, items):
    """Every item against the target for its device and OS -> [{'device', 'os', 'build', 'items': [...]}]."""
    out = []
    for (dev, os_), t in sorted(targets.items()):
        pool = [i for i in items if i.device == dev and i.os == os_]
        rows = []
        for it in pool:
            v = verdict(t, it, pool)
            rows.append(dict({'id': it.id, 'version': it.version, 'file': it.file, 'sha256': it.sha256,
                              'title': it.entry.get('title') or it.mod.doc.get('title', it.id)}, **v))
        out.append({'device': dev, 'os': os_, 'build': t.label(), 'flashed': t.flashed,
                    'image': t.image is not None, 'items': rows})
    return out


def used_variants(rep):
    """The flashed sets the report's checked needs-flashed rows used: {(device, os): {frozenset}}."""
    out = {}
    for g in rep:
        for r in g['items']:
            if r['state'] == NEEDS and r.get('checked'):
                out.setdefault((g['device'], g['os']), set()).add(frozenset(r['flashed_as']))
    return out


def card(v):
    """A verdict as the shop shows it: (tag, sentence)."""
    s = v['state']
    if s == LOADS:
        return 'TELOS-ready', 'Loads from the TELOS store on its own.'
    if s == WITH:
        return 'TELOS-ready', 'Loads from the TELOS store with %s beside it.' % ', '.join(v['with'])
    if s == NEEDS:
        if not v.get('checked'):
            return 'TELOS + flash', ('Needs %s flashed in your build; whether it then loads from the TELOS store '
                                     'was not checked.' % ', '.join(v['flash']))
        return 'TELOS + flash', 'Loads from the TELOS store once %s is flashed in your build.' % ', '.join(v['flash'])
    return 'Flash only', 'The TELOS store refuses it (E%d, %s): %s.' % (v['code'], v['name'], v['why'])


def markdown(rep):
    lines = ['# TELOS-ready: the shop\'s mods against each TELOS build', '']
    lines += ['| Device | OS | Build | Mods | Load | Load with | Need flashed | Refused |',
              '|---|---|---|---|---|---|---|---|']
    for g in rep:
        n = {s: sum(1 for r in g['items'] if r['state'] == s) for s in STATES}
        lines.append('| %s | %s | %s | %d | %d | %d | %d | %d |' % (
            g['device'], g['os'], ' + '.join(g['flashed']), len(g['items']), n[LOADS], n[WITH], n[NEEDS], n[REFUSED]))
    for g in rep:
        lines += ['', '## %s %s' % (g['device'], g['os']), '', 'Build: %s (%s)%s' % (
            g['build'], ' + '.join(g['flashed']), '' if g['image'] else '; descriptor only: the stock bytes under '
            'sites are not checked'), '']
        if not g['items']:
            lines.append('No mods for it in the list.')
            continue
        lines += ['| Mod | State | Detail |', '|---|---|---|']
        for r in sorted(g['items'], key=lambda r: (STATES.index(r['state']), r['id'])):
            if r['state'] == REFUSED:
                d = 'E%d %s: %s' % (r['code'], r['name'], r['why'])
                if r.get('flash') or r.get('with'):
                    d += ' (with %s)' % ', '.join(['%s flashed' % x for x in r.get('flash', [])] + r.get('with', []))
                if r.get('flashed'):
                    d += '. Flashed, it does not link either: ' + ' '.join(r['flashed'].split())
                elif 'flashed' in r:
                    d += '. Flashed, it links'
            elif r['state'] == NEEDS:
                d = 'flash %s%s%s' % (', '.join(r['flash']), '; with ' + ', '.join(r['with']) if r['with'] else '',
                                      '' if r.get('checked') else ' (not checked: no build with it flashed)')
            elif r['state'] == WITH:
                d = 'with ' + ', '.join(r['with'])
            else:
                d = ''
            lines.append('| %s %s | %s | %s |' % (r['id'], r['version'], r['state'], d.replace('|', '/')))
    return '\n'.join(lines) + '\n'


def annotate(entries, folder, files):
    """build_web: each shop entry for which `folder` has its device and OS's TELOS build gets 'telos'
    ({'state', 'tag', 'note', ...verdict}). `files`: {sha256: bytes} of the shop's files."""
    targets = targets_from_builds(folder)
    items = []
    for e in entries:
        raw = files.get(e.get('sha256'))
        if raw is not None and e.get('available'):
            try:
                items.append(Item(e, raw))
            except (ModError, ValueError):
                pass
    by = {}
    for g in report(targets, items):
        for r in g['items']:
            by[r['sha256']] = r
    for e in entries:
        v = by.get(e.get('sha256'))
        if v is not None:
            tag, note = card(v)
            e['telos'] = dict({k: v[k] for k in ('state', 'code', 'name', 'why', 'with', 'flash', 'checked', 'flashed') if k in v},
                              tag=tag, note=note)
    return entries


def main(argv=None):
    ap = argparse.ArgumentParser(prog='python -m elekloader.telos_ready',
                                 description='Which mods of a list load from the TELOS store, per device and OS.')
    ap.add_argument('--targets', help='a JSON list of the TELOS builds: {"stock": OS file, "mods": [core, telos, '
                    '...]} (linked here) or {"image": a built .syx/.bin/.build, "device": key}')
    ap.add_argument('--builds', help='a folder of .build descriptors (<device>-<os>.build, '
                    '<device>-<os>+<id>@<version>.build with that mod flashed too)')
    ap.add_argument('--catalog', required=True, help="the shop's index.json or catalog.json")
    ap.add_argument('--files', required=True, help='where the list\'s files are (found by sha256)')
    ap.add_argument('--out', required=True, help='the report: OUT.json and OUT.md')
    ap.add_argument('--write-builds', metavar='DIR', help='write each target\'s shareable descriptor (stock '
                    'shadow zeroed) and the flashed variants the report used, for --builds')
    a = ap.parse_args(argv)
    targets = {}
    if a.targets:
        base = os.path.dirname(os.path.abspath(a.targets))
        with open(a.targets) as fh:
            for x in json.load(fh):
                p = lambda s: os.path.join(base, s)
                t = target_from_stock(p(x['stock']), [p(m) for m in x['mods']]) if 'stock' in x \
                    else target_from_image(p(x['image']), x.get('device'))
                targets[(t.device, t.os)] = t
    if a.builds:
        targets.update(targets_from_builds(a.builds))
    if not targets:
        ap.error('give --targets or --builds')
    with open(a.catalog) as fh:
        cat = json.load(fh)
    items, missing = items_from(cat, a.files)
    for e in missing:
        print('WARNING: %s (%s) is not in %s' % (e['file'], e['sha256'][:12], a.files))
    rep = report(targets, items)
    with open(a.out + '.json', 'w') as fh:
        json.dump(rep, fh, indent=1)
    with open(a.out + '.md', 'w', encoding='utf-8') as fh:
        fh.write(markdown(rep))
    for g in rep:
        n = {s: sum(1 for r in g['items'] if r['state'] == s) for s in STATES}
        print('%-14s %-6s %3d mods: %s' % (g['device'], g['os'], len(g['items']),
                                           ', '.join('%d %s' % (n[s], s) for s in STATES)))
    if a.write_builds:
        used = used_variants(rep)
        for k, t in sorted(targets.items()):
            print('WROTE %s' % write_build(t, a.write_builds))
            for extra in sorted(used.get(k, ()), key=sorted):
                v = t.variants.get(extra)
                if v is not None:
                    print('WROTE %s' % write_build(v, a.write_builds, extra))
    return 0


if __name__ == '__main__':
    sys.exit(main())
