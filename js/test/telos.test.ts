// SPDX-License-Identifier: GPL-3.0-or-later
// TELOS's store over SysEx against what TELOS's tools/telos.py sent and got (test/telos-vectors.json, from
// tools/telos_vectors.py, against its tests' fake unit): the same requests byte for byte, in the same order, the same
// results and the same messages, for the `unit` commands and Unit's calls. Also its requests, reply parsing and
// mod_entry.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { fromHex, toHex } from '../src/bytes.ts'
import { ModError } from '../src/elemod.ts'
import * as telos from '../src/telos.ts'
import { unpack7 } from '../src/datarpc.ts'

const V = JSON.parse(readFileSync(new URL('./telos-vectors.json', import.meta.url), 'utf8'))
const hex = (s: string) => fromHex(s)!

test('requests and replies: telos.request and telos.parse_reply', () => {
  assert.equal(telos.CHUNK, V.chunk)
  assert.deepEqual(Object.fromEntries(Object.entries(telos.HINT)), V.hint)          // the refusal codes' hints
  for (const r of V.requests) assert.equal(toHex(telos.request(r.cmd, r.seq, hex(r.body))), r.raw)
  for (const r of V.replies) {
    const p = telos.parseReply(hex(r.raw))
    assert.deepEqual(p && [p[0], p[1], p[2], toHex(p[3])], r.parsed, r.raw)
  }
})

/** A port that plays a recorded session back: each request must be the one the Python sent, and the replies read after
 * it are the ones the Python read. */
class Replay {
  log: { send: string; replies: (string | null)[] }[]
  at = -1; got = 0
  constructor(log: Replay['log']) { this.log = log }
  send(raw: Uint8Array) {
    this.at++
    assert.ok(this.at < this.log.length, `request ${this.at} past the recording: ${toHex(raw)}`)
    assert.equal(toHex(raw), this.log[this.at].send, `request ${this.at}`)
    this.got = 0
  }
  async receive(_ms: number) {
    const r = this.log[this.at].replies[this.got++]
    assert.notEqual(r, undefined, `request ${this.at}: more replies read than the Python read`)
    return r === null ? null : hex(r)
  }
  done() { assert.equal(this.at + 1, this.log.length, 'every request the Python sent') }
}

const files: Record<string, Uint8Array> = Object.fromEntries(Object.entries<string>(V.files).map(([n, h]) => [n, hex(h)]))

/** `telos.py unit CMD` (_unit_run) on telos.ts: what the view does for each. Each command is a new Unit, as
 * unit_main's, so its sequence numbers start again. */
async function cli(port: Replay, a: { cmd: string; mods?: string[]; name?: string; off?: boolean; device?: string }) {
  const u = new telos.Unit(port, a.device ?? 'digitone-mk1')
  u.busyWaitMs = 0
  if (a.cmd === 'add' && u.dev.drive) {
    // _drive_run: no format, no removal first; files left off end in one message
    const left = await telos.sendDrive(u, (a.mods ?? []).map(n => telos.modEntry(n, files[n], u.dev.key, !a.off)))
    if (left.length) throw new ModError(telos.leftOffMessage(left))
    return
  }
  if (a.cmd === 'add') {
    // _unit_run reads the files after its info and format; the entries are the same either way
    await telos.send(u, (a.mods ?? []).map(n => telos.modEntry(n, files[n], u.dev.key, !a.off)))
    return
  }
  await u.info()
  if (a.cmd === 'format') await u.format()
  else if (a.cmd === 'on' || a.cmd === 'off') await u.set(a.name!, a.cmd === 'on')
  else if (a.cmd === 'remove') await u.remove(a.name!)
  else if (a.cmd === 'restart') await u.restart()
  else throw new Error(a.cmd)
}

test('sessions: the same requests and results as telos.py, call for call', async () => {
  for (const s of V.sessions) {
    const port = new Replay(s.log), u = new telos.Unit(port, s.device ?? 'digitone-mk1')
    u.busyWaitMs = 0
    for (let i = 0; i < s.steps.length; i++) {
      const step = s.steps[i], want = s.results[i]
      let got: any
      try {
        const v = step.call ? await (u as any)[step.call](...step.args) : await cli(port, step)
        got = { ok: v ?? null }
      } catch (e) {
        if (!(e instanceof ModError)) throw e
        got = { error: e.message }
      }
      assert.deepEqual(got, want, `${s.name}, step ${i} (${JSON.stringify(step)})`)
    }
    port.done()
  }
})

test('no reply: the same message', async () => {
  const silent = { send() {}, receive: async () => null }
  await assert.rejects(new telos.Unit(silent, 'digitone-mk1', 10).info(), (e: Error) => e.message === V.silent)
})

test('mod_entry: the same names, titles and refusals', () => {
  for (const c of V.entries) {
    let got: any
    try {
      const e = telos.modEntry(c.name, hex(c.raw), c.device)
      got = { name: e.name, title: e.title, on: e.on }
    } catch (e) {
      got = { error: (e as Error).message }
    }
    assert.deepEqual(got, c.result, `${c.name} on ${c.device}`)
  }
  // JSON's own message is the browser's; the rest is the Python's
  assert.throws(() => telos.modEntry('bad.elemod', Uint8Array.from([0x7b, 0x78]), 'digitone-mk1'),
    (e: Error) => e.message.startsWith(V.bad_json.split(' (')[0] + ' ('))
})

test('the port names: the longest device name a port holds', () => {
  assert.equal(telos.deviceForPort('Elektron Digitone')?.key, 'digitone-mk1')
  assert.equal(telos.deviceForPort('Digitone II MIDI 1')?.key, 'digitone-mk2')
  assert.equal(telos.deviceForPort('Elektron Digitakt II')?.key, 'digitakt-mk2')
  assert.equal(telos.deviceForPort('Model:Samples')?.key, 'model-samples')
  assert.equal(telos.deviceForPort('Elektron Analog Rytm MKII')?.key, 'analog-rytm-mk2')
  assert.equal(telos.deviceForPort('Elektron Analog Four MKII')?.key, 'analog-four-mk2')
  assert.throws(() => telos.deviceOf('octatrack'), /TELOS has no store on octatrack/)
})

/** A store-side stand-in for send(): what it asked, and a failing add when told to. */
function fakeUnit(free: number, have: { name: string; size: number }[], failAdd = false) {
  const calls: string[] = []
  const u = {
    info: async () => ({ store: true, free }),
    format: async () => { calls.push('format') },
    read: async () => have,
    remove: async (n: string) => { calls.push(`remove ${n}`) },
    add: async (e: { name: string }) => { calls.push(`add ${e.name}`); if (failAdd) throw new Error('port lost') },
  }
  return { u: u as unknown as telos.Unit, calls }
}
const entry = (name: string, bytes: number) => ({ name, title: name, on: true, data: new Uint8Array(bytes) }) as telos.ModEntry

test('send refuses a file with no room before it removes the old copy', async () => {
  const { u, calls } = fakeUnit(2, [{ name: 'a.elemod', size: 1024 }])
  await assert.rejects(telos.send(u, [entry('a.elemod', 8192)]), /needs 8 KB and the store has 2 KB free; nothing was sent/)
  assert.deepEqual(calls, [])
})

test('send counts the old copy\'s room, and says when a replaced file was lost', async () => {
  const ok = fakeUnit(2, [{ name: 'a.elemod', size: 2048 }])
  await telos.send(ok.u, [entry('a.elemod', 3072)])
  assert.deepEqual(ok.calls, ['remove a.elemod', 'add a.elemod'])
  const bad = fakeUnit(8, [{ name: 'a.elemod', size: 512 }], true)
  await assert.rejects(telos.send(bad.u, [entry('a.elemod', 512)]), /port lost \(the unit's old a.elemod was removed first: send it again\)/)
})

test('S_NO_FIT: the refusal named, as telos.refusal', () => {
  const body = new Uint8Array(36)
  body.set([33, 0, 0, 64])
  assert.equal(telos.refusal(body), `E33 payloads 64 (${telos.HINT[33]})`)
  body.set([17, 0, 0, 0])
  body.set(new TextEncoder().encode('ram 12 KB'), 4)
  assert.equal(telos.refusal(body), 'E17 room: ram 12 KB')
  assert.equal(telos.refusal(new Uint8Array(2)), '')
})

test('READ (protocol 2): readFile goes by the length of each reply (384 from the loaders) and joins them (telos_unit.Unit.read_file)', async () => {
  const data = Uint8Array.from({ length: 1300 }, (_x, i) => i & 0xff)
  const asked: number[] = []
  let reply: Uint8Array | null = null
  const port = {
    send(raw: Uint8Array) {
      assert.equal(raw[4], telos.C_READ)
      const body = unpack7(raw.subarray(6, raw.length - 1))
      const off = new DataView(body.buffer, body.byteOffset).getUint32(0)
      asked.push(off)
      const head = new Uint8Array(9), dv = new DataView(head.buffer)    // status 0, u32 total, u32 offset
      dv.setUint32(1, data.length); dv.setUint32(5, off)
      reply = telos.request(raw[4] | 0x40, raw[5], Uint8Array.of(...head, ...data.subarray(off, off + 384)))
    },
    async receive(_ms: number) { const r = reply; reply = null; return r },
  }
  const u = new telos.Unit(port, 'analog-rytm-mk2')
  assert.deepEqual(await u.readFile('big.elemod'), data)
  assert.deepEqual(asked, [0, 384, 768, 1152])
})

/** A protocol-3 Drive Loader (drive-loader-ar2 0.25, -a4mk2 0.11), as tests/test_drive_telos.py's harness answers:
 * INFO with every entry at +26, ENTRY2's 64-byte names, READ .tree, LINK, UNLINK, MKDIR, .store sent back. */
class Proto3 {
  sent: { cmd: number; body: Uint8Array }[] = []
  out: Uint8Array[] = []
  tree = 'D drums/\nP drums/kick.elemod\tkick.elemod\nP drums/alt.elemod\tk2.elemod\nF x/notes.txt\t12\n'
  long = 'long'.repeat(12) + '.elemod'
  send(raw: Uint8Array) {
    const cmd = raw[4], seq = raw[5], body = unpack7(raw.subarray(6, raw.length - 1))
    this.sent.push({ cmd, body })
    let rb = new Uint8Array(0)
    const be = (n: number) => Uint8Array.of(n >>> 24, (n >>> 16) & 255, (n >>> 8) & 255, n & 255)
    if (cmd === telos.C_INFO) {
      rb = new Uint8Array(28)
      rb.set([3, 1, 0, 1, 1, 0], 0)
      rb.set(new TextEncoder().encode('0.5'), 18)
      rb[27] = 2
    } else if (cmd === telos.C_ENTRY2) {
      rb = new Uint8Array(92)
      const n = body[0] === 0 ? 'kick.elemod' : this.long
      rb.set(new TextEncoder().encode(n), 12)
      rb.set(be(9), 4)
    } else if (cmd === telos.C_READ) {
      const t = new TextEncoder().encode(this.tree)
      rb = new Uint8Array(8 + t.length)
      rb.set(be(t.length), 0)
      rb.set(t, 8)
    }
    const plain = new Uint8Array(1 + rb.length)
    plain.set(rb, 1)
    this.out.push(telos.request(cmd | 0x40, seq, plain))
  }
  async receive(_ms: number) { return this.out.shift() ?? null }
}

test('protocol 3: ENTRY2, 64-byte names, .tree, LINK, UNLINK, MKDIR and .store back', async () => {
  const port = new Proto3()
  const u = new telos.Unit(port, 'analog-rytm-mk2')
  const inf = await u.info()
  assert.equal(inf.protocol, 3)
  assert.equal(inf.all, 2)
  const ents = await u.read()
  assert.deepEqual(ents.map(e => e.name), ['kick.elemod', port.long])
  assert.equal(port.sent.filter(s => s.cmd === telos.C_ENTRY2).length, 2)
  await u.set(port.long, true)
  const set = port.sent.at(-1)!
  assert.equal(set.body.length, 1 + 64)                          // a 64-byte name field from protocol 3
  assert.equal(new TextDecoder().decode(set.body.subarray(1, 1 + port.long.length)), port.long)
  assert.deepEqual(await u.tree(), [
    { kind: 'D', path: 'drums/' }, { kind: 'P', path: 'drums/kick.elemod', entry: 'kick.elemod' },
    { kind: 'P', path: 'drums/alt.elemod', entry: 'k2.elemod' }, { kind: 'F', path: 'x/notes.txt', size: 12 }])
  assert.equal(port.sent.at(-1)!.body.length, 4 + 64)             // READ .tree
  await u.link('kits/909/kick.elemod', 'kick.elemod')
  const l = port.sent.at(-1)!
  assert.equal(l.cmd, telos.C_LINK)
  assert.equal(l.body.length, 128 + 64)
  assert.equal(new TextDecoder().decode(l.body.subarray(128, 139)), 'kick.elemod')
  await u.unlink('transfers/kick.elemod')
  assert.deepEqual([port.sent.at(-1)!.cmd, port.sent.at(-1)!.body.length], [telos.C_UNLINK, 128])
  await u.mkdir('empty')
  assert.deepEqual([port.sent.at(-1)!.cmd, port.sent.at(-1)!.body.length], [telos.C_MKDIR, 128])
  await u.putStore('.store', new TextEncoder().encode('DLST'))
  const begin = port.sent.find(s => s.cmd === telos.C_BEGIN)!
  assert.equal(new TextDecoder().decode(begin.body.subarray(9, 15)), '.store')
  assert.equal(begin.body[8], 0)                                 // never `on`
})

test('protocol 3 calls are refused on an older loader', async () => {
  const u = new telos.Unit(new Proto3(), 'analog-rytm-mk2')
  u.protocol = 2
  await assert.rejects(u.tree(), /protocol 3/)
  await assert.rejects(u.link('a/b.elemod', 'b.elemod'), /protocol 3/)
})
