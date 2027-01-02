# SPDX-License-Identifier: GPL-2.0-or-later
"""Every refusal the linker and the mod loader make, each with a fixture that must be refused and
one that must link (pytest, or run with python). Needs no firmware.

The fixtures run on made-up releases of four real device profiles (the Octatrack's, the Digitakt
mk1's, the Analog Rytm MKII's and the MKI's): an image of nops, as long as the real one, registered
for the test only. The profile is the real one, so its protected and kept ranges, its free areas, its RAM
and its fast SRAM are the ones a build meets. A fixture's must-pass twin is the smallest change that
makes the must-refuse one link, and it goes through `link.link` whole, the image check included.

A message is a class. `test_every_refusal_has_a_fixture` reads the messages out of elekloader/link.py
and the loader's functions in elekloader/elemod.py (by their syntax, each field blanked) and fails for
one that no row below names, so a new refusal comes with its fixtures or is not merged. The DSP
refusals have their fixtures in tests/test_octatrack.py, which needs the real Octatrack OS for the DSP
payload. SHARC linker refusals are in tests/test_sharc_active.py and tests/test_sharc_filter.py
with the owner's DN2 stock and cross compiler; `external` says where, and the test checks the text
is still there.
"""
import ast
import copy
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, ROOT)

from elekloader import devices, elemod, link, store               # noqa: E402
from elekloader.devices import Release                             # noqa: E402
from elekloader.elemod import ModError, sha                        # noqa: E402

NOPS = b'\x4e\x71'
_images = {}


class Bench:
    """One made-up release of a real device, for the length of a `with`."""

    def __init__(self, key):
        self.dev = [d for d in devices.devices() if d.key == key][0]
        real = next(iter(self.dev.releases.values()))
        if key not in _images:
            _images[key] = NOPS * (real.main_len // 2)
        self.img = _images[key]
        assert len(self.img) == real.main_len
        self.rel = Release('SYN', sha(b'synthetic ' + key.encode()), sha(self.img), len(self.img))
        self.target = devices.target_of(self.dev, self.rel)

    def __enter__(self):
        self.dev.releases['SYN'] = self.rel
        return self

    def __exit__(self, *exc):
        del self.dev.releases['SYN']

    # -- addresses and sites
    def at(self, off):
        return self.dev.main_load + off

    def site(self, addr, n=4, kind='data', new=None, relocs=None):
        o = addr - self.dev.main_load
        s = {'addr': '0x%08x' % addr, 'len': n, 'kind': kind,
             'new': new if new is not None else ('ff' * n if kind == 'data' else '4e71' * (n // 2)),
             'stock_sha256': sha(self.img[o:o + n])}
        if relocs:
            s['relocs'] = relocs
        return s

    def jmp_site(self, addr, sym):
        """A code site that replaces three nops with a jmp to `sym`."""
        return self.site(addr, 6, 'code', '4ef900000000', [[2, 'abs32', 'sym:' + sym, 0]])

    # -- the mods
    def core(self, ident='core', **extra):
        d = {'elemod': 2, 'id': ident, 'version': '1', 'target': self.target,
             'sections': {'.boot': {'align': 4, 'len': 2, 'parts': [['hex', '4e75']]}},
             'symbols': {'core_fn': ['.boot', 0]}, 'exports': ['core_fn'],
             'collections': {'ev_x': {'entry': 4}}}
        d.update(extra)
        return d

    def mod(self, ident='m', **extra):
        d = {'elemod': 2, 'id': ident, 'version': '1', 'target': self.target, 'requires': ['core'],
             'sections': {'.run': {'align': 4, 'len': 8, 'parts': [['hex', '4e714e714e714e75']]},
                          '.bss': {'size': 16}},
             'symbols': {'fn_' + ident: ['.run', 0]}, 'imports': ['core_fn'],
             'contribute': [{'to': 'ev_x', 'data': '00000000',
                             'relocs': [[0, 'abs32', 'sym:fn_' + ident, 0]]}]}
        d.update(extra)
        return d

    def other(self, ident='n', **extra):
        """A second mod with nothing but its RAM image."""
        d = self.mod(ident, **extra)
        d['contribute'] = []
        return d

    def plain(self):
        """A core and a mod `m`: a RAM image, a table entry and a code site; links as it is."""
        m = self.mod()
        m['sites'] = [self.jmp_site(self.at(0x1000), 'fn_m')]
        return [self.core(), m]

    def cases(self, bads, good=None):
        """-> ([(expect, docs)], docs). `bads` is [(expect, edit)], each edit changing a copy of
        the plain docs in place; `good` edits another copy (none: as it is)."""
        out = []
        for expect, edit in bads:
            docs = self.plain()
            edit(docs)
            out.append((expect, docs))
        docs = self.plain()
        if good:
            good(docs)
        return out, docs

    def pair(self, expect, bad, good=None):
        return self.cases([(expect, bad)], good)

    def run(self, x):
        """Link what `x` is: a list of mod documents, or a function that does it. -> None when it
        links, else the refusal's text."""
        try:
            if callable(x):
                x()
            else:
                link.link([link.Mod2(d, d['id']) for d in x], self.img)
        except ModError as e:
            return str(e)
        return None


ROWS = {}               # (function, message) -> (device, the function that makes its fixtures)
EXTERNAL = {}           # (function, message) -> (a test file, text it holds)


def row(fn, template, device='octatrack'):
    def deco(f):
        assert (fn, template) not in ROWS, (fn, template)
        ROWS[(fn, template)] = (device, f)
        return f
    return deco


def external(fn, template, path, text):
    EXTERNAL[(fn, template)] = (path, text)


external('check', 'active SHARC mod requires a qualified matching core bridge', 'tests/test_sharc_active.py',
         'active SHARC mod requires a qualified matching core bridge')
external('check', '<> has unqualified active SHARC core bytes or entry', 'tests/test_sharc_active.py',
         'unqualified active SHARC core bytes or entry')
external('check', 'active SHARC stack exceeds the profile limit', 'tests/test_sharc_active.py',
         'active SHARC stack exceeds the profile limit')
external('check', 'DN2 machine kernels need one dispatcher (machines-dn2); this build has <>',
         'tests/test_sharc_kernels.py', ['need one dispatcher', 'test_kernels_need_one_dispatcher'])
external('check', 'DN2 machine kernels do not combine with <>', 'tests/test_sharc_kernels.py',
         ['DN2 machine kernels do not combine with master 0.1', 'test_kernels_do_not_combine_with_another_sharc_mod'])
external('check', 'a build takes one SHARC mod; this one has <>', 'tests/test_sharc_kernels.py',
         ['a build takes one SHARC mod', 'test_a_build_takes_one_sharc_mod'])
external('check', '<> and <> both have a DN2 <> kernel with id <>', 'tests/test_sharc_kernels.py',
         ['both have a DN2 voice kernel with id 9', 'test_an_id_has_one_kernel'])
external('check', '<>: its <> entry <> needs a SHARC <> kernel with that id', 'tests/test_sharc_kernels.py',
         ['needs a SHARC %s kernel with that id', 'test_an_mk2_registration_needs_its_kernel'])
external('check', '<>: its SHARC <> kernel <> has no registration with that id in its mod', 'tests/test_sharc_kernels.py',
         ['has no registration with that id in its mod', 'test_a_kernel_needs_its_registration_in_its_mod'])
external('check', '<>: DN2 filter G needs a label of 1..5 printable ASCII characters and a default of 0..127',
         'tests/test_sharc_kernels.py', ['DN2 filter G needs a label', 'test_refuses_an_invalid_g_and_links_a_valid_one'])
external('parse_sites', '<>: unqualified SHARC data site', 'tests/test_sharc_filter.py',
         ['unqualified SHARC data site', 'test_only_the_exact_profiled_sharc_data_site_is_accepted'])
external('check', '<>: SHARC data site requires a SHARC mod', 'tests/test_sharc_filter.py',
         ['SHARC data site requires a SHARC mod', 'test_busy_companion_requires_a_sharc_mod_and_owns_only_its_site'])
external('link', 'SHARC mod needs the stock section-7 stream', 'tests/test_sharc_active.py',
         'SHARC mod needs the stock section-7 stream')
external('link', 'SHARC stored section exceeds the profile limit', 'tests/test_sharc_active.py',
         'SHARC stored section exceeds the profile limit')
external('link', 'two raw SHARC patches overlap at 0x<>', 'tests/test_digitakt2.py',
         'two raw SHARC patches overlap')


def edit_region(name, lo, hi):
    return lambda d: d[1].update(resources={'regions': [{'name': name, 'lo': lo, 'hi': hi}]})


# ---- a mod that cannot be loaded (link.Mod2) -----------------------------------------------------

@row('Mod2.__init__', '<>: not a format-2 .elemod file')
def _(B):
    return B.pair('m: not a format-2 .elemod file', lambda d: d[1].update(elemod=1))


@row('Mod2.__init__', '<>: unknown fields <>')
def _(B):
    return B.pair("m: unknown fields ['bogus']", lambda d: d[1].update(bogus=1),
                  lambda d: d[1].update(notes='a known field'))


@row('Mod2.__init__', '<>: "ext_payload" is not valid base64')
def _(B):
    return B.pair('m: "ext_payload" is not valid base64',
                  lambda d: d[1].update(ext_payload='not!base64'),
                  lambda d: d[1].update(ext_payload='AQIDBA=='))


@row('Mod2.__init__', '<>: no "<>"')
def _(B):
    return B.pair('m: no "sections"', lambda d: d[1].pop('sections'))


@row('Mod2.__init__', '<>: unknown section <>')
def _(B):
    return B.pair('m: unknown section .text',
                  lambda d: d[1]['sections'].update({'.text': {'len': 2, 'parts': [['hex', '4e75']]}}))


@row('Mod2.__init__', '<> <>: alignment <> (a power of two up to <>)')
def _(B):
    return B.pair('m .run: alignment 3 (a power of two up to 4096)',
                  lambda d: d[1]['sections']['.run'].update(align=3),
                  lambda d: d[1]['sections']['.run'].update(align=32))


@row('Mod2.__init__', '<> <>: parts make <> bytes, not <>')
def _(B):
    return B.pair('m .run: parts make 8 bytes, not 9', lambda d: d[1]['sections']['.run'].update(len=9))


@row('Mod2.__init__', '<>: symbol <>')
def _(B):
    return B.pair('m: symbol x', lambda d: d[1]['symbols'].update(x='.run'),
                  lambda d: d[1]['symbols'].update(x=['.run', 4]))


@row('Mod2.__init__', '<>: symbol <> in a section it lacks (<>)')
def _(B):
    return B.pair('m: symbol x in a section it lacks (.fast)',
                  lambda d: d[1]['symbols'].update(x=['.fast', 0]),
                  lambda d: d[1]['symbols'].update(x=['.bss', 0]))


@row('Mod2.__init__', '<>: exports <>, which it does not define')
def _(B):
    return B.pair('m: exports ghost, which it does not define',
                  lambda d: d[1].update(exports=['ghost']), lambda d: d[1].update(exports=['fn_m']))


@row('Mod2.__init__', '<>: a weak name it does not import')
def _(B):
    return B.pair('m: a weak name it does not import', lambda d: d[1].update(weak=['core_fn', 'zz']),
                  lambda d: d[1].update(weak=['core_fn']))


@row('Mod2.__init__', '<>: table <> entry size <>')
def _(B):
    return B.pair('m: table t entry size 6', lambda d: d[1].update(collections={'t': {'entry': 6}}),
                  lambda d: d[1].update(collections={'t': {'entry': 8}}))


@row('Mod2.__init__', '<>: bad relocation <>')
def _(B):
    def entry(at):
        return lambda d: d[1]['contribute'][0].update(relocs=[[at, 'abs32', 'sym:fn_m', 0]])
    return B.pair('m contribution 0: bad relocation', entry(2), entry(0))


@row('Mod2.__init__', '<>: <>')
def _(B):               # the storage module's reading of the mod's "storage"
    def storage(value):
        return lambda d: d[1].update(storage=value)
    return B.cases([('m: "storage" is a list of fields', storage('x')),
                    ('m: a storage field is {"sym", "scope", "bits"}', storage([{'sym': 'a', 'x': 1}])),
                    ('m: storage field \'1x\': "sym" is a C name',
                     storage([{'sym': '1x', 'scope': 'project', 'bits': 1}])),
                    ("m: storage field a: scope 'lunch'", storage([{'sym': 'a', 'scope': 'lunch', 'bits': 1}])),
                    ('m: storage field a: bits 33 (1 to 32)',
                     storage([{'sym': 'a', 'scope': 'project', 'bits': 33}])),
                    ('m: storage field a: offset -1 (its first bit in the scope, 0 or more)',
                     storage([{'sym': 'a', 'scope': 'project', 'bits': 1, 'offset': -1}])),
                    ('m: storage field a is declared twice',
                     storage([{'sym': 'a', 'scope': 'project', 'bits': 1}] * 2))], storage([]))


@row('Mod2._reloc_ok', '<>: relocation in <>')
def _(B):
    return B.pair('m: relocation in .bss', lambda d: d[1].update(relocs=[['.bss', 0, 'abs32', 'abs', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'abs', 0]]))


@row('Mod2._reloc_ok', '<>: relocation type <>')
def _(B):
    return B.pair('m: relocation type abs64',
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs64', 'abs', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'abs', 0]]))


@row('Mod2._reloc_ok', '<>: a <> relocation in <>')
def _(B):
    return B.pair('m: a dsp24 relocation in .run',
                  lambda d: d[1].update(relocs=[['.run', 0, 'dsp24', 'abs', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'abs', 0]]))


@row('Mod2._reloc_ok', '<>: relocation at <>+<> is outside it')
def _(B):
    return B.pair('m: relocation at .run+6 is outside it',
                  lambda d: d[1].update(relocs=[['.run', 6, 'abs32', 'abs', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 4, 'abs32', 'abs', 0]]))


@row('Mod2._reloc_ok', '<>: relocation target <>')
def _(B):
    return B.pair("m: relocation target 'foo'",
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'foo', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'sym:fn_m', 0]]))


# the DSP side of loading: fixtures in tests/test_octatrack.py, which has the real payloads
external('Mod2.__init__', '<> <>: <> bytes, not whole 24-bit DSP words', 'tests/test_octatrack.py',
         'not whole 24-bit DSP words')
external('Mod2.__init__', '<>: DSP symbol <> is not at a whole word', 'tests/test_octatrack.py',
         'DSP symbol tst is not at a whole word')
external('Mod2.__init__', '<>: table <> in space <>, which the <> lacks', 'tests/test_octatrack.py',
         'which the Octatrack lacks')
external('Mod2.__init__', '<>: DSP table <> is not whole 24-bit words', 'tests/test_octatrack.py',
         'DSP table t is not whole 24-bit words')


# ---- numbers, parts, sites and resources (elemod.py) ----------------------------------------------

@row('_int', '<>: <> is not a number')
def _(B):
    return B.pair('is not a number', lambda d: d[1]['sites'][0].update(addr='zz'))


@row('_hex', '<>: not hex')
def _(B):
    return B.pair('m .run part: not hex', lambda d: d[1]['sections']['.run'].update(
        parts=[['hex', 'zz4e714e714e714e75']]))


@row('resolve_target', '<>: <>')
def _(B):
    return B.pair('m: made for a firmware elekloader does not know',
                  lambda d: d[1].update(target={'device': 'octatrack', 'syx_sha256': '0' * 64}))


@row('parse_parts', '<>: a part copies 0x<> +<>, outside the image')
def _(B):
    def part(addr):
        return lambda d: d[1]['sections']['.run'].update(
            parts=[['hex', '4e714e71'], ['stock', '0x%08x' % addr, 4]])
    return B.pair('m .run: a part copies 0x%08x +4, outside the image' % (B.dev.main_load - 4),
                  part(B.dev.main_load - 4), part(B.at(0x100)))


@row('parse_parts', '<>: bad part <>')
def _(B):
    return B.pair("m .run: bad part ['nope']", lambda d: d[1]['sections']['.run'].update(parts=[['nope']]))


@row('parse_sites', '<>: "new" is not <> bytes')
def _(B):
    return B.pair('m site 0: "new" is not 6 bytes', lambda d: d[1]['sites'][0].update(new='4ef9'))


@row('parse_sites', '<>: 0x<> +<> is outside the stock image')
def _(B):
    def site(addr):
        return lambda d: d[1].update(sites=[B.site(addr, 4)])
    end = B.dev.main_load + len(B.img)
    return B.pair('is outside the stock image', site(end), site(end - 4))


@row('parse_sites', '<>: kind is "code" or "data"')
def _(B):
    return B.pair('kind is "code" or "data"', lambda d: d[1]['sites'][0].update(kind='both'))


@row('parse_sites', '<>: no stock_sha256')
def _(B):
    return B.pair('no stock_sha256', lambda d: d[1]['sites'][0].pop('stock_sha256'))


@row('parse_sites', '<>: bad relocation <>')
def _(B):
    def reloc(at):
        return lambda d: d[1]['sites'][0].update(relocs=[[at, 'abs32', 'sym:fn_m', 0]])
    return B.pair('bad relocation', reloc(4), reloc(2))


@row('parse_resources', '<>: empty region <>')
def _(B):
    lo = B.dev.areas['ddr'][0]
    return B.pair('m: empty region', edit_region('r', lo, lo), edit_region('r', lo, lo + 16))


@row('parse_resources', '<>: region <> 0x<>-0x<> is outside every free area')
def _(B):
    lo = B.dev.areas['ddr'][0]
    return B.pair('m: region r 0x00001000-0x00001010 is outside every free area',
                  edit_region('r', 0x1000, 0x1010), edit_region('r', lo, lo + 16))


@row('parse_needs_core', '<>: resources.core is the version of core it needs, such as "3.0"')
def _(B):
    return B.pair('resources.core is the version of core it needs',
                  lambda d: d[1].update(resources={'core': 3}),
                  lambda d: d[1].update(resources={'core': '1'}))


@row('parse_converter', '<>: "converter" is a non-empty string')
def _(B):
    return B.pair('m: "converter" is a non-empty string',
                  lambda d: d[1].update(converter=''),
                  lambda d: d[1].update(converter=None))


@row('read_json', '<>: not JSON (<>)')
def _(B):
    def read(text):
        def f():
            with tempfile.TemporaryDirectory() as tmp:
                p = os.path.join(tmp, 'x.elemod')
                with open(p, 'w') as fh:
                    fh.write(text)
                elemod.read_json(p)
        return f
    return [('x.elemod: not JSON', read('{"elemod": 2,'))], read('{"elemod": 2}')


# ---- the combination (link.check and elemod.common_checks) ---------------------------------------

@row('check', 'exactly one mod must carry .boot (core); got <>')
def _(B):
    def second_core(d):
        c = B.core('core2', collections={}, symbols={}, exports=[])
        d.append(c)
    return B.cases([('core is not enabled, and every other mod builds on it', lambda d: d.pop(0)),
                    ("exactly one mod must carry .boot (core); got ['core 1', 'core2 1']", second_core)])


@row('check', '<> needs core <> or newer, and this build has core <>')
def _(B):
    return B.pair('m 1 needs core 9 or newer, and this build has core 1',
                  lambda d: d[1].update(resources={'core': '9'}),
                  lambda d: d[1].update(resources={'core': '1'}))


@row('check', '<> and <> both export <>')
def _(B):
    def second(name):
        def f(d):
            n = B.other('n', symbols={'fn_n': ['.run', 0], 'fn_m': ['.run', 4]}, exports=[name])
            d[1]['symbols']['fn_m'] = ['.run', 0]
            d[1]['exports'] = ['fn_m']
            d.append(n)
        return f
    return B.pair('m 1 and n 1 both export fn_m', second('fn_m'), second('fn_n'))


@row('check', '<> and <> both declare the table <>')
def _(B):
    return B.pair('core 1 and m 1 both declare the table ev_x',
                  lambda d: d[1].update(collections={'ev_x': {'entry': 4}}),
                  lambda d: d[1].update(collections={'ev_y': {'entry': 4}}))


@row('check', 'table <> has the name of a symbol <> exports')
def _(B):
    def export(name):
        def f(d):
            d[1]['symbols'][name] = ['.run', 4]
            d[1]['exports'] = [name]
        return f
    return B.pair('table ev_x has the name of a symbol m 1 exports', export('ev_x'), export('ev_y'))


@row('check', '<> imports <>, which no given mod exports')
def _(B):
    return B.pair('m 1 imports ghost, which no given mod exports',
                  lambda d: d[1].update(imports=['core_fn', 'ghost']),
                  lambda d: d[1].update(imports=['core_fn', 'ghost'], weak=['ghost']))


@row('check', '<> adds to table <>, which no given mod declares')
def _(B):
    return B.pair('m 1 adds to table ev_nope, which no given mod declares',
                  lambda d: d[1]['contribute'][0].update(to='ev_nope'))


@row('check', '<>: an entry for <> is not <> bytes')
def _(B):
    return B.pair('m 1: an entry for ev_x is not 4 bytes',
                  lambda d: d[1]['contribute'][0].update(data='000000000000', relocs=[]),
                  lambda d: d[1]['contribute'][0].update(data='0000000000000000', relocs=[]))


@row('check', '<>: an entry for <> has a <> relocation at +<>; <>')
def _(B):
    return B.pair('m 1: an entry for ev_x has a dsp24 relocation at +0; dsp24 is for DSP tables',
                  lambda d: d[1]['contribute'][0].update(relocs=[[0, 'dsp24', 'sym:fn_m', 0]]))


@row('check', '<> has .fast code, which needs the mod that declares <>', device='digitakt-mk1')
def _(B):
    def fast(d):
        d[1]['sections']['.fast'] = {'align': 4, 'len': 4, 'parts': [['hex', '4e714e75']]}

    def declared(d):
        fast(d)
        d[0]['collections']['fa_copies'] = {'entry': 16}
    return B.pair('m 1 has .fast code, which needs the mod that declares fa_copies', fast, declared)


# ---- standard events ("events": "std1" and the core's "std" map) ------------------------------------------

def std_mod(d, event='ev_key'):
    """Make `m` a std1 mod whose one entry subscribes to the standard event `event`."""
    d[1].update(events='std1')
    d[1]['contribute'][0].update(to=event, std=True)


@row('Mod2.__init__', '<>: "events" is <>; the standard event set is <>')
def _(B):
    return B.pair('m: "events" is \'std2\'; the standard event set is "std1"',
                  lambda d: d[1].update(events='std2'), lambda d: d[1].update(events='std1'))


@row('Mod2.__init__', '<>: "std" maps each standard event\'s name to a table of the core')
def _(B):
    return B.pair('core: "std" maps each standard event\'s name to a table of the core',
                  lambda d: d[0].update(std={'ev_key': 3}), lambda d: d[0].update(std={'ev_key': 'ev_x'}))


@row('Mod2.__init__', '<>: a "std" map is a core\'s (the mod with .boot)')
def _(B):
    return B.pair('m: a "std" map is a core\'s (the mod with .boot)',
                  lambda d: d[1].update(std={'ev_key': 'ev_x'}), lambda d: d[0].update(std={'ev_key': 'ev_x'}))


@row('Mod2.__init__', '<>: a standard event\'s subscription ("std": true) needs the mod\'s "events"')
def _(B):
    def good(d):
        std_mod(d)
        d[0].update(std={'ev_key': 'ev_x'})
    return B.pair('m contribution 0: a standard event\'s subscription ("std": true) needs the mod\'s "events"',
                  lambda d: d[1]['contribute'][0].update(to='ev_key', std=True), good)


@row('std_tables', '<> subscribes to <> events, and <> maps none')
def _(B):
    def good(d):
        std_mod(d)
        d[0].update(std={'ev_key': 'ev_x'})
    return B.pair('m 1 subscribes to std1 events, and core 1 maps none', std_mod, good)


@row('std_tables', '<> subscribes to <>, which <> does not map')
def _(B):
    def bad(d):                         # ev_x is a table, but std mods reach it only through the map
        std_mod(d, 'ev_x')
        d[0].update(std={'ev_key': 'ev_x'})

    def good(d):
        std_mod(d)
        d[0].update(std={'ev_key': 'ev_x'})
    return B.pair('m 1 subscribes to ev_x, which core 1 does not map', bad, good)


@row('std_tables', '<>: its std map sends <> to <>, which no given mod declares')
def _(B):
    def good(d):
        d[0].update(std={'ev_key': 'std_key'})
        d[0]['collections']['std_key'] = {'entry': 4}
    return B.pair('core 1: its std map sends ev_key to std_key, which no given mod declares',
                  lambda d: d[0].update(std={'ev_key': 'std_key'}), good)


@row('check', '<> holds at most <> entries on <> <>; <> add<> <>', device='digitakt-mk1')
def _(B):
    def machines(n_m, n_n):
        def f(d):
            d[0]['collections']['sdk_alpha_machines'] = {'entry': 4}
            d[1]['contribute'].append({'to': 'sdk_alpha_machines', 'data': '00000000' * n_m, 'relocs': []})
            d.append(B.other('n'))
            d[2]['contribute'] = [{'to': 'sdk_alpha_machines', 'data': '00000000' * n_n, 'relocs': []}]
        return f
    return B.pair('sdk_alpha_machines holds at most 32 entries on digitakt-mk1 SYN; m 1 and n 1 add 33',
                  machines(16, 17), machines(16, 16))


external('check', '<> has DSP code for payload <>, which needs a mod that frees DSP memory there '
         '(one that claims <>)', 'tests/test_octatrack.py', 'which needs a mod that frees DSP memory')


@row('check', 'more than one mod carries ext_payload (<>)')
def _(B):
    def both(d):
        d[1]['ext_payload'] = 'AQIDBA=='
        d.append(B.other('n', ext_payload='BQYHCA=='))
    return B.pair('more than one mod carries ext_payload (m 1, n 1)', both)


@row('check', '<><> and <><> overlap')
def _(B):
    lo = B.dev.areas['ddr'][0]

    def regions(a2):
        def f(d):
            edit_region('ra', lo, lo + 0x100)(d)
            d.append(B.other('n', resources={'regions': [{'name': 'rb', 'lo': a2, 'hi': a2 + 0x100}]}))
        return f
    return B.pair('m 1 region ra and n 1 region rb overlap', regions(lo + 0x80), regions(lo + 0x100))


@row('check', '<> region <> is in the <> area, which core <> or newer lends; this build has core <>',
     device='digitakt-mk1')
def _(B):
    lo = B.dev.areas['lend'][0]                 # the delay's line, which core 5.0 lends an audio owner
    return B.pair('m 1 region r is in the lend area, which core 5.0 or newer lends; this build has core 1',
                  edit_region('r', lo, lo + 0x100),
                  lambda d: (edit_region('r', lo, lo + 0x100)(d), d[0].update(version='5.0')))


@row('common_checks', 'mod <> is given <> times')
def _(B):
    return B.pair('mod m is given 2 times', lambda d: d.append(copy.deepcopy(d[1])))


@row('common_checks', '<> requires <>')
def _(B):
    return B.pair('m 1 requires nothing', lambda d: d[1].update(requires=['core', 'nothing']))


@row('common_checks', '<> conflicts with <>')
def _(B):
    return B.pair('m 1 conflicts with core', lambda d: d[1].update(conflicts=['core']),
                  lambda d: d[1].update(conflicts=['nobody']))


@row('common_checks', '<> <> and <> <> overlap (0x<>-0x<>)')
def _(B):
    def other(at):
        return lambda d: d.append(B.other('n', sites=[B.site(at, 4)]))
    return B.pair('m 1 site 0x%08x and n 1 site 0x%08x overlap (0x%08x-0x%08x)'
                  % (B.at(0x1000), B.at(0x1004), B.at(0x1004), B.at(0x1006)),
                  other(B.at(0x1004)), other(B.at(0x1006)))


@row('common_checks', '<> and <> both claim <>')
def _(B):
    def claims(a, b):
        def f(d):
            d[1].update(resources={'names': [a]})
            d.append(B.other('n', resources={'names': [b]}))
        return f
    return B.pair('m 1 and n 1 both claim x', claims('x', 'x'), claims('x', 'y'))


@row('common_checks', '<> site 0x<> is inside 0x<>-0x<>, <>: protected on the <>')
def _(B):
    lo, hi, _why = B.dev.protected[0]

    def site(at):
        return lambda d: d[1].update(sites=[B.site(at, 4)])
    return B.pair('m 1 site 0x%08x is inside 0x%08x-0x%08x' % (lo, lo, hi), site(lo), site(lo - 4))


@row('check', '<>: <> links to 0x<>, inside 0x<>-0x<>, <>: no mod may link to it on the <>',
     'analog-rytm-mk1')
def _(B):
    lo, hi, _why = B.dev.no_link[0]

    def sym(v):
        return lambda d: d[1]['symbols'].update(flash=['abs', v])
    return B.pair('m 1: symbol flash links to 0x%08x, inside 0x%08x-0x%08x' % (lo, lo, hi),
                  sym(lo), sym(hi))


@row('common_checks', '<> site 0x<> writes into 0x<>-0x<>, which stays stock on the <>: <>')
def _(B):
    lo, hi, _why = B.dev.keep[0]

    def site(at):
        return lambda d: d[1].update(sites=[B.site(at, 4)])
    return B.pair('m 1 site 0x%08x writes into 0x%08x-0x%08x, which stays stock on the Octatrack'
                  % (lo, lo, hi), site(lo), site(hi))


@row('common_checks', '<> site 0x<>: the stock bytes are not the ones it expects')
def _(B):
    return B.pair('m 1 site 0x%08x: the stock bytes are not the ones it expects' % B.at(0x1000),
                  lambda d: d[1]['sites'][0].update(stock_sha256=sha(b'not stock')))


@row('common_checks', '<> site 0x<>: <>')
def _(B):
    def code(n, new):
        return lambda d: d[1].update(sites=[B.site(B.at(0x1000), n, 'code', new)])
    return B.pair('m 1 site 0x%08x: ends mid-instruction' % B.at(0x1000), code(3, '4e71ff'),
                  code(4, '4e714e71'))


@row('common_checks', '<>: requires converter <> (target is <>)', 'digitakt-mk1')
def _(B):
    return B.pair("m 1: requires converter 'taktone' (target is stock)",
                  lambda d: d[1].update(converter='taktone'))


# ---- the copied-block rules --------------------------------------------------------------------------

def copied_block(B, site):
    at = B.at(0x2000)

    def f(d):
        d[1]['copied'] = [{'lo': '0x%08x' % at, 'hi': '0x%08x' % (at + 0x40), 'to': '0x%08x' % B.at(0x3000)}]
        d.append(B.other('n', sites=[site]))
    return f


@row('_copied_rules', "<> site 0x<>: data inside <>'s copied block")
def _(B):
    return B.pair("n 1 site 0x%08x: data inside m 1's copied block" % B.at(0x2000),
                  copied_block(B, B.site(B.at(0x2000), 4)), copied_block(B, B.site(B.at(0x2100), 4)))


@row('_copied_rules', "<> site 0x<>: <> at 0x<> is PC-relative, inside <>'s copied block")
def _(B):
    at = B.at(0x2000)
    return B.pair("is PC-relative, inside m 1's copied block",
                  copied_block(B, B.site(at, 4, 'code', '60000010')),
                  copied_block(B, B.site(at, 4, 'code', '4e714e71')))


@row('_copied_rules', '<> site 0x<>: its new bytes are not whole instructions')
def _(B):
    at = B.at(0x2000)
    return B.pair('n 1 site 0x%08x: its new bytes are not whole instructions' % at,
                  copied_block(B, B.site(at, 4, 'code', '4ef90000')),
                  copied_block(B, B.site(at, 4, 'code', '4e714e71')))


# ---- the link's own: the layout, the budgets, the relocations ---------------------------------------------

@row('link', 'no mods')
def _(B):
    return [('no mods', lambda: link.link([], B.img))], B.plain()


@row('link', 'the stock main OS is not <> <>')
def _(B):
    def other(img):
        return lambda: link.link([link.Mod2(d, d['id']) for d in B.plain()], img)
    return [('the stock main OS is not Octatrack SYN', other(B.img[:-2] + b'\x00\x00'))], B.plain()


@row('link', 'the mods do not combine:\n  <>')
def _(B):
    return B.pair('the mods do not combine:\n  m 1 imports ghost, which no given mod exports',
                  lambda d: d[1].update(imports=['core_fn', 'ghost']))


@row('link', 'the mods need RAM to 0x<>, past 0x<> (<> bytes over)<>')
def _(B):
    room = B.dev.ddr[1] - B.dev.ddr[0]
    return B.pair(', past 0x%08x (' % B.dev.ddr[1],
                  lambda d: d[1]['sections']['.bss'].update(size=room + 16),
                  lambda d: d[1]['sections']['.bss'].update(size=room - 4096))


def payload(n, fill='a5'):
    return {'.payload': {'align': 4, 'len': n, 'parts': [['hex', fill * n]]}}


def keeps_payloads(d):
    d[0]['collections']['core_payloads'] = {'entry': 12}


@row('link', '<> carr<> a payload, which <> does not keep (no table <> of <>-byte entries)')
def _(B):
    def bad(d):
        d[1]['sections'].update(payload(64))

    def good(d):
        bad(d)
        keeps_payloads(d)
    return B.pair('m carries a payload, which core 1 does not keep (no table core_payloads of 12-byte entries)',
                  bad, good)


@row('Mod2.__init__', '<> .payload: its bytes do not match its sha256')
def _(B):
    import hashlib

    def with_sha(digest):
        def f(d):
            d[1]['sections'].update(payload(64))
            d[1]['sections']['.payload']['sha256'] = digest
            keeps_payloads(d)
        return f
    return B.pair('m .payload: its bytes do not match its sha256', with_sha('00' * 32),
                  with_sha(hashlib.sha256(bytes.fromhex('a5' * 64)).hexdigest()))


@row('link', 'the payloads (<> bytes) and the mods need RAM to 0x<>, past 0x<> (<> bytes over): the area has '
             'room for <> bytes of payload')
def _(B):
    room = B.dev.ddr[1] - B.dev.ddr[0]

    def size(n):
        def f(d):
            keeps_payloads(d)
            d[1]['sections'].update(payload(n, '00'))
        return f
    return B.pair('the payloads (%d bytes) and the mods need RAM to ' % (room + 16), size(room + 16), size(room - 4096))


@row('link', 'the payloads of <> and <> have the same id (0x<>)')
def _(B):
    def two(second):            # "porbxw" and "puscra": the same FNV-1a hash
        def f(d):
            keeps_payloads(d)
            d[1]['sections'].update(payload(64))
            d.append(B.other(second, sections=dict(B.other(second)['sections'], **payload(32))))
            d[1]['id'] = 'porbxw'
            d[1]['symbols'] = {'fn_porbxw': ['.run', 0]}
            d[1]['contribute'][0]['relocs'][0][2] = 'sym:fn_porbxw'
            d[1]['sites'][0]['relocs'][0][2] = 'sym:fn_porbxw'
        return f
    return B.pair('the payloads of porbxw and puscra have the same id (0x', two('puscra'), two('puscrb'))


@row('link', '.fast code needs SRAM to 0x<>, past 0x<>', device='digitakt-mk1')
def _(B):
    room = B.dev.sram_code[1] - B.dev.sram_code[0]

    def fast(n):
        def f(d):
            d[0]['collections']['fa_copies'] = {'entry': 16}
            d[1]['sections']['.fast'] = {'align': 4, 'len': n, 'parts': [['hex', '4e71' * (n // 2)]]}
        return f
    return B.pair('.fast code needs SRAM to 0x%08x, past 0x%08x' % (B.dev.sram_code[0] + room + 4,
                                                                       B.dev.sram_code[1]),
                  fast(room + 4), fast(room))


@row('link', '<>: a jsr/jmp at 0x<> goes to the odd address 0x<> (align the code: .balign 2 at the start of '
     'each .run section)', device='digitakt-mk1')
def _(B):
    def target(at):
        return lambda d: d[1]['symbols'].update(fn_m=['.run', at])
    return B.pair('m 1 site 0x%08x: a jsr/jmp at 0x%08x goes to the odd address 0x' % (B.at(0x1000), B.at(0x1000)),
                  target(1), target(2))


external('link', 'the DSP code for payload <> needs P words to 0x<>, past the <> words <> frees (<> over)',
         'tests/test_octatrack.py', 'the DSP code for payload A needs P words to 0x00bd9')


@row('link.resolve', '<>: <> refers to its empty section <>')
def _(B):
    return B.pair('m 1: .run+0x0 refers to its empty section .fast',
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'sec:.fast', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'sec:.run', 0]]))


@row('link.resolve', '<>: <> refers to <>, which nothing defines')
def _(B):
    return B.pair('m 1: .run+0x0 refers to ghost, which nothing defines',
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'sym:ghost', 0]]),
                  lambda d: d[1].update(relocs=[['.run', 0, 'abs32', 'sym:fn_m', 0]]))


external('link.place', '<>: <> is a <> reference to a <> address', 'tests/test_octatrack.py',
         ('is a DSP reference to a ', 'is a ColdFire reference to a DSP address'))
external('put_reloc', '<>: a DSP address out of range (0x<>)', 'tests/test_octatrack.py',
         'a DSP address out of range (0x1000000)')


@row('put_reloc', '<>: a 16-bit PC-relative reference spans <> bytes')
def _(B):
    def far(at):
        def f(d):
            d[1]['sections']['.run'] = {'align': 4, 'len': 40000, 'parts': [['hex', '4e71' * 20000]]}
            d[1]['symbols']['far'] = ['.run', at]
            d[1]['relocs'] = [['.run', 0, 'pc16', 'sym:far', 0]]
        return f
    return B.pair('.run+0x0: a 16-bit PC-relative reference spans 39996 bytes', far(39996), far(30000))


@row('link', '<> site 0x<> after relocation: <>')
def _(B):
    def new(hexbytes):
        return lambda d: d[1].update(sites=[B.site(B.at(0x1000), 4, 'code', hexbytes)])
    return B.pair('m 1 site 0x%08x after relocation: 0x%08x does not decode' % (B.at(0x1000), B.at(0x1000)),
                  new('ffffffff'), new('4e714e71'))


@row('link', 'the linked mods break a rule:\n  <>')
def _(B):
    def new(hexbytes):
        return lambda d: d[1].update(sites=[B.site(B.at(0x1000), 4, 'code', hexbytes)])
    return B.pair('the linked mods break a rule:\n  m 1 site', new('ffffffff'), new('4e714e71'))


# ---- mod storage (the Analog Rytm MKII keeps it) ----------------------------------------------------------

def keeper(B, ids=True):
    c = B.core(imports=['__store_gen', '__store_gen2'])
    if ids:
        c['collections']['core_store_ids'] = {'entry': 4}
    return c


def storing(B, sym='st_a', ident='m'):
    return B.other(ident, storage=[{'sym': sym, 'scope': 'project', 'bits': 4}])


@row('link', '<> declare<> mod storage, which <> does not keep', device='analog-rytm-mk2')
def _(B):
    return [('m declares mod storage, which core 1 does not keep', [B.core(), storing(B)])], \
        [keeper(B), storing(B)]


@row('link', "the mods' extension fields need <> bits of a record, past what <> keeps (no table <>)",
     device='analog-rytm-mk2')
def _(B):
    # core-ar2 0.28: a field from a record's bit 65536 needs the table core_ext_fields
    far = B.other('m', storage=[{'sym': 'st_w', 'scope': 'project', 'bits': 4, 'inline': False, 'offset': 65536}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    ext['sections']['.bss'] = {'align': 4, 'size': 8}
    wide = copy.deepcopy(ext)
    wide['collections']['core_ext_fields'] = {'entry': 12}
    return [("the mods' extension fields need 65540 bits of a record, past what core 1 keeps (no table "
             "core_ext_fields)", [ext, far])], [wide, far]


@row('link', '<> declare<> lockable parameters, which <> does not keep (no table <>)', device='analog-rytm-mk2')
def _(B):
    locking = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lock': True}])
    codes = keeper(B)
    codes['collections']['core_lock_codes'] = {'entry': 8}
    return [('m declares lockable parameters, which core 1 does not keep (no table core_lock_codes)',
             [keeper(B), locking])], [codes, locking]


@row('link', "<> declare<> lockable kit fields (the FX track's), which <> does not keep", device='analog-rytm-mk2')
def _(B):
    # a lockable kit field needs a core that keeps the FX track's parameters (it imports core_fx_lfo_dst)
    kit = B.other('m', storage=[{'sym': 'st_k', 'scope': 'kit', 'bits': 4, 'lock': True}])
    codes = keeper(B)
    codes['collections']['core_lock_codes'] = {'entry': 8}
    fx = keeper(B)
    fx['imports'] = fx['imports'] + ['core_fx_lfo_dst']
    fx['collections']['core_lock_codes'] = {'entry': 8}
    return [("m declares lockable kit fields (the FX track's), which core 1 does not keep", [codes, kit])], \
        [fx, kit]


@row('link', '<> give<> lockable parameters CCs, which <> does not keep (no table <>)', device='analog-rytm-mk2')
def _(B):
    cc = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lock': True, 'cc': True}])
    codes = keeper(B)
    codes['collections']['core_lock_codes'] = {'entry': 8}
    both = keeper(B)
    both['collections'].update({'core_lock_codes': {'entry': 8}, 'core_lock_ccs': {'entry': 8}})
    return [('m gives lockable parameters CCs, which core 1 does not keep (no table core_lock_ccs)',
             [codes, cc])], [both, cc]


@row('link', '<> give<> storage fields an init, which <> does not keep (no table <>)', device='analog-rytm-mk2')
def _(B):
    inited = B.other('m', storage=[{'sym': 'st_a', 'scope': 'kit', 'bits': 7, 'init': 100}])
    inits = keeper(B)
    inits['collections']['core_field_inits'] = {'entry': 4}
    return [('m gives storage fields an init, which core 1 does not keep (no table core_field_inits)',
             [keeper(B), inited])], [inits, inited]


@row('link', '<> mark<> storage fields as handles, which <> does not keep (no table <>)', device='analog-rytm-mk2')
def _(B):
    handled = B.other('m', storage=[{'sym': 'st_h', 'scope': 'project', 'bits': 16, 'handle': True}])
    handles = keeper(B)
    handles['collections']['core_handles'] = {'entry': 4}
    return [('m marks storage fields as handles, which core 1 does not keep (no table core_handles)',
             [keeper(B), handled])], [handles, handled]


@row('link', '<> declare<> <> storage fields, which <> does not keep (no extension storage)',
     device='analog-rytm-mk2')
def _(B):
    # "inline": true or false needs a core that keeps extension storage; "prefer" (the default) does not
    inl = B.other('m', storage=[{'sym': 'st_i', 'scope': 'sound', 'bits': 4, 'inline': True}])
    out = B.other('n', storage=[{'sym': 'st_o', 'scope': 'sound', 'bits': 4, 'inline': False}])
    pre = B.other('p', storage=[{'sym': 'st_p', 'scope': 'sound', 'bits': 4, 'inline': 'prefer'}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    return [('m declares inline storage fields, which core 1 does not keep (no extension storage)',
             [keeper(B), inl]),
            ('n declares extension storage fields, which core 1 does not keep (no extension storage)',
             [keeper(B), out])], [ext, inl, out, pre]


@row('link', '<> declare<> cold blobs ("cold": true), which <> does not keep<>', device='analog-rytm-mk2')
def _(B):
    # core-ar2 0.29: a cold blob needs a core that imports the cold layout's symbols
    cold = B.other('m', storage=[{'sym': 'st_c', 'scope': 'project', 'bytes': 600, 'cold': True}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    ext['collections']['core_ext_fields'] = {'entry': 12}
    both = copy.deepcopy(ext)
    both['imports'] = both['imports'] + ['__xcold1', '__xcold2']
    return [('m declares cold blobs ("cold": true), which core 1 does not keep (core-ar2 0.29 does)',
             [ext, cold])], [both, cold]


@row('link', '<> declare<> sample-scope storage ("scope": "sample"), which <> does not keep (core-ar2 0.30 does)',
     device='analog-rytm-mk2')
def _(B):
    # core-ar2 0.30: a sample-scope field needs a core that imports core_sample_ids, its slots' identities
    smp = B.other('m', storage=[{'sym': 'st_s', 'scope': 'sample', 'bits': 4}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    ext['collections']['core_ext_fields'] = {'entry': 12}
    both = copy.deepcopy(ext)
    both['imports'] = both['imports'] + ['core_sample_ids']
    return [('m declares sample-scope storage ("scope": "sample"), which core 1 does not keep (core-ar2 0.30 does)',
             [ext, smp])], [both, smp]


@row('link', '<> declare<> scene- or perf-scope storage ("scope": "scene" or "perf"), which <> does not keep '
          '(core-ar2 0.28 does)', device='analog-rytm-mk2')
def _(B):
    # core-ar2 0.28: a scene- or perf-scope field needs a core that keeps extension storage and exports
    # core_scene_moved (it moves the elements with stock's scene and performance edits)
    sc = B.other('m', storage=[{'sym': 'st_s', 'scope': 'scene', 'bits': 4}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    ext['collections']['core_ext_fields'] = {'entry': 12}
    both = copy.deepcopy(ext)
    both['symbols']['core_scene_moved'] = ['.bss', 0]
    both['exports'] = both['exports'] + ['core_scene_moved']
    both['sections'].setdefault('.bss', {'align': 4, 'size': 8})
    return [('m declares scene- or perf-scope storage ("scope": "scene" or "perf"), which core 1 does not keep '
             '(core-ar2 0.28 does)', [ext, sc])], [both, sc]


@row('link', '<> declare<> step-scope storage ("scope": "step"), which <> does not keep (core-a4mk2 0.14 does)',
     device='analog-rytm-mk2')
def _(B):
    # core-a4mk2 0.14: a step-scope field needs a core that keeps extension storage and exports core_step_moved
    # (it moves the elements with stock's step edits)
    st = B.other('m', storage=[{'sym': 'st_t', 'scope': 'step', 'bits': 4}])
    ext = keeper(B)
    ext['imports'] = ext['imports'] + ['__ext_ram']
    ext['collections']['core_ext_fields'] = {'entry': 12}
    ext['sections'].setdefault('.bss', {'align': 4, 'size': 8})
    ext['symbols']['core_scene_moved'] = ['.bss', 0]
    ext['exports'] = ext['exports'] + ['core_scene_moved']
    both = copy.deepcopy(ext)
    both['symbols']['core_step_moved'] = ['.bss', 4]
    both['exports'] = both['exports'] + ['core_step_moved']
    return [('m declares step-scope storage ("scope": "step"), which core 1 does not keep (core-a4mk2 0.14 does)',
             [ext, st])], [both, st]


@row('link', 'the mods declare <> <>-scope storage fields; <> keeps at most <>', device='analog-rytm-mk2')
def _(B):
    # core-ar2 0.28: core shadows one element of each scene- and perf-scope field (scenekeep.c SK_MAX)
    core = keeper(B)
    core['imports'] = core['imports'] + ['__ext_ram']
    core['collections']['core_ext_fields'] = {'entry': 12}
    core['sections'].setdefault('.bss', {'align': 4, 'size': 8})
    core['symbols']['core_scene_moved'] = ['.bss', 0]
    core['exports'] = core['exports'] + ['core_scene_moved']

    def n(k, per='scene'):
        return B.other('m', storage=[{'sym': 'st_%d' % i, 'scope': per, 'bits': 1} for i in range(k)])
    return [('the mods declare 33 scene-scope storage fields; core 1 keeps at most 32', [core, n(33)]),
            ('the mods declare 33 perf-scope storage fields; core 1 keeps at most 32', [core, n(33, 'perf')])], \
        [core, n(32)]


@row('link', '<> imports <> but declares no table <>', device='analog-rytm-mk2')
def _(B):
    # check() refuses a core that imports the generation symbols without the table, unless a mod
    # exports them (which the next fixture refuses): this is the linker's own account of it
    thief = B.other('n', symbols={'__store_gen': ['.run', 0], '__store_gen2': ['.run', 4]},
                    exports=['__store_gen', '__store_gen2'])
    return [('core 1 imports __store_gen but declares no table core_store_ids',
             [keeper(B, ids=False), storing(B), thief])], [keeper(B), storing(B)]


@row('check', '<> and <> both declare the storage field <>', device='analog-rytm-mk2')
def _(B):
    return [('m 1 and n 1 both declare the storage field st_a',
             [keeper(B), storing(B), storing(B, ident='n')])], \
        [keeper(B), storing(B), storing(B, 'st_b', 'n')]


@row('check', '<>: the storage field <> has the name of a symbol or table', device='analog-rytm-mk2')
def _(B):
    clash = storing(B, sym='fn_m')
    clash.update(exports=['fn_m'])
    return [('m 1: the storage field fn_m has the name of a symbol or table', [keeper(B), clash])], \
        [keeper(B), storing(B)]


@row('link', 'the storage field <> has the name of a symbol a mod exports', device='analog-rytm-mk2')
def _(B):
    thief = B.other('n', symbols={'__store_gen2': ['.run', 0]}, exports=['__store_gen2'])
    return [('the storage field __store_gen2 has the name of a symbol a mod exports',
             [keeper(B), storing(B), thief])], [keeper(B), storing(B)]


# ---- knob ids (the Analog Rytm MKII's core_params and core_param_locks, the profile's param_ids) ----------

def knobs(B):
    c = B.core()
    c['collections'].update({'core_params': {'entry': 4}, 'core_param_locks': {'entry': 4},
                             'core_knob_looks': {'entry': 4}, 'core_knob_faces': {'entry': 4},
                             'core_knob_flags': {'entry': 4}})
    return c


def answering(B, first, last, table='core_params', ident='m'):
    """A mod whose one entry in `table` answers for ids first..last."""
    d = B.other(ident)
    d['sections']['.run'] = {'align': 4, 'len': 8, 'parts': [['hex', '%08x%08x' % (first, last)]]}
    d['symbols'] = {'e_' + ident: ['.run', 0]}
    d['contribute'] = [{'to': table, 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:e_' + ident, 0]]}]
    return d


@row('id_problems', "<>: its <> entry takes ids <>..<>, and <>..<> are <>; a mod's own ids start at <>",
     device='analog-rytm-mk2')
def _(B):
    return [("m 1: its core_params entry takes ids 470..483, and 469..554 are core's lockable "
             "parameters' ids; a mod's own ids start at 555", [knobs(B), answering(B, 470, 483)]),
            ("m 1: its core_knob_faces entry takes ids 46..470, and 469..554 are core's lockable "
             "parameters' ids; a mod's own ids start at 555",
             [knobs(B), answering(B, 46, 470, 'core_knob_faces')])], \
        [knobs(B), answering(B, 560, 573), answering(B, 39, 46, 'core_knob_faces', 'n')]


@row('id_problems', "<>: its <> entry takes ids <>..<>; that table's ids start at <>", device='analog-rytm-mk2')
def _(B):
    return [("m 1: its core_param_locks entry takes ids 1..4; that table's ids start at 555",
             [knobs(B), answering(B, 1, 4, 'core_param_locks')]),
            ("m 1: its core_knob_looks entry takes ids 457..457; that table's ids start at 555",
             [knobs(B), answering(B, 457, 457, 'core_knob_looks')]),
            ("m 1: its core_knob_flags entry takes ids 67..67; that table's ids start at 555",
             [knobs(B), answering(B, 67, 67, 'core_knob_flags')])], \
        [knobs(B), answering(B, 1, 4), answering(B, 560, 561, 'core_knob_flags', 'n')]


@row('id_problems', '<> and <> both take ids <>..<> (<>, <>)', device='analog-rytm-mk2')
def _(B):
    return [('m 1 and n 1 both take ids 570..573 (core_params, core_param_locks)',
             [knobs(B), answering(B, 560, 573), answering(B, 570, 580, 'core_param_locks', 'n')]),
            ('m 1 and n 1 both take ids 573..573 (core_params, core_knob_looks)',
             [knobs(B), answering(B, 560, 573), answering(B, 573, 573, 'core_knob_looks', 'n')]),
            ('m 1 and n 1 both take ids 572..573 (core_params, core_knob_flags)',
             [knobs(B), answering(B, 560, 573), answering(B, 572, 580, 'core_knob_flags', 'n')])], \
        [knobs(B), both(B, 560, 573), answering(B, 574, 580, 'core_param_locks', 'n')]


def a4knobs(B):
    c = B.core()
    c['collections'].update({'core_params': {'entry': 4}, 'core_knob_looks': {'entry': 4}})
    return c


@row('id_problems', "<>: its <> entry takes ids <>..<>, and <>..<> are the +Drive mods' knob ids",
     device='analog-four-mk2')
def _(B):
    return [("m 1: its core_params entry takes ids 16380..16390, and 16384..32767 are the +Drive mods' "
             "knob ids", [a4knobs(B), answering(B, 0x3ffc, 0x4006)])], \
        [a4knobs(B), answering(B, 0x3ffc, 0x3fff)]


# ---- the build descriptor (core_desc, elekloader/desc.py) ------------------------------------------

def loader(d):
    """The plain mod `m` made a loader: it imports core_desc, so the build carries the descriptor."""
    d[1]['imports'] = d[1]['imports'] + ['core_desc']


@row('Mod2.__init__', '<>: table <> spare <> (0 to <>)', device='analog-rytm-mk2')
def _(B):
    return B.pair('core: table ev_x spare 4097 (0 to 4096)',
                  lambda d: d[0]['collections']['ev_x'].update(spare=4097),
                  lambda d: (d[0]['collections']['ev_x'].update(spare=4096), loader(d)))



@row('Mod2.__init__', '<>: table <> max <> (1 to <>)', device='analog-rytm-mk2')
def _(B):
    return B.pair('core: table ev_x max 0 (1 to 4096)',
                  lambda d: d[0]['collections']['ev_x'].update(max=0),
                  lambda d: (d[0]['collections']['ev_x'].update(spare=8, max=8), loader(d)))

@row('check', '<> exports <>, the name of the build descriptor the linker writes', device='analog-rytm-mk2')
def _(B):
    def thief(d):
        d[1]['symbols']['core_desc'] = ['.run', 4]
        d[1]['exports'] = ['core_desc']
    return B.pair('m 1 exports core_desc, the name of the build descriptor the linker writes', thief, loader)


@row('link', '<>: its entry for <> has the order <>; with a build descriptor an order is <> to <>',
     device='analog-rytm-mk2')
def _(B):
    def late(d):
        d[1]['contribute'][0]['order'] = 2147483647
    return B.pair('m 1: its entry for ev_x has the order 2147483647; with a build descriptor an order is '
                  '-2147483648 to 2147483646',
                  lambda d: (late(d), loader(d)), late)


def both(B, first, last):
    """One mod's core_params and core_param_locks entries for the same ids: allowed."""
    d = answering(B, first, last)
    d['contribute'].append(dict(d['contribute'][0], to='core_param_locks'))
    return d


def knobbed(B, count=4, ident='k', add=(0, 3), typ='abs32', short_add=1):
    """A mod with "knobs": count, whose core_param_locks entry answers for __knobs+add[0]..+add[1]
    and whose .run holds a 16-bit knob list entry, __knobs+short_add, at +8."""
    d = B.other(ident)
    d['knobs'] = count
    d['sections']['.run'] = {'align': 4, 'len': 12, 'parts': [['hex', '00' * 12]]}
    d['symbols'] = {'e_' + ident: ['.run', 0]}
    d['imports'] = ['core_fn', '__knobs']
    d['relocs'] = [['.run', 0, typ, 'sym:__knobs', add[0]], ['.run', 4, 'abs32', 'sym:__knobs', add[1]],
                   ['.run', 8, 'abs16', 'sym:__knobs', short_add]]
    d['contribute'] = [{'to': 'core_param_locks', 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:e_' + ident, 0]]}]
    return d


@row('Mod2.__init__', '<>: "knobs" is a count of knob ids, 0..<>', device='analog-rytm-mk2')
def _(B):
    def count(n):
        d = knobbed(B, 4)
        d['knobs'] = n
        return [knobs(B), d]
    return [('k: "knobs" is a count of knob ids, 0..1024', count(1025)),
            ('k: "knobs" is a count of knob ids, 0..1024', count('4'))], count(1024)


@row('Mod2.__init__', "<>: <> is the linker's (<>), not a symbol of a mod", device='analog-rytm-mk2')
def _(B):
    def own(sym):
        bad = knobbed(B)
        bad['symbols'][sym] = ['abs', 600]
        return [knobs(B), bad]
    return [("k: __knobs is the linker's (its first knob id), not a symbol of a mod", own('__knobs')),
            ("k: __machines is the linker's (its machine slots), not a symbol of a mod", own('__machines')),
            ("k: __pages is the linker's (its first page id), not a symbol of a mod", own('__pages'))], \
        [knobs(B), knobbed(B)]


def machined(B, ident='p', wants=(8,), slot_at=None):
    """A mod with "machine_knobs": wants, one core_machines entry per machine whose slot (+0) is
    __machines+i; slot_at: a literal slot instead, a claim by number (and no "machine_knobs")."""
    d = B.other(ident)
    n = len(wants) if slot_at is None else 1
    d['sections']['.run'] = {'align': 4, 'len': 4 * n,
                             'parts': [['hex', ('%08x' % slot_at) if slot_at is not None else '00' * 4 * n]]}
    d['symbols'] = {'e_%s_%d' % (ident, i): ['.run', 4 * i] for i in range(n)}
    if slot_at is None:
        d['machine_knobs'] = list(wants)
        d['imports'] = ['core_fn', '__machines']
        d['relocs'] = [['.run', 4 * i, 'abs32', 'sym:__machines', i] for i in range(n)]
    d['contribute'] = [{'to': 'core_machines', 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:e_%s_%d' % (ident, i), 0]]} for i in range(n)]
    return d


def machine_core(B, keep=False):
    c = keeper(B) if keep else B.core()
    c['collections']['core_machines'] = {'entry': 4}
    return c


@row('Mod2.__init__', '<>: "machine_knobs" is a list of up to <> machines, each the knobs it needs (0..<>)',
     device='analog-rytm-mk2')
def _(B):
    def wants(w):
        d = machined(B)
        d['machine_knobs'] = w
        return [machine_core(B), d]
    msg = 'p: "machine_knobs" is a list of up to 64 machines, each the knobs it needs (0..16)'
    return [(msg, wants([17])), (msg, wants(['8'])), (msg, wants(8)), (msg, wants([0] * 65))], wants([0])


@row('Mod2.__init__', '<>: "pages" is a count of page ids, 0..<>', device='analog-rytm-mk2')
def _(B):
    def count(n):
        d = B.other('m')
        d['pages'] = n
        return [B.core(), d]
    return [('m: "pages" is a count of page ids, 0..256', count(257)),
            ('m: "pages" is a count of page ids, 0..256', count('2'))], count(256)


@row('check', '<> asks for machine slots ("machine_knobs"), which the <> does not give mods')
def _(B):
    return B.pair('m 1 asks for machine slots ("machine_knobs"), which the Octatrack does not give mods',
                  lambda d: d[1].update(machine_knobs=[2]), lambda d: d[1].update(machine_knobs=[]))


@row('check', '<> asks for page ids ("pages"), which the <> does not give mods')
def _(B):
    return B.pair('m 1 asks for page ids ("pages"), which the Octatrack does not give mods',
                  lambda d: d[1].update(pages=2), lambda d: d[1].update(pages=0))


def pooled(B, ident='c', n=2, pool='smpl', add=None):
    """A mod with "pool_ids": {pool: n} whose .run holds __pool_<pool>+0..n-1 (abs32)."""
    d = B.other(ident)
    d['pool_ids'] = {pool: n}
    d['sections']['.run'] = {'align': 4, 'len': 4 * n, 'parts': [['hex', '00' * 4 * n]]}
    d['symbols'] = {'v_' + ident: ['.run', 0]}
    d['imports'] = ['core_fn', '__pool_' + pool]
    d['relocs'] = [['.run', 4 * i, 'abs32', 'sym:__pool_' + pool, i if add is None else add] for i in range(n)]
    return d


def pool_owner(B, ident='f', pools=None):
    d = B.other(ident)
    d['id_pools'] = pools if pools is not None else {'smpl': [1, 30]}
    return d


@row('Mod2.__init__', "<>: <> is the linker's (an id pool's ids), not a symbol of a mod")
def _(B):
    bad = pooled(B)
    bad['symbols']['__pool_x'] = ['.run', 0]
    return [("c: __pool_x is the linker's (an id pool's ids), not a symbol of a mod",
             [B.core(), pool_owner(B), bad])], [B.core(), pool_owner(B), pooled(B)]


@row('Mod2.__init__', '<>: "id_pools" maps a pool\'s name (letters, digits, _) to [first, last], ids 0..65535, at most <>')
def _(B):
    msg = 'f: "id_pools" maps a pool\'s name (letters, digits, _) to [first, last], ids 0..65535, at most 4096'
    return [(msg, [B.core(), pool_owner(B, pools={'smpl': [5, 4]})]),
            (msg, [B.core(), pool_owner(B, pools={'s-p': [1, 4]})]),
            (msg, [B.core(), pool_owner(B, pools={'smpl': [0, 4096]})]),
            (msg, [B.core(), pool_owner(B, pools={'smpl': ['1', 4]})])], \
        [B.core(), pool_owner(B, pools={'smpl': [0, 4095]})]


@row('Mod2.__init__', '<>: "pool_ids" maps a pool\'s name to the ids the mod asks for, 1..<>')
def _(B):
    def asks(v):
        d = pooled(B)
        d['pool_ids'] = v
        return [B.core(), pool_owner(B), d]
    msg = 'c: "pool_ids" maps a pool\'s name to the ids the mod asks for, 1..4096'
    return [(msg, asks({'smpl': 0})), (msg, asks({'smpl': '2'})), (msg, asks(['smpl']))], asks({'smpl': 2})


@row('check', '<> and <> both declare the id pool <>')
def _(B):
    return [('f 1 and g 1 both declare the id pool smpl',
             [B.core(), pool_owner(B), pool_owner(B, 'g'), pooled(B)])], \
        [B.core(), pool_owner(B), pool_owner(B, 'g', {'other': [1, 3]}), pooled(B)]


@row('check', '<> asks for ids from the pool <> ("pool_ids"), which no given mod declares')
def _(B):
    return [('c 1 asks for ids from the pool smpl ("pool_ids"), which no given mod declares',
             [B.core(), pooled(B)])], [B.core(), pool_owner(B), pooled(B)]


@row('check', '<> refers to <><> and asks for no ids from that pool ("pool_ids")')
def _(B):
    bad = pooled(B)
    bad['relocs'][1][3] = 'sym:__pool_other'
    bad['imports'].append('__pool_other')
    return [('c 1 refers to __pool_other and asks for no ids from that pool ("pool_ids")',
             [B.core(), pool_owner(B, pools={'smpl': [1, 3], 'other': [1, 3]}), bad])], \
        [B.core(), pool_owner(B), pooled(B)]


@row('check', 'the mods ask for <> ids from the pool <>, which has <> (<> declares <>..<>)')
def _(B):
    return [('the mods ask for 4 ids from the pool smpl, which has 3 (f 1 declares 1..3)',
             [B.core(), pool_owner(B, pools={'smpl': [1, 3]}), pooled(B), pooled(B, 'd')])], \
        [B.core(), pool_owner(B, pools={'smpl': [1, 4]}), pooled(B), pooled(B, 'd')]


@row('check', '<> asks for knob ids ("knobs"), which the <> does not give mods')
def _(B):
    return B.pair('m 1 asks for knob ids ("knobs"), which the Octatrack does not give mods',
                  lambda d: d[1].update(knobs=2), lambda d: d[1].update(knobs=0))


@row('check', '<>: <> is a <> reference to <>+<>; one takes abs32 or abs16 with an addend below its "<>" (<>)',
     device='analog-rytm-mk2')
def _(B):
    over = machined(B, wants=(4, 4))
    over['relocs'][1][4] = 2
    return [('c 1: .run+0x0 is a abs32 reference to __pool_smpl+2; one takes abs32 or abs16 with an addend '
             'below its "pool_ids" (2)', [B.core(), pool_owner(B), pooled(B, add=2)]),
            ('p 1: .run+0x4 is a abs32 reference to __machines+2; one takes abs32 or abs16 with an addend below '
             'its "machine_knobs" (2)', [machine_core(B), over]),
            ('k 1: .run+0x0 is a abs32 reference to __knobs+4; one takes abs32 or abs16 with an addend below '
             'its "knobs" (4)', [knobs(B), knobbed(B, 4, add=(4, 3))]),
            ('k 1: .run+0x0 is a pc32 reference to __knobs+0; one takes abs32 or abs16 with an addend below '
             'its "knobs" (4)', [knobs(B), knobbed(B, 4, typ='pc32')]),
            ('k 1: .run+0x8 is a abs16 reference to __knobs+-1; one takes abs32 or abs16 with an addend below '
             'its "knobs" (4)', [knobs(B), knobbed(B, 4, short_add=-1)])], \
        [knobs(B), knobbed(B, 5, add=(4, 4))]


@row('put_reloc', '<>: a 16-bit value out of range (<>)', device='analog-rytm-mk2')
def _(B):
    def short(tgt, add):
        d = knobbed(B)
        d['relocs'][2] = ['.run', 8, 'abs16', tgt, add]
        return [knobs(B), d]
    return [('.run+0x8: a 16-bit value out of range (%d)' % (0x47be0000), short('abs', 0x47be0000))], \
        short('abs', 0xFFFF)


# ---- the finished image against the stock one (link.image_problems) -------------------------------------------

def stray(B, at, n=1, spacing=1):
    """A copy of the stock image with `n` bytes inverted from `at`, `spacing` apart, and a tail."""
    img = bytearray(B.img)
    for i in range(n):
        img[at - B.dev.main_load + spacing * i] ^= 0xFF
    return bytes(img) + b'tail'


def refusal(B, img, declared=(), tail_at=None):
    """A function that raises image_problems' lines as one ModError, or returns."""
    def f():
        end = B.dev.main_load + len(B.img)
        bad = link.image_problems(B.dev, B.img, img, list(declared), end if tail_at is None else tail_at)
        if bad:
            raise ModError('\n'.join(bad))
    return f


@row('image_problems', 'the appended code starts at 0x<>, not at the end of the stock image, 0x<>')
def _(B):
    end = B.dev.main_load + len(B.img)
    return [('the appended code starts at 0x%08x, not at the end of the stock image, 0x%08x'
             % (end + 4, end), refusal(B, B.img + b'tail', tail_at=end + 4))], \
        refusal(B, B.img + b'tail', tail_at=end)


@row('image_problems', 'the linked image (<> bytes) is shorter than the stock main OS (<> bytes)')
def _(B):
    n = len(B.img)
    return [('the linked image (%d bytes) is shorter than the stock main OS (%d bytes)' % (n - 4, n),
             refusal(B, B.img[:-4]))], refusal(B, B.img + b'x')


@row('image_problems', '<> lies outside the stock image')
def _(B):
    end = B.dev.main_load + len(B.img)
    return [('a site lies outside the stock image', refusal(B, B.img, [(end - 8, end + 4, 'a site')]))], \
        refusal(B, B.img, [(end - 8, end, 'a site')])


@row('image_problems', '0x<>-0x<> differs from stock, and no site, DSP section or table of the mods declares it')
def _(B):
    at = B.at(0x4000)
    tail = ', and no site, DSP section or table of the mods declares it'
    return [('0x%08x-0x%08x differs from stock%s' % (at, at + 6, tail), refusal(B, stray(B, at, 6))),
            ('0x%08x-0x%08x differs from stock%s' % (at + 4, at + 6, tail),
             refusal(B, stray(B, at, 6), [(at, at + 4, 'a site')]))], \
        refusal(B, stray(B, at, 6), [(at - 2, at + 8, 'a site')])


@row('image_problems', '<> more runs of bytes differ from stock outside every declaration')
def _(B):
    return [('2 more runs of bytes differ from stock outside every declaration',
             refusal(B, stray(B, B.at(0x4000), 10, 16)))], refusal(B, B.img)


@row('image_problems', '0x<>-0x<> (<>) is not stock in the linked image')
def _(B):
    plo, phi, pwhy = B.dev.protected[0]
    klo, khi, kwhy = B.dev.keep[0]
    # the bytes are declared, as a site's would be, and still may not be a protected or kept range's
    return [('0x%08x-0x%08x (%s) is not stock in the linked image' % (plo, phi, pwhy),
             refusal(B, stray(B, plo + 8, 2), [(plo + 8, plo + 10, 'a site')])),
            ('0x%08x-0x%08x (%s) is not stock in the linked image' % (klo, khi, kwhy),
             refusal(B, stray(B, klo + 4, 2), [(klo + 4, klo + 6, 'a site')]))], \
        refusal(B, stray(B, plo - 16, 2), [(plo - 16, plo - 14, 'a site')])


# ---- the fixtures run ----------------------------------------------------------------------------------------

def run_rows(device_key):
    n, failed = 0, []
    with Bench(device_key) as B:
        for (fn, template), (key, make) in sorted(ROWS.items()):
            if key != device_key:
                continue
            cases, good = make(B)
            assert cases, (fn, template)
            for expect, bad in cases:
                got = B.run(bad)
                if got is None:
                    failed.append('%s %r: %r was accepted' % (fn, template, expect))
                elif expect not in got:
                    failed.append('%s %r: expected %r in:\n    %s' % (fn, template, expect, got))
            got = B.run(good)
            if got is not None:
                failed.append('%s %r: the must-pass fixture was refused:\n    %s' % (fn, template, got))
            n += 1
    assert not failed, '\n'.join(failed)
    return n


def test_octatrack_fixtures():
    assert run_rows('octatrack') > 40


def test_digitakt_fixtures():
    assert run_rows('digitakt-mk1') == 5


def test_analog_rytm_fixtures():
    assert run_rows('analog-rytm-mk2') == 30


def test_analog_rytm_mk1_fixtures():
    assert run_rows('analog-rytm-mk1') == 1


def test_the_lfo_destination_field_is_placed_only_with_an_lfo_field():
    """core_lfo_dst (core-ar2 0.8): a core that imports it gets a 7-bit sound field of its own in a
    build with a field declared "lfo": true, and the symbol 0 (no field) in a build whose fields are
    only lockable; an "lfo" field's code carries LFO_FLAG in core_lock_codes, a lockable one's not.
    "lfo" without "lock" is refused."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['core_lfo_dst']
        core['collections']['core_lock_codes'] = {'entry': 8}
        for lfo in (True, False):
            mod = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lock': True, 'lfo': lfo},
                                        {'sym': 'st_b', 'scope': 'sound', 'bits': 4, 'lock': True}])
            out = link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
            placed = [f for f in out.store['fields'] if f['sym'] == 'core_lfo_dst']
            codes = {(c['mod'], c['sym']): c['code'] for c in out.store['codes']}
            entries = [int.from_bytes(e[4:], 'big') for e in store.code_entries(out.store, [('m', 'st_a')] if lfo else [])]
            if lfo:
                assert placed == [{'mod': 'core', 'sym': 'core_lfo_dst', 'scope': 'sound',
                                   'offset': 0, 'bits': 7}], out.store['fields']
                assert sorted(entries) == sorted([codes[('m', 'st_a')] | store.LFO_FLAG, codes[('m', 'st_b')]])
            else:
                assert placed == [], out.store['fields']
                assert sorted(entries) == sorted(codes.values())
        mod = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lfo': True}])
        try:
            link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
        except ModError as e:
            assert 'only a lockable field ("lock": true) can be an LFO destination' in str(e), e
        else:
            raise AssertionError('"lfo" without "lock" was accepted')


def test_an_on_request_field_is_placed_only_while_a_mod_asks_for_it():
    """An "on_request" field (smpl-machines' sample tempo): not placed and its symbol 0 in a build where no
    mod's "storage_requests" names it, placed in one where one does or that has a Drive Loader; freed when the requester leaves (so it
    comes back in the same place), and a request for a field its mod does not declare is a note. On a
    lockable field "on_request" is refused, and so is a request that is not "mod-id:sym"."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        smpl = B.other('smpl', storage=[{'sym': 'sm_own', 'scope': 'project', 'bits': 4},
                                        {'sym': 'sm_tempo', 'scope': 'project', 'bits': 16, 'on_request': True}],
                       imports=['core_fn', 'sm_tempo'])
        smpl['relocs'] = [['.run', 0, 'abs32', 'sym:sm_tempo', 0]]
        client = B.other('client', storage_requests=['smpl:sm_tempo', 'smpl:sm_tempo', 'smpl:nope'])

        def build(*docs, lock=None):
            return link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in (core,) + docs], B.img, lock)

        def word(out):                          # smpl's relocated word: the field's descriptor, or 0
            at = out.layout['run_load'] - B.dev.main_load + out.layout['sections']['smpl .run'] - out.layout['ddr'][0]
            return int.from_bytes(out.image[at:at + 4], 'big')
        alone = build(smpl)
        assert alone.map['sm_tempo'] == 0 and word(alone) == 0
        assert [f['sym'] for f in alone.store['fields']] == ['sm_own'], alone.store['fields']
        asked = build(smpl, client, lock=alone.store)
        d = asked.map['sm_tempo']
        assert d != 0 and word(asked) == d and d >> 28 == 6, hex(d)
        assert 'client asks for the storage field smpl:nope, which smpl does not declare' in asked.store_notes
        out = build(smpl, lock=asked.store)
        assert out.map['sm_tempo'] == 0 and [f['sym'] for f in out.store['freed']] == ['sm_tempo']
        back = build(smpl, client, lock=out.store)
        assert back.map['sm_tempo'] == d and back.store['id'] == asked.store['id']
        # a build with a Drive Loader (it imports core_desc) places it unasked, for a mod loaded later
        loader = B.other('loader', imports=['core_desc'])
        loader['relocs'] = [['.run', 0, 'abs32', 'sym:core_desc', 0]]
        ready = build(smpl, loader, lock=alone.store)
        d = ready.map['sm_tempo']
        assert d != 0 and word(ready) == d and ready.store['id'] == asked.store['id']
        kept = build(smpl, loader, lock=asked.store)
        assert kept.map['sm_tempo'] == d and not kept.store['freed'] and kept.store['id'] == asked.store['id']
        for doc, text in (({'sym': 'x', 'scope': 'sound', 'bits': 4, 'lock': True, 'on_request': True},
                           'a field placed on request ("on_request": true) is not lockable'),
                          ({'sym': 'x', 'scope': 'sound', 'bits': 4, 'on_request': 1}, '"on_request" is true or false')):
            try:
                link.Mod2(B.other('bad', storage=[doc]), 'bad')
            except ModError as e:
                assert text in str(e), e
            else:
                raise AssertionError('accepted %r' % doc)
        for rq in (['smpl-sm_tempo'], 'smpl:sm_tempo', ['smpl:9x']):
            try:
                link.Mod2(B.other('bad', storage_requests=rq), 'bad')
            except ModError as e:
                assert 'storage request' in str(e) or '"storage_requests" is a list' in str(e), e
            else:
                raise AssertionError('accepted %r' % (rq,))


def test_a_field_declared_smooth_false_gets_smooth_off_in_its_code():
    """"smooth": false (core-ar2 0.9): the field's code carries SMOOTH_OFF in core_lock_codes, beside
    LFO_FLAG; "smooth": true and no "smooth" leave it out. The flag is not stored data, so the layout is
    the same either way. "smooth" without "lock" is refused."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['collections']['core_lock_codes'] = {'entry': 8}
        layouts = set()
        for smooth in (False, True, None):
            a = {'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lock': True, 'lfo': True}
            if smooth is not None:
                a['smooth'] = smooth
            mod = B.other('m', storage=[a, {'sym': 'st_b', 'scope': 'sound', 'bits': 4, 'lock': True}])
            m = link.Mod2(mod, 'm')
            out = link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
            codes = {(c['mod'], c['sym']): c['code'] for c in out.store['codes']}
            entries = sorted(int.from_bytes(e[4:], 'big')
                             for e in store.code_entries(out.store, [('m', 'st_a')], [('m', x) for x in m.rough]))
            want = codes[('m', 'st_a')] | store.LFO_FLAG | (store.SMOOTH_OFF if smooth is False else 0)
            assert entries == sorted([want, codes[('m', 'st_b')]]), (smooth, entries)
            layouts.add(store.layout_id(out.store))
        assert len(layouts) == 1, layouts
        mod = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'smooth': False}])
        try:
            link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
        except ModError as e:
            assert 'only a lockable field ("lock": true) is smoothed' in str(e), e
        else:
            raise AssertionError('"smooth" without "lock" was accepted')


def test_a_field_declared_mod_gets_route_flag_in_its_code():
    """"mod": true (core-ar2 0.9): the field is a velocity and aftertouch destination, and its code
    carries ROUTE_FLAG in core_lock_codes, beside LFO_FLAG; "mod": false and no "mod" leave it out. The
    flag is not stored data, so the layout is the same either way. "mod" without "lock" is refused."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['collections']['core_lock_codes'] = {'entry': 8}
        layouts = set()
        for routed in (True, False, None):
            a = {'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'lock': True, 'lfo': True}
            if routed is not None:
                a['mod'] = routed
            mod = B.other('m', storage=[a, {'sym': 'st_b', 'scope': 'sound', 'bits': 4, 'lock': True}])
            m = link.Mod2(mod, 'm')
            out = link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
            codes = {(c['mod'], c['sym']): c['code'] for c in out.store['codes']}
            entries = sorted(int.from_bytes(e[4:], 'big')
                             for e in store.code_entries(out.store, [('m', 'st_a')], (), [('m', x) for x in m.routes]))
            want = codes[('m', 'st_a')] | store.LFO_FLAG | (store.ROUTE_FLAG if routed else 0)
            assert entries == sorted([want, codes[('m', 'st_b')]]), (routed, entries)
            layouts.add(store.layout_id(out.store))
        assert len(layouts) == 1, layouts
        mod = B.other('m', storage=[{'sym': 'st_a', 'scope': 'sound', 'bits': 4, 'mod': True}])
        try:
            link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
        except ModError as e:
            assert 'only a lockable field ("lock": true) can be a velocity or aftertouch destination' in str(e), e
        else:
            raise AssertionError('"mod" without "lock" was accepted')


def test_a_lockable_kit_field_is_the_fx_tracks():
    """A lockable kit field (core-ar2 0.9) is the FX track's: with "lfo" the core's kit field
    core_fx_lfo_dst is placed (and core_lfo_dst is not, with no sound "lfo" field); its CC is never one
    stock uses on the FX channel, and a lockfile that gives it one is refused; "mod" is refused (the FX
    track has no velocity or aftertouch routes)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['core_fx_lfo_dst', 'core_lfo_dst']
        core['collections'].update({'core_lock_codes': {'entry': 8}, 'core_lock_ccs': {'entry': 8}})
        k = {'sym': 'st_k', 'scope': 'kit', 'bits': 7, 'lock': True, 'cc': True, 'lfo': True}
        # 23 sound fields with CCs take the pool up to 69, so 84 and 85 come next: the kit field skips them
        sounds = [{'sym': 'st_%d' % i, 'scope': 'sound', 'bits': 1, 'lock': True, 'cc': True} for i in range(23)]
        mod = B.other('m', storage=sounds + [k])
        out = link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
        placed = {(f['mod'], f['sym']) for f in out.store['fields']}
        assert ('core', 'core_fx_lfo_dst') in placed and ('core', 'core_lfo_dst') not in placed, placed
        taken = store._spec('analog-rytm-mk2')['fx_ccs_taken']
        cc = {(c['mod'], c['sym']): c['cc'] for c in out.store['ccs']}[('m', 'st_k')]
        assert cc not in taken and cc == 110, cc
        bad = copy.deepcopy(out.store)
        for c in bad['ccs']:
            if (c['mod'], c['sym']) == ('m', 'st_k'):
                c['cc'] = taken[0]
        try:
            store.check_lock(bad, 'analog-rytm-mk2')
        except ModError as e:
            assert 'a kit field with a CC stock uses on the FX channel' in str(e), e
        else:
            raise AssertionError('a kit field with CC %d was accepted' % taken[0])
        mod = B.other('m', storage=[dict(k, mod=True)])
        try:
            link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img)
        except ModError as e:
            assert 'cannot be a velocity or aftertouch destination: the FX track has no routes' in str(e), e
        else:
            raise AssertionError('"mod" on a kit field was accepted')


def test_a_field_with_an_init_gets_its_slot_and_a_new_place_when_the_init_changes():
    """"init" (core-ar2 0.10): a field with an init has its slot in core_field_inits in its
    descriptor's bits 16..21 and its init in the table, by slot; fields without one keep the
    descriptor they had. The lockfile keeps the init ("init", format 2), and a field whose init
    changes is a new field: new bits, a new layout ID, and a note that its data is dropped. An init
    the field's bits cannot hold, or more than 63 of them, is refused."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['collections'].update({'core_lock_codes': {'entry': 8}, 'core_field_inits': {'entry': 4}})

        def build(storage, lock=None):
            mod = B.other('m', storage=storage)
            return link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), mod)], B.img, lock=lock)
        plain = [{'sym': 'st_p', 'scope': 'sound', 'bits': 3}]
        a = {'sym': 'st_a', 'scope': 'sound', 'bits': 7, 'lock': True, 'init': 100}
        k = {'sym': 'st_k', 'scope': 'kit', 'bits': 7, 'init': 127}
        before = build(plain).store
        out = build(plain + [a, k], lock=before)
        assert (out.store['elekloader_store'], before['elekloader_store']) == (2, 1), (out.store, before)
        fields = {f['sym']: f for f in out.store['fields']}
        assert fields['st_a']['init'] == 100 and fields['st_k']['init'] == 127 and 'init' not in fields['st_p']
        desc = store.descriptors(out.store)
        assert desc[('m', 'st_a')] >> 16 & 63 == 1 and desc[('m', 'st_k')] >> 16 & 63 == 2, desc
        assert desc[('m', 'st_p')] == store.descriptors(before)[('m', 'st_p')]
        assert store.init_entries(out.store) == [(100).to_bytes(4, 'big'), (127).to_bytes(4, 'big')]
        assert any(int.from_bytes(e[:4], 'big') == desc[('m', 'st_a')] for e in store.code_entries(out.store))
        again, notes = store.allocate(out.store, [('m', 'st_p', 'sound', 3), ('m', 'st_a', 'sound', 7),
                                                  ('m', 'st_k', 'kit', 7)], 'analog-rytm-mk2', None,
                                      [('m', 'st_a')], (), {('m', 'st_a'): 100, ('m', 'st_k'): 127})
        assert again['id'] == out.store['id'], notes
        moved = build(plain + [dict(a, init=64), k], lock=out.store).store
        f = {g['sym']: g for g in moved['fields']}['st_a']
        assert f['init'] == 64 and f['offset'] != fields['st_a']['offset'], f
        assert moved['id'] != out.store['id'] and out.store['id'] in moved['ancestors']
        assert any(g['sym'] == 'st_a' and g['init'] == 100 for g in moved['freed']), moved['freed']
        _l, notes = store.allocate(out.store, [('m', 'st_p', 'sound', 3), ('m', 'st_a', 'sound', 7),
                                               ('m', 'st_k', 'kit', 7)], 'analog-rytm-mk2', None,
                                   [('m', 'st_a')], (), {('m', 'st_a'): 64, ('m', 'st_k'): 127})
        assert any('st_a (sound): changed its init' in n for n in notes), notes
        for bad, said in (([dict(k, init=128)], 'storage field st_k: init 128 (0 to 127'),
                          ([dict(k, init=-1)], 'storage field st_k: init -1'),
                          ([{'sym': 'g%d' % i, 'scope': 'project', 'bits': 1, 'init': 1} for i in range(64)],
                           'the mods give 64 storage fields an init; the core keeps at most 63')):
            try:
                build(bad)
            except ModError as e:
                assert said in str(e), e
            else:
                raise AssertionError('accepted: %s' % said)
        assert build([{'sym': 'g%d' % i, 'scope': 'project', 'bits': 1, 'init': 1} for i in range(63)])
        assert build([dict(k, init=0)]).store['elekloader_store'] == 1   # init 0 is no init


def test_a_field_with_an_offset_is_placed_there_and_stays_there():
    """"offset": the linker hands a mod's pinned fields to the allocator, which places them at their
    offset in a new lockfile and keeps them there when another mod's field makes the scope repack;
    a pin past the scope's room, or on another mod's pin, is refused."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)

        def build(mods, lock=None):
            return link.link([link.Mod2(d, d['id']) for d in [copy.deepcopy(core)] + mods], B.img, lock=lock)
        sc = B.other('sc', storage=[{'sym': 'sc_arp', 'scope': 'sound', 'bits': 10, 'offset': 30},
                                    {'sym': 'sc_tag', 'scope': 'sound', 'bits': 14, 'offset': 42}])
        first = build([sc]).store

        def where(lock):
            return {f['sym']: f['offset'] for f in lock['fields']}
        assert where(first) == {'sc_arp': 30, 'sc_tag': 42}, first
        other = B.other('o', storage=[{'sym': 'o_a', 'scope': 'sound', 'bits': 8},
                                      {'sym': 'o_b', 'scope': 'sound', 'bits': 9}])
        more = build([sc, other], lock=first).store
        assert where(more) == {'o_a': 0, 'o_b': 8, 'sc_arp': 30, 'sc_tag': 42}, more
        wide = B.other('o', storage=[{'sym': 'o_b', 'scope': 'sound', 'bits': 9},
                                     {'sym': 'o_c', 'scope': 'sound', 'bits': 14}])
        repacked = build([sc, wide], lock=more).store
        assert repacked['generation']['sound'] == more['generation']['sound'] + 1, repacked
        assert where(repacked) == {'o_b': 0, 'o_c': 9, 'sc_arp': 30, 'sc_tag': 42}, repacked
        for mods, said in (([B.other('sc', storage=[{'sym': 'sc_tag', 'scope': 'sound', 'bits': 14, 'offset': 50}])],
                            'sc: storage field sc_tag: offset 50 with 14 bits ends past the 56 bits of sound storage'),
                           ([sc, B.other('o', storage=[{'sym': 'o_x', 'scope': 'sound', 'bits': 4, 'offset': 40}])],
                            'the storage fields o_x (o, bits 40..43) and sc_tag (sc, bits 42..55) are both pinned on bits 42..43')):
            try:
                build(mods)
            except ModError as e:
                assert said in str(e), e
            else:
                raise AssertionError('accepted: %s' % said)


def test_the_image_check_refuses_a_protected_or_kept_byte_the_other_checks_let_through():
    """The checks that refuse a write to a protected or kept range run before the link. With them
    made to say nothing (as a bug in them would), the image check refuses the same site, so it
    cannot reach the file."""
    with Bench('octatrack') as B:
        plo = B.dev.protected[0][0]
        klo, khi, _w = B.dev.keep[0]
        for at in (plo + 8, klo, khi - 4):
            docs = B.plain()
            docs[1]['sites'] = [B.site(at, 4)]
            assert B.run(docs) is not None
            real_check, link.check = link.check, (lambda mods, image: [])
            try:
                got = B.run(docs)
            finally:
                link.check = real_check
            assert got is not None and 'is not stock in the linked image' in got, (hex(at), got)
        docs = B.plain()
        docs[1]['sites'] = [B.site(klo - 4, 4)]
        assert B.run(docs) is None


# ---- the list -----------------------------------------------------------------------------------------------

LOADER = {'_int', '_hex', 'resolve_target', 'parse_parts', 'parse_sites', 'parse_resources',
          'parse_needs_core', 'parse_converter', 'read_json', 'common_checks'}
FORMAT1 = {'Mod.__init__', 'check', 'blob_bytes', 'apply'}   # whole builds (format 1): test_patcher, test_octatrack


def _template(node):
    """A message's text with each field blanked, as the syntax gives it."""
    if isinstance(node, ast.Constant) and isinstance(node.value, str):
        return node.value
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Mod):
        return re.sub(r'%[-#0 +]*[0-9.]*[sdrxXa]', '<>', _template(node.left))
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Add):
        return _template(node.left) + _template(node.right)
    if isinstance(node, ast.JoinedStr):
        return ''.join(_template(v) if isinstance(v, ast.Constant) else '<>' for v in node.values)
    if isinstance(node, ast.IfExp):
        return _template(node.body) + '|' + _template(node.orelse)
    return '<>'


def messages(path):
    """-> [(function, template)] for every ModError(...) and bad.append/insert(...) in a file."""
    out, stack = [], []

    class V(ast.NodeVisitor):
        def visit_FunctionDef(self, n):
            stack.append(n.name)
            self.generic_visit(n)
            stack.pop()

        def visit_ClassDef(self, n):
            stack.append(n.name)
            self.generic_visit(n)
            stack.pop()

        def visit_Call(self, n):
            f = n.func
            name = f.id if isinstance(f, ast.Name) else (f.attr if isinstance(f, ast.Attribute) else '')
            owner = f.value.id if isinstance(f, ast.Attribute) and isinstance(f.value, ast.Name) else ''
            if (name == 'ModError' or (owner == 'bad' and name in ('append', 'insert'))) and n.args:
                arg = n.args[-1] if name == 'insert' else n.args[0]
                out.append(('.'.join(stack), _template(arg)))
            self.generic_visit(n)
    with open(os.path.join(ROOT, path), encoding='utf-8') as fh:
        V().visit(ast.parse(fh.read()))
    return out


def test_knob_ids_are_given_from_555_past_fixed_ids_and_written_as_abs32_and_abs16():
    import struct
    with Bench('analog-rytm-mk2') as B:
        fixed = answering(B, 555, 560, 'core_param_locks', 'f')     # a mod with fixed ids 555..560
        mods = [knobs(B), fixed, knobbed(B, 4, 'k', (0, 3), short_add=2), knobbed(B, 2, 'j', (0, 1))]
        out = link.link([link.Mod2(d, d['id']) for d in mods], B.img)
        assert out.knobs == {'j': [561, 2], 'k': [563, 4]}         # by mod id, past 555..560
        assert out.knob_notes == ['j: knob ids 561..562', 'k: knob ids 563..566']
        assert out.map['k:__knobs'] == 563 and out.store is None
        run = out.layout['sections']['k .run'] - out.layout['ddr'][0]
        at = out.layout['run_load'] - B.dev.main_load + run
        assert struct.unpack('>IIH', out.image[at:at + 10]) == (563, 566, 565)
        # the linked mods' ids are checked again: a run on another mod's ids is refused
        k = link.Mod2(mods[2], 'k')
        assert link.id_problems([k, link.Mod2(fixed, 'f')], B.img, {'k': 558}) == \
            ['k 1 and f 1 both take ids 558..560 (core_param_locks, core_param_locks)']


def test_extension_fields_go_to_their_items_records_with_the_cores_handle_stamp_and_ram():
    """core-ar2 0.28: a core that imports __ext_ram keeps a field in its item's extension record unless it is
    "inline"; the core's handle and stamp are placed inline, and the extension's RAM follows .bss (js/test/link.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram']
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        m = B.other('m', storage=[{'sym': 'st_x', 'scope': 'sound', 'bits': 4, 'inline': False},
                                  {'sym': 'st_i', 'scope': 'sound', 'bits': 4, 'inline': True}])
        out = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        assert [(f['mod'], f['sym'], f['scope'], f['offset'], f['bits']) for f in out.store['fields']] == [
            ('core', 'core_xh_sound', 'sound', 0, 12), ('m', 'st_i', 'sound', 12, 4),
            ('core', 'core_xh_kit', 'kit', 0, 9), ('core', 'core_xh_pattern', 'pattern', 0, 8),
            ('core', 'core_x_id', 'project', 0, 32), ('core', 'core_x_count', 'project', 32, 32),
            ('m', 'st_x', 'xsound', 0, 4)]
        assert out.store['elekloader_store'] == 3
        # inline fields alone: no extension, but every handle and the stamp all the same (decided 2026-12-09:
        # a +Drive mod's extension fields find them)
        m['storage'] = m['storage'][1:]
        plain = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        assert [f['sym'] for f in plain.store['fields']] == ['core_xh_sound', 'st_i', 'core_xh_kit', 'core_xh_pattern',
                                                             'core_x_id', 'core_x_count']
        assert plain.store['elekloader_store'] == 1
        b0, b1 = out.layout['bss']          # the records packed: a 1-byte record for each of 3224 sounds, rounded
        p0, p1 = plain.layout['bss']        # to 16; the map of 8 sectors; the clipboard's stash, a kit's 12 sounds
        assert b0 == p0 and b1 == ((p1 + 15) & ~15) + 3232 + 16 + 16 + store.EXT_RUN * 512   # rounded; the runs'


def test_scene_and_perf_scope_fields_are_the_kit_arrays_they_lay_out_as_flagged():
    """core-ar2 0.28: a "scene" or "perf" field is placed as a kit array of 12, with the same layout as one declared
    by hand; its core_ext_fields entry carries SCENE_FLAG or PERF_FLAG and the element width
    (js/test/store.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram']
        core['collections']['core_ext_fields'] = {'entry': 12}
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        core['symbols']['core_scene_moved'] = ['.bss', 0]
        core['exports'] = core['exports'] + ['core_scene_moved']
        sc = B.other('m', storage=[{'sym': 'st_s', 'scope': 'scene', 'bits': 7},
                                   {'sym': 'st_p', 'scope': 'perf', 'bits': 16}])
        out = link.link([link.Mod2(d, d['id']) for d in (core, sc)], B.img)
        got = {f['sym']: (f['scope'], f.get('count'), f['bits']) for f in out.store['fields']}
        assert got['st_s'] == ('xkit', 12, 7) and got['st_p'] == ('xkit', 12, 16), got
        per = {('m', 'st_s'): 'scene', ('m', 'st_p'): 'perf'}
        ents = dict(zip([f['sym'] for f in out.store['fields'] if f['scope'][0] == 'x'],
                        store.field_entries(out.store, scenes=per)))
        assert ents['st_s'][:4] == bytes.fromhex('81400007') and ents['st_p'][:4] == bytes.fromhex('81200010'), ents
        assert all(e[1] & 0x60 == 0 for e in store.field_entries(out.store))     # no flags without scenes
        # the same arrays declared by hand keep their places and layout ID
        hand = B.other('m', storage=[{'sym': 'st_s', 'scope': 'kit', 'bits': 7, 'count': 12},
                                     {'sym': 'st_p', 'scope': 'kit', 'bits': 16, 'count': 12}])
        old = link.link([link.Mod2(d, d['id']) for d in (core, hand)], B.img).store
        moved = link.link([link.Mod2(d, d['id']) for d in (core, sc)], B.img, lock=old).store
        assert moved == old, (moved, old)
        for bad in ({'sym': 'st_x', 'scope': 'scene', 'bits': 4, 'count': 2},
                    {'sym': 'st_x', 'scope': 'perf', 'bytes': 4},
                    {'sym': 'st_x', 'scope': 'scene', 'bits': 4, 'lock': True},
                    {'sym': 'st_x', 'scope': 'perf', 'bits': 4, 'inline': True}):
            try:
                link.Mod2(B.other('m', storage=[bad]), 'm')
            except ModError as e:
                assert 'has one element a' in str(e), e
            else:
                raise AssertionError(bad)


def test_perf_and_step_scope_fields_with_a_core_that_keeps_no_scenes():
    """core-a4mk2 0.14 exports core_perf_moved and core_step_moved, not core_scene_moved: perf- and step-scope
    fields link, a step field as a track array of 64 flagged STEP_FLAG, and a scene-scope field is refused
    (js/test/link.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram']
        core['collections']['core_ext_fields'] = {'entry': 12}
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        core['symbols']['core_perf_moved'] = ['.bss', 0]
        core['symbols']['core_step_moved'] = ['.bss', 4]
        core['exports'] = core['exports'] + ['core_perf_moved', 'core_step_moved']
        m = B.other('m', storage=[{'sym': 'st_p', 'scope': 'perf', 'bits': 5},
                                  {'sym': 'st_t', 'scope': 'step', 'bits': 9}])
        out = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        got = {f['sym']: (f['scope'], f.get('count'), f['bits']) for f in out.store['fields']}
        assert got['st_p'] == ('xkit', 12, 5) and got['st_t'] == ('xtrack', 64, 9), got
        per = {('m', 'st_p'): 'perf', ('m', 'st_t'): 'step'}
        ents = dict(zip([f['sym'] for f in out.store['fields'] if f['scope'][0] == 'x'],
                        store.field_entries(out.store, scenes=per)))
        assert ents['st_p'][:4] == bytes.fromhex('81200005'), ents
        assert ents['st_t'][:4] == bytes([store.SCOPE_NUM['xtrack'] << 4 | 1, 0x10, 0, 9]), ents
        hand = B.other('m', storage=[{'sym': 'st_p', 'scope': 'kit', 'bits': 5, 'count': 12},
                                     {'sym': 'st_t', 'scope': 'track', 'bits': 9, 'count': 64}])
        old = link.link([link.Mod2(d, d['id']) for d in (core, hand)], B.img).store
        assert link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img, lock=old).store == old
        sc = B.other('m', storage=[{'sym': 'st_s', 'scope': 'scene', 'bits': 4}])
        try:
            link.link([link.Mod2(d, d['id']) for d in (core, sc)], B.img)
        except ModError as e:
            assert 'scene- or perf-scope storage' in str(e), e
        else:
            raise AssertionError('scene on a core with no scenes')
        try:
            link.Mod2(B.other('m', storage=[{'sym': 'st_x', 'scope': 'step', 'bits': 4, 'count': 3}]), 'm')
        except ModError as e:
            assert 'has one element a step' in str(e), e
        else:
            raise AssertionError('step with count')


def test_steps_true_is_the_step_scope_field_laid_out_and_flagged_the_same():
    """core-ar2: "steps": true on a track field is an alias of "scope": "step": the same lockfile, the same
    core_ext_fields entry; on another scope, or not true, it is refused (js/test/link.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram']
        core['collections']['core_ext_fields'] = {'entry': 12}
        core['sections']['.bss'] = {'align': 4, 'size': 4}
        core['symbols']['core_step_moved'] = ['.bss', 0]
        core['exports'] = core['exports'] + ['core_step_moved']
        scoped = B.other('m', storage=[{'sym': 'st_t', 'scope': 'step', 'bits': 9}])
        alias = B.other('m', storage=[{'sym': 'st_t', 'scope': 'track', 'bits': 9, 'steps': True}])
        a = link.link([link.Mod2(d, d['id']) for d in (core, scoped)], B.img).store
        b = link.link([link.Mod2(d, d['id']) for d in (core, alias)], B.img).store
        assert a == b, (a, b)
        ma, mb = link.Mod2(scoped, 'm'), link.Mod2(alias, 'm')
        assert getattr(ma, 'scenes', None) == getattr(mb, 'scenes', None) == {'st_t': 'step'},             (getattr(ma, 'scenes', None), getattr(mb, 'scenes', None))
        for bad in ({'sym': 'st_x', 'scope': 'kit', 'bits': 4, 'steps': True},
                    {'sym': 'st_x', 'scope': 'track', 'bits': 4, 'steps': 1}):
            try:
                link.Mod2(B.other('m', storage=[bad]), 'm')
            except ModError as e:
                assert '"steps": true is "scope": "step"' in str(e), e
            else:
                raise AssertionError('steps alias %r' % bad)


def test_cold_blobs_go_to_their_cold_scopes_with_a_kind_3_entry_and_the_cold_layout():
    """core-ar2 0.29: a "cold" byte blob is placed in cproject or cglobal, its core_ext_fields entry has kind 3 and
    its x scope's number, the linker gives __xcold1 and __xcold2, and the lockfile is format 4; a cold field takes
    none of the extension's RAM (js/test/link.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram', '__xcold1', '__xcold2']
        core['collections']['core_ext_fields'] = {'entry': 12}
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        m = B.other('m', storage=[{'sym': 'st_d', 'scope': 'project', 'bytes': 53000, 'cold': True},
                                  {'sym': 'st_g', 'scope': 'global', 'bytes': 100, 'cold': True}])
        out = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        cold = [(f['sym'], f['scope'], f['offset'], f['bytes']) for f in out.store['fields'] if f['sym'][:3] == 'st_']
        assert cold == [('st_d', 'cproject', 0, 53000), ('st_g', 'cglobal', 0, 100)], cold
        assert out.store['elekloader_store'] == 4
        assert store.field_entries(out.store) == [bytes.fromhex('c3000000' '00000000' '0000cf08'),
                                                  bytes.fromhex('93000000' '00000000' '00000064')]
        syms, _ = store.symbols(out.store, 'analog-rytm-mk2')
        assert syms['__xcold1'] == 53000 and syms['__xcold2'] == 1 << 24 | 1 << 16 | 100
        m['storage'] = []
        plain = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        (b0, b1), (p0, p1) = out.layout['bss'], plain.layout['bss']   # moved by the table's entry, no larger
        assert b1 == (p1 + 12 + 15) & ~15, (out.layout['bss'], plain.layout['bss'])   # (0.28) __ext_ram on 16


def test_sample_scope_fields_are_the_project_arrays_they_lay_out_as_flagged_with_the_identities_blob():
    """core-ar2 0.30: a "sample" field is placed as a project array of 127 ("bits") or a project blob of 127 times
    its bytes ("bytes", cold too), with the same layout ID as those declared by hand; its core_ext_fields entry
    carries SAMPLE_FLAG, and the core's core_sample_ids, 127 identities of 16 bytes, is placed with it
    (js/test/link.test.ts)."""
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram', '__xcold1', '__xcold2', 'core_sample_ids']
        core['collections']['core_ext_fields'] = {'entry': 12}
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        smp = B.other('m', storage=[{'sym': 'st_t', 'scope': 'sample', 'bits': 15},
                                    {'sym': 'st_d', 'scope': 'sample', 'bytes': 600, 'cold': True}])
        out = link.link([link.Mod2(d, d['id']) for d in (core, smp)], B.img)
        got = {f['sym']: (f['scope'], f.get('count'), f.get('bytes')) for f in out.store['fields']}
        assert got['st_t'] == ('xproject', 127, None) and got['st_d'] == ('cproject', None, 76200), got
        assert got['core_sample_ids'] == ('xproject', None, 2048), got
        ents = dict(zip([f['sym'] for f in out.store['fields'] if f['scope'][0] in 'xc'],
                        store.field_entries(out.store, [('m', 'st_t'), ('m', 'st_d')])))
        assert ents['st_t'][:4] == bytes.fromhex('c180000f') and ents['st_d'][:4] == bytes.fromhex('c3800000'), ents
        flagged = {f['sym'] for f, e in zip([f for f in out.store['fields'] if f['scope'][0] in 'xc'],
                                            store.field_entries(out.store, [('m', 'st_t'), ('m', 'st_d')]))
                   if e[1] & 0x80}
        assert flagged == {'st_t', 'st_d'}, flagged
        syms, _ = store.symbols(out.store, 'analog-rytm-mk2')
        assert syms['core_sample_ids'] >> 28 == 13       # a wide field: core_ext_fields' entry
        # a lockfile made from the same fields declared by hand (TempoSlice's) keeps their places and layout
        hand = B.other('m', storage=[{'sym': 'st_t', 'scope': 'project', 'bits': 15, 'count': 127},
                                     {'sym': 'st_d', 'scope': 'project', 'bytes': 76200, 'cold': True}])
        old = link.link([link.Mod2(d, d['id']) for d in (core, hand)], B.img).store
        moved = link.link([link.Mod2(d, d['id']) for d in (core, smp)], B.img, lock=old).store
        mine = [f for f in moved['fields'] if f['sym'] != 'core_sample_ids']
        assert mine == old['fields'] and moved['generation'] == old['generation'], (moved, old)
        for bad in ({'sym': 'st_x', 'scope': 'sample', 'bits': 4, 'count': 2},
                    {'sym': 'st_x', 'scope': 'sample', 'bytes': 20000}):
            try:
                link.link([link.Mod2(d, d['id']) for d in (core, B.other('m', storage=[bad]))], B.img)
            except ModError as e:
                assert 'sample-scope' in str(e), e
            else:
                raise AssertionError('refused: %r' % bad)


def test_the_descriptor_names_the_extension_for_the_drive_loader():
    """ABI 1.4: a core that imports __ext_ram and exports core_ext_layout (core-a4mk2 0.14's relayout) gets the
    extension record, which says where the extension's RAM
    starts, what the flashed layout takes there, and each extension scope's bits used and generation, so the
    Drive Loader can grow it up into the +Drive area (decided 2026-12-09). The place is kept, at size 0, when
    no field needs the extension; a core without extension storage, or one that keeps it but exports no
    core_ext_layout (core-ar2 0.28), has no record. A core with cold blobs (core-ar2 0.29) adds two rows."""
    from elekloader import desc
    with Bench('analog-rytm-mk2') as B:
        def grow_core(core):
            core['sections'] = dict(core['sections'], **{'.bss': {'size': 24}})
            core['symbols'] = dict(core['symbols'], core_ext_layout=['.bss', 0])
            core['exports'] = core['exports'] + ['core_ext_layout']

        def build(ext_field, grow=True):
            core, m, n = descriptor_mods(B)
            core['imports'] = core['imports'] + ['__ext_ram']
            if grow:
                grow_core(core)
            if ext_field:
                m['storage'] = m['storage'] + [{'sym': 'st_x', 'scope': 'sound', 'bits': 4, 'inline': False}]
            out = link.link([link.Mod2(d, d['id']) for d in (core, m, n)], B.img)
            return out, desc.decode(out.image, desc.find(out.image)[0])
        out, d = build(True)
        x = d['ext']
        assert d['abi'] == (1, 4) and x['ram'] == out.map['__ext_ram'] and x['sectors'] == store.EXT_SECTORS
        assert x['bytes'] == out.layout['bss'][1] - x['ram'] > 0
        assert dict((nm, (used, gen)) for nm, used, gen in x['scopes'])['xsound'][0] == 4
        assert [nm for nm, _u, _g in x['scopes']] == list(store.XSCOPES)
        core, m, n = descriptor_mods(B)             # core-ar2 0.29: a core with cold blobs, two more rows
        core['imports'] = core['imports'] + ['__ext_ram', '__xcold1', '__xcold2']
        grow_core(core)
        core['collections']['core_ext_fields'] = {'entry': 12}
        m['storage'] = m['storage'] + [{'sym': 'st_c', 'scope': 'global', 'bytes': 100, 'cold': True}]
        out = link.link([link.Mod2(x, x['id']) for x in (core, m, n)], B.img)
        sc = desc.decode(out.image, desc.find(out.image)[0])['ext']['scopes']
        assert [nm for nm, _u, _g in sc] == list(store.XSCOPES + store.CSCOPES)
        assert dict((nm, used) for nm, used, _g in sc)['cglobal'] == 800, sc
        out, d = build(False)
        assert d['ext']['bytes'] == 0 and d['ext']['ram'] == out.layout['bss'][1]
        assert all(used == 0 for _nm, used, _g in d['ext']['scopes'])
        out, d = build(True, grow=False)
        assert d['ext'] is None
        core, m, n = descriptor_mods(B)
        out = link.link([link.Mod2(x, x['id']) for x in (core, m, n)], B.img)
        assert desc.decode(out.image, desc.find(out.image)[0])['ext'] is None


def test_cold_blobs_on_the_analog_four_mk2():
    """core-a4mk2 0.15: the A4's cold blobs are placed as the Rytm's, and a core without the cold layout's
    symbols is refused naming core-a4mk2 0.15 (js/test/link.test.ts runs the Rytm's)."""
    with Bench('analog-four-mk2') as B:
        core = keeper(B)
        core['imports'] = core['imports'] + ['__ext_ram']
        core['collections']['core_ext_fields'] = {'entry': 12}
        m = B.other('m', storage=[{'sym': 'st_d', 'scope': 'project', 'bytes': 500000, 'cold': True},
                                  {'sym': 'st_g', 'scope': 'global', 'bytes': 32000, 'cold': True}])
        try:
            link.link([link.Mod2(d, d['id']) for d in (copy.deepcopy(core), m)], B.img)
        except ModError as e:
            assert str(e) == 'm declares cold blobs ("cold": true), which core 1 does not keep (core-a4mk2 0.15 does)', e
        else:
            raise AssertionError('a cold blob with a core that keeps none was not refused')
        core['imports'] = core['imports'] + ['__xcold1', '__xcold2']
        core['sections']['.bss'] = {'align': 4, 'size': 8}
        out = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        cold = [(f['sym'], f['scope'], f['offset'], f['bytes']) for f in out.store['fields'] if f['sym'][:3] == 'st_']
        assert cold == [('st_d', 'cproject', 0, 500000), ('st_g', 'cglobal', 0, 32000)], cold
        syms, _ = store.symbols(out.store, 'analog-four-mk2')
        assert syms['__xcold1'] == 500000 and syms['__xcold2'] == 1 << 24 | 1 << 16 | 32000
        m['storage'][1]['bytes'] = 32001
        try:
            link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        except ModError as e:
            assert 'cglobal' in str(e), e
        else:
            raise AssertionError('a cold blob past a global slot\'s room was not refused')



def test_knob_ids_on_the_analog_four_mk2_start_at_0x200_and_stay_below_the_drive_range():
    """The A4's flashed "knobs" runs come from 0x200 up, past fixed ids (the AE mods' 0x300..), and
    never reach 0x4000..0x7fff, the +Drive mods' (decided 2026-11-16)."""
    with Bench('analog-four-mk2') as B:
        def a4knobbed(count, ident):
            d = knobbed(B, count, ident)
            d['contribute'][0]['to'] = 'core_params'
            return d
        mods = [a4knobs(B), answering(B, 0x300, 0x306, 'core_params', 'f'), a4knobbed(4, 'k'),
                a4knobbed(0x100, 'j')]
        out = link.link([link.Mod2(d, d['id']) for d in mods], B.img)
        assert out.knobs == {'j': [0x200, 0x100], 'k': [0x307, 4]}
        big = [a4knobs(B), a4knobbed(1024, 'a'), a4knobbed(1024, 'b'), a4knobbed(1024, 'c'),
               a4knobbed(1024, 'd'), a4knobbed(1024, 'e'), a4knobbed(1024, 'g'), a4knobbed(1024, 'h'),
               a4knobbed(1024, 'i'), a4knobbed(1024, 'l'), a4knobbed(1024, 'n'), a4knobbed(1024, 'o'),
               a4knobbed(1024, 'p'), a4knobbed(1024, 'q'), a4knobbed(1024, 'r'), a4knobbed(1024, 'u'), a4knobbed(512, 's'),
               a4knobbed(4, 't')]
        try:
            link.link([link.Mod2(d, d['id']) for d in big], B.img)
        except ModError as e:
            assert 'ids 512..16383 have no run that long free' in str(e), e
        else:
            raise AssertionError('a run past 0x3fff was given')


def test_a_core_with_a_lockfile_keeps_the_knob_ids_from_build_to_build():
    with Bench('analog-rytm-mk2') as B:
        core = keeper(B)
        core['collections'].update(knobs(B)['collections'])

        def build(lock, *mods):
            return link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in (core,) + mods], B.img, lock)
        one = build(None, knobbed(B, 4, 'k'), knobbed(B, 2, 'j', (0, 1)))
        assert one.knobs == {'j': [555, 2], 'k': [557, 4]}
        assert one.store['knobs'] == [{'mod': 'j', 'first': 555, 'count': 2}, {'mod': 'k', 'first': 557, 'count': 4}]
        two = build(one.store, knobbed(B, 4, 'k'), knobbed(B, 3, 'a', (0, 2)))      # j out, a in: k keeps its ids
        assert two.knobs == {'a': [561, 3], 'k': [557, 4]}
        assert two.store['id'] == one.store['id'] and store.from_image(two.image)['knobs'] == two.store['knobs']
        three = build(two.store, knobbed(B, 4, 'k'), knobbed(B, 2, 'j', (0, 1)), knobbed(B, 3, 'a', (0, 2)))
        assert three.knobs == {'a': [561, 3], 'j': [555, 2], 'k': [557, 4]}
        assert three.knob_notes == ['j: back with knob ids 555..556']


def test_machines_by_count_take_the_best_fitting_slots_past_claims_by_number():
    """A mod's "machine_knobs" get the slot with the fewest knobs that has enough, then the lowest, past
    the slots mods claim by number (a core_machines entry naming its slot, or a machine:<n>
    resource); __machines+i is written as the i-th slot, abs32 and abs16."""
    import struct
    with Bench('analog-rytm-mk2') as B:
        claim = machined(B, 'h', slot_at=35)                    # hidden-machines unhides slot 35
        spare = B.other('s', resources={'names': ['machine:45']})
        p = machined(B, 'p', wants=(8, 4, 0))
        p['relocs'][1][2] = 'abs16'
        p['relocs'][1][1] = 4
        out = link.link([link.Mod2(d, d['id']) for d in (machine_core(B), claim, spare, p)], B.img)
        assert out.machines == {'p': [36, 48, 52]}
        assert out.machine_notes == ['p: machine 0 in slot 36', 'p: machine 1 in slot 48', 'p: machine 2 in slot 52']
        assert out.map['p:__machines+1'] == 48
        run = out.layout['sections']['p .run'] - out.layout['ddr'][0]
        at = out.layout['run_load'] - B.dev.main_load + run
        assert struct.unpack('>IHHI', out.image[at:at + 12]) == (36, 48, 0, 52)
        # the core of 0.12 and older gives 34..43 only; a ninth knob is never there
        old = machine_core(B)
        old['version'] = '0.12'
        out = link.link([link.Mod2(d, d['id']) for d in (old, machined(B, 'q', wants=(5, 3)))], B.img)
        assert out.machines == {'q': [43, 34]}
        try:
            link.link([link.Mod2(d, d['id']) for d in (machine_core(B), machined(B, 'q', wants=(9,)))], B.img)
            raise AssertionError('linked')
        except ModError as e:
            assert str(e) == 'q asks for a machine with 9 knobs, and no machine slot with that many is free'


def test_a_core_with_a_lockfile_keeps_the_machine_slots_from_build_to_build():
    with Bench('analog-rytm-mk2') as B:
        def build(lock, *mods):
            return link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in (machine_core(B, True),) + mods],
                             B.img, lock)
        one = build(None, machined(B, 'p', wants=(8,)), machined(B, 'd', wants=(8, 8)))
        assert one.machines == {'d': [35, 36], 'p': [37]}
        assert one.store['machines'][0] == {'mod': 'd', 'index': 0, 'slot': 35, 'knobs': 8}
        two = build(one.store, machined(B, 'p', wants=(8,)), machined(B, 'a', wants=(8,)))   # d out, a in
        assert two.machines == {'a': [38], 'p': [37]} and two.store['id'] == one.store['id']
        assert store.from_image(two.image)['machines'] == two.store['machines']
        three = build(two.store, machined(B, 'p', wants=(8,)), machined(B, 'd', wants=(8, 8)),
                      machined(B, 'a', wants=(8,)))
        assert three.machines == {'a': [38], 'd': [35, 36], 'p': [37]}
        assert three.machine_notes == ['d: machine 0 back in slot 35', 'd: machine 1 back in slot 36']
        # a claim by number on a slot the lockfile gives a machine of this build is refused, not moved
        try:
            build(three.store, machined(B, 'p', wants=(8,)), machined(B, 'h', slot_at=37))
            raise AssertionError('linked')
        except ModError as e:
            assert str(e).startswith('machine slot 37 is claimed by number, and the lockfile gives it to p\'s machine 0')
        # ...and a slot freed by a mod that left may be claimed by number
        four = build(three.store, machined(B, 'p', wants=(8,)), machined(B, 'h', slot_at=35))
        assert 'slot 35, freed by d, is claimed by number' in four.machine_notes


def test_page_ids_by_count_start_past_stocks_and_the_fixed_ones():
    """A mod's "pages" get a run of page ids from 12 (stock's are 0..11) past the ids mods'
    core_pages, core_page_fns and core_view_pages entries name themselves; __pages is the first."""
    import struct
    with Bench('analog-rytm-mk2') as B:
        core = B.core()
        core['collections'].update({'core_pages': {'entry': 4}, 'core_view_pages': {'entry': 4}})
        fixed = B.other('f')                                    # pages 12 and 14, the second on a key
        fixed['sections']['.run'] = {'align': 4, 'len': 16, 'parts': [['hex', '%08x%08x%08x%08x' % (12, 0, 8, 14)]]}
        fixed['symbols'] = {'pg': ['.run', 0], 'vp': ['.run', 8]}
        fixed['contribute'] = [{'to': 'core_pages', 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:pg', 0]]},
                               {'to': 'core_view_pages', 'data': '00000000', 'relocs': [[0, 'abs32', 'sym:vp', 0]]}]
        paged = B.other('p', pages=2, imports=['core_fn', '__pages'])
        paged['sections']['.run'] = {'align': 4, 'len': 8, 'parts': [['hex', '00' * 8]]}
        paged['relocs'] = [['.run', 0, 'abs32', 'sym:__pages', 0], ['.run', 4, 'abs32', 'sym:__pages', 1]]
        more = copy.deepcopy(paged)
        more['id'], more['pages'] = 'q', 1
        more['relocs'] = more['relocs'][:1]
        out = link.link([link.Mod2(d, d['id']) for d in (core, fixed, paged, more)], B.img)
        assert out.pages == {'p': [15, 2], 'q': [17, 1]} and out.map['p:__pages'] == 15
        run = out.layout['sections']['p .run'] - out.layout['ddr'][0]
        at = out.layout['run_load'] - B.dev.main_load + run
        assert struct.unpack('>II', out.image[at:at + 8]) == (15, 16)


def test_id_pools_hand_out_stable_ids_kept_in_the_lockfile():
    """A mod's "pool_ids" get the lowest unused ids of the pool another mod declares, written as
    the i-th id, and a lockfile keeps them: a mod that leaves keeps its ids until they run out."""
    import struct
    with Bench('analog-rytm-mk2') as B:
        def build(lock, *mods):
            return link.link([link.Mod2(copy.deepcopy(d), d['id']) for d in (keeper(B), pool_owner(B, pools={'smpl': [1, 4]})) + mods],
                             B.img, lock)
        one = build(None, pooled(B, 'p', 2), pooled(B, 'd', 1))
        assert one.pool_ids == {'smpl': {'d': [1], 'p': [2, 3]}}
        assert one.map['p:__pool_smpl+1'] == 3
        run = one.layout['sections']['p .run'] - one.layout['ddr'][0]
        at = one.layout['run_load'] - B.dev.main_load + run
        assert struct.unpack('>II', one.image[at:at + 8]) == (2, 3)
        two = build(one.store, pooled(B, 'p', 2), pooled(B, 'a', 1))          # d out: 1 is kept for it
        assert two.pool_ids == {'smpl': {'a': [4], 'p': [2, 3]}} and two.store['id'] == one.store['id']
        three = build(two.store, pooled(B, 'p', 2), pooled(B, 'a', 1), pooled(B, 'd', 1))
        assert three.pool_ids['smpl']['d'] == [1] and 'd: id 1 of pool smpl back' in three.pool_notes
        four = build(three.store, pooled(B, 'p', 2), pooled(B, 'a', 1), pooled(B, 'e', 1))    # d out, then full
        assert four.pool_ids['smpl']['e'] == [1] and 'pool smpl: ids freed by d given out again' in four.pool_notes


def test_std_and_native_mods_share_the_core_tables_through_its_std_map():
    """A std1 mod's subscriptions land in the table the core's map names for each standard event:
    a native table (= or prefix) beside a native mod's entries, or the core's own std table
    (thunk). The contribution keeps the standard name as its "event"."""
    with Bench('octatrack') as B:
        core = B.core(std={'ev_tick': 'ev_x', 'ev_key': 'std_key'})
        core['collections']['std_key'] = {'entry': 4}
        native = B.mod('n')
        std = B.mod('s', events='std1')
        std['contribute'] = [{'to': 'ev_tick', 'std': True, 'data': '00000000',
                              'relocs': [[0, 'abs32', 'sym:fn_s', 0]]},
                             {'to': 'ev_key', 'std': True, 'data': '00000000',
                              'relocs': [[0, 'abs32', 'sym:fn_s', 0]]}]
        mods = [link.Mod2(d, d['id']) for d in (core, native, std)]
        out = link.link(mods, B.img)
        assert out.tables['ev_x'][1] == 2 and out.tables['std_key'][1] == 1
        assert [(c['event'], c['to']) for c in mods[2].contribute] == [('ev_tick', 'ev_x'), ('ev_key', 'std_key')]
        # the same std mod with a core whose map lacks ev_key is refused; a native mod is not affected
        bare = B.core(std={'ev_tick': 'ev_x'})
        assert link.check([link.Mod2(d, d['id']) for d in (bare, native, std)], B.img) == \
            ['s 1 subscribes to ev_key, which core 1 does not map']


def test_every_refusal_has_a_fixture():
    found = set(messages('elekloader/link.py'))
    loader = [(fn, t) for fn, t in messages('elekloader/elemod.py')]
    found |= {(fn, t) for fn, t in loader if fn in LOADER}
    unknown = {fn for fn, _t in loader} - LOADER - FORMAT1
    assert not unknown, 'a refusal in %s: add it to LOADER, or to FORMAT1 if it is a whole build\'s' % sorted(unknown)
    named = set(ROWS) | set(EXTERNAL)
    assert not found - named, 'no fixtures for:\n  %s' % '\n  '.join(map(repr, sorted(found - named)))
    assert not named - found, 'fixtures for a message that is gone:\n  %s' % '\n  '.join(map(repr, sorted(named - found)))
    for key, (path, text) in EXTERNAL.items():
        with open(os.path.join(ROOT, path), encoding='utf-8') as fh:
            held = fh.read()
        for t in ([text] if isinstance(text, str) else text):
            assert t in held, '%s no longer holds %r (%r)' % (path, t, key)


def descriptor_mods(B, with_loader=True):
    """A core with mod storage, two tables (one a render table with 2 spare entries) and a
    storage table; `m`, which stores a field and (with_loader) imports core_desc; `n`, with entries
    at two orders and a site. For the descriptor's tests and js/tools/desc_vectors.py."""
    core = keeper(B)
    core['collections'].update({'ev_render_x': {'entry': 4, 'render': True, 'spare': 2},
                                'core_handles': {'entry': 4}})
    core['symbols']['core_zero'] = ['.boot', 0]
    core['exports'] = ['core_zero', 'core_fn']
    m = B.mod('m', storage=[{'sym': 'st_a', 'scope': 'kit', 'bits': 5}],
              resources={'names': ['sysex:7d']})
    if with_loader:
        m['imports'] = m['imports'] + ['core_desc']
        m['relocs'] = [['.run', 4, 'abs32', 'sym:core_desc', 0]]
        m['symbols']['drive_staging_size'] = ['abs', 0x80000]
        m['exports'] = ['drive_staging_size']
    n = B.mod('n')
    n['contribute'] = [{'to': 'ev_x', 'order': 10, 'data': '0000000000000000',
                        'relocs': [[0, 'abs32', 'sym:fn_n', 0], [4, 'abs32', 'sym:fn_n', 2]]},
                       {'to': 'ev_render_x', 'order': 60, 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:fn_n', 0]]}]
    n['sites'] = [B.jmp_site(B.at(0x1000), 'fn_n')]
    return [core, m, n]


def test_the_build_descriptor():
    """A mod that imports core_desc makes the linker write the build descriptor (desc.py) after the
    tables, with spare zero entries in each table more mods may join; it reads back as what was
    linked, and the same mods without that import link to the image they always did."""
    from elekloader import desc
    with Bench('analog-rytm-mk2') as B:
        out = link.link([link.Mod2(d, d['id']) for d in descriptor_mods(B)], B.img)
        plain = link.link([link.Mod2(d, d['id']) for d in descriptor_mods(B, False)], B.img)
        assert 'desc' not in plain.layout and b'ELKD' not in plain.image
        assert desc.SYM not in plain.map
        found = desc.find(out.image)
        assert len(found) == 1
        d = desc.decode(out.image, found[0])
        at, end = out.layout['desc']
        assert out.map['core_desc'] == at and found[0] == B.dev.image_end(B.rel) - B.dev.main_load \
            + out.layout['run_load'] - out.layout['boot'][0] + at - out.layout['ddr'][0]
        assert d['size'] == end - at and d['abi'] == (1, 4) and d['os'] == 'SYN'
        assert (d['family'], d['device_key']) == (2, 'analog-rytm-mk2')
        assert [(x['name'], x['kind'], x['flags'], len(x['exports'])) for x in d['modules']] == \
            [('core', 0, 0, 2), ('m', 2, 0, 1), ('n', 1, 1, 0)]
        assert d['modules'][0]['exports'] == [('core_fn', out.map['core_fn']), ('core_zero', out.map['core_zero'])]
        tabs = {t['name']: t for t in d['tables']}
        assert sorted(tabs) == sorted(out.tables)
        for c, (a, n, e) in out.tables.items():
            assert (tabs[c]['address'], tabs[c]['count'], tabs[c]['entry']) == (a, n, e), c
        assert out.map['ev_x_n'] == 3 and tabs['ev_x']['capacity'] == 3 + desc.SPARE
        assert tabs['ev_x']['entries'] == [(10, 2)] * 2 + [(50, 1)]
        assert tabs['ev_x']['flags'] == desc.F_MORE
        assert tabs['ev_render_x']['flags'] == desc.F_MORE | desc.F_RENDER
        assert (tabs['ev_render_x']['count'], tabs['ev_render_x']['capacity']) == (1, 3)
        ids = tabs['core_store_ids']             # open to the loader alone: the layout ID and 15 ancestors
        assert ids['flags'] == desc.F_LOADER and ids['count'] == 1 and ids['capacity'] == 1 + 16
        assert ids['entries'] == [(desc.LINKER_ORDER, 0)]
        assert tabs['core_handles']['flags'] == desc.F_LOADER and tabs['core_handles']['capacity'] == 32
        # ABI 1.2: the site map: n's site, the boot copier, the RAM image's copy and the trailer
        site = B.at(0x1000)
        taken = {k: (lo, hi, mi) for lo, hi, k, mi in d['sites']}
        assert len(d['sites']) == 4 and d['sites'] == sorted(d['sites'])
        assert taken[desc.SITE_SITE][0] == site and taken[desc.SITE_SITE][2] == 2
        assert taken[desc.SITE_BOOT] == (out.layout['boot'][0], out.layout['boot'][1], 0)
        assert taken[desc.SITE_RUN][:2] == (out.layout['run_load'], out.layout['run_load'] + out.layout['blob_len']
                                            - (out.layout['run_load'] - out.layout['boot'][0]))
        assert taken[desc.SITE_TRAILER][:2] == (d['storage']['trailer'][0], sum(d['storage']['trailer']))
        assert d['prelink'] == []
        assert 'taken 0x%08x' % site in desc.dump(d)
        assert d['claims'] == [(desc.CLAIM_NAME, 1, 'sysex:7d')]
        end = out.layout['bss'][1]           # the +Drive area: the rest of core 0.11's, from 4 KB
        assert d['area'] == (end, link._align(end, 0x1000), 0x47FFF000, 0, 0x80000)
        kit = [s for s in d['storage']['scopes'] if s[0] == 'kit'][0]
        assert kit[2] == 5 and kit[3] == 1
        tr = d['storage']['trailer']
        o = tr[0] - B.dev.main_load
        assert out.image[o:o + 8] == store.TRAILER and len(out.image) == o + tr[1]
        # each table: its entries, its zero entry and its spare zero entries, then the next one
        ddr = out.image[found[0] - (at - out.layout['ddr'][0]):]
        x = tabs['ev_x']
        o = x['address'] - out.layout['ddr'][0]
        assert ddr[o + 12:o + 4 * (x['capacity'] + 1)] == bytes(4 * (x['capacity'] - 2))
        # the loader's reference to core_desc is relocated to it
        run = out.layout['sections']['m .run'] - out.layout['ddr'][0]
        assert int.from_bytes(ddr[run + 4:run + 8], 'big') == at
        assert 'module 1 m 1 (loader)' in desc.dump(d)


def test_the_digitone_mk1_descriptor_has_a_drive_area():
    """On the Digitone mk1 a loader of +Drive mods (TELOS, github.com/elekloader/telos) gets what the
    flashed build leaves of core-dn1's linker area, from a 4 KB boundary (the profile's drive_align);
    with core 4.0 and newer that area ends at 0x44000000."""
    from elekloader import desc
    with Bench('digitone-mk1') as B:
        core = B.core(version='5.0')
        m = B.mod('m')
        m['imports'] = m['imports'] + ['core_desc']
        m['relocs'] = [['.run', 4, 'abs32', 'sym:core_desc', 0]]
        out = link.link([link.Mod2(d, d['id']) for d in (core, m)], B.img)
        d = desc.decode(out.image, desc.find(out.image)[0])
        end = out.layout['bss'][1]
        assert end < 0x44000000 - 0x100000
        assert d['area'] == (end, link._align(end, 0x1000), 0x44000000, 0, 0)


def test_the_build_descriptor_on_the_analog_four_mk2():
    """The Analog Four MKII's +Drive area (its profile's drive_align, 4 KB): what the flashed build
    leaves of core-a4mk2's linker area (core_ddr from 0.6, to 0x47C00000), from its RAM end rounded
    up; the whole of core_ddr, with no cap below the top. Its data container's ids are not known
    yet, so the descriptor names them 0."""
    from elekloader import desc
    with Bench('analog-four-mk2') as B:
        assert B.dev.drive_align == 0x1000
        out = link.link([link.Mod2(d, d['id']) for d in descriptor_mods(B)], B.img)
        d = desc.decode(out.image, desc.find(out.image)[0])
        assert d['device_key'] == 'analog-four-mk2' and (d['family'], d['device']) == (0, 0)
        assert out.layout['ddr'][0] == 0x45650000
        end = out.layout['bss'][1]
        assert d['area'] == (end, link._align(end, 0x1000), 0x47C00000, 0, 0x80000)


def test_the_build_descriptor_keeps_whole_orders():
    """ABI 1.1: each entry's order as a signed 32-bit number (core-ar2 0.13's screen handlers are at
    -1000000 and 1000000), the keys holding it to 0..65534 for a 1.0 reader; a 1.0 block's orders
    are its keys'. The order the linker keeps for itself is refused, as are orders past 32 bits."""
    import struct
    import zlib
    from elekloader import desc
    with Bench('analog-rytm-mk2') as B:
        docs = descriptor_mods(B)
        docs[2]['contribute'][0]['order'] = -1000000
        docs[2]['contribute'].append({'to': 'ev_x', 'order': 1000000, 'data': '00000000',
                                      'relocs': [[0, 'abs32', 'sym:fn_n', 0]]})
        out = link.link([link.Mod2(d, d['id']) for d in docs], B.img)
        at = desc.find(out.image)[0]
        d = desc.decode(out.image, at)
        x = {t['name']: t for t in d['tables']}['ev_x']
        assert x['entries'] == [(-1000000, 2)] * 2 + [(50, 1), (1000000, 2)], x['entries']
        blk = bytearray(out.image[at:at + d['size']])
        o_key = struct.unpack_from('>I', blk, o_tab_of(blk, 'ev_x') + 16)[0]
        assert struct.unpack_from('>4I', blk, o_key) == (2, 2, 50 << 16 | 1, 0xFFFE << 16 | 2)
        # the same block as ABI 1.0 wrote it: no orders, the keys' stand
        struct.pack_into('>H', blk, 6, 0)
        for i in range(struct.unpack_from('>H', blk, 0x24)[0]):
            struct.pack_into('>I', blk, struct.unpack_from('>I', blk, 0x30)[0] + 24 * i + 20, 0)
        struct.pack_into('>I', blk, 0x0c, 0)
        struct.pack_into('>I', blk, 0x0c, zlib.crc32(bytes(blk)) & 0xFFFFFFFF)
        old = desc.decode(bytes(blk))
        assert old['abi'] == (1, 0) and old['sites'] == [] and old['prelink'] == []
        assert {t['name']: t for t in old['tables']}['ev_x']['entries'] == [(0, 2)] * 2 + [(50, 1), (65534, 2)]
        assert {t['name']: t for t in old['tables']}['core_store_ids']['entries'] == [(desc.LINKER_ORDER, 0)]
        for bad in (desc.LINKER_ORDER, desc.ORDER_MIN - 1):
            docs = descriptor_mods(B)
            docs[2]['contribute'][0]['order'] = bad
            try:
                link.link([link.Mod2(d, d['id']) for d in docs], B.img)
            except ModError as e:
                assert 'with a build descriptor an order is -2147483648 to 2147483646' in str(e), e
            else:
                raise AssertionError('linked an order of %d' % bad)
        docs = descriptor_mods(B)
        docs[2]['contribute'][0]['order'] = desc.ORDER_MIN
        link.link([link.Mod2(d, d['id']) for d in docs], B.img)


def o_tab_of(blk, name):
    """The offset of the table record named `name` in a descriptor block."""
    import struct
    pool, ntab, o_tab = struct.unpack_from('>I', blk, 0x18)[0], struct.unpack_from('>H', blk, 0x24)[0], \
        struct.unpack_from('>I', blk, 0x30)[0]
    for i in range(ntab):
        n = struct.unpack_from('>I', blk, o_tab + 24 * i)[0]
        if bytes(blk[pool + n:blk.index(b'\0', pool + n)]).decode() == name:
            return o_tab + 24 * i
    raise KeyError(name)


def test_the_build_descriptor_opens_the_lock_tables_to_the_loader():
    """+Drive storage (descriptor ABI 1.2): the tables the linker fills from storage get spare entries
    the loader alone may fill (F_LOADER, not F_MORE): 32 lock codes and CCs, 32 inits held to 63 in
    all, the layout ID and 15 ancestors; core_lock_params gets 32 spare where its collection says
    none; a collection's "spare" still wins. Pre-link ranges come from the release's profile, and a
    copied block and the device's kept ranges are in the site map."""
    import dataclasses
    from elekloader import desc
    with Bench('analog-rytm-mk2') as B:
        docs = descriptor_mods(B)
        core = docs[0]
        core['collections'].update({'core_lock_codes': {'entry': 8}, 'core_lock_ccs': {'entry': 8},
                                    'core_field_inits': {'entry': 4}, 'core_lock_params': {'entry': 4}})
        docs[1]['storage'] = [{'sym': 'st_a', 'scope': 'kit', 'bits': 5},
                              {'sym': 'st_b', 'scope': 'sound', 'bits': 4, 'lock': True, 'cc': True, 'init': 3}]
        docs[2]['copied'] = [{'lo': hex(B.at(0x2000)), 'hi': hex(B.at(0x2010)), 'to': hex(B.at(0x2000))}]
        out = link.link([link.Mod2(d, d['id']) for d in docs], B.img)
        d = desc.decode(out.image, desc.find(out.image)[0])
        tabs = {t['name']: t for t in d['tables']}
        for name, n, spare in (('core_lock_codes', 1, 32), ('core_lock_ccs', 1, 32), ('core_field_inits', 1, 32),
                               ('core_store_ids', 1, 16)):
            t = tabs[name]
            assert (t['flags'], t['count'], t['capacity']) == (desc.F_LOADER, n, n + spare), (name, t)
        assert (tabs['core_lock_params']['flags'], tabs['core_lock_params']['capacity']) == (desc.F_MORE, 32)
        assert ('copied' in desc.dump(d)) and any(
            k == desc.SITE_COPIED and (lo, hi, mi) == (B.at(0x2000), B.at(0x2010), 2) for lo, hi, k, mi in d['sites'])
        # a collection's "spare" and "max" still decide
        core['collections']['core_lock_codes']['spare'] = 4
        core['collections']['core_field_inits']['max'] = 2
        out = link.link([link.Mod2(x, x['id']) for x in docs], B.img)
        d = desc.decode(out.image, desc.find(out.image)[0])
        tabs = {t['name']: t for t in d['tables']}
        assert tabs['core_lock_codes']['capacity'] == 5 and tabs['core_field_inits']['capacity'] == 2
        # the release's pre-link ranges
        rel = dataclasses.replace(B.rel, prelink=((B.at(0x10), B.at(0x40), desc.PRE_CODE, 'main'),
                                                  (B.at(0x80), B.at(0x90), desc.PRE_DATA, 'boot data')))
        mods = [link.Mod2(x, x['id']) for x in docs]
        for m in mods:
            m.rel = rel
        d = desc.decode(*(lambda o: (o.image, desc.find(o.image)[0]))(link.link(mods, B.img)))
        assert d['prelink'] == [(B.at(0x10), B.at(0x40), desc.PRE_CODE), (B.at(0x80), B.at(0x90), desc.PRE_DATA)]
        assert 'pre-link 0x%08x-0x%08x code' % (B.at(0x10), B.at(0x40)) in desc.dump(d)


def test_a_taktone_build_keeps_taktones_bytes_and_ram():
    """Device.for_converter('taktone'): a site within 32 bytes of a span Taktone rewrites is refused,
    and the same mods link as a plain Digitakt build; Taktone's startup call stays core's site;
    the linker's area ends at 0x47BE0000, where Taktone puts its payload; a release Taktone does
    not take is refused."""
    with Bench('digitakt-mk1') as B:
        tdev = B.dev.for_converter('taktone', B.dev.releases['1.53'])

        def build(at, n=4, kind='data', core='4.0'):
            docs = B.plain()
            docs[0]['version'] = core
            docs[1]['sites'] = [B.site(at, n, kind)]
            return [link.Mod2(d, d['id']) for d in docs]
        near = build(0x4008d5ae - 4)
        assert link.link(near, B.img).image is not None              # a Digitakt build: fine
        try:
            link.link(elemod.with_device(near, tdev), B.img)
            assert False, 'linked'
        except ModError as e:
            assert 'Taktone rewrites 0x4008d5ae' in str(e), e
        far = elemod.with_device(build(0x4008d5ae - 40), tdev)
        L = link.link(far, B.img)
        assert L.layout['ddr'][0] == 0x47bc0000 and L.layout['ddr_size'] == 0x20000, L.layout
        assert all(m.dev is B.dev for m in near), 'with_device changed the mods themselves'
        start = elemod.with_device(build(0x40000538, 6, 'code'), tdev)   # Taktone chains this call
        assert link.link(start, B.img).image is not None
        try:
            B.dev.for_converter('taktone', B.rel)
            assert False, 'took a release Taktone does not'
        except devices.UnknownFirmware as e:
            assert 'Taktone takes Digitakt mk1 OS 1.53, 1.54, not SYN' in str(e), e
        assert tdev.update_max == 0x200000 and tdev.converter.key == 'taktone'


def test_taktone_converter_cpu2_and_ext_payload():
    """Converter-restricted mods, CPU 2 resource conflicts, and ext_payload linking:
    - a converter: 'taktone' mod is refused on stock digitakt-mk1 and accepted with for_converter('taktone', ...);
    - two mods claiming resources.names: ['cpu2'] are refused by common_checks / link.check;
    - ext_payload is appended 4-byte aligned after .run (without changing .boot or core_ddr),
      and provides __ext_payload_src and __ext_payload_len; >1 mod with ext_payload is refused."""
    import base64
    import struct
    with Bench('digitakt-mk1') as B:
        tdev = B.dev.for_converter('taktone', B.dev.releases['1.54'])
        docs = B.plain()
        docs[0]['version'] = '4.0'
        docs[1]['converter'] = 'taktone'
        docs[1]['resources'] = {'names': ['cpu2']}
        mods = [link.Mod2(d, d['id']) for d in docs]
        bad = link.check(mods, B.img)
        assert any("requires converter 'taktone' (target is stock)" in x for x in bad), bad
        assert link.check(elemod.with_device(mods, tdev), B.img) == []
        # CPU 2 conflict
        docs2 = copy.deepcopy(docs)
        docs2.append(B.other('n', converter='taktone', resources={'names': ['cpu2']}))
        bad_cpu2 = link.check(elemod.with_device([link.Mod2(d, d['id']) for d in docs2], tdev), B.img)
        assert any('m 1 and n 1 both claim cpu2' in x for x in bad_cpu2), bad_cpu2
        # ext_payload linking
        payload = b'\x12\x34\x56\x78\x9a\xbc\xde'    # 7 bytes (unaligned length)
        docs_ep = B.plain()
        docs_ep[0]['version'] = '4.0'
        docs_ep[1]['converter'] = 'taktone'
        docs_ep[1]['ext_payload'] = base64.b64encode(payload).decode('ascii')
        docs_ep[1]['imports'] = ['core_fn', '__ext_payload_src', '__ext_payload_len']
        docs_ep[1]['sections']['.run'] = {'align': 4, 'len': 8, 'parts': [['hex', '00' * 8]]}
        docs_ep[1]['relocs'] = [
            ['.run', 0, 'abs32', 'sym:__ext_payload_src', 0],
            ['.run', 4, 'abs32', 'sym:__ext_payload_len', 0],
        ]
        # baseline without ext_payload for comparing .boot and core_ddr usage
        docs_base = copy.deepcopy(docs_ep)
        del docs_base[1]['ext_payload']
        docs_base[1]['imports'] = ['core_fn']
        docs_base[1]['relocs'] = []
        base_out = link.link(elemod.with_device([link.Mod2(d, d['id']) for d in docs_base], tdev), B.img)
        ep_out = link.link(elemod.with_device([link.Mod2(d, d['id']) for d in docs_ep], tdev), B.img)
        assert ep_out.layout['boot'] == base_out.layout['boot']
        assert ep_out.layout['ddr'] == base_out.layout['ddr']
        assert ep_out.layout['bss'] == base_out.layout['bss']
        src, ln = ep_out.map['__ext_payload_src'], ep_out.map['__ext_payload_len']
        assert ln == len(payload)
        assert src % 4 == 0
        off = src - tdev.main_load
        assert ep_out.image[off:off + ln] == payload
        assert ep_out.layout['ext_payload'] == [src, src + ln]
        run_off = ep_out.layout['run_load'] - tdev.main_load + ep_out.layout['sections']['m .run'] - ep_out.layout['ddr'][0]
        assert struct.unpack('>II', ep_out.image[run_off:run_off + 8]) == (src, ln)
        # >1 mod with ext_payload is refused
        docs_two = copy.deepcopy(docs_ep)
        docs_two.append(B.other('n', ext_payload=base64.b64encode(b'\x01\x02\x03\x04').decode('ascii')))
        bad_two = link.check(elemod.with_device([link.Mod2(d, d['id']) for d in docs_two], tdev), B.img)
        assert any('more than one mod carries ext_payload' in x for x in bad_two), bad_two


if __name__ == '__main__':
    import traceback
    ok = failed = 0
    for n in sorted(k for k in globals() if k.startswith('test_')):
        try:
            globals()[n]()
            print('ok      %s' % n)
            ok += 1
        except Exception:
            print('FAIL    %s' % n)
            traceback.print_exc()
            failed += 1
    print('%d passed, %d failed' % (ok, failed))
    sys.exit(1 if failed else 0)
