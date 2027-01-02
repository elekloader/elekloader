// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Iced-Cream, irpina and the elekloader contributors.
// Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
// +Drive storage: the boot allocator's twin and /mods/.store (docs/DRIVE.md, "+Drive storage"). Ported from
// elekloader's drive_store.py (GPL-2.0-or-later): the same placements, the same .store bytes, the same notes.
//
// The Drive Loader places a +Drive mod's storage fields in the bits each scope of the flashed build leaves free
// (from the room's top down, past the build's used bits), keeps them in /mods/.store, parks a removed mod's fields
// with their bits and values, repacks a scope under a new generation when its never-used bits run out or the flashed
// build changes under it, gives lock codes from the top of the range down past the build's own (per track kind on
// the Analog Four MKII) and CCs from the pool's end. drive_store.py's docstring has the rules and the file's layout.
import { sha256 } from './bytes.ts'
import { ModError } from './elemod.ts'
import * as store from './store.ts'
import type { Build } from './drive.ts'
import { crc32 } from './zip.ts'
import { repr } from './py.ts'
import * as desc from './desc.ts'

export const MAGIC = 'DLST'
export const FORMAT = 1
export const FORMAT_KINDS = 2                   // lock codes per track kind (the Analog Four MKII)
export const FORMAT_KNOBS = 3                   // format 2 and the +Drive mods' knob ids
export const FORMAT_ONE_KNOBS = 4               // format 1 and the +Drive mods' knob ids (the Rytm)
export const FORMAT_EXT = 5                     // format 4 with the extension scopes (core-ar2 0.28)
export const FORMAT_EXT_KINDS = 7               // format 3 with the extension scopes (core-a4mk2 0.16)
const XSCOPES = store.XSCOPES as readonly string[]
const ALL_SCOPES = [...store.SCOPES, ...store.XSCOPES] as string[]
export const EXT_ROOM = (store.EXT_SECTORS - 1) * store.EXT_PAYLOAD * 8   // an extension scope's room in bits
export const FORMAT_COLD = 6                    // format 5 with the cold scopes (core-ar2 0.29)
export const FORMAT_COLD_KINDS = 8              // format 7 with the cold scopes (core-a4mk2 0.15)
const CSCOPES = store.CSCOPES as readonly string[]
// a cold scope's room in bits: the project's or a global slot's part of a cold area (store.py's 'cold' room)
export const COLD_ROOM: Record<string, number> = { cproject: 1000 * store.COLD_PAYLOAD * 8, cglobal: 64 * store.COLD_PAYLOAD * 8 }
const FAR = [...XSCOPES, ...CSCOPES]            // the scopes outside the item's bytes: extension, then cold
export const MAX_KNOB_RUNS = 512   // knob runs, and again freed runs, a .store keeps (dstore.h)
export const FLAG_POOLS = 1                     // the header's flags bit 0: the +Drive mods' pool ids after the knob runs
export const MAX_POOL_IDS = 512    // pool ids, and again freed ones, a .store keeps (dstore.h)
export const FLAG_MACHINES = 2                  // the header's flags bit 1: the +Drive mods' machine slots
export const MAX_LISTED = 1024     // the fields, and the codes, a layout record lists (dstore.h)
export const MAX_MACHINES = 64     // machine slots, and again freed ones, a .store keeps (dstore.h)
const KINDS = ['synth', 'fx', 'cv']             // format 2's kind numbers 1..3
const HEAD = 0x28
const SCOPE_REC = 8
const MAX_IDS = 15                              // the last 15 live IDs before this one
const MAX_ANCESTORS = 15
const KEEP_OWN = 7                              // carry: the lockfile's earlier IDs kept before .store's
const MAX_INITS = 63
const MAX_BITS = 32
const ID_HASH = 'ELKDRIVE'                      // the layout ID's hash starts with these bytes
const NAME_MAX = 255                            // a mod id or a symbol, in bytes
const SCOPES = store.SCOPES as readonly string[]
const SCOPE_NUM: Record<string, number> = Object.fromEntries(ALL_SCOPES.map((s, i) => [s, i + 1]))
SCOPE_NUM.cproject = 14                          // core-ar2 0.29's cold scopes (store.ts's numbers)
SCOPE_NUM.cglobal = 15
const SCOPE_OF: Record<number, string> = Object.fromEntries(Object.entries(SCOPE_NUM).map(([s, n]) => [n, s]))
export const TABLES = [store.CODES_TABLE, store.CCS_TABLE, store.INITS_TABLE, store.HANDLES_TABLE, store.FIELDS_TABLE]

const utf8 = new TextEncoder()
const utf8d = new TextDecoder('utf-8', { fatal: true })
const ub = (s: string) => utf8.encode(s)
function cmpBytes(a: Uint8Array, b: Uint8Array): number {
  const n = Math.min(a.length, b.length)
  for (let i = 0; i < n; i++) if (a[i] !== b[i]) return a[i] - b[i]
  return a.length - b.length
}
const cmpStr = (a: string, b: string) => cmpBytes(ub(a), ub(b))
const cmpKey = (a: [string, string], b: [string, string]) => cmpStr(a[0], b[0]) || cmpStr(a[1], b[1])
const K = (mod: string, sym: string) => mod + '\0' + sym
const unK = (k: string): [string, string] => k.split('\0') as [string, string]
const hex8 = (v: number) => '0x' + (v >>> 0).toString(16).padStart(8, '0')
const be = (v: number) => { const b = new Uint8Array(4); new DataView(b.buffer).setUint32(0, v >>> 0); return b }
const toHex = (b: Uint8Array) => Array.from(b, x => x.toString(16).padStart(2, '0')).join('')
const bump = (g: number) => (g >= 255 ? 1 : g + 1)

export type Field = { mod: string; sym: string; scope: string; offset: number; bits: number; init?: number
  count?: number; bytes?: number         // core-ar2 0.28: an array's elements, a blob's bytes
  key?: string                           // a keyed field's key (KEYS)
  home?: boolean }                       // on a place the flashed build keeps for it: not in .store
type NewField = { mod: string; sym: string; scope: string | null; offset: number | null; bits: number; init?: number
  count?: number; bytes?: number; key?: string; home?: boolean }
export type Ext = { used: Record<string, number>; gen: Record<string, number>; ram: number; bytes: number; sectors: number }
export type Cold = { used: Record<string, number>; gen: Record<string, number> }   // core-ar2 0.29
type WantF = { scope: string; bits: number; init: number; count?: number; bytes?: number; key?: string; mode: store.Where; far: string; pin?: number }
export type Code = { mod: string; sym: string; code: number; kind?: string }
export type Cc = { mod: string; sym: string; cc: number }
/** listed: the bits from low up the build listed for named fields when the state was written (Base.namedBits). */
export type ScopeState = { fgen: number; gen: number; low: number; listed?: number }
export type State = {
  flashed_id: number; id: number; ids: number[]; scopes: Record<string, ScopeState>
  next_code: number | Record<string, number>
  fields: Field[]; parked: Field[]; codes: Code[]; freed_codes: Code[]; ccs: Cc[]; freed_ccs: Cc[]
  knobs?: store.Knob[]; freed_knobs?: store.Knob[]; next_knob?: number   // formats 3 and 4: the +Drive mods' knob runs
  pool_ids?: store.PoolId[]; freed_pool_ids?: store.PoolId[]             // flags bit 0: the +Drive mods' pool ids
  machines?: store.Machine[]; freed_machines?: store.Machine[]           // flags bit 1: the +Drive mods' machine slots
}

// ---- what the flashed build gives ----------------------------------------------------------------------------

/** The flashed build, as the boot allocator sees it. drive_store.Base. */
export class Base {
  device: string
  scopes: Record<string, [number, number, number]>
  flashedId: number | null
  ancestors: number[]
  codes: [number, number][] | null
  ccs: [number, number][] | null
  inits: number
  ncodes: number
  room: Record<string, number | null>
  firstCode: number
  lastCode: number
  pool: number[]
  fxTaken: number[]
  liveDst: boolean
  core: string
  kinds: string[]
  ext: Ext | null                               // core-ar2 0.28: the descriptor's extension record
  nfields: number                               // core_ext_fields' flashed entries
  cold: Cold | null                             // core-ar2 0.29: the descriptor's cold rows
  keeps: Set<string>                            // the keyed scopes the core keeps for loaded mods too (KEEP_SYMS)
  flashedKeys: Record<string, number> | null    // flashed core_ext_fields entries of each key; null where not known
  /** the flashed modules' storage requests (their '?mod:sym' exports): a +Drive mod's "on_request" field they name is
   *  placed as if a +Drive mod asked for it */
  requests: [string, string][]
  /** what the build's lockfile keeps, from the descriptor's layout record (ABI 1.5): a +Drive field takes the place
   *  the lockfile kept for it, and the bits between the listed fields are free. null without: all below the used
   *  mark is taken */
  layout: desc.DescLayout | null

  constructor(device: string, scopes: Record<string, [number, number, number]>, flashedId: number | null,
    ancestors: number[] = [], codes: [number, number][] | null = [], ccs: [number, number][] | null = [], inits = 0,
    room: Record<string, number | null> | null = null, ncodes = 0, liveDst = false, core = 'core',
    ext: Ext | null = null, nfields = 0, cold: Cold | null = null, keeps: Iterable<string> = [],
    flashedKeys: Record<string, number> | null = null, requests: Iterable<[string, string]> = [],
    layout: desc.DescLayout | null = null) {
    this.device = device
    this.layout = layout
    this.requests = [...requests].map(([a, b]) => [a, b] as [string, string])
    this.keeps = new Set(ext === null ? [] : keeps)
    this.flashedKeys = flashedKeys === null ? null : { ...flashedKeys }
    this.ext = ext === null ? null : { used: { ...ext.used }, gen: { ...ext.gen }, ram: ext.ram ?? 0, bytes: ext.bytes ?? 0,
      sectors: ext.sectors ?? store.EXT_SECTORS }
    this.nfields = nfields
    this.cold = cold === null || ext === null ? null : { used: { ...cold.used }, gen: { ...cold.gen } }
    this.liveDst = liveDst; this.core = core
    this.scopes = Object.fromEntries(SCOPES.map(s => [s, [...scopes[s]] as [number, number, number]]))
    this.flashedId = flashedId
    this.ancestors = [...ancestors]
    this.codes = codes === null ? null : codes.map(c => [c[0], c[1]] as [number, number])
    this.ccs = ccs === null ? null : ccs.map(c => [c[0], c[1]] as [number, number])
    this.inits = inits
    this.ncodes = this.codes !== null ? this.codes.length : ncodes
    this.room = room !== null ? { ...room } : Object.fromEntries(TABLES.map(t => [t, 256]))
    ;[this.firstCode, this.lastCode] = store.codeRange(device)
    ;[this.pool, this.fxTaken] = store.ccPool(device)
    this.kinds = store.kinds(device)              // [] where one range serves every track
  }

  /** [room, used, generation] of a scope, an extension scope's from the extension record. drive_store.Base.info. */
  info(s: string): [number, number, number] {
    if (XSCOPES.includes(s)) return [EXT_ROOM, this.ext!.used[s], this.ext!.gen[s]]
    if (CSCOPES.includes(s)) return [COLD_ROOM[s], this.cold!.used[s], this.cold!.gen[s]]
    return this.scopes[s]
  }

  /** The spans of an item scope the flashed build's listed fields take, live and freed, sorted; without a layout
   *  record, everything below the used mark. drive_store.Base.listed. */
  listed(s: string): [number, number][] {
    if (this.layout === null) return this.scopes[s][1] ? [[0, this.scopes[s][1]]] : []
    return spans(this.layout.fields.filter(f => f.scope === s))
  }

  /** The bits of an item scope no flashed field takes. */
  freeBits(s: string): number {
    const room = this.scopes[s][0]
    return room - this.listed(s).reduce((n, [a, b]) => n + Math.max(0, Math.min(b, room) - a), 0)
  }

  /** How many bits of an item scope from low up the build lists for named fields. drive_store.Base.named_bits. */
  namedBits(s: string, low: number): number {
    return namedFrom(this.layout!.fields.filter(f => f.scope === s), low)
  }

  /** The scopes outside the items' bytes this build keeps: the extension's, then the cold ones. */
  farScopes(): string[] { return [...(this.ext !== null ? XSCOPES : []), ...(this.cold !== null ? CSCOPES : [])] }

  allScopes(): string[] { return [...SCOPES, ...this.farScopes()] }

  codeSet(): Set<number> { return new Set((this.codes ?? []).map(([, c]) => c & 0xff)) }

  /** A flashed core_lock_codes entry's kind (core-a4mk2's lock.c kind_of_entry), null without kinds. */
  entryKind(d: number, c: number): string | null {
    if (!this.kinds.length) return null
    return d >>> 28 === 1 || d >>> 28 === 7 ? 'synth' : (c & store.CV_FLAG) !== 0 ? 'cv' : 'fx'
  }

  /** The flashed build's codes of a kind. */
  kindCodes(kind: string): Set<number> {
    return new Set((this.codes ?? []).filter(([d, c]) => this.entryKind(d, c) === kind).map(([, c]) => c & 0xff))
  }

  /** How many entries of core_lock_codes the flashed build has of a kind. */
  kindCount(kind: string): number {
    if (!this.kinds.length) return this.ncodes
    return (this.codes ?? []).filter(([d, c]) => this.entryKind(d, c) === kind).length
  }
  ccSet(): Set<number> { return new Set((this.ccs ?? []).map(([, c]) => c)) }

  /** Does the build place the core's LFO destination field for this scope? */
  lfoDst(scope: string): boolean {
    const n = SCOPE_NUM[scope]
    return (this.codes ?? []).some(([d, c]) => (c & store.LFO_FLAG) !== 0 && d >>> 28 === n)
  }

  /** The core's LFO destination fields the +Drive places for these declarations and LFO destinations: for each
   *  scope with an "lfo" field, where the core keeps the field live and the flashed build does not place it.
   *  drive_store.Base.dst_fields. */
  dstFields(decls: [string, string, string, number][], lfos: Set<string>): [string, string, string, number][] {
    if (!this.liveDst) return []
    const scopeOf = new Map(decls.map(d => [K(d[0], d[1]), d[2]]))
    const out: [string, string, string, number][] = []
    for (const [sym, scope, bits] of [[store.LOCK_DST, 'sound', store.lockDstBits(this.device)],
      [store.FX_LOCK_DST, 'kit', store.fxLockDstBits(this.device)]] as const)
      if (bits && !this.lfoDst(scope) && [...lfos].some(k => scopeOf.get(k) === scope)) out.push([this.core, sym, scope, bits])
    return out
  }

  /** A drive.Build (the descriptor alone, on this side) -> Base: its codes, CCs and layout ID are known only
   *  where the tables are empty. drive_store.Base.from_build. */
  static fromBuild(build: Build): Base {
    const d = build.d
    const sc: Record<string, [number, number, number]> = {}
    for (const [n, r, u, g] of d.storage.scopes) sc[n] = [r, u, g]
    if (Object.keys(sc).length !== SCOPES.length || !SCOPES.every(s => s in sc))
      throw new ModError('the build keeps no mod storage: its core has no __store_gen')
    const tab = (name: string) => { const i = build.table.get(name); return i === undefined ? undefined : build.tables[i] }
    const entries = (name: string): null | [] => { const t = tab(name); return t === undefined ? null : t.count === 0 ? [] : null }
    const room: Record<string, number | null> = {}
    for (const name of TABLES) { const t = tab(name); room[name] = t === undefined ? null : t.capacity - t.count }
    const inits = tab(store.INITS_TABLE)?.count ?? 0
    const ct = tab(store.CODES_TABLE)
    const codes = entries(store.CODES_TABLE), ccs = entries(store.CCS_TABLE)
    const x = d.ext
    const xr = x ? x.scopes.filter(([n]) => XSCOPES.includes(n)) : []
    const ext: Ext | null = !x ? null : { used: Object.fromEntries(xr.map(([n, u]) => [n, u])),
      gen: Object.fromEntries(xr.map(([n, , g]) => [n, g])), ram: x.ram, bytes: x.bytes, sectors: x.sectors }
    // core-ar2 0.29: the record's cold rows (drive.ts's Build drops them without core_ext_cold)
    const cr = x ? x.scopes.filter(([n]) => CSCOPES.includes(n)) : []
    const cold: Cold | null = cr.length !== CSCOPES.length ? null : { used: Object.fromEntries(cr.map(([n, u]) => [n, u])),
      gen: Object.fromEntries(cr.map(([n, , g]) => [n, g])) }
    const ex = new Set(build.modules.flatMap(m => m.exports.map(([nm]) => nm)))
    const fe = entries(store.FIELDS_TABLE)
    return new Base(build.deviceKey, sc, null, [], codes === null && ct === undefined ? [] : codes,
      ccs === null && tab(store.CCS_TABLE) === undefined ? [] : ccs, inits, room, ct?.count ?? 0,
      ex.has(LFO_DSTS), build.modules[0]?.name ?? 'core',
      ext, tab(store.FIELDS_TABLE)?.count ?? 0, cold, KEYS.filter(k => (KEEP_SYMS[k] ?? []).some(x => ex.has(x))),
      fe === null ? null : Object.fromEntries(KEYS.map(k => [k, 0])),
      [...ex].filter(x => x.startsWith(desc.REQUEST) && x.includes(':')).map(x => {
        const i = x.indexOf(':')
        return [x.slice(desc.REQUEST.length, i), x.slice(i + 1)] as [string, string]
      }), build.layout)
  }
}

// ---- the chosen mods -----------------------------------------------------------------------------------------

/** The storage the chosen +Drive mods declare, in id order (UTF-8 bytes). drive_store.Want. */
export class Want {
  mods: string[] = []
  decls: [string, string, string, number][] = []
  locks = new Set<string>(); ccs = new Set<string>(); lfos = new Set<string>(); rough = new Set<string>()
  routes = new Set<string>(); handles = new Set<string>(); cvs = new Set<string>()
  inits = new Map<string, number>()
  inline = new Map<string, store.Where>(); counts = new Map<string, number>(); blobs = new Map<string, number>()
  cold = new Set<string>()                      // core-ar2 0.29: the cold blobs ("cold": true)
  keys = new Map<string, string>()              // the keyed fields: 'scene', 'perf', 'sample' or 'step'
  pins = new Map<string, number>()              // the fields with an "offset": their first bit
  flashedRequests: [string, string][] = []      // the flashed build's storage requests (Base.requests)
  onRequest = new Set<string>()                 // the "on_request" fields
  asks = new Map<string, Set<string>>()         // each mod's requests

  /** mods: mod documents ("id", "storage" and "storage_requests"), any order; requests: the flashed build's storage
   *  requests (Base.requests). An "on_request" field no mod of the set and no flashed module asks for is left out, as
   *  if not declared (so a placed one parks). */
  constructor(mods: Record<string, any>[] = [], requests: Iterable<[string, string]> = []) {
    const sorted = [...mods].sort((a, b) => cmpStr(a.id, b.id))
    this.mods = sorted.map(m => m.id)
    this.flashedRequests = [...requests].map(([a, b]) => [a, b] as [string, string])
    for (let m of sorted) {
      const mid = m.id as string
      // sample, scene, perf and step fields, as the arrays and blobs the flashed linker lays them out as
      const [m1, smp] = store.expandSamples(m)
      const [m2, per] = store.expandScenes(m1)
      for (const s of smp) this.keys.set(K(mid, s), 'sample')
      for (const [s, v] of per) this.keys.set(K(mid, s), v)
      m = m2
      for (const sym of store.parseCold(m)) this.cold.add(K(mid, sym))
      for (const [sym, scope, bits] of store.parseDecls(m)) this.decls.push([mid, sym, scope, bits])
      for (const s of store.parseLocks(m)) this.locks.add(K(mid, s))
      for (const s of store.parseCcs(m)) this.ccs.add(K(mid, s))
      for (const s of store.parseLfos(m)) this.lfos.add(K(mid, s))
      for (const s of store.parseRough(m)) this.rough.add(K(mid, s))
      for (const s of store.parseRoutes(m)) this.routes.add(K(mid, s))
      for (const s of store.parseHandles(m)) this.handles.add(K(mid, s))
      for (const [s, v] of store.parseInits(m)) this.inits.set(K(mid, s), v)
      for (const s of store.parseCvs(m)) this.cvs.add(K(mid, s))
      for (const [s, v] of store.parseOffsets(m)) this.pins.set(K(mid, s), v)
      for (const [s, v] of store.parseInline(m)) this.inline.set(K(mid, s), v)
      for (const [s, v] of store.parseCounts(m)) this.counts.set(K(mid, s), v)
      for (const [s, v] of store.parseBlobs(m)) this.blobs.set(K(mid, s), v)
      for (const s of store.parseOnRequest(m)) this.onRequest.add(K(mid, s))
      this.asks.set(mid, new Set(store.parseRequests(m).map(([a, b]) => K(a, b))))
    }
    this.dropUnrequested()
  }

  /** Leave out the "on_request" fields of this set that nothing asks for (store.unrequested). */
  dropUnrequested(): void {
    const asked = new Set(this.flashedRequests.map(([a, b]) => K(a, b)))
    for (const v of this.asks.values()) for (const k of v) asked.add(k)
    const off = new Set([...this.onRequest].filter(k => !asked.has(k)))
    if (!off.size) return
    const on = (k: string) => !off.has(k)
    this.decls = this.decls.filter(d => on(K(d[0], d[1])))
    for (const name of ['locks', 'ccs', 'lfos', 'rough', 'routes', 'handles', 'cvs', 'cold'] as const)
      this[name] = new Set([...this[name]].filter(on))
    for (const name of ['inits', 'inline', 'counts', 'blobs', 'keys', 'pins'] as const)
      (this as any)[name] = new Map([...(this as any)[name]].filter(([k]: [string]) => on(k)))
    for (const k of off) this.onRequest.delete(k)
  }

  /** The same declarations, of the given mods only. */
  of(mods: string[]): Want {
    const w = new Want([], this.flashedRequests), keep = new Set(mods)
    const mine = (k: string) => keep.has(unK(k)[0])
    w.mods = this.mods.filter(m => keep.has(m))
    w.onRequest = new Set([...this.onRequest].filter(mine))
    w.asks = new Map([...this.asks].filter(([m]) => keep.has(m)).map(([m, v]) => [m, new Set(v)]))
    w.decls = this.decls.filter(d => keep.has(d[0]))
    for (const name of ['locks', 'ccs', 'lfos', 'rough', 'routes', 'handles', 'cvs', 'cold'] as const)
      w[name] = new Set([...this[name]].filter(mine))
    w.inits = new Map([...this.inits].filter(([k]) => mine(k)))
    w.inline = new Map([...this.inline].filter(([k]) => mine(k)))
    w.counts = new Map([...this.counts].filter(([k]) => mine(k)))
    w.blobs = new Map([...this.blobs].filter(([k]) => mine(k)))
    w.keys = new Map([...this.keys].filter(([k]) => mine(k)))
    w.pins = new Map([...this.pins].filter(([k]) => mine(k)))
    w.dropUnrequested()                         // a requester left out takes its requests with it
    return w
  }

  /** Where a field may go: true inline, false its extension record, PREFER either. drive_store.Want.mode. */
  mode(k: string, ext = true): store.Where {
    if (!ext) return true
    if (this.counts.has(k) || this.blobs.has(k)) return false
    const v = this.inline.get(k) ?? store.PREFER
    return typeof v === 'boolean' ? v : store.PREFER
  }

  /** The scope a field goes to outside its item's bytes: a cold blob's cold scope, any other's extension scope. */
  far(k: string, scope: string): string { return (this.cold.has(k) ? 'c' : 'x') + scope }

  /** A field without scope or offset. drive_store.Want.shape. */
  shape(k: string, bits: number): { bits: number; count?: number; bytes?: number; key?: string } {
    const f: { bits: number; count?: number; bytes?: number; key?: string } = { bits }
    if (this.counts.has(k)) f.count = this.counts.get(k)
    if (this.blobs.has(k)) f.bytes = this.blobs.get(k)
    if (this.keys.has(k)) f.key = this.keys.get(k)
    return f
  }

  /** A lockable field's track kind ('synth', 'fx' or 'cv'), on a device with kinds. */
  kind(k: string): string {
    const scope = this.decls.find(d => K(d[0], d[1]) === k)![2]
    return scope === 'sound' ? 'synth' : this.cvs.has(k) ? 'cv' : 'fx'
  }
}

function noCv(base: Base, want: Want) {
  if (want.cvs.size && !base.kinds.includes('cv')) {
    const [mid, s] = unK([...want.cvs].sort((a, b) => cmpKey(unK(a), unK(b)))[0])
    throw new ModError(`${mid}: storage field '${s}': +Drive storage has no CV track`)
  }
  if (base.ext === null && (want.counts.size || want.blobs.size)) {
    const [mid, s] = unK([...want.counts.keys(), ...want.blobs.keys()].sort((a, b) => cmpKey(unK(a), unK(b)))[0])
    throw new ModError(`${mid}: storage field '${s}': an array or a byte blob needs extension storage, which the flashed build keeps none of (core-ar2 0.28)`)
  }
  if (base.cold === null && want.cold.size) {
    const [mid, s] = unK([...want.cold].sort((a, b) => cmpKey(unK(a), unK(b)))[0])
    throw new ModError(`${mid}: storage field '${s}': a cold blob ("cold": true) needs cold storage, which the flashed build keeps none of (core-ar2 0.29)`)
  }
}

/** A keyed field the flashed core keeps none of (allocate's message; fit refuses its mod instead).
 * drive_store._no_key. */
function noKey(base: Base, want: Want) {
  for (const [k, key] of [...want.keys].sort((a, b) => cmpKey(unK(a[0]), unK(b[0])))) {
    if (base.keeps.has(key)) continue
    const [mid, s] = unK(k)
    throw new ModError(`${mid}: storage field ${repr(s)}: a ${key}-scope field ("scope": "${key}") needs a flashed core that keeps them for loaded mods (${KEEP_SYMS[key].join(' or ')}), which this build's does not`)
  }
}


/** want with the core's sample identities when a chosen mod has a sample-scope field and the flashed build places
 *  none. drive_store._with_core. */
function withCore(base: Base, want: Want): Want {
  if (![...want.keys.values()].includes('sample') || base.ext === null || (base.flashedKeys?.sample ?? 0)) return want
  const w = want.of(want.mods), k = K(base.core, store.SAMPLE_IDS)
  w.decls = [...w.decls, [base.core, store.SAMPLE_IDS, 'project', 8]]
  w.blobs = new Map([...w.blobs, [k, store.SAMPLE_IDS_BYTES]])
  w.inline = new Map([...w.inline, [k, false]])
  return w
}

// ---- where each field goes (core-ar2 0.28) -------------------------------------------------------------------

const X = (s: string) => 'x' + s
const keyOf = (f: { mod: string; sym: string }) => K(f.mod, f.sym)
const byKey = (a: { mod: string; sym: string }, b: { mod: string; sym: string }) => cmpKey([a.mod, a.sym], [b.mod, b.sym])
const bySpan = (a: [number, number], b: [number, number]) => a[0] - b[0] || a[1] - b[1]
const spans = (fs: Field[]): [number, number][] =>
  fs.map(f => [f.offset, f.offset + store.span(f)] as [number, number]).sort(bySpan)
/** How many bits from low up the named ones of fs take. */
const namedFrom = (fs: Field[], low: number) => spans(fs.filter(f => f.mod !== ''))
  .reduce((n, [a, b]) => n + (b > low ? b - Math.max(a, low) : 0), 0)
/** What a field is and where it is. drive_store._fkey. */
const fkey = (f: Field) => [f.mod, f.sym, f.scope, f.offset, f.bits, f.init ?? 0, f.count ?? 0, f.bytes ?? 0].join('\0')
const ckey = (c: Code) => [c.kind ?? '', c.code, c.mod, c.sym].join('\0')
const overlap = (sp: [number, number][]) => sp.some((q, i) => i > 0 && q[0] < sp[i - 1][1])

/** Does a placed field need a core_ext_fields entry? drive_store._wide. */
function isWide(f: { scope: string | null; offset: number | null; count?: number; bytes?: number }): boolean {
  return CSCOPES.includes(f.scope!) || XSCOPES.includes(f.scope!) && (f.offset! >= store.WIDE || !!f.count || !!f.bytes)
}

/** Place fields of an extension scope above the flashed build's used bits and the low mark low (bits any field
 * holds or held: a forgotten field's stay unused until a repack), clear of held: first the pinned ones at
 * their offsets, then the others in order. -> the end bit, or null where a pinned field's bits are taken.
 * drive_store._xpack. */
function xpack(base: Base, xs: string, fs: NewField[], held: Field[] = [], pins: Map<string, number> = new Map(),
  room: number = base.info(xs)[0], low = 0): number | null {
  const used = base.info(xs)[1]
  const taken: [number, number][] = [[0, Math.max(used, low)], ...spans(held)]
  let end = Math.max(used, ...taken.map(([, b]) => b))
  for (const f of [...fs.filter(f => pins.has(keyOf(f))), ...fs.filter(f => !pins.has(keyOf(f)))]) {
    let at: number | null
    if (pins.has(keyOf(f))) {
      at = pins.get(keyOf(f))!
      const e = at + store.span(f)
      if (e > room || taken.some(([a, b]) => a < e && at! < b)) return null
    } else at = store.fitField(taken, f, room, store.pageOf(xs))
    if (at === null)
      throw new ModError(`the +Drive mods need more ${xs} storage than a project's ${CSCOPES.includes(xs) ? 'cold area' : 'extension'} has`)
    f.offset = at
    taken.push([at, at + store.span(f)])
    end = Math.max(end, at + store.span(f))
  }
  return end
}

/** The extension a set of extension scopes' end bits needs. drive_store.ext_geo. */
export function extGeo(base: Base, ends: Record<string, number>): store.ExtGeometry | null {
  const lock = { generation: { ...base.ext!.gen },
    next: Object.fromEntries(XSCOPES.map(xs => [xs, Math.max(ends[xs] ?? 0, base.ext!.used[xs])])) }
  return store.extGeometry(lock, base.device, false)
}

/** The scope of a field with an "offset": its scope "inline": true, its far scope "inline": false, and "prefer" its
 * scope where its bits lie in what the flashed build leaves of the item's, else its far scope.
 * drive_store._pinned_scope. */
function pinnedScope(base: Base, w: Want, d: [string, string, string, number]): string {
  const k = K(d[0], d[1]), scope = d[2], m = w.mode(k, base.ext !== null)
  if (m === true) return scope
  if (m === false) return w.far(k, scope)
  const lo = w.pins.get(k)!, hi = lo + d[3]
  return hi <= base.scopes[scope][0] && !base.listed(scope).some(([a, b]) => a < hi && lo < b) ? scope : w.far(k, scope)
}

/** The first field with an "offset" whose bits are not all there for it. -> [its key, the bits that clash], or null.
 * drive_store._pin_clash. */
function pinClash(base: Base, w: Want, homes: Map<string, Field>): [string, number] | null {
  const taken: Record<string, [number, number][]> = {}
  for (const d of w.decls) {
    const k = K(d[0], d[1])
    if (!w.pins.has(k) || homes.has(k)) continue
    const s = pinnedScope(base, w, d), f = w.shape(k, d[3])
    const [room, used] = base.info(s)
    const lo = w.pins.get(k)!, n = store.span(f), hi = lo + n
    const under = SCOPES.includes(s) ? base.listed(s).reduce((t, [a, b]) => t + Math.max(0, Math.min(hi, b) - Math.max(lo, a)), 0)
      : Math.max(0, used - lo)
    let bad = Math.min(n, under + Math.max(0, hi - room))
    const page = f.bytes ? null : store.pageOf(s)
    if (bad || !page) { /* as it is */ }
    else if (n <= page && Math.floor(lo / page) !== Math.floor((hi - 1) / page)) bad = hi - Math.floor((hi - 1) / page) * page
    else if (n > page && lo % page) bad = page - lo % page
    if (!bad) bad = (taken[s] ?? []).reduce((t, [a, b]) => t + Math.max(0, Math.min(hi, b) - Math.max(lo, a)), 0)
    if (bad) return [k, bad]
    ;(taken[s] ??= []).push([lo, hi])
  }
  return null
}

/** A scope's inline fields around pinned ones, from top down: pinned [offset, bits] stay; each of musts, then each
 * of prefs, at the highest bits below top clear of those placed, a pref only at or above used. -> [musts' offsets,
 * prefs' offsets (null: no room), the lowest bit]. listed: the flashed build's spans (Base.listed with a layout
 * record), which stay clear too and don't count in the lowest bit. drive_store._top_place. */
function topPlace(top: number, used: number, pinned: [number, number][], musts: number[], prefs: number[],
  listed: [number, number][] = []): [number[], (number | null)[], number] {
  const ours: [number, number][] = pinned.map(([a, n]) => [a, a + n])
  const taken = [...listed, ...ours]
  const fit = (n: number) => {
    let at = top - n
    for (;;) {
      const hit = taken.filter(([a, b]) => at < b && a < at + n).map(([a]) => a)
      if (!hit.length) return at
      at = Math.min(...hit) - n
    }
  }
  const mo: number[] = [], po: (number | null)[] = []
  for (const n of musts) { const at = fit(n); mo.push(at); taken.push([at, at + n]); ours.push([at, at + n]) }
  for (const n of prefs) {
    const at = fit(n)
    po.push(at >= used ? at : null)
    if (at >= used) { taken.push([at, at + n]); ours.push([at, at + n]) }
  }
  return [mo, po, Math.min(top, ...ours.map(([a]) => a))]
}

/** Where an item scope's +Drive fields start and what they go around: [the used mark, no spans], or with a layout
 * record [0, the listed spans]. drive_store._around. */
const around_ = (base: Base, s: string): [number, [number, number][]] =>
  base.layout === null ? [base.scopes[s][1], []] : [0, base.listed(s)]

/** The fields of w the flashed build's lockfile keeps a place for: a freed field of the same mod, name and shape, where
 * the field may go; of several, the newest. -> key -> the listed field. drive_store._homes. */
function homesOf(base: Base, w: Want): Map<string, Field> {
  const out = new Map<string, Field>()
  if (base.layout === null) return out
  const freed = new Map<string, Field[]>()
  for (const f of base.layout.fields)
    if (f.freed && f.mod !== '') {
      if (!freed.has(keyOf(f))) freed.set(keyOf(f), [])
      freed.get(keyOf(f))!.push(f)
    }
  const dst = base.dstFields(w.decls, w.lfos), dstK = new Set(dst.map(d => d.join('\0')))
  for (const d of [...w.decls, ...dst]) {
    const [mid, sym, scope, bits] = d, k = K(mid, sym)
    const mode = dstK.has(d.join('\0')) ? true : w.mode(k, base.ext !== null)
    for (const f of freed.get(k) ?? []) {
      if (store.baseScope(f.scope) !== scope || f.bits !== bits || (f.init ?? 0) !== (w.inits.get(k) ?? 0)
        || (f.count ?? 0) !== (w.counts.get(k) ?? 0) || (f.bytes ?? 0) !== (w.blobs.get(k) ?? 0)
        || !base.allScopes().includes(f.scope) || CSCOPES.includes(f.scope) !== w.cold.has(k)
        || (w.pins.has(k) && w.pins.get(k) !== f.offset)
        || (mode !== store.PREFER && mode !== SCOPES.includes(f.scope))) continue
      out.set(k, f)
    }
  }
  return out
}

/** Each field's scope in a fresh placement of w; low gets the lowest bit of a scope with pinned fields.
 * drive_store._fresh_scopes. */
function freshScopes(base: Base, w: Want, low: Record<string, number> | null = null): Map<string, string> {
  const ext = base.ext !== null, out = new Map<string, string>(), free: Record<string, number> = {}
  const homes = homesOf(base, w)                // on places the flashed build keeps: the others go around them
  const decls = w.decls.filter(d => !homes.has(K(d[0], d[1])))
  const extra = base.dstFields(w.decls, w.lfos).filter(d => !homes.has(K(d[0], d[1])))
  const by = [...decls].sort((a, b) => cmpKey([a[0], a[1]], [b[0], b[1]]))
  const pinned = new Map(decls.filter(d => w.pins.has(K(d[0], d[1]))).map(d => [K(d[0], d[1]), pinnedScope(base, w, d)]))
  const around = new Map<string, boolean>()
  for (const s of SCOPES) {
    const [room, used] = base.scopes[s]
    free[s] = room - used - extra.filter(d => d[2] === s).reduce((n, d) => n + d[3], 0)
      - decls.filter(d => d[2] === s && w.mode(K(d[0], d[1]), ext) === true).reduce((n, d) => n + d[3], 0)
    if ([...pinned.values()].includes(s) || base.layout !== null) {
      const musts = [...decls.filter(d => d[2] === s && !pinned.has(K(d[0], d[1])) && w.mode(K(d[0], d[1]), ext) === true),
        ...extra.filter(d => d[2] === s)].sort((a, b) => cmpKey([a[0], a[1]], [b[0], b[1]]))
      const prefs = by.filter(d => d[2] === s && !pinned.has(K(d[0], d[1])) && w.mode(K(d[0], d[1]), ext) === store.PREFER)
      const [floor, listed] = around_(base, s)
      const [, po, lo] = topPlace(room, floor, decls.filter(d => pinned.get(K(d[0], d[1])) === s)
        .map(d => [w.pins.get(K(d[0], d[1]))!, d[3]] as [number, number]), musts.map(d => d[3]), prefs.map(d => d[3]), listed)
      prefs.forEach((d, i) => around.set(K(d[0], d[1]), po[i] !== null))
      if (low) low[s] = lo
    }
  }
  for (const [mid, sym, scope, bits] of by) {
    const k = K(mid, sym), m = w.mode(k, ext)
    if (pinned.has(k)) out.set(k, pinned.get(k)!)
    else if (m === true) out.set(k, scope)
    else if (m === false) out.set(k, w.far(k, scope))
    else if (around.has(k)) out.set(k, around.get(k) ? scope : X(scope))
    else if (bits <= free[scope]) { out.set(k, scope); free[scope] -= bits }
    else out.set(k, X(scope))
  }
  for (const [k, f] of homes) out.set(k, f.scope)
  return out
}

/** [sectors a fresh placement of w's extension fields needs, core_ext_fields entries they take].
 * drive_store._ext_need. */
function extNeed(base: Base, w: Want): [number, number] {
  if (base.ext === null) return [0, 0]
  const sc = freshScopes(base, w), homes = homesOf(base, w)
  const fs: Record<string, NewField[]> = Object.fromEntries(XSCOPES.map(xs => [xs, []]))
  for (const [mid, sym, , bits] of [...w.decls].sort((a, b) => cmpKey([a[0], a[1]], [b[0], b[1]]))) {
    const xs = sc.get(K(mid, sym))!
    if (XSCOPES.includes(xs) && !homes.has(K(mid, sym))) fs[xs].push({ ...w.shape(K(mid, sym), bits), mod: mid, sym, scope: xs, offset: null })
  }
  const fixed = [...sc.values()].filter(v => CSCOPES.includes(v)).length   // core-ar2 0.29: a cold blob's entry
    + [...homes.values()].filter(f => XSCOPES.includes(f.scope) && isWide(f)).length
  const wide0 = XSCOPES.reduce((n, xs) => n + fs[xs].filter(f => f.count || f.bytes).length, 0) + fixed
  let ends: Record<string, number>
  try {
    ends = Object.fromEntries(XSCOPES.map(xs => [xs, xpack(base, xs, fs[xs], [], w.pins)!]))
  } catch (e) {
    if (e instanceof ModError) return [base.ext.sectors + 1, wide0]
    throw e
  }
  const g = extGeo(base, ends)
  return [g ? g.sectors : 0, XSCOPES.reduce((n, xs) => n + fs[xs].filter(f => isWide(f)).length, 0) + fixed]
}

// ---- the room ------------------------------------------------------------------------------------------------

/** core-ar2 0.14: the core's LFO destinations' fields, live (sound, kit). */
export const LFO_DSTS = 'core_lfo_dsts'
export const SAMPLE_FIELD = 'core_sample_field'   // core-ar2 0.30: the sample identities' descriptor, live (slots.c)
/** A keyed field's keys, their .store numbers (a field record's fourth byte), core_ext_fields flags, the exports of a
 *  core that keeps them for loaded mods, and the scopes they lay out in. drive_store.KEYS and the rest. */
export const KEYS = ['scene', 'perf', 'sample', 'step']
export const KEY_NUM: Record<string, number> = Object.fromEntries(KEYS.map((k, i) => [k, i + 1]))
export const KEY_FLAG: Record<string, number> = { scene: store.SCENE_FLAG, perf: store.PERF_FLAG, sample: store.SAMPLE_FLAG,
  step: store.STEP_FLAG }
export const KEEP_SYMS: Record<string, string[]> = { scene: [store.SCENE_SYM], perf: [store.SCENE_SYM, store.PERF_SYM],
  step: [store.STEP_SYM], sample: [SAMPLE_FIELD] }
const KEY_SCOPE: Record<string, string[]> = { scene: ['xkit'], perf: ['xkit'], step: ['xtrack'], sample: ['xproject', 'cproject'] }
const DST_SYMS: string[] = [store.LOCK_DST, store.FX_LOCK_DST]
const dstSym = (scope: string) => scope === 'sound' ? store.LOCK_DST : store.FX_LOCK_DST

function needs(base: Base, w: Want): [string, number, number, (k: string) => boolean][] {
  const homes = homesOf(base, w)                // no room of its scope; still its table entries and its code
  const clash = pinClash(base, w, homes)
  if (clash) return [['offset', clash[1], 0, k => k === clash[0]]]   // a field's "offset" not all there: first
  const out: [string, number, number, (k: string) => boolean][] = []
  const extra = base.dstFields(w.decls, w.lfos).filter(d => !homes.has(K(d[0], d[1])))
  const low: Record<string, number> = {}
  const sc = freshScopes(base, w, low)
  for (const s of SCOPES) {
    const [room, used] = base.scopes[s]
    const mine = new Set(w.decls.filter(d => sc.get(K(d[0], d[1])) === s && !homes.has(K(d[0], d[1]))).map(d => K(d[0], d[1])))
    const more = extra.filter(d => d[2] === s).reduce((n, d) => n + d[3], 0)
    let n = w.decls.filter(d => mine.has(K(d[0], d[1]))).reduce((t, d) => t + d[3], 0) + more
    if (base.layout !== null) {                 // around the listed fields: short when one found no gap
      const have = base.freeBits(s)
      out.push([s, low[s] < 0 ? Math.max(n, have + 1) : n, have, k => mine.has(k)])
      continue
    }
    if (s in low) n = room - low[s]             // pinned fields: the others around them, down to the lowest bit
    out.push([s, n, room - used, k => mine.has(k)])
  }
  if (base.ext !== null) {                      // core-ar2 0.28: a project's extension, then its table's entries
    const xmine = new Set([...sc].filter(([k, v]) => XSCOPES.includes(v) && !homes.has(k)).map(([k]) => k))
    const [sectors, wide] = extNeed(base, w)
    out.push(['extension', sectors, base.ext.sectors, k => xmine.has(k)])
    for (const cs of base.cold !== null ? CSCOPES : []) {   // core-ar2 0.29: each cold scope's part, in bits
      const cmine = new Set([...sc].filter(([k, v]) => v === cs && !homes.has(k)).map(([k]) => k))
      let n = [...cmine].reduce((t, k) => t + 8 * w.blobs.get(k)!, 0)
      if ([...cmine].some(k => w.pins.has(k))) {   // pinned blobs: where the packing ends
        const fs = [...cmine].sort((a, b) => cmpKey(unK(a), unK(b))).map(k =>
          ({ ...w.shape(k, 8), mod: unK(k)[0], sym: unK(k)[1], scope: cs, offset: null }) as NewField)
        n = xpack(base, cs, fs, [], w.pins, 2 ** 40)! - base.cold!.used[cs]
      }
      out.push([cs, n, COLD_ROOM[cs] - base.cold!.used[cs], k => cmine.has(k)])
    }
    const fmine = new Set([...sc].filter(([, v]) => FAR.includes(v)).map(([k]) => k))
    out.push([store.FIELDS_TABLE, wide, base.room[store.FIELDS_TABLE] ?? 0, k => fmine.has(k)])
    for (const key of ['scene', 'perf', 'step']) {   // the fields of each key a core keeps (scenekeep.c SK_MAX)
      const kmine = new Set([...w.keys].filter(([, v]) => v === key).map(([k]) => k))
      out.push([key + '-fields', kmine.size, store.MAX_SCENE_FIELDS - (base.flashedKeys?.[key] ?? 0), k => kmine.has(k)])
    }
  }
  const span = base.lastCode - base.firstCode + 1
  if (base.kinds.length) {                      // one range a track kind: 'codes-synth', 'codes-fx', 'codes-cv'
    for (const kd of base.kinds) {
      const mine = new Set([...w.locks].filter(k => w.kind(k) === kd))
      out.push(['codes-' + kd, mine.size, span - base.kindCount(kd), k => mine.has(k)])
    }
  } else out.push(['codes', w.locks.size, span - base.ncodes, k => w.locks.has(k)])
  for (const [t, n, uses] of [[store.CODES_TABLE, w.locks.size, (k: string) => w.locks.has(k)],
    [store.INITS_TABLE, w.inits.size, (k: string) => w.inits.has(k)],
    [store.HANDLES_TABLE, w.handles.size, (k: string) => w.handles.has(k)]] as const) {
    const r = base.room[t]
    const have = r === null || r === undefined ? 0 : t === store.INITS_TABLE ? Math.min(r, MAX_INITS - base.inits) : r
    out.push([t, n, have, uses])
  }
  return out
}

/** Which mods the room refuses: the last in id order that needs what is short, again until the set fits.
 *  -> [mod id, what, short by][]. drive_store.fit. */
export function fit(base: Base, want: Want): [string, string, number][] {
  noCv(base, want)
  const alive = [...want.mods], out: [string, string, number][] = []
  for (;;) {
    const w0 = want.of(alive)
    // a keyed field the core keeps none of (dstore.c ds_fit_one): its last mod, before any room
    const no = new Set([...w0.keys].filter(([, key]) => !base.keeps.has(key)).map(([k]) => unK(k)[0]))
    if (no.size) {
      const lastK = alive.filter(m => no.has(m)).at(-1)!
      const key = [...w0.keys].filter(([k, v]) => unK(k)[0] === lastK && !base.keeps.has(v)).at(-1)![1]
      alive.splice(alive.indexOf(lastK), 1)
      out.push([lastK, key + '-fields', 1])
      continue
    }
    const w = withCore(base, w0)
    const row = needs(base, w).find(([, n, have]) => n > have)
    if (row === undefined) return out
    const [what, n, have, uses] = row
    let users = new Set(w.decls.filter(d => uses(K(d[0], d[1]))).map(d => d[0]))
    if (!alive.some(m => users.has(m)))         // only the core's sample identities: the mods that make it needed
      users = new Set([...w.keys].filter(([, v]) => v === 'sample').map(([k]) => unK(k)[0]))
    const last = alive.filter(m => users.has(m)).at(-1)!
    alive.splice(alive.indexOf(last), 1)
    out.push([last, what, n - have])
  }
}

// ---- the state: /mods/.store ---------------------------------------------------------------------------------

/** An empty state; an extension scope's mark is its end, from the flashed build's used bits up. drive_store.fresh. */
export function fresh(base: Base): State {
  const scopes: Record<string, ScopeState> = Object.fromEntries(SCOPES.map(s => [s, { fgen: base.scopes[s][2], gen: base.scopes[s][2], low: base.scopes[s][0] }]))
  if (base.ext !== null) for (const xs of XSCOPES) scopes[xs] = { fgen: base.ext.gen[xs], gen: base.ext.gen[xs], low: base.ext.used[xs] }
  // core-ar2 0.29: a cold scope's mark is its end, as an extension's
  if (base.cold !== null) for (const cs of CSCOPES) scopes[cs] = { fgen: base.cold.gen[cs], gen: base.cold.gen[cs], low: base.cold.used[cs] }
  return {
    flashed_id: base.flashedId ?? 0, id: base.flashedId ?? 0, ids: [],
    scopes,
    next_code: base.kinds.length ? Object.fromEntries(base.kinds.map(k => [k, base.lastCode])) : base.lastCode,
    fields: [], parked: [], codes: [], freed_codes: [], ccs: [], freed_ccs: [],
  }
}

function names(mod: string, sym: string): [Uint8Array, Uint8Array] {
  const m = ub(mod), s = ub(sym)
  if (!m.length || !s.length || m.length > NAME_MAX || s.length > NAME_MAX) throw new ModError(`.store: a name of 1 to ${NAME_MAX} bytes`)
  return [m, s]
}

class Out {
  b: number[] = []
  u8(v: number) { this.b.push(v & 0xff) }
  u16(v: number) { this.b.push((v >>> 8) & 0xff, v & 0xff) }
  u32(v: number) { this.b.push((v >>> 24) & 0xff, (v >>> 16) & 0xff, (v >>> 8) & 0xff, v & 0xff) }
  bytes(d: Uint8Array) { for (const x of d) this.b.push(x) }
  pad() { while (this.b.length % 4) this.b.push(0) }
}

const kinded = (st: State) => typeof st.next_code === 'object'
const hasExt = (st: State) => 'xsound' in st.scopes          // format 5: the extension scopes
const hasCold = (st: State) => 'cproject' in st.scopes       // format 6: the cold scopes (core-ar2 0.29)
const farOf = (st: State): string[] => [...(hasExt(st) ? XSCOPES : []), ...(hasCold(st) ? CSCOPES : [])]
/** A placed field's kind in .store and core_ext_fields. drive_store._kind. */
function setKey(f: { key?: string }, key: string | undefined) { if (key) f.key = key; else delete f.key }
const kindOf = (f: Field) => CSCOPES.includes(f.scope) ? store.KIND_COLD : f.bytes ? store.KIND_BLOB
  : f.count ? store.KIND_ARRAY : store.KIND_FIELD
const codeOrder = (a: Code, b: Code) => (a.kind ? KINDS.indexOf(a.kind) : 0) - (b.kind ? KINDS.indexOf(b.kind) : 0) || a.code - b.code

/** The state -> /mods/.store's bytes (format 2 for a state with codes per track kind). drive_store.encode. */
export function encode(st: State): Uint8Array {
  st = { ...st, fields: st.fields.filter(f => !f.home) }   // the flashed build keeps those places
  const o = new Out(), kd = kinded(st), nc = st.next_code as any
  const pooled = !!(st.pool_ids?.length || st.freed_pool_ids?.length)
  const machined = !!(st.machines?.length || st.freed_machines?.length)
  const ext = hasExt(st)
  const cold = hasCold(st)
  if (cold && !ext) throw new Error('a .store with cold scopes keeps the extension scopes')
  const kn = !!(st.knobs?.length || st.freed_knobs?.length || st.next_knob) || ext || pooled || machined
  for (const c of [...MAGIC]) o.u8(c.charCodeAt(0))
  o.u16(cold ? (kd ? FORMAT_COLD_KINDS : FORMAT_COLD) : ext ? (kd ? FORMAT_EXT_KINDS : FORMAT_EXT) : kn ? (kd ? FORMAT_KNOBS : FORMAT_ONE_KNOBS) : kd ? FORMAT_KINDS : FORMAT); o.u16((pooled ? FLAG_POOLS : 0) | (machined ? FLAG_MACHINES : 0)); o.u32(0); o.u32(0)
  o.u32(st.flashed_id); o.u32(st.id); o.u8(kd ? nc.synth : nc); o.u8(st.ids.length)
  for (const n of [st.fields.length, st.parked.length, st.codes.length, st.freed_codes.length, st.ccs.length, st.freed_ccs.length]) o.u16(n)
  o.u8(kd ? nc.fx : 0); o.u8(kd ? nc.cv : 0)
  for (const s of [...SCOPES, ...farOf(st)]) { const sc = st.scopes[s]; o.u8(sc.fgen); o.u8(sc.gen); o.u16(sc.listed ?? 0); o.u32(sc.low) }
  for (const i of st.ids) o.u32(i)
  for (const f of [...st.fields, ...st.parked]) {
    const [m, s] = names(f.mod, f.sym)
    if (ext) {                                  // format 5: a 32-bit offset, the kind and its count or bytes
      o.u8(SCOPE_NUM[f.scope]); o.u8(f.bits); o.u8(kindOf(f)); o.u8(KEY_NUM[f.key ?? ''] ?? 0)
      o.u32(f.offset); o.u32(f.init ?? 0); o.u32(f.bytes || f.count || 0); o.u8(m.length); o.u8(s.length); o.u16(0)
    } else {
      o.u8(SCOPE_NUM[f.scope]); o.u8(f.bits); o.u16(f.offset); o.u32(f.init ?? 0); o.u8(m.length); o.u8(s.length); o.u16(0)
    }
    o.bytes(m); o.bytes(s); o.pad()
  }
  for (const [list, v] of [[st.codes, 'code'], [st.freed_codes, 'code'], [st.ccs, 'cc'], [st.freed_ccs, 'cc']] as const)
    for (const c of list as any[]) {
      const [m, s] = names(c.mod, c.sym)
      o.u8(c[v]); o.u8(m.length); o.u8(s.length); o.u8(kd && v === 'code' ? KINDS.indexOf(c.kind) + 1 : 0)
      o.bytes(m); o.bytes(s); o.pad()
    }
  if (kn) {
    const runs = st.knobs ?? [], freed = st.freed_knobs ?? []
    o.u16(runs.length); o.u16(freed.length); o.u32(st.next_knob ?? 0)
    for (const r of [...runs, ...freed]) {
      const m = ub(r.mod)
      if (!m.length || m.length > NAME_MAX) throw new ModError(`.store: a name of 1 to ${NAME_MAX} bytes`)
      o.u32(r.first); o.u16(r.count); o.u8(m.length); o.u8(0); o.bytes(m); o.pad()
    }
  }
  if (pooled) {
    const held = st.pool_ids ?? [], freed = st.freed_pool_ids ?? []
    o.u16(held.length); o.u16(freed.length)
    for (const r of [...held, ...freed]) {
      const [p, m] = names(r.pool, r.mod)
      o.u16(r.id); o.u16(r.index); o.u8(p.length); o.u8(m.length); o.u16(0); o.bytes(p); o.bytes(m); o.pad()
    }
  }
  if (machined) {
    const held = st.machines ?? [], freed = st.freed_machines ?? []
    o.u16(held.length); o.u16(freed.length)
    for (const r of [...held, ...freed]) {
      const m = ub(r.mod)
      if (!m.length || m.length > NAME_MAX) throw new ModError(`.store: a name of 1 to ${NAME_MAX} bytes`)
      o.u8(r.slot); o.u8(r.index); o.u8(r.knobs); o.u8(m.length); o.bytes(m); o.pad()
    }
  }
  const raw = new Uint8Array(o.b)
  const v = new DataView(raw.buffer)
  v.setUint32(8, raw.length)
  v.setUint32(0x0c, crc32(raw))
  return raw
}

/** /mods/.store's bytes -> the state, or null for a file the allocator does not take. drive_store.decode. */
export function decode(raw: Uint8Array | null): State | null {
  if (raw === null) return null
  try {
    if (raw.length < HEAD + SCOPE_REC * 6) return null
    const v = new DataView(raw.buffer, raw.byteOffset, raw.length)
    const fmt = v.getUint16(4)
    if (String.fromCharCode(...raw.subarray(0, 4)) !== MAGIC
      || (fmt !== FORMAT && fmt !== FORMAT_KINDS && fmt !== FORMAT_KNOBS && fmt !== FORMAT_ONE_KNOBS && fmt !== FORMAT_EXT
        && fmt !== FORMAT_COLD && fmt !== FORMAT_EXT_KINDS && fmt !== FORMAT_COLD_KINDS)
      || v.getUint32(8) !== raw.length) return null
    const flags = v.getUint16(6)
    if ((flags & ~(FLAG_POOLS | FLAG_MACHINES)) || (flags && (fmt === FORMAT || fmt === FORMAT_KINDS))) return null
    const ext = fmt === FORMAT_EXT || fmt === FORMAT_COLD || fmt === FORMAT_EXT_KINDS || fmt === FORMAT_COLD_KINDS
    const cold = fmt === FORMAT_COLD || fmt === FORMAT_COLD_KINDS
    const scopes = [...SCOPES, ...(ext ? XSCOPES : []), ...(cold ? CSCOPES : [])]
    const kd = fmt === FORMAT_KINDS || fmt === FORMAT_KNOBS || fmt === FORMAT_EXT_KINDS || fmt === FORMAT_COLD_KINDS
    const z = new Uint8Array(raw); z.fill(0, 0x0c, 0x10)
    if (crc32(z) !== v.getUint32(0x0c)) return null
    const nids = raw[0x19]
    const [nf, npk, ncd, nfc, ncc, nfcc] = [0, 1, 2, 3, 4, 5].map(i => v.getUint16(0x1a + 2 * i))
    const st: State = { flashed_id: v.getUint32(0x10), id: v.getUint32(0x14),
      next_code: kd ? { synth: raw[0x18], fx: raw[0x26], cv: raw[0x27] } : raw[0x18], ids: [], scopes: {},
      fields: [], parked: [], codes: [], freed_codes: [], ccs: [], freed_ccs: [] }
    let at = HEAD
    for (const s of scopes) {
      if (at + SCOPE_REC > raw.length) return null
      st.scopes[s] = { fgen: raw[at], gen: raw[at + 1], low: v.getUint32(at + 4) }
      if (v.getUint16(at + 2)) st.scopes[s].listed = v.getUint16(at + 2)
      at += SCOPE_REC
    }
    if (at + 4 * nids > raw.length) return null
    for (let i = 0; i < nids; i++) { st.ids.push(v.getUint32(at)); at += 4 }
    const nm = (a: number, lm: number, ls: number): [string, string, number] => {
      if (!lm || !ls || a + lm + ls > raw.length) throw new RangeError()
      return [utf8d.decode(raw.subarray(a, a + lm)), utf8d.decode(raw.subarray(a + lm, a + lm + ls)), a + Math.ceil((lm + ls) / 4) * 4]
    }
    for (const [list, n] of [[st.fields, nf], [st.parked, npk]] as const) {
      for (let i = 0; i < n; i++) {
        let sn: number, bits: number, off: number, init: number, kind = 0, more = 0, kn = 0, next: number, mod: string, sym: string
        if (ext) {
          if (at + 20 > raw.length) return null
          sn = raw[at]; bits = raw[at + 1]; kind = raw[at + 2]; kn = raw[at + 3]; off = v.getUint32(at + 4); init = v.getUint32(at + 8)
          more = v.getUint32(at + 12)
          ;[mod, sym, next] = nm(at + 20, raw[at + 16], raw[at + 17])
        } else {
          if (at + 12 > raw.length) return null
          sn = raw[at]; bits = raw[at + 1]; off = v.getUint16(at + 2); init = v.getUint32(at + 4)
          ;[mod, sym, next] = nm(at + 12, raw[at + 8], raw[at + 9])
        }
        at = next
        const scope = SCOPE_OF[sn]
        if (scope === undefined || !scopes.includes(scope) || !(bits >= 1 && bits <= MAX_BITS) || init >= 2 ** bits || kind > 3
          || (kind !== 0) !== (more !== 0) || (kind && (SCOPES as readonly string[]).includes(scope))
          || (kind === store.KIND_COLD) !== CSCOPES.includes(scope)
          || ((kind === store.KIND_BLOB || kind === store.KIND_COLD) && (bits !== 8 || init || more > store.MAX_BLOB))
          || (kind === store.KIND_ARRAY && more > store.MAX_COUNT)) return null
        const key = kn >= 1 && kn <= KEYS.length ? KEYS[kn - 1] : undefined
        if (kn && (key === undefined || !KEY_SCOPE[key].includes(scope) || !(kind === store.KIND_ARRAY
          || (key === 'sample' && (kind === store.KIND_BLOB || kind === store.KIND_COLD))))) return null
        const f: Field = { mod, sym, scope, offset: off, bits }
        if (key) f.key = key
        if (init) f.init = init
        if (kind === store.KIND_ARRAY) f.count = more
        else if (kind === store.KIND_BLOB || kind === store.KIND_COLD) f.bytes = more
        if (off + store.span(f) > (CSCOPES.includes(scope) ? COLD_ROOM[scope] : XSCOPES.includes(scope) ? EXT_ROOM : 1 << 16)
          || (kind === store.KIND_COLD && off % 8)) return null   // past any room
        list.push(f)
      }
    }
    for (const [list, key, n] of [[st.codes, 'code', ncd], [st.freed_codes, 'code', nfc], [st.ccs, 'cc', ncc], [st.freed_ccs, 'cc', nfcc]] as const) {
      for (let i = 0; i < n; i++) {
        if (at + 4 > raw.length) return null
        const c = raw[at], kn = raw[at + 3]
        const [mod, sym, next] = nm(at + 4, raw[at + 1], raw[at + 2])
        at = next
        const e: any = { mod, sym, [key]: c }
        if (kd && key === 'code') {
          if (!(kn >= 1 && kn <= KINDS.length)) return null
          e.kind = KINDS[kn - 1]
        }
        ;(list as any[]).push(e)
      }
    }
    if (fmt === FORMAT_KNOBS || fmt === FORMAT_ONE_KNOBS || fmt === FORMAT_EXT || fmt === FORMAT_COLD || fmt === FORMAT_EXT_KINDS || fmt === FORMAT_COLD_KINDS) {
      if (at + 8 > raw.length) return null
      const nk = v.getUint16(at), nfk = v.getUint16(at + 2), nxt = v.getUint32(at + 4)
      at += 8
      if (nk > MAX_KNOB_RUNS || nfk > MAX_KNOB_RUNS) return null
      st.knobs = []; st.freed_knobs = []
      for (const [list, n] of [[st.knobs, nk], [st.freed_knobs, nfk]] as const) {
        for (let i = 0; i < n; i++) {
          if (at + 8 > raw.length) return null
          const first = v.getUint32(at), count = v.getUint16(at + 4), lm = raw[at + 6]
          if (!lm || !count || at + 8 + lm > raw.length || first + count - 1 > store.KNOB_TOP) return null
          list.push({ mod: utf8d.decode(raw.subarray(at + 8, at + 8 + lm)), first, count })
          at += 8 + Math.ceil(lm / 4) * 4
        }
      }
      if (nxt > store.KNOB_TOP + 1) return null
      if (nk || nfk || nxt || !ext) st.next_knob = nxt
      else { delete st.knobs; delete st.freed_knobs }
    }
    if (flags & FLAG_POOLS) {
      if (at + 4 > raw.length) return null
      const nh = v.getUint16(at), nfr = v.getUint16(at + 2)
      at += 4
      if (nh > MAX_POOL_IDS || nfr > MAX_POOL_IDS) return null
      st.pool_ids = []; st.freed_pool_ids = []
      for (const [list, n] of [[st.pool_ids, nh], [st.freed_pool_ids, nfr]] as const) {
        for (let i = 0; i < n; i++) {
          if (at + 8 > raw.length) return null
          const id = v.getUint16(at), index = v.getUint16(at + 2)
          const [pool, mod, next] = nm(at + 8, raw[at + 4], raw[at + 5])
          list.push({ pool, mod, index, id })
          at = next
        }
      }
    }
    if (flags & FLAG_MACHINES) {
      if (at + 4 > raw.length) return null
      const nh = v.getUint16(at), nfr = v.getUint16(at + 2)
      at += 4
      if (nh > MAX_MACHINES || nfr > MAX_MACHINES) return null
      st.machines = []; st.freed_machines = []
      for (const [list, n] of [[st.machines, nh], [st.freed_machines, nfr]] as const) {
        for (let i = 0; i < n; i++) {
          if (at + 4 > raw.length) return null
          const slot = raw[at], index = raw[at + 1], knobs = raw[at + 2], lm = raw[at + 3]
          if (!lm || at + 4 + lm > raw.length) return null
          list.push({ mod: utf8d.decode(raw.subarray(at + 4, at + 4 + lm)), index, slot, knobs })
          at += 4 + Math.ceil(lm / 4) * 4
        }
      }
    }
    if (at !== raw.length) return null
    return st
  } catch (e) {
    if (e instanceof RangeError || e instanceof TypeError) return null
    throw e
  }
}

const copy = (st: State): State => JSON.parse(JSON.stringify(st))

/** The state (decode()'s) -> what the +Drive keeps, as a build's lockfile keeps it (store.ts, "drive"): the live layout
 * ID, each scope's low mark, and the codes and CCs its fields and parked fields hold (the codes by track kind for a state
 * with codes per track kind), and where it holds any, the pool ids and machine slots its mods hold and freed.
 * drive_store.reserve. */
export function reserve(st: State): store.Drive {
  const uniq = (v: number[]) => [...new Set(v)].sort((a, b) => a - b)
  const held = [...st.codes, ...st.freed_codes]
  const pools = new Map<string, number[]>()
  for (const r of [...st.pool_ids ?? [], ...st.freed_pool_ids ?? []]) { if (!pools.has(r.pool)) pools.set(r.pool, []); pools.get(r.pool)!.push(r.id) }
  const slots = [...st.machines ?? [], ...st.freed_machines ?? []].map(r => r.slot)
  return {
    id: '0x' + (st.id >>> 0).toString(16).padStart(8, '0'),
    low: Object.fromEntries(store.SCOPES.map(s => [s, st.scopes[s].low])),
    codes: kinded(st) ? Object.fromEntries(KINDS.map(k => [k, uniq(held.filter(c => c.kind === k).map(c => c.code))]))
      : uniq(held.map(c => c.code)),
    ccs: uniq([...st.ccs, ...st.freed_ccs].map(c => c.cc)),
    ...(pools.size ? { pool_ids: Object.fromEntries([...pools.keys()].sort().map(p => [p, uniq(pools.get(p)!)])) } : {}),
    ...(slots.length ? { machines: uniq(slots) } : {}),
  }
}

/** FORGET DATA: drop a parked mod's fields, codes and CCs. -> [the new state, whether it changed]. drive_store.forget. */
export function forget(st: State, mod: string): [State, boolean] {
  const out = copy(st)
  out.parked = st.parked.filter(f => f.mod !== mod).map(f => ({ ...f }))
  out.freed_codes = st.freed_codes.filter(c => c.mod !== mod).map(c => ({ ...c }))
  out.freed_ccs = st.freed_ccs.filter(c => c.mod !== mod).map(c => ({ ...c }))
  const changed = out.parked.length !== st.parked.length || out.freed_codes.length !== st.freed_codes.length
    || out.freed_ccs.length !== st.freed_ccs.length
  return [out, changed]
}

// ---- /mods/.units: the unit-wide CCs and knob runs (per-project layouts) ------------------------------------

const kindedState = (st: State) => typeof st.next_code !== 'number'

/** A whole state's bytes -> [.store, .units], the Drive Loader's two files: the layout without the CCs and knob
 * runs, and the same header with only them (the A4's codes per track kind stay in the layout). null for bytes
 * decode() refuses. drive_store.split_units. */
export function splitUnits(raw: Uint8Array): [Uint8Array, Uint8Array] | null {
  const st = decode(raw)
  if (st === null) return null
  const lay: State = { ...st, ccs: [], freed_ccs: [] }
  delete lay.knobs; delete lay.freed_knobs; delete lay.next_knob
  const units: State = { ...st, fields: [], parked: [], codes: [], freed_codes: [] }
  return [encode(lay), encode(units)]
}

/** splitUnits' inverse, as the loader's boot reads its two files. drive_store.merge_units. */
export function mergeUnits(lay: Uint8Array | null, units: Uint8Array | null): Uint8Array | null {
  const a = decode(lay), u = decode(units)
  if (a === null || u === null || kindedState(a) !== kindedState(u))   // the other device's: as a missing units
    return a !== null ? encode(a) : u !== null ? encode(u) : null
  const out: State = { ...a, ccs: u.ccs, freed_ccs: u.freed_ccs }
  delete out.knobs; delete out.freed_knobs; delete out.next_knob
  if (u.knobs !== undefined) out.knobs = u.knobs
  if (u.freed_knobs !== undefined) out.freed_knobs = u.freed_knobs
  if (u.next_knob !== undefined) out.next_knob = u.next_knob
  return encode(out)
}

// ---- the layout ID -------------------------------------------------------------------------------------------

/** The live layout ID. A field on a place the flashed build keeps for it, and a lock code it keeps for its field, are
 * the flashed layout's own: neither is hashed. drive_store.layout_id. */
export function layoutId(st: State, base: Base): number {
  const own = new Set((base.layout?.codes ?? []).map(ckey))
  st = { ...st, fields: st.fields.filter(f => !f.home), codes: st.codes.filter(c => !own.has(ckey(c))),
    freed_codes: st.freed_codes.filter(c => !own.has(ckey(c))) }
  const empty = !(st.fields.length || st.parked.length || st.codes.length || st.freed_codes.length)
  const xs_ = XSCOPES.filter(xs => xs in st.scopes)
  const xmoved = base.ext !== null && xs_.some(xs => st.scopes[xs].gen !== base.ext!.gen[xs])
  const cs_ = CSCOPES.filter(cs => cs in st.scopes)
  const cmoved = base.cold !== null && cs_.some(cs => st.scopes[cs].gen !== base.cold!.gen[cs])
  if (empty && SCOPES.every(s => st.scopes[s].gen === base.scopes[s][2]) && !xmoved && !cmoved) return base.flashedId!
  const o = new Out()
  o.bytes(ub(ID_HASH)); o.u32(base.flashedId!)
  for (const s of SCOPES) o.u8(st.scopes[s].gen)
  const fs = [...st.fields, ...st.parked].sort((a, b) => SCOPE_NUM[a.scope] - SCOPE_NUM[b.scope] || a.offset - b.offset)
  if (xmoved || fs.some(f => XSCOPES.includes(f.scope))) { o.u8(0x58); for (const xs of xs_) o.u8(st.scopes[xs].gen) }   // 'X'
  if (cmoved || fs.some(f => CSCOPES.includes(f.scope))) { o.u8(0x43); for (const cs of cs_) o.u8(st.scopes[cs].gen) }   // 'C'
  for (const f of fs) {
    const [m, s] = names(f.mod, f.sym)
    if (FAR.includes(f.scope)) {
      o.u8(SCOPE_NUM[f.scope]); o.u8(f.bits); o.u8(0); o.u8(0); o.u32(f.offset); o.u32(f.init ?? 0); o.u32(f.bytes || f.count || 0)
    } else { o.u8(SCOPE_NUM[f.scope]); o.u8(f.bits); o.u16(f.offset); o.u32(f.init ?? 0) }
    o.u8(m.length); o.bytes(m); o.u8(s.length); o.bytes(s)
  }
  for (const c of [...st.codes, ...st.freed_codes].sort(codeOrder)) {
    const [m, s] = names(c.mod, c.sym)
    if (c.kind) o.u8(KINDS.indexOf(c.kind) + 1)
    o.u8(c.code); o.u8(m.length); o.bytes(m); o.u8(s.length); o.bytes(s)
  }
  const h = sha256(new Uint8Array(o.b))
  return (new DataView(h.buffer, h.byteOffset).getUint32(0)) || 1
}

// ---- the allocator -------------------------------------------------------------------------------------------

/** allocate()'s result. drive_store.Placed. */
export class Placed {
  state: State; notes: string[]; id: number; ancestors: number[]; generations: Record<string, number>
  descriptors = new Map<string, number>()
  parked: [string, number][] = []
  initEntries: Uint8Array[]; handleEntries: Uint8Array[]; codeEntries: Uint8Array[] = []; ccEntries: Uint8Array[]
  /** The core's LFO destination fields the +Drive placed, by scope: core_lfo_dsts' words. */
  lfoDsts: Record<string, number> = {}
  core: string
  bytes: Uint8Array
  /** core-ar2 0.28: core_ext_fields' entries after the flashed build's, the layout words (core_ext_layout) and the RAM
   * the extension takes from __ext_ram; null and 0 without extension storage. */
  fieldEntries: Uint8Array[] = []
  extLayout: number[] | null = null
  extRam = 0
  /** core-ar2 0.29: the cold layout words (core_ext_cold); null without cold storage. */
  coldLayout: number[] | null = null
  /** core-ar2 0.30: the core's sample identities the +Drive placed, for core_sample_field; null where the flashed build's stay. */
  sampleIds: number | null = null

  constructor(base: Base, st: State, notes: string[], want: Want) {
    this.state = st; this.notes = notes; this.id = st.id; this.core = base.core
    const anc: number[] = [], seen = new Set([this.id])
    for (const a of [...st.ids, base.flashedId!, ...base.ancestors]) if (a && !seen.has(a)) { seen.add(a); anc.push(a) }
    if (anc.indexOf(base.flashedId!) >= MAX_ANCESTORS) anc[MAX_ANCESTORS - 1] = base.flashedId!   // a long list keeps the flashed ID
    this.ancestors = anc.slice(0, MAX_ANCESTORS)
    this.generations = Object.fromEntries([...SCOPES, ...farOf(st)].map(s => [s, st.scopes[s].gen]))
    const inited = st.fields.filter(f => f.init)
    const slot = new Map(inited.map((f, i) => [K(f.mod, f.sym), base.inits + i + 1]))
    const wide = [...st.fields, ...st.parked].filter(f => isWide(f))
    const windex = new Map(wide.map((f, i) => [f, base.nfields + i]))   // by the record: a field and a parked one may share a name
    const live = new Set(st.fields)            // a live keyed field's flag and array width; a parked one's none
    const flag = (f: Field) => live.has(f) && f.key ? KEY_FLAG[f.key] | (f.count ? f.bits : 0) : 0
    this.fieldEntries = wide.map(f => new Uint8Array([
      ...be((SCOPE_NUM[CSCOPES.includes(f.scope) ? X(store.baseScope(f.scope)) : f.scope] << 28 | kindOf(f) << 24 | flag(f)) >>> 0),
      ...be(f.offset), ...be(f.bytes || f.count || 0)]))
    const dsc = (f: Field, live = true) => {
      const k = keyOf(f)
      const where = windex.has(f) ? store.SC_TABLE * 2 ** 28 + windex.get(f)! : SCOPE_NUM[f.scope] * 2 ** 28 + f.offset
      return (where + (f.bytes ? 0 : f.bits) * 2 ** 22 + (live ? slot.get(k) ?? 0 : 0) * 2 ** 16) >>> 0
    }
    for (const f of st.fields) this.descriptors.set(K(f.mod, f.sym), dsc(f))
    this.parked = st.parked.map(f => [K(f.mod, f.sym), dsc(f, false)])
    this.initEntries = inited.map(f => be(f.init!))
    this.handleEntries = st.fields.filter(f => want.handles.has(K(f.mod, f.sym))).map(f => be(this.descriptors.get(K(f.mod, f.sym))!))
    const scopeOf = new Map(st.fields.map(f => [K(f.mod, f.sym), store.baseScope(f.scope)]))   // x scopes too
    for (const s of ['sound', 'kit']) {
      const d = this.descriptors.get(K(base.core, dstSym(s)))
      if (d !== undefined) this.lfoDsts[s] = d
    }
    this.sampleIds = this.descriptors.get(K(base.core, store.SAMPLE_IDS)) ?? null
    for (const c of st.codes) {
      const k = K(c.mod, c.sym), sc = scopeOf.get(k)!
      const flags = (want.lfos.has(k) && (base.lfoDst(sc) || sc in this.lfoDsts) ? store.LFO_FLAG : 0)
        | (want.rough.has(k) ? store.SMOOTH_OFF : 0) | (want.routes.has(k) ? store.ROUTE_FLAG : 0)
        | (c.kind === 'cv' ? store.CV_FLAG : 0)
      this.codeEntries.push(new Uint8Array([...be(this.descriptors.get(k)!), ...be(c.code | flags)]))
    }
    this.ccEntries = st.ccs.map(c => new Uint8Array([...be(this.descriptors.get(K(c.mod, c.sym))!), ...be(c.cc)]))
    if (base.ext !== null) {
      const all = [...st.fields, ...st.parked]
      const ends = Object.fromEntries(XSCOPES.map(xs => [xs, Math.max(base.ext!.used[xs],
        ...all.filter(f => f.scope === xs).map(f => f.offset + store.span(f)))]))
      const g = Object.fromEntries(XSCOPES.map(xs => [xs, st.scopes[xs].gen]))
      const geo = store.extGeometry({ generation: g, next: ends }, base.device)
      const gen1 = (g.xsound << 24 | g.xkit << 16 | g.xglobal << 8 | g.xtrack) >>> 0
      if (geo === null) this.extLayout = [0, 0, 0, 0, gen1, (g.xpattern << 24 | g.xproject << 16) >>> 0]
      else {
        const z = geo.size
        this.extLayout = [(z.xsound * 65536 + z.xkit) >>> 0, z.xglobal, z.xproject, (z.xtrack * 65536 + z.xpattern) >>> 0,
          gen1, (g.xpattern << 24 | g.xproject << 16 | geo.sectors) >>> 0]
        this.extRam = geo.ram
      }
    }
    if (base.cold !== null) {
      const all = [...st.fields, ...st.parked]
      const n = Object.fromEntries(CSCOPES.map(cs => [cs, Math.ceil(Math.max(base.cold!.used[cs],
        ...all.filter(f => f.scope === cs).map(f => f.offset + store.span(f))) / 8)]))
      this.coldLayout = [n.cproject, (st.scopes.cproject.gen << 24 | st.scopes.cglobal.gen << 16 | n.cglobal) >>> 0]
    }
    this.bytes = encode(st)
  }

  /** A JSON-ready summary, as drive_store.Placed.summary. */
  summary() {
    const fields: Record<string, string> = {}
    for (const k of [...this.descriptors.keys()].sort((a, b) => cmpKey(unK(a), unK(b)))) {
      const [m, s] = unK(k)
      if (m !== this.core || ![...DST_SYMS, store.SAMPLE_IDS].includes(s)) fields[`${m}/${s}`] = hex8(this.descriptors.get(k)!)
    }
    const lfoDsts: Record<string, string> = {}
    for (const s of Object.keys(this.lfoDsts).sort()) lfoDsts[s] = hex8(this.lfoDsts[s])
    return {
      id: hex8(this.id), ancestors: this.ancestors.map(hex8), generations: this.generations, fields,
      parked: this.parked.map(([k, d]) => `${unK(k).join('/')} ${hex8(d)}`),
      lfo_dsts: lfoDsts,
      ...(this.sampleIds === null ? {} : { sample_ids: hex8(this.sampleIds) }),
      codes: this.codeEntries.map(toHex), ccs: this.ccEntries.map(toHex), inits: this.initEntries.map(toHex),
      handles: this.handleEntries.map(toHex), notes: this.notes, store: toHex(this.bytes),
      ...(this.extLayout === null ? {} : { ext_layout: this.extLayout.map(hex8), ext_ram: this.extRam,
        ext_fields: this.fieldEntries.map(toHex) }),
      ...(this.coldLayout === null ? {} : { cold_layout: this.coldLayout.map(hex8) }),
    }
  }
}

/** Did a build with these layout IDs, newest first, take the places of the state or of an earlier one of the same flashed
 * build's? It then knows a live ID newer than that build's own (carry). */
function tookOver(ids: number[], st: State): boolean {
  const n = ids.indexOf(st.flashed_id)
  return n < 0 ? ids.includes(st.id) : ids.slice(0, n).some(i => i === st.id || st.ids.includes(i))
}

function heldOk(held: Field[], low: number, room: number, used: number): boolean {
  const spans = held.map(f => [f.offset, f.offset + f.bits]).sort((a, b) => a[0] - b[0] || a[1] - b[1])
  return spans.every(([a, b]) => used <= a && b <= room && low <= a) && spans.every((s, i) => i === 0 || s[0] >= spans[i - 1][1])
}

const sameDecl = (f: { scope: string; bits: number; init?: number }, w: [string, number, number] | undefined) =>
  w !== undefined && w[0] === f.scope && w[1] === f.bits && w[2] === (f.init ?? 0)

/** Place the +Drive storage of the mods in want against the flashed build, from the state prev (null: a fresh
 *  placement). -> Placed. drive_store.allocate. */
export function allocate(base: Base, prev: State | null, want: Want): Placed {
  if (base.codes === null || base.ccs === null || base.flashedId === null)
    throw new ModError('placing +Drive storage needs the build\'s tables: give a built .syx or main OS image, not the descriptor alone')
  noKey(base, want)
  const short = fit(base, want)
  if (short.length) throw new ModError(`${short[0][0]} does not fit: ${short[0][1]} is ${short[0][2]} short`)
  want = withCore(base, want)
  const notes: string[] = []
  if (prev !== null && kinded(prev) !== base.kinds.length > 0) prev = null   // the other format's: a fresh placement
  const st = prev === null ? fresh(base) : decode(encode(prev))
  if (st === null) throw new ModError('.store: a bad state')
  const oldId = st.id
  const ext = base.ext !== null
  const dropped = new Set<string>()
  if (ext) {                                    // a state from before the extension: its scopes start empty
    for (const xs of XSCOPES) if (!(xs in st.scopes))
      st.scopes[xs] = { fgen: base.ext!.gen[xs], gen: base.ext!.gen[xs], low: base.ext!.used[xs] }
  }
  if (base.cold !== null) {                     // likewise the cold scopes (core-ar2 0.29)
    for (const cs of CSCOPES) if (!(cs in st.scopes))
      st.scopes[cs] = { fgen: base.cold.gen[cs], gen: base.cold.gen[cs], low: base.cold.used[cs] }
  } else if (hasCold(st)) {                     // a flashed build without cold storage under a state with it
    for (const f of [...st.fields, ...st.parked])
      if (CSCOPES.includes(f.scope)) notes.push(`${f.mod} ${f.sym} (${f.scope}): the flashed build keeps no cold storage, its data is dropped`)
    st.fields = st.fields.filter(f => !CSCOPES.includes(f.scope))
    st.parked = st.parked.filter(f => !CSCOPES.includes(f.scope))
    for (const cs of CSCOPES) delete st.scopes[cs]
  }
  if (!ext && hasExt(st)) {                     // a flashed build without the extension under a state with one
    for (const f of [...st.fields, ...st.parked])
      if (XSCOPES.includes(f.scope)) notes.push(`${f.mod} ${f.sym} (${f.scope}): the flashed build keeps no extension storage, its data is dropped`)
    st.fields = st.fields.filter(f => !XSCOPES.includes(f.scope))
    st.parked = st.parked.filter(f => !XSCOPES.includes(f.scope))
    for (const xs of XSCOPES) delete st.scopes[xs]
  }
  const homes = homesOf(base, want)
  const took: Record<string, number> = Object.fromEntries(SCOPES.map(s => [s, 0]))   // the bits of .store's fields the flashed build lists now
  if (base.layout !== null) {
    const at = new Set(base.layout.fields.map(fkey))
    for (const list of ['fields', 'parked'] as const) {
      for (const f of st[list].filter(f => at.has(fkey(f))))
        if (f.scope in took && f.offset + f.bits > st.scopes[f.scope].low) took[f.scope] += f.bits
      st[list] = st[list].filter(f => !at.has(fkey(f)))   // the flashed build keeps that place itself: homes gives it back
    }
  }
  const wantF = new Map<string, WantF>()
  const dst = base.dstFields(want.decls, want.lfos)
  const dstK = new Set(dst.map(d => K(d[0], d[1])))
  for (const [mid, sym, scope, bits] of [...want.decls, ...dst]) {
    if ([...wantF.keys()].some(k => unK(k)[1] === sym)) throw new ModError(`the storage field ${sym} is declared by two mods`)
    const k = K(mid, sym)
    wantF.set(k, { ...want.shape(k, bits), scope, init: want.inits.get(k) ?? 0, mode: dstK.has(k) ? true : want.mode(k, ext),
      far: want.far(k, scope), ...(want.pins.has(k) ? { pin: want.pins.get(k)! } : {}) })   // an "offset": its first bit
  }
  const pins = new Map([...wantF].filter(([, w]) => w.pin !== undefined).map(([k, w]) => [k, w.pin!]))
  const pinScope = (f: { mod: string; sym: string }) => {
    const w = wantF.get(keyOf(f))!
    return pinnedScope(base, want, [f.mod, f.sym, w.scope, w.bits])
  }
  type Sh = [string, number, number, number, number]
  const shapeOf = (f: Field): Sh => [store.baseScope(f.scope), f.bits, f.init ?? 0, f.count ?? 0, f.bytes ?? 0]
  const same = (f: Field, w: WantF | undefined) => {
    if (w === undefined) return false
    const a = shapeOf(f), b: Sh = [w.scope, w.bits, w.init, w.count ?? 0, w.bytes ?? 0]
    if (!a.every((v, i) => v === b[i])) return false
    if (CSCOPES.includes(f.scope) !== CSCOPES.includes(w.far)) return false   // cold or not (core-ar2 0.29)
    if (w.pin !== undefined && f.offset !== w.pin) return false               // not at its "offset"
    return w.mode === store.PREFER || w.mode === SCOPES.includes(f.scope)
  }
  const genTo = new Map<string, number>(), why = new Map<string, string>()
  // no repack: the live generation, in a build that took the +Drive's places, and an extension or a cold scope's
  // first generation while the build has nothing in it (drive_store.allocate has the rules)
  const tookPlaces = tookOver([base.flashedId!, ...base.ancestors], st)
  for (const s of base.allScopes()) {
    const [room, used, gen] = base.info(s)
    const sc = st.scopes[s]
    const held = [...st.fields, ...st.parked].filter(f => f.scope === s)
    let ok: boolean
    if (FAR.includes(s)) {
      const sp = spans(held)
      ok = sp.every(([a, b]) => used <= a && b <= room) && sp.every((q, i) => i === 0 || q[0] >= sp[i - 1][1])
    } else if (base.layout !== null)            // clear of the listed fields, none of which is on bits given out here
      ok = heldOk(held, sc.low, room, 0) && 0 <= sc.low && sc.low <= room
        && !held.some(f => base.listed(s).some(([a, b]) => f.offset < b && a < f.offset + f.bits))
        && base.namedBits(s, sc.low) - took[s] <= (sc.listed ?? 0)
    else ok = heldOk(held, sc.low, room, used) && used <= sc.low && sc.low <= room
    const taken = tookPlaces && sc.gen === gen
    const first = FAR.includes(s) && !sc.fgen && gen === 1 && !used && sc.low > 0
    if (sc.fgen !== gen && !taken && !first) {
      genTo.set(s, sc.gen === sc.fgen ? gen : bump(sc.gen))
      why.set(s, 'the flashed build repacked it')
    } else if (!ok || (FAR.includes(s) && used && gen && !sc.gen)) {
      genTo.set(s, bump(sc.gen))
      why.set(s, 'the flashed build took its bits')
    }
    sc.fgen = gen
  }
  const kept: Field[] = [], gone: Field[] = []
  for (const f of st.fields) (same(f, wantF.get(keyOf(f))) ? kept : gone).push(f)
  for (const f of kept) setKey(f, wantF.get(keyOf(f))!.key)   // a key is not part of the shape: bits and data stay
  const have = new Set(kept.map(keyOf))
  const added: NewField[] = []
  for (const k of [...wantF.keys()].filter(k => !have.has(k)).sort((a, b) => cmpKey(unK(a), unK(b)))) {
    const [mid, sym] = unK(k), w = wantF.get(k)!
    const f: NewField = { ...want.shape(k, w.bits), mod: mid, sym, scope: null, offset: null }
    if (w.init) f.init = w.init
    added.push(f)
  }
  let back = new Set<string>()
  const goHome = (f: NewField) => {             // to the place the flashed build keeps for it
    const g = homes.get(keyOf(f))!
    f.scope = g.scope; f.offset = g.offset; f.home = true
    setKey(f, wantF.get(keyOf(f))!.key)
    back.delete(keyOf(f))
  }
  for (const f of added) {
    const w = wantF.get(keyOf(f))!
    const sm = st.parked.filter(g => g.mod === f.mod && g.sym === f.sym && same(g, w))
    if (sm.length && !genTo.has(sm.at(-1)!.scope)) {
      const g = sm.at(-1)!
      f.scope = g.scope; f.offset = g.offset
      setKey(f, w.key)
      st.parked.splice(st.parked.indexOf(g), 1)
      back.add(keyOf(f))
    } else if (homes.has(keyOf(f))) goHome(f)
  }
  for (const f of gone) {
    st.parked = st.parked.filter(g => !(g.mod === f.mod && g.sym === f.sym))
    st.parked.push({ ...f })
  }
  const fields = [...kept, ...added] as NewField[]
  for (const f of added) {
    if (f.scope === null) {
      const w = wantF.get(keyOf(f))!
      if (w.pin !== undefined) f.scope = pinScope(f)   // pinned: as fit() saw it
      else if (w.mode === true) f.scope = w.scope
      else if (w.mode === false) f.scope = w.far
    }
  }
  const repacked = new Set<string>()
  const mode = (f: NewField) => wantF.get(keyOf(f))!.mode
  const repack = (s: string, gen: number) => {
    const [room, used] = base.scopes[s], sc = st.scopes[s]
    sc.gen = gen
    st.parked = st.parked.filter(f => f.scope !== s)
    for (const f of fields) if (f.scope === s && homes.has(keyOf(f))) goHome(f)
    const must = fields.filter(f => f.scope === s && !f.home && mode(f) === true)
    let free = room - used - must.reduce((n, f) => n + f.bits, 0)
    if (free < 0 && base.layout === null) throw new ModError(`the +Drive mods need more ${s} storage than the build leaves`)
    const pref = fields.filter(f => store.baseScope(f.scope ?? X(wantF.get(keyOf(f))!.scope)) === s && mode(f) === store.PREFER
      && (f.scope === s || f.scope === null) && !f.home).sort(byKey)
    const [floor, listed] = around_(base, s)
    const out = (f: NewField) => {
      if (f.offset !== null)                    // a "prefer" field that was inline
        notes.push(`${f.mod} ${f.sym}: to its ${s} extension record, for the bits "inline": true fields need; its values are dropped with the repack`)
      f.scope = X(s); f.offset = null
    }
    let at = room
    if (base.layout !== null || [...must, ...pref].some(f => pins.has(keyOf(f)))) {
      // fields with an "offset": those of the scope at their bits, the others around them (topPlace), a "prefer"
      // one with no room, or pinned elsewhere, to its extension record
      const here = [...must, ...pref].filter(f => pins.has(keyOf(f)) && (must.includes(f) || pinScope(f) === s))
      const m = must.filter(f => !pins.has(keyOf(f))).sort(byKey), p = pref.filter(f => !pins.has(keyOf(f)))
      const [mo, po, lo] = topPlace(room, floor, here.map(f => [pins.get(keyOf(f))!, f.bits] as [number, number]),
        m.map(f => f.bits), p.map(f => f.bits), listed)
      const sp = [...here.map(f => [pins.get(keyOf(f))!, pins.get(keyOf(f))! + f.bits] as [number, number]),
        ...(here.length ? listed : [])].sort(bySpan)
      at = lo
      if (at < floor || sp.some(([, e]) => e > room) || overlap(sp))
        throw new ModError(`the +Drive mods need more ${s} storage than the build leaves`)
      for (const f of pref) if (pins.has(keyOf(f)) && !here.includes(f)) out(f)
      for (const f of here) { f.scope = s; f.offset = pins.get(keyOf(f))! }
      m.forEach((f, i) => { f.offset = mo[i] })
      p.forEach((f, i) => { if (po[i] === null) out(f); else { f.scope = s; f.offset = po[i] } })
    } else {
      for (const f of pref) {
        if (f.bits <= free) { f.scope = s; free -= f.bits } else out(f)
      }
      for (const f of fields.filter(f => f.scope === s).sort(byKey)) { at -= f.bits; f.offset = at }
    }
    sc.low = at
    repacked.add(s)
    if (at < room || gen !== base.scopes[s][2])
      notes.push(`+Drive ${s} storage repacked (generation ${gen}), as ${why.get(s)}: projects and sounds saved before load it at defaults`)
  }
  for (const s of SCOPES) {
    const [, used] = base.scopes[s]
    const sc = st.scopes[s]
    if (genTo.has(s)) { repack(s, genTo.get(s)!); continue }
    const must = added.filter(f => f.scope === s && f.offset === null)
    const pref = added.filter(f => f.scope === null && wantF.get(keyOf(f))!.scope === s)
    const [floor, listed] = around_(base, s)
    if (must.some(f => pins.has(keyOf(f))) || (base.layout !== null && must.length + pref.length)) {
      // new fields with an "offset": each at its bits, in the scope's never-used bits (below the low mark), the
      // other new fields around them below the mark; else the scope is repacked
      const sp = must.filter(f => pins.has(keyOf(f)))
        .map(f => [pins.get(keyOf(f))!, pins.get(keyOf(f))! + f.bits] as [number, number]).sort(bySpan)
      const m = must.filter(f => !pins.has(keyOf(f)))
      const [mo, po, at] = topPlace(sc.low, floor, sp.map(([a, e]) => [a, e - a] as [number, number]), m.map(f => f.bits),
        pref.map(f => f.bits), listed)
      if (sp.length && (sp[0][0] < floor || sp.at(-1)![1] > sc.low || overlap([...sp, ...listed].sort(bySpan)))) {
        why.set(s, 'a field\'s "offset" is on bits another holds')
        repack(s, bump(sc.gen))
        continue
      }
      if (at < floor) {
        why.set(s, 'its never-used bits ran out')
        repack(s, bump(sc.gen))
        continue
      }
      for (const f of must) f.offset = pins.has(keyOf(f)) ? pins.get(keyOf(f))! : mo[m.indexOf(f)]
      pref.forEach((f, i) => { if (po[i] === null) f.scope = X(s); else { f.scope = s; f.offset = po[i] } })
      sc.low = at
      continue
    }
    if (base.layout !== null) continue          // nothing new here
    let avail = sc.low - used - must.reduce((n, f) => n + f.bits, 0)
    if (avail < 0) {
      why.set(s, 'its never-used bits ran out')
      repack(s, bump(sc.gen))
      continue
    }
    for (const f of pref) {
      if (f.bits <= avail) { f.scope = s; avail -= f.bits } else f.scope = X(s)
    }
    for (const f of added) if (f.scope === s && f.offset === null) { sc.low -= f.bits; f.offset = sc.low }
  }
  const xrepack = (xs: string, gen: number) => {
    const sc = st.scopes[xs]
    sc.gen = gen
    st.parked = st.parked.filter(f => f.scope !== xs)
    for (const f of fields) if (f.scope === xs && homes.has(keyOf(f))) goHome(f)
    const fs = fields.filter(f => f.scope === xs && !f.home).sort(byKey)
    const end = xpack(base, xs, fs, [], pins)
    if (end === null) throw new ModError(`the +Drive mods' fields with an "offset" share ${xs} bits`)
    sc.low = end
    repacked.add(xs)
    if (fs.length || gen !== base.info(xs)[2])
      notes.push(`+Drive ${xs} storage repacked (generation ${gen}), as ${why.get(xs)}: projects saved before load it at defaults`)
  }
  if (ext) {
    for (const xs of base.farScopes()) {        // the extension's, then (core-ar2 0.29) the cold ones
      const sc = st.scopes[xs]
      if (genTo.has(xs)) { xrepack(xs, genTo.get(xs)!); continue }
      const pend = fields.filter(f => f.scope === xs && f.offset === null).sort(byKey)
      const held = [...fields, ...st.parked].filter(f => f.scope === xs && f.offset !== null && !f.home) as Field[]
      const end = xpack(base, xs, pend, held, pins, undefined, sc.low)
      if (end === null) {                       // a pinned field on bits another holds or held
        why.set(xs, 'a field\'s "offset" is on bits another holds or held')
        xrepack(xs, bump(sc.gen))
        continue
      }
      sc.low = Math.max(sc.low, end)
    }
    const ends = () => Object.fromEntries(XSCOPES.map(xs => [xs, Math.max(base.ext!.used[xs],
      ...([...fields, ...st.parked] as Field[]).filter(f => f.scope === xs).map(f => f.offset + store.span(f)))]))
    let g = extGeo(base, ends())
    if (g !== null && g.sectors > base.ext!.sectors) {
      for (const xs of XSCOPES)
        if (!repacked.has(xs) && [...st.parked, ...fields].some(f => f.scope === xs)) {
          why.set(xs, 'the records outgrew a project\'s extension')
          xrepack(xs, bump(st.scopes[xs].gen))
        }
      g = extGeo(base, ends())
      if (g !== null && g.sectors > base.ext!.sectors)
        throw new ModError(`the +Drive mods need ${g.sectors} sectors of a project's extension; it has ${base.ext!.sectors}`)
    }
    const nw = fields.filter(f => isWide(f)).length, room = base.room[store.FIELDS_TABLE] ?? 0
    if (nw > room)
      throw new ModError(`the +Drive mods' wide fields, arrays and blobs need ${nw} entries of ${store.FIELDS_TABLE}; it has ${room} spare`)
    const pw = st.parked.filter(f => isWide(f))   // parked wide fields keep an entry too: past the room, the oldest go
    for (const f of pw.slice(0, Math.max(0, nw + pw.length - room))) {
      st.parked.splice(st.parked.indexOf(f), 1)
      dropped.add(keyOf(f))
      notes.push(`${f.mod} ${f.sym} (${f.scope}): parked, then dropped, as ${store.FIELDS_TABLE} has no entry left for it: its data is dropped`)
    }
  }
  back = new Set(added.filter(f => back.has(keyOf(f)) && !repacked.has(f.scope!)).map(keyOf))
  const parked = new Set(st.parked.map(keyOf))
  for (const f of gone) {
    const k = keyOf(f), w = wantF.get(k)
    if (dropped.has(k)) continue
    const sh = shapeOf(f)
    const sameKind = w !== undefined && w.scope === sh[0] && w.bits === sh[1] && (w.count ?? 0) === (f.count ?? 0)
      && (w.bytes ?? 0) === (f.bytes ?? 0)
    if (parked.has(k)) notes.push(`${f.mod} ${f.sym} (${f.scope}): parked; its bits and values are kept for when it comes back`)
    else notes.push(`${f.mod} ${f.sym} (${f.scope}): ${w === undefined ? 'parked, and its scope repacked'
      : sameKind && w.init !== (f.init ?? 0) ? 'changed its init'
      : w.pin !== undefined && w.pin !== f.offset && same(f, { ...w, pin: f.offset }) ? 'moved to its offset'
      : sameKind ? 'moved by its "inline"' : 'changed size'}, its data is dropped`)
  }
  for (const f of added) {
    if (back.has(keyOf(f))) notes.push(`${f.mod} ${f.sym}: back at bit ${f.offset} of ${f.scope} storage, with the values it had`)
    else if (f.home) notes.push(`${f.mod} ${f.sym}: at bit ${f.offset} of ${f.scope} storage, the place the flashed build keeps for it`)
    else if (XSCOPES.includes(f.scope!)) notes.push(`${f.mod} ${f.sym}: ${store.span(f)} bits in its ${store.baseScope(f.scope!)} extension record at bit ${f.offset}`)
    else if (CSCOPES.includes(f.scope!)) notes.push(`${f.mod} ${f.sym}: ${f.bytes} bytes in the ${store.baseScope(f.scope!)} part of a cold area at byte ${f.offset! / 8}`)
    else notes.push(`${f.mod} ${f.sym}: ${f.bits} bits of ${f.scope} storage at bit ${f.offset}`)
  }
  st.fields = (fields as Field[]).sort((a, b) => SCOPE_NUM[a.scope] - SCOPE_NUM[b.scope] || a.offset - b.offset)
  if (base.layout !== null) for (const s of SCOPES) {
    delete st.scopes[s].listed
    const n = base.namedBits(s, st.scopes[s].low)
    if (n) st.scopes[s].listed = n
  }
  const home = new Set(fields.filter(f => f.home).map(keyOf)), kept_ = new Set([...kept.map(keyOf), ...home])
  if (base.kinds.length) kindCodes(st, base, want, kept_, back, notes, home)
  else codes(st, base, want.locks, kept_, back, notes, home)
  ccs(st, base, want.ccs, new Set(fields.filter(f => store.baseScope(f.scope!) === 'kit').map(f => K(f.mod, f.sym))), notes)
  const scopeOf = new Map(fields.map(f => [K(f.mod, f.sym), store.baseScope(f.scope!)]))
  const placed = new Set(fields.filter(f => f.mod === base.core).map(f => f.sym))
  for (const k of [...want.lfos].sort((a, b) => cmpKey(unK(a), unK(b)))) {
    const sc = scopeOf.get(k)!
    if (!base.lfoDst(sc) && !placed.has(dstSym(sc))) {
      const [m, s] = unK(k)
      notes.push(`${m} ${s}: not an LFO destination on this build, which places no ${sc === 'sound' ? store.LOCK_DST : store.FX_LOCK_DST}`)
    }
  }
  st.id = layoutId(st, base)
  if (st.id !== oldId) {
    const ids: number[] = [], seen = new Set([st.id])
    for (const a of [oldId, ...st.ids]) if (!seen.has(a)) { seen.add(a); ids.push(a) }
    st.ids = ids.slice(0, MAX_IDS)
    notes.push(`layout ID ${hex8(st.id)} (from ${hex8(oldId)}, whose projects it still reads)`)
  }
  st.flashed_id = base.flashedId
  return new Placed(base, st, notes, want)
}

const keySort = (a: string, b: string) => cmpKey(unK(a), unK(b))

/** The next code no field ever had: nxt, while it is above the flashed build's highest; with a layout record the highest
 * from nxt down that neither the build nor .store has or keeps. 0 for none. drive_store._never_used. */
function neverUsed(base: Base, nxt: number, codes: Code[], freed: Code[], flashed: Set<number>, kind?: string): number {
  if (base.layout === null) return nxt > (flashed.size ? Math.max(...flashed) : base.firstCode - 1) ? nxt : 0
  const held = new Set([...flashed, ...[...codes, ...freed, ...base.layout.codes].filter(c => c.kind === kind).map(c => c.code)])
  for (let x = nxt; x >= base.firstCode; x--) if (!held.has(x)) return x
  return 0
}

/** The lock code the flashed build keeps for a field on its kept place, or null. drive_store._home_code. */
function homeCode(base: Base, k: string, home: Set<string>, codes: Code[], flashed: Set<number>, kind?: string): number | null {
  if (!home.has(k)) return null
  const held = new Set([...flashed, ...codes.filter(c => c.kind === kind).map(c => c.code)])
  return [...base.layout!.codes].reverse().find(c => K(c.mod, c.sym) === k && c.kind === kind && !held.has(c.code))?.code ?? null
}

function codes(st: State, base: Base, want: Set<string>, kept: Set<string>, back: Set<string>, notes: string[],
  home: Set<string>) {
  const flashed = base.codeSet()
  const out: Code[] = []
  let freed = st.freed_codes.filter(c => !flashed.has(c.code)).map(c => ({ ...c }))
  for (const c of st.freed_codes)
    if (flashed.has(c.code)) notes.push(`${c.mod} ${c.sym}: lock code ${c.code} is the flashed build's now`)
  for (const c of st.codes) {
    const k = K(c.mod, c.sym)
    if (flashed.has(c.code)) notes.push(`${c.mod} ${c.sym}: lock code ${c.code} is the flashed build's now`)
    else if (want.has(k) && kept.has(k)) out.push({ ...c })
    else {
      freed.push({ ...c })
      notes.push(`${c.mod} ${c.sym}: lock code ${c.code} kept for it while it is out`)
    }
  }
  const have = new Set(out.map(c => K(c.mod, c.sym)))
  let nxt = st.next_code as number
  for (const k of [...want].filter(k => !have.has(k)).sort(keySort)) {
    const [m, s] = unK(k)
    const same = freed.filter(c => K(c.mod, c.sym) === k)
    const own = back.has(k) ? null : homeCode(base, k, home, out, flashed)
    const nw = neverUsed(base, nxt, out, freed, flashed)
    let c: Code
    if (same.length && own === null && (back.has(k) || home.has(k))) {
      c = same.at(-1)!
      freed.splice(freed.indexOf(c), 1)
      notes.push(`${m} ${s}: back with lock code ${c.code}`)
    } else if (own !== null) {
      c = { mod: m, sym: s, code: own }
      notes.push(`${m} ${s}: lock code ${own}, which the flashed build keeps for it`)
    } else if (nw) {
      c = { mod: m, sym: s, code: nw }
      nxt = nw - 1
      notes.push(`${m} ${s}: lock code ${c.code}`)
    } else if (freed.length) {
      const old = freed.shift()!
      c = { mod: m, sym: s, code: old.code }
      notes.push(`${m} ${s}: lock code ${c.code} (was ${old.mod} ${old.sym}'s)`)
    } else {
      const used = new Set([...flashed, ...out.map(c => c.code)])
      const free: number[] = []
      for (let x = base.lastCode; x >= base.firstCode; x--) if (!used.has(x)) free.push(x)
      if (!free.length) throw new ModError('the +Drive mods have more lockable parameters than the build leaves codes')
      c = { mod: m, sym: s, code: free[0] }
      notes.push(`${m} ${s}: lock code ${c.code}`)
    }
    freed = freed.filter(d => K(d.mod, d.sym) !== k)
    out.push(c)
  }
  st.codes = out.sort((a, b) => a.code - b.code)
  st.freed_codes = freed
  st.next_code = Math.max(nxt, base.firstCode - 1)
}

/** codes() per track kind (the Analog Four MKII): each kind its own range; a code freed in one kind is given again
 *  only in that kind; a field whose kind changed is a new parameter. drive_store._kind_codes. */
function kindCodes(st: State, base: Base, want: Want, kept: Set<string>, back: Set<string>, notes: string[],
  home: Set<string>) {
  const flashed = Object.fromEntries(base.kinds.map(kd => [kd, base.kindCodes(kd)]))
  const of = (kd: string) => ({ synth: ' (synth tracks)', fx: ' (FX track)', cv: ' (CV track)' } as Record<string, string>)[kd]
  const out: Code[] = []
  let freed = st.freed_codes.filter(c => !flashed[c.kind!].has(c.code)).map(c => ({ ...c }))
  for (const c of st.freed_codes)
    if (flashed[c.kind!].has(c.code)) notes.push(`${c.mod} ${c.sym}: lock code ${c.code}${of(c.kind!)} is the flashed build's now`)
  for (const c of st.codes) {
    const k = K(c.mod, c.sym)
    if (flashed[c.kind!].has(c.code)) notes.push(`${c.mod} ${c.sym}: lock code ${c.code}${of(c.kind!)} is the flashed build's now`)
    else if (want.locks.has(k) && kept.has(k) && want.kind(k) === c.kind) out.push({ ...c })
    else {
      freed.push({ ...c })
      notes.push(`${c.mod} ${c.sym}: lock code ${c.code}${of(c.kind!)} kept for it while it is out`)
    }
  }
  const have = new Set(out.map(c => K(c.mod, c.sym)))
  const nxt = { ...(st.next_code as Record<string, number>) }
  for (const k of [...want.locks].filter(k => !have.has(k)).sort(keySort)) {
    const [m, s] = unK(k), kd = want.kind(k)
    const mine = freed.filter(c => c.kind === kd)
    const same = mine.filter(c => K(c.mod, c.sym) === k)
    const own = back.has(k) ? null : homeCode(base, k, home, out, flashed[kd], kd)
    const nw = neverUsed(base, nxt[kd], out, freed, flashed[kd], kd)
    let c: Code
    if (same.length && own === null && (back.has(k) || home.has(k))) {
      c = same.at(-1)!
      freed.splice(freed.indexOf(c), 1)
      notes.push(`${m} ${s}: back with lock code ${c.code}${of(kd)}`)
    } else if (own !== null) {
      c = { mod: m, sym: s, code: own, kind: kd }
      notes.push(`${m} ${s}: lock code ${own}${of(kd)}, which the flashed build keeps for it`)
    } else if (nw) {
      c = { mod: m, sym: s, code: nw, kind: kd }
      nxt[kd] = nw - 1
      notes.push(`${m} ${s}: lock code ${c.code}${of(kd)}`)
    } else if (mine.length) {
      const old = mine[0]
      freed.splice(freed.indexOf(old), 1)
      c = { mod: m, sym: s, code: old.code, kind: kd }
      notes.push(`${m} ${s}: lock code ${c.code}${of(kd)} (was ${old.mod} ${old.sym}'s)`)
    } else {
      const used = new Set([...flashed[kd], ...out.filter(c => c.kind === kd).map(c => c.code)])
      const free: number[] = []
      for (let x = base.lastCode; x >= base.firstCode; x--) if (!used.has(x)) free.push(x)
      if (!free.length) throw new ModError(`the +Drive mods have more lockable parameters than the build leaves codes on ${
        { synth: 'the synth tracks', fx: 'the FX track', cv: 'the CV track' }[kd]}`)
      c = { mod: m, sym: s, code: free[0], kind: kd }
      notes.push(`${m} ${s}: lock code ${c.code}${of(kd)}`)
    }
    freed = freed.filter(d => K(d.mod, d.sym) !== k)
    out.push(c)
  }
  st.codes = out.sort(codeOrder)
  st.freed_codes = freed
  st.next_code = Object.fromEntries(base.kinds.map(kd => [kd, Math.max(nxt[kd], base.firstCode - 1)]))
}

function ccs(st: State, base: Base, want: Set<string>, kits: Set<string>, notes: string[]) {
  const flashed = base.ccSet()
  const pool = [...base.pool].reverse().filter(cc => !flashed.has(cc))
  const room = base.room[store.CCS_TABLE] || 0
  const out: Cc[] = []
  const freed = st.freed_ccs.filter(c => !flashed.has(c.cc)).map(c => ({ ...c }))
  for (const c of st.ccs) {
    const k = K(c.mod, c.sym)
    if (flashed.has(c.cc)) notes.push(`${c.mod} ${c.sym}: CC ${c.cc} is the flashed build's now`)
    else if (want.has(k) && !(kits.has(k) && base.fxTaken.includes(c.cc))) out.push({ ...c })
    else {
      freed.push({ ...c })
      notes.push(`${c.mod} ${c.sym}: CC ${c.cc} kept for it until the unused CCs run out`)
    }
  }
  const used = new Set([...out.map(c => c.cc), ...freed.map(c => c.cc)])
  const unused = pool.filter(cc => !used.has(cc))
  const have = new Set(out.map(c => K(c.mod, c.sym)))
  for (const k of [...want].filter(k => !have.has(k)).sort(keySort)) {
    const [m, s] = unK(k)
    const ok = kits.has(k) ? (cc: number) => !base.fxTaken.includes(cc) : () => true
    const same = freed.filter(c => K(c.mod, c.sym) === k && ok(c.cc))
    const nw = unused.filter(ok)
    const old = freed.filter(c => ok(c.cc))
    if (out.length >= room) {
      notes.push(`${m} ${s}: no CC (the build's table ${store.CCS_TABLE} is full); it is on MIDI by its NRPN only`)
      continue
    }
    let c: Cc
    if (same.length) {
      c = same.at(-1)!
      freed.splice(freed.indexOf(c), 1)
      notes.push(`${m} ${s}: back with CC ${c.cc}`)
    } else if (nw.length) {
      unused.splice(unused.indexOf(nw[0]), 1)
      c = { mod: m, sym: s, cc: nw[0] }
      notes.push(`${m} ${s}: CC ${c.cc}`)
    } else if (old.length) {
      const o = old[0]
      freed.splice(freed.indexOf(o), 1)
      c = { mod: m, sym: s, cc: o.cc }
      notes.push(`${m} ${s}: CC ${c.cc} (was ${o.mod} ${o.sym}'s)`)
    } else {
      notes.push(`${m} ${s}: no CC left; it is on MIDI by its NRPN only`)
      continue
    }
    out.push(c)
  }
  st.ccs = out.sort((a, b) => a.cc - b.cc)
  st.freed_ccs = freed
}

// ---- a build that takes the +Drive's places ------------------------------------------------------------------

/** Is d decode()'s state, not reserve()'s summary (nor null or false)? drive_store.is_state. */
export const isState = (d: State | store.Drive | false | null | undefined): d is State =>
  typeof d === 'object' && d !== null && 'scopes' in d

/** Was the state (decode()'s) written under this lockfile's layout or an ancestor's? drive_store.knows. */
export const knows = (lock: store.Lock | null, st: State): boolean =>
  lock !== null && [lock.id, ...lock.ancestors].some(x => parseInt(x, 16) === st.flashed_id)

/** The ids of the mods whose data the state (decode()'s) holds places for, loaded or parked. drive_store.mods_of. */
export const modsOf = (st: State): string[] => [...new Set([...st.fields, ...st.parked].map(f => f.mod))].sort((a, b) => (a < b ? -1 : a > b ? 1 : 0))

export const NO_CARRY = 'the +Drive\'s mod data does not carry over to this build: '

/** Freed fields with no name over the bits a..b of a scope: bits the loader gave out for a field since forgotten.
 * drive_store._pieces. */
function pieces(xs: string, a: number, b: number): Field[] {
  const out: Field[] = [], far = FAR.includes(xs)
  while (a < b) {
    if (far && a % 8 === 0 && b - a >= 8) {
      const n = Math.min(Math.floor((b - a) / 8), store.MAX_BLOB)
      out.push({ mod: '', sym: '', scope: xs, offset: a, bits: 8, bytes: n })
      a += 8 * n
    } else {
      const n = Math.min(b - a, store.MAX_BITS, far ? 8 - a % 8 : store.MAX_BITS)
      out.push({ mod: '', sym: '', scope: xs, offset: a, bits: n })
      a += n
    }
  }
  return out
}

/** A build given what the unit's +Drive keeps (st, decode()'s): the lockfile with each place the loader gave out as a
 * freed field's, so a mod now built in takes its place back with its values (store.allocate), and with .store's layout
 * IDs as ancestors; lock codes, pool ids and machine slots likewise. -> [the lockfile, or null: not carried over; what
 * the lockfile's "drive" keeps; notes]. lock is not changed. drive_store.carry has the rules. */
export function carry(lock0: store.Lock | null, st: State, devKey: string, core: string | null = null):
  [store.Lock | null, store.Drive, string[]] {
  const keep = reserve(st)
  const no = (why: string): [null, store.Drive, string[]] =>
    [null, keep, [NO_CARRY + why]]
  if (lock0 === null) return no('it is a new lockfile, not the one of the build the .store was written under')
  store.checkLock(lock0, devKey)
  const lock = JSON.parse(JSON.stringify(lock0)) as store.Lock
  const ids = [lock.id, ...lock.ancestors].map(x => parseInt(x, 16))
  if (!knows(lock, st))
    return no(`its .store was written under a build with layout ID ${hex8(st.flashed_id)}, which this lockfile does not know`)
  const ks = store.kinds(devKey)
  if (kinded(st) !== ks.length > 0) return no('its .store is another device\'s')
  const held = [...st.parked, ...st.fields]
  const cap: Record<string, number> = { ...store.capacity(devKey, lock.split, core),
    ...Object.fromEntries(XSCOPES.map(xs => [xs, EXT_ROOM])), ...COLD_ROOM }
  for (const [s, sc] of Object.entries(st.scopes)) {
    const gen = lock.generation[s] ?? sc.fgen
    if (gen !== sc.fgen && !(gen === sc.gen && tookOver(ids, st))) return no(`the build repacked its ${s} storage`)
    if (FAR.includes(s) && !(s in lock.generation) && sc.low && !store.extSpec(devKey, core))
      return no('its core keeps no extension storage')
  }
  const all = [...lock.fields, ...lock.freed]
  const mine = new Set(all.map(fkey))
  const fresh = held.filter(f => !mine.has(fkey(f)))
  const listed = Object.fromEntries(Object.keys(st.scopes).map(s => [s, spans(all.filter(f => f.scope === s))]))
  for (const f of fresh) {
    const a = f.offset, b = a + store.span(f)
    if (b > cap[f.scope] || listed[f.scope].some(([x, y]) => a < y && x < b))
      return no(`the build gave the ${f.scope} bits of ${f.mod} ${f.sym} to another field`)
  }
  const lost: Field[] = []
  for (const [s, sc] of Object.entries(st.scopes)) {
    const far = FAR.includes(s)
    const lo = far ? lock.next[s] ?? 0 : sc.low, hi = far ? sc.low : cap[s]
    if (!far) {
      const n = namedFrom(all.filter(f => f.scope === s), lo)
      const own = held.filter(f => f.scope === s && mine.has(fkey(f))).reduce((t, f) => t + f.bits, 0)
      if (n - own > (sc.listed ?? 0)) return no(`the build gave ${s} bits to a field that the Drive Loader had given out`)
    }
    let at = lo
    for (const [a, b] of [...[...listed[s], ...spans(fresh.filter(f => f.scope === s))].sort(bySpan), [hi, hi]]) {
      if (Math.min(a, hi) > at) lost.push(...pieces(s, at, Math.min(a, hi)))
      at = Math.max(at, b)
    }
  }
  // the lockfile: the live generations, and .store's fields after its own freed ones, the live ones last, so of a name
  // they are the newest
  for (const [scopes, spec] of [[XSCOPES, store.extSpec], [CSCOPES, store.coldSpec]] as const)
    if (scopes[0] in st.scopes && !(scopes[0] in lock.generation) && ([...fresh, ...lost].some(f => scopes.includes(f.scope))
      || (spec(devKey, core) && scopes.some(s => st.scopes[s].gen !== st.scopes[s].fgen))))
      for (const s of scopes) { lock.generation[s] = st.scopes[s].gen; lock.next[s] = 0 }
  for (const [s, sc] of Object.entries(st.scopes)) if (s in lock.generation) lock.generation[s] = sc.gen
  const again = new Set(held.map(fkey)), isNew = new Set(fresh)
  const old = new Map(lock.freed.map(f => [fkey(f), f]))
  lock.freed = [...lock.freed.filter(f => !again.has(fkey(f))), ...lost,
    ...held.filter(f => old.has(fkey(f)) || isNew.has(f)).map(f => {
      if (old.has(fkey(f))) return old.get(fkey(f))!
      const { key: _k, home: _h, ...g } = f
      return g
    })]
  for (const f of [...fresh, ...lost]) lock.next[f.scope] = Math.max(lock.next[f.scope], f.offset + store.span(f))
  if ('xsound' in lock.generation) lock.elekloader_store = Math.max(lock.elekloader_store, 3)
  if ('cproject' in lock.generation) lock.elekloader_store = Math.max(lock.elekloader_store, 4)
  if (fresh.some(f => f.init)) lock.elekloader_store = Math.max(lock.elekloader_store, 2)
  if (Object.values(lock.generation).some(g => !g)) lock.elekloader_store = store.FORMAT
  // its lock codes
  const codes = [...st.freed_codes, ...st.codes]
  if (codes.length) {
    const first = store.codeRange(devKey)[0]
    lock.codes ??= []
    lock.next_code ??= ks.length ? Object.fromEntries(ks.map(k => [k, first])) : first
    const slot = (c: Code) => (c.kind ?? '') + '\0' + c.code
    const have = new Map([...lock.codes, ...(lock.freed_codes ?? [])].map(c => [slot(c), c]))
    const ours = codes.filter(c => ckey(have.get(slot(c)) ?? c) === ckey(c))
    const took = new Set(ours.map(ckey)), live = new Set(lock.codes.map(ckey)), names_ = new Set(held.map(keyOf))
    // of a field's, the newest last: .store's where it has the field, else the lockfile's
    const has = new Set([...st.codes, ...st.freed_codes.filter(c => names_.has(keyOf(c)))].map(ckey))
    const add = ours.filter(c => !live.has(ckey(c))).map(c => ({ ...c }))
    const freed = lock.freed_codes ?? [], freedK = new Set(freed.map(ckey))
    lock.freed_codes = [...add.filter(c => !has.has(ckey(c)) && !freedK.has(ckey(c))),
      ...freed.filter(c => !(took.has(ckey(c)) && has.has(ckey(c)))), ...add.filter(c => has.has(ckey(c)))]
    for (const c of ours) {
      if (typeof lock.next_code === 'object') lock.next_code[c.kind!] = Math.max(lock.next_code[c.kind!], c.code + 1)
      else lock.next_code = Math.max(lock.next_code, c.code + 1)
    }
    const rest = (v: number[], kind?: string) => v.filter(x => !ours.some(c => c.code === x && (kind === undefined || c.kind === kind)))
    keep.codes = Array.isArray(keep.codes) ? rest(keep.codes)
      : Object.fromEntries(Object.entries(keep.codes).map(([k, v]) => [k, rest(v, k)]))
  }
  // its ids from pools and its machine slots, where no flashed mod holds them
  const ps = [...st.freed_pool_ids ?? [], ...st.pool_ids ?? []]
  if (ps.length) {
    const at = (r: store.PoolId) => r.pool + '\0' + r.id, same = (r: store.PoolId) => JSON.stringify([r.pool, r.mod, r.index, r.id])
    const busy = new Set((lock.pool_ids ?? []).map(at))
    const took = ps.filter(r => !busy.has(at(r))).map(r => ({ ...r }))
    const tookK = new Set(took.map(same)), tookAt = new Set(took.map(at))
    lock.pool_ids ??= []
    lock.freed_pool_ids = [...(lock.freed_pool_ids ?? []).filter(r => !tookK.has(same(r))), ...took]
    const left = Object.entries(keep.pool_ids ?? {}).map(([p, v]) => [p, v.filter(x => !tookAt.has(p + '\0' + x))] as [string, number[]])
      .filter(([, v]) => v.length)
    delete keep.pool_ids
    if (left.length) keep.pool_ids = Object.fromEntries(left)
  }
  const ms = [...st.freed_machines ?? [], ...st.machines ?? []]
  if (ms.length) {
    const same = (r: store.Machine) => JSON.stringify([r.mod, r.index, r.slot, r.knobs])
    const busy = new Set((lock.machines ?? []).map(r => r.slot))
    const took = ms.filter(r => !busy.has(r.slot)).map(r => ({ ...r }))
    const tookK = new Set(took.map(same)), tookAt = new Set(took.map(r => r.slot))
    lock.machines ??= []
    lock.freed_machines = [...(lock.freed_machines ?? []).filter(r => !tookK.has(same(r))), ...took]
    const left = (keep.machines ?? []).filter(x => !tookAt.has(x))
    delete keep.machines
    if (left.length) keep.machines = left
  }
  // the lockfile's own IDs down to the build .store was written under, then KEEP_OWN more: the list is cut (drive_store.carry)
  const head = [...ids.slice(0, ids.indexOf(st.flashed_id)).filter(x => x !== st.id).slice(0, store.MAX_ANCESTORS - 2), st.flashed_id]
  const own = [...new Set(ids)].filter(x => !head.includes(x) && x !== st.id)
  const anc = [...new Set([...head, ...own.slice(0, KEEP_OWN), ...st.ids, ...ids])].filter(x => x !== st.id).slice(0, store.MAX_ANCESTORS - 1)
  lock.ancestors = anc.map(store.idStr)
  lock.id = store.idStr(st.id)
  const n = new Set(held.map(keyOf)).size
  const notes = [`the +Drive's mod data carries over: ${n} field${n === 1 ? '' : 's'} keep${n === 1 ? 's' : ''} the place${n === 1 ? '' : 's'} the Drive Loader gave`]
  const dropped = own.filter(x => !anc.includes(x) && !st.ids.includes(x))
  if (dropped.length)
    notes.push(`the lockfile keeps ${store.MAX_ANCESTORS} earlier layout IDs, so ${dropped.map(store.idStr).join(', ')} dropped off: `
      + `what was saved under ${dropped.length === 1 ? 'it' : 'them'} and not since may load mod data at defaults`)
  return [lock, keep, notes]
}
