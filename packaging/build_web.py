#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Assemble the web patcher (web/) into a static site, for GitHub Pages.

    python packaging/build_web.py --pyodide-url          # the pinned Pyodide's URL
    python packaging/build_web.py --pyodide pyodide-core-314.0.7.tar.bz2 \\
        --core core-2.1.elemod [core-dn1-2.0a.elemod ...] \\
        [--catalog catalog.json --catalog-dir build/shop] --out build/site
    python packaging/build_web.py --catalog-list catalog.json [--thumbs]   # what to download

The site holds:
  - the page (--web, by default site/ of the shop's repository beside its
    list: the page's files and devices/, the front page's pictures of the
    devices), with web/'s worker and Python bridge;
  - elekloader.zip: the elekloader package exactly as the commit has it
    (`git archive HEAD elekloader`: committed files only, nothing changed),
    zipped the same way every time, so its sha256 follows from the commit:
    the same code a release of that commit carries;
  - core/: the core mods given (the release's), and the cores the catalog
    lists, with core/index.json;
  - shop/: the mod shop: each mod catalog.json lists, taken from its
    author's release or from their repository at a commit (the workflow
    downloads them into --catalog-dir), checked against the sha256 the
    catalog pins, and listed in shop/index.json with what its file says
    about it. A mod goes in only under a licence that allows passing it on
    (SHOP_LICENCES); one whose file is not there (a draft release) is listed
    as not available. An item's thumbnail ("thumb", pinned on its own and
    downloaded to --catalog-dir's thumbs/<sha256>.png) is checked again
    (packaging/thumbs.py) and goes in as shop/thumbs/<sha256>.png, the
    canonical 1-bit PNG; one that is not there or fails is left out, and
    --no-thumbs leaves them all out (the maintainers' switch); shop/bounties.json is the community's to-do list for
    the core, made from those files and the cores (elekloader.sdk.bounties,
    grouped by distance: the site has no stock file), and from the upstream
    lists (--upstream, by default web/upstream/*.json: the stock code
    octabam's newer modules hook, which the shop's files do not);
  - engine/<hash>/: the TypeScript engine the page's TELOS mods view (telos.js)
    loads (js/tools/build.ts's output; it needs Node);
  - devices.json: the devices the engine knows, for the page before it loads;
  - shop/claims.json: the leaderboard, the to-do list's entries claimed by
    merged pull requests (--prs: gh pr list --state merged --json ...);
  - pyodide/: the pinned Pyodide's runtime, five files from its core
    tarball, which is checked against its sha256 first;
  - LICENSE.txt, NOTICE.txt, pyodide/NOTICE.txt, and build.json (what went in).

index.html names app.js and style.css with the site's version (?v=, a hash of
every other file), and the page and its worker pass it on to every file they
load, so a browser's cache never mixes two deploys.

Everything the page loads is in the site: it fetches nothing from anywhere
else. No firmware goes in. The stock OS file is only ever read in the
user's browser, each core is checked to be a core mod, and each of the
shop's files to be the one the catalog names.
"""
import argparse
import datetime
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import thumbs  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

from elekloader import devices, elemod, link  # noqa: E402
from elekloader.sdk import bounties  # noqa: E402

PYODIDE_VERSION = '314.0.7'
PYODIDE_SHA256 = '2abdcc2e35208af406e07724cffa85bc582ced97e9028383ecf5462541393f95'
PYODIDE_URL = ('https://github.com/pyodide/pyodide/releases/download/%s/pyodide-core-%s.tar.bz2'
               % (PYODIDE_VERSION, PYODIDE_VERSION))
# what the page needs: the loader, the runtime, the standard library, the lock file
PYODIDE_FILES = ('pyodide.mjs', 'pyodide.asm.mjs', 'pyodide.asm.wasm', 'python_stdlib.zip',
                 'pyodide-lock.json')
# The page: what a visitor sees. It is the shop's, kept in the shop's repository (elekloader/shop's site/), and read
# from one folder: --web, or $ELEKLOADER_WEB, else site/ beside the shop's list (docs/WEB.md, "Where the page is").
PAGE_FILES = ('index.html', 'style.css', 'app.js', 'splash.js', 'gif.js', 'telos.js')
# The engine's side of the page, always this repository's web/: the worker that runs Pyodide and its Python layer
# change with the package, not with the page.
ENGINE_FILES = ('worker.js', 'bridge.py')
# licences under which the site may pass a mod on (SPDX identifiers)
SHOP_LICENCES = {'GPL-2.0', 'GPL-2.0-only', 'GPL-2.0-or-later', 'GPL-3.0', 'GPL-3.0-only',
                 'GPL-3.0-or-later', 'LGPL-2.1-or-later', 'LGPL-3.0-or-later', 'MIT',
                 'BSD-2-Clause', 'BSD-3-Clause', 'Apache-2.0', 'MPL-2.0', 'ISC', '0BSD',
                 'CC0-1.0', 'Unlicense'}
PAGES_FILE_MAX = 100 << 20           # GitHub Pages: 100 MB a file, 1 GB a site
PAGES_SITE_MAX = 1 << 30

PYODIDE_NOTICE = """\
The build engine of this page is Pyodide %(v)s: CPython compiled to
WebAssembly, served from this site (these files are unchanged from
pyodide-core-%(v)s.tar.bz2, sha256 %(sha)s).

Pyodide: Mozilla Public License 2.0.
  Source: https://github.com/pyodide/pyodide/tree/%(v)s
  Licence: https://github.com/pyodide/pyodide/blob/%(v)s/LICENSE
CPython and its standard library (python_stdlib.zip, and the interpreter
in pyodide.asm.wasm): Python Software Foundation License Version 2.
  https://docs.python.org/3/license.html
The other libraries built into pyodide.asm.wasm (such as zlib, libffi
and the Emscripten runtime) are under their own permissive licences,
listed with Pyodide's source.
"""


def sha(b):
    return hashlib.sha256(b).hexdigest()


def git(*args):
    return subprocess.run(['git', '-C', ROOT] + list(args), check=True,
                          stdout=subprocess.PIPE).stdout


def package_zip():
    """The elekloader package as HEAD has it, zipped reproducibly: the blobs as
    committed (no line-ending conversion), sorted, one fixed date, made "on
    Unix" whatever the OS, stored uncompressed (so no zlib version changes a
    byte). -> (bytes, names)."""
    tar = tarfile.open(fileobj=io.BytesIO(
        git('-c', 'core.autocrlf=false', 'archive', '--format=tar', 'HEAD', 'elekloader')))
    files = sorted((m.name, tar.extractfile(m).read()) for m in tar.getmembers() if m.isfile())
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_STORED) as z:
        for name, data in files:
            info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            info.external_attr = 0o644 << 16
            info.create_system = 3          # zipfile writes the running OS's (0 on Windows)
            z.writestr(info, data)
    return out.getvalue(), [n for n, _ in files]


def catalog_path(path=None):
    """The shop's list: `path` if given, else $ELEKLOADER_CATALOG, else build/shop-list/catalog.json: the
    catalog.json of a clone of the shop's repository (elekloader/shop, or the variable SHOP_REPO's), where the
    workflows clone it (docs/WEB.md, "Where the list is")."""
    return path or os.environ.get('ELEKLOADER_CATALOG') or os.path.join(ROOT, 'build', 'shop-list', 'catalog.json')


def sections_path(catalog=None):
    """sections.json, beside the list (catalog_path)."""
    return os.path.join(os.path.dirname(os.path.abspath(catalog_path(catalog))), 'sections.json')


def sections(items, path=None):
    """sections.json, checked: the shop's own sections, each a page of whole repositories' mods (app.js).
    -> [{id, title, nav, blurb, tools: [{href, title}], packs: [{repo, title, blurb}]}]. A repository in no section stays on the
    Mod Shop's shelves; one in the list that the shop does not carry (yet) is kept, and named."""
    path = path or sections_path()
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as fh:
        doc = json.load(fh)
    out, ids, repos, tools_seen = [], set(), set(), set()
    have = {e['repo'] for e in items}
    for s in doc.get('sections', []):
        if not re.match(r'^[a-z][a-z0-9-]*$', s.get('id', '')) or s['id'] in ids:
            sys.exit('sections.json: a section id is lowercase letters, digits and -, each once: %r'
                     % s.get('id'))
        if s['id'] in ('library', 'build', 'make', 'splash', 'submit', 'contribute'):
            sys.exit('sections.json: %s is one of the page\'s views' % s['id'])
        ids.add(s['id'])
        if not s.get('title') or not s.get('packs'):
            sys.exit('sections.json: section %s needs a title and packs' % s['id'])
        packs = []
        for p in s['packs']:
            r = p.get('repo', '')
            if not re.match(r'^[\w.-]+/[\w.-]+$', r) or r in repos:
                sys.exit('sections.json: %s: a pack is one owner/name repository, in one section: %r'
                         % (s['id'], r))
            repos.add(r)
            if r not in have:
                print('sections.json: %s: the shop carries nothing from %s yet' % (s['id'], r))
            packs.append({'repo': r, 'title': p.get('title') or r.split('/')[1], 'blurb': p.get('blurb', '')})
        tools = []
        for t in s.get('tools', []):
            if not re.match(r'^#[a-z][a-z0-9/-]*$', t.get('href', '')) or not t.get('title'):
                sys.exit('sections.json: %s: a tool is a #view of the page and a title: %r' % (s['id'], t))
            if t['href'] in tools_seen:
                sys.exit('sections.json: %s is a tool of two sections' % t['href'])
            tools_seen.add(t['href'])
            tools.append({'href': t['href'], 'title': t['title']})
        out.append({'id': s['id'], 'title': s['title'], 'nav': s.get('nav') or s['title'],
                    'blurb': s.get('blurb', ''), 'tools': tools, 'packs': packs})
    return out


def optional(items, path):
    """optional.json, checked: mods the shop carries but shows only to someone who ticks their group (app.js).
    -> [{id, label, blurb, repos, files}]: a group's mods are its repositories' (owner/name) and its other files
    (file names in the list). A name the shop does not carry (yet) is kept, and named."""
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as fh:
        doc = json.load(fh)
    out, ids = [], set()
    repos_have, files_have = {e['repo'] for e in items}, {e['file'] for e in items}
    for g in doc.get('groups', []):
        if not re.match(r'^[a-z][a-z0-9-]*$', g.get('id', '')) or g['id'] in ids:
            sys.exit('optional.json: a group id is lowercase letters, digits and -, each once: %r' % g.get('id'))
        ids.add(g['id'])
        if not g.get('label') or not (g.get('repos') or g.get('files')):
            sys.exit('optional.json: group %s needs a label, and repos or files' % g['id'])
        for r in g.get('repos', []):
            if not re.match(r'^[\w.-]+/[\w.-]+$', r):
                sys.exit('optional.json: %s: a repository is owner/name: %r' % (g['id'], r))
            if r not in repos_have:
                print('optional.json: %s: the shop carries nothing from %s yet' % (g['id'], r))
        for f in g.get('files', []):
            if f not in files_have:
                print('optional.json: %s: the shop does not carry %s yet' % (g['id'], f))
        out.append({'id': g['id'], 'label': g['label'], 'blurb': g.get('blurb', ''),
                    'repos': list(g.get('repos', [])), 'files': list(g.get('files', []))})
    return out


def pyodide_files(tarball):
    with open(tarball, 'rb') as fh:
        raw = fh.read()
    if sha(raw) != PYODIDE_SHA256:
        sys.exit('%s: sha256 %s, not the pinned pyodide-core-%s (%s)'
                 % (tarball, sha(raw), PYODIDE_VERSION, PYODIDE_SHA256))
    out = {}
    with tarfile.open(fileobj=io.BytesIO(raw), mode='r:bz2') as tar:
        for m in tar.getmembers():
            name = m.name.split('/', 1)[-1]
            if m.isfile() and name in PYODIDE_FILES:
                out[name] = tar.extractfile(m).read()
    missing = set(PYODIDE_FILES) - set(out)
    if missing:
        sys.exit('%s lacks %s' % (tarball, ', '.join(sorted(missing))))
    return out


def cores(paths):
    out = []
    for p in sorted(paths, key=os.path.basename):
        m = elemod.load_any(p)
        if m.id != 'core' or not isinstance(m, link.Mod2):
            sys.exit('%s is not a core mod (id %r)' % (p, m.id))
        with open(p, 'rb') as fh:
            raw = fh.read()
        out.append(({'file': os.path.basename(p), 'sha256': sha(raw), 'id': m.id,
                     'version': m.version, 'device': m.dev.key, 'os': m.rel.version}, raw))
    return out


def read_catalog(path):
    """The catalog's items. Each names its file one of two ways: an asset of a
    GitHub release (`tag`, `file`), or a file in the repository at a commit
    (`commit`, `path`), whose `file` is then the path's last part."""
    with open(path, encoding='utf-8') as fh:
        doc = json.load(fh)
    names = set()
    for it in doc['items']:
        at = 'commit' in it
        for k in ('repo', 'sha256', 'device') + (('commit', 'path') if at else ('tag', 'file')):
            if not it.get(k):
                sys.exit('%s: an item has no "%s"' % (path, k))
        if at:
            if 'file' in it or 'tag' in it:
                sys.exit("%s: %s: a commit's file is named by its path alone" % (path, it['path']))
            if (not re.fullmatch('[0-9a-f]{40}', it['commit'])
                    or not re.fullmatch(r'[\w.-]+(/[\w.-]+)*', it['path']) or '..' in it['path'].split('/')):
                sys.exit('%s: %s at %s: the whole commit id, and a plain path in the repository'
                         % (path, it['path'], it['commit']))
            it['file'] = it['path'].rsplit('/', 1)[-1]
        if it['file'] in names:              # they are all downloaded into one folder
            sys.exit('%s: two items named %s' % (path, it['file']))
        names.add(it['file'])
        th = it.get('thumb')
        if th is not None:                   # a thumbnail: pinned like a file, on its own
            pin = ('commit', 'path') if 'commit' in th else ('tag', 'file')
            if (not isinstance(th, dict) or set(th) != set(pin) | {'sha256'} or not re.fullmatch('[0-9a-f]{64}', th['sha256'])
                    or ('commit' in th and (not re.fullmatch('[0-9a-f]{40}', th['commit'])
                                            or not re.fullmatch(r'[\w.-]+(/[\w.-]+)*\.png', th['path'])
                                            or '..' in th['path'].split('/')))
                    or ('tag' in th and not re.fullmatch(r'[\w.-]+\.png', th['file']))):
                sys.exit('%s: %s: "thumb" is {"tag", "file"} or {"commit", "path"}, and "sha256": a .png'
                         % (path, it['file']))
    return doc['items']


def thumb_list(items):
    """The thumbnails to download, once each: (how, repo, ref, path, sha256)."""
    out = {}
    for it in items:
        th = it.get('thumb')
        if th:
            out[th['sha256']] = (('thumb-commit', it['repo'], th['commit'], th['path']) if 'commit' in th
                                 else ('thumb-release', it['repo'], th['tag'], th['file'])) + (th['sha256'],)
    return sorted(out.values(), key=lambda t: t[-1])


def thumb(it, folder):
    """An item's thumbnail from `folder`/thumbs, checked. -> the canonical PNG, or None (with a warning)."""
    th = it.get('thumb')
    if not th:
        return None
    p = os.path.join(folder or '', 'thumbs', th['sha256'] + '.png')
    if not folder or not os.path.exists(p):
        print('WARNING: the thumbnail of %s (%s) is not there: its card keeps its drawn cover' % (it['file'], source(it)))
        return None
    with open(p, 'rb') as fh:
        raw = fh.read()
    r = thumbs.check(raw)
    if r['sha256'] != th['sha256'] or not r['ok']:
        print('WARNING: the thumbnail of %s is left out: %s' % (it['file'], r.get('reason') or
                                                                'sha256 %s, not the one the catalog names' % r['sha256']))
        return None
    return thumbs.canonical_png(r['bits'])


def source(it):
    """Where a catalog item's file comes from, in a few words."""
    return it['repo'] + ' ' + (it['commit'][:7] if it.get('commit') else it['tag'])


def shop(path, folder, with_thumbs=True):
    """The catalog's items, from `folder`. -> (cores [(entry, bytes)],
    shop [(entry, bytes or None)], thumbnails {site name: canonical PNG})."""
    cs, out, pictures = [], [], {}
    for it in read_catalog(path):
        f = it['file']
        base = {'file': f, 'sha256': it['sha256'], 'device': it['device'], 'repo': it['repo'],
                'tag': it.get('tag'), 'commit': it.get('commit'),
                'homepage': 'https://github.com/' + it['repo'],
                'release_url': ('https://github.com/%s/blob/%s/%s' % (it['repo'], it['commit'], it['path'])
                                if 'commit' in it else
                                'https://github.com/%s/releases/tag/%s' % (it['repo'], it['tag'])),
                'summary': it.get('summary', ''), 'needs_core': it.get('needs_core'),
                'converter': it.get('converter'), 'badge': it.get('badge'),
                'on_unit': it.get('on_unit', '')}
        png = thumb(it, folder) if with_thumbs else None
        if png:
            base['thumb'] = 'thumbs/%s.png' % it['thumb']['sha256']
            pictures[base['thumb']] = png
        p = os.path.join(folder, f) if folder else ''
        if not p or not os.path.exists(p):
            print('WARNING: %s (%s) is not there: the shop lists it as not available'
                  % (f, source(it)))
            if it.get('kind') != 'core':
                out.append((dict(base, available=False, title=it.get('title', f),
                                 version=it.get('version', '')), None))
            continue
        with open(p, 'rb') as fh:
            raw = fh.read()
        if sha(raw) != it['sha256']:
            sys.exit('%s: sha256 %s, not the %s the catalog names' % (f, sha(raw), it['sha256']))
        m = elemod.load_any(p)
        if m.dev.key != it['device']:
            sys.exit("%s is made for %s, not the catalog's %s" % (f, m.dev.key, it['device']))
        lic = m.doc.get('license') or it.get('license')
        if lic not in SHOP_LICENCES:
            sys.exit('%s: licence %r is not one the site may pass a mod on under (%s)'
                     % (f, lic, ', '.join(sorted(SHOP_LICENCES))))
        if it.get('kind') == 'core':
            if m.id != 'core' or not isinstance(m, link.Mod2):
                sys.exit('%s is listed as a core but is %r' % (f, m.id))
            cs.append(({'file': f, 'sha256': it['sha256'], 'id': m.id, 'version': m.version,
                        'device': m.dev.key, 'os': m.rel.version,
                        'from': source(it)}, raw))
            continue
        v2 = isinstance(m, link.Mod2)
        out.append((dict(base, available=True, id=m.id, version=m.version,
                         title=m.doc.get('title', m.id), description=m.doc.get('description', ''),
                         category=m.doc.get('category', ''), author=m.doc.get('author', ''),
                         license=lic, license_from='mod' if m.doc.get('license') else 'catalog',
                         device_name=m.dev.name, os=m.rel.version, format=2 if v2 else 1,
                         requires=list(m.requires), conflicts=list(m.conflicts),
                         ram=(m.size('.run') + m.size('.bss')) if v2 else 0,
                         fast=m.size('.fast') if v2 else 0, sites=len(m.sites),
                         converter=m.converter,
                         badge=('Taktone only \u00b7 uses CPU 2'
                                if m.converter == 'taktone' and 'cpu2' in m.names else it.get('badge')),
                         footprint=footprint(m)), raw))
    return cs, out, pictures


def footprint(m):
    """What a mod's file holds that no other mod in one build may share, by the
    link check's rules that need no stock file (link.check, elemod.common_checks):
    the bytes it patches or claims, the names it claims, the symbols it exports,
    the tables it declares, its memory regions, the mods it names as conflicts, and its format (a whole
    build combines with no separate mod). The page greys out a shop card whose
    file cannot go in the build with what is ticked (app.js, clash)."""
    v2 = isinstance(m, link.Mod2)
    spans = [[s['addr'], s['addr'] + s['len']] for s in m.sites]
    literals = {str(s['addr']): sha(s['new']) for s in m.sites
                if s['kind'] == 'data' and not s['relocs']}
    if v2:
        spans += [[a, b] for c in m.contribute for a, b in c['claims']]
    return {'format': 2 if v2 else 1, 'conflicts': list(m.conflicts), 'names': list(m.names),
            'exports': sorted(m.exports) if v2 else [], 'tables': sorted(m.collections) if v2 else [],
            'spans': sorted(spans), **({'literals': literals} if literals else {}),
            'regions': sorted([g['lo'], g['hi']] for g in m.regions)}


def clash(a, b):
    """Why two footprints can never go in one build, or '': app.js's clash(), which the page greys cards by
    (packaging/submit_mod.py reports the same to a mod's author)."""
    meets = lambda p, q: any(lo < h and l < hi for lo, hi in p for l, h in q)
    both = lambda p, q: next((x for x in p if x in q), None)
    if a['format'] != b['format']:
        return 'a whole build combines with no separate mod'
    if a.get('id') in b['conflicts'] or b.get('id') in a['conflicts']:
        return 'one names the other as incompatible'
    def shared(lo, hi, l, h):
        digest = a.get('literals', {}).get(str(lo))
        return lo == l and hi == h and digest and digest == b.get('literals', {}).get(str(l))
    if any(lo < h and l < hi and not shared(lo, hi, l, h)
           for lo, hi in a['spans'] for l, h in b['spans']):
        return 'both patch the same place in the firmware'
    for key, say in (('names', 'both claim %s'), ('exports', 'both export %s'), ('tables', 'both declare the table %s')):
        x = both(a[key], b[key])
        if x is not None:
            return say % x
    if meets(a['regions'], b['regions']):
        return 'both use the same memory'
    return ''


def device_list():
    """-> devices.json: each device the engine knows, as bridge.info lists them (key, name, releases, and its
    converters as the bridge's `converters` gives them), so the page shows them all, and what a converter's unit
    needs, before the engine has loaded."""
    return [{'key': d.key, 'name': d.name, 'releases': sorted(d.releases),
             'converters': [{'key': c.key, 'name': c.name, 'oses': sorted(c.spans), 'convert': c.convert,
                             'recovery': c.recovery, 'url': c.url, 'notes': c.notes}
                            for c in d.converters.values()]}
            for d in devices.devices()]


def stamp(html, token, engine='engine'):
    """index.html with its script and stylesheet named as app.js?v=TOKEN and style.css?v=TOKEN: a deploy
    changes the names, so a browser never runs one deploy's page with another's files from its cache (app.js
    and worker.js pass the same ?v= on to every file they load). It also names the engine's folder
    (engine/<sha256 of its files>/), for the TELOS view (telos.js), so its files never mix either."""
    out = html
    for a in ('src="app.js"', 'href="style.css"', '<meta name="engine" content="engine">'):
        if out.count(a) != 1:
            sys.exit('index.html: expected one %s' % a)
    for a in ('src="app.js"', 'href="style.css"'):
        out = out.replace(a, a[:-1] + '?v=%s"' % token)
    return out.replace('<meta name="engine" content="engine">', '<meta name="engine" content="%s">' % engine)


def engine_files():
    """The TypeScript engine as the TELOS view loads it: js/tools/build.ts's output (Node's own type
    stripping). -> (its folder's name, {path in it: bytes})."""
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(['node', os.path.join(ROOT, 'js', 'tools', 'build.ts'), tmp], check=True,
                       stdout=subprocess.DEVNULL)
        files = {}
        for d, _dirs, names in os.walk(tmp):
            for n in names:
                p = os.path.join(d, n)
                with open(p, 'rb') as fh:
                    files[os.path.relpath(p, tmp).replace(os.sep, '/')] = fh.read()
    h = sha(''.join('%s %s\n' % (n, sha(b)) for n, b in sorted(files.items())).encode())[:12]
    return 'engine/' + h, files


SHOP_URL = 'https://elekloader.github.io/shop/'


def web_dir(given=None):
    """The folder the page is in: --web, else $ELEKLOADER_WEB, else site/ beside the shop's list (catalog_path):
    a clone of the shop's repository holds both."""
    return os.path.abspath(given or os.environ.get('ELEKLOADER_WEB')
                           or os.path.join(os.path.dirname(os.path.abspath(catalog_path())), 'site'))


def page_files(web=None):
    """The site's own files: the page from `web` (web_dir: PAGE_FILES and devices/, the front page's pictures of
    the devices) and the engine's side from this repository's web/ (ENGINE_FILES). -> {path in the site: bytes}.
    A page folder without one of the page's files is refused: half a page from each place would be neither."""
    web = web_dir(web)
    site = {}
    for folder, names in ((web, PAGE_FILES), (os.path.join(ROOT, 'web'), ENGINE_FILES)):
        for n in names:
            p = os.path.join(folder, n)
            if not os.path.isfile(p):
                sys.exit('%s: the page needs it. The page is the shop\'s (--web, $ELEKLOADER_WEB, or site/ beside the '
                         'list): git clone https://github.com/elekloader/shop build/shop-list' % p)
            with open(p, 'rb') as fh:
                site[n] = fh.read()
    devices = os.path.join(web, 'devices')
    for n in sorted(os.listdir(devices)) if os.path.isdir(devices) else ():
        if n.endswith('.webp'):
            with open(os.path.join(devices, n), 'rb') as fh:
                site['devices/' + n] = fh.read()
    return site


def page_mode(html, page, shop_url=SHOP_URL):
    """index.html as the page `page` is: 'shop' (the whole page, as it is) or 'builder' (elekloader's page for your
    own .elemod files: <html data-page="builder" data-shop-url>; app.js and style.css hide the shop and send its
    routes to `shop_url`, the shop's own site)."""
    if page == 'shop':
        return html
    if page != 'builder':
        sys.exit('--page: shop or builder, not %r' % page)
    if not re.fullmatch(r'https://[A-Za-z0-9.-]+/[A-Za-z0-9._~/-]*', shop_url or '') or not shop_url.endswith('/'):
        sys.exit('--shop-url: an https:// address ending in /, not %r' % shop_url)
    tag = '<html lang="en">'
    if html.count(tag) != 1:
        sys.exit('index.html: expected one %s' % tag)
    return html.replace(tag, '<html lang="en" data-page="builder" data-shop-url="%s">' % shop_url)


def to_do(core_paths, folder, items, cs, upstream=()):
    """The community's to-do list for the core (elekloader.sdk.bounties) over
    the shop's files and the cores, and the upstream lists' paths, grouped by distance."""
    paths = [os.path.join(folder, e['file']) for e, raw in items if raw is not None]
    paths += list(core_paths) + [os.path.join(folder, c['file']) for c, _ in cs
                                 if folder and os.path.exists(os.path.join(folder, c['file']))]
    paths = sorted({os.path.basename(p): p for p in paths}.values())     # a core given twice counts once
    mods = bounties.newest(paths)
    ups = bounties.load_upstream(upstream)
    return {'made': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%d'),
            'grouped': 'by distance', 'window': 64, 'files': len(paths),
            'upstream': [{'from': u['from'], 'commit': u['commit'], 'device': u['device'],
                          'file': os.path.relpath(p, ROOT).replace(os.sep, '/')} for u, p in zip(ups, upstream)],
            'devices': bounties.bounties(mods, upstream=ups)}


# an entry of the to-do list, as sdk.bounties names it: device@os:lowest site
ENTRY_ID = re.compile(r'\b([a-z0-9][a-z0-9-]*@[0-9][0-9A-Za-z.]*:0x[0-9a-fA-F]{8})\b')
CLAIMS_LINE = re.compile(r'^[ \t*_-]*claims?\s*:(.*)$', re.I | re.M)
# where a description shows a Claims: line rather than makes one: code blocks, HTML comments, quotes
EXAMPLES = re.compile(r'^[ \t]*(```|~~~).*?(^[ \t]*\1[^\n]*$|\Z)|<!--.*?(-->|\Z)|^[ \t]*>[^\n]*$', re.M | re.S)


def claims(prs):
    """The leaderboard (docs/CONTRIBUTE.md, "Claiming an entry"), from the repository's merged pull
    requests (`gh pr list --state merged --json number,title,body,author,mergedAt,url`): each entry id on
    a "Claims:" line of a pull request's description is that author's, one point an entry; a line in a
    code block, an HTML comment or a quote is an example, not a claim. An entry is the first merged
    claim's; a later claim on it scores nothing. -> {'claims': [...], 'board': [...]}"""
    got = {}
    for pr in sorted((p for p in prs if p.get('mergedAt')), key=lambda p: (p['mergedAt'], p['number'])):
        login = ((pr.get('author') or {}).get('login') or '').strip()
        if not login:
            continue
        for line in CLAIMS_LINE.findall(EXAMPLES.sub('', pr.get('body') or '')):
            for eid in ENTRY_ID.findall(line):
                head, _, addr = eid.rpartition(':')
                eid = '%s:0x%s' % (head, addr[2:].lower())      # the address as sdk.bounties writes it
                if eid not in got:
                    got[eid] = {'id': eid, 'pr': pr['number'], 'url': pr.get('url', ''), 'title': pr.get('title', ''),
                                'login': login, 'merged': pr['mergedAt']}
    board = {}
    for c in got.values():
        b = board.setdefault(c['login'], {'login': c['login'], 'points': 0, 'claims': [], 'first': c['merged']})
        b['points'] += 1
        b['claims'].append({'id': c['id'], 'pr': c['pr'], 'url': c['url']})
        b['first'] = min(b['first'], c['merged'])
    return {'claims': sorted(got.values(), key=lambda c: (c['merged'], c['id'])),
            'board': sorted(board.values(), key=lambda b: (-b['points'], b['first'], b['login']))}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--pyodide-url', action='store_true', help='print the pinned Pyodide\'s URL')
    ap.add_argument('--pyodide', help='pyodide-core-%s.tar.bz2' % PYODIDE_VERSION)
    ap.add_argument('--core', nargs='*', default=[], help='the core mods to list (the release\'s)')
    ap.add_argument('--release', help='the release the cores come from (its tag, fetched): the '
                                      'page says whether its package is that release\'s')
    ap.add_argument('--catalog', help="the mod shop's curated list (default: $ELEKLOADER_CATALOG, else "
                                      "catalog.json)")
    ap.add_argument('--sections', help="the shop's sections (default: sections.json beside the list)")
    ap.add_argument('--optional', help="the shop's opt-in groups, shown only when ticked (default: optional.json "
                                       "beside the list)")
    ap.add_argument('--catalog-dir', help='where its files were downloaded')
    ap.add_argument('--catalog-list', metavar='CATALOG',
                    help='print each item as "release repo tag file" or "commit repo '
                         'commit path", for the download')
    ap.add_argument('--prs', help="the repository's merged pull requests (gh pr list --state merged --json "
                                  "number,title,body,author,mergedAt,url), for the leaderboard")
    ap.add_argument('--upstream', nargs='*', default=None, metavar='LIST.json',
                    help='upstream lists for the to-do list (default: web/upstream/*.json)')
    ap.add_argument('--thumbs', action='store_true', help='with --catalog-list: the thumbnails too, as '
                                                         '"thumb-release repo tag file sha256" or "thumb-commit repo commit path sha256"')
    ap.add_argument('--no-thumbs', action='store_true', help="leave the shop's thumbnails out (SHOP_THUMBS=false)")
    ap.add_argument('--web', metavar='DIR', help="the folder the page is in: %s and devices/ (default: "
                                                 "$ELEKLOADER_WEB, else site/ beside the shop's list)" % ', '.join(PAGE_FILES))
    ap.add_argument('--page', default='shop', choices=('shop', 'builder'),
                    help="the page: the whole shop (default), or elekloader's builder for your own files, whose shop "
                         "links go to --shop-url")
    ap.add_argument('--shop-url', default=SHOP_URL, help="the shop's own site, for the builder's links (%(default)s)")
    ap.add_argument('--telos', metavar='DIR', help="the TELOS builds' descriptors (the shop's telos/ folder, "
                    "elekloader.telos_ready): each shop mod gets 'telos', whether it loads from the TELOS store")
    ap.add_argument('--out', help='the site folder to write (emptied first)')
    a = ap.parse_args(argv)
    if a.catalog is None and os.environ.get('ELEKLOADER_CATALOG'):
        a.catalog = catalog_path()
    if a.pyodide_url:
        print(PYODIDE_URL)
        return 0
    if a.catalog_list:
        items = read_catalog(a.catalog_list)
        for it in items:
            print(*(('commit', it['repo'], it['commit'], it['path']) if 'commit' in it
                    else ('release', it['repo'], it['tag'], it['file'])))
        for t in thumb_list(items) if a.thumbs else []:
            print(*t)
        return 0
    if not a.pyodide or not a.out:
        ap.error('--pyodide and --out are required')
    py = pyodide_files(a.pyodide)
    zipped, names = package_zip()
    cs = cores(a.core)
    shop_cores, items, pictures = shop(a.catalog, a.catalog_dir, not a.no_thumbs) if a.catalog else ([], [], {})
    for c, raw in shop_cores:                # the catalog's cores join the release's
        same_name = [x for x, _ in cs if x['file'] == c['file']]
        if same_name and same_name[0]['sha256'] != c['sha256']:
            sys.exit("two different %s: the release's and %s's" % (c['file'], c['from']))
        if not same_name:
            cs.append((c, raw))
    cs.sort(key=lambda x: x[0]['file'])
    if a.telos:                              # TELOS-ready: each mod against its device's TELOS build
        from elekloader import telos_ready
        telos_ready.annotate([e for e, _ in items], a.telos, {e['sha256']: raw for e, raw in items if raw})
    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    import taktone
    site = page_files(a.web)
    converter = taktone.optional_stage(web_dir(a.web), site)
    for n in ('LICENSE', 'NOTICE'):
        with open(os.path.join(ROOT, n), 'rb') as fh:
            site[n + '.txt'] = fh.read()
    engine, efiles = engine_files()
    for n, b in efiles.items():
        site['%s/%s' % (engine, n)] = b
    site['elekloader.zip'] = zipped
    for n, b in py.items():
        site['pyodide/' + n] = b
    site['pyodide/NOTICE.txt'] = (PYODIDE_NOTICE % {'v': PYODIDE_VERSION, 'sha': PYODIDE_SHA256}
                                  ).encode()
    for c, raw in cs:
        site['core/' + c['file']] = raw
    site['core/index.json'] = json.dumps([c for c, _ in cs], indent=1).encode()
    for e, raw in items:
        if raw is not None:
            site['shop/' + e['file']] = raw
    for n, png in pictures.items():
        site['shop/' + n] = png
    site['shop/index.json'] = json.dumps([e for e, _ in items], indent=1).encode()
    site['shop/sections.json'] = json.dumps(sections([e for e, _ in items], a.sections or sections_path(a.catalog)),
                                            indent=1).encode()
    site['shop/optional.json'] = json.dumps(optional([e for e, _ in items], a.optional or os.path.join(
        os.path.dirname(a.sections or sections_path(a.catalog)), 'optional.json')), indent=1).encode()
    if a.upstream is None:                 # the upstream lists the repository has
        up = os.path.join(ROOT, 'web', 'upstream')
        a.upstream = sorted(os.path.join(up, n) for n in os.listdir(up)
                            if n.endswith('.json')) if os.path.isdir(up) else []
    site['shop/bounties.json'] = json.dumps(to_do(a.core, a.catalog_dir, items, cs, a.upstream),
                                            indent=1).encode()
    site['devices.json'] = json.dumps(device_list(), indent=1).encode()
    prs = []
    if a.prs:
        with open(a.prs, encoding='utf-8') as fh:
            prs = json.load(fh)
    site['shop/claims.json'] = json.dumps(claims(prs), indent=1).encode()
    # the site's version: its files but the page, which names it
    token = sha(''.join('%s %s\n' % (n, sha(b)) for n, b in sorted(site.items()) if n != 'index.html')
                .encode())[:12]
    site['index.html'] = page_mode(stamp(site['index.html'].decode('utf-8'), token, engine), a.page, a.shop_url).encode('utf-8')
    commit = git('rev-parse', 'HEAD').decode().strip()
    dirty = bool(git('status', '--porcelain', '--', 'elekloader').strip())
    tree = git('rev-parse', 'HEAD:elekloader').decode().strip()
    # the same tree is the same code, file for file
    same = (a.release and git('rev-parse', '%s^{commit}:elekloader' % a.release).decode().strip()
            == tree)
    from elekloader import __version__
    site['build.json'] = json.dumps({
        'taktone': converter,
        'elekloader': __version__, 'commit': commit, 'site_version': token,
        # elekloader's repository, for the page's links to its commits: $ELEKLOADER_REPOSITORY when another
        # repository builds the site from a checkout of elekloader (elekloader/shop), else the workflow's
        'repository': os.environ.get('ELEKLOADER_REPOSITORY') or os.environ.get('GITHUB_REPOSITORY') or 'elekloader/elekloader',
        # the repository the shop's list comes from (SHOP_REPO), for its forms: submit, remove, report a picture;
        # and its commit
        'shop_repository': os.environ.get('SHOP_REPO') or 'elekloader/shop',
        'shop_commit': os.environ.get('SHOP_COMMIT') or None,
        # the page: the whole shop, or the builder (its shop is at shop_url)
        'page': a.page, 'shop_url': a.shop_url if a.page == 'builder' else None,
        'commit_date': git('log', '-1', '--format=%cI').decode().strip(),
        # the zip is HEAD's package; a working tree with changes there is not in it
        'package_changes_not_in_zip': dirty,
        'package_tree': tree, 'release': a.release or None, 'same_as_release': bool(same),
        'zip_sha256': sha(zipped), 'zip_files': len(names),
        'pyodide': PYODIDE_VERSION, 'pyodide_tarball_sha256': PYODIDE_SHA256,
        'cores': [c for c, _ in cs],
        'shop': [{'file': e['file'], 'sha256': e['sha256'], 'available': e['available'],
                  'from': source(e)} for e, _ in items],
        'files': {n: sha(b) for n, b in sorted(site.items())},
    }, indent=1).encode()
    for n, b in site.items():
        p = os.path.join(a.out, *n.split('/'))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as fh:
            fh.write(b)
    big = [n for n, b in site.items() if len(b) > PAGES_FILE_MAX]
    total = sum(len(b) for b in site.values())
    if big or total > PAGES_SITE_MAX:
        sys.exit('too large for GitHub Pages: %s' % (', '.join(big) or '%d bytes' % total))
    for n in sorted(site, key=lambda n: -len(site[n])):
        print('%10d  %s' % (len(site[n]), n))
    print('%10d  in %d files -> %s' % (total, len(site), a.out))
    print('elekloader %s (%s%s%s), zip sha256 %s; Pyodide %s; cores: %s; shop: %s'
          % (__version__, commit[:12], ', with package changes NOT in the zip' if dirty else '',
             (', the same package as %s' if same else ', not the package of %s') % a.release
             if a.release else '', sha(zipped), PYODIDE_VERSION,
             ', '.join(c['file'] for c, _ in cs) or 'none',
             ', '.join(e['file'] + ('' if e['available'] else ' (not available)')
                       for e, _ in items) or 'none'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
