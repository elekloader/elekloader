# SPDX-License-Identifier: GPL-2.0-or-later
"""+Drive storage: the boot allocator's twin and /mods/.store (docs/DRIVE.md, "+Drive storage").

A +Drive mod's storage fields live in the same bytes as the flashed build's, so a save, write-through,
Total Recall, SysEx and library sounds carry them with nothing new. Only the placement moves from build
time to boot: the Drive Loader places the +Drive fields in the bits each scope of the flashed build
leaves free, and keeps where it put them in /mods/.store. This module is that allocator on the computer,
rule for rule, so the loader (mods/drive-loader-ar2) and the host give the same placements and the same
.store bytes for the same inputs.

What the allocator reads from the flashed build is only what the unit can read at boot (Base): each
scope's room, bits used and generation (the descriptor's storage record); the layout ID and its ancestors
(core_store_ids); the lock codes, CCs and inits the build gives its own fields (core_lock_codes,
core_lock_ccs, core_field_inits). The build's lockfile trailer is not read: nothing on the unit reads it.

The rules mirror elekloader/store.py's, turned to face the flashed build:

- the pool of a scope is its bits from the build's used bits up to its room: bits no flashed field has
  ever used. +Drive fields are placed from the room's top down, so a later flashed build that grows from
  its used bits up meets them as late as it can;
- where the build lists the places its lockfile keeps (Base.layout, docs/DRIVE-CARRY.md), a field goes back to the
  one kept for it, with its lock code, and the pool is every bit no listed field takes;
- a field keeps its bits while its mod declares it with the same scope, width and init;
- a field no chosen mod declares any more is parked: it keeps its bits and its values, the core counts
  it as owned (so a save without the mod keeps them), and its mod gets them back when it returns. Only
  FORGET DATA (forget()) drops a parked field;
- any other new field takes never-used bits from the scope's low mark down. When they run out, the
  scope is repacked: its generation goes up, its parked fields are dropped and its fields are packed again
  from the room's top, in (mod id, symbol) order. Projects and sounds saved before then load the scope at
  defaults, the flashed fields' too: the core keeps one generation a scope;
- the same repack happens when the flashed build changes under a field: a new generation of the scope
  (a flashed repack), a field below the build's used bits (the flashed build grew into it) or past its
  room (a core with less room);
- lock codes come from the top of the device's range down (127, 126, ...), past every code the flashed
  build uses; a field keeps its code while it keeps its place, a parked field's code is kept for it, and
  only when the codes above the build's highest are gone is the code freed longest ago given out again.
  A code the flashed build has taken since is given up. Where the device numbers codes per track kind
  (the Analog Four MKII, store.py "Lock codes per track kind"), each kind has its own range and all of
  this happens per kind: a sound field's code is the synth tracks', a kit field's the FX track's, or the
  CV track's when it declares "track": "cv"; a field whose kind changes is a new parameter;
- CCs come from the device's pool from its end, past the build's own; a field keeps its CC wherever it
  is placed, a parked field's CC is kept for it until the never-used CCs run out;
- the core's LFO destination field of a scope (core_lfo_dst, core_fx_lfo_dst) is one more field, of the
  core's id, placed only while a chosen mod has an "lfo" field of that scope, the flashed build places
  none and its core keeps them live (core_lfo_dsts, core-ar2 0.14): it counts in the room and parks like
  a mod's, and the loader writes its descriptor into core_lfo_dsts;
- an "on_request" field (store.py "Fields placed on request") is in the set only while a chosen mod or a
  flashed module (Base.requests, its '?mod:sym' exports) asks for it (Want leaves it out otherwise), so
  without a requester it is not placed, and a placed one parks;
- the live layout ID is the flashed layout's ID while the .store holds nothing and no generation moved;
  otherwise the first 4 bytes of a SHA-256 of the flashed ID, each scope's generation and every field
  (parked ones too) and lock code (layout_id). A park or a return changes no bit, so it keeps the ID. The
  .store keeps the last 15 live IDs before this one: they and the flashed build's lineage are the
  ancestors the core reads data from.

carry() is the way back: the lockfile a build given the unit's .store places its mods from.

fit() decides which mods the room refuses (the last in id order, again until the set fits), before
allocate() places a set that fits. Nothing here reads a clock or iterates in hash order.

/mods/.store (format 1; big-endian, every record 4-byte aligned):

  +0x00 'DLST'; +0x04 u16 format, u16 0; +0x08 u32 size; +0x0c u32 CRC-32 (zlib's) of the file with
  this word zero; +0x10 u32 the flashed layout ID it was written for, u32 the live layout ID;
  +0x18 u8 next code, u8 ID count, then u16 counts of fields, parked fields, codes, freed codes, CCs and
  freed CCs, u16 0; +0x28 per scope (sound, kit, global, track, pattern, project), 8 bytes: u8 the
  flashed generation it was written for, u8 the live generation, u16 the bits from the low mark up a build with a
  layout record lists for named fields (0 without), u32 the low mark (the lowest bit
  the +Drive has given out since the scope's last repack; its room when none);
  then the IDs (u32 each, newest first); the fields, then the parked fields (by scope, then offset;
  parked in the order they were parked): u8 scope (1..6), u8 bits, u16 offset, u32 init, u8 mod id's
  length, u8 symbol's length, u16 0, the two names' bytes, zeros to 4; the codes (by code), then the
  freed codes (freed longest ago first): u8 code, u8 and u8 the names' lengths, u8 0, the names, zeros to
  4; the CCs (by CC), then the freed CCs, likewise with the CC.

Format 2, the same with lock codes per track kind (written only for such a device): +0x18 the synth
tracks' next code, +0x26 the FX track's and +0x27 the CV track's (format 1's u16 0); each code and freed
code record's fourth byte is its kind (1 synth, 2 FX, 3 CV); CC records as format 1. The codes are by
kind, then code.

Format 3, format 2 with the +Drive mods' knob ids (docs/DRIVE.md, "Knob ids on the +Drive"; written only
when the state holds any): after the CC records, u16 runs, u16 freed runs, u32 the next knob id, then each
run (by first id), then each freed run (freed longest ago first): u32 first id, u16 count, u8 the mod id's
length, u8 0, its bytes, zeros to 4. Not part of the layout ID: the ids are not stored data.

Format 4, format 1 with those knob runs after the CC records, as format 3 has them (the Analog Rytm MKII
with +Drive knob ids; written only when the state holds any).

Format 7, format 5's extension scopes and field records with format 3's codes per track kind and knob runs
(the Analog Four MKII with core-a4mk2 0.16's extension; written when the build keeps extension storage). Format 6
is the Rytm's cold scopes (core-ar2 0.29); format 8, format 7 with format 6's cold scopes (core-a4mk2 0.15; written
when the build keeps cold storage).

Flags (the header's u16 at +6, 0 before), bit 0 (FLAG_POOLS): the +Drive mods' ids from id pools follow the
knob runs (docs/DRIVE-POOLS.md; set only when the state holds any, in format 3, 4 or
later, the knob runs' part then always there): u16 ids, u16 freed ids, then each id (by pool, then id), then
each freed id (freed longest ago first): u16 id, u16 the mod's index of it, u8 the pool's name's length, u8 the
mod id's length, u16 0, the two names' bytes, zeros to 4. Bit 1 (FLAG_MACHINES; the Rytm's, docs/DRIVE-MACHINES.md;
likewise only when it holds any, in format 4 or later): the +Drive mods' machine slots follow the pool ids (or the
knob runs, without bit 0): u16 machines, u16 freed machines, then each machine (by slot), then each freed one (as
store.machines leaves them): u8 slot, u8 the mod's index of it, u8 the knobs it asked for, u8 the mod id's length,
the mod id's bytes, zeros to 4. Not part of the layout ID. Another bit set, or bit 0 or 1 in format 1 or 2, reads
as no file.

A file that is missing, cut short, of another format (or of the other one of 1 and 2 than the device
takes) or with a wrong CRC reads as none: a fresh placement, and the items then load those scopes at
defaults.
"""
import copy
import hashlib
import struct
import zlib

from . import desc, store
from .elemod import ModError

MAGIC = b'DLST'
FORMAT = 1
FORMAT_KINDS = 2                                # lock codes per track kind (the Analog Four MKII)
FORMAT_KNOBS = 3                                # format 2 and the +Drive mods' knob ids
FORMAT_ONE_KNOBS = 4                            # format 1 and the +Drive mods' knob ids (the Rytm)
FORMAT_EXT = 5                                  # format 4 with the extension scopes (core-ar2 0.28)
FORMAT_EXT_KINDS = 7                            # format 3 with the extension scopes (core-a4mk2 0.16)
XSCOPES = store.XSCOPES
EXT_ROOM = (store.EXT_SECTORS - 1) * store.EXT_PAYLOAD * 8   # an extension scope's room in bits (store.py's)
FORMAT_COLD = 6                                 # format 5 with the cold scopes (core-ar2 0.29)
FORMAT_COLD_KINDS = 8                           # format 7 with the cold scopes (core-a4mk2 0.15)
CSCOPES = store.CSCOPES
# a cold scope's room in bits: the project's or a global slot's part of a cold area (store.py's 'cold' room)
COLD_ROOM = {'cproject': 1000 * store.COLD_PAYLOAD * 8, 'cglobal': 64 * store.COLD_PAYLOAD * 8}
FAR = XSCOPES + CSCOPES                         # the scopes outside the item's bytes: extension, then cold
SCOPE_OF = {n: s for s, n in store.SCOPE_NUM.items()}   # a .store record's scope number -> its scope
MAX_KNOB_RUNS = 512                             # knob runs, and again freed runs, a .store keeps (dstore.h)
FLAG_POOLS = 1                                  # the header's flags bit 0: the +Drive mods' pool ids
MAX_POOL_IDS = 512                              # pool ids, and again freed ones, a .store keeps (dstore.h)
FLAG_MACHINES = 2                               # the header's flags bit 1: the +Drive mods' machine slots
MAX_LISTED = 1024                               # the fields, and the codes, a layout record lists (dstore.h)
MAX_MACHINES = 64                               # machine slots, and again freed ones, a .store keeps (dstore.h)
KINDS = ('synth', 'fx', 'cv')                   # format 2's kind numbers 1..3
HEAD = 0x28
SCOPE_REC = 8
MAX_IDS = store.MAX_ANCESTORS                   # the last 15 live IDs before this one
ID_HASH = b'ELKDRIVE'                           # the layout ID's hash starts with these bytes
NAME_MAX = 255                                  # a mod id or a symbol, in bytes


def _b(s):
    return s.encode('utf-8')


def _key(f):
    """A field's (mod, sym) in the boot allocator's order: the UTF-8 bytes."""
    return (_b(f['mod']), _b(f['sym']))


def _k(f):
    return (f['mod'], f['sym'])


# ---- what the flashed build gives --------------------------------------------------------------

class Base:
    """The flashed build, as the boot allocator sees it.

    scopes: {scope: (room, used, generation)}, every scope of store.SCOPES; flashed_id and ancestors: the
    build's layout ID and its ancestors (core_store_ids); codes: [(field descriptor, code | flags)]
    (core_lock_codes); ccs: [(field descriptor, CC)] (core_lock_ccs); inits: how many entries
    core_field_inits has; room: {table: spare entries} of the four tables the loader adds to (None for a
    table the build lacks). codes and ccs are None where the build's bytes are not known (a descriptor
    alone): fit() still works, from ncodes (core_lock_codes' count), and allocate() does not. live_dst: the
    core keeps its LFO destinations' fields in RAM (core-ar2 0.14's core_lfo_dsts), so the loader can place
    one at boot; core: the core's id, whose fields those are."""

    def __init__(self, device, scopes, flashed_id, ancestors=(), codes=(), ccs=(), inits=0, room=None, ncodes=0,
                 live_dst=False, core='core', ext=None, nfields=0, cold=None, keeps=(), flashed_keys=None,
                 requests=(), layout=None):
        self.device = device
        # what the build's lockfile keeps, from the descriptor's layout record (ABI 1.5): {'fields': [field, with
        # 'freed'], 'codes', 'pool_ids', 'machines' (freed ones)}. A +Drive field takes the place the lockfile kept
        # for it, and the bits between the listed fields are free. None without: all below the used mark is taken
        self.layout = layout
        # the flashed modules' storage requests ({(mod id, sym)}, their '?mod:sym' exports): a +Drive mod's
        # "on_request" field they name is placed as if a +Drive mod asked for it
        self.requests = frozenset(requests)
        # the keyed scopes (KEYS) whose fields the core keeps for loaded mods too, from its exports (core_scene_moved,
        # core_perf_moved, core_step_moved, core_sample_field), and how many flashed core_ext_fields entries carry
        # each key's flag ({key: n}; None where the build's entries are not known, a descriptor alone)
        self.keeps = frozenset(keeps) if ext is not None else frozenset()
        self.flashed_keys = None if flashed_keys is None else dict(flashed_keys)
        # core-ar2 0.28: the descriptor's extension record, {'used': {xscope: bits}, 'gen': {xscope: generation},
        # 'ram', 'bytes', 'sectors'}; None for a build without extension storage. nfields: core_ext_fields'
        # flashed entries (the loader's are indices nfields..)
        self.ext = None if ext is None else {'used': dict(ext['used']), 'gen': dict(ext['gen']),
                                             'ram': ext.get('ram', 0), 'bytes': ext.get('bytes', 0),
                                             'sectors': ext.get('sectors', store.EXT_SECTORS)}
        self.nfields = nfields
        # core-ar2 0.29: the descriptor's cold rows, {'used': {cscope: bits}, 'gen': {cscope: generation}}; None for
        # a build without cold blobs (only with the extension: a core that keeps cold keeps the extension)
        self.cold = None if cold is None or ext is None else {'used': dict(cold['used']), 'gen': dict(cold['gen'])}
        self.live_dst, self.core = live_dst, core
        self.scopes = {s: tuple(scopes[s]) for s in store.SCOPES}
        self.flashed_id, self.ancestors = flashed_id, list(ancestors)
        self.codes = None if codes is None else [tuple(c) for c in codes]
        self.ccs = None if ccs is None else [tuple(c) for c in ccs]
        self.inits = inits
        self.ncodes = len(self.codes) if self.codes is not None else ncodes
        self.room = dict(room) if room is not None else {t: 256 for t in TABLES}
        first, last = store.code_range(device)
        self.first_code, self.last_code = first, last
        self.pool, self.fx_taken = store.cc_pool(device)
        self.kinds = store.kinds(device)        # () where one range serves every track

    def info(self, s):
        """(room, used, generation) of a scope, an extension scope's from the extension record."""
        if s in XSCOPES:
            return EXT_ROOM, self.ext['used'][s], self.ext['gen'][s]
        if s in CSCOPES:
            return COLD_ROOM[s], self.cold['used'][s], self.cold['gen'][s]
        return self.scopes[s]

    def listed(self, s):
        """The spans of an item scope the flashed build's listed fields take, live and freed, sorted; without a
        layout record, everything below the used mark."""
        if self.layout is None:
            used = self.scopes[s][1]
            return [(0, used)] if used else []
        return store._spans(f for f in self.layout['fields'] if f['scope'] == s)

    def free_bits(self, s):
        """The bits of an item scope no flashed field takes."""
        room = self.scopes[s][0]
        return room - sum(max(0, min(b, room) - a) for a, b in self.listed(s))

    def named_bits(self, s, low):
        """How many bits of an item scope from low up the build lists for named fields (.store's count: a build
        that lists more, and not for a field .store holds, gave out bits the +Drive may have used)."""
        return sum(b - max(a, low) for a, b in store._spans(
            f for f in self.layout['fields'] if f['scope'] == s and f['mod']) if b > low)

    def far_scopes(self):
        """The scopes outside the items' bytes this build keeps: the extension's, then the cold ones."""
        return (XSCOPES if self.ext is not None else ()) + (CSCOPES if self.cold is not None else ())

    def all_scopes(self):
        return store.SCOPES + self.far_scopes()

    def code_set(self):
        return {c & 0xFF for _d, c in self.codes or ()}

    def entry_kind(self, d, c):
        """A flashed core_lock_codes entry's kind (core-a4mk2's lock.c kind_of_entry), None without kinds."""
        if not self.kinds:
            return None
        scope = d >> 28
        return 'synth' if scope in (1, 7) else 'cv' if c & store.CV_FLAG else 'fx'   # 7: a field in xsound

    def kind_codes(self, kind):
        """The flashed build's codes of a kind (of every kind where codes have none)."""
        return {c & 0xFF for d, c in self.codes or () if self.entry_kind(d, c) == kind}

    def kind_count(self, kind):
        """How many entries of core_lock_codes the flashed build has of a kind (from ncodes without
        kinds or where its entries are not known)."""
        if not self.kinds:
            return self.ncodes
        return sum(1 for d, c in self.codes or () if self.entry_kind(d, c) == kind)

    def cc_set(self):
        return {c for _d, c in self.ccs or ()}

    def lfo_dst(self, scope):
        """Does the build place the core's LFO destination field for this scope (core_lfo_dst for sound,
        core_fx_lfo_dst for kit)? It does when one of its own fields of the scope is an LFO destination."""
        n = store.SCOPE_NUM[scope]
        return any(c & store.LFO_FLAG and d >> 28 == n for d, c in self.codes or ())

    def dst_fields(self, decls, lfos):
        """The core's LFO destination fields the +Drive places for these declarations ([(mod, sym, scope,
        bits)]) and LFO destinations ({(mod, sym)}): for each scope with an "lfo" field, where the core keeps
        the field live and the flashed build does not place it. -> [(core, sym, scope, bits)]."""
        if not self.live_dst:
            return []
        scope_of = {(d[0], d[1]): d[2] for d in decls}
        out = []
        for sym, scope, bits in ((store.LOCK_DST, 'sound', store.lock_dst_bits(self.device)),
                                 (store.FX_LOCK_DST, 'kit', store.fx_lock_dst_bits(self.device))):
            if bits and not self.lfo_dst(scope) and any(scope_of.get(k) == scope for k in lfos):
                out.append((self.core, sym, scope, bits))
        return out

    @classmethod
    def from_build(cls, build):
        """A drive.Build (a descriptor, with or without the image) -> Base."""
        d = build.d
        sc = {n: (r, u, g) for n, r, u, g in d['storage']['scopes']}
        if set(sc) != set(store.SCOPES):
            raise ModError('the build keeps no mod storage: its core has no __store_gen')

        def entries(name, size):
            i = build.table.get(name)
            if i is None:
                return None
            t = build.tables[i]
            if t['count'] == 0:
                return []
            raw = build.ram(t['address'], t['entry'] * t['count'])
            if raw is None:
                return None
            return [struct.unpack_from('>' + 'I' * (t['entry'] // 4), raw, k * t['entry'])[:size]
                    for k in range(t['count'])]
        ids = entries(store.IDS_TABLE, 1)
        codes = entries(store.CODES_TABLE, 2)
        ccs = entries(store.CCS_TABLE, 2)
        room = {}
        for name in TABLES:
            i = build.table.get(name)
            room[name] = None if i is None else build.tables[i]['capacity'] - build.tables[i]['count']
        i = build.table.get(store.INITS_TABLE)
        inits = 0 if i is None else build.tables[i]['count']
        fid = ids[0][0] if ids else None        # None: not known from a descriptor alone
        i = build.table.get(store.CODES_TABLE)
        ncodes = 0 if i is None else build.tables[i]['count']
        core = build.modules[0]['name'] if build.modules else 'core'
        x = getattr(build, 'ext', d.get('ext'))   # drive.Build: None without core_ext_layout and core_ext_fields
        ext = None if not x else {'used': {n: u for n, u, _g in x['scopes'] if n in XSCOPES},
                                  'gen': {n: g for n, _u, g in x['scopes'] if n in XSCOPES},
                                  'ram': x['ram'], 'bytes': x['bytes'], 'sectors': x['sectors']}
        # core-ar2 0.29: the record's cold rows (drive.Build drops them without core_ext_cold)
        cold = None if not x or not all(c in [n for n, _u, _g in x['scopes']] for c in CSCOPES) else \
            {'used': {n: u for n, u, _g in x['scopes'] if n in CSCOPES},
             'gen': {n: g for n, _u, g in x['scopes'] if n in CSCOPES}}
        j = build.table.get(store.FIELDS_TABLE)
        nfields = 0 if j is None else build.tables[j]['count']
        fe = entries(store.FIELDS_TABLE, 1)
        flashed_keys = None if fe is None else {k: sum(1 for (e,) in fe if _entry_key(e) == k) for k in KEYS}
        ex = build.flashed_exports
        keeps = {k for k, syms in KEEP_SYMS.items() if any(x in ex for x in syms)}
        requests = {tuple(x[len(desc.REQUEST):].split(':', 1)) for x in ex
                    if x.startswith(desc.REQUEST) and ':' in x}
        return cls(build.device_key, sc, fid, [a[0] for a in (ids or [])[1:]],
                   [] if codes is None and i is None else codes,
                   [] if ccs is None and build.table.get(store.CCS_TABLE) is None else ccs, inits, room, ncodes,
                   live_dst=LFO_DSTS in ex, core=core, ext=ext, nfields=nfields, cold=cold, keeps=keeps,
                   flashed_keys=flashed_keys, requests=requests, layout=getattr(build, 'layout', None))

    def sizing(self):
        """The base for sizing a placement where the build's tables are not known (a descriptor alone, as
        /mods/.build serves it): self where they are; else a copy that takes the flashed build to hold no lock codes
        or CCs, and 0 for its layout ID. allocate() then places the fields where the flashed build's tables would
        (and so the extension's RAM, Placed.ext_ram, comes out the same), but its codes, CCs, layout ID and .store
        bytes mean nothing. One difference: with no flashed codes the build places no LFO destination field of its
        own (lfo_dst()), so where a +Drive mod's "lfo" field and the flashed build's both use a scope, the copy also
        places the core's destination field there, a few bits more of inline room, which can only move a "prefer"
        field to the extension: the sizing then errs on the larger extension RAM."""
        if self.codes is not None and self.ccs is not None and self.flashed_id is not None:
            return self
        b = copy.copy(self)
        b.codes = [] if self.codes is None else self.codes
        b.ccs = [] if self.ccs is None else self.ccs
        b.flashed_id = 0 if self.flashed_id is None else self.flashed_id
        b.ncodes = self.ncodes                  # fit() keeps counting the flashed codes from the descriptor
        return b


LFO_DSTS = 'core_lfo_dsts'                      # core-ar2 0.14: the LFO destinations' fields, live (sound, kit)
SAMPLE_FIELD = 'core_sample_field'              # core-ar2 0.30: the sample identities' descriptor, live (slots.c)
# a keyed field: one value per scene, performance, sample slot or step, laid out as the array (or, for a sample,
# the blob) it stands for (store.expand_samples, store.expand_scenes); its key in a .store field record's fourth
# byte (format 5 and 6: 0 none), its flag in its core_ext_fields entry (store.py's), and the exports of a core
# that keeps such fields for loaded mods too
KEYS = ('scene', 'perf', 'sample', 'step')
KEY_NUM = {k: i + 1 for i, k in enumerate(KEYS)}
KEY_FLAG = {'scene': store.SCENE_FLAG, 'perf': store.PERF_FLAG, 'sample': store.SAMPLE_FLAG, 'step': store.STEP_FLAG}
KEEP_SYMS = {'scene': (store.SCENE_SYM,), 'perf': (store.SCENE_SYM, store.PERF_SYM), 'step': (store.STEP_SYM,),
             'sample': (SAMPLE_FIELD,)}
KEY_SCOPE = {'scene': ('xkit',), 'perf': ('xkit',), 'step': ('xtrack',), 'sample': ('xproject', 'cproject')}


def _entry_key(e):
    """A core_ext_fields entry's first word -> its key, or None."""
    return next((k for k in KEYS if e & KEY_FLAG[k]), None) if e >> 24 & 15 else None


TABLES = (store.CODES_TABLE, store.CCS_TABLE, store.INITS_TABLE, store.HANDLES_TABLE, store.FIELDS_TABLE)


# ---- the chosen mods ---------------------------------------------------------------------------

class Want:
    """The storage the chosen +Drive mods declare, in id order (UTF-8 bytes)."""

    def __init__(self, mods, requests=()):
        """mods: [mod document (a dict with "id", "storage" and "storage_requests")], any order; requests: the
        flashed build's storage requests (Base.requests). An "on_request" field no mod of the set and no flashed
        module asks for is left out, as if not declared (so a placed one parks)."""
        self.mods = sorted((m['id'] for m in mods), key=_b)
        self.flashed_requests = frozenset(requests)
        self.on_request, self.asks = set(), {}  # the "on_request" fields; each mod's requests
        self.decls, self.locks, self.ccs, self.inits = [], set(), set(), {}
        self.lfos, self.rough, self.routes, self.handles, self.cvs = set(), set(), set(), set(), set()
        # core-ar2 0.28: each field's "inline" (True, False or store.PREFER), and arrays' counts and blobs' bytes
        self.inline, self.counts, self.blobs = {}, {}, {}
        self.cold = set()                       # core-ar2 0.29: the cold blobs ("cold": true)
        self.keys = {}                          # the keyed fields: {(mod, sym): 'scene', 'perf', 'sample' or 'step'}
        self.pins = {}                          # the fields with an "offset": {(mod, sym): their first bit}
        for m in sorted(mods, key=lambda m: _b(m['id'])):
            mid = m['id']
            # sample, scene, perf and step fields, as the arrays and blobs the flashed linker lays them out as
            m, smp = store.expand_samples(m)
            m, per = store.expand_scenes(m)
            self.keys.update({(mid, s): 'sample' for s in smp})
            self.keys.update({(mid, s): v for s, v in per.items()})
            self.cold.update((mid, s) for s in store.parse_cold(m))
            for sym, scope, bits in store.parse_decls(m):
                self.decls.append((mid, sym, scope, bits))
            self.inline.update({(mid, s): v for s, v in store.parse_inline(m).items()})
            self.counts.update({(mid, s): v for s, v in store.parse_counts(m).items()})
            self.blobs.update({(mid, s): v for s, v in store.parse_blobs(m).items()})
            for name, out in (('locks', self.locks), ('ccs', self.ccs), ('lfos', self.lfos),
                              ('rough', self.rough), ('routes', self.routes), ('handles', self.handles)):
                out.update((mid, s) for s in getattr(store, 'parse_' + name)(m))
            self.inits.update({(mid, s): v for s, v in store.parse_inits(m).items()})
            self.cvs.update((mid, s) for s in store.parse_cvs(m))
            self.pins.update({(mid, s): v for s, v in store.parse_offsets(m).items()})
            self.on_request.update((mid, s) for s in store.parse_on_request(m))
            self.asks[mid] = set(store.parse_requests(m))
        self._drop_unrequested()

    def _drop_unrequested(self):
        """Leave out the "on_request" fields of this set that nothing asks for (store.unrequested)."""
        asked = set(self.flashed_requests).union(*self.asks.values())
        off = {k for k in self.on_request if k not in asked}
        if not off:
            return
        self.decls = [d for d in self.decls if (d[0], d[1]) not in off]
        for name in ('locks', 'ccs', 'lfos', 'rough', 'routes', 'handles', 'cvs', 'cold'):
            setattr(self, name, {k for k in getattr(self, name) if k not in off})
        for name in ('inits', 'inline', 'counts', 'blobs', 'keys', 'pins'):
            setattr(self, name, {k: v for k, v in getattr(self, name).items() if k not in off})
        self.on_request -= off

    def of(self, mods):
        """The same declarations, of the given mods only."""
        w = Want([], self.flashed_requests)
        keep = set(mods)
        w.mods = [m for m in self.mods if m in keep]
        w.on_request = {k for k in self.on_request if k[0] in keep}
        w.asks = {m: set(v) for m, v in self.asks.items() if m in keep}
        w.decls = [d for d in self.decls if d[0] in keep]
        for name in ('locks', 'ccs', 'lfos', 'rough', 'routes', 'handles', 'cvs', 'cold'):
            setattr(w, name, {k for k in getattr(self, name) if k[0] in keep})
        w.inits = {k: v for k, v in self.inits.items() if k[0] in keep}
        for name in ('inline', 'counts', 'blobs', 'keys', 'pins'):
            setattr(w, name, {k: v for k, v in getattr(self, name).items() if k[0] in keep})
        w._drop_unrequested()                   # a requester left out takes its requests with it
        return w

    def mode(self, k, ext=True):
        """Where a field may go: True inline, False its extension record, store.PREFER either; an array or a blob
        is the extension's. Without extension storage (ext False) every field is inline."""
        if not ext:
            return True
        if k in self.counts or k in self.blobs:
            return False
        v = self.inline.get(k, store.PREFER)
        return v if isinstance(v, bool) else store.PREFER

    def far(self, k, scope):
        """The scope a field goes to outside its item's bytes: a cold blob's cold scope (core-ar2 0.29), any
        other field's extension scope."""
        return 'c' + scope if k in self.cold else 'x' + scope

    def shape(self, k, bits):
        """A field's dict without scope or offset: bits, and count or bytes where it has them."""
        f = {'bits': bits}
        if k in self.counts:
            f['count'] = self.counts[k]
        if k in self.blobs:
            f['bytes'] = self.blobs[k]
        if k in self.keys:
            f['key'] = self.keys[k]
        return f

    def kind(self, k):
        """A lockable field's track kind ('synth', 'fx' or 'cv'), on a device with kinds."""
        scope = next(d[2] for d in self.decls if (d[0], d[1]) == k)
        return 'synth' if scope == 'sound' else 'cv' if k in self.cvs else 'fx'


def _no_cv(base, want):
    if want.cvs and 'cv' not in base.kinds:
        mid, s = min(want.cvs, key=lambda k: (_b(k[0]), _b(k[1])))
        raise ModError('%s: storage field %r: +Drive storage has no CV track' % (mid, s))
    if base.ext is None and (want.counts or want.blobs):
        mid, s = min(list(want.counts) + list(want.blobs), key=lambda k: (_b(k[0]), _b(k[1])))
        raise ModError('%s: storage field %r: an array or a byte blob needs extension storage, which the flashed '
                       'build keeps none of (core-ar2 0.28)' % (mid, s))
    if base.cold is None and want.cold:
        mid, s = min(want.cold, key=lambda k: (_b(k[0]), _b(k[1])))
        raise ModError('%s: storage field %r: a cold blob ("cold": true) needs cold storage, which the flashed '
                       'build keeps none of (core-ar2 0.29)' % (mid, s))


def _no_key(base, want):
    """A keyed field the flashed core keeps none of (allocate's message; fit refuses its mod instead)."""
    for k, key in sorted(want.keys.items(), key=lambda kv: (_b(kv[0][0]), _b(kv[0][1]))):
        if key not in base.keeps:
            raise ModError('%s: storage field %r: a %s-scope field ("scope": "%s") needs a flashed core that keeps '
                           'them for loaded mods (%s), which this build\'s does not'
                           % (k[0], k[1], key, key, ' or '.join(KEEP_SYMS[key])))


def _with_core(base, want):
    """want with the core's sample identities (store.SAMPLE_IDS, a project blob in the extension) when a chosen mod
    has a sample-scope field and the flashed build places none (it has no sample field of its own). The core's
    field is not a mod's: fit() never refuses it, and the loader writes its descriptor into core_sample_field."""
    if 'sample' not in want.keys.values() or base.ext is None or (base.flashed_keys or {}).get('sample'):
        return want
    w = want.of(want.mods)
    k = (base.core, store.SAMPLE_IDS)
    w.decls = w.decls + [(base.core, store.SAMPLE_IDS, 'project', 8)]
    w.blobs = {**w.blobs, k: store.SAMPLE_IDS_BYTES}
    w.inline = {**w.inline, k: False}
    return w


# ---- where each field goes (core-ar2 0.28) -----------------------------------------------------

def _x(s):
    return 'x' + s


def _wide(f):
    """Does a placed field need a core_ext_fields entry: an extension field from bit store.WIDE, an array or a
    byte blob (store._wide's rule)?"""
    return f['scope'] in CSCOPES or \
        f['scope'] in XSCOPES and (f['offset'] >= store.WIDE or bool(f.get('count')) or bool(f.get('bytes')))


def _xpack(base, xs, fs, held=(), pins=None, room=None, low=0):
    """Place fields of an extension scope above the flashed build's used bits and the low mark low (the scope's
    bits any field holds or held: a forgotten field's stay unused until a repack), clear of held (placed fields), each
    at the lowest bits that take it inside a sector's payload (store._fit), in the order given; first the pinned
    ones (pins {(mod, sym): offset}, a mod.json "offset") at their offsets. Changes each f's offset; -> the scope's
    end bit, or None where a pinned field's bits are taken. A cold scope's (core-ar2 0.29) likewise, its blobs on
    a byte, across sectors, inside the cold area's part. room: past the scope's own (a need's count)."""
    pins = pins or {}
    room = base.info(xs)[0] if room is None else room
    used = base.info(xs)[1]
    taken = [(0, max(used, low))] + store._spans(held)
    end = max([used] + [b for _a, b in taken])
    for f in [f for f in fs if (f['mod'], f['sym']) in pins] + [f for f in fs if (f['mod'], f['sym']) not in pins]:
        at = pins.get((f['mod'], f['sym']))
        if at is not None:
            if at + store._span(f) > room or any(a < at + store._span(f) and at < b for a, b in taken):
                return None
        else:
            at = store._fit(taken, f, room, store._page(xs))
        if at is None:
            raise ModError("the +Drive mods need more %s storage than a project's %s has"
                           % (xs, 'cold area' if xs in CSCOPES else 'extension'))
        f['offset'] = at
        taken.append((at, at + store._span(f)))
        end = max(end, at + store._span(f))
    return end


def ext_geo(base, ends):
    """The extension a set of extension scopes' end bits ({xscope: bits}, at least the flashed build's) needs:
    store.ext_geometry's, its sectors past the budget too; None where no scope has a field."""
    lock = {'generation': dict(base.ext['gen']), 'next': {xs: max(ends.get(xs, 0), base.ext['used'][xs])
                                                          for xs in XSCOPES}}
    return store.ext_geometry(lock, base.device, limit=False)


def _pinned_scope(base, w, d):
    """The scope of a field with an "offset" (d a decl (mod, sym, scope, bits)): its scope "inline": true, its far
    scope "inline": false (an array, a blob, a cold blob), and "prefer" its scope where its bits lie in what the
    flashed build leaves of the item's, else its far scope."""
    k, scope = (d[0], d[1]), d[2]
    m = w.mode(k, base.ext is not None)
    if m is True:
        return scope
    if m is False:
        return w.far(k, scope)
    room = base.scopes[scope][0]
    lo, hi = w.pins[k], w.pins[k] + d[3]
    return scope if hi <= room and not any(a < hi and lo < b for a, b in base.listed(scope)) else w.far(k, scope)


def _pin_clash(base, w, homes=()):
    """The first field with an "offset" (mods in id order, each one's fields in its order) whose bits are not all
    there for it: before what the flashed build uses of its scope, past the scope's room, across a sector's payload
    in an extension record (an array longer than one: not from a payload's first bit), or on an earlier pinned
    field's bits. -> ((mod, sym), the bits that clash), or None."""
    spans = {}
    for d in w.decls:
        k = (d[0], d[1])
        if k not in w.pins or k in homes:
            continue
        s, f = _pinned_scope(base, w, d), w.shape(k, d[3])
        room, used, _g = base.info(s)
        lo, n = w.pins[k], store._span(f)
        hi = lo + n
        under = sum(max(0, min(hi, b) - max(lo, a)) for a, b in base.listed(s)) if s in store.SCOPES \
            else max(0, used - lo)
        bad = min(n, under + max(0, hi - room))
        page = None if f.get('bytes') else store._page(s)
        if bad or not page:
            pass
        elif n <= page and lo // page != (hi - 1) // page:
            bad = hi - (hi - 1) // page * page
        elif n > page and lo % page:
            bad = page - lo % page
        if not bad:
            bad = sum(max(0, min(hi, b) - max(lo, a)) for a, b in spans.get(s, ()))
        if bad:
            return k, bad
        spans.setdefault(s, []).append((lo, hi))
    return None


def _top_place(top, used, pinned, musts, prefs, listed=()):
    """A scope's inline fields around pinned ones, from top down: pinned [(offset, bits)] stay; each of musts (bits),
    then each of prefs, goes at the highest bits below top clear of those placed, a must below used (below 0) too,
    a pref only at or above used. -> ([musts' offsets], [prefs' offsets, None for one with no room], the lowest
    bit placed, top for none). listed: the flashed build's spans (Base.listed with a layout record), which stay clear
    too and don't count in the lowest bit."""
    ours = [(a, a + n) for a, n in pinned]
    taken = list(listed) + ours

    def fit(n):
        at = top - n
        while True:
            hit = [a for a, b in taken if at < b and a < at + n]
            if not hit:
                return at
            at = min(hit) - n
    mo, po = [], []
    for n in musts:
        mo.append(fit(n))
        taken.append((mo[-1], mo[-1] + n))
        ours.append(taken[-1])
    for n in prefs:
        at = fit(n)
        po.append(at if at >= used else None)
        if at >= used:
            taken.append((at, at + n))
            ours.append(taken[-1])
    return mo, po, min([top] + [a for a, _e in ours])


def _around(base, s):
    """Where an item scope's +Drive fields start and what they go around: (the used mark, no spans), or with a
    layout record (0, the listed spans)."""
    return (base.scopes[s][1], []) if base.layout is None else (0, base.listed(s))


def _homes(base, w):
    """The fields of w the flashed build's lockfile keeps a place for: a freed field of the same mod, name and shape
    (scope, bits, init, count, bytes, cold), where the field may go ("inline", "offset"); of several, the newest.
    -> {(mod, sym): the listed field}."""
    if base.layout is None:
        return {}
    freed = {}
    for f in base.layout['fields']:
        if f['freed'] and f['mod']:
            freed.setdefault((f['mod'], f['sym']), []).append(f)
    out = {}
    dst = base.dst_fields(w.decls, w.lfos)
    for mid, sym, scope, bits in w.decls + dst:
        k = (mid, sym)
        mode = True if (mid, sym, scope, bits) in dst else w.mode(k, base.ext is not None)
        for f in freed.get(k, ()):
            if (store.base_scope(f['scope']), f['bits'], f.get('init', 0), f.get('count', 0), f.get('bytes', 0)) != \
                    (scope, bits, w.inits.get(k, 0), w.counts.get(k, 0), w.blobs.get(k, 0)) \
                    or f['scope'] not in base.all_scopes() or (f['scope'] in CSCOPES) != (k in w.cold) \
                    or k in w.pins and w.pins[k] != f['offset'] \
                    or mode != store.PREFER and mode != (f['scope'] in store.SCOPES):
                continue
            out[k] = f
    return out


def _fresh_scopes(base, w, low=None):
    """Each field's scope in a fresh placement of w: an "inline": true field its scope; an "inline": false
    field, an array or a blob its extension scope; a "prefer" field its scope while the bits the build leaves
    take it after the "inline": true fields (in (mod id, symbol) order), else its extension scope. A field with an
    "offset" goes where _pinned_scope says, and in a scope with one the others go around it (_top_place: the
    "inline": true fields and the core's LFO fields, then the "prefer" ones); low, a dict, gets such a scope's
    lowest bit. A field the flashed build keeps a place for (_homes) goes there, and with a layout record every
    scope's others go around the listed fields. -> {(mod, sym): scope}."""
    ext = base.ext is not None
    out, free = {}, {}
    homes = _homes(base, w)                     # on places the flashed build keeps: the others go around them
    decls = [d for d in w.decls if (d[0], d[1]) not in homes]
    extra = [d for d in base.dst_fields(w.decls, w.lfos) if (d[0], d[1]) not in homes]
    by = sorted(decls, key=lambda d: (_b(d[0]), _b(d[1])))
    pinned = {(d[0], d[1]): _pinned_scope(base, w, d) for d in decls if (d[0], d[1]) in w.pins}
    around = {}
    for s in store.SCOPES:
        room, used, _g = base.scopes[s]
        free[s] = room - used - sum(d[3] for d in extra if d[2] == s) \
            - sum(d[3] for d in decls if d[2] == s and w.mode((d[0], d[1]), ext) is True)
        if s in pinned.values() or base.layout is not None:
            musts = sorted((d for d in decls + extra if d[2] == s and (d[0], d[1]) not in pinned
                            and (d in extra or w.mode((d[0], d[1]), ext) is True)), key=lambda d: (_b(d[0]), _b(d[1])))
            prefs = [d for d in by if d[2] == s and (d[0], d[1]) not in pinned
                     and w.mode((d[0], d[1]), ext) == store.PREFER]
            floor, listed = _around(base, s)
            _mo, po, lo = _top_place(room, floor, [(w.pins[(d[0], d[1])], d[3]) for d in decls
                                                   if pinned.get((d[0], d[1])) == s],
                                     [d[3] for d in musts], [d[3] for d in prefs], listed)
            around.update({(d[0], d[1]): at is not None for d, at in zip(prefs, po)})
            if low is not None:
                low[s] = lo
    for mid, sym, scope, bits in by:
        k, m = (mid, sym), w.mode((mid, sym), ext)
        if k in pinned:
            out[k] = pinned[k]
        elif m is True:
            out[k] = scope
        elif m is False:
            out[k] = w.far(k, scope)
        elif k in around:
            out[k] = scope if around[k] else _x(scope)
        elif bits <= free[scope]:
            out[k] = scope
            free[scope] -= bits
        else:
            out[k] = _x(scope)
    out.update({k: f['scope'] for k, f in homes.items()})
    return out


def _ext_need(base, w):
    """(sectors a fresh placement of w's extension fields needs, core_ext_fields entries they take)."""
    if base.ext is None:
        return 0, 0
    sc, homes = _fresh_scopes(base, w), _homes(base, w)
    fs = {xs: [] for xs in XSCOPES}
    for mid, sym, scope, bits in sorted(w.decls, key=lambda d: (_b(d[0]), _b(d[1]))):
        if sc[(mid, sym)] in XSCOPES and (mid, sym) not in homes:
            f = dict(w.shape((mid, sym), bits), mod=mid, sym=sym, scope=sc[(mid, sym)])
            fs[f['scope']].append(f)
    fixed = sum(1 for k, v in sc.items() if v in CSCOPES) + sum(1 for f in homes.values() if f['scope'] in XSCOPES
                                                                and _wide(f))
    wide = sum(1 for xs in XSCOPES for f in fs[xs] if f.get('count') or f.get('bytes')) + fixed
    try:
        ends = {xs: _xpack(base, xs, fs[xs], pins=w.pins) for xs in XSCOPES}
    except ModError:                            # a field past an extension scope's room: past the budget too
        return base.ext['sectors'] + 1, wide
    g = ext_geo(base, ends)
    return (g['sectors'] if g else 0), sum(1 for xs in XSCOPES for f in fs[xs] if _wide(f)) + fixed


# ---- the room ----------------------------------------------------------------------------------

def _needs(base, w):
    """[(what, needed, there is, uses(field))] in the order fit() checks them. A field the flashed build keeps a
    place for (_homes) takes no room of its scope; it still takes its table entries and its code."""
    homes = _homes(base, w)
    clash = _pin_clash(base, w, homes)
    if clash:                                   # a field with an "offset" whose bits are not there: first
        return [('offset', clash[1], 0, {clash[0]}.__contains__)]
    out = []
    extra = [d for d in base.dst_fields(w.decls, w.lfos) if (d[0], d[1]) not in homes]
    low = {}
    sc = _fresh_scopes(base, w, low)
    for s in store.SCOPES:
        room, used, _g = base.scopes[s]
        mine = {(d[0], d[1]) for d in w.decls if sc[(d[0], d[1])] == s and (d[0], d[1]) not in homes}
        more = sum(d[3] for d in extra if d[2] == s)     # the core's LFO field, for the scope's "lfo" fields
        n = sum(d[3] for d in w.decls if (d[0], d[1]) in mine) + more
        if base.layout is not None:             # around the listed fields: short when one found no gap
            have = base.free_bits(s)
            out.append((s, max(n, have + 1) if low[s] < 0 else n, have, mine.__contains__))
            continue
        if s in low:                            # pinned fields: the others around them, down to the lowest bit
            n = room - low[s]
        out.append((s, n, room - used, mine.__contains__))
    if base.ext is not None:                    # core-ar2 0.28: a project's extension, then its table's entries
        xmine = {k for k, v in sc.items() if v in XSCOPES and k not in homes}
        fmine = {k for k, v in sc.items() if v in FAR}
        sectors, wide = _ext_need(base, w)
        out.append(('extension', sectors, base.ext['sectors'], xmine.__contains__))
        for cs in CSCOPES if base.cold is not None else ():   # core-ar2 0.29: each cold scope's part, in bits
            cmine = {k for k, v in sc.items() if v == cs and k not in homes}
            n = sum(8 * w.blobs[k] for k in cmine)
            if any(k in w.pins for k in cmine):     # pinned blobs: where the packing ends
                fs = [dict(w.shape(k, 8), mod=k[0], sym=k[1]) for k in sorted(cmine, key=lambda k: (_b(k[0]), _b(k[1])))]
                n = _xpack(base, cs, fs, pins=w.pins, room=1 << 40) - base.cold['used'][cs]
            out.append((cs, n, COLD_ROOM[cs] - base.cold['used'][cs], cmine.__contains__))
        have = base.room.get(store.FIELDS_TABLE)
        out.append((store.FIELDS_TABLE, wide, 0 if have is None else have, fmine.__contains__))
        for key in ('scene', 'perf', 'step'):   # the fields of each key a core keeps (scenekeep.c SK_MAX)
            kmine = {k for k, v in w.keys.items() if v == key}
            out.append((key + '-fields', len(kmine), store.MAX_SCENE_FIELDS - (base.flashed_keys or {}).get(key, 0),
                        kmine.__contains__))
    span = base.last_code - base.first_code + 1
    if base.kinds:                              # one range a track kind: 'codes-synth', 'codes-fx', 'codes-cv'
        for kd in base.kinds:
            mine = {k for k in w.locks if w.kind(k) == kd}
            out.append(('codes-' + kd, len(mine), span - base.kind_count(kd), mine.__contains__))
    else:
        out.append(('codes', len(w.locks), span - base.ncodes, w.locks.__contains__))
    for t, n, uses in ((store.CODES_TABLE, len(w.locks), w.locks.__contains__),
                       (store.INITS_TABLE, len(w.inits), w.inits.__contains__),
                       (store.HANDLES_TABLE, len(w.handles), w.handles.__contains__)):
        have = base.room.get(t)
        have = 0 if have is None else min(have, store.MAX_INITS - base.inits) if t == store.INITS_TABLE else have
        out.append((t, n, have, uses))
    return out


def fit(base, want):
    """Which mods the room refuses: while a scope's pool, the free lock codes or a table's spare entries are
    short (in that order: scopes in store.SCOPES order, codes, then the tables core_lock_codes,
    core_field_inits and core_handles), the last mod in id order that needs them is refused, and the check
    runs again. Parked fields never refuse a mod: a repack drops them. A full core_lock_ccs refuses nothing:
    a field then has no CC. -> [(mod id, what, short by)], in refusal order; what is a scope, 'codes' (on
    a device with kinds 'codes-synth', 'codes-fx' and 'codes-cv', in that order) or a table's name. With
    extension storage (core-ar2 0.28) a field goes where _fresh_scopes puts it: a scope then counts only the
    fields that stay in it, and after the scopes come 'extension' (a project's sectors) and core_ext_fields
    (the wide fields', arrays' and blobs' entries)."""
    _no_cv(base, want)
    alive, out = list(want.mods), []
    while True:
        w = want.of(alive)
        # a keyed field the core keeps none of (dstore.c ds_fit_one): its last mod, before any room
        no = [k[0] for k, key in w.keys.items() if key not in base.keeps]
        if no:
            last = [m for m in alive if m in no][-1]
            key = [key for k, key in w.keys.items() if k[0] == last and key not in base.keeps][-1]
            alive.remove(last)
            out.append((last, key + '-fields', 1))
            continue
        w = _with_core(base, w)
        short = next(((what, n - have, uses) for what, n, have, uses in _needs(base, w) if n > have), None)
        if short is None:
            return out
        what, by, uses = short
        users = {d[0] for d in w.decls if uses((d[0], d[1]))}
        if not users & set(alive):              # only the core's sample identities: the mods that make it needed
            users = {k[0] for k, v in w.keys.items() if v == 'sample'}
        last = [m for m in alive if m in users][-1]
        alive.remove(last)
        out.append((last, what, by))


# ---- the state: /mods/.store -------------------------------------------------------------------

def fresh(base):
    """An empty state. An extension scope's mark ('low') is its end: the highest bit the +Drive has given out,
    from the flashed build's used bits up (extension records grow up, not down)."""
    sc = {s: {'fgen': base.scopes[s][2], 'gen': base.scopes[s][2], 'low': base.scopes[s][0]} for s in store.SCOPES}
    if base.ext is not None:
        sc.update({xs: {'fgen': base.ext['gen'][xs], 'gen': base.ext['gen'][xs], 'low': base.ext['used'][xs]}
                   for xs in XSCOPES})
    if base.cold is not None:                   # core-ar2 0.29: a cold scope's mark is its end, as an extension's
        sc.update({cs: {'fgen': base.cold['gen'][cs], 'gen': base.cold['gen'][cs], 'low': base.cold['used'][cs]}
                   for cs in CSCOPES})
    return {'flashed_id': base.flashed_id, 'id': base.flashed_id, 'ids': [],
            'scopes': sc,
            'next_code': {k: base.last_code for k in base.kinds} if base.kinds else base.last_code,
            'fields': [], 'parked': [], 'codes': [], 'freed_codes': [],
            'ccs': [], 'freed_ccs': []}


def _pad(b):
    return b + bytes(-len(b) % 4)


def _names(mod, sym):
    m, s = _b(mod), _b(sym)
    if not m or not s or len(m) > NAME_MAX or len(s) > NAME_MAX:
        raise ModError('.store: a name of 1 to %d bytes' % NAME_MAX)
    return m, s


def _kinded(st):
    return isinstance(st['next_code'], dict)


def _code_order(c):
    return (KINDS.index(c['kind']) if 'kind' in c else 0, c['code'])


def _ckey(c):
    return c.get('kind'), c['code'], c['mod'], c['sym']


def _has_knobs(st):
    return bool(st.get('knobs') or st.get('freed_knobs') or st.get('next_knob'))


def _has_ext(st):
    """Does the state keep the extension scopes (format 5)?"""
    return 'xsound' in st['scopes']


def _has_cold(st):
    """Does the state keep the cold scopes (format 6, core-ar2 0.29)?"""
    return 'cproject' in st['scopes']


def _far(st):
    """The state's scopes outside the items' bytes, in .store's order."""
    return (XSCOPES if _has_ext(st) else ()) + (CSCOPES if _has_cold(st) else ())


def _set_key(f, key):
    if key:
        f['key'] = key
    else:
        f.pop('key', None)


def _kind(f):
    """A placed field's kind in .store and core_ext_fields (store.KIND_*)."""
    return store.KIND_COLD if f['scope'] in CSCOPES else store.KIND_BLOB if f.get('bytes') \
        else store.KIND_ARRAY if f.get('count') else store.KIND_FIELD


def _has_pools(st):
    return bool(st.get('pool_ids') or st.get('freed_pool_ids'))


def _has_machines(st):
    return bool(st.get('machines') or st.get('freed_machines'))


def encode(st):
    """The state -> /mods/.store's bytes (format 2 for a state with codes per track kind)."""
    kinded = _kinded(st)
    ext = _has_ext(st)
    cold = _has_cold(st)
    if cold and not ext:                        # format 6 is format 5's: a core with cold keeps the extension
        raise ValueError('a .store with cold scopes keeps the extension scopes')
    body = bytearray()
    st = dict(st, fields=[f for f in st['fields'] if not f.get('home')])    # the flashed build keeps those places
    for s in store.SCOPES + _far(st):
        sc = st['scopes'][s]
        body += struct.pack('>BBHI', sc['fgen'], sc['gen'], sc.get('listed', 0), sc['low'])
    for i in st['ids']:
        body += struct.pack('>I', i)
    for f in st['fields'] + st['parked']:
        m, s = _names(f['mod'], f['sym'])
        if ext:                                 # format 5: a 32-bit offset, the kind and its count or bytes
            body += _pad(struct.pack('>BBBBIIIBBH', store.SCOPE_NUM[f['scope']], f['bits'], _kind(f),
                                     KEY_NUM.get(f.get('key'), 0), f['offset'],
                                     f.get('init', 0), f.get('bytes') or f.get('count', 0), len(m), len(s), 0) + m + s)
        else:
            body += _pad(struct.pack('>BBHIBBH', store.SCOPE_NUM[f['scope']], f['bits'], f['offset'],
                                     f.get('init', 0), len(m), len(s), 0) + m + s)
    for k, v in (('codes', 'code'), ('freed_codes', 'code'), ('ccs', 'cc'), ('freed_ccs', 'cc')):
        for c in st[k]:
            m, s = _names(c['mod'], c['sym'])
            kn = KINDS.index(c['kind']) + 1 if kinded and v == 'code' else 0
            body += _pad(struct.pack('>BBBB', c[v], len(m), len(s), kn) + m + s)
    pooled = _has_pools(st)
    machined = _has_machines(st)
    knobbed = _has_knobs(st) or ext or pooled or machined
    if knobbed:
        body += struct.pack('>HHI', len(st.get('knobs', [])), len(st.get('freed_knobs', [])), st.get('next_knob', 0))
        for r in st.get('knobs', []) + st.get('freed_knobs', []):
            m = _b(r['mod'])
            if not m or len(m) > NAME_MAX:
                raise ModError('.store: a name of 1 to %d bytes' % NAME_MAX)
            body += _pad(struct.pack('>IHBB', r['first'], r['count'], len(m), 0) + m)
    if pooled:
        body += struct.pack('>HH', len(st.get('pool_ids', [])), len(st.get('freed_pool_ids', [])))
        for r in st.get('pool_ids', []) + st.get('freed_pool_ids', []):
            pn, m = _names(r['pool'], r['mod'])
            body += _pad(struct.pack('>HHBBH', r['id'], r['index'], len(pn), len(m), 0) + pn + m)
    if machined:
        body += struct.pack('>HH', len(st.get('machines', [])), len(st.get('freed_machines', [])))
        for r in st.get('machines', []) + st.get('freed_machines', []):
            m = _b(r['mod'])
            if not m or len(m) > NAME_MAX:
                raise ModError('.store: a name of 1 to %d bytes' % NAME_MAX)
            body += _pad(struct.pack('>BBBB', r['slot'], r['index'], r['knobs'], len(m)) + m)
    nc = st['next_code']
    fmt = (FORMAT_COLD_KINDS if kinded else FORMAT_COLD) if cold else (FORMAT_EXT_KINDS if kinded else FORMAT_EXT) if ext \
        else (FORMAT_KNOBS if kinded else FORMAT_ONE_KNOBS) if knobbed \
        else FORMAT_KINDS if kinded else FORMAT
    head = struct.pack('>4sHHII II BB 6H BB', MAGIC, fmt,
                       (FLAG_POOLS if pooled else 0) | (FLAG_MACHINES if machined else 0), HEAD + len(body), 0,
                       st['flashed_id'], st['id'], nc['synth'] if kinded else nc, len(st['ids']),
                       len(st['fields']), len(st['parked']), len(st['codes']), len(st['freed_codes']),
                       len(st['ccs']), len(st['freed_ccs']), nc['fx'] if kinded else 0, nc['cv'] if kinded else 0)
    raw = bytearray(head + body)
    struct.pack_into('>I', raw, 0x0c, zlib.crc32(bytes(raw)) & 0xFFFFFFFF)
    return bytes(raw)


def decode(raw):
    """/mods/.store's bytes -> the state, or None for a file the allocator does not take (missing, cut
    short, another format, a wrong CRC, a bad record): the loader then places afresh."""
    if raw is None:
        return None
    raw = bytes(raw)
    try:
        magic, fmt, flags, size, crc = struct.unpack_from('>4sHHII', raw, 0)
        if flags & ~(FLAG_POOLS | FLAG_MACHINES) or flags and fmt in (FORMAT, FORMAT_KINDS):
            return None
        if magic != MAGIC or fmt not in (FORMAT, FORMAT_KINDS, FORMAT_KNOBS, FORMAT_ONE_KNOBS, FORMAT_EXT, FORMAT_COLD,
                                         FORMAT_EXT_KINDS, FORMAT_COLD_KINDS) \
                or size != len(raw) or size < HEAD + SCOPE_REC * 6:
            return None
        if zlib.crc32(raw[:0x0c] + bytes(4) + raw[0x10:]) & 0xFFFFFFFF != crc:
            return None
        kinded = fmt in (FORMAT_KINDS, FORMAT_KNOBS, FORMAT_EXT_KINDS, FORMAT_COLD_KINDS)
        fid, lid, nc, nids, nf, npk, ncd, nfc, ncc, nfcc, nfx, ncv = struct.unpack_from('>II BB 6H BB', raw, 0x10)
        at = HEAD
        st = {'flashed_id': fid, 'id': lid, 'next_code': {'synth': nc, 'fx': nfx, 'cv': ncv} if kinded else nc,
              'scopes': {}}
        ext, cold = fmt in (FORMAT_EXT, FORMAT_COLD, FORMAT_EXT_KINDS, FORMAT_COLD_KINDS), fmt in (FORMAT_COLD, FORMAT_COLD_KINDS)
        scopes = store.SCOPES + (XSCOPES if ext else ()) + (CSCOPES if cold else ())
        for s in scopes:
            fg, g, listed, low = struct.unpack_from('>BBHI', raw, at)
            st['scopes'][s] = {'fgen': fg, 'gen': g, 'low': low, **({'listed': listed} if listed else {})}
            at += SCOPE_REC
        st['ids'] = list(struct.unpack_from('>%dI' % nids, raw, at))
        at += 4 * nids

        def names(at, lm, ls):
            m, s = raw[at:at + lm], raw[at + lm:at + lm + ls]
            if len(m) != lm or len(s) != ls or not lm or not ls:
                raise ValueError
            return m.decode('utf-8'), s.decode('utf-8'), at + -(-(lm + ls) // 4) * 4
        for k, n in (('fields', nf), ('parked', npk)):
            st[k] = []
            for _i in range(n):
                kind = more = kn = 0
                if ext:
                    sn, bits, kind, kn, off, init, more, lm, ls, _z4 = struct.unpack_from('>BBBBIIIBBH', raw, at)
                    mod, sym, at = names(at + 20, lm, ls)
                else:
                    sn, bits, off, init, lm, ls, _z4 = struct.unpack_from('>BBHIBBH', raw, at)
                    mod, sym, at = names(at + 12, lm, ls)
                scope = SCOPE_OF.get(sn)
                if scope not in scopes or not 1 <= bits <= store.MAX_BITS or init >= 1 << bits or kind > 3 \
                        or (kind != 0) != (more != 0) or kind and scope in store.SCOPES \
                        or (kind == store.KIND_COLD) != (scope in CSCOPES) \
                        or kind in (store.KIND_BLOB, store.KIND_COLD) and (bits != 8 or init or more > store.MAX_BLOB) \
                        or kind == store.KIND_ARRAY and more > store.MAX_COUNT:
                    return None
                key = KEYS[kn - 1] if 1 <= kn <= len(KEYS) else None
                if kn and (key is None or scope not in KEY_SCOPE[key] or not (
                        kind == store.KIND_ARRAY or key == 'sample' and kind in (store.KIND_BLOB, store.KIND_COLD))):
                    return None                 # a key needs the array (a sample's blob too) of its scope
                f = {'mod': mod, 'sym': sym, 'scope': scope, 'offset': off, 'bits': bits}
                if key:
                    f['key'] = key
                if init:
                    f['init'] = init
                if kind == store.KIND_ARRAY:
                    f['count'] = more
                elif kind in (store.KIND_BLOB, store.KIND_COLD):
                    f['bytes'] = more
                if off + store._span(f) > (COLD_ROOM[scope] if scope in CSCOPES else EXT_ROOM if scope in XSCOPES
                                           else 1 << 16) or kind == store.KIND_COLD and off % 8:
                    return None                 # past any room: the loader's offsets stay in 32 bits
                st[k].append(f)
        for k, v, n in (('codes', 'code', ncd), ('freed_codes', 'code', nfc), ('ccs', 'cc', ncc),
                        ('freed_ccs', 'cc', nfcc)):
            st[k] = []
            for _i in range(n):
                c, lm, ls, kn = struct.unpack_from('>BBBB', raw, at)
                mod, sym, at = names(at + 4, lm, ls)
                e = {'mod': mod, 'sym': sym, v: c}
                if kinded and v == 'code':
                    if not 1 <= kn <= len(KINDS):
                        return None
                    e['kind'] = KINDS[kn - 1]
                st[k].append(e)
        if fmt in (FORMAT_KNOBS, FORMAT_ONE_KNOBS, FORMAT_EXT, FORMAT_COLD, FORMAT_EXT_KINDS, FORMAT_COLD_KINDS):
            nk, nfk, nxt = struct.unpack_from('>HHI', raw, at)
            at += 8
            if nk > MAX_KNOB_RUNS or nfk > MAX_KNOB_RUNS:
                return None
            for k, n in (('knobs', nk), ('freed_knobs', nfk)):
                st[k] = []
                for _i in range(n):
                    first, count, lm, _z5 = struct.unpack_from('>IHBB', raw, at)
                    m = raw[at + 8:at + 8 + lm]
                    if len(m) != lm or not lm or not count or first + count - 1 > store.KNOB_TOP:
                        return None
                    st[k].append({'mod': m.decode('utf-8'), 'first': first, 'count': count})
                    at += 8 + -(-lm // 4) * 4
            if nxt > store.KNOB_TOP + 1:
                return None
            if nk or nfk or nxt or not ext:
                st['next_knob'] = nxt
            elif not st['knobs'] and not st['freed_knobs']:
                del st['knobs'], st['freed_knobs']
        if flags & FLAG_POOLS:
            nh, nfr = struct.unpack_from('>HH', raw, at)
            at += 4
            if nh > MAX_POOL_IDS or nfr > MAX_POOL_IDS:
                return None
            for k, n in (('pool_ids', nh), ('freed_pool_ids', nfr)):
                st[k] = []
                for _i in range(n):
                    v, idx, lp, lm, _z6 = struct.unpack_from('>HHBBH', raw, at)
                    pool, mod, at = names(at + 8, lp, lm)
                    st[k].append({'pool': pool, 'mod': mod, 'index': idx, 'id': v})
        if flags & FLAG_MACHINES:
            nh, nfr = struct.unpack_from('>HH', raw, at)
            at += 4
            if nh > MAX_MACHINES or nfr > MAX_MACHINES:
                return None
            for k, n in (('machines', nh), ('freed_machines', nfr)):
                st[k] = []
                for _i in range(n):
                    slot, idx, kn, lm = struct.unpack_from('>BBBB', raw, at)
                    m = raw[at + 4:at + 4 + lm]
                    if len(m) != lm or not lm:
                        return None
                    st[k].append({'mod': m.decode('utf-8'), 'index': idx, 'slot': slot, 'knobs': kn})
                    at += 4 + -(-lm // 4) * 4
        if at != size:
            return None
    except (struct.error, ValueError, UnicodeDecodeError):
        return None
    return st


def reserve(st):
    """The state (decode()'s) -> what the +Drive keeps, as a build's lockfile keeps it (store.py, "drive"):
    the live layout ID, each scope's low mark, and the codes and CCs its fields and parked fields hold; the
    codes by track kind ({kind: [code]}) for a state with codes per track kind (format 2); and where it holds
    any, the ids its mods hold and freed in each id pool ({pool: [id]}, with FLAG_POOLS) and the machine slots
    they hold and freed ([slot], with FLAG_MACHINES)."""
    held = st['codes'] + st['freed_codes']
    if _kinded(st):
        codes = {k: sorted({c['code'] for c in held if c['kind'] == k}) for k in KINDS}
    else:
        codes = sorted({c['code'] for c in held})
    out = {'id': '0x%08x' % st['id'], 'low': {s: st['scopes'][s]['low'] for s in store.SCOPES},
           'codes': codes, 'ccs': sorted({c['cc'] for c in st['ccs'] + st['freed_ccs']})}
    pools = {}
    for r in st.get('pool_ids', []) + st.get('freed_pool_ids', []):
        pools.setdefault(r['pool'], set()).add(r['id'])
    if pools:
        out['pool_ids'] = {p: sorted(v) for p, v in sorted(pools.items())}
    slots = {r['slot'] for r in st.get('machines', []) + st.get('freed_machines', [])}
    if slots:
        out['machines'] = sorted(slots)
    return out


def forget(st, mod):
    """FORGET DATA: drop a parked mod's fields, codes and CCs (a dict like st; st is not changed). Their bits
    stay below the low mark, given out again only by a repack. -> (the new state, whether it changed)."""
    out = {k: (dict(v) if isinstance(v, dict) else list(v) if isinstance(v, list) else v) for k, v in st.items()}
    out['scopes'] = {s: dict(v) for s, v in st['scopes'].items()}
    out['parked'] = [f for f in st['parked'] if f['mod'] != mod]
    out['freed_codes'] = [c for c in st['freed_codes'] if c['mod'] != mod]
    out['freed_ccs'] = [c for c in st['freed_ccs'] if c['mod'] != mod]
    changed = any(len(out[k]) != len(st[k]) for k in ('parked', 'freed_codes', 'freed_ccs'))
    return out, changed


# ---- /mods/.units: the unit-wide CCs and knob runs (per-project layouts) ---------------------------

UNIT_KEYS = ('ccs', 'freed_ccs')
KNOB_KEYS = ('knobs', 'freed_knobs', 'next_knob')


def split_units(raw):
    """A whole state's bytes (the allocator's: its layout, CCs and knob runs) -> (.store, .units), the
    Rytm loader's two files since per-project layouts (mods/drive-loader-ar2/PROJECTS.md, "The files"): .store
    the layout without the CCs and knob runs (format 1), .units the same header (IDs, generations, low
    marks) with only the CCs, freed CCs and knob runs (format 1, or 4 with runs; the A4's codes per track
    kind: format 2, or 3 with runs, the codes staying in the layout). None for bytes decode doesn't take."""
    st = decode(raw)
    if st is None:
        return None
    lay = dict(st, ccs=[], freed_ccs=[])
    for k in KNOB_KEYS:
        lay.pop(k, None)
    units = dict(st, fields=[], parked=[], codes=[], freed_codes=[])
    return encode(lay), encode(units)


def merge_units(lay, units):
    """split_units' inverse, as the loader's boot reads its two files: the layout's state with the CCs,
    freed CCs and knob runs of units. A missing or bad units gives lay as it is (a .store from before the
    split keeps its own), a missing or bad lay gives units as it is (no layout: the boot places afresh
    around its CCs), and so does a units of the other format (codes per track kind or not). -> bytes, or None
    for neither."""
    a, u = decode(lay), decode(units)
    if a is None or u is None or _kinded(a) != _kinded(u):    # the other device's: as a missing units
        return encode(a) if a is not None else encode(u) if u is not None else None
    out = dict(a, ccs=u['ccs'], freed_ccs=u['freed_ccs'])
    for k in KNOB_KEYS:
        out.pop(k, None)
        if k in u:
            out[k] = u[k]
    return encode(out)


# ---- the layout ID -----------------------------------------------------------------------------

def layout_id(st, base):
    """The live layout ID: the flashed one while the .store holds nothing and no generation moved;
    otherwise the first 4 bytes of a SHA-256 of ID_HASH, the flashed ID, each scope's live generation, every
    field and parked field (by scope, then offset: u8 scope, u8 bits, u16 offset, u32 init, then the mod id
    and the symbol, each a u8 length and its bytes) and every lock code and freed code (by code: u8 code, the
    two names; by kind, then code, each after its kind's number 1..3, where codes have kinds), other than 0.
    Parked or live is not hashed: a park changes no bit. A field on a place the flashed build keeps for it, and a
    lock code it keeps for its field, are the flashed layout's own: neither is hashed."""
    kept = {_ckey(c) for c in base.layout['codes']} if base.layout is not None else ()
    st = dict(st, fields=[f for f in st['fields'] if not f.get('home')],
              **{k: [c for c in st[k] if _ckey(c) not in kept] for k in ('codes', 'freed_codes')})
    empty = not (st['fields'] or st['parked'] or st['codes'] or st['freed_codes'])
    xs_ = [xs for xs in XSCOPES if xs in st['scopes']]
    xmoved = any(st['scopes'][xs]['gen'] != base.ext['gen'][xs] for xs in xs_) if base.ext else False
    cs_ = [cs for cs in CSCOPES if cs in st['scopes']]
    cmoved = any(st['scopes'][cs]['gen'] != base.cold['gen'][cs] for cs in cs_) if base.cold else False
    if empty and all(st['scopes'][s]['gen'] == base.scopes[s][2] for s in store.SCOPES) and not xmoved \
            and not cmoved:
        return base.flashed_id
    h = bytearray(ID_HASH) + struct.pack('>I', base.flashed_id)
    h += bytes(st['scopes'][s]['gen'] for s in store.SCOPES)
    # the extension scopes' generations, only where an extension field or a moved generation is there, so a
    # state without them keeps the ID it had
    if xmoved or any(f['scope'] in XSCOPES for f in st['fields'] + st['parked']):
        h += b'X' + bytes(st['scopes'][xs]['gen'] for xs in xs_)
    # and the cold scopes' (core-ar2 0.29), likewise only where a cold blob or a moved generation is there
    if cmoved or any(f['scope'] in CSCOPES for f in st['fields'] + st['parked']):
        h += b'C' + bytes(st['scopes'][cs]['gen'] for cs in cs_)
    for f in sorted(st['fields'] + st['parked'], key=lambda f: (store.SCOPE_NUM[f['scope']], f['offset'])):
        m, s = _names(f['mod'], f['sym'])
        if f['scope'] in FAR:
            h += struct.pack('>BBBBII', store.SCOPE_NUM[f['scope']], f['bits'], 0, 0, f['offset'], f.get('init', 0))
            h += struct.pack('>I', f.get('bytes') or f.get('count', 0))
        else:
            h += struct.pack('>BBHI', store.SCOPE_NUM[f['scope']], f['bits'], f['offset'], f.get('init', 0))
        h += bytes([len(m)]) + m + bytes([len(s)]) + s
    for c in sorted(st['codes'] + st['freed_codes'], key=_code_order):
        m, s = _names(c['mod'], c['sym'])
        if 'kind' in c:
            h += bytes([KINDS.index(c['kind']) + 1])
        h += bytes([c['code'], len(m)]) + m + bytes([len(s)]) + s
    return int.from_bytes(hashlib.sha256(bytes(h)).digest()[:4], 'big') or 1


# ---- the allocator -----------------------------------------------------------------------------

class Placed:
    """allocate()'s result: the new state and what the loader writes from it."""

    def __init__(self, base, st, notes, want):
        self.state, self.notes, self.core = st, notes, base.core
        self.id = st['id']
        anc, seen = [], {self.id}
        for a in st['ids'] + [base.flashed_id] + base.ancestors:
            if a and a not in seen:
                seen.add(a)
                anc.append(a)
        if base.flashed_id in anc[store.MAX_ANCESTORS:]:    # a long list keeps the flashed ID: saved with the loader skipped
            anc[store.MAX_ANCESTORS - 1] = base.flashed_id
        self.ancestors = anc[:store.MAX_ANCESTORS]
        self.generations = {s: st['scopes'][s]['gen'] for s in store.SCOPES + _far(st)}
        inited = [f for f in st['fields'] if f.get('init')]
        slot = {(f['mod'], f['sym']): base.inits + i + 1 for i, f in enumerate(inited)}
        # core-ar2 0.28: a wide extension field, an array or a blob takes a core_ext_fields entry after the flashed
        # build's (index nfields..), live and parked alike (a parked one keeps its bits owned); so does a cold blob
        # (core-ar2 0.29), kind 3 with its x scope's number (store.field_entries)
        wide = [f for f in st['fields'] + st['parked'] if _wide(f)]
        # by the record, not its key: a field and a parked one of the same name are two
        windex = {id(f): base.nfields + i for i, f in enumerate(wide)}
        live = {id(f) for f in st['fields']}
        # a live keyed field's entry carries its key's flag, and an array's element width (store.field_entries); a
        # parked one's none, so the core moves and clears only the loaded mods' data
        def flag(f):
            k = f.get('key') if id(f) in live else None
            return KEY_FLAG[k] | (f['bits'] if f.get('count') else 0) if k else 0
        self.field_entries = [
            (store.SCOPE_NUM['x' + store.base_scope(f['scope']) if f['scope'] in CSCOPES else f['scope']] << 28
             | _kind(f) << 24 | flag(f)).to_bytes(4, 'big')
            + f['offset'].to_bytes(4, 'big') + (f.get('bytes') or f.get('count', 0)).to_bytes(4, 'big') for f in wide]

        def dsc(f, live=True):
            k = (f['mod'], f['sym'])
            where = store.SC_TABLE << 28 | windex[id(f)] if id(f) in windex else store.SCOPE_NUM[f['scope']] << 28 | f['offset']
            return (where | (0 if f.get('bytes') else f['bits']) << 22
                    | (slot.get(k, 0) if live else 0) << 16)
        self.descriptors = {(f['mod'], f['sym']): dsc(f) for f in st['fields']}
        # parked fields: the core counts them as owned; no slot, as nothing reads their value
        self.parked = [((f['mod'], f['sym']), dsc(f, False)) for f in st['parked']]
        self.init_entries = [f['init'].to_bytes(4, 'big') for f in inited]
        self.handle_entries = [self.descriptors[(f['mod'], f['sym'])].to_bytes(4, 'big') for f in st['fields']
                               if (f['mod'], f['sym']) in want.handles]
        scope_of = {(f['mod'], f['sym']): store.base_scope(f['scope']) for f in st['fields']}   # x scopes too
        # the core's LFO destination fields the +Drive placed: the loader writes their descriptors into
        # core_lfo_dsts ([0] sound, [1] kit); a scope with none keeps the flashed build's
        self.lfo_dsts = {s: self.descriptors.get((base.core, _dst_sym(s))) for s in ('sound', 'kit')}
        self.lfo_dsts = {s: d for s, d in self.lfo_dsts.items() if d is not None}
        # core-ar2 0.30: the core's sample identities the +Drive placed (_with_core): the loader writes the descriptor
        # into core_sample_field; None where the flashed build's stays
        self.sample_ids = self.descriptors.get((base.core, store.SAMPLE_IDS))
        self.code_entries = []
        for c in st['codes']:
            k = (c['mod'], c['sym'])
            lfo = base.lfo_dst(scope_of[k]) or scope_of[k] in self.lfo_dsts
            flags = (store.LFO_FLAG if k in want.lfos and lfo else 0) \
                | (store.SMOOTH_OFF if k in want.rough else 0) | (store.ROUTE_FLAG if k in want.routes else 0) \
                | (store.CV_FLAG if c.get('kind') == 'cv' else 0)
            self.code_entries.append(self.descriptors[k].to_bytes(4, 'big') + (c['code'] | flags).to_bytes(4, 'big'))
        self.cc_entries = [self.descriptors[(c['mod'], c['sym'])].to_bytes(4, 'big') + c['cc'].to_bytes(4, 'big')
                           for c in st['ccs']]
        # the extension's layout words (core_ext_layout: __xsz1, __xszg, __xszp, __xsz3, __xgen1, __xgen2) and the
        # RAM it takes from __ext_ram; None without extension storage
        self.ext_layout, self.ext_ram = None, 0
        if base.ext is not None:
            ends = {xs: max([base.ext['used'][xs]] + [f['offset'] + store._span(f) for f in st['fields'] + st['parked']
                                                       if f['scope'] == xs]) for xs in XSCOPES}
            gens = {xs: st['scopes'][xs]['gen'] for xs in XSCOPES}
            lock = {'generation': gens, 'next': ends}
            g = store.ext_geometry(lock, base.device)
            if g is None:
                self.ext_layout = [0, 0, 0, 0, gens['xsound'] << 24 | gens['xkit'] << 16 | gens['xglobal'] << 8
                                   | gens['xtrack'], gens['xpattern'] << 24 | gens['xproject'] << 16]
            else:
                z = g['size']
                self.ext_layout = [z['xsound'] << 16 | z['xkit'], z['xglobal'], z['xproject'],
                                   z['xtrack'] << 16 | z['xpattern'],
                                   gens['xsound'] << 24 | gens['xkit'] << 16 | gens['xglobal'] << 8 | gens['xtrack'],
                                   gens['xpattern'] << 24 | gens['xproject'] << 16 | g['sectors']]
                self.ext_ram = g['ram']
        # core-ar2 0.29: the cold layout words (core_ext_cold: __xcold1, __xcold2): the project's part in bytes, then
        # the two generations and a global slot's part; None without cold storage
        self.cold_layout = None
        if base.cold is not None:
            n = {cs: -(-max([base.cold['used'][cs]] + [f['offset'] + store._span(f) for f in st['fields'] + st['parked']
                                                        if f['scope'] == cs]) // 8) for cs in CSCOPES}
            g = {cs: st['scopes'][cs]['gen'] for cs in CSCOPES}
            self.cold_layout = [n['cproject'], g['cproject'] << 24 | g['cglobal'] << 16 | n['cglobal']]
        self.bytes = encode(st)

    def summary(self):
        """A JSON-ready summary (the vectors' and `--json`'s)."""
        return {'id': '0x%08x' % self.id, 'ancestors': ['0x%08x' % a for a in self.ancestors],
                'generations': self.generations,
                'fields': {'%s/%s' % k: '0x%08x' % d for k, d in sorted(self.descriptors.items())
                           if k[0] != self.core or k[1] not in DST_SYMS + (store.SAMPLE_IDS,)},
                'parked': ['%s/%s 0x%08x' % (k + (d,)) for k, d in self.parked],
                'lfo_dsts': {s: '0x%08x' % d for s, d in sorted(self.lfo_dsts.items())},
                **({} if self.sample_ids is None else {'sample_ids': '0x%08x' % self.sample_ids}),
                'codes': [e.hex() for e in self.code_entries], 'ccs': [e.hex() for e in self.cc_entries],
                'inits': [e.hex() for e in self.init_entries], 'handles': [e.hex() for e in self.handle_entries],
                'notes': self.notes, 'store': self.bytes.hex(),
                **({} if self.ext_layout is None else {
                    'ext_layout': ['0x%08x' % w for w in self.ext_layout], 'ext_ram': self.ext_ram,
                    'ext_fields': [e.hex() for e in self.field_entries]}),
                **({} if self.cold_layout is None else {'cold_layout': ['0x%08x' % w for w in self.cold_layout]})}


DST_SYMS = (store.LOCK_DST, store.FX_LOCK_DST)


def _dst_sym(scope):
    return store.LOCK_DST if scope == 'sound' else store.FX_LOCK_DST


def _bump(g):
    return store._bump(g)


def _fkey(f):
    """What a field is and where it is."""
    return (f['mod'], f['sym'], f['scope'], f['offset'], f['bits'], f.get('init', 0), f.get('count', 0),
            f.get('bytes', 0))


def _took_over(ids, st):
    """Did a build with these layout IDs, newest first, take the places of the state (decode()'s) or of an earlier one of
    the same flashed build's? It then knows a live ID newer than that build's own (carry)."""
    live = [st['id']] + st['ids']
    return any(i in live for i in ids[:ids.index(st['flashed_id'])]) \
        if st['flashed_id'] in ids else st['id'] in ids


def _held_ok(held, low, room, used):
    """Do a scope's held fields (live and parked) lie in the pool, at or above the low mark, apart?"""
    spans = sorted((f['offset'], f['offset'] + f['bits']) for f in held)
    return all(used <= a and b <= room and low <= a for a, b in spans) and \
        all(b[0] >= a[1] for a, b in zip(spans, spans[1:]))


def allocate(base, prev, want):
    """Place the +Drive storage of the mods in want (a Want that fits: fit() refused nothing) against the
    flashed build base, from the state prev (decode()'s, or None for a fresh placement).
    -> Placed. prev is not changed. Raises ModError for a set that does not fit."""
    if base.codes is None or base.ccs is None or base.flashed_id is None:
        raise ModError('placing +Drive storage needs the build\'s tables: give a built .syx or main OS image, '
                       'not the descriptor alone')
    _no_key(base, want)
    short = fit(base, want)
    if short:
        m, what, by = short[0]
        raise ModError('%s does not fit: %s is %d short' % (m, what, by))
    want = _with_core(base, want)
    notes = []
    dropped = set()               # parked wide fields dropped for core_ext_fields room
    if prev is not None and _kinded(prev) != bool(base.kinds):
        prev = None                             # the other format's file: a fresh placement, as the loader's
    st = fresh(base) if prev is None else decode(encode(prev))     # a copy, through the same checks
    if st is None:
        raise ModError('.store: a bad state')
    old_id = st['id']
    ext = base.ext is not None
    if ext:                                     # a state from before the extension: its scopes start empty
        for xs in XSCOPES:
            st['scopes'].setdefault(xs, {'fgen': base.ext['gen'][xs], 'gen': base.ext['gen'][xs],
                                         'low': base.ext['used'][xs]})
    if base.cold is not None:                   # likewise the cold scopes (core-ar2 0.29)
        for cs in CSCOPES:
            st['scopes'].setdefault(cs, {'fgen': base.cold['gen'][cs], 'gen': base.cold['gen'][cs],
                                         'low': base.cold['used'][cs]})
    elif _has_cold(st):                         # a flashed build without cold storage under a state with it
        for f in st['fields'] + st['parked']:
            if f['scope'] in CSCOPES:
                notes.append('%s %s (%s): the flashed build keeps no cold storage, its data is dropped'
                             % (f['mod'], f['sym'], f['scope']))
        st['fields'] = [f for f in st['fields'] if f['scope'] not in CSCOPES]
        st['parked'] = [f for f in st['parked'] if f['scope'] not in CSCOPES]
        for cs in CSCOPES:
            del st['scopes'][cs]
    if not ext and _has_ext(st):                # a flashed build without the extension under a state with one
        for f in st['fields'] + st['parked']:
            if f['scope'] in XSCOPES:
                notes.append('%s %s (%s): the flashed build keeps no extension storage, its data is dropped'
                             % (f['mod'], f['sym'], f['scope']))
        st['fields'] = [f for f in st['fields'] if f['scope'] not in XSCOPES]
        st['parked'] = [f for f in st['parked'] if f['scope'] not in XSCOPES]
        for xs in XSCOPES:
            del st['scopes'][xs]
    homes = _homes(base, want)
    took = {s: 0 for s in store.SCOPES}         # the bits of .store's fields the flashed build lists now
    if base.layout is not None:
        at = {_fkey(f) for f in base.layout['fields']}
        for k in ('fields', 'parked'):
            for f in [f for f in st[k] if _fkey(f) in at]:
                st[k].remove(f)                 # the flashed build keeps that place itself: _homes gives it back
                if f['scope'] in took and f['offset'] + f['bits'] > st['scopes'][f['scope']]['low']:
                    took[f['scope']] += f['bits']
    want_f = {}
    dst = base.dst_fields(want.decls, want.lfos)
    for mid, sym, scope, bits in want.decls + dst:
        if any(k[1] == sym for k in want_f):
            raise ModError('the storage field %s is declared by two mods' % sym)
        k = (mid, sym)
        w = dict(want.shape(k, bits), scope=scope, init=want.inits.get(k, 0),
                 mode=True if (mid, sym, scope, bits) in dst else want.mode(k, ext), far=want.far(k, scope))
        if k in want.pins:                      # an "offset": the field's first bit, wherever it goes
            w['pin'] = want.pins[k]
        want_f[k] = w
    pins = {k: w['pin'] for k, w in want_f.items() if 'pin' in w}

    def shape_of(f):
        return (store.base_scope(f['scope']), f['bits'], f.get('init', 0), f.get('count', 0), f.get('bytes', 0))

    def same(f, w):
        """Is a placed field (its scope where it is) what w declares, and may it stay in that scope?"""
        if w is None or shape_of(f) != (w['scope'], w['bits'], w['init'], w.get('count', 0), w.get('bytes', 0)):
            return False
        if (f['scope'] in CSCOPES) != (w['far'] in CSCOPES):    # cold or not (core-ar2 0.29)
            return False
        if 'pin' in w and f['offset'] != w['pin']:              # not at its "offset"
            return False
        return w['mode'] == store.PREFER or w['mode'] == (f['scope'] in store.SCOPES)
    # what the flashed build changed under the +Drive: a scope it repacked has a new generation already,
    # one it grew into (or a core with less room, or a bad record) needs one. No repack: the live generation, in a
    # build that took the +Drive's places (carry), and generation 1 of an extension or a cold scope in which the build
    # has nothing, given to them all with its first such field. That scope then stays at the +Drive's generation, but
    # for generation 0 only until the build has a field in it
    took_over = _took_over([base.flashed_id] + list(base.ancestors), st)
    gen_to, why = {}, {}
    for s in base.all_scopes():
        room, used, gen = base.info(s)
        sc = st['scopes'][s]
        held = [f for f in st['fields'] + st['parked'] if f['scope'] == s]
        if s in FAR:
            spans = store._spans(held)
            ok = all(used <= a and b <= room for a, b in spans) and all(q[0] >= p[1] for p, q in zip(spans, spans[1:]))
        elif base.layout is not None:           # clear of the listed fields, none of which is on bits given out here
            ok = _held_ok(held, sc['low'], room, 0) and 0 <= sc['low'] <= room \
                and not any(f['offset'] < b and a < f['offset'] + f['bits'] for f in held for a, b in base.listed(s)) \
                and base.named_bits(s, sc['low']) - took[s] <= sc.get('listed', 0)
        else:
            ok = _held_ok(held, sc['low'], room, used) and used <= sc['low'] <= room
        taken = took_over and sc['gen'] == gen
        first = s in FAR and not sc['fgen'] and gen == 1 and not used and sc['low'] > 0
        if sc['fgen'] != gen and not taken and not first:
            gen_to[s] = gen if sc['gen'] == sc['fgen'] else _bump(sc['gen'])
            why[s] = 'the flashed build repacked it'
        elif not ok or s in FAR and used and gen and not sc['gen']:
            gen_to[s] = _bump(sc['gen'])
            why[s] = 'the flashed build took its bits'
        sc['fgen'] = gen
    kept, gone = [], []
    for f in st['fields']:
        (kept if same(f, want_f.get((f['mod'], f['sym']))) else gone).append(f)
    for f in kept:                              # a key is not part of the shape: the field keeps its bits and data
        _set_key(f, want_f[(f['mod'], f['sym'])].get('key'))
    have = {(f['mod'], f['sym']) for f in kept}
    added = []
    for mid, sym in sorted((k for k in want_f if k not in have), key=lambda k: (_b(k[0]), _b(k[1]))):
        w = want_f[(mid, sym)]
        f = dict(want.shape((mid, sym), w['bits']), mod=mid, sym=sym, scope=None, offset=None)
        if w['init']:
            f['init'] = w['init']
        added.append(f)
    # a parked field back with the same shape, where it may stay, takes its old place, with its values
    back = set()

    def go_home(f):                             # to the place the flashed build keeps for it
        g = homes[_k(f)]
        f['scope'], f['offset'], f['home'] = g['scope'], g['offset'], True
        _set_key(f, want_f[_k(f)].get('key'))
        back.discard(_k(f))
    for f in added:
        w = want_f[(f['mod'], f['sym'])]
        same_ = [g for g in st['parked'] if (g['mod'], g['sym']) == (f['mod'], f['sym']) and same(g, w)]
        if same_ and same_[-1]['scope'] not in gen_to:
            g = same_[-1]
            f['scope'], f['offset'] = g['scope'], g['offset']
            _set_key(f, w.get('key'))
            st['parked'].remove(g)
            back.add((f['mod'], f['sym']))
        elif (f['mod'], f['sym']) in homes:
            go_home(f)
    # a field no chosen mod declares as it was is parked: its bits keep their values
    for f in gone:
        st['parked'] = [g for g in st['parked'] if (g['mod'], g['sym']) != (f['mod'], f['sym'])]
        st['parked'].append(dict(f))
    fields = kept + added
    for f in added:                             # where a new field goes, but for "prefer" ones (below)
        if f['scope'] is None:
            w = want_f[(f['mod'], f['sym'])]
            if 'pin' in w:                      # pinned: as fit() saw it
                f['scope'] = _pinned_scope(base, want, (f['mod'], f['sym'], w['scope'], w['bits']))
            elif w['mode'] is True:
                f['scope'] = w['scope']
            elif w['mode'] is False:
                f['scope'] = w['far']
    repacked = set()

    def pin_scope(f):                           # a pinned field's scope, as fit() saw it
        w = want_f[_k(f)]
        return _pinned_scope(base, want, (f['mod'], f['sym'], w['scope'], w['bits']))

    def repack(s, gen):
        room, used, _g = base.scopes[s]
        sc = st['scopes'][s]
        sc['gen'] = gen
        st['parked'] = [f for f in st['parked'] if f['scope'] != s]
        for f in fields:
            if f['scope'] == s and _k(f) in homes:
                go_home(f)
        # the "inline": true fields first; then each "prefer" field of the scope, in (mod id, symbol) order,
        # while the scope's bits take it; the others go to the extension (a repack drops their values anyway)
        must = [f for f in fields if f['scope'] == s and not f.get('home')
                and want_f[(f['mod'], f['sym'])]['mode'] is True]
        free = room - used - sum(f['bits'] for f in must)
        if free < 0 and base.layout is None:
            raise ModError('the +Drive mods need more %s storage than the build leaves' % s)
        pref = sorted((f for f in fields if store.base_scope(f['scope'] or _x(want_f[(f['mod'], f['sym'])]['scope']))
                       == s and want_f[(f['mod'], f['sym'])]['mode'] == store.PREFER
                       and f['scope'] in (s, None) and not f.get('home')), key=_key)
        floor, listed = _around(base, s)

        def out(f):
            if f['offset'] is not None:         # a "prefer" field that was inline
                notes.append('%s %s: to its %s extension record, for the bits "inline": true fields need; its '
                             'values are dropped with the repack' % (f['mod'], f['sym'], s))
            f['scope'], f['offset'] = _x(s), None
        if base.layout is not None or any(_k(f) in pins for f in must + pref):
            # fields with an "offset": those of the scope (_pinned_scope) at their bits, the others around them
            # (_top_place), a "prefer" one with no room, or pinned elsewhere, to its extension record
            here = [f for f in must + pref if _k(f) in pins and (f in must or pin_scope(f) == s)]
            m = sorted((f for f in must if _k(f) not in pins), key=_key)
            p = [f for f in pref if _k(f) not in pins]
            mo, po, at = _top_place(room, floor, [(pins[_k(f)], f['bits']) for f in here],
                                    [f['bits'] for f in m], [f['bits'] for f in p], listed)
            sp = sorted([(pins[_k(f)], pins[_k(f)] + f['bits']) for f in here] + (listed if here else []))
            if at < floor or any(e > room for _a, e in sp) or any(b[0] < a[1] for a, b in zip(sp, sp[1:])):
                raise ModError('the +Drive mods need more %s storage than the build leaves' % s)
            for f in pref:
                if _k(f) in pins and f not in here:
                    out(f)
            for f in here:
                f['scope'], f['offset'] = s, pins[_k(f)]
            for f, o in zip(m, mo):
                f['offset'] = o
            for f, o in zip(p, po):
                if o is None:
                    out(f)
                else:
                    f['scope'], f['offset'] = s, o
        else:
            for f in pref:
                if f['bits'] <= free:
                    f['scope'] = s
                    free -= f['bits']
                else:
                    out(f)
            at = room
            for f in sorted((f for f in fields if f['scope'] == s), key=_key):
                at -= f['bits']
                f['offset'] = at
        sc['low'] = at
        repacked.add(s)
        if at < room or gen != base.scopes[s][2]:
            notes.append('+Drive %s storage repacked (generation %d), as %s: projects and sounds saved before '
                         'load it at defaults' % (s, gen, why[s]))
    for s in store.SCOPES:
        room, used, _gen = base.scopes[s]
        sc = st['scopes'][s]
        if s in gen_to:
            repack(s, gen_to[s])
            continue
        must = [f for f in added if f['scope'] == s and f['offset'] is None]
        pref = [f for f in added if f['scope'] is None and want_f[(f['mod'], f['sym'])]['scope'] == s]
        floor, listed = _around(base, s)
        if any(_k(f) in pins for f in must) or base.layout is not None and must + pref:
            # new fields with an "offset": each at its bits, in the scope's never-used bits (below the low mark: no
            # field holds or held them), the other new fields around them below the mark; else the scope is repacked
            sp = sorted((pins[_k(f)], pins[_k(f)] + f['bits']) for f in must if _k(f) in pins)
            m = [f for f in must if _k(f) not in pins]
            mo, po, at = _top_place(sc['low'], floor, [(a, e - a) for a, e in sp], [f['bits'] for f in m],
                                    [f['bits'] for f in pref], listed)
            on = sorted(sp + listed)
            if sp and (sp[0][0] < floor or sp[-1][1] > sc['low'] or any(b[0] < a[1] for a, b in zip(on, on[1:]))):
                why[s] = 'a field\'s "offset" is on bits another holds'
                repack(s, _bump(sc['gen']))
                continue
            if at < floor:
                why[s] = 'its never-used bits ran out'
                repack(s, _bump(sc['gen']))
                continue
            for f in must:
                f['offset'] = pins[_k(f)] if _k(f) in pins else mo[m.index(f)]
            for f, o in zip(pref, po):
                f['scope'], f['offset'] = (_x(s), None) if o is None else (s, o)
            sc['low'] = at
            continue
        if base.layout is not None:             # nothing new here
            continue
        avail = sc['low'] - used - sum(f['bits'] for f in must)
        if avail < 0:
            why[s] = 'its never-used bits ran out'
            repack(s, _bump(sc['gen']))
            continue
        for f in pref:                          # (mod id, symbol) order: inline while the never-used bits last
            if f['bits'] <= avail:
                f['scope'] = s
                avail -= f['bits']
            else:
                f['scope'] = _x(s)
        for f in added:
            if f['scope'] == s and f['offset'] is None:
                sc['low'] -= f['bits']
                f['offset'] = sc['low']
    for f in fields:                            # "prefer" without extension storage: inline (mode() says True)
        assert f['scope'] is not None

    def xrepack(xs, gen):
        sc = st['scopes'][xs]
        sc['gen'] = gen
        st['parked'] = [f for f in st['parked'] if f['scope'] != xs]
        for f in fields:
            if f['scope'] == xs and _k(f) in homes:
                go_home(f)
        fs = sorted((f for f in fields if f['scope'] == xs and not f.get('home')), key=_key)
        sc['low'] = _xpack(base, xs, fs, pins=pins)
        if sc['low'] is None:                   # fit() refuses a pinned field on another's bits
            raise ModError("the +Drive mods' fields with an \"offset\" share %s bits" % xs)
        repacked.add(xs)
        if fs or gen != base.info(xs)[2]:
            notes.append('+Drive %s storage repacked (generation %d), as %s: projects saved before load it at '
                         'defaults' % (xs, gen, why[xs]))
    if ext:
        for xs in base.far_scopes():            # the extension's, then (core-ar2 0.29) the cold ones
            sc = st['scopes'][xs]
            if xs in gen_to:
                xrepack(xs, gen_to[xs])
                continue
            pend = sorted((f for f in fields if f['scope'] == xs and f['offset'] is None), key=_key)
            held = [f for f in fields + st['parked'] if f['scope'] == xs and f['offset'] is not None
                    and not f.get('home')]
            end = _xpack(base, xs, pend, held, pins, low=sc['low'])
            if end is None:                     # a pinned field on bits another holds or held
                why[xs] = 'a field\'s "offset" is on bits another holds or held'
                xrepack(xs, _bump(sc['gen']))
                continue
            sc['low'] = max(sc['low'], end)

        def ends():
            return {xs: max([base.ext['used'][xs]] + [f['offset'] + store._span(f) for f in fields + st['parked']
                                                       if f['scope'] == xs]) for xs in XSCOPES}
        g = ext_geo(base, ends())
        if g is not None and g['sectors'] > base.ext['sectors']:
            # parked fields and gaps: pack each extension scope that has them again
            for xs in XSCOPES:
                if xs not in repacked and any(f['scope'] == xs for f in st['parked'] + fields):
                    why[xs] = 'the records outgrew a project\'s extension'
                    xrepack(xs, _bump(st['scopes'][xs]['gen']))
            g = ext_geo(base, ends())
            if g is not None and g['sectors'] > base.ext['sectors']:
                raise ModError('the +Drive mods need %d sectors of a project\'s extension; it has %d'
                               % (g['sectors'], base.ext['sectors']))
        room = base.room.get(store.FIELDS_TABLE) or 0
        wide = sum(1 for f in fields if _wide(f))   # cold blobs too
        if wide > room:
            raise ModError("the +Drive mods' wide fields, arrays and blobs need %d entries of %s; it has %d spare"
                           % (wide, store.FIELDS_TABLE, room))
        # parked wide fields keep an entry too (Placed): past the room, the oldest parked go
        pw = [f for f in st['parked'] if _wide(f)]
        for f in pw[:max(0, wide + len(pw) - room)]:
            st['parked'].remove(f)
            dropped.add((f['mod'], f['sym']))
            notes.append('%s %s (%s): parked, then dropped, as %s has no entry left for it: its data is dropped'
                         % (f['mod'], f['sym'], f['scope'], store.FIELDS_TABLE))
    back = {(f['mod'], f['sym']) for f in added if (f['mod'], f['sym']) in back and f['scope'] not in repacked}
    parked = {(f['mod'], f['sym']) for f in st['parked']}
    for f in gone:
        k = (f['mod'], f['sym'])
        if k in dropped:
            continue
        w = want_f.get(k)
        if k in parked:
            notes.append('%s %s (%s): parked; its bits and values are kept for when it comes back'
                         % (f['mod'], f['sym'], f['scope']))
        else:
            notes.append('%s %s (%s): %s, its data is dropped'
                         % (f['mod'], f['sym'], f['scope'],
                            'parked, and its scope repacked' if w is None
                            else 'changed its init' if (w['scope'], w['bits']) == shape_of(f)[:2]
                            and w.get('count', 0) == f.get('count', 0) and w.get('bytes', 0) == f.get('bytes', 0)
                            and w['init'] != f.get('init', 0)
                            else 'moved to its offset' if 'pin' in w and w['pin'] != f['offset'] and same(f, dict(w, pin=f['offset']))
                            else 'moved by its "inline"' if (w['scope'], w['bits']) == shape_of(f)[:2]
                            and w.get('count', 0) == f.get('count', 0) and w.get('bytes', 0) == f.get('bytes', 0)
                            else 'changed size'))
    for f in added:
        if (f['mod'], f['sym']) in back:
            notes.append('%s %s: back at bit %d of %s storage, with the values it had'
                         % (f['mod'], f['sym'], f['offset'], f['scope']))
        elif f.get('home'):
            notes.append('%s %s: at bit %d of %s storage, the place the flashed build keeps for it'
                         % (f['mod'], f['sym'], f['offset'], f['scope']))
        elif f['scope'] in XSCOPES:
            notes.append('%s %s: %d bits in its %s extension record at bit %d'
                         % (f['mod'], f['sym'], store._span(f), store.base_scope(f['scope']), f['offset']))
        elif f['scope'] in CSCOPES:             # core-ar2 0.29
            notes.append('%s %s: %d bytes in the %s part of a cold area at byte %d'
                         % (f['mod'], f['sym'], f['bytes'], store.base_scope(f['scope']), f['offset'] // 8))
        else:
            notes.append('%s %s: %d bits of %s storage at bit %d'
                         % (f['mod'], f['sym'], f['bits'], f['scope'], f['offset']))
    st['fields'] = sorted(fields, key=lambda f: (store.SCOPE_NUM[f['scope']], f['offset']))
    if base.layout is not None:
        for s in store.SCOPES:
            st['scopes'][s].pop('listed', None)
            n = base.named_bits(s, st['scopes'][s]['low'])
            if n:
                st['scopes'][s]['listed'] = n
    home = {_k(f) for f in fields if f.get('home')}
    kept_ = {(f['mod'], f['sym']) for f in kept} | home
    if base.kinds:
        _kind_codes(st, base, want, kept_, back, notes, home)
    else:
        _codes(st, base, want.locks, kept_, back, notes, home)
    _ccs(st, base, want.ccs, {(f['mod'], f['sym']) for f in fields if store.base_scope(f['scope']) == 'kit'}, notes)
    scope_of = {(f['mod'], f['sym']): store.base_scope(f['scope']) for f in fields}
    placed = {f['sym'] for f in fields if f['mod'] == base.core}
    for k in sorted(want.lfos, key=lambda k: (_b(k[0]), _b(k[1]))):
        if not base.lfo_dst(scope_of[k]) and _dst_sym(scope_of[k]) not in placed:
            notes.append('%s %s: not an LFO destination on this build, which places no %s'
                         % (k[0], k[1], store.LOCK_DST if scope_of[k] == 'sound' else store.FX_LOCK_DST))
    st['id'] = layout_id(st, base)
    if st['id'] != old_id:
        ids, seen = [], {st['id']}
        for a in [old_id] + st['ids']:
            if a not in seen:
                seen.add(a)
                ids.append(a)
        st['ids'] = ids[:MAX_IDS]
        notes.append('layout ID 0x%08x (from 0x%08x, whose projects it still reads)' % (st['id'], old_id))
    st['flashed_id'] = base.flashed_id
    return Placed(base, st, notes, want)


def _never_used(base, nxt, codes, freed, flashed, kind=None):
    """The next code no field ever had: nxt, while it is above the flashed build's highest; with a layout record the
    highest from nxt down that neither the build nor .store has or keeps. 0 for none."""
    if base.layout is None:
        return nxt if nxt > max(flashed, default=base.first_code - 1) else 0
    held = flashed | {c['code'] for c in codes + freed + base.layout['codes'] if c.get('kind') == kind}
    return next((x for x in range(nxt, base.first_code - 1, -1) if x not in held), 0)


def _home_code(base, k, home, codes, flashed, kind=None):
    """The lock code the flashed build keeps for a field on its kept place, or None."""
    if k not in home:
        return None
    held = flashed | {c['code'] for c in codes if c.get('kind') == kind}
    return next((c['code'] for c in reversed(base.layout['codes'])
                 if (c['mod'], c['sym'], c.get('kind')) == k + (kind,) and c['code'] not in held), None)


def _codes(st, base, want, kept, back, notes, home=()):
    """Each lockable field in want ({(mod, sym)}) its code, top down, past the build's codes (st changed in
    place). kept: the fields that kept their place; back: parked fields that came back to theirs."""
    flashed = base.code_set()
    codes, freed = [], [dict(c) for c in st['freed_codes'] if c['code'] not in flashed]
    for c in st['freed_codes']:
        if c['code'] in flashed:
            notes.append('%s %s: lock code %d is the flashed build\'s now' % (c['mod'], c['sym'], c['code']))
    for c in st['codes']:
        k = (c['mod'], c['sym'])
        if c['code'] in flashed:
            notes.append('%s %s: lock code %d is the flashed build\'s now' % (k[0], k[1], c['code']))
        elif k in want and k in kept:
            codes.append(dict(c))
        else:
            freed.append(dict(c))
            notes.append('%s %s: lock code %d kept for it while it is out' % (k[0], k[1], c['code']))
    have = {(c['mod'], c['sym']) for c in codes}
    nxt = st['next_code']
    for k in sorted(set(want) - have, key=lambda k: (_b(k[0]), _b(k[1]))):
        same = [c for c in freed if (c['mod'], c['sym']) == k]
        own = None if k in back else _home_code(base, k, home, codes, flashed)
        new = _never_used(base, nxt, codes, freed, flashed)
        if same and own is None and (k in back or k in home):
            c = same[-1]
            freed.remove(c)
            notes.append('%s %s: back with lock code %d' % (k[0], k[1], c['code']))
        elif own is not None:
            c = {'mod': k[0], 'sym': k[1], 'code': own}
            notes.append('%s %s: lock code %d, which the flashed build keeps for it' % (k[0], k[1], own))
        elif new:
            c = {'mod': k[0], 'sym': k[1], 'code': new}
            nxt = new - 1
            notes.append('%s %s: lock code %d' % (k[0], k[1], c['code']))
        elif freed:                             # the never-used codes are gone: the one freed longest ago
            old = freed.pop(0)
            c = {'mod': k[0], 'sym': k[1], 'code': old['code']}
            notes.append('%s %s: lock code %d (was %s %s\'s)' % (k[0], k[1], c['code'], old['mod'], old['sym']))
        else:
            used = flashed | {c['code'] for c in codes}
            free = [x for x in range(base.last_code, base.first_code - 1, -1) if x not in used]
            if not free:
                raise ModError('the +Drive mods have more lockable parameters than the build leaves codes')
            c = {'mod': k[0], 'sym': k[1], 'code': free[0]}
            notes.append('%s %s: lock code %d' % (k[0], k[1], c['code']))
        freed = [d for d in freed if (d['mod'], d['sym']) != k]
        codes.append(c)
    st['codes'] = sorted(codes, key=lambda c: c['code'])
    st['freed_codes'] = freed
    st['next_code'] = max(nxt, base.first_code - 1)


def _kind_codes(st, base, want, kept, back, notes, home=()):
    """_codes per track kind (codes numbered per kind: the Analog Four MKII): each lockable field its code
    in its kind, top down, past the build's codes of that kind; a code freed in one kind is given again
    only in that kind; a field whose kind changed is a new parameter, its old code freed."""
    flashed = {kd: base.kind_codes(kd) for kd in base.kinds}

    def of(kd):
        return ' (%s)' % store.KIND_NAMES[kd][4:]
    codes, freed = [], [dict(c) for c in st['freed_codes'] if c['code'] not in flashed[c['kind']]]
    for c in st['freed_codes']:
        if c['code'] in flashed[c['kind']]:
            notes.append('%s %s: lock code %d%s is the flashed build\'s now' % (c['mod'], c['sym'], c['code'],
                                                                               of(c['kind'])))
    for c in st['codes']:
        k = (c['mod'], c['sym'])
        if c['code'] in flashed[c['kind']]:
            notes.append('%s %s: lock code %d%s is the flashed build\'s now' % (k[0], k[1], c['code'], of(c['kind'])))
        elif k in want.locks and k in kept and want.kind(k) == c['kind']:
            codes.append(dict(c))
        else:
            freed.append(dict(c))
            notes.append('%s %s: lock code %d%s kept for it while it is out' % (k[0], k[1], c['code'], of(c['kind'])))
    have = {(c['mod'], c['sym']) for c in codes}
    nxt = dict(st['next_code'])
    for k in sorted(set(want.locks) - have, key=lambda k: (_b(k[0]), _b(k[1]))):
        kd = want.kind(k)
        mine = [c for c in freed if c['kind'] == kd]
        same = [c for c in mine if (c['mod'], c['sym']) == k]
        own = None if k in back else _home_code(base, k, home, codes, flashed[kd], kd)
        new = _never_used(base, nxt[kd], codes, freed, flashed[kd], kd)
        if same and own is None and (k in back or k in home):
            c = same[-1]
            freed.remove(c)
            notes.append('%s %s: back with lock code %d%s' % (k[0], k[1], c['code'], of(kd)))
        elif own is not None:
            c = {'mod': k[0], 'sym': k[1], 'code': own, 'kind': kd}
            notes.append('%s %s: lock code %d%s, which the flashed build keeps for it' % (k[0], k[1], own, of(kd)))
        elif new:
            c = {'mod': k[0], 'sym': k[1], 'code': new, 'kind': kd}
            nxt[kd] = new - 1
            notes.append('%s %s: lock code %d%s' % (k[0], k[1], c['code'], of(kd)))
        elif mine:                              # the never-used codes are gone: the one freed longest ago
            old = mine[0]
            freed.remove(old)
            c = {'mod': k[0], 'sym': k[1], 'code': old['code'], 'kind': kd}
            notes.append('%s %s: lock code %d%s (was %s %s\'s)' % (k[0], k[1], c['code'], of(kd), old['mod'],
                                                                  old['sym']))
        else:
            used = flashed[kd] | {c['code'] for c in codes if c['kind'] == kd}
            free = [x for x in range(base.last_code, base.first_code - 1, -1) if x not in used]
            if not free:
                raise ModError('the +Drive mods have more lockable parameters than the build leaves codes on %s'
                               % store.KIND_NAMES[kd])
            c = {'mod': k[0], 'sym': k[1], 'code': free[0], 'kind': kd}
            notes.append('%s %s: lock code %d%s' % (k[0], k[1], c['code'], of(kd)))
        freed = [d for d in freed if (d['mod'], d['sym']) != k]
        codes.append(c)
    st['codes'] = sorted(codes, key=_code_order)
    st['freed_codes'] = freed
    st['next_code'] = {kd: max(nxt[kd], base.first_code - 1) for kd in base.kinds}


def _ccs(st, base, want, kits, notes):
    """Each field in want its CC from the device's pool, from its end, past the build's own (st changed in
    place); a kit field (the FX track's) none that stock maps on the FX channel."""
    flashed = base.cc_set()
    pool = [cc for cc in reversed(base.pool) if cc not in flashed]
    room = base.room.get(store.CCS_TABLE) or 0
    ccs, freed = [], [dict(c) for c in st['freed_ccs'] if c['cc'] not in flashed]
    for c in st['ccs']:
        k = (c['mod'], c['sym'])
        if c['cc'] in flashed:
            notes.append('%s %s: CC %d is the flashed build\'s now' % (k[0], k[1], c['cc']))
        elif k in want and not (k in kits and c['cc'] in base.fx_taken):
            ccs.append(dict(c))
        else:
            freed.append(dict(c))
            notes.append('%s %s: CC %d kept for it until the unused CCs run out' % (k[0], k[1], c['cc']))
    used = {c['cc'] for c in ccs} | {c['cc'] for c in freed}
    unused = [cc for cc in pool if cc not in used]
    have = {(c['mod'], c['sym']) for c in ccs}
    for k in sorted(set(want) - have, key=lambda k: (_b(k[0]), _b(k[1]))):
        ok = (lambda cc: cc not in base.fx_taken) if k in kits else (lambda cc: True)
        same = [c for c in freed if (c['mod'], c['sym']) == k and ok(c['cc'])]
        new = [cc for cc in unused if ok(cc)]
        old = [c for c in freed if ok(c['cc'])]
        if len(ccs) >= room:
            notes.append('%s %s: no CC (the build\'s table %s is full); it is on MIDI by its NRPN only'
                         % (k[0], k[1], store.CCS_TABLE))
            continue
        if same:
            c = same[-1]
            freed.remove(c)
            notes.append('%s %s: back with CC %d' % (k[0], k[1], c['cc']))
        elif new:
            unused.remove(new[0])
            c = {'mod': k[0], 'sym': k[1], 'cc': new[0]}
            notes.append('%s %s: CC %d' % (k[0], k[1], c['cc']))
        elif old:
            old = old[0]
            freed.remove(old)
            c = {'mod': k[0], 'sym': k[1], 'cc': old['cc']}
            notes.append('%s %s: CC %d (was %s %s\'s)' % (k[0], k[1], c['cc'], old['mod'], old['sym']))
        else:
            notes.append('%s %s: no CC left; it is on MIDI by its NRPN only' % k)
            continue
        ccs.append(c)
    st['ccs'] = sorted(ccs, key=lambda c: c['cc'])
    st['freed_ccs'] = freed


# ---- a build that takes the +Drive's places ----------------------------------------------------

def is_state(d):
    """Is d decode()'s state, not reserve()'s summary (nor None or False)?"""
    return isinstance(d, dict) and 'scopes' in d


def knows(lock, st):
    """Was the state (decode()'s) written under this lockfile's layout or an ancestor's?"""
    return lock is not None and st['flashed_id'] in [int(x, 16) for x in [lock['id']] + lock['ancestors']]


def mods_of(st):
    """The ids of the mods whose data the state (decode()'s) holds places for, loaded or parked."""
    return sorted({f['mod'] for f in st['fields'] + st['parked']})


KEEP_OWN = 7                                    # carry: the lockfile's earlier IDs kept before .store's
NO_CARRY = 'the +Drive\'s mod data does not carry over to this build: '


def _pieces(xs, a, b):
    """Freed fields with no name over the bits a..b of a scope: bits the loader gave out for a field since forgotten."""
    out = []

    def add(at, n, **kw):
        out.append(dict({'mod': '', 'sym': '', 'scope': xs, 'offset': at, 'bits': n}, **kw))
    while a < b:
        if xs in FAR and a % 8 == 0 and b - a >= 8:
            n = min((b - a) // 8, store.MAX_BLOB)
            add(a, 8, bytes=n)
            a += 8 * n
        else:
            n = min(b - a, store.MAX_BITS, 8 - a % 8 if xs in FAR else store.MAX_BITS)
            add(a, n)
            a += n
    return out


def carry(lock, st, dev_key, core=None):
    """A build given what the unit's +Drive keeps (st, decode()'s): the lockfile with each place the loader gave out as
    a freed field's, so a mod now built in takes its place back with its values (store.allocate), and with .store's
    layout IDs as ancestors. Lock codes, pool ids and machine slots likewise. Bits given out for fields since
    forgotten are freed fields with no name. A scope the loader repacked gives its generation too: no repack of the
    loader's moves a flashed field, so the lockfile's places are the live ones in it. Only for a .store written for this
    lockfile's layout or an ancestor's, whose scopes no build has repacked since, and whose bits the lockfile gave to no
    field since.
    -> (the lockfile, or None: not carried over; what the lockfile's "drive" keeps (reserve()'s, less what the lockfile
    took); [notes]). lock is not changed."""
    keep = reserve(st)

    def no(why):
        return None, keep, [NO_CARRY + why]
    if lock is None:
        return no('it is a new lockfile, not the one of the build the .store was written under')
    store.check_lock(lock, dev_key)
    lock = copy.deepcopy(lock)
    ids = [int(x, 16) for x in [lock['id']] + lock['ancestors']]
    if not knows(lock, st):
        return no('its .store was written under a build with layout ID 0x%08x, which this lockfile does not know'
                  % st['flashed_id'])
    ks = store.kinds(dev_key)
    if _kinded(st) != bool(ks):
        return no('its .store is another device\'s')
    held = [f for k in ('parked', 'fields') for f in st[k]]
    cap = dict(store.capacity(dev_key, lock['split'], core), **{xs: EXT_ROOM for xs in XSCOPES}, **COLD_ROOM)
    for s, sc in st['scopes'].items():
        gen = lock['generation'].get(s, sc['fgen'])
        if gen != sc['fgen'] and not (gen == sc['gen'] and _took_over(ids, st)):     # else the lockfile has it already
            return no('the build repacked its %s storage' % s)
        if s in FAR and s not in lock['generation'] and sc['low'] and not store.ext_spec(dev_key, core):
            return no('its core keeps no extension storage')
    mine = {_fkey(f) for k in ('fields', 'freed') for f in lock[k]}
    new = [f for f in held if _fkey(f) not in mine]
    listed = {s: store._spans(f for k in ('fields', 'freed') for f in lock[k] if f['scope'] == s) for s in st['scopes']}
    for f in new:
        a, b = f['offset'], f['offset'] + store._span(f)
        if b > cap[f['scope']] or any(a < y and x < b for x, y in listed[f['scope']]):
            return no('the build gave the %s bits of %s %s to another field' % (f['scope'], f['mod'], f['sym']))
    lost = []
    for s, sc in st['scopes'].items():
        far = s in FAR
        lo, hi = (lock['next'].get(s, 0), sc['low']) if far else (sc['low'], cap[s])
        if not far:
            n = sum(b - max(a, lo) for a, b in store._spans(f for k in ('fields', 'freed') for f in lock[k]
                                                            if f['scope'] == s and f['mod']) if b > lo)
            if n - sum(f['bits'] for f in held if f['scope'] == s and _fkey(f) in mine) > sc.get('listed', 0):
                return no('the build gave %s bits to a field that the Drive Loader had given out' % s)
        at = lo
        for a, b in sorted(listed[s] + store._spans(f for f in new if f['scope'] == s)) + [(hi, hi)]:
            if min(a, hi) > at:
                lost += _pieces(s, at, min(a, hi))
            at = max(at, b)
    # the lockfile: the live generations, and .store's fields after its own freed ones, the live ones last, so of a name
    # they are the newest
    for scopes, spec in ((XSCOPES, store.ext_spec), (CSCOPES, store.cold_spec)):
        if scopes[0] in st['scopes'] and scopes[0] not in lock['generation'] \
                and (any(f['scope'] in scopes for f in new + lost)
                     or spec(dev_key, core) and any(st['scopes'][s]['gen'] != st['scopes'][s]['fgen'] for s in scopes)):
            for s in scopes:
                lock['generation'][s], lock['next'][s] = st['scopes'][s]['gen'], 0
    for s, sc in st['scopes'].items():
        if s in lock['generation']:
            lock['generation'][s] = sc['gen']
    again = [_fkey(f) for f in held]
    old = {_fkey(f): f for f in lock['freed']}
    lock['freed'] = [f for f in lock['freed'] if _fkey(f) not in again] + lost + [
        old.get(_fkey(f), {k: v for k, v in f.items() if k not in ('key', 'home')})
        for f in held if _fkey(f) in old or f in new]
    for f in new + lost:
        lock['next'][f['scope']] = max(lock['next'][f['scope']], f['offset'] + store._span(f))
    if 'xsound' in lock['generation']:
        lock['elekloader_store'] = max(lock['elekloader_store'], 3)
    if 'cproject' in lock['generation']:
        lock['elekloader_store'] = max(lock['elekloader_store'], 4)
    if any(f.get('init') for f in new):
        lock['elekloader_store'] = max(lock['elekloader_store'], 2)
    if not all(lock['generation'].values()):
        lock['elekloader_store'] = store.FORMAT
    # its lock codes
    codes = st['freed_codes'] + st['codes']
    if codes:
        first = store.code_range(dev_key)[0]
        lock.setdefault('codes', [])
        lock.setdefault('next_code', {k: first for k in ks} if ks else first)
        have = {(c.get('kind'), c['code']): c for c in lock['codes'] + lock.get('freed_codes', [])}
        mine = [c for c in codes if _ckey(have.get((c.get('kind'), c['code']), c)) == _ckey(c)]
        took = {_ckey(c) for c in mine}
        live = {_ckey(c) for c in lock['codes']}
        # of a field's, the newest last: .store's where it has the field, else the lockfile's
        has = {_ckey(c) for c in st['codes']} | {_ckey(c) for c in st['freed_codes']
                                                 if (c['mod'], c['sym']) in {_k(f) for f in held}}
        mine_ = [dict(c) for c in mine if _ckey(c) not in live]
        ours = lock.get('freed_codes', [])
        lock['freed_codes'] = [c for c in mine_ if _ckey(c) not in has | {_ckey(x) for x in ours}] \
            + [c for c in ours if _ckey(c) not in took & has] + [c for c in mine_ if _ckey(c) in has]
        for c in mine:
            if ks:
                lock['next_code'][c['kind']] = max(lock['next_code'][c['kind']], c['code'] + 1)
            else:
                lock['next_code'] = max(lock['next_code'], c['code'] + 1)
        if ks:
            keep['codes'] = {k: [x for x in v if x not in {c['code'] for c in mine if c['kind'] == k}]
                             for k, v in keep['codes'].items()}
        else:
            keep['codes'] = [x for x in keep['codes'] if x not in {c['code'] for c in mine}]
    # its ids from pools and its machine slots, where no flashed mod holds them
    for live, freed, what, where in (('pool_ids', 'freed_pool_ids', 'id', 'pool'), ('machines', 'freed_machines', 'slot', None)):
        rs = st.get(freed, []) + st.get(live, [])
        if not rs:
            continue
        busy = {(r.get(where), r[what]) for r in lock.get(live, [])}
        took = [dict(r) for r in rs if (r.get(where), r[what]) not in busy]
        lock.setdefault(live, [])
        lock[freed] = [r for r in lock.get(freed, []) if r not in took] + took
        if where:
            left = {p: [x for x in v if (p, x) not in {(r[where], r[what]) for r in took}]
                    for p, v in keep.pop(live).items()}
            left = {p: v for p, v in left.items() if v}
        else:
            left = [x for x in keep.pop(live) if x not in {r[what] for r in took}]
        if left:
            keep[live] = left
    # the lockfile's own IDs down to the build .store was written under, then up to KEEP_OWN more, come before .store's
    # earlier ones: the list is cut at 15 (one place is the live ID's), the loader looks for the builds' in it
    # (_took_over, proj.c) and has .store's itself
    head = [x for x in ids[:ids.index(st['flashed_id'])] if x != st['id']][:store.MAX_ANCESTORS - 2] + [st['flashed_id']]
    own = [x for x in dict.fromkeys(ids) if x not in head and x != st['id']]
    anc = [x for x in dict.fromkeys(head + own[:KEEP_OWN] + st['ids'] + ids) if x != st['id']][:store.MAX_ANCESTORS - 1]
    lock['ancestors'] = [store._idstr(x) for x in anc]
    lock['id'] = store._idstr(st['id'])
    n = len({(f['mod'], f['sym']) for f in held})
    notes = ['the +Drive\'s mod data carries over: %d field%s keep%s the place%s the Drive Loader gave'
             % (n, '' if n == 1 else 's', 's' if n == 1 else '', '' if n == 1 else 's')]
    lost = [x for x in own if x not in anc and x not in st['ids']]
    if lost:
        notes.append('the lockfile keeps %d earlier layout IDs, so %s dropped off: what was saved under %s and not since '
                     'may load mod data at defaults' % (store.MAX_ANCESTORS, ', '.join(map(store._idstr, lost)),
                                                        'it' if len(lost) == 1 else 'them'))
    return lock, keep, notes
