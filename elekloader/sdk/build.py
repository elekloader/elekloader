# SPDX-License-Identifier: GPL-2.0-or-later
"""Build a mod's sources into a format-2 .elemod (docs/ADAPTING.md).

    python -m elekloader.sdk.build MODDIR --stock Digitakt_OS1.53.syx [--out DIR]

MODDIR holds mod.json and the sources it names. Needs the device's cross
toolchain (for the Digitakt mk1: m68k-linux-gnu-as, -gcc and -ld; set
ELEKLOADER_CROSS to use another prefix). The stock .syx is needed to check
every site against the stock bytes, and to store the runs your code repeats
from the firmware as copies from the user's image.

mod.json:

    {"id": "my-mod", "version": "1.0", "title": "...", "description": "...",
     "category": "...", "author": "...",
     "device": "digitakt-mk1", "os": "1.53",          must match the stock file
     "sources": ["my.c", "glue.s"],                  assembled or compiled, then ld -r
     "fixed": [{"source", "addr", "symbol"}],         optional: code at a fixed address
     "defsym": {"NAME": 1},                           assembler --defsym, optional
     "cflags": [...],                                 extra compiler flags, optional
     "name_string": "my-mod",                         optional: str_name = "<it> <version>"
     "sites": [{"addr", "stock", "op", "target" | "new", "addend"}],
                                                     ("len" and "stock_sha256" in place of
                                                     "stock": the stock bytes by length and hash)
     "subscribe": [{"event": "ev_draw", "fn": "my_draw", "order": 60}],
     "events": "std1",                                optional: "subscribe" then names standard
                                                     events (std1.h), not the core's own
     "std": {"ev_key": "std_key"},                    a core only: each standard event's table
     "machines": [{"id": 6, "descriptor": "my_machine"}],   SRC machines (Digitakt mk1)
     "collections": {"my_table": 8},                  tables you declare (entry size)
     "contribute": [{"to", "order", "data", "relocs", "claims"}],
     "dsp": [{"source": "my.asm", "payload": "A"}],   optional: DSP56300 code (see below)
     "dsp_load": [{"source": "my.asm", "entry": "my", "name": "my_dsp"}],   optional: DSP code
                                                     sent at run time (the Octatrack's dspload)
     "sharc_raw": "raw.json",                         optional: the Digitakt II's raw SHARC payload
                                                     (docs/FORMAT.md), a file in the mod folder
     "subscribe_dsp": [{"event", "fn", "addend", "order"}],   jsr >fn in a DSP table
     "exports": ["my_fn"],                            optional: export only these globals
     "weak": ["name"], "copied": [...],
     "resources": {"regions": [...], "names": [...]},
     "requires": ["core"], "conflicts": [...],
     "storage": [{"sym", "scope", "bits"}],          mod storage (core-ar2 0.2): fields the
                                                     linker places from the lockfile; "lock":
                                                     true on a sound field gives it a lock
                                                     code (core-ar2 0.8); "on_request": true
                                                     places it only while a mod asks for it
     "storage_requests": ["smpl:smpl_tempo"],        "on_request" fields of other mods this
                                                     mod asks the linker to place
     "knobs": 4,                                      knob ids (core-ar2 0.13): the linker gives
                                                     the mod 4 ids from 555 up; __knobs is the
                                                     first (`.short __knobs + 2` in a const
                                                     table is an abs16)
     "machine_knobs": [8, 4],                         machine slots by count (core-ar2): the
                                                     linker gives each machine a slot with that
                                                     many knobs; __machines + i is the i-th slot
     "pages": 2,                                      page ids by count (core-ar2): ids from 12
                                                     up; __pages is the first
     "id_pools": {"smpl": [1, 30]},                   ids this mod hands out to others (any device
                                                     with a lockfile), kept in the lockfile
     "pool_ids": {"smpl": 2},                         2 ids from another mod's pool; __pool_smpl + i
                                                     is the i-th
     "ports": {"1.54": {"defsym": {...}, "sites": [...]}}}   optional: other OS versions

A port builds the same mod for another release of the device: for that OS,
its keys replace the top level's (typically defsym, sites, cflags), and the
.elemod is named <id>-<version>-os<os>.elemod. The stock file says which
one is built.

A site's "op" says how its new bytes are made:

| op | new bytes |
|---|---|
| `jsr`, `jmp` | `4eb9` or `4ef9` + target's address, nop-padded to the stock length (6 bytes or more) |
| `keep2` | the stock opcode word + target's address (a `jsr.l` or `lea.l` whose operand you redirect) |
| `ptr` | target's address (4 bytes of data, e.g. a vtable entry) |
| `bytes` | `new`, given in hex; `"kind": "code"` if they are instructions; `"relocs"`, as `[offset, "abs32", "sym:NAME", addend]`, put your own symbols' addresses in them |
| `dsp_jsr` | `jsr >target` over one two-word DSP instruction in a payload (6 bytes) |

With a target, `"addend": N` (optional) adds N bytes to its address (N words
for `dsp_jsr`).

On a device whose OS uploads DSP code (the profile's `dsp_payloads`), "dsp"
assembles DSP56300 sources with octabam's dsp_asm ($ELEKLOADER_DSP_ASM) into
one `.dsp.<payload>` section a payload; their labels become the mod's
symbols. Each source is assembled at two origins, and the words that move
with the origin become `dsp24` relocations. A DSP table is a collection given
as {"entry": 6, "space": "dsp.A", "head": hex, "end": hex}: its words are the
head, the entries in order, then the end. The linker places DSP code and
tables in the P words a mod frees (`dsp_areas`), so a mod with either needs
the mod that frees them.

"dsp_load" is DSP code a mod sends to the DSP at run time instead (the
Octatrack's dspload-ot, `octatrack/dspload.h`; a TELOS mod from the card can
have it). Each source is assembled as above into a `struct ot_dsp_blob` named
`name` (its words, the label `entry` as the handler, the words that hold an
address in the code) in the mod's data, with an entry in dspload's
`ot_dsp_blobs` table; dspload sends each blob there once, from a task, and
from the next audio frames on it runs on DSP core 0 as an `ev_dsp_rx`
handler. The mod needs dspload (`"requires": [..., "dspload"]`).

A `machines` entry adds an SRC machine (core 2.1's core_machines, Digitakt
mk1): it contributes a pointer to the descriptor `descriptor` names and
claims `machine:<id>`, as a `contribute` entry and a resource name would.
Sources are compiled and assembled with this SDK's `include` folder on the
include path too (`digitakt-mk1/core3.h` and `core3.inc`: core 3.0).

A `fixed` source is placed at `addr` inside the stock image. It must be
inside one of the device's free image areas (`image_free`, zero in stock).
It may only have `.text`. `symbol` (optional) names its first byte. It
becomes an ordinary site over those zeros, and its labels become absolute
symbols, so nothing new is needed to load it.
"""
import argparse
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

from .. import desc, devices, elemod, formats, link
from ..mkmod import stock_parts
from . import elf

OPS = {'jsr': b'\x4e\xb9', 'jmp': b'\x4e\xf9'}
INCLUDE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'include')
KEEP = ('.boot', '.run', '.fast', '.bss', '.payload')
STOCK_MIN = 8
LD_SCRIPT = """/* One mod's objects -> one relocatable object (ld -r), in the four sections
   elekloader places: .boot (the core mod only), .run, .fast, .bss, .payload. */
SECTIONS
{
    .boot 0 : { *(.boot) }
    .run  0 : { *(.run) *(.text) *(.text.*) *(.data) *(.data.*) *(.rodata) *(.rodata.*) *(.sdata) *(.sdata.*) }
    .fast 0 : { *(.fast) }
    .bss  0 : { *(.bss) *(.bss.*) *(.sbss) *(.sbss.*) *(COMMON) }
    .payload 0 : { *(.payload) *(.payload.*) }
    /DISCARD/ : { *(.comment) *(.note*) *(.gnu.attributes) }
}
"""


class BuildError(Exception):
    pass


def sha(b):
    return hashlib.sha256(b).hexdigest()


def bytes_relocs(addr, new, relocs):
    """A `bytes` site's "relocs" -> [[offset, "abs32", target, addend]], each
    inside `new`, none overlapping; the target is "sym:NAME" or "abs"."""
    def is_int(v):
        return isinstance(v, int) and not isinstance(v, bool)
    if not isinstance(relocs, list):
        raise BuildError('site 0x%08x: "relocs" is a list of [offset, "abs32", "sym:NAME", addend]'
                         % addr)
    out = []
    for r in relocs:
        if not (isinstance(r, list) and len(r) == 4 and is_int(r[0]) and r[1] == 'abs32'
                and 0 <= r[0] <= len(new) - 4 and isinstance(r[2], str)
                and (r[2] == 'abs' or r[2].startswith('sym:') and len(r[2]) > 4) and is_int(r[3])):
            raise BuildError('site 0x%08x: a relocation is [offset, "abs32", "sym:NAME", addend] '
                             'inside the new bytes, not %r' % (addr, r))
        out.append(list(r))
    offs = sorted(r[0] for r in out)
    if any(b - a < 4 for a, b in zip(offs, offs[1:])):
        raise BuildError('site 0x%08x: two relocations overlap' % addr)
    return out


def run(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True)
    except FileNotFoundError:
        raise BuildError('%s is not installed (the device\'s cross toolchain; set ELEKLOADER_CROSS '
                         'to another prefix, such as ELEKLOADER_CROSS=m68k-elf- for Homebrew\'s; '
                         'see docs/ADAPTING.md)' % cmd[0])
    if r.returncode:
        raise BuildError('%s\n%s%s' % (' '.join(cmd), r.stdout, r.stderr))
    return r.stdout


# Flags a compiler gets only when it takes them, asked once per compiler (#448). GCC 14 added the
# fold-mem-offsets pass, on at -O2; on m68k it can fold the add that sets an address register and miss
# the destination of a memory-to-memory move through it, so that store lands too low (core-a4mk2's
# dests.c core_dst_push_routes() with GCC 14 and later). GCC 15 added the late-combine pass, also
# on at -O2, which on m68k can fold an address computed from a register into a move that also
# post-increments or pre-decrements that register (GCC PR 123853): with GCC 15.2, drive-loader-ar2's
# route.c add() copied each route entry as `move.b (%fp)+,(0,%fp,%d0.l)`, whose destination the CPU
# takes after the increment, one byte past the slot, and stock's Data router then spun on the next
# listing. Each flag is asked alone: GCC 13 rejects both and GCC 14 the second, so their command
# lines and output stay the same.
PROBED_CFLAGS = ('-fno-fold-mem-offsets', '-fno-late-combine-instructions')
_probed = {}                                # compiler command -> the PROBED_CFLAGS it takes


def probed_cflags(gcc):
    """The PROBED_CFLAGS that gcc accepts, asked once per compiler command."""
    if gcc not in _probed:
        took = []
        for f in PROBED_CFLAGS:
            try:
                r = subprocess.run([gcc, f, '-Werror', '-S', '-x', 'c', '-o', os.devnull, '-'],
                                   input='int x;\n', capture_output=True, text=True, timeout=30)
            except (OSError, subprocess.TimeoutExpired):
                continue                    # no gcc: run() reports it on the real compile
            if r.returncode == 0:
                took.append(f)
        _probed[gcc] = took
    return list(_probed[gcc])


DSP_JSR = b'\x80\xf0\x0b'                    # jsr >xxxx (0x0bf080, little-endian); its address follows
DSP_ORGS = (0x100000, 0x200000)             # a DSP source is assembled at both


def dsp_assemble(src, work):
    """A DSP56300 source -> (its words, {label: word}, [(word, the word it addresses)]).

    Assembled with octabam's dsp_asm ($ELEKLOADER_DSP_ASM, default dsp_asm on the PATH) at
    two origins: a word that differs by exactly their distance holds an address in the code,
    which becomes a relocation; any other difference is an address the linker cannot place
    (a short or packed operand), and is refused. Branches (bra, bsr, bcc) are relative, so
    they do not move. Both origins are above 16 bits, so every address takes its long form."""
    asm = os.environ.get('ELEKLOADER_DSP_ASM', 'dsp_asm')
    if not (os.path.isfile(asm) or shutil.which(asm)):
        raise BuildError('%s is not installed: DSP code is assembled with octabam\'s dsp_asm '
                         '(set ELEKLOADER_DSP_ASM; docs/ADAPTING.md)' % asm)
    with open(src) as fh:
        text = [line.split(';')[0] for line in fh.read().splitlines()]
    labels = [t.split(':')[0].strip() for t in text if ':' in t and ',' not in t]
    for n, t in enumerate(text, 1):             # dsp_asm puts label addresses into the text
        for nm in labels:
            for m in re.finditer(re.escape(nm), t):
                if re.match(r'\w', t[m.end():m.end() + 1]) or (
                        m.start() and re.match(r'\w', t[m.start() - 1])):
                    raise BuildError('%s:%d: the label %s is part of a longer word here, and '
                                     'dsp_asm replaces labels wherever their text appears; '
                                     'rename it' % (src, n, nm))
    stem = os.path.join(work, 'dsp-' + os.path.splitext(os.path.basename(src))[0])
    got = []
    for k, org in enumerate(DSP_ORGS):
        blob, sym = '%s.%d.bin' % (stem, k), '%s.%d.sym' % (stem, k)
        run([asm, '-in', src, '-org', '%x' % org, '-out', blob, '-sym', sym])
        with open(blob, 'rb') as fh:
            b = fh.read()
        labels = {}
        with open(sym) as fh:
            for line in fh:
                if line.strip():
                    nm, a = line.split()
                    labels[nm] = int(a, 16) - org
        got.append(([b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) for i in range(0, len(b), 3)],
                    labels))
    (words, labels), (w2, l2) = got
    if len(words) != len(w2) or labels != l2:
        raise BuildError('%s: assembles to different code at two origins' % src)
    delta, rels = DSP_ORGS[1] - DSP_ORGS[0], []
    for i, (a, b) in enumerate(zip(words, w2)):
        if a == b:
            continue
        if b - a != delta or not 0 <= a - DSP_ORGS[0] <= len(words):
            raise BuildError('%s: word %d (+0x%x) holds an address the linker cannot place '
                             '(0x%06x at P:0x%x, 0x%06x at P:0x%x); use an instruction that '
                             'takes it as a whole word' % (src, i, i, a, DSP_ORGS[0], b,
                                                           DSP_ORGS[1]))
        rels.append((i, a - DSP_ORGS[0]))
        words[i] = 0
    return words, labels, rels


PORT_FIXED = ('id', 'version', 'device', 'os', 'ports')   # which mod it is: no port changes them


def for_release(mod, dev, rel):
    """mod.json -> (the mod as built for this device and release, whether that is
    one of its ports). A port's keys replace the top level's for its OS."""
    ports = mod.get('ports', {})
    if not isinstance(ports, dict) or not all(isinstance(p, dict) for p in ports.values()):
        raise BuildError('mod.json: "ports" maps an OS version to the keys that differ there')
    if mod.get('device', dev.key) == dev.key:
        if mod.get('os', rel.version) == rel.version:
            return mod, False
        if rel.version in ports:
            port = ports[rel.version]
            fixed = sorted(k for k in port if k in PORT_FIXED)
            if fixed:
                raise BuildError('mod.json: the %s port changes %s; a port gives only what '
                                 'differs on that OS' % (rel.version, ', '.join(fixed)))
            out = dict(mod, **port)
            out['os'] = rel.version
            return out, True
    raise BuildError('mod.json is for %s %s%s; the stock file is %s %s'
                     % (mod.get('device'), mod.get('os'),
                        ' (ports: %s)' % ', '.join(sorted(ports)) if ports else '',
                        dev.key, rel.version))


# names the linker reads off a mod's exports (desc.py's loader flags, the SDK machines' step):
# kept when "exports" leaves them out
KEPT = desc.AREA_SYMS + desc.STAGING + (desc.STAGE_TOP, desc.PAYLOAD_SKIP, desc.ABS16, desc.STD_MAP,
                                        desc.COLLECTIONS, desc.CLAIMS, desc.STOCK_SHADOW, desc.KNOBS,
                                        desc.OFFSETS, desc.POOLS, desc.MACHINES, desc.LAYOUT)
KEPT_PREFIX = 'sdk_alpha_registration_'


def chosen_exports(mod, names):
    """The global names a mod exports: every global it defines (hidden ones aside), or with
    "exports" in mod.json only those, plus the KEPT names it defines."""
    want = mod.get('exports')
    if want is None:
        return names
    if not isinstance(want, list) or not all(isinstance(x, str) for x in want):
        raise BuildError('mod.json: "exports" is a list of symbol names')
    missing = sorted(set(want) - set(names))
    if missing:
        raise BuildError('mod.json: "exports" names %s, which the mod does not define as a global'
                         % ', '.join(missing))
    return [x for x in names if x in want or x in KEPT or x.startswith(KEPT_PREFIX)]


def build(mdir, stock_path, out_dir=None, extra=None):
    """-> (the path of the .elemod written, its Mod2). `extra` ({'sites', 'contribute',
    'sources', 'cflags'}) lets a generator add parts it computed."""
    with open(os.path.join(mdir, 'mod.json')) as fh:
        mod = json.load(fh)
    extra = extra or {}
    try:
        stock, dev, rel = formats.load(stock_path)
    except (devices.UnknownFirmware, formats.FormatError) as e:
        raise BuildError(str(e))
    mod, ported = for_release(mod, dev, rel)
    sharc_doc, sharc_sources = None, []
    spec = mod.get('sharc')
    if isinstance(spec, dict) and set(spec) == {'sources'}:
        # SDK machines' SHARC render, which sdk_alpha_build assembles; targets without kernels skip it
        root = os.path.realpath(mdir)
        names = spec['sources'] if isinstance(spec['sources'], list) else []
        paths = [os.path.realpath(os.path.join(root, n)) for n in names
                 if isinstance(n, str) and n.endswith('.s') and not os.path.isabs(n)]
        if not names or len(paths) < len(names) or any(not p.startswith(root + os.sep) for p in paths):
            raise BuildError('mod.json: sharc sources are relative .s files in the mod folder')
        if (rel.sharc or {}).get('kernel_abi'):
            sharc_sources = paths
    elif 'sharc' in mod:
        if not isinstance(spec, dict) or set(spec) != {'artifact'} or not isinstance(spec['artifact'], str) \
                or not spec['artifact'] or os.path.isabs(spec['artifact']):
            raise BuildError('mod.json: sharc is {"artifact": "relative-file.sharc.json"}')
        root = os.path.realpath(mdir)
        artifact = os.path.realpath(os.path.join(root, spec['artifact']))
        try:
            inside = os.path.commonpath((root, artifact)) == root
        except ValueError:                  # on another drive (Windows): a path like "D:x"
            inside = False
        if not inside:
            raise BuildError('mod.json: SHARC artifact escapes the mod folder')
        try:
            with open(artifact, 'rb') as fh:
                artifact_raw = fh.read()
            sharc_doc = json.loads(artifact_raw)
        except (OSError, ValueError) as e:
            raise BuildError('SHARC artifact: %s' % e) from e
    raw_doc = None
    if 'sharc_raw' in mod:                  # a raw SHARC payload (the Digitakt II): a JSON file in the mod
        spec = mod['sharc_raw']
        if not isinstance(spec, str) or not spec or os.path.isabs(spec):
            raise BuildError('mod.json: sharc_raw is "relative-file.json"')
        root = os.path.realpath(mdir)
        path = os.path.realpath(os.path.join(root, spec))
        try:
            inside = os.path.commonpath((root, path)) == root
        except ValueError:
            inside = False
        if not inside:
            raise BuildError('mod.json: sharc_raw file escapes the mod folder')
        try:
            with open(path, 'rb') as fh:
                raw_raw = fh.read()
            raw_doc = json.loads(raw_raw)
        except (OSError, ValueError) as e:
            raise BuildError('sharc_raw: %s' % e) from e
        objs = []
        for ob in raw_doc.get('objects', []):   # {"dko": "file.dko.json", "name", "externs", "rename"}:
            if isinstance(ob, dict) and 'dko' in ob:    # a digikit object from the mod folder
                dp = os.path.realpath(os.path.join(root, ob['dko']))
                if os.path.commonpath((root, dp)) != root:
                    raise BuildError('sharc_raw: the object %s escapes the mod folder' % ob['dko'])
                try:
                    with open(dp, 'rb') as fh:
                        dko = json.loads(fh.read())
                except (OSError, ValueError) as e:
                    raise BuildError('sharc_raw object: %s' % e) from e
                if dko.get('arch') != 'sharc' or dko.get('format') != 1:
                    raise BuildError('sharc_raw: %s is not a SHARC object' % ob['dko'])
                ren = ob.get('rename', {})
                syms = [x for x in dko['symbols'] if x.get('section') is not None]
                syms += [{'name': k, 'section': None, 'abs': int(v, 16) if isinstance(v, str) else v,
                          'global': False} for k, v in ob.get('externs', {}).items()]
                ob = {'name': ob.get('name', os.path.basename(ob['dko'])), 'sections': dko['sections'],
                      'symbols': syms,
                      'relocs': [dict(r, symbol=ren.get(r['symbol'], r['symbol'])) for r in dko['relocs']]}
            objs.append(ob)
        if objs:
            raw_doc = dict(raw_doc, objects=objs)
    image = formats.main_image(stock, dev)
    if sha(image) != rel.main_sha256:
        raise BuildError('the stock main OS is not the known image')
    tc = dev.toolchain
    if not tc:
        raise BuildError('no toolchain in the %s profile' % dev.key)
    prefix = os.environ.get('ELEKLOADER_CROSS', tc['prefix'])
    mid, version = mod['id'], str(mod['version'])
    out_dir = out_dir or os.path.join(mdir, 'out')
    work = os.path.join(out_dir, mid + '.work')
    os.makedirs(work, exist_ok=True)

    srcs = [os.path.join(mdir, s) for s in mod.get('sources', [])] + list(extra.get('sources', []))
    load_contrib = []
    for k, ds in enumerate(mod.get('dsp_load', [])):     # DSP code sent at run time (dspload-ot)
        if not isinstance(ds, dict) or not all(isinstance(ds.get(x), str) for x in ('source', 'entry', 'name')) \
                or not re.fullmatch(r'[A-Za-z_]\w*', ds['name']):
            raise BuildError('mod.json: a dsp_load entry is {"source", "entry", "name"} (a C name)')
        words, labels, rels = dsp_assemble(os.path.join(mdir, ds['source']), work)
        if ds['entry'] not in labels:
            raise BuildError('dsp_load: %s has no label %s' % (ds['source'], ds['entry']))
        for i, off in rels:
            words[i] = off                      # the address as an offset: ot_dsp_load adds the home
        nm = ds['name']
        p = os.path.join(work, 'dsp-load-%d.c' % k)
        with open(p, 'w') as fh:
            fh.write('/* %s, assembled for dspload (mod.json dsp_load): generated */\n'
                     '#include "octatrack/dspload.h"\n'
                     'static const uint32_t %s_w[] = {%s};\n'
                     'static const uint16_t %s_r[] = {%s};\n'
                     'const struct ot_dsp_blob %s = {%s_w, %d, %d, %s_r, %d};\n' % (
                         ds['source'], nm, ', '.join('0x%06x' % w for w in words), nm,
                         ', '.join(str(i) for i, _ in rels) or '0', nm, nm, len(words),
                         labels[ds['entry']], nm, len(rels)))
        srcs.append(p)
        load_contrib.append({'to': 'ot_dsp_blobs', 'order': 50, 'data': '00000000',
                             'relocs': [[0, 'abs32', 'sym:' + nm, 0]]})
    if mod.get('name_string'):
        p = os.path.join(work, 'name.s')
        with open(p, 'w') as fh:
            fh.write('        .section .run, "ax"\n        .globl  str_name\n'
                     'str_name: .asciz "%s %s"\n        .balign 2\n' % (mod['name_string'], version))
        srcs.append(p)
    ext_payload_bytes = None
    if mod.get('ext_payload') is not None:
        ep_spec = mod['ext_payload']
        if not isinstance(ep_spec, str) or not ep_spec:
            raise BuildError('mod.json: "ext_payload" is a file path')
        ep_path = os.path.join(mdir, ep_spec)
        try:
            with open(ep_path, 'rb') as fh:
                ext_payload_bytes = fh.read()
        except OSError as e:
            raise BuildError('ext_payload: %s' % e) from e
        if not ext_payload_bytes:
            raise BuildError('ext_payload: %s is empty' % ep_spec)
    if not srcs and not mod.get('sites') and not extra.get('sites') and not mod.get('fixed') \
            and not mod.get('dsp') and sharc_doc is None and raw_doc is None and ext_payload_bytes is None:
        raise BuildError('mod.json names no sources and no sites: nothing to build')
    defs = []
    for k, v in mod.get('defsym', {}).items():
        defs += ['--defsym', '%s=%s' % (k, v)]
    objs = []
    for s in srcs:
        o = os.path.join(work, os.path.basename(s) + '.o')
        if s.endswith('.c'):
            run([prefix + 'gcc'] + tc['cflags'] + probed_cflags(prefix + 'gcc')
                + mod.get('cflags', []) + extra.get('cflags', [])
                + ['-I', mdir, '-I', INCLUDE, '-c', s, '-o', o])
        else:
            run([prefix + 'as'] + tc['asflags'] + ['-I', mdir, '-I', INCLUDE] + defs + ['-o', o, s])
        objs.append(o)
    fixed = {}                              # section name -> (address, source)
    for k, fx in enumerate(mod.get('fixed', [])):
        src = os.path.join(mdir, fx['source'])
        at = int(fx['addr'], 16) if isinstance(fx['addr'], str) else fx['addr']
        o = os.path.join(work, 'fixed%d.o' % k)
        run([prefix + 'as'] + tc['asflags'] + ['-I', mdir] + defs + ['-o', o, src])
        for sec in elf.Elf.load(o).sections:
            if sec.size and sec.flags & 2 and sec.name != '.text':
                raise BuildError('%s: fixed code may only have .text, not %s'
                                 % (fx['source'], sec.name))
        name = '.fixed.%d' % k
        run([prefix + 'objcopy', '--rename-section', '.text=' + name, o])
        if fx.get('symbol'):
            run([prefix + 'objcopy', '--add-symbol', '%s=%s:0,global' % (fx['symbol'], name), o])
        fixed[name] = (at, fx['source'])
        objs.append(o)
    secs, sec_of, fsec = {}, {}, {}
    if objs:
        ld = os.path.join(work, 'mod.ld')
        with open(ld, 'w') as fh:
            fh.write(LD_SCRIPT.replace('    /DISCARD/', ''.join(
                '    %s 0 : { *(%s) }\n' % (n, n) for n in fixed) + '    /DISCARD/'))
        obj = os.path.join(work, mid + '.o')
        run([prefix + 'ld', '-r', '-d', '-T', ld, '-o', obj] + objs)
        e = elf.Elf.load(obj)
    else:                                   # a mod of data sites only: no code to link
        e = elf.Elf.__new__(elf.Elf)
        e.sections, e.symbols, e.relocs = [], [], {}
    for s in e.sections:
        if s.name in fixed:
            fsec[s.idx] = s
            continue
        if s.name in KEEP and s.size:
            sec_of[s.idx] = s.name
            if s.name == '.bss':
                secs['.bss'] = {'align': max(4, s.align), 'size': s.size}
            elif s.name == '.payload':          # data the mod ships: kept whole, never stock runs; one
                secs[s.name] = {'align': max(4, s.align), 'len': s.size,   # hex part after its len and
                                'sha256': hashlib.sha256(s.data).hexdigest(),   # sha256, so a +Drive
                                'parts': [['hex', s.data.hex()]]}        # loader can skip it (DRIVE.md)
            else:
                parts = stock_parts(s.data, image, STOCK_MIN, dev.main_load)
                secs[s.name] = {'align': max(4, s.align), 'len': s.size,
                                'parts': [['hex', p[1].hex()] if p[0] == 'hex'
                                          else ['stock', '0x%08x' % p[1], p[2]] for p in parts]}
        elif s.size and s.flags & 2 and s.name not in KEEP:          # SHF_ALLOC
            raise BuildError('section %s is not one elekloader places (.run, .fast, .bss, '
                             '.payload, .boot)' % s.name)
    if '.boot' in secs and mid != 'core':
        raise BuildError('only the core mod may have a .boot section')
    symbols, exports, imports = {}, [], set()
    for y in e.symbols:
        if not y.name or y.type in (elf.STT_SECTION, elf.STT_FILE) or y.name.startswith('.L'):
            continue
        if y.shndx == elf.SHN_UNDEF:
            continue
        if y.shndx == elf.SHN_ABS:
            where = ['abs', y.value]
        elif y.shndx in fsec:
            where = ['abs', fixed[fsec[y.shndx].name][0] + y.value]
        elif y.shndx in sec_of:
            where = [sec_of[y.shndx], y.value]
        else:
            continue
        if y.bind == elf.STB_LOCAL and y.name in symbols:
            continue
        symbols[y.name] = where
        if y.bind in (elf.STB_GLOBAL, elf.STB_WEAK) and y.vis not in (elf.STV_HIDDEN, elf.STV_INTERNAL):
            exports.append(y.name)
    exports = chosen_exports(mod, exports)
    def target(y, add):
        v = 0 if y.type == elf.STT_SECTION else y.value
        if y.shndx == elf.SHN_UNDEF:
            imports.add(y.name)
            return 'sym:' + y.name, add
        if y.shndx == elf.SHN_ABS:
            return 'abs', y.value + add
        if y.shndx in fsec:                 # fixed code: its address is known
            return 'abs', fixed[fsec[y.shndx].name][0] + v + add
        if y.shndx in sec_of:
            return 'sec:' + sec_of[y.shndx], v + add
        raise BuildError('a relocation against %s in section %d' % (y.name, y.shndx))

    relocs, frel = [], {}
    for tidx, rl in sorted(e.relocs.items()):
        if tidx not in sec_of and tidx not in fsec:
            if e.sections[tidx].flags & 2:
                raise BuildError('relocations in %s' % e.sections[tidx].name)
            continue
        sec = sec_of.get(tidx) or e.sections[tidx].name
        for off, typ, y, add in rl:
            if typ == elf.R_68K_NONE:
                continue
            if typ not in (elf.R_68K_32, elf.R_68K_16, elf.R_68K_PC32, elf.R_68K_PC16):
                raise BuildError('relocation type %d at %s+0x%x (%s): only 32/16-bit absolute and '
                                 '32/16-bit PC-relative references can be relocated'
                                 % (typ, sec, off, y.name))
            tgt, a = target(y, add)
            if tidx in fsec:
                frel.setdefault(tidx, []).append([off, elf.RNAMES[typ], tgt, a])
            else:
                relocs.append([sec, off, elf.RNAMES[typ], tgt, a])

    dsrcs = []
    for ds in mod.get('dsp', []):            # DSP56300 code, one section a payload
        tag = ds.get('payload')
        if tag not in dev.dsp_payloads:
            raise BuildError('dsp %s: payload %r; the %s has %s' % (
                ds.get('source'), tag, dev.name,
                ', '.join(sorted(dev.dsp_payloads)) or 'no DSP code in its OS'))
        src = os.path.join(mdir, ds['source'])
        dsrcs.append(src)
        words, labels, rels = dsp_assemble(src, work)
        sec = '.dsp.' + tag
        raw = secs.get(sec, {}).get('raw', b'')
        at = len(raw) // 3                  # this source's first word in the section
        for nm, w in labels.items():
            if nm in symbols:
                raise BuildError('%s: label %s is also a symbol of the mod' % (ds['source'], nm))
            symbols[nm] = [sec, 3 * (at + w)]
        for i, w in rels:                   # word i holds the section's word w: its address
            relocs.append([sec, 3 * (at + i), 'dsp24', 'sec:' + sec, at + w])
        secs[sec] = {'raw': raw + b''.join(bytes((x & 0xFF, (x >> 8) & 0xFF, x >> 16))
                                           for x in words)}
    for sec in [s for s in secs if s.startswith('.dsp.')]:
        raw = secs[sec]['raw']
        parts = stock_parts(raw, image, STOCK_MIN, dev.main_load)
        secs[sec] = {'len': len(raw), 'parts': [['hex', p[1].hex()] if p[0] == 'hex'
                                                else ['stock', '0x%08x' % p[1], p[2]]
                                                for p in parts]}

    sites = []
    for idx, s in sorted(fsec.items()):
        at, src = fixed[s.name]
        if not s.size:
            raise BuildError('%s: no code to place' % src)
        for lo, hi, why in dev.keep:
            if at < hi and lo < at + s.size:
                raise BuildError('%s: 0x%08x-0x%08x writes into 0x%08x-0x%08x, which stays stock '
                                 'on the %s: %s' % (src, at, at + s.size, lo, hi, dev.name, why))
        if not any(a <= at and at + s.size <= b for a, b in dev.image_free):
            raise BuildError('%s: 0x%08x-0x%08x is not inside a free area of the %s image (%s)'
                             % (src, at, at + s.size, dev.name,
                                ', '.join('0x%08x-0x%08x' % ab for ab in dev.image_free)
                                or 'it declares none'))
        stockb = image[at - dev.main_load:at - dev.main_load + s.size]
        if any(stockb):
            raise BuildError('%s: the stock bytes at 0x%08x are not all zero' % (src, at))
        sites.append({'addr': '0x%08x' % at, 'len': s.size, 'stock_sha256': sha(stockb),
                      'new': s.data.hex(), 'kind': 'data', 'relocs': frel.get(idx, [])})
    for s in mod.get('sites', []) + list(extra.get('sites', [])):
        addr = int(s['addr'], 16) if isinstance(s['addr'], str) else s['addr']
        if 'stock' in s:
            n = len(bytes.fromhex(s['stock']))
        elif 'len' in s and 'stock_sha256' in s:   # the stock bytes by length and hash only
            n = int(s['len'])
        else:
            raise BuildError('site 0x%08x: give "stock" (hex) or "len" and "stock_sha256"' % addr)
        o = addr - dev.main_load
        actual = image[o:o + n]
        if elemod.sharc_site(rel, addr):
            from .. import sharc
            actual = next((r.raw[16 + addr - r.target:16 + addr - r.target + n]
                           for r in sharc.parse(stock.section(rel.sharc['section']), rel.sharc)
                           if r.flags == sharc.LOAD and r.target <= addr
                           and addr + n <= r.target + r.count), b'')
        if 'stock' in s and actual != bytes.fromhex(s['stock']):
            raise BuildError('site 0x%08x: the stock bytes are %s, not %s'
                             % (addr, actual.hex(), s['stock']))
        if 'stock' not in s and (len(actual) != n or sha(actual) != s['stock_sha256'].lower()):
            raise BuildError('site 0x%08x: the %d stock bytes there do not have the SHA-256 the '
                             'site gives' % (addr, n))
        stockb = actual
        op, rel_ = s['op'], []
        add = int(s.get('addend', 0))
        if add and op not in OPS and op not in ('keep2', 'ptr', 'dsp_jsr'):
            raise BuildError('site 0x%08x: an addend needs a target (jsr, jmp, keep2, ptr or '
                             'dsp_jsr)' % addr)
        if op in OPS:
            if len(stockb) < 6 or len(stockb) % 2:
                raise BuildError('site 0x%08x: a jsr/jmp needs 6 or more (even) bytes' % addr)
            new = OPS[op] + bytes(4) + b'\x4e\x71' * ((len(stockb) - 6) // 2)
            rel_ = [[2, 'abs32', 'sym:' + s['target'], add]]
            kind = 'code'
        elif op == 'keep2':
            new = stockb[:2] + bytes(4)
            rel_ = [[2, 'abs32', 'sym:' + s['target'], add]]
            kind = 'code'
        elif op == 'ptr':
            new = bytes(4)
            rel_ = [[0, 'abs32', 'sym:' + s['target'], add]]
            kind = 'data'
        elif op == 'bytes':
            new = bytes.fromhex(s['new'])
            kind = s.get('kind', 'data')
            rel_ = bytes_relocs(addr, new, s.get('relocs', []))
        elif op == 'dsp_jsr':                # two DSP words of a payload: jsr >target
            if not any(at <= addr and addr + len(stockb) <= at + n
                       for at, n in dev.dsp_payloads.values()):
                raise BuildError('site 0x%08x: a dsp_jsr goes in the DSP code the %s\'s OS '
                                 'uploads (%s)' % (addr, dev.name, ', '.join(
                                     '0x%08x +0x%x' % v for v in dev.dsp_payloads.values())
                                     or 'it has none'))
            if len(stockb) != 6:
                raise BuildError('site 0x%08x: a dsp_jsr replaces one two-word DSP '
                                 'instruction (6 bytes)' % addr)
            new = DSP_JSR + bytes(3)
            rel_ = [[3, 'dsp24', 'sym:' + s['target'], add]]
            kind = 'data'
        else:
            raise BuildError('site 0x%08x: op %r (jsr, jmp, keep2, ptr, bytes or dsp_jsr)'
                             % (addr, op))
        if len(new) != len(stockb):
            raise BuildError('site 0x%08x: the new bytes are not as long as the stock ones' % addr)
        if kind == 'code':
            ok, note = elemod.insn_check(image, addr, len(stockb), dev)
            if not ok:
                raise BuildError('site 0x%08x: %s. A code site must cover whole stock '
                                 'instructions' % (addr, note))
        for _o, _t, tgt, _a in rel_:
            if tgt.startswith('sym:') and tgt[4:] not in symbols:
                imports.add(tgt[4:])
        sites.append({'addr': '0x%08x' % addr, 'len': len(stockb), 'stock_sha256': sha(stockb),
                      'new': new.hex(), 'kind': kind, 'relocs': rel_})

    contrib = []
    for sub in mod.get('subscribe', []):    # with "events": "std1", standard events (std1.h)
        contrib.append({'to': sub['event'], 'order': sub.get('order', 50), 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:' + sub['fn'], 0]], 'claims': []})
        if mod.get('events') is not None:
            contrib[-1]['std'] = True
    for sub in mod.get('subscribe_dsp', []):    # an entry of a DSP table: jsr >fn (+addend words)
        contrib.append({'to': sub['event'], 'order': sub.get('order', 50),
                        'data': (DSP_JSR + bytes(3)).hex(),
                        'relocs': [[3, 'dsp24', 'sym:' + sub['fn'], int(sub.get('addend', 0))]],
                        'claims': []})
    resources = dict(mod.get('resources', {}))
    for mc in mod.get('machines', []):
        n = mc.get('id')
        if not isinstance(n, int) or not 4 <= n <= 127 or not mc.get('descriptor'):
            raise BuildError('mod.json: a machine is {"id": 4-127, "descriptor": "its symbol"}, '
                             'not %r' % (mc,))
        contrib.append({'to': 'core_machines', 'order': mc.get('order', 50), 'data': '00000000',
                        'relocs': [[0, 'abs32', 'sym:' + mc['descriptor'], 0]], 'claims': []})
        names = list(resources.get('names', []))
        if 'machine:%d' % n not in names:
            resources['names'] = names + ['machine:%d' % n]
    for c in mod.get('contribute', []) + list(extra.get('contribute', [])) + load_contrib:
        contrib.append({'to': c['to'], 'order': c.get('order', 50), 'data': c['data'],
                        'relocs': c.get('relocs', []), 'claims': c.get('claims', [])})
    for c in contrib:
        for _o, _t, tgt, _a in c['relocs']:
            if tgt.startswith('sym:') and tgt[4:] not in symbols:
                imports.add(tgt[4:])
    weak = list(mod.get('weak', []))
    imports |= set(weak)

    source_hashes = {}
    for s in srcs + dsrcs + sharc_sources:
        with open(s, 'rb') as fh:
            source_hashes[os.path.basename(s)] = sha(fh.read())

    doc = {
        'elemod': 2, 'id': mid, 'version': version,
        'title': mod.get('title', mid), 'description': mod.get('description', ''),
        'category': mod.get('category', ''), 'author': mod.get('author', ''),
        'license': mod.get('license', ''),
        'target': devices.target_of(dev, rel),
        'sections': secs, 'symbols': symbols, 'exports': sorted(exports),
        'imports': sorted(imports - set(symbols)), 'weak': sorted(weak),
        'relocs': relocs, 'sites': sites,
        'collections': {k: dict(v) if isinstance(v, dict) else {'entry': v}
                        for k, v in mod.get('collections', {}).items()},
        'contribute': contrib, 'copied': mod.get('copied', []),
        'resources': resources,
        'requires': mod.get('requires', []), 'conflicts': mod.get('conflicts', []),
        'build': {'sources': source_hashes},
        'signature': None,
    }
    if raw_doc is not None:
        doc['sharc_raw'] = raw_doc
        doc['build']['sharc_raw_sha256'] = sha(raw_raw)
    if sharc_doc is not None:
        doc['sharc'] = sharc_doc
        doc['build']['sharc_artifact_sha256'] = sha(artifact_raw)
    if mod.get('storage'):                  # mod storage: fields elekloader places (store.py)
        doc['storage'] = mod['storage']
    if mod.get('knobs'):                    # knob ids the linker gives out (link.py, store.knobs)
        doc['knobs'] = mod['knobs']
    if mod.get('machine_knobs'):            # machine slots the linker gives out (link.py, store.machines)
        doc['machine_knobs'] = mod['machine_knobs']
    if mod.get('pages'):                    # page ids the linker gives out (link.py)
        doc['pages'] = mod['pages']
    if mod.get('storage_requests'):         # "on_request" fields of other mods it asks for (store.parse_requests)
        doc['storage_requests'] = mod['storage_requests']
    for k in ('id_pools', 'pool_ids'):      # id pools: a mod's to hand out, a mod's ids from one (link.py)
        if mod.get(k):
            doc[k] = mod[k]
    if mod.get('events') is not None:       # the standard event set its subscriptions name
        doc['events'] = mod['events']
    if mod.get('std'):                      # a core's map: standard event -> its table
        doc['std'] = mod['std']
    if mod.get('converter') is not None:
        doc['converter'] = mod['converter']
    if ext_payload_bytes is not None:
        doc['ext_payload'] = base64.b64encode(ext_payload_bytes).decode('ascii')
        doc['build']['ext_payload_sha256'] = sha(ext_payload_bytes)
    raw = (json.dumps(doc, indent=1) + '\n').encode()
    try:
        m = link.Mod2(json.loads(raw), mid)                # the loader's own validation
    except elemod.ModError as e:
        raise BuildError('the result does not validate: %s' % e)
    path = os.path.join(out_dir, '%s-%s%s.elemod' % (mid, version,
                                                     '-os' + rel.version if ported else ''))
    with open(path, 'wb') as fh:
        fh.write(raw)
    return path, m


def main(argv=None):
    ap = argparse.ArgumentParser(prog='elekloader.sdk.build', description=__doc__.split('\n')[0])
    ap.add_argument('moddir', help='the folder with mod.json')
    ap.add_argument('--stock', default=os.environ.get('ELEKLOADER_STOCK'),
                    help='the stock .syx (default: $ELEKLOADER_STOCK)')
    ap.add_argument('--out', help='where to write the .elemod (default MODDIR/out)')
    a = ap.parse_args(argv)
    if not a.stock:
        ap.error('--stock is required (or set ELEKLOADER_STOCK)')
    try:
        path, m = build(a.moddir, a.stock, a.out)
        if any(x.startswith('sdk_alpha_registration_') for x in m.exports):
            from elekloader.sdk.sdk_alpha_build import sdk_alpha_build   # it imports this module
            os.remove(path)                 # without the SDK step the machine does nothing
            path, m, _ = sdk_alpha_build(a.moddir, a.stock, a.out)
    except (BuildError, OSError, KeyError, ValueError) as e:
        print('BUILD FAILED: %s' % e)
        return 1
    print('BUILT %s' % path)
    print('  %s: .run %d, .fast %d, .bss %d%s bytes; %d sites, %d relocations; imports %s'
          % (m.label(), m.size('.run'), m.size('.fast'), m.size('.bss'),
             ', .payload %d' % m.size('.payload') if m.size('.payload') else '', len(m.sites),
             len(m.relocs), ', '.join(m.imports) or 'nothing'))
    return 0


if __name__ == '__main__':
    # Under -m this file is __main__; run the package's copy so sdk_alpha_build's BuildError is caught.
    from elekloader.sdk import build
    sys.exit(build.main())
