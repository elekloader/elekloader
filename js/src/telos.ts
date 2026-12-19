// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 irpina and the elekloader contributors.
// Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
// TELOS's store on a unit over MIDI SysEx (docs/WEB.md, "The TELOS view"). Ported from elekloader/telos's
// tools/telos.py (GPL-2.0-or-later): the requests of its `unit` commands, byte for byte, with the same messages
// (test/telos.test.ts replays what the Python sent and got, js/tools/telos_vectors.py). The unit's side is TELOS's
// upload.c; it answers one request at a time, once it has carried it out.
//
// A request is F0 7D 54 4C, the command, a 7-bit sequence number, the body in Elektron's 7-bit groups, F7; the reply
// has the command | 0x40, the same sequence number, then a status byte and the reply's body in 7-bit groups. A port is
// datarpc's: send(bytes) and receive(timeout in ms) -> one whole SysEx message or null.
import { pack7, unpack7, type Port } from './datarpc.ts'
import { ModError } from './elemod.ts'
import { crc32 } from './zip.ts'

export const HDR = Uint8Array.of(0xf0, 0x7d, 0x54, 0x4c)
export const C_INFO = 1, C_ENTRY = 2, C_BEGIN = 3, C_DATA = 4, C_END = 5, C_SET = 6, C_DELETE = 7, C_RESTART = 8,
  C_ABORT = 9, C_FORMAT = 10, C_READ = 11, C_LINK = 12, C_UNLINK = 13, C_MKDIR = 14, C_ENTRY2 = 15
/** INFO's protocol from which a Drive Loader answers READ (drive-loader-ar2 0.21, -a4mk2 0.9: no /mods route, so TELOS
 * is the only way in) */
export const READ_PROTOCOL = 2
/** INFO's protocol from which a Drive Loader answers READ .tree, LINK, UNLINK, MKDIR, ENTRY2, 64-byte names and takes
 * .store and .units back (drive-loader-ar2 0.24, -a4mk2 0.11; telos_unit.TREE_PROTOCOL) */
export const TREE_PROTOCOL = 3
export const LONG = 64                   // protocol 3's name field: 63 bytes and a NUL
export const PATH = 128                  // LINK, UNLINK, MKDIR's path field
export const CHUNK = 512                 // bytes a DATA carries (upload.c takes up to 512)
export const MAX = 63                    // the store's entries
export const DATA = 32                   // the first file sector: the store's KB are (sectors - DATA) / 2
export const ON = 1
export const S_BUSY = 1, S_DIR_FULL = 5, S_NO_ROOM = 6, S_NO_FIT = 12, S_IN_USE = 13, S_RUNNING = 14
export const STATUS: Record<number, string> = {
  1: 'busy', 2: 'a message it could not read', 3: 'no store yet (format it first)',
  4: 'a file of that name is in the store', 5: `the store holds ${MAX} mods at most`,
  6: 'no free run of sectors holds it', 7: 'out of order', 8: 'the CRC read back does not match',
  9: 'the card write failed', 10: 'not in the store', 11: 'no upload in progress',
  12: 'the build would not load with it',
  13: 'it is in the build or running: switch it off first (and restart, if it runs)',
  14: '+Drive mods are running: switch them off and restart, then format',
}
export const STATE: Record<number, string> = { 0: '', 1: 'loaded', 2: 'refused', 3: 'dropped' }
/** What to do about a boot refusal code (drive.CODES) where the store alone can't fix it, as telos.py's HINT. 15
 * (DL_R_TABLE): a contribution or an event subscription names a table the flashed build has none of that takes +Drive
 * entries; the unit gives the code, not the table's name. */
export const HINT: Record<number, string> = {
  15: 'it adds to a table or event the flashed build does not have: flash the companion mod that adds it (or a newer core) in your OS with TELOS',
  33: 'the payload table is full: switch off another mod that has a payload',
}
/** The boot's refusal codes by name (docs/FORMAT.md, "+Drive refusal codes"), as telos.py's REFUSAL: ENTRY's code and
 * S_NO_FIT's. */
export const REFUSAL: Record<number, string> = {
  1: 'missing', 2: 'changed', 3: 'too-big', 4: 'json', 5: 'format', 6: 'target', 7: 'feature', 8: 'duplicate',
  9: 'core', 10: 'requires', 11: 'conflicts', 12: 'export', 13: 'claim', 14: 'import', 15: 'table', 16: 'full',
  17: 'room', 18: 'range', 19: 'limit', 20: 'count', 21: 'site', 22: 'flashed', 23: 'early', 24: 'stock', 26: 'busy',
  27: 'region', 28: 'outside', 29: 'store', 30: 'clash', 31: 'std', 32: 'ids', 33: 'payloads',
}

/** S_NO_FIT's body (u8 code, u8 0, u16 arg, 32 bytes detail) -> 'E33 payloads 64: detail (hint)', or '' (telos.refusal). */
export function refusal(b: Uint8Array): string {
  if (b.length < 4) return ''
  const code = b[0], arg = rd16(b, 2)
  let out = `E${code} ${REFUSAL[code] ?? '?'}`
  if (arg) out += ` ${arg}`
  const detail = cstr(b.subarray(4, 36))
  if (detail) out += `: ${detail}`
  if (HINT[code]) out += ` (${HINT[code]})`
  return out
}

/** A request the unit answered with a status other than OK (telos.UnitRefused): its status, and its body (S_NO_FIT's
 * refusal). */
export class UnitRefused extends ModError {
  status: number
  body: Uint8Array
  constructor(text: string, status: number, body: Uint8Array = new Uint8Array(0)) {
    super(text)
    this.status = status
    this.body = body
  }
}

/** The devices whose TELOS takes the store over USB (telos.py's STORE), with the part of their MIDI port's name its
 * README gives `--port`. A file store (on the +Drive) waits longer for a reply: its block write. `drive`: the Drive
 * Loader answers TELOS on the +Drive's /mods (telos.py's DRIVE; elekloader's mods/drive-loader-ar2/TELOS.md): no store
 * of TELOS's own, INFO's sectors are the largest upload, a same-name upload replaces the file where it is, and SET,
 * DELETE and FORMAT can be refused (S_NO_FIT, S_IN_USE, S_RUNNING). `driveStore`: the same over the loader's own store
 * (telos.py's DRIVE_STORE: the A4 MKII, mods/drive-loader-a4mk2/TELOS.md), so INFO's sectors, free and largest are
 * that store's, and an upload needs a free run that long even when it replaces a file (S_NO_ROOM). The Octatrack's
 * store is files on its CF card. */
export type TelosDevice = { key: string; name: string; port: string; fileStore: boolean; drive?: boolean; driveStore?: boolean }
export const DEVICES: TelosDevice[] = [
  { key: 'digitone-mk1', name: 'Digitone mk1 / Digitone Keys', port: 'Digitone', fileStore: false },
  { key: 'digitakt-mk1', name: 'Digitakt mk1', port: 'Digitakt', fileStore: true },
  { key: 'digitakt-mk2', name: 'Digitakt II', port: 'Digitakt II', fileStore: true },
  { key: 'digitone-mk2', name: 'Digitone II', port: 'Digitone II', fileStore: false },
  { key: 'model-cycles', name: 'Model:Cycles', port: 'Model:Cycles', fileStore: true },
  { key: 'model-samples', name: 'Model:Samples', port: 'Model:Samples', fileStore: true },
  { key: 'analog-rytm-mk2', name: 'Analog Rytm MKII', port: 'Rytm', fileStore: true, drive: true },
  { key: 'analog-four-mk2', name: 'Analog Four MKII', port: 'Analog Four', fileStore: true, drive: true, driveStore: true },
]

export function deviceOf(key: string): TelosDevice {
  const d = DEVICES.find(x => x.key === key)
  if (!d) throw new ModError(`TELOS has no store on ${key}`)
  return d
}

/** The device a MIDI port's name is most likely: the one whose port text it holds, the longest such ("Digitone II"
 * over "Digitone"), or null. */
export function deviceForPort(name: string): TelosDevice | null {
  const low = name.toLowerCase()
  let best: TelosDevice | null = null
  for (const d of DEVICES) if (low.includes(d.port.toLowerCase()) && (!best || d.port.length > best.port.length)) best = d
  return best
}

const enc = new TextEncoder(), dec = new TextDecoder()
const cat = (...p: Uint8Array[]) => {
  const out = new Uint8Array(p.reduce((n, x) => n + x.length, 0))
  let o = 0
  for (const x of p) { out.set(x, o); o += x.length }
  return out
}
const be32 = (...v: number[]) => {
  const out = new Uint8Array(4 * v.length), dv = new DataView(out.buffer)
  v.forEach((x, i) => dv.setUint32(4 * i, x >>> 0))
  return out
}
const rd16 = (b: Uint8Array, at: number) => (b[at] << 8) | b[at + 1]
const rd32 = (b: Uint8Array, at: number) => new DataView(b.buffer, b.byteOffset).getUint32(at)
const hex2 = (n: number) => n.toString(16).padStart(2, '0')
const sleep = (ms: number) => new Promise(r => setTimeout(r, ms))

/** A NUL-ended string -> text (telos._cstr). */
export function cstr(b: Uint8Array): string {
  const z = b.indexOf(0)
  return dec.decode(z < 0 ? b : b.subarray(0, z))
}

/** A name or title in its n-byte field: at most n - 1 bytes of its UTF-8, NUL-padded (telos._name). */
export function field(s: string, n: number): Uint8Array {
  const out = new Uint8Array(n)
  out.set(enc.encode(s).subarray(0, n - 1))
  return out
}

/** One request (telos.request). */
export function request(cmd: number, seq: number, body: Uint8Array = new Uint8Array(0)): Uint8Array {
  return cat(HDR, Uint8Array.of(cmd, seq & 0x7f), pack7(body), Uint8Array.of(0xf7))
}

export type Reply = [cmd: number, seq: number, status: number, body: Uint8Array]

/** A SysEx message -> [cmd, seq, status, body], or null if it is not a TELOS reply (telos.parse_reply). */
export function parseReply(raw: Uint8Array): Reply | null {
  if (raw.length < 9 || HDR.some((b, i) => raw[i] !== b) || raw[raw.length - 1] !== 0xf7 || !(raw[4] & 0x40)) return null
  const plain = unpack7(raw.subarray(6, raw.length - 1))
  if (!plain.length) return null
  return [raw[4] & 0x3f, raw[5], plain[0], plain.subarray(1)]
}

export type Info = {
  protocol: number; store: boolean; entries: number; most: number; sectors: number; free: number; largest: number
  version: string
  /** protocol 3: every listed entry, the long names too (ENTRY2's) */
  all?: number
}
/** A line of READ .tree (protocol 3): a folder ('D', its path with a trailing /), a pointer ('P', with the library
 * entry it names) or another file ('F', with its size). */
export type TreeLine = { kind: 'D' | 'P' | 'F'; path: string; entry?: string; size?: number }
export type UnitEntry = { name: string; title: string; on: boolean; size: number; crc: number; state: number; code: number }
/** A file to send: its name in the store (31 bytes at most), its title on the unit's page, on or off, its bytes. */
export type ModEntry = { name: string; title: string; on: boolean; data: Uint8Array }

/** A file's name in the store (telos.store_name): its own, with .modwerk (Modwerk's name for the format) as .elemod, the
 * ending the loaders list. A name too long for the store loses "-experimental", then its "-os<version>" tag, then is
 * cut, with 4 hex digits of the whole name's CRC-32 so two long names never meet. */
export function storeName(name: string, nameMax = 31): string {
  const dot = name.lastIndexOf('.')
  let stem = dot > 0 ? name.slice(0, dot) : name
  let ext = dot > 0 ? name.slice(dot) : ''
  if (ext.toLowerCase() === '.modwerk') ext = '.elemod'
  const fits = (s: string) => enc.encode(s + ext).length <= nameMax
  if (fits(stem)) return stem + ext
  for (const cut of [(s: string) => s.split('-experimental').join(''), (s: string) => s.replace(/-os[0-9][0-9A-Za-z.]*$/, '')]) {
    stem = cut(stem)
    if (fits(stem)) return stem + ext
  }
  const tag = '-' + (crc32(enc.encode(name)) & 0xffff).toString(16).padStart(4, '0')
  const room = nameMax - enc.encode(tag + ext).length
  const head = new TextDecoder('utf-8', { fatal: false }).decode(enc.encode(stem).slice(0, room)).replace(/�+$/, '')
  return head.replace(/[-._]+$/, '') + tag + ext
}

/** An .elemod file -> what the store keeps of it, under its store name (storeName), or a ModError: a file for another
 * device, or not an .elemod (telos.mod_entry; `name` is the file's name, as the Python's path). JSON's own message
 * after "not an .elemod (" is the browser's, not Python's. */
export function modEntry(name: string, raw: Uint8Array, deviceKey: string, on = true, nameMax = 31): ModEntry {
  let m: unknown
  try {
    m = JSON.parse(dec.decode(raw))
  } catch (e) {
    throw new ModError(`${name}: not an .elemod (${(e as Error).message})`)
  }
  if (typeof m !== 'object' || m === null || Array.isArray(m)) throw new ModError(`${name}: not an .elemod`)
  const doc = m as Record<string, any>
  const target = doc.target && typeof doc.target === 'object' ? doc.target : {}
  const key = target.device || doc.device || null
  if (key !== deviceKey) throw new ModError(`${name}: made for ${key === null ? 'None' : key}, not ${deviceKey}`)
  const base = name.slice(Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\')) + 1)
  let title = String(doc.title || doc.id || base).toUpperCase()
  for (const cut of [' (', ':']) title = title.split(cut)[0]
  return { name: storeName(base, nameMax), title: Array.from(title).slice(0, 14).join(''), on, data: raw }
}

/** TELOS on a unit, through a port (telos.Unit). One request at a time: each waits for its reply. */
export class Unit {
  port: Port
  dev: TelosDevice
  timeoutMs: number
  seq = 0
  most = MAX                            // INFO's: the names the unit lists at most (S_DIR_FULL's message on a drive)
  busyWaitMs = 50                       // between a BUSY reply and asking again
  protocol = 0                          // INFO's, once asked: from 3 names go in 64-byte fields

  constructor(port: Port, deviceKey = 'digitone-mk1', timeoutMs?: number) {
    this.port = port
    this.dev = deviceOf(deviceKey)
    this.timeoutMs = timeoutMs ?? (this.dev.fileStore ? 30000 : 5000)   // a file store's reply waits for its block write
  }

  async call(cmd: number, body: Uint8Array = new Uint8Array(0)): Promise<Uint8Array> {
    let r: Reply | null = null
    for (let k = 0; k < 100; k++) {      // BUSY: the last request is still being carried out
      this.seq = (this.seq + 1) & 0x7f
      await this.port.send(request(cmd, this.seq, body))
      const end = Date.now() + this.timeoutMs
      for (;;) {
        const left = end - Date.now()
        const raw = left > 0 ? await this.port.receive(left) : null
        if (raw === null) throw new ModError(`no reply from the unit to command 0x${hex2(cmd)} (is TELOS flashed?)`)
        r = parseReply(raw)
        if (r && r[0] === cmd && r[1] === this.seq) break
      }
      if (r[2] !== S_BUSY) break
      await sleep(this.busyWaitMs)
    }
    const [, , status, out] = r as Reply
    if (status) {
      let why = String(STATUS[status] ?? status)
      if (status === S_DIR_FULL && this.dev.drive) why = `the unit lists ${this.most} mods at most`
      if (status === S_NO_FIT && refusal(out)) why = `${why}: ${refusal(out)}`
      throw new UnitRefused(`the unit refused command 0x${hex2(cmd)}: ${why}`, status, out)
    }
    return out
  }

  async info(): Promise<Info> {
    const b = await this.call(C_INFO)
    this.most = rd16(b, 4)
    this.protocol = b[0]
    const inf: Info = {
      protocol: b[0], store: !!b[1], entries: rd16(b, 2), most: rd16(b, 4), sectors: rd32(b, 6), free: rd32(b, 10),
      largest: rd32(b, 14), version: cstr(b.subarray(18, 26)),
    }
    if (b[0] >= TREE_PROTOCOL && b.length >= 28) inf.all = rd16(b, 26)
    return inf
  }

  /** a name's field: 64 bytes once INFO said protocol 3, else 32 */
  private name(s: string): Uint8Array { return field(s, this.protocol >= TREE_PROTOCOL ? LONG : 32) }

  private need3(what: string): void {
    if (this.protocol < TREE_PROTOCOL)
      throw new ModError(`${what} needs TELOS protocol 3 (drive-loader-ar2 0.24, -a4mk2 0.11); the unit has ${this.protocol}`)
  }

  /** The store's entries, with their boot state (STATE) and code (the boot linker's, drive.CODES). From protocol 3 by
   * ENTRY2, so names to 63 bytes too. */
  async read(): Promise<UnitEntry[]> {
    const out: UnitEntry[] = []
    const inf = await this.info()
    const long = inf.protocol >= TREE_PROTOCOL, nm = long ? LONG : 32
    for (let i = 0; i < (long ? inf.all ?? inf.entries : inf.entries); i++) {
      const b = await this.call(long ? C_ENTRY2 : C_ENTRY, Uint8Array.of(i))
      out.push({ name: cstr(b.subarray(12, 12 + nm)), title: cstr(b.subarray(12 + nm, 28 + nm)), on: !!(b[0] & ON),
        size: rd32(b, 4), crc: rd32(b, 8), state: b[1], code: b[2] })
    }
    return out
  }

  /** READ .tree (protocol 3): the MODS page's folders, the pointers in them and the other files, 3 folders deep. */
  async tree(): Promise<TreeLine[]> {
    this.need3('READ .tree')
    const out: TreeLine[] = []
    for (const line of new TextDecoder('latin1').decode(await this.readFile('.tree')).split('\n')) {
      const kind = line[0], rest = line.slice(2), tab = rest.lastIndexOf('\t')
      if (kind === 'D') out.push({ kind, path: rest })
      else if (kind === 'P' && tab > 0) out.push({ kind, path: rest.slice(0, tab), entry: rest.slice(tab + 1) })
      else if (kind === 'F' && tab > 0) out.push({ kind, path: rest.slice(0, tab), size: Number(rest.slice(tab + 1)) })
    }
    return out
  }

  /** a pointer at `path` below /mods (its folders made) to the listed mod `entry` */
  async link(path: string, entry: string): Promise<void> {
    this.need3('LINK')
    await this.call(C_LINK, cat(field(path, PATH), field(entry, LONG)))
  }

  /** the pointer at `path` goes; the mod stays (the next boot drops one nothing names) */
  async unlink(path: string): Promise<void> { this.need3('UNLINK'); await this.call(C_UNLINK, field(path, PATH)) }

  async mkdir(path: string): Promise<void> { this.need3('MKDIR'); await this.call(C_MKDIR, field(path, PATH)) }

  /** .store or .units sent back (protocol 3): checked, it waits as <name>.new and the next boot puts it in place */
  async putStore(name: '.store' | '.units', data: Uint8Array): Promise<void> {
    this.need3(`sending ${name} back`)
    await this.add({ name, title: name, on: false, data })
  }

  /** a .store.new or .units.new sent and not yet put in place, dropped */
  async dropPending(name: '.store.new' | '.units.new'): Promise<void> {
    this.need3(`dropping ${name}`)
    await this.call(C_DELETE, this.name(name))
  }

  async format(): Promise<void> { await this.call(C_FORMAT) }

  /** READ (protocol 2, the Drive Loaders): the whole of `name`, up to 384 bytes a reply, taken by its own length: .build, .status, .store, .units,
   * active or a listed mod (telos_unit.Unit.read_file). */
  async readFile(name: string): Promise<Uint8Array> {
    const parts: Uint8Array[] = []
    let got = 0, total = -1
    while (total < 0 || got < total) {
      const b = await this.call(C_READ, cat(be32(got), this.name(name)))
      total = rd32(b, 0)
      if (rd32(b, 4) !== got) throw new ModError(`READ ${name}: the unit answered offset ${rd32(b, 4)} for ${got}`)
      if (b.length === 8 && got < total) throw new ModError(`READ ${name}: no bytes at ${got} of ${total}`)
      parts.push(b.slice(8))
      got += b.length - 8
    }
    if (got !== total) throw new ModError(`READ ${name}: ${got} bytes for ${total}`)
    return cat(...parts)
  }

  async add(e: ModEntry, progress?: (sent: number, total: number) => void): Promise<void> {
    const data = e.data
    await this.call(C_BEGIN, cat(be32(data.length, crc32(data)), Uint8Array.of(e.on ? 1 : 0), this.name(e.name), field(e.title, 16)))
    try {
      for (let off = 0; off < data.length; off += CHUNK) {
        await this.call(C_DATA, cat(be32(off), data.subarray(off, off + CHUNK)))
        progress?.(Math.min(off + CHUNK, data.length), data.length)
      }
      await this.call(C_END)
    } catch (err) {
      // S_NO_FIT: only END answers it, the file saved and its SET on refused: nothing to abort
      if (err instanceof ModError && !(err instanceof UnitRefused && err.status === S_NO_FIT)) {
        try { await this.call(C_ABORT) } catch (e2) { if (!(e2 instanceof ModError)) throw e2 }
      }
      throw err
    }
  }

  async set(name: string, on: boolean): Promise<void> { await this.call(C_SET, cat(Uint8Array.of(on ? 1 : 0), this.name(name))) }
  async remove(name: string): Promise<void> { await this.call(C_DELETE, this.name(name)) }
  async restart(): Promise<void> { await this.call(C_RESTART) }
}

/** `telos.py unit add`: the store formatted first if the unit has none, a file of the same name replaced, then each
 * sent. They load after a restart. -> whether it formatted. */
export async function send(u: Unit, entries: ModEntry[], progress?: (e: ModEntry, sent: number, total: number) => void): Promise<boolean> {
  const inf = await u.info()
  if (!inf.store) await u.format()
  const have = new Map((await u.read()).map(e => [e.name, e.size]))
  const secs = (n: number) => Math.ceil(n / 512)
  // Room first: a file that can't fit even once its old copy is gone is refused before that copy is removed.
  let free = inf.store ? inf.free : Infinity
  for (const e of entries) {
    const old = have.has(e.name) ? secs(have.get(e.name)!) : 0
    if (secs(e.data.length) > free + old) {
      throw new ModError(`${e.name} needs ${secs(e.data.length) / 2} KB and the store has ${(free + old) / 2} KB free; nothing was sent`)
    }
    free += old - secs(e.data.length)
  }
  for (const e of entries) {
    const replaced = have.has(e.name)
    if (replaced) await u.remove(e.name)
    try {
      await u.add(e, progress && ((d, n) => progress(e, d, n)))
    } catch (err) {
      if (replaced && err instanceof Error) err.message += ` (the unit's old ${e.name} was removed first: send it again)`
      throw err
    }
  }
  return !inf.store
}

/** A file sendDrive saved whose SET on the unit refused (S_NO_FIT): its name and why. */
export type LeftOff = { name: string; why: string }

/** An upload no free run on the unit holds (S_NO_ROOM on a drive store): nothing was removed to make room. `sent`: the
 * files sent before it. */
export class NoRoom extends ModError {
  file: string
  kb: number
  sent: string[]
  constructor(name: string, kb: number, sent: string[], device: string, prog = 'telos') {
    super(`${name} not sent: no free run on the unit holds its ${kb} KB. Nothing was removed; remove a mod you no longer need (${prog} unit --device ${device} remove NAME), then add again. Sent before it: ${sent.join(', ') || 'none'}`)
    this.file = name
    this.kb = kb
    this.sent = sent
  }
}

/** `telos.py unit add` on a device whose Drive Loader answers TELOS on /mods (_drive_run): each file must fit INFO's
 * largest upload (on a drive store its largest free run), checked before anything is sent; no format and no removal
 * first (a same-name upload goes over the file where it is). A file the unit saved but whose SET on it refused is left
 * off -> those files, each with why. An upload the store has no run for stops the send (NoRoom). */
export async function sendDrive(u: Unit, entries: ModEntry[], progress?: (e: ModEntry, sent: number, total: number) => void): Promise<LeftOff[]> {
  const inf = await u.info(), store = !!u.dev.driveStore
  const kb = (e: ModEntry) => Math.floor((e.data.length + 1023) / 1024)
  for (const e of entries) {                // each must fit the stage (or the store's largest run) on its own
    if (e.data.length > inf.largest * 512) {
      throw new ModError(`${e.name} is ${kb(e)} KB and the unit takes uploads up to ${Math.floor(inf.largest / 2)} KB${store ? " (its store's largest free run)" : ''}; nothing was sent`)
    }
  }
  const left: LeftOff[] = [], sent: string[] = []
  for (const e of entries) {
    try {
      await u.add(e, progress && ((d, n) => progress(e, d, n)))
    } catch (err) {
      if (err instanceof UnitRefused && err.status === S_NO_ROOM) throw new NoRoom(e.name, kb(e), sent, u.dev.key)
      if (!(err instanceof UnitRefused) || err.status !== S_NO_FIT) throw err
      left.push({ name: e.name, why: refusal(err.body) || STATUS[S_NO_FIT] })
    }
    sent.push(e.name)
  }
  return left
}

/** telos.py's message for the files sendDrive left off. */
export function leftOffMessage(left: LeftOff[]): string {
  return `${left.length} sent but left off, the build would not load with them: ${left.map(l => l.name).join(', ')}`
}
