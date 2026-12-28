// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Iced-Cream, irpina and the elekloader contributors.
// Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
// The build descriptor, `core_desc` (docs/DRIVE.md, "The build descriptor"). Ported from elekloader's desc.py
// (GPL-2.0-or-later): the same block, byte for byte. A mod that imports core_desc makes the linker write it after the
// tables: the modules, their exports, every table with its room for more entries and each entry's sort key, the names
// the modules claim, the RAM line and the mod storage's room. desc.py's docstring gives the layout.
import { crc32 } from './zip.ts'
import { ModError } from './elemod.ts'
import { CSCOPES, KIND_ARRAY, KIND_BLOB, KIND_COLD, KIND_FIELD, SCOPE_NUM } from './store.ts'

export const SYM = 'core_desc'
export const ABI: [number, number] = [1, 4]
export const HEADER = 0x68
export const ABI_LAYOUT: [number, number] = [1, 5]   // a block with the layout record (F_LAYOUT); one without stays ABI
export const HEADER_15 = 0x6c                // its header
export const HEADER_13 = 0x64                // an ABI 1.0..1.3 block's header (no extension record)
export const SPARE = 16                     // a table's spare entries, unless its collection says
export const F_MORE = 1, F_RENDER = 2, F_DSP = 4, F_LOADER = 8   // F_LOADER (ABI 1.2): the loader's entries only
export const LINKER_ORDER = 0x7fffffff      // the order of an entry the linker makes itself
export const ORDER_MIN = -0x80000000        // with a descriptor, an order is ORDER_MIN to LINKER_ORDER - 1
export const KEY_LINKER = 0xffff            // a key's order (ABI 1.0's field) for the linker's own entries
export const KIND_CORE = 0, KIND_FLASHED = 1, KIND_LOADER = 2
export const CLAIM_NAME = 1
export const CLAIM_REGION = 2               // a region of the bulk area a flashed mod claims: "<lo> <hi> <name>", hex
export const CLAIM_STD = 3                  // with F_STD_MAP, the core's std map: "<event> <table>", one a standard event (link.stdTables)
export const CLAIM_KNOBS = 4                // with F_KNOBS, knob ids a flashed module takes: "<first> <last>", hex
export const CLAIM_POOL = 5                 // with F_POOLS, an id pool a flashed module declares: "<name> <first> <last>", hex
export const CLAIM_POOL_IDS = 6             // with F_POOLS, ids a flashed module holds in a pool: "<name> <first> <last>", hex
export const CLAIM_MACHINE = 7              // with F_MACHINES, a machine slot +Drive mods may take: "<slot> <knobs>", hex
export const STAGING = ['drive_staging', 'drive_staging_size'] as const
export const AREA_SYMS = ['drive_area', 'drive_area_size'] as const   // a loader's own area (TELOS on the Octatrack)
export const STAGE_TOP = 'drive_stage_top'   // a loader's export: nonzero sets F_STAGE_TOP (ABI 1.3)
export const F_STAGE_TOP = 1                 // the header's flags (ABI 1.3)
export const PAYLOAD_SKIP = 'drive_payload_skip'   // a loader's export: nonzero sets F_PAYLOAD_SKIP
export const F_PAYLOAD_SKIP = 2              // flags bit 1: the loader stages a file without its .payload's hex
export const ABS16 = 'drive_abs16'           // a loader's export: nonzero sets F_ABS16
export const F_ABS16 = 4                     // flags bit 2: the boot linker takes abs16 relocations
export const STD_MAP = 'drive_std_map'       // a loader's export: sets F_STD_MAP and writes the core's std map
export const F_STD_MAP = 8                   // flags bit 3: the loader maps std1 subscriptions (claims of kind 3)
export const COLLECTIONS = 'drive_collections'   // a loader's export: nonzero sets F_COLLECTIONS
export const F_COLLECTIONS = 16              // flags bit 4: +Drive mods may declare tables ("collections")
export const CLAIMS = 'drive_claims'         // a loader's export: sets F_CLAIMS and maps the flashed claims
export const F_CLAIMS = 32                   // flags bit 5: the boot linker takes contributions' claims (SITE_CLAIM)
export const STOCK_SHADOW = 'drive_stock_shadow'   // a loader's export: the build carries the shadow, F_STOCK_SHADOW set
export const F_STOCK_SHADOW = 64             // flags bit 6: the shadow serves stock parts only (no TELOS sites)
export const KNOBS = 'drive_knobs'           // a loader's export (on a device with driveKnobs): sets F_KNOBS
export const F_KNOBS = 128                   // flags bit 7: +Drive mods' "knobs" (claims of kind 4 name the flashed ids)
export const OFFSETS = 'drive_offsets'       // a loader's export: nonzero sets F_OFFSETS
export const F_OFFSETS = 256                 // flags bit 8: the boot allocator places a storage field's "offset"
export const POOLS = 'drive_id_pools'        // a loader's export: sets F_POOLS and writes the claims of kinds 5 and 6
export const F_POOLS = 512                   // flags bit 9: +Drive mods' "id_pools" and "pool_ids" (claims of kinds 5, 6)
export const MACHINES = 'drive_machines'     // a loader's export: sets F_MACHINES and writes the claims of kind 7
export const F_MACHINES = 1024               // flags bit 10: +Drive mods' "machine_knobs" (claims of kind 7 name the free slots)
export const LAYOUT = 'drive_layout'         // a loader's export: the block carries the layout record, F_LAYOUT set
export const F_LAYOUT = 2048                 // flags bit 11: +Drive mods take the places the lockfile keeps for them
export const REQUEST = '?'                   // a flashed module's export '?mod:sym' (address 0): it asks for that "on_request"
                                             // storage field (store.parse_requests), so the +Drive places it for a loaded mod
const MODULE = 16, EXPORT = 8, TABLE = 24, CLAIM = 8, AREA = 20, SCOPE = 16, RANGE = 12, EXT = 16
const LFIELD = 24, LCODE = 12, LPOOL = 12, LMACHINE = 8   // the layout record's parts (ABI 1.5)
const CODE_KINDS = ['synth', 'fx', 'cv']
// a site map range's kind (ABI 1.2)
export const SITE_SITE = 1, SITE_COPIED = 2, SITE_DEVICE = 3, SITE_BOOT = 4, SITE_RUN = 5, SITE_TRAILER = 6, SITE_CLAIM = 7
export const PRE_CODE = 1, PRE_DATA = 2      // a pre-link range's kind (ABI 1.2)
export const NO_MODULE = 0xffff

export type DescModule = { name: string; version: string; kind: number; flags: number; exports: [string, number][] }
export type DescTable = { name: string; address: number; entry: number; count: number; capacity: number; flags: number
  entries: [number, number][] }               // each entry's [order, module index]
// ABI 1.5: what the lockfile keeps (docs/DRIVE-CARRY.md, "Places the flashed build keeps"): its fields, live and freed, and
// the freed lock codes, pool ids and machine slots
export type LayoutField = { mod: string; sym: string; scope: string; offset: number; bits: number; freed: boolean
  init?: number; count?: number; bytes?: number }
export type LayoutCode = { mod: string; sym: string; code: number; kind?: string }
export type DescLayout = { fields: LayoutField[]; codes: LayoutCode[]
  pool_ids: { pool: string; mod: string; index: number; id: number }[]
  machines: { mod: string; index: number; slot: number; knobs: number }[] }
export type DescFields = {
  family: number; device: number; release: number; deviceKey: string; os: string
  modules: DescModule[]; tables: DescTable[]; claims: [number, number, string][]
  area: [number, number, number, number, number]
  storage: { trailer: [number, number]; scopes: [string, number, number, number][] }
  sites?: [number, number, number, number][]   // ABI 1.2: [lo, hi, kind, module index], sorted
  prelink?: [number, number, number][]          // ABI 1.2: [lo, hi, kind]
  shadow?: [number, Uint8Array][]             // ABI 1.2 (drive_shadow): the stock bytes of each range the build writes
  flags?: number                                // ABI 1.3: F_STAGE_TOP, F_PAYLOAD_SKIP, F_ABS16, F_STD_MAP, F_COLLECTIONS, F_CLAIMS, F_STOCK_SHADOW, F_KNOBS, F_OFFSETS, F_POOLS, F_MACHINES, F_LAYOUT
  // ABI 1.4 (core-ar2 0.28): the extension's RAM, the flashed layout's bytes there, a project's sectors, and each extension
  // scope's [name, bits used, generation]; null with no extension storage
  ext?: { ram: number; bytes: number; sectors: number; scopes: [string, number, number][] } | null
  layout?: DescLayout                           // ABI 1.5
}

const utf8 = new TextEncoder()

/** An entry's key: ABI 1.0's field, `order << 16 | module`, its order held to 0..65534 (the whole order is in the
 * orders array). desc.key. */
export function key(order: number, module: number): number {
  const k = order === LINKER_ORDER ? KEY_LINKER : Math.max(0, Math.min(order, KEY_LINKER - 1))
  return k * 0x10000 + module
}

/** A descriptor's fields (link.ts gathers them) -> the block's bytes. desc.encode. */
export function encode(d: DescFields): Uint8Array {
  const pool: number[] = [], at = new Map<string, number>()
  const str = (s: string) => {
    if (!at.has(s)) {
      at.set(s, pool.length)
      pool.push(...utf8.encode(s), 0)
    }
    return at.get(s)!
  }
  str(d.deviceKey)
  str(d.os)
  const exports = d.modules.flatMap(m => m.exports)
  const nkeys = d.tables.reduce((n, t) => n + t.entries.length, 0)
  const layout = d.layout
  const oMod = layout ? HEADER_15 : HEADER, oExp = oMod + MODULE * d.modules.length, oTab = oExp + EXPORT * exports.length
  const oClm = oTab + TABLE * d.tables.length, oKey = oClm + CLAIM * d.claims.length, oArea = oKey + 4 * nkeys
  const sites = d.sites ?? [], pre = d.prelink ?? [], shadow = d.shadow ?? []
  const oSto = oArea + AREA, oOrd = oSto + 12 + SCOPE * d.storage.scopes.length, oMap = oOrd + 4 * nkeys
  const ext = d.ext ?? null
  const oPre = oMap + RANGE * sites.length, oExt = oPre + RANGE * pre.length
  const oLay = oExt + (ext ? EXT + SCOPE * ext.scopes.length : 0)
  const oShadow = oLay + (layout ? 8 + LFIELD * layout.fields.length + LCODE * layout.codes.length
    + LPOOL * layout.pool_ids.length + LMACHINE * layout.machines.length : 0)
  const oPool = oShadow + shadow.reduce((n, [, x]) => n + 8 + x.length + ((4 - (x.length % 4)) % 4), 0)
  // names first, so the pool's size is known before the block is laid out (as desc.py adds them while it packs)
  d.modules.forEach(m => { str(m.name); str(m.version) })
  for (const [nm] of exports) str(nm)
  for (const t of d.tables) str(t.name)
  for (const [, , nm] of d.claims) str(nm)
  for (const [nm] of d.storage.scopes) str(nm)
  for (const [nm] of ext?.scopes ?? []) str(nm)
  for (const f of layout?.fields ?? []) { str(f.mod); str(f.sym) }
  for (const c of layout?.codes ?? []) { str(c.mod); str(c.sym) }
  for (const x of layout?.pool_ids ?? []) { str(x.pool); str(x.mod) }
  for (const x of layout?.machines ?? []) str(x.mod)
  const poolLen = pool.length, size = oPool + poolLen + ((4 - (poolLen % 4)) % 4)
  const b = new Uint8Array(size), v = new DataView(b.buffer)
  const u32 = (o: number, x: number) => v.setUint32(o, ((x % 2 ** 32) + 2 ** 32) % 2 ** 32)
  b.set([0x45, 0x4c, 0x4b, 0x44], 0)                      // 'ELKD'
  const abi = layout ? ABI_LAYOUT : ABI
  v.setUint16(4, abi[0]); v.setUint16(6, abi[1]); u32(8, size)
  v.setUint16(0x10, d.family); v.setUint16(0x12, d.device); u32(0x14, d.release)
  u32(0x18, oPool); u32(0x1c, poolLen)
  v.setUint16(0x20, d.modules.length); v.setUint16(0x22, exports.length)
  v.setUint16(0x24, d.tables.length); v.setUint16(0x26, d.claims.length)
  ;[oMod, oExp, oTab, oClm, oKey, oArea, oSto].forEach((x, i) => u32(0x28 + 4 * i, x))
  u32(0x44, str(d.deviceKey)); u32(0x48, str(d.os))
  u32(0x4c, oMap); v.setUint16(0x50, sites.length); v.setUint16(0x52, pre.length); u32(0x54, oPre)
  if (shadow.length) { u32(0x58, oShadow); u32(0x5c, shadow.length) }   // clear of the site map's words
  u32(0x60, d.flags ?? 0)
  if (ext) u32(0x64, oExt)                                // ABI 1.4
  if (layout) u32(0x68, oLay)                             // ABI 1.5
  let o = oMod, first = 0
  d.modules.forEach((m, i) => {
    u32(o, str(m.name)); u32(o + 4, str(m.version)); b[o + 8] = m.kind; b[o + 9] = m.flags
    v.setUint16(o + 10, i); v.setUint16(o + 12, first); v.setUint16(o + 14, m.exports.length)
    first += m.exports.length
    o += MODULE
  })
  for (const [nm, a] of exports) { u32(o, str(nm)); u32(o + 4, a); o += EXPORT }
  let k = 0
  for (const t of d.tables) {
    u32(o, str(t.name)); u32(o + 4, t.address); v.setUint16(o + 8, t.entry); v.setUint16(o + 10, t.count)
    v.setUint16(o + 12, t.capacity); v.setUint16(o + 14, t.flags); u32(o + 16, oKey + k); u32(o + 20, oOrd + k)
    k += 4 * t.entries.length
    o += TABLE
  }
  for (const [kind, mi, nm] of d.claims) { v.setUint16(o, kind); v.setUint16(o + 2, mi); u32(o + 4, str(nm)); o += CLAIM }
  for (const t of d.tables) for (const [ord, mi] of t.entries) { u32(o, key(ord, mi)); o += 4 }
  for (const x of d.area) { u32(o, x); o += 4 }
  u32(o, d.storage.trailer[0]); u32(o + 4, d.storage.trailer[1]); v.setUint16(o + 8, d.storage.scopes.length)
  o += 12
  for (const [nm, room, used, gen] of d.storage.scopes) { u32(o, str(nm)); u32(o + 4, room); u32(o + 8, used); u32(o + 12, gen); o += SCOPE }
  for (const t of d.tables) for (const [ord] of t.entries) { v.setInt32(o, ord); o += 4 }
  for (const [lo, hi, kind, mi] of sites) { u32(o, lo); u32(o + 4, hi); v.setUint16(o + 8, kind); v.setUint16(o + 10, mi); o += RANGE }
  for (const [lo, hi, kind] of pre) { u32(o, lo); u32(o + 4, hi); v.setUint16(o + 8, kind); o += RANGE }
  if (ext) {
    u32(o, ext.ram); u32(o + 4, ext.bytes); u32(o + 8, ext.sectors); v.setUint16(o + 12, ext.scopes.length)
    o += EXT
    for (const [nm, used, gen] of ext.scopes) { u32(o, str(nm)); u32(o + 8, used); u32(o + 12, gen); o += SCOPE }
  }
  if (layout) {
    for (const [i, n] of [layout.fields, layout.codes, layout.pool_ids, layout.machines].entries()) v.setUint16(o + 2 * i, n.length)
    o += 8
    for (const f of layout.fields) {
      b[o] = SCOPE_NUM[f.scope]
      b[o + 1] = f.bits
      b[o + 2] = CSCOPES.includes(f.scope as never) ? KIND_COLD : f.bytes ? KIND_BLOB : f.count ? KIND_ARRAY : KIND_FIELD
      b[o + 3] = f.freed ? 1 : 0
      u32(o + 4, f.offset); u32(o + 8, f.init ?? 0); u32(o + 12, f.bytes || (f.count ?? 0))
      u32(o + 16, str(f.mod)); u32(o + 20, str(f.sym))
      o += LFIELD
    }
    for (const c of layout.codes) {
      b[o] = c.code
      b[o + 1] = c.kind === undefined ? 0 : CODE_KINDS.indexOf(c.kind) + 1
      u32(o + 4, str(c.mod)); u32(o + 8, str(c.sym))
      o += LCODE
    }
    for (const x of layout.pool_ids) {
      v.setUint16(o, x.id); v.setUint16(o + 2, x.index)
      u32(o + 4, str(x.pool)); u32(o + 8, str(x.mod))
      o += LPOOL
    }
    for (const x of layout.machines) {
      b[o] = x.slot; b[o + 1] = x.index; b[o + 2] = x.knobs
      u32(o + 4, str(x.mod))
      o += LMACHINE
    }
  }
  for (const [a, x] of shadow) { u32(o, a); u32(o + 4, x.length); b.set(x, o + 8); o += 8 + x.length + ((4 - (x.length % 4)) % 4) }
  b.set(pool, oPool)
  u32(0x0c, crc32(b))
  return b
}

export type Decoded = Omit<DescFields, 'modules'> & {
  abi: [number, number]; size: number; crc: number
  modules: (DescModule & { index: number })[]
}

/** Every offset in `image` where a whole, valid build descriptor starts. desc.find. */
export function find(image: Uint8Array): number[] {
  const out: number[] = []
  for (let at = 0; at + 4 <= image.length; at++) {
    if (image[at] !== 0x45 || image[at + 1] !== 0x4c || image[at + 2] !== 0x4b || image[at + 3] !== 0x44) continue
    try {
      decode(image, at)
      out.push(at)
    } catch (e) {
      if (!(e instanceof ModError || e instanceof RangeError)) throw e
    }
    at += 3
  }
  return out
}

/** The block at `at` of `blk` -> its fields. ModError on a bad block (or a RangeError on a block cut inside a
 * record, as desc.py's struct.error). desc.decode. */
export function decode(blk: Uint8Array, at = 0): Decoded {
  if (blk.length < at + 4 || blk[at] !== 0x45 || blk[at + 1] !== 0x4c || blk[at + 2] !== 0x4b || blk[at + 3] !== 0x44)
    throw new ModError(`no build descriptor at +0x${at.toString(16)}`)
  if (blk.length < at + 16) throw new RangeError('unpack_from requires a buffer of at least 16 bytes')
  const v0 = new DataView(blk.buffer, blk.byteOffset + at)
  const major = v0.getUint16(4), minor = v0.getUint16(6), size = v0.getUint32(8), crc = v0.getUint32(12)
  if (major !== ABI[0]) throw new ModError(`build descriptor ABI ${major}, this reader reads ${ABI[0]}`)
  const b = blk.slice(at, at + size)
  if (b.length !== size || size < (minor >= 5 ? HEADER_15 : minor >= 4 ? HEADER : HEADER_13)) throw new ModError('the build descriptor is cut short')
  const z = b.slice()
  z.fill(0, 0x0c, 0x10)
  if (crc32(z) !== crc) throw new ModError('the build descriptor\'s CRC does not match')
  const v = new DataView(b.buffer)
  const u16 = (o: number) => v.getUint16(o), u32 = (o: number) => v.getUint32(o)
  const pAt = u32(0x18)
  const dec = new TextDecoder('utf-8', { fatal: true })
  const name = (off: number) => {
    const o = pAt + off, end = b.indexOf(0, o)
    if (end < 0) throw new RangeError('substring not found')
    return dec.decode(b.subarray(o, end))
  }
  const [nmod, nexp, ntab, nclm] = [u16(0x20), u16(0x22), u16(0x24), u16(0x26)]
  const [oMod, oExp, oTab, oClm, , oArea, oSto] = Array.from({ length: 7 }, (_, i) => u32(0x28 + 4 * i))
  const exports: [string, number][] = Array.from({ length: nexp }, (_, i) => [name(u32(oExp + EXPORT * i)), u32(oExp + EXPORT * i + 4)])
  const modules = Array.from({ length: nmod }, (_, i) => {
    const o = oMod + MODULE * i, first = u16(o + 12), cnt = u16(o + 14)
    return { name: name(u32(o)), version: name(u32(o + 4)), kind: b[o + 8], flags: b[o + 9], index: u16(o + 10),
      exports: exports.slice(first, first + cnt) }
  })
  const tables = Array.from({ length: ntab }, (_, i) => {
    const o = oTab + TABLE * i, cnt = u16(o + 10), ko = u32(o + 16), oo = u32(o + 20)
    const entries = Array.from({ length: cnt }, (_, k): [number, number] => {
      const key = u32(ko + 4 * k), ord = key >>> 16
      // ABI 1.1: each entry's whole order; 1.0: the key's
      return [oo ? v.getInt32(oo + 4 * k) : ord === KEY_LINKER ? LINKER_ORDER : ord, key & 0xffff]
    })
    return { name: name(u32(o)), address: u32(o + 4), entry: u16(o + 8), count: cnt, capacity: u16(o + 12), flags: u16(o + 14),
      entries }
  })
  const claims = Array.from({ length: nclm }, (_, i): [number, number, string] =>
    [u16(oClm + CLAIM * i), u16(oClm + CLAIM * i + 2), name(u32(oClm + CLAIM * i + 4))])
  let sites: [number, number, number, number][] = [], prelink: [number, number, number][] = []
  if (minor >= 2) {                           // ABI 1.2: the site map and the pre-link ranges
    const oMap = u32(0x4c), nmap = u16(0x50), npre = u16(0x52), oPre = u32(0x54)
    if (oMap + RANGE * nmap > b.length || oPre + RANGE * npre > b.length) throw new ModError('the build descriptor is cut short')
    sites = Array.from({ length: nmap }, (_, i): [number, number, number, number] =>
      [u32(oMap + RANGE * i), u32(oMap + RANGE * i + 4), u16(oMap + RANGE * i + 8), u16(oMap + RANGE * i + 10)])
    prelink = Array.from({ length: npre }, (_, i): [number, number, number] =>
      [u32(oPre + RANGE * i), u32(oPre + RANGE * i + 4), u16(oPre + RANGE * i + 8)])
  }
  const nsc = u16(oSto + 8)
  const scopes = Array.from({ length: nsc }, (_, i): [string, number, number, number] => {
    const o = oSto + 12 + SCOPE * i
    return [name(u32(o)), u32(o + 4), u32(o + 8), u32(o + 12)]
  })
  let ext: DescFields['ext'] = null
  const oExt = minor >= 4 ? u32(0x64) : 0       // ABI 1.4
  if (oExt) {
    const nx = u16(oExt + 12)
    if (oExt + EXT + SCOPE * nx > b.length) throw new ModError('the build descriptor is cut short')
    ext = { ram: u32(oExt), bytes: u32(oExt + 4), sectors: u32(oExt + 8),
      scopes: Array.from({ length: nx }, (_, i): [string, number, number] => {
        const o = oExt + EXT + SCOPE * i
        return [name(u32(o)), u32(o + 8), u32(o + 12)]
      }) }
  }
  const oLay = minor >= 5 ? u32(0x68) : 0       // ABI 1.5
  const layout = oLay ? decodeLayout(b, oLay, name) : undefined
  const shadow: [number, Uint8Array][] = []
  for (let i = 0, o = u32(0x58), n = o ? u32(0x5c) : 0; i < n; i++) {
    const len = u32(o + 4)
    shadow.push([u32(o), b.slice(o + 8, o + 8 + len)])
    o += 8 + len + ((4 - (len % 4)) % 4)
  }
  return { abi: [major, minor], size, crc, family: u16(0x10), device: u16(0x12), release: u32(0x14),
    deviceKey: name(u32(0x44)), os: name(u32(0x48)), modules, tables, claims,
    area: Array.from({ length: 5 }, (_, i) => u32(oArea + 4 * i)) as [number, number, number, number, number],
    storage: { trailer: [u32(oSto), u32(oSto + 4)], scopes }, sites, prelink, shadow,
    flags: minor >= 3 ? u32(0x60) : 0, ext,      // ABI 1.3, 1.4
    ...(layout ? { layout } : {}) }
}

/** The layout record at `at` (ABI 1.5), as encode takes it. desc._layout. */
function decodeLayout(b: Uint8Array, at: number, name: (off: number) => string): DescLayout {
  const v = new DataView(b.buffer, b.byteOffset), u16 = (o: number) => v.getUint16(o), u32 = (o: number) => v.getUint32(o)
  const [nf, nc, np, nm] = [u16(at), u16(at + 2), u16(at + 4), u16(at + 6)]
  let o = at + 8
  if (o + LFIELD * nf + LCODE * nc + LPOOL * np + LMACHINE * nm > b.length) throw new ModError('the build descriptor is cut short')
  const out: DescLayout = { fields: [], codes: [], pool_ids: [], machines: [] }
  const scopeOf = new Map(Object.entries(SCOPE_NUM).map(([n, x]) => [x, n]))
  for (let i = 0; i < nf; i++, o += LFIELD) {
    const scope = scopeOf.get(b[o]), kind = b[o + 2], init = u32(o + 8), more = u32(o + 12)
    if (scope === undefined || kind > KIND_COLD) throw new ModError('the build descriptor lists a field of no known scope or kind')
    out.fields.push({ mod: name(u32(o + 16)), sym: name(u32(o + 20)), scope, offset: u32(o + 4), bits: b[o + 1],
      freed: !!(b[o + 3] & 1), ...(init ? { init } : {}),
      ...(kind === KIND_ARRAY ? { count: more } : kind !== KIND_FIELD ? { bytes: more } : {}) })
  }
  for (let i = 0; i < nc; i++, o += LCODE)
    out.codes.push({ mod: name(u32(o + 4)), sym: name(u32(o + 8)), code: b[o],
      ...(b[o + 1] >= 1 && b[o + 1] <= 3 ? { kind: CODE_KINDS[b[o + 1] - 1] } : {}) })
  for (let i = 0; i < np; i++, o += LPOOL)
    out.pool_ids.push({ pool: name(u32(o + 4)), mod: name(u32(o + 8)), index: u16(o + 2), id: u16(o) })
  for (let i = 0; i < nm; i++, o += LMACHINE)
    out.machines.push({ mod: name(u32(o + 4)), index: b[o + 1], slot: b[o], knobs: b[o + 2] })
  return out
}
