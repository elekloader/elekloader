// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Iced-Cream, irpina and the elekloader contributors.
// Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
// Mod storage: the lockfile and the allocator (docs/ADAPTING.md, "Mod storage"). Ported from elekloader's store.py
// (GPL-2.0-or-later): the same lockfile, the same places for the same fields, the same messages.
//
// A core that keeps mod storage (core-ar2 0.2) imports `__store_gen`. Mods declare fields in their mod.json
// ("storage": [{"sym", "scope", "bits"}]) and the linker gives each field's symbol a descriptor: its scope in bits
// 28..31, its width in bits 22..27 and its bit offset in bits 0..21. The lockfile keeps every field where it was from
// one build to the next; a freed field that comes back takes its old place, any other new or resized field takes bits
// no field has used, a scope that runs out is repacked under a new generation, and any change gives the lockfile its
// new layout's ID (a hash of the layout) with the old one kept as an ancestor. A sound field declared with
// "lock": true also gets a lock code, 42..127 (core-ar2 0.8), kept in "codes", "freed_codes" and "next_code", keys a
// lockfile has only once a build had a lockable field. A lockable field declared with "cc": true also gets a CC from the
// device's pool, kept in "ccs" and "freed_ccs" by the field whatever its place or code, and not part of the layout ID.
// A lockable field declared with "lfo": true is also an LFO destination: its code has LFO_FLAG in core_lock_codes, and
// a build with one places the core's own field core_lfo_dst. A lockable field declared with "smooth": false jumps where the
// core smooths the others (core-ar2 0.9): its code has SMOOTH_OFF in core_lock_codes, not part of the layout ID either.
// A lockable field declared with "mod": true is also a velocity and aftertouch destination (core-ar2 0.9): its code has
// ROUTE_FLAG in core_lock_codes, and a route keeps the code in its own byte, so it needs no room. On the Analog Four
// MKII (core-a4mk2 0.5) codes are numbered per track kind, 0x70..0x7f each (synth: a sound field; FX: a kit field; CV: a
// kit field declared "track": "cv"): each code entry has its "kind", "next_code" is one per kind, the kind is part of
// the layout ID, and a CV field's code has CV_FLAG in core_lock_codes.
// A field declared with "init": N (core-ar2 0.10) reads N where its bits are zero: the core keeps value ^ init. The
// lockfile keeps the init with the field ("init", only when not 0; format 2) and it is part of the layout ID, so a
// field whose init changes is a new field. Its descriptor carries its slot in core_field_inits (1..63) in bits
// 16..21, which no offset needs (no scope keeps 2^16 bits).
// A field declared with "handle": true (core-ar2 0.11) holds a mod's handle on something kept elsewhere, 0 for none:
// placed, kept and read like any field, not in the lockfile and not part of the layout ID. The linker gives the core
// the table core_handles, each handle field's descriptor in the lockfile's order. A handle has no "lock" and no init.
// A mod that declares "knobs": n (core-ar2 0.13) gets a run of n knob ids from the device's first mod id up (knobs),
// kept in "knobs", "freed_knobs" and "next_knob" so screens and test sheets stay the same; not stored data, so not part
// of the layout ID. A mod keeps its run while its count stays, gets it back when it returns, keeps its first id when
// a new count has room there, and otherwise takes never-used ids past every other run; freed runs are given out again
// only when the never-used ids run out.
// Nothing here is random.
import { sha } from './bytes.ts'
import { ModError, cmpVersions, int } from './elemod.ts'
import { dumps as pyDumps, repr, str } from './py.ts'

export const FORMAT = 5                        // 2 for a field's init (core-ar2 0.10), 3 for extension fields (0.28),
                                               // 4 for cold blobs (0.29), 5 for a far scope at generation 0
                                               // (drivestore.carry: what a build with none of its fields has)
export const SCOPES = ['sound', 'kit', 'global', 'track', 'pattern', 'project'] as const
export type Scope = typeof SCOPES[number]
/** core-ar2 0.28: each scope's extension, records in raw eMMC beside the project. */
export const XSCOPES = SCOPES.map(s => 'x' + s)
export const SCOPE_NUM: Record<string, number> = Object.fromEntries([...SCOPES, ...XSCOPES].map((s, i) => [s, i + 1]))
/** core-ar2 0.29: cold blobs' scopes, the project's and a global slot's part of a cold area (mods/core-ar2/cold.c).
 * Their numbers only order the lockfile: a cold field's FIELDS_TABLE entry carries its x scope's (KIND_COLD). */
export const CSCOPES = ['cproject', 'cglobal']
export const COLD_OF = ['project', 'global']    // the item scopes a field may be "cold" in
SCOPE_NUM.cproject = 14
SCOPE_NUM.cglobal = 15
export const EXT_SYM = '__ext_ram'             // a core that keeps extension storage imports it (core-ar2 0.28)
/** The core's own handle fields: the item's record in its scope's extension (a pattern's holds its tracks'). */
export const EXT_HANDLES: Record<string, string> = { sound: 'core_xh_sound', kit: 'core_xh_kit', pattern: 'core_xh_pattern' }
export const EXT_HANDLE_OF: Record<string, string> = { xsound: 'sound', xkit: 'kit', xtrack: 'pattern', xpattern: 'pattern' }
/** The project's stamp: an ID and a save counter, inline in the project's bytes, which the extension's header repeats. */
export const EXT_STAMP: [string, number][] = [['core_x_id', 32], ['core_x_count', 32]]
/** Where the core's own extension fields sit: each handle at bit 0 of its scope, the stamp at the project's bits 0..63. */
export const EXT_PINS: Record<string, number> = { core_xh_sound: 0, core_xh_kit: 0, core_xh_pattern: 0, core_x_id: 0, core_x_count: 32 }
export const EXT_PAYLOAD = 504                 // each 512 B sector's bytes before its 8 B footer
export const EXT_RUN = 128                     // sectors core-ar2 writes in one call (ext.h EXT_RUN): their staging after the clip
export const EXT_SECTORS = 4061                // a slot's 2 MiB less its 2 header copies and 34 map sectors (ext.h EXT_SLOTSEC)
const X_ROOM = (EXT_SECTORS - 1) * EXT_PAYLOAD * 8   // an extension record's room: the shared budget's
export const EXT_GEO_SYMS = ['__xsz1', '__xszg', '__xszp', '__xsz3', '__xgen1', '__xgen2']
export const COLD_PAYLOAD = 500                // (0.29) a cold data sector's bytes before its 12 B footer
export const COLD_GEO_SYMS = ['__xcold1', '__xcold2']   // (0.29) the cold layout (symbols)
export const SAMPLE_SLOTS = 127                // (0.30) a sample-scope field's elements: one a project sample slot
export const SAMPLE_FLAG = 1 << 23             // (0.30) in a FIELDS_TABLE entry: the field is keyed by sample slot,
                                               // an array's element width in bits 0..5
export const SAMPLE_IDS = 'core_sample_ids'    // (0.30) the core's blob: a header, then each slot's 16-byte identity
export const SAMPLE_IDS_BYTES = 16 * (SAMPLE_SLOTS + 1)
export const SCENE_ELEMS = 12                  // (0.28) a scene- or perf-scope field's elements: one a scene or performance
export const SCENE_FLAG = 1 << 22             // (0.28) in a FIELDS_TABLE entry: an array of a kit keyed by scene,
export const PERF_FLAG = 1 << 21              // or by performance; the element width in bits 0..5
export const STEP_ELEMS = 64                   // (core-a4mk2 0.14) a step-scope field's elements: one a step of its track
export const STEP_FLAG = 1 << 20              // (core-a4mk2 0.14) in a FIELDS_TABLE entry: an array of a track keyed by step
export const SCENE_SCOPES: Record<string, number> = { scene: SCENE_FLAG, perf: PERF_FLAG, step: STEP_FLAG }
export const MAX_SCENE_FIELDS = 32            // (0.28) scene- and perf-scope fields a build keeps, each (scenekeep.c SK_MAX)
export const SCENE_SYM = 'core_scene_moved'   // (0.28) a core that keeps scene- and perf-scope fields exports it
export const PERF_SYM = 'core_perf_moved'     // (core-a4mk2 0.14) a core that keeps perf-scope fields only exports it
export const STEP_SYM = 'core_step_moved'     // (core-a4mk2 0.14) a core that keeps step-scope fields exports it
export const MAX_ANCESTORS = 15
export const MAX_BITS = 32
export const MAX_COUNT = 1 << 16                // an array's elements at most (core-ar2 0.28)
export const MAX_BLOB = 1 << 21                 // a byte blob's bytes at most: the 2 MiB (core-ar2 0.28)
export const GEN_SYMS = ['__store_gen', '__store_gen2']
export const IDS_TABLE = 'core_store_ids'
export const CODES_TABLE = 'core_lock_codes'
export const CCS_TABLE = 'core_lock_ccs'
export const LOCK_DST = 'core_lfo_dst'
export const FX_LOCK_DST = 'core_fx_lfo_dst'   // core-ar2 0.9: the FX LFO's code, a kit field
export const LFO_FLAG = 0x100                  // in core_lock_codes: the field is an LFO destination
export const SMOOTH_OFF = 0x200                // in core_lock_codes: the field's value jumps (core-ar2 0.9)
export const ROUTE_FLAG = 0x400                // in core_lock_codes: a velocity/aftertouch destination (core-ar2 0.9)
export const CV_FLAG = 0x800                   // in core_lock_codes: a kit field of the CV track (core-a4mk2 0.5)
const FIRST_CODE = 42, LAST_CODE = 127         // a device's codes unless its spec says others
export const INITS_TABLE = 'core_field_inits'  // core-ar2 0.10: the fields' inits, by slot
export const HANDLES_TABLE = 'core_handles'    // core-ar2 0.11: the handle fields' descriptors
export const MOVES_TABLE = 'core_ext_moves'    // core-ar2 0.28: where moved fields were (moveEntries)
export const FIELDS_TABLE = 'core_ext_fields'  // core-ar2 0.28: the fields a descriptor can't place (fieldEntries)
export const SC_TABLE = 13                     // a descriptor's scope for them: bits 0..15 index FIELDS_TABLE
export const WIDE = 1 << 16                    // an extension field's first bit from here on is wide
export const MOVES_KEY = 'moves'               // the lockfile's moves (moves): not part of the layout
export const MAX_MOVES = 256
export const KNOB_TOP = 0xFFFF                 // the last knob id: page knob lists hold 16 bits (abs16)
export const MAX_INITS = 63                           // slots 1..63, in the descriptor's bits 16..21
const LOCK_SCOPES = ['sound', 'kit']
const KIND_NAMES: Record<string, string> = { synth: 'the synth tracks', fx: 'the FX track', cv: 'the CV track' }

export type Field = { mod: string; sym: string; scope: string; offset: number; bits: number; init?: number; count?: number; bytes?: number }
export type Lock = {
  elekloader_store: number; device: string; id: string; ancestors: string[]
  split: { track: number; pattern: number }; generation: Record<string, number>; next: Record<string, number>
  fields: Field[]; freed: Field[]
  codes?: Code[]; freed_codes?: Code[]; next_code?: number | Record<string, number>
  ccs?: Cc[]; freed_ccs?: Cc[]
  knobs?: Knob[]; freed_knobs?: Knob[]; next_knob?: number
  machines?: Machine[]; freed_machines?: Machine[]
  pool_ids?: PoolId[]; freed_pool_ids?: PoolId[]
  drive?: Drive
  moves?: Move[]
}
/** Where a moved field was (core-ar2 0.28): its old scope, offset and width, that scope's generation then, the split
 * then. store._moves. */
export type Move = { mod: string; sym: string; scope: string; offset: number; bits: number; generation: number
  split: { track: number; pattern: number } }
export type PoolId = { pool: string; mod: string; index: number; id: number }
/** What the unit's +Drive keeps (store.py, "drive"; drivestore.reserve): its live layout ID, each scope's low mark,
 * and the codes and CCs its fields and parked fields hold. Not stored data: not part of the layout ID. */
export type Drive = { id: string; low: Record<string, number>; codes: number[] | Record<string, number[]>; ccs: number[]; pool_ids?: Record<string, number[]>
  machines?: number[] }
export const DRIVE_KEY = 'drive'
export type Knob = { mod: string; first: number; count: number }
export type Machine = { mod: string; index: number; slot: number; knobs: number }
export type Code = { mod: string; sym: string; code: number; kind?: string }
export type Cc = { mod: string; sym: string; cc: number }
export type Decl = [string, string, string, number]          // mod id, sym, scope, bits

type Cold = { from: string; core: string; room: Record<string, number> }
type Ext = { from: string; tracks: number; kitSounds: number; trackCopies: number; room: Record<string, number>; handleBits: Record<string, number>; records: Record<string, number> }
type Spec = { fixed: Record<string, number>; coreFixed: [string, Record<string, number>][]; live: Record<string, number>; store: number; items: Record<string, number>; split: { track: number; pattern: number }; ccs?: number[]; lockDst?: number; fxLockDst?: number; fxCcsTaken?: number[]; codes?: [number, number]; kinds?: string[]; noLfo?: boolean; ext?: Ext; cold?: Cold }
const range = (a: number, b: number) => Array.from({ length: b - a }, (_, i) => a + i)
const DEVICES: Record<string, Spec> = {
  'analog-rytm-mk2': {
    fixed: { sound: 24, kit: 64, global: 40 },
    coreFixed: [['0.3', { sound: 56 }]],      // from that core's version on (0.3: OS 1.74 only)
    live: { track: 512, pattern: 512 },        // the most the split can give an item
    store: 4352 - 10,                           // bytes after the header
    items: { track: 129 * 13, pattern: 129 },
    split: { track: 2, pattern: 4 },            // a new lockfile's
    // the CCs no table of stock's maps on a track's channel and that are not the performances' (0x401de1f4), in the
    // order fields get them
    ccs: [8, 9, ...range(48, 64), ...range(65, 70), 84, 85, ...range(110, 117), 119],
    lockDst: 7,                                 // core_lfo_dst: a code - 41, 0 for none
    fxLockDst: 7,                               // core_fx_lfo_dst (core-ar2 0.9): the same, for the FX LFO
    // of the pool, the CCs stock maps on the FX channel (0x413dcb14): a kit field (the FX track's) gets none of them
    fxCcsTaken: [84, 85],
    // core-ar2 0.28: the extension, in raw eMMC beside each project slot (mods/core-ar2/ext.c). The scopes share its
    // 2 MiB, which is also a record's own limit (extGeometry refuses a layout past it; a field past a descriptor's 16-bit
    // offset is a wide one, FIELDS_TABLE). The handle's width per scope that has one: 2**bits - 1
    // records
    ext: {
      from: '0.28', tracks: 13, kitSounds: 12, trackCopies: 0,
      room: { xsound: X_ROOM, xkit: X_ROOM, xglobal: X_ROOM, xtrack: X_ROOM, xpattern: X_ROOM, xproject: X_ROOM },
      handleBits: { sound: 12, kit: 9, pattern: 8 },
      // the records each keeps: as many as a project's items can name at once (store.py's 'records')
      records: { sound: 2 * 128 * 12 + 128 + 2 * 12, kit: 2 * 128 + 2, pattern: 1 + 128 + 2 },
    },
    // core-ar2 0.29: cold blobs, in an eMMC area of 1,256 data sectors per slot and working state
    // (mods/core-ar2/cold.h): the project's part is the first 1,000, each global slot's 64 of the rest
    cold: { from: '0.29', core: 'core-ar2', room: { cproject: 1000 * COLD_PAYLOAD * 8, cglobal: 64 * COLD_PAYLOAD * 8 } },
  },
  'analog-four-mk2': {                          // core-a4mk2 (mods/core-a4mk2/store.c)
    fixed: { sound: 32, kit: 128, global: 64 },
    coreFixed: [],
    live: { track: 512, pattern: 512 },
    store: 4352 - 10,
    items: { track: 129 * 6, pattern: 129 },
    split: { track: 2, pattern: 4 },
    // core-a4mk2 0.5: codes per track kind (stock's synth, FX and CV parameter tables), 0x70..0x7f each; every source is
    // a destination of a "mod" field, so no "lfo"
    codes: [0x70, 0x7f],
    kinds: ['synth', 'fx', 'cv'],
    noLfo: true,
    // core-a4mk2 0.5: the CCs no table of stock's maps on a track's channel (the synth kind's and the controller kinds'
    // MISC, TRACK and PERF, nor bank select 0 and 32, from the records at 0x40186af4), those the FX and CV kinds map
    // first, so the synth tracks' fields take them before the CCs every kind leaves free
    ccs: [12, 13, 14, 15, 28, 29, 30, 31, 35, 36, 37, 39, 40, 41, 42, 43, 44, 45, 46, 47, 60, 61, 62, 63, 96, 97, 100, 101],
    // of the pool, the CCs the FX (12..14, 28..31) or CV (12..15) tables map: a kit field gets none of them
    fxCcsTaken: [12, 13, 14, 15, 28, 29, 30, 31],
    // core-a4mk2 0.14: the extension (its own ext.c, built with 6 tracks a pattern and an 11-bit sound handle: the
    // sound keeps 32 inline bits), each project slot's at 20000000 + n x 2 MiB; the scopes share it as on the Rytm,
    // and keep the records a project's items name at once: 4 sounds a kit. Its RAM keeps 2 track records more: a
    // copied track's and the record its paste replaced (extio.c's track copy and paste)
    ext: {
      from: '0.14', tracks: 6, kitSounds: 4, trackCopies: 2,
      room: { xsound: X_ROOM, xkit: X_ROOM, xglobal: X_ROOM, xtrack: X_ROOM, xpattern: X_ROOM, xproject: X_ROOM },
      handleBits: { sound: 11, kit: 9, pattern: 8 },
      records: { sound: 2 * 128 * 4 + 128 + 2 * 4, kit: 2 * 128 + 2, pattern: 1 + 128 + 2 },
    },
    // core-a4mk2 0.15: cold blobs, in its own cold.c's areas from 30000000 (mods/core-a4mk2/cold.h): the same
    // area layout as core-ar2 0.29's, the project's part the first 1,000 data sectors, each global slot's 64
    cold: { from: '0.15', core: 'core-a4mk2', room: { cproject: 1000 * COLD_PAYLOAD * 8, cglobal: 64 * COLD_PAYLOAD * 8 } },
  },
}

export const supports = (devKey: string) => Object.hasOwn(DEVICES, devKey)

/** The bits of core_lfo_dst on the device, 0 where the core keeps none. store.lock_dst_bits. */
export function lockDstBits(devKey: string): number {
  return spec(devKey).lockDst ?? 0
}

/** The bits of core_fx_lfo_dst on the device, 0 where the core keeps none. store.fx_lock_dst_bits. */
export function fxLockDstBits(devKey: string): number {
  return spec(devKey).fxLockDst ?? 0
}

/** -> [the device's CC pool in the order fields get them, the CCs of it a kit field gets none of]. store.cc_pool. */
export function ccPool(devKey: string): [number[], number[]] {
  const sp = spec(devKey)
  return [[...(sp.ccs ?? [])], [...(sp.fxCcsTaken ?? [])]]
}

/** -> [first, last] lock code on the device. store.code_range. */
export function codeRange(devKey: string): [number, number] {
  return spec(devKey).codes ?? [FIRST_CODE, LAST_CODE]
}

/** -> the device's track kinds that number codes apart, or [] where one range serves every track. store.kinds. */
export function kinds(devKey: string): string[] {
  return spec(devKey).kinds ?? []
}

/** A lockable field's kind on the device: null where codes have no kinds. store.kind_of. */
export function kindOf(devKey: string, scope: string | undefined, cv: boolean): string | null {
  if (!kinds(devKey).length) return null
  return baseScope(scope ?? '') === 'sound' ? 'synth' : cv ? 'cv' : 'fx'
}

/** The lockable fields' flags the device can't take; scopes: mod\0sym -> scope. Throws '<mod>: storage field ...'.
 * store.check_flags. */
export function checkFlags(devKey: string, scopes: Map<string, string>, lfos: [string, string][] = [], routes: [string, string][] = [],
  cvs: [string, string][] = [], ccs: [string, string][] = []): void {
  const sp = spec(devKey)
  const sorted = (ks: [string, string][]) => [...ks].sort((a, b) => cmpStr(a[0], b[0]) || cmpStr(a[1], b[1]))
  for (const [m, sy] of sorted(lfos))
    if (sp.noLfo) throw new ModError(`${m}: storage field ${repr(sy)}: on the ${devKey} every modulation source can target a "mod" field; "lfo" is the Analog Rytm MKII's`)
  for (const [m, sy] of sorted(routes))
    if (baseScope(scopes.get(m + '\0' + sy) ?? '') === 'kit' && !kinds(devKey).length)
      throw new ModError(`${m}: storage field ${repr(sy)}: a kit field (the FX track's) cannot be a velocity or aftertouch destination: the FX track has no routes`)
  for (const [m, sy] of sorted(cvs))
    if (!kinds(devKey).includes('cv')) throw new ModError(`${m}: storage field ${repr(sy)}: the ${devKey} has no CV track`)
  for (const [m, sy] of sorted(ccs))
    if (!sp.ccs?.length) throw new ModError(`${m}: storage field ${repr(sy)}: the ${devKey} keeps no CCs for mod parameters`)
}

function spec(devKey: string): Spec {
  if (!Object.hasOwn(DEVICES, devKey)) throw new ModError(`the ${devKey} has no mod storage`)
  return DEVICES[devKey]
}

/** The device's extension (core-ar2 0.28) with a core of that version (null: the newest), or null. store.ext_spec. */
export function extSpec(devKey: string, core: string | null = null): Ext | null {
  const x = spec(devKey).ext
  if (!x || core !== null && cmpVersions(core, x.from) < 0) return null
  return x
}

/** The device's cold blobs (core-ar2 0.29, core-a4mk2 0.15) with a core of that version (null: the newest), or null. store.cold_spec. */
export function coldSpec(devKey: string, core: string | null = null): Cold | null {
  const x = spec(devKey).cold
  if (!x || core !== null && cmpVersions(core, x.from) < 0) return null
  return x
}

/** An extension or cold scope's item scope ('xsound' -> 'sound', 'cproject' -> 'project'); an item scope as it is.
 * store.base_scope. */
export function baseScope(scope: string): string {
  return XSCOPES.includes(scope) || CSCOPES.includes(scope) ? scope.slice(1) : scope
}

/** store._scopes. */
function scopesGen(gen: Record<string, number>): readonly string[] {
  const x = Object.hasOwn(gen, 'xsound'), c = Object.hasOwn(gen, 'cproject')
  return x || c ? [...SCOPES, ...(x ? XSCOPES : []), ...(c ? CSCOPES : [])] : SCOPES
}

/** The scopes a lockfile keeps: SCOPES, then XSCOPES once it holds extension fields, then CSCOPES once it holds cold
 * blobs. store.scopes_of. */
export function scopesOf(lock: { generation?: Record<string, number> }): readonly string[] {
  return scopesGen(lock.generation ?? {})
}

/** -> {scope: bits} for a split, with a core of that version (null: the newest core's room). store.capacity. */
export function capacity(devKey: string, split: { track: number; pattern: number }, core: string | null = null): Record<string, number> {
  const sp = spec(devKey)
  const cap: Record<string, number> = { ...sp.fixed }
  for (const [v, f] of sp.coreFixed) if (core === null || cmpVersions(core, v) >= 0) Object.assign(cap, f)
  cap.track = 8 * split.track
  cap.pattern = 8 * split.pattern
  cap.project = 8 * (sp.store - sp.items.track * split.track - sp.items.pattern * split.pattern)
  if (sp.ext) Object.assign(cap, sp.ext.room)
  if (sp.cold) Object.assign(cap, sp.cold.room)
  return cap
}

/** The oldest core after `core` that gives `scope` the newest core's room, for a message: a version that exists, so the
 * message stays true on an OS that core is not made for (whose refusal then says so). store._room_core. */
function roomCore(devKey: string, split: { track: number; pattern: number }, scope: string, core: string): string | null {
  const most = capacity(devKey, split)[scope]
  for (const [v] of [...spec(devKey).coreFixed].sort((a, b) => cmpVersions(a[0], b[0])))
    if (cmpVersions(v, core) > 0 && capacity(devKey, split, v)[scope] === most) return v
  return null
}

const isDict = (v: unknown): v is Record<string, any> => typeof v === 'object' && v !== null && !Array.isArray(v) && !(v instanceof Uint8Array)
const whole = (v: unknown): v is number => typeof v === 'number' && Number.isInteger(v)
export const idStr = (v: number) => '0x' + (v >>> 0).toString(16).padStart(8, '0')
const sameKeys = (d: Record<string, any>, keys: readonly string[]) => {
  const k = Object.keys(d)
  return k.length === keys.length && keys.every(x => Object.hasOwn(d, x))
}

export function idVal(s: unknown, what: string): number {
  const v = int(s, 'lockfile: ' + what)
  if (!(v > 0 && v <= 0xFFFFFFFF)) throw new ModError(`lockfile: ${what} ${repr(s)} is not a 32-bit ID other than 0`)
  return v
}

/** A mod document's "storage" -> the syms of its lockable fields, in order. parseDecls checks the rest. */
export function parseLocks(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.lock === true).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields that are LFO destinations, in order. */
export function parseLfos(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.lfo === true).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields declared "smooth": false, in order. */
export function parseRough(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.smooth === false).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields declared "mod": true (velocity and aftertouch destinations), in
 * order. */
export function parseRoutes(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.mod === true).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields declared "track": "cv" (core-a4mk2 0.5), in order. */
export function parseCvs(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.track === 'cv').map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields with a CC, in order. */
export function parseCcs(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.cc === true).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> {sym: init} of its fields with an init other than 0. parseDecls checks the rest. */
export function parseInits(m: Record<string, any>): Map<string, number> {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return new Map(st.filter((f: unknown) => isDict(f) && f.init).map((f: Record<string, any>) => [f.sym, f.init]))
}

/** A mod document's "storage" -> {sym: offset} of its fields with an "offset" (their pinned first bit).
 * store.parse_offsets. */
export function parseOffsets(m: Record<string, any>): Map<string, number> {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return new Map(st.filter((f: unknown) => isDict(f) && Object.hasOwn(f, 'offset')).map((f: Record<string, any>) => [f.sym, f.offset]))
}

/** A mod document's "storage" -> the syms of its fields declared "handle": true, in order. store.parse_handles. */
export function parseHandles(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.handle === true).map((f: Record<string, any>) => f.sym)
}

export const PREFER = 'prefer'
export type Where = boolean | typeof PREFER

/** A mod document's "storage" -> {sym: where it goes where the core keeps extension storage (core-ar2 0.28)}: true,
 * the item's own spare bits ("inline": true, refused without room); false, its extension record ("inline": false);
 * PREFER, the spare bits while they have room, else the extension (the key absent, or "inline": "prefer"; place).
 * store.parse_inline. */
export function parseInline(m: Record<string, any>): Map<string, Where> {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return new Map(st.filter((f: unknown) => isDict(f)).map((f: Record<string, any>) =>
    [f.sym, Object.hasOwn(f, 'inline') ? f.inline : PREFER] as [string, Where]))
}

/** A mod document's "storage" -> {sym: bytes} of its byte blobs ("bytes", core-ar2 0.28). store.parse_blobs. */
export function parseBlobs(m: Record<string, any>): Map<string, number> {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return new Map(st.filter((f: unknown) => isDict(f) && Object.hasOwn(f, 'bytes')).map((f: Record<string, any>) => [f.sym, f.bytes] as [string, number]))
}

/** A mod document's "storage" -> [sym] of its cold blobs ("cold": true, core-ar2 0.29). store.parse_cold. */
export function parseCold(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.cold === true).map((f: Record<string, any>) => f.sym)
}

/** A mod document's "storage" -> the syms of its fields placed only on request ("on_request": true), in order.
 * store.parse_on_request. */
export function parseOnRequest(m: Record<string, any>): string[] {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return st.filter((f: unknown) => isDict(f) && f.on_request === true).map((f: Record<string, any>) => f.sym)
}

export const REQUEST = /^([A-Za-z0-9][A-Za-z0-9_.-]*):([A-Za-z_][A-Za-z0-9_]*)$/

/** A mod document's "storage_requests" -> [mod id, sym][] of the "on_request" fields it asks for, each once, in order:
 * "mod-id:sym" each. store.parse_requests. */
export function parseRequests(m: Record<string, any>): [string, string][] {
  const rq = Object.hasOwn(m, 'storage_requests') ? m.storage_requests : []
  if (!Array.isArray(rq)) throw new ModError('"storage_requests" is a list of "mod-id:sym"')
  const out: [string, string][] = []
  for (const r of rq) {
    const g = typeof r === 'string' ? REQUEST.exec(r) : null
    if (g === null) throw new ModError(`storage request ${repr(r)}: a request is "mod-id:sym", a mod's id and its field's C name`)
    if (!out.some(([a, b]) => a === g[1] && b === g[2])) out.push([g[1], g[2]])
  }
  return out
}

/** The ids of the mods with a field in the lockfile `now` that `lock` (null: no lockfile) has no live field for.
 * store.gained. */
export function gained(lock: Lock | null, now: Lock | null): Set<string> {
  const had = new Set((lock?.fields ?? []).map(f => `${f.mod} ${f.sym}`))
  return new Set((now?.fields ?? []).filter(f => !had.has(`${f.mod} ${f.sym}`)).map(f => f.mod))
}

/** The "on_request" fields no mod asks for: mods [mod id, on_request syms, requests][]; flashed: more requests, the
 * flashed build's (a +Drive set). -> a set of `${mod id} ${sym}`. A request for a field that is not there, or not
 * "on_request", asks for nothing. store.unrequested. */
export function unrequested(mods: [string, string[], [string, string][]][], flashed: [string, string][] = []): Set<string> {
  const asked = new Set(flashed.map(([a, b]) => a + ' ' + b))
  for (const [, , rq] of mods) for (const [a, b] of rq) asked.add(a + ' ' + b)
  const out = new Set<string>()
  for (const [mid, on] of mods) for (const sym of on) if (!asked.has(mid + ' ' + sym)) out.add(mid + ' ' + sym)
  return out
}

/** A mod document -> [a copy whose "storage" has each scene-, perf- or step-scope field ("scope": "scene" or "perf",
 * core-ar2 0.28; "step", core-a4mk2 0.14) as the array it is laid out as: a kit array of 12, scene or performance n's
 * element at n, or a track array of 64, step n's element at n; {sym: 'scene', 'perf' or 'step'} of those fields]. The
 * document itself when it has none. store.expand_scenes. */
/** A storage field with "steps": true (a track field, or one with no scope) -> the same field as "scope": "step",
 * which it is an alias of; any other field unchanged. store._steps_alias. */
function stepsAlias(f: unknown): unknown {
  if (!isDict(f) || !Object.hasOwn(f, 'steps')) return f
  if (f.steps !== true || !['track', 'step'].includes(f.scope ?? 'track'))
    throw new ModError(`storage field ${repr(f.sym ?? null)}: "steps": true is "scope": "step" (a track field, one element a step)`)
  const { steps: _, ...rest } = f
  return { ...rest, scope: 'step' }
}

export function expandScenes(m: Record<string, any>): [Record<string, any>, Map<string, string>] {
  const raw = isDict(m) && Object.hasOwn(m, 'storage') ? m.storage : null
  const st = Array.isArray(raw) ? raw.map(stepsAlias) : raw
  const per = (f: unknown) => isDict(f) && typeof f.scope === 'string' && Object.hasOwn(SCENE_SCOPES, f.scope)
  if (!Array.isArray(st) || !st.some(per)) return [m, new Map()]
  const out: unknown[] = [], syms = new Map<string, string>()
  for (const f of st) {
    if (!per(f)) { out.push(f); continue }
    if (['count', 'bytes', 'lock', 'handle', 'offset'].some(k => Object.hasOwn(f, k)) || f.inline === true)
      throw new ModError(`storage field ${repr(f.sym ?? null)}: a ${f.scope}-scope field ("scope": "${f.scope}") has one element a ${f.scope === 'perf' ? 'performance' : f.scope}: no "count", "bytes" or "offset", not lockable, a handle or inline`)
    out.push(f.scope === 'step' ? { ...f, scope: 'track', count: STEP_ELEMS } : { ...f, scope: 'kit', count: SCENE_ELEMS })
    syms.set(f.sym, f.scope)
  }
  return [{ ...m, storage: out }, syms]
}

/** A mod document's "storage" -> {sym: elements} of its arrays ("count", core-ar2 0.28). store.parse_counts. */
/** A mod document -> [a copy whose "storage" has each sample-scope field ("scope": "sample", core-ar2 0.29) as the
 * project-scope field it is laid out as: "bits" an array of 127 ("count"), "bytes" a blob of 127 times its bytes, slot
 * n's element or part at n - 1; the syms of those fields]. The document itself when it has none. store.expand_samples. */
export function expandSamples(m: Record<string, any>): [Record<string, any>, string[]] {
  const st = isDict(m) && Object.hasOwn(m, 'storage') ? m.storage : null
  if (!Array.isArray(st) || !st.some((f: unknown) => isDict(f) && f.scope === 'sample')) return [m, []]
  const out: unknown[] = [], syms: string[] = []
  for (const f of st) {
    if (!isDict(f) || f.scope !== 'sample') { out.push(f); continue }
    if (['count', 'lock', 'handle', 'offset'].some(k => Object.hasOwn(f, k)) || f.inline === true)
      throw new ModError(`storage field ${repr(f.sym ?? null)}: a sample-scope field ("scope": "sample") has one element a sample slot: no "count" or "offset", not lockable, a handle or inline`)
    const g: Record<string, any> = { ...f, scope: 'project' }
    if (Object.hasOwn(f, 'bytes')) {
      if (!whole(f.bytes) || !(1 <= f.bytes && f.bytes <= Math.floor(MAX_BLOB / SAMPLE_SLOTS)))
        throw new ModError(`storage field ${repr(f.sym ?? null)}: a sample-scope blob has "bytes" (1 to ${Math.floor(MAX_BLOB / SAMPLE_SLOTS)} a slot)`)
      g.bytes = f.bytes * SAMPLE_SLOTS
    } else g.count = SAMPLE_SLOTS
    out.push(g)
    syms.push(f.sym)
  }
  return [{ ...m, storage: out }, syms]
}

export function parseCounts(m: Record<string, any>): Map<string, number> {
  const st = Object.hasOwn(m, 'storage') && Array.isArray(m.storage) ? m.storage : []
  return new Map(st.filter((f: unknown) => isDict(f) && Object.hasOwn(f, 'count')).map((f: Record<string, any>) => [f.sym, f.count] as [string, number]))
}

/** A mod document's "storage" -> [sym, scope, bits][]. */
export function parseDecls(m: Record<string, any>): [string, string, number][] {
  const out: [string, string, number][] = []
  const seen = new Set<string>()
  const st = Object.hasOwn(m, 'storage') ? m.storage : []
  if (!Array.isArray(st)) throw new ModError('"storage" is a list of fields')
  for (const f of st) {
    if (!isDict(f) || Object.keys(f).some(k => !['sym', 'scope', 'bits', 'lock', 'cc', 'lfo', 'smooth', 'mod', 'track', 'init', 'handle', 'offset', 'inline', 'count', 'bytes', 'cold', 'on_request'].includes(k)))
      throw new ModError('a storage field is {"sym", "scope", "bits"}, and "lock" for a lockable one')
    for (const k of ['lock', 'cc', 'lfo', 'smooth', 'mod', 'handle', 'inline', 'cold', 'on_request'])
      if (Object.hasOwn(f, k) && typeof f[k] !== 'boolean' && !(k === 'inline' && f[k] === PREFER))
        throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: "${k}" is true or false${k === 'inline' ? ', or "prefer"' : ''}`)
    if (f.cc && !f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: only a lockable field ("lock": true) can have a CC`)
    if (f.lfo && !f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: only a lockable field ("lock": true) can be an LFO destination`)
    if (f.mod && !f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: only a lockable field ("lock": true) can be a velocity or aftertouch destination`)
    if (Object.hasOwn(f, 'smooth') && !f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: only a lockable field ("lock": true) is smoothed`)
    if (f.on_request && f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: a field placed on request ("on_request": true) is not lockable`)
    if (f.handle && f.lock)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: a handle ("handle": true) is not a parameter: it cannot be lockable`)
    if (f.handle && f.init)
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: a handle ("handle": true) has no init: 0 is none`)
    if (f.lock && !LOCK_SCOPES.includes(f.scope))
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: only ${LOCK_SCOPES.join(' and ')} fields can be lockable`)
    if (Object.hasOwn(f, 'track') && (f.track !== 'cv' || f.scope !== 'kit' || !f.lock))
      throw new ModError(`storage field ${repr(Object.hasOwn(f, 'sym') ? f.sym : null)}: "track" is "cv", on a lockable kit field (the CV track's)`)
    const sym = Object.hasOwn(f, 'sym') ? f.sym : null
    const scope = Object.hasOwn(f, 'scope') ? f.scope : null
    let bits = Object.hasOwn(f, 'bits') ? f.bits : null
    if (f.cold && (!Object.hasOwn(f, 'bytes') || !COLD_OF.includes(scope)))
      throw new ModError(`storage field ${repr(sym)}: a cold blob ("cold": true) is a byte blob ("bytes") in ${COLD_OF.join(' or ')} scope`)
    if (Object.hasOwn(f, 'bytes')) {     // a byte blob (core-ar2 0.28): bytes, not bits
      if (Object.hasOwn(f, 'bits') || !whole(f.bytes) || !(f.bytes >= 1 && f.bytes <= MAX_BLOB))
        throw new ModError(`storage field ${repr(sym)}: a byte blob has "bytes" (1 to ${MAX_BLOB}) and no "bits"`)
      if (['lock', 'handle', 'init', 'count'].some(k => Object.hasOwn(f, k)) || f.inline === true)
        throw new ModError(`storage field ${repr(sym)}: a byte blob ("bytes") is kept in the extension record of its item, and has no init, count or lock and is not a handle`)
      if (Object.hasOwn(f, 'offset') && whole(f.offset) && f.offset % 8)
        throw new ModError(`storage field ${repr(sym)}: the offset of a byte blob is on a byte (a multiple of 8)`)
      bits = 8
    }
    if (typeof sym !== 'string' || !sym || !/^[A-Za-z_][A-Za-z0-9_]*$/.test(sym))
      throw new ModError(`storage field ${repr(sym)}: "sym" is a C name`)
    if (!(SCOPES as readonly unknown[]).includes(scope))
      throw new ModError(`storage field ${sym}: scope ${repr(scope)} (${SCOPES.join(', ')})`)
    if (!whole(bits) || !(bits >= 1 && bits <= MAX_BITS))
      throw new ModError(`storage field ${sym}: bits ${repr(bits)} (1 to ${MAX_BITS})`)
    if (Object.hasOwn(f, 'init') && (!whole(f.init) || !(f.init >= 0 && f.init < 2 ** bits)))
      throw new ModError(`storage field ${sym}: init ${repr(f.init)} (0 to ${2 ** bits - 1}, what its ${bits} bits hold)`)
    if (Object.hasOwn(f, 'count') && (!whole(f.count) || !(f.count >= 1 && f.count <= MAX_COUNT)))
      throw new ModError(`storage field ${sym}: count ${repr(f.count)} (the elements of an array, 1 to ${MAX_COUNT})`)
    if (Object.hasOwn(f, 'count') && (f.lock || f.handle || f.inline === true))
      throw new ModError(`storage field ${sym}: an array ("count") is kept in the extension record of its item, and is not lockable or a handle`)
    if (Object.hasOwn(f, 'offset') && (!whole(f.offset) || f.offset < 0))
      throw new ModError(`storage field ${sym}: offset ${repr(f.offset)} (its first bit in the scope, 0 or more)`)
    if (seen.has(sym)) throw new ModError(`storage field ${sym} is declared twice`)
    seen.add(sym)
    out.push([sym, scope as string, bits])
  }
  return out
}

const cmpStr = (a: string, b: string) => (a < b ? -1 : a > b ? 1 : 0)
const byField = (a: Field, b: Field) => SCOPE_NUM[a.scope] - SCOPE_NUM[b.scope] || a.offset - b.offset || a.bits - b.bits
  || cmpStr(a.mod, b.mod) || cmpStr(a.sym, b.sym)

/** A layout's ID: the first 4 bytes of a SHA-256 of everything that says where data sits (not the ID or the
 * ancestors), other than 0. Freed fields count: their bits still hold their values, which a field coming back reads.
 * store.layout_id. */
export function layoutId(lock: Lock): number {
  const what: unknown[] = [lock.elekloader_store, lock.device, [lock.split.track, lock.split.pattern],
    // the extension's scopes count only where there are any: older IDs stay
    scopesOf(lock).map(s => lock.generation[s]), scopesOf(lock).map(s => lock.next[s])]
  for (const k of ['fields', 'freed'] as const)
    what.push([...lock[k]].sort(byField).map(f => [f.scope, f.offset, f.bits, f.mod, f.sym, ...(f.init ? [f.init] : []),
      ...(f.count ? [['count', f.count]] : []), ...(f.bytes ? [['bytes', f.bytes]] : [])]))
  if (lock.codes?.length || lock.freed_codes?.length) {   // a lockfile with no codes keeps its ID
    const nc = lock.next_code
    if (isDict(nc)) {                                        // codes per track kind (core-a4mk2 0.5): the kind counts
      const ks = kinds(lock.device)
      what.push([ks.map(k => nc[k]), ...(['codes', 'freed_codes'] as const).flatMap(k =>
        [...lock[k]!].sort((a, b) => ks.indexOf(a.kind!) - ks.indexOf(b.kind!) || a.code - b.code).map(c => [c.code, c.mod, c.sym, c.kind]))])
    } else
      what.push([nc, ...(['codes', 'freed_codes'] as const).flatMap(k =>
        [...lock[k]!].sort((a, b) => a.code - b.code).map(c => [c.code, c.mod, c.sym]))])
  }
  return parseInt(sha(new TextEncoder().encode(pyDumps(what))).slice(0, 8), 16) || 1
}

export function fresh(devKey: string): Lock {
  const sp = spec(devKey)
  const lock: Lock = {
    elekloader_store: 1, device: devKey, id: '', ancestors: [], split: { ...sp.split },
    generation: Object.fromEntries(SCOPES.map(s => [s, 1])), next: Object.fromEntries(SCOPES.map(s => [s, 0])),
    fields: [], freed: [],
  }
  lock.id = idStr(layoutId(lock))
  return lock
}

/** Validate a lockfile's shape. Throws ModError. */
export function checkLock(lock: unknown, devKey: string): asserts lock is Lock {
  if (!isDict(lock)) throw new ModError('lockfile: not a JSON object')
  const v = Object.hasOwn(lock, 'elekloader_store') ? lock.elekloader_store : null
  if (!whole(v)) throw new ModError('lockfile: not an elekloader storage lockfile')
  if (v > FORMAT) throw new ModError(`lockfile: format ${v} is newer than this elekloader (${FORMAT}): update elekloader`)
  if (v < 1) throw new ModError(`lockfile: format ${repr(v)}`)
  const device = Object.hasOwn(lock, 'device') ? lock.device : null
  if (device !== devKey) throw new ModError(`lockfile: made for the ${device === null ? 'None' : str(device)}, not the ${devKey}`)
  idVal(Object.hasOwn(lock, 'id') ? lock.id : null, 'id')
  const anc = Object.hasOwn(lock, 'ancestors') ? lock.ancestors : []
  if (!Array.isArray(anc)) throw new ModError('lockfile: "ancestors" is a list')
  for (const a of anc) idVal(a, 'ancestor')
  const sp = lock.split
  if (!isDict(sp) || !sameKeys(sp, ['track', 'pattern']) || !Object.values(sp).every(x => whole(x) && x >= 0))
    throw new ModError('lockfile: "split" gives bytes per track and per pattern')
  const cap = capacity(devKey, sp as Lock['split'])
  const s0 = spec(devKey)
  if (cap.project < 0 || 8 * sp.track > s0.live.track || 8 * sp.pattern > s0.live.pattern)
    throw new ModError(`lockfile: the split ${sp.track}/${sp.pattern} does not fit the store`)
  const sc: readonly string[] = isDict(lock.generation) ? scopesGen(lock.generation) : SCOPES
  if (sc.some(s => XSCOPES.includes(s)) && (v < 3 || !s0.ext))
    throw new ModError(`lockfile: extension scopes in a lockfile of format ${v}, or for a device with no extension`)
  if (sc.some(s => CSCOPES.includes(s)) && (v < 4 || !s0.cold))
    throw new ModError(`lockfile: cold scopes in a lockfile of format ${v}, or for a device with no cold blobs`)
  for (const k of ['generation', 'next']) {
    const d = lock[k]
    if (!isDict(d) || !sameKeys(d, sc) || !sc.every(s => whole(d[s])))
      throw new ModError(`lockfile: "${k}" gives a number per scope`)
  }
  for (const s of sc) {
    const low = v >= 5 && (XSCOPES.includes(s) || CSCOPES.includes(s)) ? 0 : 1
    if (!(lock.generation[s] >= low && lock.generation[s] <= 255)) throw new ModError(`lockfile: generation ${repr(lock.generation[s])} of ${s}`)
    if (!(lock.next[s] >= 0 && lock.next[s] <= cap[s])) throw new ModError(`lockfile: next bit ${repr(lock.next[s])} of ${s}`)
  }
  for (const k of ['fields', 'freed']) {
    const fs = lock[k]
    if (!Array.isArray(fs)) throw new ModError(`lockfile: "${k}" is a list`)
    for (const f of fs) {
      const hasInit = isDict(f) && Object.hasOwn(f, 'init'), hasCount = isDict(f) && Object.hasOwn(f, 'count')
      const hasBytes = isDict(f) && Object.hasOwn(f, 'bytes')
      if (!isDict(f) || !sameKeys(f, ['mod', 'sym', 'scope', 'offset', 'bits', ...(hasInit ? ['init'] : []), ...(hasCount ? ['count'] : []), ...(hasBytes ? ['bytes'] : [])])
        || (hasCount && (!XSCOPES.includes(f.scope) || !whole(f.count) || f.count < 1 || f.count > MAX_COUNT))
        || (CSCOPES.includes(f.scope) && !hasBytes)
        || (hasBytes && (!XSCOPES.includes(f.scope) && !CSCOPES.includes(f.scope) || !whole(f.bytes) || f.bytes < 1 || f.bytes > MAX_BLOB || f.bits !== 8
          || hasCount || hasInit || !whole(f.offset) || f.offset % 8))
        || typeof f.mod !== 'string'
        || typeof f.sym !== 'string' || !(sc as readonly unknown[]).includes(f.scope) || !whole(f.offset) || f.offset < 0
        || !whole(f.bits) || !(f.bits >= 1 && f.bits <= MAX_BITS)
        || (hasInit && (v < 2 || !whole(f.init) || !(f.init > 0 && f.init < 2 ** f.bits))))
        throw new ModError(`lockfile: a bad entry in "${k}"`)
      if (k === 'fields' && !(f.offset >= 0 && f.offset <= lock.next[f.scope] - span(f)))
        throw new ModError(`lockfile: field ${f.sym} of ${f.mod} lies past its scope's used bits`)
    }
  }
  if (['codes', 'freed_codes', 'next_code'].some(k => Object.hasOwn(lock, k))) {
    const [first, last] = codeRange(devKey)
    const ks = kinds(devKey)
    const nc = lock.next_code
    if (ks.length) {                            // one range a track kind (core-a4mk2 0.5)
      if (!isDict(nc) || !sameKeys(nc, ks) || !ks.every(k => whole(nc[k]) && nc[k] >= first && nc[k] <= last + 1))
        throw new ModError(`lockfile: "next_code" ${repr(Object.hasOwn(lock, 'next_code') ? nc : null)}`)
    } else if (!whole(nc) || !(nc >= first && nc <= last + 1))
      throw new ModError(`lockfile: "next_code" ${repr(Object.hasOwn(lock, 'next_code') ? nc : null)}`)
    const seen = new Set<string>()
    for (const k of ['codes', 'freed_codes']) {
      const cs = lock[k]
      if (!Array.isArray(cs)) throw new ModError(`lockfile: "${k}" is a list`)
      for (const c of cs) {
        if (!isDict(c) || !sameKeys(c, ks.length ? ['mod', 'sym', 'code', 'kind'] : ['mod', 'sym', 'code']) || typeof c.mod !== 'string'
          || typeof c.sym !== 'string' || (ks.length && !ks.includes(c.kind)) || !whole(c.code)
          || !(c.code >= first && c.code < (ks.length ? (nc as Record<string, number>)[c.kind] : (nc as number)))
          || seen.has(`${c.kind}\0${c.code}`))
          throw new ModError(`lockfile: a bad entry in "${k}"`)
        seen.add(`${c.kind}\0${c.code}`)
      }
    }
    const placed = new Map((lock.fields as Field[]).filter(f => LOCK_SCOPES.includes(baseScope(f.scope)))
      .map(f => [f.mod + '\0' + f.sym, baseScope(f.scope)]))
    if ((lock.codes as Code[]).some(c => !placed.has(c.mod + '\0' + c.sym)))
      throw new ModError('lockfile: a code for a field that is not a placed sound or kit field')
    if (ks.length && (lock.codes as Code[]).some(c => (placed.get(c.mod + '\0' + c.sym) === 'sound') !== (c.kind === 'synth')))
      throw new ModError("lockfile: a code of a kind its field's scope does not have")
  }
  if (Object.hasOwn(lock, 'ccs') || Object.hasOwn(lock, 'freed_ccs')) {
    const pool = spec(devKey).ccs ?? [], seen = new Set<number>()
    for (const k of ['ccs', 'freed_ccs']) {
      const cs = lock[k]
      if (!Array.isArray(cs)) throw new ModError(`lockfile: "${k}" is a list`)
      for (const c of cs) {
        if (!isDict(c) || !sameKeys(c, ['mod', 'sym', 'cc']) || typeof c.mod !== 'string' || typeof c.sym !== 'string'
          || !whole(c.cc) || !pool.includes(c.cc) || seen.has(c.cc))
          throw new ModError(`lockfile: a bad entry in "${k}"`)
        seen.add(c.cc)
      }
    }
    const kits = new Set((lock.fields as Field[]).filter(f => baseScope(f.scope) === 'kit').map(f => f.mod + '\0' + f.sym))
    const fxTaken = spec(devKey).fxCcsTaken ?? []
    if ((lock.ccs as Cc[]).some(c => kits.has(c.mod + '\0' + c.sym) && fxTaken.includes(c.cc)))
      throw new ModError('lockfile: a kit field with a CC stock uses on the FX channel')
    const coded = new Set(((lock.codes ?? []) as Code[]).map(c => c.mod + '\0' + c.sym))
    if ((lock.ccs as Cc[]).some(c => !coded.has(c.mod + '\0' + c.sym)))
      throw new ModError('lockfile: a CC for a field that has no lock code')
  }
  if (Object.hasOwn(lock, DRIVE_KEY)) checkDrive(lock[DRIVE_KEY], devKey)
  if (Object.hasOwn(lock, MOVES_KEY)) {
    const ms = lock[MOVES_KEY] as unknown
    if (v < 3 || !Array.isArray(ms) || ms.length > MAX_MOVES)
      throw new ModError(`lockfile: "${MOVES_KEY}" is a list of at most ${MAX_MOVES}, in format 3`)
    const keys = ['mod', 'sym', 'scope', 'offset', 'bits', 'generation', 'split']
    for (const m of ms as any[]) {
      if (!isDict(m) || !sameKeys(m, keys) || typeof m.mod !== 'string' || typeof m.sym !== 'string'
        || !SCOPES.includes(m.scope) || !whole(m.offset) || !(m.offset >= 0 && m.offset < 1 << 16)
        || !whole(m.bits) || !(m.bits >= 1 && m.bits <= MAX_BITS)
        || !whole(m.generation) || !(m.generation >= 1 && m.generation <= 255)
        || !isDict(m.split) || !sameKeys(m.split, ['track', 'pattern'])
        || !Object.values(m.split).every((x: any) => whole(x) && x >= 0 && x <= 255))
        throw new ModError(`lockfile: a bad entry in "${MOVES_KEY}"`)
    }
  }
  checkKnobs(lock)
  checkMachines(lock)
  checkPoolIds(lock)
}

function checkPoolIds(lock: Record<string, any>): void {
  if (!['pool_ids', 'freed_pool_ids'].some(k => Object.hasOwn(lock, k))) return
  const seen = new Set<string>(), ids = new Set<string>()
  for (const k of ['pool_ids', 'freed_pool_ids']) {
    const rs = lock[k]
    if (!Array.isArray(rs)) throw new ModError(`lockfile: "${k}" is a list`)
    for (const r of rs) {
      if (!isDict(r) || !sameKeys(r, ['pool', 'mod', 'index', 'id']) || typeof r.pool !== 'string' || typeof r.mod !== 'string'
        || !['index', 'id'].every(x => whole(r[x]))
        || (k === 'pool_ids' && (seen.has(r.pool + '\0' + r.mod + '\0' + r.index) || ids.has(r.pool + '\0' + r.id))))
        throw new ModError(`lockfile: a bad entry in "${k}"`)
      if (k === 'pool_ids') { seen.add(r.pool + '\0' + r.mod + '\0' + r.index); ids.add(r.pool + '\0' + r.id) }
    }
  }
}

/** Give each mod in want (mod id -> n) n ids of the pool named pool, span = [first, last], in lock (changed in place;
 * {} for a build without a lockfile). Never an id in taken (the ids flashed modules hold, for the +Drive's); a new id
 * skips those in avoid (the unit's +Drive's, for a flashed build) until no other is left. down: new ids from the top
 * down (the +Drive's). -> [mod id -> [id, ...], notes]. Throws ModError, with .mod the mod that got none.
 * store.pool_ids. */
export function poolIds(lock: Partial<Lock>, pool: string, want: Map<string, number>, span: [number, number],
  taken: Iterable<number> = [], avoid: Iterable<number> = [], down = false): [Map<string, number[]>, string[]] {
  const [first, last] = span
  const tk = new Set(taken)
  const av = new Set([...avoid].filter(v => !tk.has(v)))
  const ids: number[] = []
  if (down) for (let v = last; v >= first; v--) ids.push(v)
  else for (let v = first; v <= last; v++) ids.push(v)
  const mine = (lock.pool_ids ?? []).filter(r => r.pool === pool)
  const freed0 = (lock.freed_pool_ids ?? []).filter(r => r.pool === pool)
  if (!want.size && !mine.length && !freed0.length) return [new Map(), []]
  const notes: string[] = [], held: PoolId[] = []
  let freed: PoolId[] = []
  for (const r of mine) {
    if (r.index < (want.get(r.mod) ?? 0) && first <= r.id && r.id <= last && !tk.has(r.id)) held.push({ ...r })
    else if (tk.has(r.id)) notes.push(`${r.mod}: id ${r.id} of pool ${pool} given up: a flashed mod holds it`)
    else {
      freed.push({ ...r })
      notes.push(`${r.mod}: id ${r.id} of pool ${pool} freed, kept for it until the unused ids run out`)
    }
  }
  freed.push(...freed0.filter(r => first <= r.id && r.id <= last && !tk.has(r.id)).map(r => ({ ...r })))
  const kept = new Set(held.map(r => r.mod + '\0' + r.index))
  const hint = ', which the +Drive holds: the Drive Loader gives its mod another'
  for (const mod of [...want.keys()].sort(cmpStr)) {
    for (let i = 0; i < want.get(mod)!; i++) {
      if (kept.has(mod + '\0' + i)) continue
      const heldIds = new Set([...held.map(r => r.id), ...tk])
      const back = freed.filter(r => r.mod === mod && r.index === i && !heldIds.has(r.id))
      freed = freed.filter(r => !(r.mod === mod && r.index === i))
      let at: number
      if (back.length) {
        at = back[back.length - 1].id
        notes.push(`${mod}: id ${at} of pool ${pool} back${av.has(at) ? hint : ''}`)
      } else {
        const busy = new Set([...heldIds, ...av, ...freed.map(r => r.id)])
        let fit = ids.filter(v => !busy.has(v))
        if (!fit.length && freed.length) {
          notes.push(`pool ${pool}: ids freed by ${[...new Set(freed.map(r => r.mod))].sort(cmpStr).join(', ')} given out again`)
          freed = []
          fit = ids.filter(v => !heldIds.has(v) && !av.has(v))
        }
        if (!fit.length) {
          fit = ids.filter(v => !heldIds.has(v))
          if (fit.length) notes.push(`${mod}: id ${fit[0]} of pool ${pool}${hint}; no other is left`)
        }
        if (!fit.length) {
          const e = new ModError(`${mod} asks for more ids from the pool ${pool} than it has free (${first}..${last})`)
          ;(e as ModError & { mod?: string }).mod = mod     // the +Drive linker refuses that mod (drive.ts)
          throw e
        }
        at = fit[0]
        if (!av.size || !av.has(at)) notes.push(`${mod}: id ${at} of pool ${pool}`)
      }
      held.push({ pool, mod, index: i, id: at })
    }
  }
  lock.pool_ids = [...(lock.pool_ids ?? []).filter(r => r.pool !== pool), ...held]
    .sort((a, b) => cmpStr(a.pool, b.pool) || a.id - b.id)
  lock.freed_pool_ids = [...(lock.freed_pool_ids ?? []).filter(r => r.pool !== pool), ...freed]
  const out = new Map<string, number[]>()
  for (const r of [...held].sort((a, b) => cmpStr(a.mod, b.mod) || a.index - b.index)) {
    if (!out.has(r.mod)) out.set(r.mod, [])
    out.get(r.mod)!.push(r.id)
  }
  return [out, notes]
}

function checkMachines(lock: Record<string, any>): void {
  if (!['machines', 'freed_machines'].some(k => Object.hasOwn(lock, k))) return
  const seen = new Set<string>(), slots = new Set<number>()
  for (const k of ['machines', 'freed_machines']) {
    const ms = lock[k]
    if (!Array.isArray(ms)) throw new ModError(`lockfile: "${k}" is a list`)
    for (const r of ms) {
      if (!isDict(r) || !sameKeys(r, ['mod', 'index', 'slot', 'knobs']) || typeof r.mod !== 'string'
        || !['index', 'slot', 'knobs'].every(x => whole(r[x]))
        || (k === 'machines' && (seen.has(r.mod + '\0' + r.index) || slots.has(r.slot))))
        throw new ModError(`lockfile: a bad entry in "${k}"`)
      if (k === 'machines') { seen.add(r.mod + '\0' + r.index); slots.add(r.slot) }
    }
  }
}

/** store.machines's refusal: mod's machine with knobs knobs got no slot. */
export class MachineError extends ModError {
  readonly mod: string; readonly knobs: number
  constructor(message: string, mod: string, knobs: number) { super(message); this.mod = mod; this.knobs = knobs }
}

/** Give each machine a mod asks for (want: mod id -> [knobs, ...]) a slot of slots (slot -> the knobs it has records
 * for) in lock (changed in place; {} for a build without a lockfile), never one of direct (slots mods claim by
 * number). A new machine skips the slots in avoid (the unit's +Drive's, for a flashed build) until no other is
 * left. -> [mod id -> [slot, ...], notes]. Throws MachineError, with .mod the mod whose machine got none.
 * store.machines. */
export function machines(lock: Partial<Lock>, want: Map<string, number[]>, slots: Map<number, number>,
  direct0: Iterable<number> = [], avoid0: Iterable<number> = []): [Map<string, number[]>, string[]] {
  const had = lock.machines ?? [], freed0 = lock.freed_machines ?? []
  if (!want.size && !had.length && !freed0.length) return [new Map(), []]
  const direct = new Set(direct0)
  const avoid = new Set([...avoid0].filter(s => !direct.has(s)))
  const hint = ', which the +Drive holds: the Drive Loader gives its machine another'
  const notes: string[] = [], held: Machine[] = []
  let freed: Machine[] = []
  const asked = (r: Machine) => r.index < (want.get(r.mod) ?? []).length
  for (const r of had) {
    if (asked(r) && direct.has(r.slot))
      throw new ModError(`machine slot ${r.slot} is claimed by number, and the lockfile gives it to ${r.mod}'s machine ${r.index} `
        + '(saved sounds name the slot): give the claim another slot')
    const k = asked(r) ? want.get(r.mod)![r.index] : null
    if (k === null && direct.has(r.slot)) { notes.push(`slot ${r.slot}, freed by ${r.mod}, is claimed by number`); continue }
    if (k !== null && slots.has(r.slot) && slots.get(r.slot)! >= k) { held.push({ ...r, knobs: k }); continue }
    freed.push({ ...r })
    if (k !== null)
      notes.push(`${r.mod}: machine ${r.index} needs ${k} knobs, which slot ${r.slot} has not: it moves, and sounds saved `
        + 'with it load another machine')
    else notes.push(`${r.mod}: machine ${r.index} freed slot ${r.slot}, kept for it until the unused slots run out`)
  }
  for (const r of freed0) {
    if (direct.has(r.slot)) notes.push(`slot ${r.slot}, freed by ${r.mod}, is claimed by number`)
    else freed.push({ ...r })
  }
  const kept = new Set(held.map(r => r.mod + '\0' + r.index))
  for (const mod of [...want.keys()].sort(cmpStr)) {
    want.get(mod)!.forEach((k, i) => {
      if (kept.has(mod + '\0' + i)) return
      const taken = new Set([...direct, ...held.map(r => r.slot)])
      const back = freed.filter(r => r.mod === mod && r.index === i && !taken.has(r.slot) && (slots.get(r.slot) ?? -1) >= k)
      freed = freed.filter(r => !(r.mod === mod && r.index === i))
      let at: number | null = null
      if (back.length) {
        at = back[back.length - 1].slot
        notes.push(`${mod}: machine ${i} back in slot ${at}${avoid.has(at) ? hint : ''}`)
      } else {
        for (const again of [false, true]) {
          if (again) {
            if (!freed.length) break
            notes.push(`machine slots freed by ${[...new Set(freed.map(r => r.mod))].sort(cmpStr).join(', ')} given out again`)
            freed = []
          }
          const busy = new Set([...taken, ...avoid, ...freed.map(r => r.slot)])
          const fit = [...slots].filter(([s, n]) => !busy.has(s) && n >= k).sort((a, b) => a[1] - b[1] || a[0] - b[0])
          if (fit.length) { at = fit[0][0]; break }
        }
        if (at === null && avoid.size) {      // only the +Drive's are left
          const busy = new Set([...taken, ...freed.map(r => r.slot)])
          const fit = [...slots].filter(([s, n]) => !busy.has(s) && n >= k).sort((a, b) => a[1] - b[1] || a[0] - b[0])
          if (fit.length) {
            at = fit[0][0]
            notes.push(`${mod}: machine ${i} in slot ${at}${hint}; no other is left`)
          }
        }
        if (at === null)        // the +Drive linker refuses that mod (drive.ts)
          throw new MachineError(`${mod} asks for a machine with ${k} knobs, and no machine slot with that many is free`, mod, k)
        if (!avoid.has(at)) notes.push(`${mod}: machine ${i} in slot ${at}`)
      }
      held.push({ mod, index: i, slot: at, knobs: k })
    })
  }
  lock.machines = [...held].sort((a, b) => a.slot - b.slot)
  lock.freed_machines = freed
  const out = new Map<string, number[]>()
  for (const r of [...held].sort((a, b) => cmpStr(a.mod, b.mod) || a.index - b.index)) {
    if (!out.has(r.mod)) out.set(r.mod, [])
    out.get(r.mod)!.push(r.slot)
  }
  return [out, notes]
}

/** Validate what the +Drive keeps (the lockfile's "drive"). Throws ModError. store.check_drive. */
export function checkDrive(d: unknown, devKey: string): asserts d is Drive {
  const [first, last] = supports(devKey) ? codeRange(devKey) : [0, -1]
  const pool = spec(devKey).ccs ?? []
  if (!isDict(d) || !sameKeys(Object.fromEntries(Object.entries(d).filter(([k]) => k !== 'pool_ids' && k !== 'machines')),
    ['id', 'low', 'codes', 'ccs']))
    throw new ModError('lockfile: "drive" gives id, low, codes and ccs (and pool_ids, machines)')
  idVal(d.id, 'drive id')
  const low = d.low
  if (!isDict(low) || !sameKeys(low, SCOPES) || !SCOPES.every(s => whole(low[s]) && low[s] >= 0 && low[s] <= 0xFFFF))
    throw new ModError('lockfile: "drive" "low" gives a bit per scope')
  const ks = kinds(devKey)
  const sortedIn = (v: unknown, ok: (c: number) => boolean) =>
    Array.isArray(v) && v.every(c => whole(c) && ok(c)) && v.every((c, i) => i === 0 || c > v[i - 1])
  const inRange = (c: number) => c >= first && c <= last
  const codes = d.codes
  if (ks.length) {
    if (!isDict(codes) || !sameKeys(codes, ks) || !ks.every(k => sortedIn(codes[k], inRange)))
      throw new ModError(`lockfile: "drive" "codes" gives a sorted list of the device's codes per track kind (${ks.join(', ')}): the ${devKey} numbers them per kind`)
  } else if (!sortedIn(codes, inRange)) throw new ModError('lockfile: "drive" "codes" is a sorted list of the device\'s codes')
  if (!sortedIn(d.ccs, c => pool.includes(c))) throw new ModError('lockfile: "drive" "ccs" is a sorted list of the device\'s ccs')
  if (Object.hasOwn(d, 'pool_ids') && (!isDict(d.pool_ids)
      || !Object.values(d.pool_ids as Record<string, unknown>).every(v => sortedIn(v, c => c >= 0 && c <= 0xFFFF))))
    throw new ModError('lockfile: "drive" "pool_ids" maps a pool\'s name to a sorted list of ids')
  if (Object.hasOwn(d, 'machines') && !sortedIn(d.machines, c => c >= 0 && c <= 255))
    throw new ModError('lockfile: "drive" "machines" is a sorted list of machine slots')
}

/** What the +Drive keeps (the lockfile's "drive") -> how many lock codes it holds, of every kind. store.drive_codes. */
export function driveCodes(d: Drive): number {
  return Array.isArray(d.codes) ? d.codes.length : Object.values(d.codes).reduce((n, v) => n + v.length, 0)
}

function checkKnobs(lock: Record<string, any>): void {
  if (!['knobs', 'freed_knobs', 'next_knob'].some(k => Object.hasOwn(lock, k))) return
  const nk = lock.next_knob
  if (!whole(nk) || !(nk >= 0 && nk <= KNOB_TOP + 1)) throw new ModError(`lockfile: "next_knob" ${repr(nk)}`)
  const seen = new Set<string>()
  for (const k of ['knobs', 'freed_knobs']) {
    const ks = lock[k]
    if (!Array.isArray(ks)) throw new ModError(`lockfile: "${k}" is a list`)
    for (const r of ks) {
      if (!isDict(r) || !sameKeys(r, ['mod', 'first', 'count']) || typeof r.mod !== 'string' || !whole(r.first)
        || !whole(r.count) || r.count < 1 || r.first < 0 || r.first + r.count > nk || (k === 'knobs' && seen.has(r.mod)))
        throw new ModError(`lockfile: a bad entry in "${k}"`)
      if (k === 'knobs') seen.add(r.mod)
    }
  }
  const runs = (lock.knobs as Knob[]).map(r => [r.first, r.first + r.count - 1]).sort((a, b) => a[0] - b[0] || a[1] - b[1])
  if (runs.some((r, i) => i && r[0] <= runs[i - 1][1])) throw new ModError("lockfile: two mods' knob ids overlap")
}

/** Give each mod in want (mod id -> count) a run of knob ids from first up, in lock (changed in place; {} for a build
 * without a lockfile), past the runs in fixed ([first, last]: ids mods' entries name themselves). Not part of the
 * layout ID. -> [mod id -> its first id, notes]. Throws ModError. store.knobs. */
export function knobs(lock: Partial<Lock>, want: Map<string, number>, first: number, fixed0: [number, number][] = [],
  top: number = KNOB_TOP): [Map<string, number>, string[]] {
  const had = lock.knobs ?? [], freed0 = lock.freed_knobs ?? []
  if (!want.size && !had.length && !freed0.length) return [new Map(), []]
  const fixed = fixed0.filter(([, b]) => b >= first)
  let nxt = Math.max(first, lock.next_knob ?? first)
  const notes: string[] = [], runs: Knob[] = []
  let freed: Knob[] = freed0.map(r => ({ ...r }))
  const clash = (a: number, n: number, taken: [number, number][]) => taken.filter(([x, y]) => a <= y && x <= a + n - 1).map(([, y]) => y)
  const span = (r: Knob): [number, number] => [r.first, r.first + r.count - 1]
  for (const r of had) {
    if (want.get(r.mod) === r.count && !clash(r.first, r.count, fixed).length) { runs.push({ ...r }); continue }
    freed.push({ ...r })
    if (!want.has(r.mod)) notes.push(`${r.mod}: knob ids ${r.first}..${r.first + r.count - 1} freed, and kept for it until the unused ids run out`)
  }
  const placed = new Set(runs.map(r => r.mod))
  for (const mod of [...want.keys()].filter(m => !placed.has(m)).sort(cmpStr)) {
    const n = want.get(mod)!
    let taken = [...fixed, ...runs.map(span), ...freed.filter(r => r.mod !== mod).map(span)]
    let at: number | null = null
    for (const r of freed.filter(r => r.mod === mod).reverse())
      if (r.first + n - 1 <= top && !clash(r.first, n, taken).length) { at = r.first; break }
    freed = freed.filter(r => r.mod !== mod)
    if (at !== null) notes.push(`${mod}: back with knob ids ${at}..${at + n - 1}`)
    else {
      for (const again of [false, true]) {
        if (again) {                       // the never-used ids are gone: give the freed runs out again
          if (!freed.length) { at = null; break }
          notes.push(`knob ids freed by ${[...new Set(freed.map(r => r.mod))].sort(cmpStr).join(', ')} given out again`)
          freed = []
          taken = [...fixed, ...runs.map(span)]
        }
        let a = again ? first : nxt
        for (;;) {
          const hit = clash(a, n, taken)
          if (!hit.length) break
          a = Math.max(...hit) + 1
        }
        at = a
        if (a + n - 1 <= top) break
        at = null
      }
      if (at === null) {
        const e = new ModError(`${mod} asks for ${n} knob ids, and ids ${first}..${top} have no run that long free`)
        ;(e as ModError & { mod?: string }).mod = mod     // the +Drive linker refuses that mod (drive.ts)
        throw e
      }
      notes.push(`${mod}: knob ids ${at}..${at + n - 1}`)
    }
    runs.push({ mod, first: at, count: n })
    nxt = Math.max(nxt, at + n)
  }
  lock.knobs = runs.sort((a, b) => a.first - b.first)
  lock.freed_knobs = freed
  lock.next_knob = Math.max(nxt, ...[...runs, ...freed].map(r => r.first + r.count))
  return [new Map(runs.map(r => [r.mod, r.first])), notes]
}

const bump = (g: number) => (g >= 255 ? 1 : g + 1)
const byModSym = (a: { mod: string; sym: string }, b: { mod: string; sym: string }) =>
  a.mod < b.mod ? -1 : a.mod > b.mod ? 1 : a.sym < b.sym ? -1 : a.sym > b.sym ? 1 : 0
const ceilDiv = (a: number, b: number) => Math.floor((a + b - 1) / b)
const bySpan = (a: [number, number], b: [number, number]) => a[0] - b[0] || a[1] - b[1]

/** The lowest bit where `bits` bits lie clear of the spans taken and inside cap, or null; with a page, inside one page
 * of that many bits (an extension field never crosses a sector). store._first_fit. */
/** The bits a field takes: its width, or for an array of count elements (core-ar2 0.28) as many to a sector's payload
 * as fit, each payload's run from its first bit (no element crosses a sector). store._span_of. */
export function spanOf(bits: number, count = 0): number {
  if (!count) return bits
  const per = Math.floor(8 * EXT_PAYLOAD / bits)
  return Math.floor((count - 1) / per) * 8 * EXT_PAYLOAD + ((count - 1) % per + 1) * bits
}

export const span = (f: { bits: number; count?: number; bytes?: number }) => f.bytes ? 8 * f.bytes : spanOf(f.bits, f.count ?? 0)
type Shape = [string, number, number, number, number]          // scope, bits, init, count, bytes: allocate's want
const shape = (f: Field | { scope: string; bits: number; init?: number; count?: number; bytes?: number }): Shape =>
  [f.scope, f.bits, f.init ?? 0, f.count ?? 0, f.bytes ?? 0]
const sameShape = (a: Shape, b: Shape) => a.every((v, i) => v === b[i])
const wantSpan = (w: Shape) => w[4] ? 8 * w[4] : spanOf(w[1], w[3])

/** firstFit for a field: a byte blob (core-ar2 0.28) on a byte and across sectors, anything else inside page.
 * store._fit. */
export function fitField(taken: [number, number][], f: { bits: number; count?: number; bytes?: number }, cap: number, page: number | null): number | null {
  return f.bytes ? firstFit(taken, span(f), cap, null, 8) : firstFit(taken, span(f), cap, page)
}

function firstFit(taken: [number, number][], bits: number, cap: number, page: number | null = null, align = 1): number | null {
  let at = 0
  if (page) {
    for (;;) {
      if (bits > page) at = Math.ceil(at / page) * page   // an array past a sector's payload: from a payload's first bit
      else if (Math.floor(at / page) !== Math.floor((at + bits - 1) / page)) at = (Math.floor(at / page) + 1) * page
      const hit = taken.filter(([a, b]) => at < b && a < at + bits).map(([, b]) => b)
      if (!hit.length) break
      at = Math.max(...hit)
    }
    return at + bits <= cap ? at : null
  }
  for (const [a, b] of [...taken].sort(bySpan)) {
    if (at + bits <= a) break
    at = Math.ceil(Math.max(at, b) / align) * align
  }
  return at + bits <= cap ? at : null
}

/** Place fields from bit 0: the pinned ones at their offsets, then the others in (mod id, symbol) order, each at the
 * lowest bits clear of those placed; where that leaves one out, the others widest first. -> {mod id \0 sym: offset},
 * or null where they don't fit in cap bits. store._pack. */
/** The bits an extension scope's field stays inside: a sector's payload (core-ar2 0.28). store._page. */
export const pageOf = (scope: string) => XSCOPES.includes(scope) ? 8 * EXT_PAYLOAD : null

function pack(fs: { mod: string; sym: string; bits: number; count?: number; bytes?: number }[], pins: Map<string, number>, cap: number, page: number | null = null): Map<string, number> | null {
  const free = fs.filter(f => !pins.has(f.mod + '\0' + f.sym))
  type F = { mod: string; sym: string; bits: number; count?: number; bytes?: number }
  for (const order of [byModSym, (a: F, b: F) => span(b) - span(a) || byModSym(a, b)]) {
    const out = new Map<string, number>(), taken: [number, number][] = []
    for (const f of fs) {
      const k = f.mod + '\0' + f.sym
      if (pins.has(k)) {
        out.set(k, pins.get(k)!)
        taken.push([pins.get(k)!, pins.get(k)! + span(f)])
      }
    }
    let ok = true
    for (const f of [...free].sort(order)) {
      const at = fitField(taken, f, cap, page)
      if (at === null) { ok = false; break }
      out.set(f.mod + '\0' + f.sym, at)
      taken.push([at, at + span(f)])
    }
    if (ok) return out
  }
  return null
}

/** lock: a lockfile, or null for a new one; decls: [mod id, sym, scope, bits]; locks: [mod id, sym] of the lockable
 * fields; ccs: those of them with a CC; inits: [mod id, sym, init] of the fields with an init other than 0 (core-ar2
 * 0.10); cvs: those declared "track": "cv" (core-a4mk2 0.5); drive: what the unit's +Drive keeps (drivestore.reserve),
 * null to keep the lockfile's, false to drop it; pins: [mod id, sym, offset] of the fields declared with an "offset",
 * placed at that bit and nowhere else. -> [the new lockfile, notes]. The lockfile given is not changed.
 * store.allocate. */
/** decls with the core's own inline fields: a handle in each sound, kit and pattern and the project's stamp, in every
 * build whose core keeps extension storage (decided 2026-12-09), so a +Drive mod's extension fields find them however
 * the flashed mods placed theirs. store._ext_decls. */
function extDecls(decls: Decl[], coreId: string, devKey: string): Decl[] {
  const out = [...decls]
  for (const [scope, sym] of Object.entries(EXT_HANDLES).sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0)))
    out.push([coreId, sym, scope, spec(devKey).ext!.handleBits[scope]])
  for (const [sym, bits] of EXT_STAMP) out.push([coreId, sym, 'project', bits])
  return out
}

/** pins with the core's own extension fields on their fixed bits: each handle at its scope's bit 0, the stamp at the
 * project's bits 0..63, so another mod's fields never move them. store.ext_pins. */
export function extPins(decls: Decl[], pins: [string, string, number][], coreId: string): [string, string, number][] {
  const out = pins.filter(p => !(p[0] === coreId && Object.hasOwn(EXT_PINS, p[1])))
  for (const d of decls) if (d[0] === coreId && Object.hasOwn(EXT_PINS, d[1])) out.push([coreId, d[1], EXT_PINS[d[1]]])
  return out
}

export type AllocArgs = { locks?: [string, string][]; ccs?: [string, string][]; inits?: [string, string, number][];
  cvs?: [string, string][]; drive?: Drive | false | null; pins?: [string, string, number][]; moves?: boolean;
  counts?: [string, string, number][]; blobs?: [string, string, number][]; cold?: [string, string][] }

/** Where a build whose core keeps extension storage (core-ar2 0.28) puts each field: decls with each field's own scope;
 * where {mod id + '\0' + sym: parseInline's true, false or PREFER} (absent: PREFER); kw as allocate takes them. A field
 * kept in the lockfile stays where it is; a new PREFER field goes inline while its scope's spare bits take it without
 * moving another field, else to the extension; a PREFER field already inline goes to the extension when an
 * "inline": true field needs its bits (a move, converted at load); kw.cold: [mod id, sym][] of the cold blobs
 * (core-ar2 0.29), each in "c" + scope. -> [decls with each field's scope, "x" + scope for the extension, "c" + scope
 * for a cold blob, and the core's own fields; notes]. store.place. */
export function place(lock: Lock | null, decls: Decl[], where: Map<string, Where>, devKey: string, coreId: string,
  core: string | null = null, kw: AllocArgs = {}): [Decl[], string[]] {
  const key = (m: string, s: string) => m + '\0' + s
  const old = new Map((lock?.fields ?? []).map(f => [key(f.mod, f.sym), f]))
  const shape = (k: string, scope: string, bits: number, init: number) => [k, scope, bits, init].join('\0')
  // the freed places: a field back takes one, wherever it is
  const freed = new Map((lock?.freed ?? []).map(f => [shape(key(f.mod, f.sym), baseScope(f.scope), f.bits, f.init ?? 0), f]))
  const initOf = new Map((kw.inits ?? []).map(([m, sy, v]) => [key(m, sy), v]))
  const x = new Map<string, boolean | null>()
  for (const [mid, sym, scope, bits] of decls) {
    const k = key(mid, sym), w = where.has(k) ? where.get(k)! : PREFER
    const o = old.get(k), back = freed.get(shape(k, scope, bits, initOf.get(k) ?? 0))
    if (w !== PREFER) x.set(k, !w)
    else if (o && baseScope(o.scope) === scope && o.bits === bits) x.set(k, o.scope !== scope)
    else if (!o && back) {
      old.set(k, back)
      x.set(k, back.scope !== scope)
    }
    else x.set(k, null)
  }
  const fresh_ = [...x.keys()].filter(k => x.get(k) === null).sort((a, b) => cmpKey(a, b))
  for (const k of fresh_) x.set(k, false)
  const notes: string[] = []
  const sticky = new Set([...x.keys()].filter(k => (where.has(k) ? where.get(k) : PREFER) === PREFER && !fresh_.includes(k)))
  const scopeOf = new Map(decls.map(d => [key(d[0], d[1]), d[2]]))
  const bitsOf = new Map(decls.map(d => [key(d[0], d[1]), d[3]]))
  let xs = x
  const cold = new Set((kw.cold ?? []).map(([m, sy]) => key(m, sy)))
  const build = (m: Map<string, boolean | null>) => extDecls(decls.map(([mid, sym, scope, bits]) =>
    [mid, sym, cold.has(key(mid, sym)) ? 'c' + scope : m.get(key(mid, sym)) ? 'x' + scope : scope, bits] as Decl), coreId, devKey)
  const alloc = (d: Decl[]) => allocate(lock, d, devKey, core, kw.locks, kw.ccs, kw.inits, kw.cvs, kw.drive ?? null,
    extPins(d, kw.pins ?? [], coreId), kw.moves ?? false, kw.counts ?? [], kw.blobs ?? [])
  const bumped = (res: Lock, s: string) => lock !== null && Object.hasOwn(lock.generation, s) && res.generation[s] !== lock.generation[s]
  for (let i = 0; i < 4 * decls.length + 4; i++) {
    const d = build(xs)
    let res: Lock
    try {
      res = alloc(d)[0]
    } catch (e) {
      if (!(e instanceof ModError)) throw e
      const cap = capacity(devKey, (lock ?? fresh(devKey)).split, core)
      const over = SCOPES.filter(s => d.filter(e2 => e2[2] === s).reduce((a, e2) => a + e2[3], 0) > cap[s])
      const mv = fresh_.filter(k => !xs.get(k) && over.includes(scopeOf.get(k)!))
      if (mv.length) {                              // a new field the spare bits can't take
        xs.set(mv[mv.length - 1], true)
        continue
      }
      const ev = [...sticky].filter(k => !xs.get(k) && over.includes(scopeOf.get(k)!))
        .sort((a, b) => old.get(b)!.offset! - old.get(a)!.offset! || cmpKey(a, b))
      if (ev.length) {                              // an "inline": true field needs its bits
        xs.set(ev[0], true)
        const [m, s] = ev[0].split('\0')
        notes.push(`${m} ${s}: to its ${scopeOf.get(ev[0])} extension record, for the bits an "inline": true field needs; older items are converted at load`)
        continue
      }
      throw e
    }
    // new fields inline must not repack a scope the lockfile already had: they go to the extension instead
    const rep = SCOPES.filter(s => bumped(res, s) && fresh_.some(k => !xs.get(k) && scopeOf.get(k) === s))
    if (!rep.length) break
    const trial = new Map(xs)
    for (const k of fresh_) if (rep.includes(scopeOf.get(k)!)) trial.set(k, true)
    try {
      const res2 = alloc(build(trial))[0]
      if (!rep.some(s => bumped(res2, s))) xs = trial
    } catch (e) {
      if (!(e instanceof ModError)) throw e
    }
    break
  }
  for (const k of fresh_)
    if (xs.get(k)) {
      const [m, s] = k.split('\0')
      notes.push(`${m} ${s}: ${bitsOf.get(k)} bits in its ${scopeOf.get(k)} extension record (the item's spare bits have no room)`)
    }
  return [build(xs), notes]
}

function cmpKey(a: string, b: string): number {
  const [am, as] = a.split('\0'), [bm, bs] = b.split('\0')
  return am < bm ? -1 : am > bm ? 1 : as < bs ? -1 : as > bs ? 1 : 0
}

export function allocate(lock0: Lock | null, decls: Decl[], devKey: string, core: string | null = null,
  locks: [string, string][] = [], ccs: [string, string][] = [], inits: [string, string, number][] = [],
  cvs: [string, string][] = [], drive: Drive | false | null = null, pins0: [string, string, number][] = [],
  moves = false, counts: [string, string, number][] = [], blobs: [string, string, number][] = [],
  carried = false): [Lock, string[]] {
  const notes: string[] = []
  const initOf = new Map(inits.filter(([, , v]) => v).map(([m, sy, v]) => [m + '\0' + sy, v]))
  const countOf = new Map(counts.filter(([, , v]) => v).map(([m, sy, v]) => [m + '\0' + sy, v]))
  const blobOf = new Map(blobs.filter(([, , v]) => v).map(([m, sy, v]) => [m + '\0' + sy, v]))
  let lock: Lock
  let isNew: boolean
  if (lock0 === null) {
    lock = fresh(devKey)
    isNew = true
  } else {
    checkLock(lock0, devKey)
    lock = structuredClone(lock0)
    isNew = false
  }
  if (drive === false) delete lock.drive
  else if (drive !== null) {
    checkDrive(drive, devKey)
    lock.drive = structuredClone(drive)
  }
  const dr = lock.drive
  if (decls.some(d => XSCOPES.includes(d[2])) && !Object.hasOwn(lock.generation, 'xsound')) {
    if (!spec(devKey).ext) throw new ModError(`the ${devKey} keeps no extension storage`)
    for (const s of XSCOPES) { lock.generation[s] = 1; lock.next[s] = 0 }   // the first extension field: its scopes start fresh
  }
  if (decls.some(d => CSCOPES.includes(d[2])) && !Object.hasOwn(lock.generation, 'cproject')) {
    if (!spec(devKey).cold) throw new ModError(`the ${devKey} keeps no cold blobs`)
    for (const s of CSCOPES) { lock.generation[s] = 1; lock.next[s] = 0 }   // the first cold blob (core-ar2 0.29): its scopes start fresh
  }
  const gen0 = { ...lock.generation }, next0 = { ...lock.next }
  const split0 = { ...lock.split }, was = new Map(lock.fields.map(f => [f.mod + ' ' + f.sym, { ...f }]))
  const want = new Map<string, Shape>()
  const keyOf = (mid: string, sym: string) => mid + '\0' + sym
  for (const [mid, sym, scope, bits] of decls) {
    if ([...want.keys()].some(k => k.split('\0')[1] === sym)) throw new ModError(`the storage field ${sym} is declared by two mods`)
    if (countOf.get(keyOf(mid, sym)) && !XSCOPES.includes(scope))
      throw new ModError(`the storage field ${sym} is an array, which only an extension scope keeps`)
    if (blobOf.get(keyOf(mid, sym)) && !XSCOPES.includes(scope) && !CSCOPES.includes(scope))
      throw new ModError(`the storage field ${sym} is a byte blob, which only an extension scope keeps`)
    if (CSCOPES.includes(scope) && !blobOf.get(keyOf(mid, sym)))
      throw new ModError(`the storage field ${sym}: only a byte blob is cold`)
    const pin = pins0.find(([m, sy]) => m === mid && sy === sym)
    if (blobOf.get(keyOf(mid, sym)) && pin && pin[2] % 8)
      throw new ModError(`the storage field ${sym} is a byte blob: its offset is on a byte`)
    want.set(keyOf(mid, sym), [scope, bits, initOf.get(keyOf(mid, sym)) ?? 0, countOf.get(keyOf(mid, sym)) ?? 0,
      blobOf.get(keyOf(mid, sym)) ?? 0])
  }
  const pins = new Map(pins0.map(([m, sy, v]) => [keyOf(m, sy), v] as [string, number]).filter(([k]) => want.has(k)))
  const pinKeys = [...pins.keys()].map(k => { const [mod, sym] = k.split('\0'); return { mod, sym } }).sort(byModSym)
    .map(({ mod, sym }) => keyOf(mod, sym))
  // pinned fields of a scope must lie apart: nothing the allocator does can move one off the other
  for (const s of scopesOf(lock)) {
    const ps = pinKeys.filter(k => want.get(k)![0] === s).map(k => [pins.get(k)!, pins.get(k)! + wantSpan(want.get(k)!), k] as [number, number, string])
      .sort((a, b) => a[0] - b[0] || a[1] - b[1] || (a[2] < b[2] ? -1 : a[2] > b[2] ? 1 : 0))
    for (let i = 1; i < ps.length; i++) {
      const [a0, a1, ka] = ps[i - 1], [b0, b1, kb] = ps[i]
      if (b0 < a1) {
        const [ma, sa] = ka.split('\0'), [mb, sb] = kb.split('\0')
        throw new ModError(`the storage fields ${sa} (${ma}, bits ${a0}..${a1 - 1}) and ${sb} (${mb}, bits ${b0}..${b1 - 1}) are both pinned on bits ${b0}..${Math.min(a1, b1) - 1} of ${s} storage`)
      }
    }
  }
  const pinOk = (f: { mod: string; sym: string; offset: number }) => !pins.has(keyOf(f.mod, f.sym)) || pins.get(keyOf(f.mod, f.sym)) === f.offset
  const kept: Field[] = [], gone: Field[] = []
  for (const f of lock.fields) {
    const w = want.get(keyOf(f.mod, f.sym))
    if (w && sameShape(w, shape(f)) && pinOk(f)) kept.push(f)
    else gone.push(f)
  }
  const have = new Set(kept.map(f => keyOf(f.mod, f.sym)))
  const added: (Omit<Field, 'offset'> & { offset: number | null })[] = [...want.keys()]
    .map(k => { const [mod, sym] = k.split('\0'); return { mod, sym } })
    .sort(byModSym)
    .filter(({ mod, sym }) => !have.has(keyOf(mod, sym)))
    .map(({ mod, sym }) => {
      const [scope, bits, init, count, bytes] = want.get(keyOf(mod, sym))!
      return { mod, sym, scope, offset: null, bits, ...(init ? { init } : {}), ...(count ? { count } : {}), ...(bytes ? { bytes } : {}) }
    })
  // a freed field back with the same scope and width takes its old place: no field was given those bits since, so
  // its values are still there
  const back = new Set<string>()
  for (const f of added) {
    const same = lock.freed.filter(g => g.mod === f.mod && g.sym === f.sym && sameShape(shape(g), shape(f)) && pinOk(g))
    if (same.length) {
      const g = same[same.length - 1]
      f.offset = g.offset
      // the first entry equal to it, as Python's list.remove
      lock.freed.splice(lock.freed.findIndex(h => byField(h, g) === 0), 1)
      back.add(keyOf(f.mod, f.sym))
    }
  }
  for (const f of gone) lock.freed.push({ ...f })
  const fields = [...kept, ...added] as Field[]
  let cap = capacity(devKey, lock.split, core)
  const repacked = new Set<string>()

  const repack = (scope: string) => {
    repacked.add(scope)
    lock.generation[scope] = bump(lock.generation[scope])
    lock.freed = lock.freed.filter(f => f.scope !== scope)
    const fs = fields.filter(f => f.scope === scope)
    const at = pack(fs, pins, cap[scope], pageOf(scope))   // without pins or pages, need() checked it fits
    if (at === null && pageOf(scope))
      throw new ModError(`the mods' ${scope} fields do not fit in the ${cap[scope]} bits of ${scope} storage the ${devKey} has, each inside one sector's ${8 * EXT_PAYLOAD} bits`)
    if (at === null)
      throw new ModError(`the mods' ${scope} fields do not fit in the ${cap[scope]} bits of ${scope} storage the ${devKey} has, their pinned fields at their offsets`)
    for (const f of fs) f.offset = at.get(keyOf(f.mod, f.sym))!
    lock.next[scope] = Math.max(0, ...fs.map(f => f.offset + span(f)))
    notes.push(`${scope} storage repacked (generation ${lock.generation[scope]}): older projects and sounds load it at defaults`)
  }
  // the bits the scope's fields take packed: their sum, or with pins where the packing ends
  const need = (scope: string) => {
    const fs = fields.filter(f => f.scope === scope)
    if (!fs.some(f => pins.has(keyOf(f.mod, f.sym)))) return fs.reduce((n, f) => n + span(f), 0)
    const at = pack(fs, pins, 2 ** 30)!
    return Math.max(0, ...fs.map(f => at.get(keyOf(f.mod, f.sym))! + span(f)))
  }
  const pending = (scope: string) => added.filter(f => f.scope === scope && f.offset === null)

  const sp = spec(devKey)
  const split = { ...lock.split }
  for (const k of ['track', 'pattern'] as const) {
    const n = need(k)
    if (n > sp.live[k]) throw new ModError(`the mods need ${n} bits per ${k}; the ${devKey} keeps at most ${sp.live[k]}`)
    const fits = lock.next[k] + pending(k).reduce((a, f) => a + span(f), 0) <= 8 * split[k]
    if (!fits && n > 8 * split[k]) split[k] = ceilDiv(n, 8)
  }
  if (split.track !== lock.split.track || split.pattern !== lock.split.pattern) {
    // the pattern tracks come first in the store: they move only when their own size changes
    const moved = split.track !== lock.split.track ? ['track', 'pattern', 'project'] : ['pattern', 'project']
    lock.split = split
    cap = capacity(devKey, split, core)
    if (cap.project < need('project'))
      throw new ModError(`the mods need ${sp.items.track * split.track + sp.items.pattern * split.pattern + ceilDiv(need('project'), 8)} bytes of pattern-track, pattern and project storage; the ${devKey} has ${sp.store}`)
    notes.push(`the tagged store now keeps ${split.track} B per pattern track and ${split.pattern} B per pattern`)
    for (const k of moved) repack(k)
  }
  for (const k of pinKeys) {
    const s = want.get(k)![0], bits = wantSpan(want.get(k)!)
    const at = pins.get(k)!
    if (at + bits > cap[s]) {
      const more = capacity(devKey, lock.split)[s]
      const [m, sy] = k.split('\0')
      throw new ModError(`${m}: storage field ${sy}: offset ${at} with ${bits} bits ends past the ${cap[s]} bits of ${s} storage the ${devKey} keeps for mods${more > cap[s] && at + bits <= more ? ` with core ${core} (${more} with core ${roomCore(devKey, lock.split, s, core as string)})` : ''}`)
    }
  }
  const leave = new Set(gone.filter(f => want.get(keyOf(f.mod, f.sym))?.[0] === 'x' + f.scope).map(f => f.scope))
  for (const s of scopesOf(lock)) {
    const sum = fields.filter(f => f.scope === s).reduce((n, f) => n + span(f), 0)
    if (sum > cap[s]) {
      const more = capacity(devKey, lock.split)[s]
      throw new ModError(`the mods need ${sum} bits of ${s} storage; the ${devKey} has ${cap[s]}${more > cap[s] ? ` with core ${core} (${more} with core ${roomCore(devKey, lock.split, s, core as string)})` : ''}`)
    }
    if (fields.some(f => f.scope === s && f.offset !== null && f.offset + span(f) > cap[s])) {
      repack(s)                   // placed by a newer core, past what this one keeps
      continue
    }
    if (leave.has(s) && !repacked.has(s)) {
      repack(s)                   // (0.28) a field left for its extension: older items are converted
      continue
    }
    const pend = pending(s)
    if (!pend.length) continue
    // bits a field holds or held (a freed one's values are still there) are taken; the gaps pinned fields leave below
    // the used bits never held anything, so a new field may take them
    const taken: [number, number][] = [...fields.filter(f => f.scope === s && f.offset !== null), ...lock.freed.filter(f => f.scope === s)]
      .map(f => [f.offset, f.offset + span(f)] as [number, number]).sort(bySpan)
    const placed: [typeof pend[number], number][] = []
    let ok = true
    for (const f of [...pend].sort((a, b) => Number(!pins.has(keyOf(a.mod, a.sym))) - Number(!pins.has(keyOf(b.mod, b.sym))))) {
      let at: number | null
      if (pins.has(keyOf(f.mod, f.sym))) {
        at = pins.get(keyOf(f.mod, f.sym))!
        const a0 = at
        if (taken.some(([a, b]) => a0 < b && a < a0 + span(f))) { ok = false; break }   // the scope is packed again
      } else {
        at = fitField(taken, f, cap[s], pageOf(s))
        if (at === null) { ok = false; break }
      }
      placed.push([f, at])
      taken.push([at, at + span(f)])
    }
    if (ok) {
      for (const [f, at] of placed) {
        f.offset = at
        lock.next[s] = Math.max(lock.next[s], at + span(f))
      }
    } else repack(s)
  }
  for (const f of gone) {
    const w = want.get(keyOf(f.mod, f.sym))
    if (moves && w && SCOPES.includes(f.scope) && w[1] === f.bits && w[2] === (f.init ?? 0) && !w[3] && !w[4])
      continue                           // a move: keepMoves notes it, and the core converts it
    if (w || repacked.has(f.scope))
      notes.push(`${f.mod} ${f.sym} (${f.scope}): ${!w ? 'no longer in the build' : sameShape(w, shape(f)) ? 'moved to its offset' : w[0] === f.scope && w[1] === f.bits && w[3] === (f.count ?? 0) && w[4] === (f.bytes ?? 0) ? 'changed its init' : 'changed size'}, its data is dropped`)
    else notes.push(`${f.mod} ${f.sym} (${f.scope}): no longer in the build; its bits are kept, so it gets its values back if it returns`)
  }
  for (const f of added) {
    if (back.has(keyOf(f.mod, f.sym)) && !repacked.has(f.scope))
      notes.push(`${f.mod} ${f.sym}: back at bit ${f.offset} of ${f.scope} storage, with the values it had`)
    else notes.push(`${f.mod} ${f.sym}: ${f.bytes ? `${f.bytes} bytes` : f.count ? `${f.count} elements of ${f.bits} bits (${span(f)} bits)` : `${f.bits} bits`} of ${f.scope} storage at bit ${f.offset}`)
  }
  lock.fields = fields.sort((a, b) => SCOPE_NUM[a.scope] - SCOPE_NUM[b.scope] || a.offset - b.offset)
  if (moves) keepMoves(lock, was, gen0, split0, notes)
  else delete lock.moves
  if (dr) driveBits(lock, dr, gen0, next0, cap, notes)
  // format 2 from the first init: an older elekloader refuses it rather than reading the inits' fields as 0; 3 from the
  // first extension field, which an older elekloader would read as no scope
  if (lock.fields.some(f => f.init) || lock.freed.some(f => f.init)) lock.elekloader_store = Math.max(lock.elekloader_store, 2)
  if (Object.hasOwn(lock.generation, 'xsound')) lock.elekloader_store = Math.max(lock.elekloader_store, 3)
  if (Object.hasOwn(lock.generation, 'cproject')) lock.elekloader_store = Math.max(lock.elekloader_store, 4)   // 4 from the first cold blob (core-ar2 0.29)
  const scopeOf = new Map(fields.map(f => [keyOf(f.mod, f.sym), f.scope]))
  const cv = new Set(cvs.map(([m, sy]) => keyOf(m, sy)))
  const recoded = setCodes(lock, new Map(locks.map(([m, sy]) => [keyOf(m, sy), kindOf(devKey, scopeOf.get(keyOf(m, sy)), cv.has(keyOf(m, sy)))])),
    new Set(kept.map(f => keyOf(f.mod, f.sym))),
    new Set(added.filter(f => back.has(keyOf(f.mod, f.sym))).map(f => keyOf(f.mod, f.sym))), notes, devKey, dr?.codes ?? [])
  setCcs(lock, new Set(ccs.map(([m, sy]) => keyOf(m, sy))), spec(devKey).ccs ?? [], notes,
    new Set(fields.filter(f => baseScope(f.scope) === 'kit').map(f => keyOf(f.mod, f.sym))), spec(devKey).fxCcsTaken ?? [], dr?.ccs ?? [])
  if (isNew) {
    lock.id = idStr(layoutId(lock))
    notes.unshift(`a new lockfile, layout ID ${lock.id}: projects and sounds saved by builds with other layouts load their mod data at defaults`)
  } else if (gone.length || added.length || repacked.size || recoded || carried) {   // a repack alone (a field past an older core's room) moves fields too
    const old = lock.id
    lock.id = idStr(layoutId(lock))
    const seen = new Set([idVal(lock.id, 'id')]), anc: string[] = []
    for (const a of [old, ...lock.ancestors]) {             // a layout can come back: no ID twice
      const v = idVal(a, 'ancestor')
      if (!seen.has(v)) {
        seen.add(v)
        anc.push(idStr(v))
      }
    }
    lock.ancestors = anc.slice(0, MAX_ANCESTORS)
    notes.push(`layout ID ${lock.id} (from ${old}, whose projects it still reads)`)
  }
  extGeometry(lock, devKey)                    // (core-ar2 0.28) the scopes share the extension: refuses past 2 MiB
  return [lock, notes]
}

/** Each field this allocation moved (its scope or offset changed, or its scope was repacked) with its width and init
 * the same: where it was, under its scope's generation then, into lock.moves, so the core reads it from an item that
 * generation saved (core-ar2 0.28). The moves an earlier build kept stay while their field still has their width; the
 * newest MAX_MOVES are kept. store._moves. */
function keepMoves(lock: Lock, was: Map<string, Field>, gen0: Record<string, number>, split0: Lock['split'], notes: string[]): void {
  const now = new Map(lock.fields.map(f => [f.mod + ' ' + f.sym, f]))
  const out: Move[] = []
  for (const f0 of [...was.values()].sort(byField)) {
    const f1 = now.get(f0.mod + ' ' + f0.sym)
    if (f1 === undefined || !SCOPES.includes(f0.scope) || f1.bits !== f0.bits || f1.count || f1.bytes || (f1.init ?? 0) !== (f0.init ?? 0)) continue
    if (f1.scope === f0.scope && f1.offset === f0.offset && lock.generation[f0.scope] === gen0[f0.scope]) continue
    out.push({ mod: f0.mod, sym: f0.sym, scope: f0.scope, offset: f0.offset, bits: f0.bits, generation: gen0[f0.scope],
      split: { ...split0 } })
    notes.push(`${f0.mod} ${f0.sym}: moved from bit ${f0.offset} of ${f0.scope} storage (generation ${gen0[f0.scope]}) to ${f1.scope}; the core converts it when it loads an item saved before`)
  }
  const seen = new Set(out.map(m => [m.mod, m.sym, m.scope, m.generation].join(' ')))
  for (const m of lock.moves ?? []) {
    const f1 = now.get(m.mod + ' ' + m.sym), k = [m.mod, m.sym, m.scope, m.generation].join(' ')
    if (f1 === undefined || f1.bits !== m.bits || seen.has(k) || lock.generation[m.scope] === m.generation) continue
    seen.add(k)
    out.push(m)
  }
  if (out.length > MAX_MOVES)
    notes.push(`${out.length - MAX_MOVES} moves from older layouts dropped: items those layouts saved load them at defaults`)
  if (out.length) lock.moves = out.slice(0, MAX_MOVES)
  else delete lock.moves
}

/** -> the table core_ext_moves' entries (core-ar2 0.28), 12 bytes each: where a field was (its scope, width and offset
 * as a descriptor with no init), its scope's generation then with the split then (bits 24..31, 8..15 and 0..7), and the
 * field's descriptor now. store.move_entries. */
export function moveEntries(lock: Lock): Uint8Array[] {
  const desc = descriptors(lock), out: Uint8Array[] = []
  for (const m of lock.moves ?? []) {
    const d = desc.get(m.mod + ' ' + m.sym)
    if (d === undefined) continue
    const e = new Uint8Array(12), v = new DataView(e.buffer)
    v.setUint32(0, ((SCOPE_NUM[m.scope] << 28) | (m.bits << 22) | m.offset) >>> 0)
    v.setUint32(4, ((m.generation << 24) | (m.split.track << 8) | m.split.pattern) >>> 0)
    v.setUint32(8, d)
    out.push(e)
  }
  return out
}

/** Notes for each scope where the build meets the +Drive's bits: it grew past the +Drive's low mark, or repacked a
 * scope the +Drive keeps bits in. The boot allocator then repacks the scope. store._drive_bits. */
function driveBits(lock: Lock, dr: Drive, gen0: Record<string, number>, next0: Record<string, number>, cap: Record<string, number>, notes: string[]): void {
  for (const s of SCOPES) {
    const low = dr.low[s]
    if (low >= cap[s] || next0[s] > low) continue        // the +Drive keeps nothing here, or it already repacks
    let why: string
    if (lock.generation[s] !== gen0[s]) why = 'the build repacked it'
    else if (lock.next[s] > low) why = `the build takes bits ${low}..${lock.next[s] - 1}, which the +Drive keeps`
    else continue
    notes.push(`+Drive ${s} storage (from bit ${low}): ${why}, so the Drive Loader repacks it at the next boot, and items saved before load ${s} storage at defaults`)
  }
}

/** Give each lockable field (keys mod\0sym in want, to its kind: null where the device has no kinds) its lock code, in
 * lock (changed in place). kept: the fields that kept their place; back: freed fields that came back to theirs;
 * reserved: the codes the +Drive's fields hold, given out only when nothing else is left. -> whether any code changed.
 * store._codes. */
function setCodes(lock: Lock, want: Map<string, string | null>, kept: Set<string>, back: Set<string>, notes: string[], devKey: string,
  reserved: number[] | Record<string, number[]> = []): boolean {
  const had = lock.codes ?? [], hadFreed = lock.freed_codes ?? []
  if (!want.size && !had.length && !hadFreed.length) return false   // a lockfile that never had a lockable field stays as it was
  const [first, last] = codeRange(devKey)
  const ks = kinds(devKey)
  const key = (c: { mod: string; sym: string }) => c.mod + '\0' + c.sym
  const codes: Code[] = [], freed: Code[] = hadFreed.map(c => ({ ...c }))
  const nxt = new Map<string | null, number>()
  if (ks.length) {
    const nc = lock.next_code as Record<string, number> | undefined
    for (const k of ks) nxt.set(k, nc ? nc[k] : first)
  } else nxt.set(null, (lock.next_code as number | undefined) ?? first)
  const of = (k: string | null | undefined) => (k ? ` (${KIND_NAMES[k].slice(4)})` : '')
  let changed = false
  for (const c of had) {
    const k = key(c)
    if (want.has(k) && kept.has(k) && (c.kind ?? null) === want.get(k)) codes.push({ ...c })
    else {
      freed.push({ ...c })
      changed = true
      notes.push(`${c.mod} ${c.sym}: lock code ${c.code}${of(c.kind)} ${!want.has(k) || !kept.has(k) ? 'kept for it while it is out of the build' : 'freed'}`)
    }
  }
  const have = new Set(codes.map(key))
  const todo = [...want.keys()].filter(k => !have.has(k)).map(k => { const [mod, sym] = k.split('\0'); return { mod, sym } }).sort(byModSym)
  for (const { mod, sym } of todo) {
    const k = mod + '\0' + sym
    const kind = want.get(k)!
    const held = new Set(Array.isArray(reserved) ? reserved : kind !== null ? reserved[kind] ?? [] : [])
    const mine = freed.filter(c => (c.kind ?? null) === kind)
    const same = mine.filter(c => key(c) === k)
    while (nxt.get(kind)! <= last && held.has(nxt.get(kind)!)) nxt.set(kind, nxt.get(kind)! + 1)   // the +Drive's: skipped
    const spare = mine.filter(c => !held.has(c.code))
    const taken = new Set([...codes, ...freed].filter(c => (c.kind ?? null) === kind).map(c => c.code))
    const left = [...held].filter(x => !taken.has(x))
    let gap: number | null = null
    for (let x = first; x < nxt.get(kind)! && gap === null; x++) if (!taken.has(x) && !held.has(x)) gap = x
    let c: Code
    if (same.length && back.has(k)) {          // back in its old place: its old code, with its rows
      c = same[same.length - 1]
      freed.splice(freed.indexOf(c), 1)
      notes.push(`${mod} ${sym}: back with lock code ${c.code}${of(kind)}${held.has(c.code) ? ', which a +Drive field holds: the Drive Loader gives that field another' : ''}`)
    } else if (nxt.get(kind)! <= last) {
      c = { mod, sym, code: nxt.get(kind)! }
      if (kind) c.kind = kind
      nxt.set(kind, nxt.get(kind)! + 1)
      notes.push(`${mod} ${sym}: lock code ${c.code}${of(kind)}`)
    } else if (gap !== null) {                  // below the highest, never used: the +Drive's were at the top (carry)
      c = { mod, sym, code: gap }
      if (kind) c.kind = kind
      notes.push(`${mod} ${sym}: lock code ${gap}${of(kind)}`)
    } else if (spare.length || (mine.length && !left.length)) {   // the never-used codes are gone: the oldest freed one
      const old = (spare.length ? spare : mine)[0]
      freed.splice(freed.indexOf(old), 1)
      c = { mod, sym, code: old.code }
      if (kind) c.kind = kind
      notes.push(`${mod} ${sym}: lock code ${c.code}${of(kind)} (was ${old.mod} ${old.sym}'s)${held.has(c.code) ? ', which a +Drive field holds too: the Drive Loader gives that field another' : ''}`)
    } else if (left.length) {                   // only the +Drive's are left: the lowest
      c = { mod, sym, code: Math.min(...left) }
      if (kind) c.kind = kind
      notes.push(`${mod} ${sym}: lock code ${c.code}${of(kind)}, which a +Drive field holds: no other is left, so the Drive Loader gives that field another`)
    } else throw new ModError(`the mods have more than ${last - first + 1} lockable parameters${kind ? ' on ' + KIND_NAMES[kind] : ''}`)
    for (const d of freed.filter(d => key(d) === k)) freed.splice(freed.indexOf(d), 1)   // a field has one code
    codes.push(c)
    changed = true
  }
  lock.codes = codes.sort((a, b) => (ks.length ? ks.indexOf(a.kind!) - ks.indexOf(b.kind!) : 0) || a.code - b.code)
  lock.freed_codes = freed
  lock.next_code = ks.length ? Object.fromEntries(ks.map(k => [k, nxt.get(k)!])) : nxt.get(null)!
  return changed
}

/** Give each field (keys mod\0sym in want) its CC from pool, in lock (changed in place); a field in kits (the FX
 * track's) none in fxTaken; one in reserved (the +Drive's) only when nothing else is left. Not part of the layout ID: a
 * CC says nothing of where data is. store._ccs. */
function setCcs(lock: Lock, want: Set<string>, pool: number[], notes: string[], kits: Set<string> = new Set(), fxTaken: number[] = [],
  reserved: number[] = []): void {
  const had = lock.ccs ?? [], hadFreed = lock.freed_ccs ?? []
  if (!want.size && !had.length && !hadFreed.length) return
  const key = (c: { mod: string; sym: string }) => c.mod + '\0' + c.sym
  const ccs: Cc[] = [], freed: Cc[] = hadFreed.map(c => ({ ...c }))
  for (const c of had) {
    if (want.has(key(c)) && !(kits.has(key(c)) && fxTaken.includes(c.cc))) ccs.push({ ...c })
    else {
      freed.push({ ...c })
      notes.push(`${c.mod} ${c.sym}: CC ${c.cc} freed, and kept for it until the unused CCs run out`)
    }
  }
  const used = new Set([...ccs, ...freed].map(c => c.cc))
  const held = new Set(reserved)
  const unused = pool.filter(cc => !used.has(cc) && !held.has(cc))
  const drives = pool.filter(cc => !used.has(cc) && held.has(cc))
  const have = new Set(ccs.map(key))
  const hint = ', which a +Drive field holds: the Drive Loader gives that field another'
  const todo = [...want].filter(k => !have.has(k)).map(k => { const [mod, sym] = k.split('\0'); return { mod, sym } }).sort(byModSym)
  for (const { mod, sym } of todo) {
    const k = mod + '\0' + sym
    const ok = (cc: number) => !(kits.has(k) && fxTaken.includes(cc))
    const same = freed.filter(c => key(c) === k && ok(c.cc))
    const fresh = unused.filter(ok)
    const free1 = freed.filter(c => ok(c.cc) && !held.has(c.cc))
    const older = free1.length ? free1 : freed.filter(c => ok(c.cc))
    const lastly = drives.filter(ok)
    let c: Cc
    if (same.length) {
      c = same[same.length - 1]
      freed.splice(freed.indexOf(c), 1)
      notes.push(`${mod} ${sym}: back with CC ${c.cc}${held.has(c.cc) ? hint : ''}`)
    } else if (fresh.length) {
      unused.splice(unused.indexOf(fresh[0]), 1)
      c = { mod, sym, cc: fresh[0] }
      notes.push(`${mod} ${sym}: CC ${c.cc}`)
    } else if (older.length && (!held.has(older[0].cc) || !lastly.length)) {   // the never-used CCs are gone: the one freed longest ago
      const old = older[0]
      freed.splice(freed.indexOf(old), 1)
      c = { mod, sym, cc: old.cc }
      notes.push(`${mod} ${sym}: CC ${c.cc} (was ${old.mod} ${old.sym}'s)${held.has(c.cc) ? hint : ''}`)
    } else if (lastly.length) {                 // only the +Drive's are left
      drives.splice(drives.indexOf(lastly[0]), 1)
      c = { mod, sym, cc: lastly[0] }
      notes.push(`${mod} ${sym}: CC ${c.cc}${hint}; no other is left`)
    } else {
      notes.push(`${mod} ${sym}: no CC left (all ${pool.length} are taken); it is on MIDI by its NRPN only`)
      continue
    }
    ccs.push(c)
  }
  lock.ccs = ccs.sort((a, b) => a.cc - b.cc)
  lock.freed_ccs = freed
}

/** -> the placed fields with an init, in their slots' order (slot 1 first). Throws ModError. store._inited. */
function inited(lock: Lock): Field[] {
  const out = lock.fields.filter(f => f.init)
  if (out.length > MAX_INITS) throw new ModError(`the mods give ${out.length} storage fields an init; the core keeps at most ${MAX_INITS}`)
  return out
}

/** The placed fields a descriptor's 16-bit offset can't reach (an extension field from bit WIDE), in the lockfile's
 * order: FIELDS_TABLE's entries 0.. (core-ar2 0.28). store._wide. */
function wideFields(lock: Lock): Lock['fields'] {
  return lock.fields.filter(f => f.offset >= WIDE || f.count || f.bytes)
}

/** -> {mod\0sym: descriptor} of the placed fields: scope in bits 28..31, width in 22..27, the init's slot in 16..21
 * (0: none), the offset in 0..15; a wide field has scope SC_TABLE and its FIELDS_TABLE index in 0..15.
 * store.descriptors. */
export function descriptors(lock: Lock): Map<string, number> {
  const slot = new Map(inited(lock).map((f, i) => [f.mod + '\0' + f.sym, i + 1]))
  const wide = new Map(wideFields(lock).map((f, i) => [f.mod + '\0' + f.sym, i]))
  return new Map(lock.fields.map(f => {
    const k = f.mod + '\0' + f.sym
    const at = wide.has(k) ? (SC_TABLE << 28) | wide.get(k)! : (SCOPE_NUM[f.scope] << 28) | f.offset
    return [k, (at | ((f.bytes ? 0 : f.bits) << 22) | ((slot.get(k) ?? 0) << 16)) >>> 0]
  }))
}

/** -> the table FIELDS_TABLE's entries (core-ar2 0.28), 12 bytes each, by index: the field's scope in bits 28..31 and
 * its kind (KIND_FIELD, KIND_ARRAY, KIND_BLOB, KIND_COLD) in 24..27, and
 * SCENE_FLAG, PERF_FLAG or STEP_FLAG for a scene-, perf- or step-scope field (scenes: mod + '\0' + sym -> 'scene', 'perf'
 * or 'step'), with an array's element width in bits 0..5; its first bit; an array's elements, a blob's bytes, else 0.
 * A cold blob's scope is its x scope's number, its first bit in the cold area's part of that scope.
 * store.field_entries. */
export const KIND_FIELD = 0, KIND_ARRAY = 1, KIND_BLOB = 2, KIND_COLD = 3   // FIELDS_TABLE's kinds (KIND_COLD: core-ar2 0.29)

export function fieldEntries(lock: Lock, samples: [string, string][] = [], scenes: Map<string, string> = new Map()): Uint8Array[] {
  const smp = new Set(samples.map(([m, s]) => m + ' ' + s))
  return wideFields(lock).map(f => {
    const e = new Uint8Array(12), v = new DataView(e.buffer)
    const c = CSCOPES.includes(f.scope)
    const sc = scenes.get(f.mod + '\0' + f.sym)
    const per = sc !== undefined && f.count ? SCENE_SCOPES[sc] | f.bits : 0
    v.setUint32(0, ((SCOPE_NUM[c ? 'x' + baseScope(f.scope) : f.scope] << 28)
      | ((c ? KIND_COLD : f.bytes ? KIND_BLOB : f.count ? KIND_ARRAY : KIND_FIELD) << 24)
      | (smp.has(f.mod + ' ' + f.sym) ? SAMPLE_FLAG | (f.count ? f.bits : 0) : 0) | per) >>> 0)
    v.setUint32(4, f.offset)
    v.setUint32(8, f.bytes || f.count || 0)
    return e
  })
}

/** -> the table core_field_inits' entries: each init, 4 bytes, by slot. store.init_entries. */
export function initEntries(lock: Lock): Uint8Array[] {
  return inited(lock).map(f => { const out = new Uint8Array(4); new DataView(out.buffer).setUint32(0, f.init!); return out })
}

/** -> the table core_handles' entries: the descriptor of each placed field in handles ([mod, sym]), 4 bytes each, in the
 * lockfile's order. store.handle_entries. */
export function handleEntries(lock: Lock, handles: [string, string][] = []): Uint8Array[] {
  const desc = descriptors(lock), want = new Set(handles.map(([m, sy]) => m + '\0' + sy))
  return lock.fields.filter(f => want.has(f.mod + '\0' + f.sym))
    .map(f => { const out = new Uint8Array(4); new DataView(out.buffer).setUint32(0, desc.get(f.mod + '\0' + f.sym)!); return out })
}

/** -> [{name: value}, the IDs' table entries] for the linker. store.symbols. */
export function symbols(lock: Lock, devKey: string | null = null): [Map<string, number>, Uint8Array[]] {
  const g = lock.generation, sp = lock.split
  const out = new Map<string, number>()
  out.set('__store_gen', ((g.sound << 24) | (g.kit << 16) | (g.global << 8) | g.track) >>> 0)
  out.set('__store_gen2', ((g.pattern << 24) | (g.project << 16) | (sp.track << 8) | sp.pattern) >>> 0)
  const desc = descriptors(lock)
  for (const f of lock.fields) out.set(f.sym, desc.get(f.mod + '\0' + f.sym)!)
  const geo = devKey === null ? null : extGeometry(lock, devKey)
  if (geo) {                            // core-ar2 0.28: the extension's record sizes and generations
    const z = geo.size, xg = lock.generation
    out.set('__xsz1', ((z.xsound << 16) | z.xkit) >>> 0)
    out.set('__xszg', z.xglobal)
    out.set('__xszp', z.xproject)
    out.set('__xsz3', ((z.xtrack << 16) | z.xpattern) >>> 0)
    out.set('__xgen1', ((xg.xsound << 24) | (xg.xkit << 16) | (xg.xglobal << 8) | xg.xtrack) >>> 0)
    out.set('__xgen2', ((xg.xpattern << 24) | (xg.xproject << 16) | geo.sectors) >>> 0)
  }
  const cg = coldGeometry(lock)
  if (cg) {                             // core-ar2 0.29: the cold layout (mods/core-ar2/cold.c, cold_layout_from)
    out.set('__xcold1', cg.cproject)
    out.set('__xcold2', ((g.cproject << 24) | (g.cglobal << 16) | cg.cglobal) >>> 0)
  }
  const ids = [idVal(lock.id, 'id'), ...lock.ancestors.map(a => idVal(a, 'ancestor'))]
  return [out, ids.map(i => new Uint8Array([i >>> 24, (i >>> 16) & 255, (i >>> 8) & 255, i & 255]))]
}

export type ExtGeometry = { size: Record<string, number>; count: Record<string, number>; at: Record<string, number>;
  record: Record<string, number>; sectors: number; clip: number; packed: number; ram: number }

const EXT_ORDER = ['project', 'global', 'sound', 'kit', 'pattern', 'track']

/** The sectors count records of rec bytes take: as many as fit in a sector's payload each, or a record over several.
 * store._ext_sectors. */
function extSectors(rec: number, count: number): number {
  if (!rec || !count) return 0
  return rec <= EXT_PAYLOAD ? Math.ceil(count / Math.floor(EXT_PAYLOAD / rec)) : count * Math.ceil(rec / EXT_PAYLOAD)
}

/** The extension a lockfile's fields need (core-ar2 0.28), or null where it has none. On the card the payload runs
 * over each sector's first EXT_PAYLOAD bytes from sector 1: the project's record, the 4 global slots', the sounds', the kits',
 * the patterns' and their tracks' (the device's tracks a pattern, under the pattern's handle), each scope from a sector of its own; no
 * record smaller than a sector's payload crosses one, and a larger one starts a sector, so no field crosses a sector.
 * In RAM the records run back to back with none of the card's filler: packed, then the sector map (2 bytes a sector),
 * each rounded to 16, then the clip and the device's track copies, each rounded to 16, and the runs' staging (ram). A scope with no field has no records. Throws when it passes 2 MiB. store.ext_geometry. */
export function extGeometry(lock: { generation?: Record<string, number>; next: Record<string, number> }, devKey: string, limit = true): ExtGeometry | null {
  if (!lock.generation || !Object.hasOwn(lock.generation, 'xsound')) return null
  const x = spec(devKey).ext!
  const size: Record<string, number> = Object.fromEntries(XSCOPES.map(s => [s, Math.ceil(lock.next[s] / 8)]))
  if (!Object.values(size).some(v => v)) return null
  const rec: Record<string, number> = { project: size.xproject, global: size.xglobal, sound: size.xsound, kit: size.xkit,
    pattern: size.xpattern, track: size.xtrack }
  const count: Record<string, number> = { project: 1, global: 4 }
  for (const s of ['sound', 'kit', 'pattern']) count[s] = x.records[s]
  count.track = count.pattern * x.tracks
  const at: Record<string, number> = {}
  let p = 0
  for (const s of EXT_ORDER) {
    if (!rec[s]) count[s] = 0
    at[s] = p
    p += EXT_PAYLOAD * extSectors(rec[s], count[s])
  }
  const sectors = 1 + p / EXT_PAYLOAD
  if (sectors > EXT_SECTORS && limit)         // limit false: the geometry all the same (the boot allocator's fit)
    throw new ModError(`the mods' extension fields need ${sectors} sectors of a project's extension; it has ${EXT_SECTORS}`)
  const clip = Math.max(rec.sound, rec.kit + x.kitSounds * rec.sound, rec.pattern + x.tracks * rec.track)
  const packed = EXT_ORDER.reduce((n, s) => n + rec[s] * count[s], 0)
  return { size, count, at, record: rec, sectors, clip, packed,
    ram: ((packed + 15) & ~15) + ((2 * sectors + 15) & ~15) + ((clip + 15) & ~15) + x.trackCopies * ((rec.track + 15) & ~15) + 512 * EXT_RUN }
}

/** The cold blobs a lockfile's fields need (core-ar2 0.29): {cproject: bytes of the project's part of a cold area,
 * cglobal: of a global slot's}, or null where it has none. store.cold_geometry. */
export function coldGeometry(lock: { generation?: Record<string, number>; next: Record<string, number> }): Record<string, number> | null {
  if (!lock.generation || !Object.hasOwn(lock.generation, 'cproject')) return null
  const out: Record<string, number> = Object.fromEntries(CSCOPES.map(s => [s, Math.ceil(lock.next[s] / 8)]))
  return Object.values(out).some(v => v) ? out : null
}

/** -> the table core_lock_codes' entries: {field descriptor, code}, 8 bytes each, by code; the code of a field in lfos
 * ([mod, sym]) has LFO_FLAG set, of one in rough SMOOTH_OFF, of one in routes ROUTE_FLAG, of a CV field CV_FLAG (by kind,
 * then code, where codes have kinds). store.code_entries. */
export function codeEntries(lock: Lock, lfos: [string, string][] = [], rough: [string, string][] = [], routes: [string, string][] = []): Uint8Array[] {
  const desc = descriptors(lock)
  const lfo = new Set(lfos.map(([m, sy]) => m + '\0' + sy))
  const jump = new Set(rough.map(([m, sy]) => m + '\0' + sy))
  const route = new Set(routes.map(([m, sy]) => m + '\0' + sy))
  return (lock.codes ?? []).map(c => {
    const out = new Uint8Array(8), dv = new DataView(out.buffer)
    dv.setUint32(0, desc.get(c.mod + '\0' + c.sym)!)
    dv.setUint32(4, c.code | (lfo.has(c.mod + '\0' + c.sym) ? LFO_FLAG : 0) | (jump.has(c.mod + '\0' + c.sym) ? SMOOTH_OFF : 0) | (route.has(c.mod + '\0' + c.sym) ? ROUTE_FLAG : 0)
      | (c.kind === 'cv' ? CV_FLAG : 0))
    return out
  })
}

/** -> the table core_lock_ccs' entries: {field descriptor, CC}, 8 bytes each, by CC. store.cc_entries. */
export function ccEntries(lock: Lock): Uint8Array[] {
  const desc = descriptors(lock)
  return (lock.ccs ?? []).map(c => {
    const out = new Uint8Array(8), dv = new DataView(out.buffer)
    dv.setUint32(0, desc.get(c.mod + '\0' + c.sym)!)
    dv.setUint32(4, c.cc)
    return out
  })
}

export const dumps = (lock: Lock): string => pyDumps(lock, 1) + '\n'

export const TRAILER = 'ELKSTORE'

/** The lockfile as the build carries it, after the mods' image: TRAILER, its length (4 bytes, big-endian), then
 * dumps(lock). Nothing reads it on the unit: it is there so the lockfile can be taken back out (fromImage). */
export function trailer(lock: Lock): Uint8Array {
  const text = new TextEncoder().encode(dumps(lock))
  const out = new Uint8Array(12 + text.length)
  out.set(new TextEncoder().encode(TRAILER))
  new DataView(out.buffer).setUint32(8, text.length)
  out.set(text, 12)
  return out
}

/** A built main OS image -> the lockfile it carries, or null. */
export function fromImage(image: Uint8Array): Lock | null {
  const m = new TextEncoder().encode(TRAILER)
  let at = -1
  for (let i = image.length - m.length; i >= 0 && at < 0; i--) if (m.every((b, j) => image[i + j] === b)) at = i
  if (at < 0) return null
  const n = new DataView(image.buffer, image.byteOffset).getUint32(at + 8)
  let lock: unknown
  try {
    lock = JSON.parse(new TextDecoder('ascii', { fatal: true }).decode(image.subarray(at + 12, at + 12 + n)))
  } catch {
    throw new ModError("the build's lockfile cannot be read")
  }
  checkLock(lock, (lock as any)?.device)
  return lock as Lock
}
