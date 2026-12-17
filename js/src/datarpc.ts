// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Iced-Cream, irpina and the elekloader contributors.
// Part of elekloader, https://github.com/elekloader/elekloader (see NOTICE).
// The unit's Data router over USB MIDI (docs/FORMAT.md, "+Drive mods"). Ported from elekloader's datarpc.py
// (GPL-2.0-or-later): the same requests, byte for byte, and the same messages. A port is anything with send(bytes) and
// receive(timeout in ms) -> one whole SysEx message (F0 to F7) or null: Web MIDI on a page, a recording in a test.
//
// A message is F0 00 20 3C 10 00, the request in Elektron's 7-bit groups, F7. A request is a u16 sequence number, two
// zero bytes, a command byte and its arguments; the reply has the sequence number at +2, the command | 0x80 at +4
// and a status at +5 (1: done). datarpc.py's docstring lists the commands.
import * as container from './container.ts'
import { ModError } from './elemod.ts'
import { repr } from './py.ts'

export const HEAD = Uint8Array.of(0xf0, 0x00, 0x20, 0x3c, 0x10, 0x00)
export const LIST = 0x53, ROPEN = 0x54, READ = 0x55, RCLOSE = 0x56, WOPEN = 0x57, WRITE = 0x58, WCLOSE = 0x59, CLEAR = 0x5c
export const CHUNK = 0x2000
// a read's chunk sizes, largest first: when a reply never arrives (a host whose MIDI input drops SysEx
// over about 1 KB, as Firefox's Web MIDI and python-rtmidi on Windows), the read starts again with the
// next; 0x300 bytes travel as a SysEx message of about 920 bytes
export const READ_CHUNKS = [0x800, 0x300]
// A read's largest chunk is 0x800, not CHUNK: a reply's SysEx must fit stock's USB-MIDI send ring (Rytm 1.74
// 0x400029e0, A4 1.56 0x40003578), 4 KB of 4-byte events. A call that finds the write position at 0xfc0 or later
// waits only until fewer than (position - 63) bytes are unsent, then writes from 0, while its room test still lets
// 4,092 bytes be unsent: the first events written from 0 can land on ones the USB has not sent yet, and a slow host
// gets the event 1,008 later in that place (T480, T484). A reply of at most 1,008 events (3,024 SysEx bytes) cannot
// wrap onto itself; 0x800 travels as 2,382 SysEx bytes (elekloader/datarpc.py).
export const READ_RING_EVENTS = 1008
const noReply = (cmd: number) => `no reply from the unit to command 0x${hex2(cmd)}`
// A read reply can arrive cut short, its F0 and F7 intact (T463, 2026-11-21: 420 of /mods/.build's bytes lost behind
// the Sidecar Pi; T460: a body whose hash did not match). Each reply is checked, the whole read against its container,
// and a damaged read is read again, READ_TRIES times in all, the last with the small chunk. datarpc.READ_TRIES.
export const READ_TRIES = 3
export const FOLDER = '/mods'
export const DEPTH = 3                 // folders below FOLDER the route reaches (the loader's DL_DEPTH)
export const MKDIR = '.dir'            // an upload to FOLDER/.dir makes FOLDER (the loader's DL_MKDIR)
export const MOVE = '.mv'              // an upload of "FROM\nTO" to .mv moves FROM to TO (the loader's DL_MOVE)
export const NAME_MAX = 127, SEG_MAX = 63   // a path below FOLDER, one name in it, in bytes (DL_NAME_MAX, DL_SEG_MAX)
const parentOf = (p: string) => { const i = p.lastIndexOf('/'); return i < 0 ? '' : p.slice(0, i) }
const baseOf = (p: string) => p.slice(p.lastIndexOf('/') + 1)
export const NOTE_MAX = 63              // the route's note (route.c dl_note): 64 bytes with its 0
export const PENDING = 'pending restart:'        // route.c's note for an upload over a file in use
export const ROUTE_IN_USE = 'In use: restart first'   // route.c IN_USE: a Clear or move of one refused
export const NEW = '.new'               // skip.h DL_NEW: the update waiting for the next boot
const inUseMsg = (p: string) => `${p} is in use (its mod runs with a payload the unit keeps): restart the unit first`
/** The route's note for `name` (route.c `note`), cut as it cuts it. datarpc._note. */
const note = (what: string, name: string) => `${what} ${name}`.slice(0, NOTE_MAX)

/** `/mods/.status`'s text -> its `last:` line (the route's last commit, delete or move), or null without one.
 * datarpc.last_of. */
export function lastOf(status: string | null | undefined): string | null {
  for (const line of (status ?? '').split(/\r?\n/)) if (line.startsWith('last: ')) return line.slice(6)
  return null
}

export class RpcError extends ModError {}

/** A read whose bytes came through damaged: `raw` is what came. datarpc.DamagedRead. */
export class DamagedRead extends RpcError {
  raw: Uint8Array
  constructor(message: string, raw: Uint8Array = new Uint8Array(0)) { super(message); this.raw = raw }
}

/** A damaged read, kept for the caller: datarpc.Client.damaged's entries. */
export type Damaged = [path: string, chunk: number, why: string, raw: Uint8Array]

export interface Port {
  send(raw: Uint8Array): void | Promise<void>
  receive(timeoutMs: number): Promise<Uint8Array | null>
}

/** Bytes -> Elektron's 7-bit groups. */
export function pack7(data: Uint8Array): Uint8Array {
  const out: number[] = []
  for (let i = 0; i < data.length; i += 7) {
    const g = data.subarray(i, i + 7)
    let hi = 0
    g.forEach((b, k) => { if (b & 0x80) hi |= 0x40 >> k })
    out.push(hi, ...Array.from(g, b => b & 0x7f))
  }
  return Uint8Array.from(out)
}

/** Elektron's 7-bit groups -> bytes. */
export function unpack7(data: Uint8Array): Uint8Array {
  const out: number[] = []
  for (let i = 0; i < data.length; i += 8) {
    const hi = data[i]
    data.subarray(i + 1, i + 8).forEach((b, k) => out.push(b | (hi & (0x40 >> k) ? 0x80 : 0)))
  }
  return Uint8Array.from(out)
}

export function frame(msg: Uint8Array): Uint8Array {
  const p = pack7(msg), out = new Uint8Array(HEAD.length + p.length + 1)
  out.set(HEAD); out.set(p, HEAD.length); out[out.length - 1] = 0xf7
  return out
}

/** A SysEx message -> the message, or null if it is not one of these. */
export function unframe(raw: Uint8Array): Uint8Array | null {
  if (raw.length < 8 || HEAD.some((b, i) => raw[i] !== b) || raw[raw.length - 1] !== 0xf7) return null
  return unpack7(raw.subarray(6, raw.length - 1))
}

const latin1 = (s: string) => Uint8Array.from(s, c => c.charCodeAt(0) & 0xff)
const unlatin1 = (b: Uint8Array) => Array.from(b, c => String.fromCharCode(c)).join('')
const hex2 = (n: number) => n.toString(16).padStart(2, '0')
const be = (...w: [number, number][]) => {           // [value, bytes] -> big-endian
  const out: number[] = []
  for (const [v, n] of w) for (let k = n - 1; k >= 0; k--) out.push(Math.floor((v >>> 0) / 2 ** (8 * k)) & 0xff)
  return Uint8Array.from(out)
}
const cat = (...p: Uint8Array[]) => {
  const out = new Uint8Array(p.reduce((n, x) => n + x.length, 0))
  let o = 0
  for (const x of p) { out.set(x, o); o += x.length }
  return out
}
const rd32 = (m: Uint8Array, at: number) => new DataView(m.buffer, m.byteOffset).getUint32(at)
const path0 = (p: string) => cat(latin1(p), Uint8Array.of(0))

export type Entry = [name: string, kind: number, size: number]

/** Requests over a port. datarpc.Client. */
export class Client {
  seq = 0
  port: Port
  timeoutMs: number
  readChunk = READ_CHUNKS[0]              // the largest read chunk that has come through
  damaged: Damaged[] = []                 // every damaged read, for the caller to log or save
  private chunkUsed = READ_CHUNKS[0]
  constructor(port: Port, timeoutMs = 5000) { this.port = port; this.timeoutMs = timeoutMs }

  async call(cmd: number, args: Uint8Array = new Uint8Array(0)): Promise<Uint8Array> {
    const seq = this.seq
    this.seq = (this.seq + 1) & 0xffff
    await this.port.send(frame(cat(be([seq, 2], [0, 2]), Uint8Array.of(cmd), args)))
    const end = Date.now() + this.timeoutMs
    for (;;) {
      const left = end - Date.now()
      if (left <= 0) throw new RpcError(noReply(cmd))
      const raw = await this.port.receive(left)
      if (raw === null) continue
      const msg = unframe(raw)
      if (msg === null || msg.length < 6 || ((msg[2] << 8) | msg[3]) !== seq) continue
      if (msg[4] !== (cmd | 0x80)) throw new RpcError(`the unit answered command 0x${hex2(cmd)} with 0x${hex2(msg[4])}`)
      if (msg[5] !== 1) {
        const rest = msg.subarray(6), z = rest.indexOf(0)
        const text = unlatin1(z < 0 ? rest : rest.subarray(0, z))
        throw new RpcError(`the unit refused command 0x${hex2(cmd)}${text ? ': ' + text : ''}`)
      }
      return msg
    }
  }

  /** -> [[name, kind, size]] (kind 1 a folder, 2 an item). An item whose children byte is set can be
   * listed itself (a route's folder, as /soundbanks' banks): it is given as kind 1. Client.ls. */
  async ls(path: string): Promise<Entry[]> {
    const msg = await this.call(LIST, cat(path0(path), be([0, 4], [0, 4], [1, 1])))
    const out: Entry[] = []
    let at = 18
    while (at < msg.length) {
      const end = msg.indexOf(0, at)
      if (end < 0) throw new RpcError('a listing cut short')
      const name = unlatin1(msg.subarray(at, end)), children = msg[end + 1], kind = msg[end + 2]
      at = end + 3
      if (kind === 1) { out.push([name, 1, 0]); at += 4 }
      else { out.push(children ? [name, 1, 0] : [name, 2, rd32(msg, at + 4)]); at += 12 }
    }
    return out
  }

  /** -> the bytes the unit serves (a data container), whole: each reply checked as it comes and the container's length
   *  and CRC-32 at the end. A damaged read is read again, READ_TRIES times in all, the last with the smallest chunk;
   *  each one is kept in `damaged`. A read whose reply never arrives starts again with a smaller chunk (READ_CHUNKS);
   *  the client keeps the size that worked. */
  async get(path: string): Promise<Uint8Array> {
    const whys: string[] = []
    for (let attempt = 0; attempt < READ_TRIES; attempt++) {
      const small = attempt > 0 && attempt + 1 === READ_TRIES
      try {
        return await this.sized(path, small)
      } catch (e) {
        if (!(e instanceof DamagedRead)) throw e
        this.damaged.push([path, this.chunkUsed, e.message, e.raw])
        whys.push(e.message)
      }
    }
    throw new DamagedRead(`reading ${path}: every one of ${READ_TRIES} reads came through damaged (${whys.join('; ')})`,
      this.damaged[this.damaged.length - 1][3])
  }

  private async sized(path: string, small: boolean): Promise<Uint8Array> {
    let sizes = READ_CHUNKS.filter(c => c <= this.readChunk)
    if (small) sizes = sizes.slice(-1)
    for (let i = 0; ; i++) {
      this.chunkUsed = sizes[i]
      let data: Uint8Array
      try {
        data = await this.getChunked(path, sizes[i])
      } catch (e) {
        if (e instanceof DamagedRead) throw e
        if (!(e instanceof RpcError) || i + 1 === sizes.length || !e.message.endsWith(noReply(READ))) throw e
        continue
      }
      try {
        container.parse(data)
      } catch (e) {
        if (!(e instanceof ModError)) throw e
        throw new DamagedRead(`chunk size ${sizes[i]}: ${e.message}`, data)
      }
      if (!small) this.readChunk = sizes[i]
      return data
    }
  }

  // The bytes are counted here, never taken from a reply's progress word: stock's per-mille progress (ReadPartial,
  // done * 1000 in 32 bits) wraps past 4,294,967 bytes, and with the stage in the +Drive area's free tail a read can
  // be larger than that. Nor is the word at +10 the chunk asked for (the Rytm's route answers 0x40170bd8 there). A
  // reply for another job, or shorter than it says, is noted, and the read goes on to its last chunk, so the unit
  // closes it as any other; then it is a DamagedRead. Client._get.
  private async getChunked(path: string, chunk: number): Promise<Uint8Array> {
    let msg = await this.call(ROPEN, cat(path0(path), be([chunk, 4], [0, 1])))
    const job = rd32(msg, 6), parts: Uint8Array[] = [], bad: string[] = []
    let seq = 0
    try {
      for (; ; seq++) {
        msg = await this.call(READ, be([job, 4], [seq, 4]))
        if (msg.length < 27) throw new DamagedRead(`chunk ${seq}: a ${msg.length}-byte reply`, cat(...parts))
        const rjob = rd32(msg, 6), last = msg[18], n = rd32(msg, 23)
        if (rjob !== job) bad.push(`chunk ${seq}: the reply is job ${rjob}`)
        else if (msg.length < 27 + n) bad.push(`chunk ${seq}: the reply carries ${msg.length - 27} bytes; it says ${n}`)
        parts.push(msg.slice(27, 27 + n))
        if (last) break
      }
    } catch (e) {
      if (!(e instanceof RpcError)) throw e
      // close it, but say why the read stopped: the unit refuses to close an unfinished read
      try { await this.call(RCLOSE, be([job, 4])) } catch (e2) { if (!(e2 instanceof RpcError)) throw e2 }
      if (e instanceof DamagedRead) throw new DamagedRead(`chunk size ${chunk}, ${e.message}`, e.raw)
      throw new RpcError(`reading ${path}, chunk ${seq}: ${e.message}`)
    }
    await this.call(RCLOSE, be([job, 4]))
    if (bad.length) throw new DamagedRead(`chunk size ${chunk}, ${bad.join('; ')}`, cat(...parts))
    return cat(...parts)
  }

  /** Write `data` (a data container) to `path`. */
  async put(path: string, data: Uint8Array, progress?: (sent: number, total: number) => void): Promise<void> {
    let msg = await this.call(WOPEN, cat(be([data.length, 4]), path0(path)))
    const job = rd32(msg, 6)
    for (let seq = 0, at = 0; at < data.length; seq++, at += CHUNK) {
      const chunk = data.subarray(at, at + CHUNK)
      msg = await this.call(WRITE, cat(be([job, 4], [seq, 4], [container.crc(chunk), 4], [chunk.length, 4]), chunk))
      const took = rd32(msg, 14)
      if (took !== at + chunk.length) throw new RpcError(`the unit took ${took} bytes of ${at + chunk.length}`)
      progress?.(at + chunk.length, data.length)
    }
    msg = await this.call(WCLOSE, be([job, 4], [data.length, 4]))
    const kept = rd32(msg, 10)
    if (kept !== data.length) throw new RpcError(`the unit kept ${kept} bytes of ${data.length}`)
  }

  async clear(path: string): Promise<void> {
    await this.call(CLEAR, path0(path))
  }
}

/** `/mods` on a unit: files in and out of their containers. datarpc.Mods. */
export class Mods {
  c: Client
  folder: string
  constructor(c: Client, folder = FOLDER) { this.c = c; this.folder = folder.replace(/\/+$/, '') }

  /** `name`: a file below the folder, in up to DEPTH folders ("drums/kicks/x.elemod"). */
  path(name: string): string {
    const parts = name.split('/')
    if (!name || parts.length > DEPTH + 1 || parts.some(p => !p || p === '.' || p === '..')
        || parts.slice(0, -1).some(p => p.startsWith('.')) || parts.some(p => p.startsWith(' ')))
      throw new ModError(`${repr(name)} is not a file name in ${this.folder}`)
    return `${this.folder}/${name}`
  }

  /** One folder: [name, kind, size] (kind 1 a folder, 2 a file). */
  ls(sub = ''): Promise<Entry[]> { return this.c.ls(sub ? `${this.folder}/${sub}` : this.folder) }

  /** Every file below the folder, to DEPTH folders deep, one listing a folder: [path below the
   * folder, size], the folder's own files first, then each folder's. datarpc.Mods.walk. */
  async walk(): Promise<[string, number][]> {
    const out: [string, number][] = [], todo = ['']
    while (todo.length) {
      const sub = todo.shift() as string
      for (const [name, kind, size] of await this.ls(sub)) {
        const p = sub ? `${sub}/${name}` : name
        if (kind === 1) { if (p.split('/').length - 1 < DEPTH) todo.push(p) }
        else out.push([p, size])
      }
    }
    return out
  }

  /** -> [the container's header, the file's bytes]. */
  async get(name: string): Promise<[container.Head, Uint8Array]> {
    return container.parse(await this.c.get(this.path(name)))
  }

  /** Upload a file in a container with the unit's family, device and OS (from `head`). */
  put(name: string, raw: Uint8Array, head: container.Head, progress?: (sent: number, total: number) => void): Promise<void> {
    return this.c.put(this.path(name), container.wrap(raw, head.family, head.device, head.release), progress)
  }

  /** `put`, then make sure the unit kept the file: the route can't refuse once the upload is in (a commit that fails, as
   * into a folder that can't be made, still answers the upload), so the `last:` line of `.status` says what happened
   * to it, or without one, the listing. -> 'saved', or 'pending' when the file is in use (drive-loader-ar2 0.12: a
   * running mod's file whose payload the unit keeps): the unit keeps the upload as <name>.new and its next boot puts
   * it in place. datarpc.Mods.upload. */
  async upload(name: string, raw: Uint8Array, head: container.Head, progress?: (sent: number, total: number) => void): Promise<'saved' | 'pending'> {
    await this.put(name, raw, head, progress)
    let last: string | null = null
    try {                               // latin-1, as the route's names go out and come back
      last = lastOf(await this.statusText())
    } catch (e) { if (!(e instanceof ModError)) throw e }
    if (last !== null) {
      if (last === note(PENDING, name)) return 'pending'
      if (last !== note('saved', name)) throw new ModError(`the unit did not save ${this.path(name)}: ${last}`)
    } else if (!(await this.lsOrNone(parentOf(name))).some(([n, kind]) => n === baseOf(name) && kind === 2)) {
      throw new ModError(`the unit did not save ${this.path(name)} (see ${this.folder}/.status)`)
    }
    return 'saved'
  }

  private async statusText(): Promise<string> {
    return Array.from((await this.get('.status'))[1], b => String.fromCharCode(b)).join('')
  }

  private async statusOrNull(): Promise<string | null> {
    try { return await this.statusText() } catch (e) { if (e instanceof ModError) return null; throw e }
  }

  /** The file or folder `name` (below the folder) is in use or holds a file that is: a running mod's file whose payload
   * the unit keeps (`.status`'s `payload` lines, drive-loader-ar2 0.12). The unit refuses to delete or move it until the
   * next boot. datarpc.Mods.in_use. */
  async inUse(name: string): Promise<boolean> {
    const path = this.path(name)
    for (const line of ((await this.statusOrNull()) ?? '').split(/\r?\n/)) {
      const w = line.split(' ')
      if (w.length >= 4 && w[0] === 'payload') {
        const p = w.slice(3).join(' ')
        if (p === path || p.startsWith(path + '/')) return true
      }
    }
    return false
  }

  /** -> [header, bytes] of the file the unit's next boot links for `name`: its pending update (<name>.new, an upload
   * over a file in use) when there is one, else the file. datarpc.Mods.get_next. */
  async getNext(name: string): Promise<[container.Head, Uint8Array]> {
    if ((await this.lsOrNone(parentOf(name))).some(([n, kind]) => n === baseOf(name) + NEW && kind === 2))
      return this.get(name + NEW)
    return this.get(name)
  }

  /** Delete a file, or an empty folder; a file in use is the error that says to restart. datarpc.Mods.rm. */
  async rm(name: string): Promise<void> {
    try {
      await this.c.clear(this.path(name))
    } catch (e) {
      if (e instanceof RpcError && await this.inUse(name)) throw new ModError(inUseMsg(this.path(name)))
      throw e
    }
    if (lastOf(await this.statusOrNull()) === note(ROUTE_IN_USE + ':', name)) throw new ModError(inUseMsg(this.path(name)))
  }

  /** `sub`: a folder below the folder, up to DEPTH deep ("drums/kicks"). datarpc.Mods.folder_path. */
  folderPath(sub: string): string {
    const parts = sub.split('/')
    if (!sub || parts.length > DEPTH || parts.some(p => !p || p.startsWith('.') || p.startsWith(' ')))
      throw new ModError(`${repr(sub)} is not a folder name in ${this.folder} (up to ${DEPTH} deep, no part starting with . or a space)`)
    return `${this.folder}/${sub}`
  }

  /** Make the folder `sub` below the folder, and its parents, empty: an upload of nothing to `sub/.dir`. The route
   * can't refuse once the upload is in, so the parent's listing says whether the folder is there. datarpc.Mods.mkdir. */
  async mkdir(sub: string, head: container.Head): Promise<void> {
    this.folderPath(sub)
    await this.put(`${sub}/${MKDIR}`, new Uint8Array(0), head)
    const i = sub.lastIndexOf('/'), parent = i < 0 ? '' : sub.slice(0, i), name = sub.slice(i + 1)
    if (!(await this.ls(parent)).some(([n, kind]) => n === name && kind === 1))
      throw new ModError(`the unit did not make ${this.folderPath(sub)} (see ${this.folder}/.status)`)
  }

  private async lsOrNone(sub: string): Promise<Entry[]> {
    try { return await this.ls(sub) } catch (e) { if (e instanceof RpcError) return []; throw e }
  }

  /** `sub` (below the folder) is a folder on the unit. datarpc.Mods.is_folder. */
  async isFolder(sub: string): Promise<boolean> {
    return !!sub && (await this.lsOrNone(parentOf(sub))).some(([n, kind]) => n === baseOf(sub) && kind === 1)
  }

  /** Move or rename the file or folder `from` to `to` (paths below the folder; a folder's files and folders go with
   * it), as one upload of "FROM\nTO" to `.mv`. The route keeps /mods/active's lines naming them, refuses a name already
   * there, and keeps the depth and name rules; it can't refuse once the upload is in, so the listings say whether it
   * moved. `folder`: whether from is a folder (undefined: look in its parent). datarpc.Mods.move. */
  async move(from: string, to: string, head: container.Head, folder?: boolean): Promise<void> {
    from = from.replace(/^\/+|\/+$/g, ''); to = to.replace(/^\/+|\/+$/g, '')
    if (folder === undefined) folder = await this.isFolder(from)
    for (const p of [from, to]) {
      const parts = p.split('/')
      if (!p || parts.some(q => !q || q.startsWith('.') || q.startsWith(' ') || latin1(q).length > SEG_MAX) || latin1(p).length > NAME_MAX)
        throw new ModError(`${repr(p)} is not a name in ${this.folder}`)
    }
    if (from === to) throw new ModError(`${from} is already ${to}`)
    if (folder) {
      if (to.startsWith(from + '/')) throw new ModError(`${this.folderPath(from)} can't go into itself`)
      if (to.split('/').length > DEPTH) throw new ModError(`folders go ${DEPTH} deep below ${this.folder}`)
    } else if (!(from.endsWith('.elemod') && to.endsWith('.elemod') && baseOf(to).length > 7)) {
      throw new ModError(`a mod file is moved to a .elemod name (${repr(to)})`)
    } else if (to.split('/').length - 1 > DEPTH) {
      throw new ModError(`${repr(to)} is not a file name in ${this.folder}`)
    }
    await this.put(MOVE, latin1(`${from}\n${to}`), head)
    const there = (await this.lsOrNone(parentOf(to))).some(([n, kind]) => n === baseOf(to) && kind === (folder ? 1 : 2))
    const gone = !(await this.lsOrNone(parentOf(from))).some(([n]) => n === baseOf(from))
    if ((!there || !gone) && await this.inUse(from))
      throw new ModError(inUseMsg(folder ? this.folderPath(from) : this.path(from)))
    if (!there || !gone)
      throw new ModError(`the unit did not move ${this.folder}/${from} to ${this.folder}/${to} (see ${this.folder}/.status)`)
  }
}
