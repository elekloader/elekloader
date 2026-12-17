# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 irpina and the elekloader contributors.
# Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
"""TELOS-ready (elekloader/telos_ready.py): which list mods load from the TELOS store, on the made-up
TELOS build of test_drive.test_telos_sites_and_regions (a Digitone mk1 release of nops: core, a loader
`telos` and a flashed mod `flash-a`). Needs no firmware (pytest, or run with python)."""
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)

from elekloader import drive, link, telos_ready as tr   # noqa: E402
from test_link_refusals import Bench                       # noqa: E402
from test_drive import dmod, hello, user                   # noqa: E402


def _base(B):
    core = B.core(version='5.0', collections={'ev_tick': {'entry': 4}, 'ev_x': {'entry': 4}})
    loader = B.other('telos', imports=['core_desc'], relocs=[['.run', 4, 'abs32', 'sym:core_desc', 0]])
    fa = B.mod('flash-a', sites=[B.jmp_site(B.at(0x1000), 'fn_flash-a')])
    return [core, loader, fa]


def _target(B):
    """The TELOS build, and its variants made by linking more mods flashed (target_from_stock's way)."""
    base = _base(B)

    def make(extra):
        out = link.link([link.Mod2(d, d['id']) for d in base] + [i.mod for i in extra], B.img)
        t = tr.target_from_image(out.image)
        t.make = None
        return t
    t = make([])
    t.make = make
    return t


def _items(*docs):
    out = []
    for d in docs:
        raw = json.dumps(d, sort_keys=True).encode()
        out.append(tr.Item({'file': d['id'] + '.elemod', 'title': d['id']}, raw))
    return out


def _mods(B):
    kit = dmod(B, 'kit', collections={'ev_kit': {'entry': 4}})          # declares a table: flash only
    pedal = dmod(B, 'pedal', requires=['core', 'kit'],
                 contribute=[{'to': 'ev_kit', 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:fn_pedal', 0]]}])
    over = dmod(B, 'over', sites=[B.jmp_site(B.at(0x1000), 'fn_over')])   # over flash-a's site
    lone = dmod(B, 'lone', imports=['core_fn', 'nobody_has_it'],
                relocs=[['.run', 8, 'abs32', 'sym:nobody_has_it', 0]])
    uses = user(B, contribute=[{'to': 'ev_tick', 'order': 10, 'data': '00000000',   # needs drive-hello
                                'relocs': [[0, 'abs32', 'sym:fn_drive-hello-user', 0]]}])
    return _items(hello(B), uses, kit, pedal, over, lone)


def _states(rep):
    return {r['id']: r for g in rep for r in g['items']}


def test_each_state():
    with Bench('digitone-mk1') as B:
        t = _target(B)
        assert t.build().telos
        got = _states(tr.report({(t.device, t.os): t}, _mods(B)))
        assert got['drive-hello']['state'] == tr.LOADS
        assert (got['drive-hello-user']['state'], got['drive-hello-user']['with']) == (tr.WITH, ['drive-hello'])
        k = got['kit']
        assert (k['state'], k['code'], k['name']) == (tr.REFUSED, drive.CODE['feature'], 'feature')
        assert k['flashed'] is None                     # flashed, it links: the store is what refuses it
        p = got['pedal']
        assert (p['state'], p['flash'], p['checked']) == (tr.NEEDS, ['kit 1'], True), p
        o = got['over']
        assert (o['state'], o['code']) == (tr.REFUSED, drive.CODE['flashed'])
        assert o['flashed']                              # and it does not link flashed either
        n = got['lone']
        assert (n['state'], n['code'], n['detail'] if 'detail' in n else None) == \
            (tr.REFUSED, drive.CODE['import'], None)


def test_a_published_descriptor_has_no_stock_bytes_and_gives_the_same_answers():
    with Bench('digitone-mk1') as B:
        t = _target(B)
        items = _mods(B)
        full = tr.report({(t.device, t.os): t}, items)
        assert any(any(data) for _a, data in t.d['shadow'])      # the build's shadow holds stock's bytes
        folder = tempfile.mkdtemp()
        tr.write_build(t, folder)
        for extra in tr.used_variants(full)[(t.device, t.os)]:
            tr.write_build(t.variants[extra], folder, extra)
        assert sorted(os.listdir(folder)) == ['digitone-mk1-SYN+kit@1.build', 'digitone-mk1-SYN.build']
        targets = tr.targets_from_builds(folder)
        d = targets[(t.device, t.os)].d
        assert [a for a, _ in d['shadow']] == [a for a, _ in t.d['shadow']]
        assert not any(any(data) for _a, data in d['shadow'])
        alone = tr.report(targets, items)
        strip = lambda rep: {k: (v['state'], v.get('code'), v.get('flash'), v.get('with'))
                             for k, v in _states(rep).items()}
        assert strip(alone) == strip(full)
        assert _states(alone)['pedal']['checked'] is True       # the variant's descriptor was there
        os.remove(os.path.join(folder, 'digitone-mk1-SYN+kit@1.build'))
        p = _states(tr.report(tr.targets_from_builds(folder), items))['pedal']
        assert (p['state'], p['checked']) == (tr.NEEDS, False)   # inferred: no build with kit flashed


def test_annotate_gives_the_shop_its_tags():
    with Bench('digitone-mk1') as B:
        t = _target(B)
        folder = tempfile.mkdtemp()
        tr.write_build(t, folder)
        items = _mods(B)
        entries = [dict(i.entry, sha256=i.sha256, available=True) for i in items]
        entries.append({'file': 'gone.elemod', 'sha256': '00' * 32, 'available': False})
        tr.annotate(entries, folder, {i.sha256: i.raw for i in items})
        tags = {e['file']: e.get('telos', {}).get('tag') for e in entries}
        assert tags == {'drive-hello.elemod': 'TELOS-ready', 'drive-hello-user.elemod': 'TELOS-ready',
                        'kit.elemod': 'Flash only', 'pedal.elemod': 'TELOS + flash', 'over.elemod': 'Flash only',
                        'lone.elemod': 'Flash only', 'gone.elemod': None}
        e = next(e for e in entries if e['file'] == 'drive-hello-user.elemod')
        assert e['telos']['note'] == 'Loads from the TELOS store with drive-hello beside it.'


def test_a_commit_pinned_catalog_item_is_named_by_its_path():
    """catalog.json names a file pinned at a commit by its path alone (no 'file'): items_from takes its last part."""
    with Bench('digitone-mk1') as B:
        raw = _items(hello(B))[0].raw
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, 'x.elemod'), 'wb') as fh:
                fh.write(raw)
            import hashlib
            cat = {'items': [{'repo': 'someone/mods', 'commit': '0' * 40, 'path': 'packages/drive-hello.elemod',
                              'device': 'digitone-mk1', 'sha256': hashlib.sha256(raw).hexdigest()}]}
            items, missing = tr.items_from(cat, d)
        assert not missing and [i.file for i in items] == ['drive-hello.elemod']


def test_markdown_counts_each_state():
    with Bench('digitone-mk1') as B:
        t = _target(B)
        md = tr.markdown(tr.report({(t.device, t.os): t}, _mods(B)))
        assert '| digitone-mk1 | SYN | core + flash-a + telos | 6 | 1 | 1 | 1 | 3 |' in md, md



def test_an_unchecked_flash_note_says_so():
    v = {'state': tr.NEEDS, 'flash': ['pedal-core 0.3'], 'with': [], 'checked': False}
    assert tr.card(v) == ('TELOS + flash', 'Needs pedal-core 0.3 flashed in your build; whether it then loads '
                          'from the TELOS store was not checked.')
    assert tr.card(dict(v, checked=True))[1] == 'Loads from the TELOS store once pedal-core 0.3 is flashed in your build.'


def test_the_page_script_parses():
    """The page's app.js (the shop's: $ELEKLOADER_WEB, else build/shop-list/site) holds the pills; a stray newline in a
    string stops the whole page (skipped without node, or without the page)."""
    import shutil
    import subprocess
    node = shutil.which('node')
    if not node:
        return
    src = os.path.join(os.environ.get('ELEKLOADER_WEB') or os.path.join(ROOT, 'build', 'shop-list', 'site'), 'app.js')
    if not os.path.isfile(src):
        print('  skipped: no page at %s (git clone https://github.com/elekloader/shop build/shop-list)' % src)
        return
    with tempfile.TemporaryDirectory() as d:
        mjs = os.path.join(d, 'app.mjs')
        shutil.copy(src, mjs)
        r = subprocess.run([node, '--check', mjs], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr

if __name__ == '__main__':
    import traceback
    ok = failed = 0
    for n in sorted(k for k in globals() if k.startswith('test_')):
        try:
            globals()[n]()
            print('ok     ', n)
            ok += 1
        except Exception:
            print('FAIL   ', n)
            traceback.print_exc()
            failed += 1
    print('%d passed, %d failed' % (ok, failed))
    sys.exit(1 if failed else 0)
