# SPDX-License-Identifier: GPL-2.0-or-later
"""The build descriptor, `core_desc` (docs/DRIVE.md, "The build descriptor").

A mod that imports `core_desc` (the +Drive mods loader) makes the linker write one binary block
into the build's RAM image, after the tables: what the flashed build is, for code that links more
mods into it on the unit and for the host's build-checker. It holds the modules (core first), their
exports, every table with its room for more entries and the sort key of each entry it has, the
names the modules claim, the RAM line and the mod storage's room. With it, every table that may
take more entries gets spare zero entries after its zero entry.

All words big-endian, records 4-byte aligned, offsets from the block's start, names as offsets
into its string pool (UTF-8, NUL-terminated):

  +0x00 'ELKD'; +0x04 u16 ABI major, u16 minor; +0x08 u32 size; +0x0c u32 CRC-32 of the block
  with this word zeroed; +0x10 u16 data family, u16 data device id, u32 OS release (the data
  container's, 0 where the profile does not know them); +0x18 u32 string pool offset, u32 its
  size; +0x20 u16 module, export, table and claim counts; +0x28 u32 offsets of the module, export,
  table and claim arrays, the key arrays, the area record and the storage record; +0x44 u32 the
  device key (a name), +0x48 u32 the OS version (a name); ABI 1.2: +0x4c u32 offset of the site
  map, +0x50 u16 its count, u16 the pre-link count, +0x54 u32 offset of the pre-link ranges,
  +0x58 u32 offset and +0x5c u32 count of the stock shadow (below; 0 without one); ABI 1.3: +0x60
  u32 flags (bit 0, F_STAGE_TOP: the loader reads each +Drive file into the area itself at boot, a
  mod's export drive_stage_top; docs/DRIVE.md, "The boot link"; bit 1, F_PAYLOAD_SKIP: it stages
  each file without its .payload's hex, a mod's export drive_payload_skip; docs/DRIVE.md,
  "Payloads on the +Drive"; bit 2, F_ABS16: its boot linker takes abs16 relocations, a mod's
  export drive_abs16; bit 3, F_STD_MAP: it maps a std1 mod's subscriptions through
  the core's std map, which the claims of kind 3 carry, a mod's export drive_std_map; docs/DRIVE.md,
  "The boot link"; bit 4, F_COLLECTIONS: +Drive mods may declare tables, a mod's export
  drive_collections; docs/DRIVE.md, "+Drive collections"; bit 5, F_CLAIMS: its boot linker takes
  contributions' claims, and the site map carries the flashed contributions' claims (SITE_CLAIM),
  a mod's export drive_claims; bit 6, F_STOCK_SHADOW: the shadow is there for a non-TELOS
  loader's stock parts alone, which it lays over the running OS, a mod's export
  drive_stock_shadow; docs/DRIVE.md, "The stock shadow"; bit 7, F_KNOBS: +Drive mods may declare
  "knobs", given from the profile's drive_knobs range, a mod's export drive_knobs; docs/DRIVE.md,
  "Knob ids on the +Drive"; bit 8, F_OFFSETS: its boot allocator places a storage field's "offset",
  a mod's export drive_offsets; docs/DRIVE.md, "+Drive storage"; bit 9, F_POOLS:
  +Drive mods may declare id pools and take ids from them, the claims of kinds 5 and 6 naming the flashed
  pools and ids, a mod's export drive_id_pools; docs/DRIVE-POOLS.md; bit 10, F_MACHINES: +Drive mods
  may declare "machine_knobs" and take hidden machine slots, the claims of kind 7 naming the slots the flashed
  build leaves them, a mod's export drive_machines; docs/DRIVE-MACHINES.md; bit 11, F_LAYOUT: +Drive mods take the places the lockfile keeps for
  them, which the layout record lists, a mod's export drive_layout; docs/DRIVE-CARRY.md, "Places the flashed build
  keeps"); ABI 1.4: +0x64 u32 offset of the extension record (below; 0 without: a core with no extension
  storage); zero to +0x68. ABI 1.5, written only with F_LAYOUT: +0x68 u32 offset of the layout record; the header
  then ends at +0x6c.

  module (16): name, version, u8 kind (0 core, 1 flashed mod, 2 a mod that imports core_desc),
    u8 flags (bit 0: has sites), u16 index, u16 first export, u16 export count
  export (8): name, u32 address. Grouped by module, in module order; by name within a module.
  table (24): name, u32 address, u16 entry size, u16 count, u16 capacity, u16 flags (bit 0: more
    entries may be added, bit 1: a render table, bit 2: a DSP table, its address in words, bit 3
    (ABI 1.2): the loader may add entries of its own, a mod's contributions may not),
    u32 offset of its keys, u32 offset of its orders (ABI 1.1; 0 in 1.0)
  keys: one u32 per entry, in table order: order << 16 | module index, the order held to 0..65534
    for a 1.0 reader; the entries the linker makes itself (storage, payloads, .fast copies) have
    0xFFFF
  orders (ABI 1.1, after the storage record): one s32 per entry, in table order: the entry's
    order; the linker's own entries have 0x7FFFFFFF. A 1.0 block has none: its key's order stands
  claim (8): u16 kind (1: a resource name; 2: a region of the bulk area a flashed mod claims,
    "<lo> <hi> <name>" in hex; 3, with F_STD_MAP: a standard event the core's "std" map sends to
    one of its tables, "<event> <table>", by the core, in event order; 4, with F_KNOBS: knob ids a
    flashed module takes, its entries' and its "knobs" run, "<first> <last>" in hex; 5, with
    F_POOLS: an id pool a flashed module declares, "<name> <first> <last>" in hex; 6, with F_POOLS:
    a run of ids a flashed module holds in a pool, "<name> <first> <last>" in hex; 7, with F_MACHINES: a
    machine slot +Drive mods may take and the knobs it has records for, "<slot> <knobs>" in hex, by the
    core), u16 module
    index, u32 name
  area (20): the flashed build's RAM end, the +Drive mods' area (lo, hi), the staging buffer's
    address and size (a mod's exports drive_staging, drive_staging_size; 0 without)
  storage (12 + 16 a scope): u32 address and u32 length of the lockfile's trailer in the main OS
    image (the host's: nothing on the unit reads it), u16 scope count, u16 0, then per scope: name,
    u32 room in bits, u32 bits used, u32 generation
  site map (ABI 1.2, after the orders; 12 a range): u32 lo, u32 hi (end, exclusive), u16 kind
    (SITE_KINDS), u16 module index (0xFFFF: the device's or the linker's own). Every byte range of
    the flashed main OS that is taken, sorted by (lo, hi, kind, module): ranges may overlap
  pre-link ranges (ABI 1.2, after the site map; 12 a range): u32 lo, u32 hi, u16 kind (1 code,
    2 data), u16 0. Main OS code and data the OS has finished with before the boot link runs, from
    the release's profile; a site there would never fire
  extension (ABI 1.4, after the pre-link ranges; 16 + 16 a scope; core-ar2 0.28's extension storage,
    docs/DRIVE.md, "Extension storage on the +Drive"): u32 the extension's RAM (__ext_ram, where the
    Drive Loader grows it in place), u32 the bytes the flashed layout takes there (0 with no extension
    field), u32 a project's extension in sectors (the budget every scope shares), u16 scope count, u16 0,
    then per extension scope (xsound, xkit, xglobal, xtrack, xpattern, xproject): name, u32 0, u32 bits
    used (the flashed fields' next bit in the scope's record), u32 generation; with a core that keeps
    cold blobs (core-ar2 0.29, __xcold1), two more rows in the same form, cproject and cglobal: bits used
    in a project's and a global slot's part of the cold area, and generation
  layout (ABI 1.5, after the extension; 8 and its parts): u16 counts of fields, freed lock codes, freed pool ids and
    freed machine slots, then: field (24), the lockfile's fields, then its freed ones in its order (the last of a
    name is the newest): u8 scope number (store.SCOPE_NUM), u8 bits, u8 kind (0 a field, 1 an array, 2 a blob, 3 a
    cold blob), u8 flags (bit 0: freed), u32 first bit, u32 init, u32 count or bytes, u32 mod, u32 symbol (both
    empty: bits the +Drive had given out, kept from new fields); code (12): u8 code, u8 track kind (1 synth, 2 FX,
    3 CV, 0 where codes have none), u16 0, u32 mod, u32 symbol; pool id (12): u16 id, u16 the mod's index of it, u32
    pool, u32 mod; machine (8): u8 slot, u8 index, u8 the knobs it has records for, u8 0, u32 mod
  shadow (ABI 1.2, only on a device whose profile asks for it, drive_shadow, or in a build whose
    loader keeps its own area, drive_area): +0x58 u32 its
    offset, +0x5c u32 its count (0 without one: a reader takes it when the offset is not 0); per
    range, by address: u32 address, u32 length, then the stock bytes, padded to 4. Every range the
    flashed build writes, so a loader that copies a mod's stock parts on the unit copies stock's
    bytes where the build changed them.
"""
import struct
import sys
import zlib

from . import store
from .elemod import ModError

SYM = 'core_desc'
MAGIC = b'ELKD'
ABI = (1, 4)
HEADER = 0x68
ABI_LAYOUT = (1, 5)              # a block with the layout record (F_LAYOUT); one without stays ABI
HEADER_15 = 0x6c                 # its header
HEADER_13 = 0x64                 # an ABI 1.0..1.3 block's header (no extension record)
SPARE = 16                       # a table's spare entries, unless its collection says
F_MORE, F_RENDER, F_DSP, F_LOADER = 1, 2, 4, 8
LINKER_ORDER = 0x7FFFFFFF        # the order of an entry the linker makes itself
ORDER_MIN = -0x80000000          # with a descriptor, an order is ORDER_MIN to LINKER_ORDER - 1
KEY_LINKER = 0xFFFF              # a key's order (ABI 1.0's field) for the linker's own entries
KIND_CORE, KIND_FLASHED, KIND_LOADER = 0, 1, 2
CLAIM_NAME = 1
CLAIM_REGION = 2                 # a region of the bulk area a flashed mod claims: "<lo> <hi> <name>", hex
CLAIM_STD = 3                    # the core's std map: "<event> <table>", one a standard event (link.std_tables)
CLAIM_KNOBS = 4                  # knob ids a flashed module takes: "<first> <last>", hex (F_KNOBS)
CLAIM_POOL = 5                   # an id pool a flashed module declares: "<name> <first> <last>", hex (F_POOLS)
CLAIM_POOL_IDS = 6               # ids a flashed module holds in a pool: "<name> <first> <last>", hex (F_POOLS)
CLAIM_MACHINE = 7                # a machine slot +Drive mods may take: "<slot> <knobs>", hex (F_MACHINES)
STAGING = ('drive_staging', 'drive_staging_size')
AREA_SYMS = ('drive_area', 'drive_area_size')   # a loader's own area (TELOS on the Octatrack)
STAGE_TOP = 'drive_stage_top'    # a loader's export: nonzero sets F_STAGE_TOP (ABI 1.3)
F_STAGE_TOP = 1                  # the header's flags (ABI 1.3)
PAYLOAD_SKIP = 'drive_payload_skip'   # a loader's export: nonzero sets F_PAYLOAD_SKIP
F_PAYLOAD_SKIP = 2               # flags bit 1: the loader stages a file without its .payload's hex
ABS16 = 'drive_abs16'            # a loader's export: nonzero sets F_ABS16
F_ABS16 = 4                      # flags bit 2: the boot linker takes abs16 relocations
STD_MAP = 'drive_std_map'        # a loader's export: sets F_STD_MAP and writes the core's std map
F_STD_MAP = 8                    # flags bit 3: the loader maps std1 subscriptions (claims of kind 3)
COLLECTIONS = 'drive_collections'   # a loader's export: nonzero sets F_COLLECTIONS
F_COLLECTIONS = 16               # flags bit 4: +Drive mods may declare tables ("collections")
CLAIMS = 'drive_claims'          # a loader's export: sets F_CLAIMS and maps the flashed claims
F_CLAIMS = 32                    # flags bit 5: the boot linker takes contributions' claims (SITE_CLAIM)
STOCK_SHADOW = 'drive_stock_shadow'   # a loader's export: the build carries the shadow, F_STOCK_SHADOW set
F_STOCK_SHADOW = 64              # flags bit 6: the shadow serves stock parts only (no TELOS sites)
KNOBS = 'drive_knobs'            # a loader's export: nonzero (on a device with drive_knobs) sets F_KNOBS
F_KNOBS = 128                    # flags bit 7: +Drive mods' "knobs" (claims of kind 4 name the flashed ids)
OFFSETS = 'drive_offsets'        # a loader's export: nonzero sets F_OFFSETS
F_OFFSETS = 256                  # flags bit 8: the boot allocator places a storage field's "offset"
POOLS = 'drive_id_pools'         # a loader's export: sets F_POOLS and writes the claims of kinds 5 and 6
F_POOLS = 512                    # flags bit 9: +Drive mods' "id_pools" and "pool_ids" (claims of kinds 5, 6)
MACHINES = 'drive_machines'      # a loader's export: sets F_MACHINES and writes the claims of kind 7
F_MACHINES = 1024                # flags bit 10: +Drive mods' "machine_knobs" (claims of kind 7 name the free slots)
LAYOUT = 'drive_layout'          # a loader's export: the block carries the layout record, F_LAYOUT set
F_LAYOUT = 2048                  # flags bit 11: +Drive mods take the places the lockfile keeps for them
REQUEST = '?'                    # a flashed module's export '?mod:sym' (address 0): it asks for that "on_request"
                                 # storage field (store.parse_requests), so the +Drive places it for a loaded mod
MODULE, EXPORT, TABLE, CLAIM, AREA, SCOPE, RANGE, EXT = 16, 8, 24, 8, 20, 16, 12, 16
LFIELD, LCODE, LPOOL, LMACHINE = 24, 12, 12, 8   # the layout record's parts (ABI 1.5)
CODE_KINDS = ('synth', 'fx', 'cv')
# a site map range's kind (ABI 1.2)
SITE_SITE, SITE_COPIED, SITE_DEVICE, SITE_BOOT, SITE_RUN, SITE_TRAILER, SITE_CLAIM = 1, 2, 3, 4, 5, 6, 7
SITE_KINDS = {SITE_SITE: 'site', SITE_COPIED: 'copied', SITE_DEVICE: 'device', SITE_BOOT: 'boot copier',
              SITE_RUN: 'RAM image', SITE_TRAILER: 'lockfile trailer', SITE_CLAIM: 'claim'}
PRE_CODE, PRE_DATA = 1, 2                  # a pre-link range's kind (ABI 1.2)
PRE_KINDS = {PRE_CODE: 'code', PRE_DATA: 'data'}
NO_MODULE = 0xFFFF


class _Pool:
    def __init__(self):
        self.raw, self.at = bytearray(), {}

    def __call__(self, s):
        s = str(s)
        if s not in self.at:
            self.at[s] = len(self.raw)
            self.raw += s.encode('utf-8') + b'\0'
        return self.at[s]


def key(order, module):
    """An entry's key: ABI 1.0's field, `order << 16 | module`, its order held to 0..65534 (the
    full order is in the orders array)."""
    k = KEY_LINKER if order == LINKER_ORDER else max(0, min(order, KEY_LINKER - 1))
    return k << 16 | module


def encode(d):
    """A descriptor's fields (link.py gathers them) -> the block's bytes. Its size depends only on
    the counts and the names, so the linker can call it with addresses still 0 to size it."""
    layout = d.get('layout')
    header = HEADER if layout is None else HEADER_15
    pool = _Pool()
    pool(d['device_key'])
    pool(d['os'])
    mods, tables, claims = d['modules'], d['tables'], d['claims']
    exports = [x for m in mods for x in m['exports']]
    nkeys = sum(len(t['entries']) for t in tables)
    scopes = d['storage']['scopes']
    o_mod = header
    o_exp = o_mod + MODULE * len(mods)
    o_tab = o_exp + EXPORT * len(exports)
    o_clm = o_tab + TABLE * len(tables)
    o_key = o_clm + CLAIM * len(claims)
    o_area = o_key + 4 * nkeys
    o_sto = o_area + AREA
    o_ord = o_sto + 12 + SCOPE * len(scopes)
    sites, pre = d.get('sites', []), d.get('prelink', [])
    o_map = o_ord + 4 * nkeys
    o_pre = o_map + RANGE * len(sites)
    ext = d.get('ext')
    o_ext = o_pre + RANGE * len(pre)
    o_lay = o_ext + (EXT + SCOPE * len(ext['scopes']) if ext else 0)
    o_pool = o_lay + (0 if layout is None else 8 + LFIELD * len(layout['fields']) + LCODE * len(layout['codes'])
                      + LPOOL * len(layout['pool_ids']) + LMACHINE * len(layout['machines']))
    body = bytearray()
    first = 0
    for i, m in enumerate(mods):
        body += struct.pack('>IIBBHHH', pool(m['name']), pool(m['version']), m['kind'], m['flags'],
                            i, first, len(m['exports']))
        first += len(m['exports'])
    for nm, a in exports:
        body += struct.pack('>II', pool(nm), a & 0xFFFFFFFF)
    k = 0
    for t in tables:
        body += struct.pack('>IIHHHHII', pool(t['name']), t['address'] & 0xFFFFFFFF, t['entry'],
                            t['count'], t['capacity'], t['flags'], o_key + k, o_ord + k)
        k += 4 * len(t['entries'])
    for kind, mi, name in claims:
        body += struct.pack('>HHI', kind, mi, pool(name))
    for t in tables:
        body += b''.join(struct.pack('>I', key(o, mi)) for o, mi in t['entries'])
    body += struct.pack('>5I', *(v & 0xFFFFFFFF for v in d['area']))
    st = d['storage']
    body += struct.pack('>IIHH', st['trailer'][0] & 0xFFFFFFFF, st['trailer'][1], len(scopes), 0)
    for nm, room, used, gen in scopes:
        body += struct.pack('>IIII', pool(nm), room, used, gen)
    for t in tables:
        body += b''.join(struct.pack('>i', o) for o, _mi in t['entries'])
    for lo, hi, kind, mi in sites:
        body += struct.pack('>IIHH', lo & 0xFFFFFFFF, hi & 0xFFFFFFFF, kind, mi)
    for lo, hi, kind in pre:
        body += struct.pack('>IIHH', lo & 0xFFFFFFFF, hi & 0xFFFFFFFF, kind, 0)
    if ext:
        body += struct.pack('>IIIHH', ext['ram'] & 0xFFFFFFFF, ext['bytes'], ext['sectors'], len(ext['scopes']), 0)
        for nm, used, gen in ext['scopes']:
            body += struct.pack('>IIII', pool(nm), 0, used, gen)
    if layout is not None:
        body += struct.pack('>HHHH', *(len(layout[k]) for k in ('fields', 'codes', 'pool_ids', 'machines')))
        for f in layout['fields']:
            kind = store.KIND_COLD if f['scope'] in store.CSCOPES else store.KIND_BLOB if f.get('bytes') \
                else store.KIND_ARRAY if f.get('count') else store.KIND_FIELD
            body += struct.pack('>BBBBIIIII', store.SCOPE_NUM[f['scope']], f['bits'], kind, 1 if f['freed'] else 0,
                                f['offset'], f.get('init', 0), f.get('bytes') or f.get('count', 0), pool(f['mod']),
                                pool(f['sym']))
        for c in layout['codes']:
            body += struct.pack('>BBHII', c['code'], CODE_KINDS.index(c['kind']) + 1 if 'kind' in c else 0, 0,
                                pool(c['mod']), pool(c['sym']))
        for x in layout['pool_ids']:
            body += struct.pack('>HHII', x['id'], x['index'], pool(x['pool']), pool(x['mod']))
        for x in layout['machines']:
            body += struct.pack('>BBBBI', x['slot'], x['index'], x['knobs'], 0, pool(x['mod']))
    assert header + len(body) == o_pool
    shadow = d.get('shadow') or []
    o_shadow = o_pool if shadow else 0
    for addr, data in shadow:
        body += struct.pack('>II', addr & 0xFFFFFFFF, len(data)) + data + bytes(-len(data) % 4)
    o_pool = header + len(body)
    raw = bytes(pool.raw) + bytes(-len(pool.raw) % 4)
    size = o_pool + len(raw)
    head = struct.pack('>4sHHII HHI II HHHH 7I II IHHI II I', MAGIC, *(ABI if layout is None else ABI_LAYOUT), size, 0,
                       d['family'], d['device'], d['release'], o_pool, len(pool.raw),
                       len(mods), len(exports), len(tables), len(claims),
                       o_mod, o_exp, o_tab, o_clm, o_key, o_area, o_sto,
                       pool(d['device_key']), pool(d['os']), o_map, len(sites), len(pre), o_pre,
                       0, 0, d.get('flags', 0))
    blk = bytearray(head + bytes(header - len(head)) + body + raw)
    if shadow:                                  # +0x58: clear of the site map's header words
        struct.pack_into('>II', blk, 0x58, o_shadow, len(shadow))
    if ext:                                     # +0x64 (ABI 1.4)
        struct.pack_into('>I', blk, 0x64, o_ext)
    if layout is not None:                      # +0x68 (ABI 1.5)
        struct.pack_into('>I', blk, 0x68, o_lay)
    struct.pack_into('>I', blk, 0x0c, zlib.crc32(bytes(blk)) & 0xFFFFFFFF)
    return bytes(blk)


# ---- reading it back -----------------------------------------------------------------------

def decode(blk, at=0):
    """The block at `at` of `blk` -> its fields, as a dict. Raises ModError on a bad block."""
    blk = bytes(blk)
    if blk[at:at + 4] != MAGIC:
        raise ModError('no build descriptor at +0x%x' % at)
    major, minor, size, crc = struct.unpack_from('>HHII', blk, at + 4)
    if major != ABI[0]:
        raise ModError('build descriptor ABI %d, this reader reads %d' % (major, ABI[0]))
    b = blk[at:at + size]
    if len(b) != size or size < (HEADER_15 if minor >= 5 else HEADER if minor >= 4 else HEADER_13):
        raise ModError('the build descriptor is cut short')
    if zlib.crc32(b[:0x0c] + bytes(4) + b[0x10:]) & 0xFFFFFFFF != crc:
        raise ModError('the build descriptor\'s CRC does not match')

    def name(off):
        o = p_at + off
        return b[o:b.index(b'\0', o)].decode('utf-8')
    family, device, release, p_at, p_len = struct.unpack_from('>HHIII', b, 0x10)
    nmod, nexp, ntab, nclm = struct.unpack_from('>4H', b, 0x20)
    o_mod, o_exp, o_tab, o_clm, _o_key, o_area, o_sto = struct.unpack_from('>7I', b, 0x28)
    dkey, os_ = struct.unpack_from('>II', b, 0x44)
    exports = [(name(n), a) for n, a in struct.iter_unpack('>II', b[o_exp:o_exp + EXPORT * nexp])]
    mods = []
    for i in range(nmod):
        n, v, kind, flags, idx, first, cnt = struct.unpack_from('>IIBBHHH', b, o_mod + MODULE * i)
        mods.append({'name': name(n), 'version': name(v), 'kind': kind, 'flags': flags, 'index': idx,
                     'exports': exports[first:first + cnt]})
    tables = []
    for i in range(ntab):
        n, a, e, cnt, cap, flags, ko, oo = struct.unpack_from('>IIHHHHII', b, o_tab + TABLE * i)
        keys = struct.unpack_from('>%dI' % cnt, b, ko)
        if oo:                                  # ABI 1.1: each entry's whole order
            orders = struct.unpack_from('>%di' % cnt, b, oo)
        else:                                   # ABI 1.0: the key's
            orders = [LINKER_ORDER if k >> 16 == KEY_LINKER else k >> 16 for k in keys]
        tables.append({'name': name(n), 'address': a, 'entry': e, 'count': cnt, 'capacity': cap,
                       'flags': flags, 'entries': [(o, k & 0xFFFF) for o, k in zip(orders, keys)]})
    sites, pre = [], []
    if minor >= 2:                              # ABI 1.2: the site map and the pre-link ranges
        o_map, nmap, npre, o_pre = struct.unpack_from('>IHHI', b, 0x4c)
        if o_map + RANGE * nmap > len(b) or o_pre + RANGE * npre > len(b):
            raise ModError('the build descriptor is cut short')
        sites = [tuple(x) for x in struct.iter_unpack('>IIHH', b[o_map:o_map + RANGE * nmap])]
        pre = [(lo, hi, k) for lo, hi, k, _z in struct.iter_unpack('>IIHH', b[o_pre:o_pre + RANGE * npre])]
    flags = struct.unpack_from('>I', b, 0x60)[0] if minor >= 3 else 0   # ABI 1.3
    claims = [(k, m, name(n)) for k, m, n in
              (struct.unpack_from('>HHI', b, o_clm + CLAIM * i) for i in range(nclm))]
    t_at, t_len, nsc, _z = struct.unpack_from('>IIHH', b, o_sto)
    scopes = [(name(n), r, u, g) for n, r, u, g in
              (struct.unpack_from('>4I', b, o_sto + 12 + SCOPE * i) for i in range(nsc))]
    ext = None
    o_ext = struct.unpack_from('>I', b, 0x64)[0] if minor >= 4 else 0   # ABI 1.4
    if o_ext:
        ram, nbytes, nsec, nx, _z = struct.unpack_from('>IIIHH', b, o_ext)
        if o_ext + EXT + SCOPE * nx > len(b):
            raise ModError('the build descriptor is cut short')
        ext = {'ram': ram, 'bytes': nbytes, 'sectors': nsec,
               'scopes': [(name(n), u, g) for n, _r, u, g in
                          (struct.unpack_from('>4I', b, o_ext + EXT + SCOPE * i) for i in range(nx))]}
    o_lay = struct.unpack_from('>I', b, 0x68)[0] if minor >= 5 else 0   # ABI 1.5
    layout = _layout(b, o_lay, name) if o_lay else None
    o_shadow, nshadow = struct.unpack_from('>II', b, 0x58)
    shadow, o = [], o_shadow
    for _ in range(nshadow if o_shadow else 0):
        addr, n = struct.unpack_from('>II', b, o)
        shadow.append((addr, b[o + 8:o + 8 + n]))
        o += 8 + n + (-n % 4)
    return {'abi': (major, minor), 'size': size, 'crc': crc, 'family': family, 'device': device,
            'release': release, 'device_key': name(dkey), 'os': name(os_), 'modules': mods,
            'tables': tables, 'claims': claims, 'area': struct.unpack_from('>5I', b, o_area),
            'storage': {'trailer': (t_at, t_len), 'scopes': scopes}, 'sites': sites, 'prelink': pre,
            'flags': flags, 'shadow': shadow, 'ext': ext, **({} if layout is None else {'layout': layout})}


def _layout(b, at, name):
    """The layout record at `at` (ABI 1.5) -> {'fields', 'codes', 'pool_ids', 'machines'}, as encode takes it."""
    nf, nc, np, nm = struct.unpack_from('>4H', b, at)
    at += 8
    if at + LFIELD * nf + LCODE * nc + LPOOL * np + LMACHINE * nm > len(b):
        raise ModError('the build descriptor is cut short')
    out = {'fields': [], 'codes': [], 'pool_ids': [], 'machines': []}
    scope_of = {n: x for x, n in store.SCOPE_NUM.items()}
    for sn, bits, kind, freed, off, init, more, m, s in struct.iter_unpack('>BBBBIIIII', b[at:at + LFIELD * nf]):
        if sn not in scope_of or kind > store.KIND_COLD:
            raise ModError('the build descriptor lists a field of no known scope or kind')
        f = {'mod': name(m), 'sym': name(s), 'scope': scope_of[sn], 'offset': off, 'bits': bits, 'freed': bool(freed & 1)}
        if init:
            f['init'] = init
        if kind == store.KIND_ARRAY:
            f['count'] = more
        elif kind != store.KIND_FIELD:
            f['bytes'] = more
        out['fields'].append(f)
    at += LFIELD * nf
    for code, kind, _z, m, s in struct.iter_unpack('>BBHII', b[at:at + LCODE * nc]):
        out['codes'].append(dict({'mod': name(m), 'sym': name(s), 'code': code},
                                 **({'kind': CODE_KINDS[kind - 1]} if 1 <= kind <= 3 else {})))
    at += LCODE * nc
    for i, idx, p, m in struct.iter_unpack('>HHII', b[at:at + LPOOL * np]):
        out['pool_ids'].append({'pool': name(p), 'mod': name(m), 'index': idx, 'id': i})
    at += LPOOL * np
    for slot, idx, knobs, _z, m in struct.iter_unpack('>BBBBI', b[at:at + LMACHINE * nm]):
        out['machines'].append({'mod': name(m), 'index': idx, 'slot': slot, 'knobs': knobs})
    return out


def find(image):
    """Every offset in `image` where a whole, valid build descriptor starts."""
    image, out, at = bytes(image), [], 0
    while True:
        at = image.find(MAGIC, at)
        if at < 0:
            return out
        try:
            decode(image, at)
            out.append(at)
        except (ModError, struct.error, ValueError, IndexError):
            pass
        at += 4


def dump(d):
    """A decoded descriptor -> text, one line per record."""
    out = ['build descriptor ABI %d.%d, %d bytes, CRC 0x%08x, %s %s (data family %d, device %d, '
           'release 0x%08x)' % (d['abi'] + (d['size'], d['crc'], d['device_key'], d['os'],
                                            d['family'], d['device'], d['release']))]
    kinds = {KIND_CORE: 'core', KIND_FLASHED: 'flashed', KIND_LOADER: 'loader'}
    for m in d['modules']:
        out.append('module %d %s %s (%s%s), %d exports' % (
            m['index'], m['name'], m['version'], kinds.get(m['kind'], m['kind']),
            ', sites' if m['flags'] & 1 else '', len(m['exports'])))
        out += ['  0x%08x %s' % (a, n) for n, a in m['exports']]
    for t in d['tables']:
        fl = [w for bit, w in ((F_MORE, 'more'), (F_RENDER, 'render'), (F_DSP, 'dsp'), (F_LOADER, 'loader'))
              if t['flags'] & bit]
        out.append('table %s at 0x%08x, %d-byte entries, %d of %d%s' % (
            t['name'], t['address'], t['entry'], t['count'], t['capacity'],
            (' (%s)' % ', '.join(fl)) if fl else ''))
        if t['entries']:
            out.append('  keys ' + ' '.join('%d:%d' % x for x in t['entries']))
    for kind, mi, n in d['claims']:
        out.append('claim %s by module %d: %s' % ({CLAIM_NAME: 'name', CLAIM_STD: 'std', CLAIM_KNOBS: 'knob ids',
                                                   CLAIM_POOL: 'id pool', CLAIM_POOL_IDS: 'pool ids',
                                                   CLAIM_MACHINE: 'machine slot'}.get(kind, kind), mi, n))
    a = d['area']
    out.append('RAM end 0x%08x, +Drive area 0x%08x-0x%08x, staging 0x%08x (%d bytes)' % a
               + (', files staged at the area\'s top' if d.get('flags', 0) & F_STAGE_TOP else '')
               + (', payloads skipped' if d.get('flags', 0) & F_PAYLOAD_SKIP else '')
               + (', abs16 relocations' if d.get('flags', 0) & F_ABS16 else '')
               + (', std1 mapped' if d.get('flags', 0) & F_STD_MAP else '')
               + (', +Drive collections' if d.get('flags', 0) & F_COLLECTIONS else '')

               + (', claims taken' if d.get('flags', 0) & F_CLAIMS else '')
               + (', stock parts through the shadow' if d.get('flags', 0) & F_STOCK_SHADOW else '')
               + (', +Drive knob ids' if d.get('flags', 0) & F_KNOBS else '')
               + (', storage offsets placed' if d.get('flags', 0) & F_OFFSETS else '')
               + (', +Drive id pools' if d.get('flags', 0) & F_POOLS else '')
               + (', +Drive machine slots' if d.get('flags', 0) & F_MACHINES else '')
               + (', kept places taken back' if d.get('flags', 0) & F_LAYOUT else ''))
    s = d['storage']
    out.append('lockfile trailer at 0x%08x, %d bytes' % s['trailer'])
    out += ['storage %s: %d of %d bits, generation %d' % (n, u, r, g) for n, r, u, g in s['scopes']]
    x = d.get('ext')
    if x:
        out.append('extension RAM at 0x%08x, %d bytes flashed, %d sectors a project' % (x['ram'], x['bytes'], x['sectors']))
        out += ['storage %s: %d bits used, generation %d' % sc for sc in x['scopes']]
    lay = d.get('layout')
    if lay is not None:
        for f in lay['fields']:
            out.append('field %s/%s %s bit %d, %d bits%s' % (f['mod'], f['sym'], f['scope'], f['offset'],
                                                             store._span(f), ', freed' if f['freed'] else ''))
        out += ['freed lock code %d%s of %s/%s' % (c['code'], ' (%s)' % c['kind'] if 'kind' in c else '', c['mod'],
                                                   c['sym']) for c in lay['codes']]
        out += ['freed id %d of pool %s, index %d of %s' % (x['id'], x['pool'], x['index'], x['mod'])
                for x in lay['pool_ids']]
        out += ['freed machine slot %d (%d knobs), index %d of %s' % (x['slot'], x['knobs'], x['index'], x['mod'])
                for x in lay['machines']]
    for lo, hi, kind, mi in d.get('sites', []):
        out.append('taken 0x%08x-0x%08x %s%s' % (lo, hi, SITE_KINDS.get(kind, kind),
                                                  '' if mi == NO_MODULE else ' by module %d' % mi))
    out += ['pre-link 0x%08x-0x%08x %s' % (lo, hi, PRE_KINDS.get(k, k)) for lo, hi, k in d.get('prelink', [])]
    return '\n'.join(out)


def _main_image(raw, key=None):
    """A file -> the main OS image in it: a built .syx (of the device `key`, or the one whose
    SysEx id it carries), or the image itself."""
    if raw[:1] != b'\xf0':
        return raw
    from . import devices, syx
    s = syx.Syx(raw)
    devs = [d for d in devices.devices() if d.container == 'ele3'
            and (d.key == key if key else d.sysex_id == s.device_id)]
    if not devs:
        raise ModError('no device for this .syx (give --device)')
    return s.section(devs[0].main_section)


def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(prog='python -m elekloader.desc',
                                 description='Read the build descriptor (core_desc) out of a build.')
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('dump', help='print the descriptor of a built .syx or main OS image')
    p.add_argument('file')
    p.add_argument('--device', help='the device key, for a .syx')
    a = ap.parse_args(argv)
    with open(a.file, 'rb') as fh:
        img = _main_image(fh.read(), a.device)
    at = find(img)
    if not at:
        print('no build descriptor in %s' % a.file, file=sys.stderr)
        return 1
    print(dump(decode(img, at[0])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
