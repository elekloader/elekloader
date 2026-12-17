// SPDX-License-Identifier: GPL-3.0-or-later
// The build-checker, the data container and the Data router's framing against what elekloader's Python gave
// (test/drive-vectors.json, from tools/drive_vectors.py): tests/test_drive.py's fixtures on its made-up Analog Rytm MKII
// build, each set refused or loaded with the same codes, details, notes and lines.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { ANALOG_FOUR_MK2, ANALOG_RYTM_MK2, DIGITONE_MK1, devices } from '../src/devices.ts'
import { fromHex, toHex } from '../src/bytes.ts'
import * as container from '../src/container.ts'
import * as datarpc from '../src/datarpc.ts'
import * as desc from '../src/desc.ts'
import * as drive from '../src/drive.ts'
import * as drivestore from '../src/drivestore.ts'
import { ModError } from '../src/elemod.ts'

const V = JSON.parse(readFileSync(new URL('./drive-vectors.json', import.meta.url), 'utf8'))
const enc = new TextEncoder()
const file = (f: string | { hex: string } | null) => (f === null ? null : typeof f === 'string' ? enc.encode(f) : fromHex(f.hex)!)

test('the build-checker: drive.py\'s results, set for set', () => {
  ANALOG_RYTM_MK2.releases.push({ ...V.release, binSha256: '' })
  try {
    const build = drive.loadBuild(fromHex(V.build)!)
    assert.equal(build.label(), V.label)
    for (const c of V.cases) {
      const b = c.build ? drive.loadBuild(fromHex(c.build)!) : build   // a row's own build: a smaller area
      const r = drive.check(b, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
      assert.deepEqual(drive.summary(r), c.summary, c.name)
      assert.equal(drive.statusText(r), c.status, c.name)
      assert.deepEqual(drive.resultLines(r), c.lines, c.name)
    }
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})

test('TELOS: sites and regions on a build with the stock shadow, as drive.py checks them', () => {
  const T = V.telos
  DIGITONE_MK1.releases.push({ ...T.release, binSha256: '' })
  try {
    const blk = fromHex(T.build)!
    const d = desc.decode(blk)
    assert.deepEqual(d.abi, T.abi)
    assert.deepEqual(d.claims, T.claims)
    assert.deepEqual(d.shadow!.map(([a, x]) => [a, toHex(x)]), T.shadow)
    assert.deepEqual(desc.encode({ ...d, modules: d.modules }), blk)        // ABI 1.2 back, byte for byte
    const build = drive.loadBuild(blk)
    assert.ok(build.telos)
    for (const c of T.cases) {
      build.early = c.early ?? []                 // as a profile's driveEarly (the Octatrack's) gives them
      const r = drive.check(build, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
      assert.deepEqual(drive.summary(r), c.summary, c.name)
      assert.equal(drive.statusText(r), c.status, c.name)
      assert.deepEqual(drive.resultLines(r), c.lines, c.name)
    }
  } finally {
    DIGITONE_MK1.releases.pop()
  }
})

test('TELOS: where a region may go on each device, as drive.py says', () => {
  for (const D of V.telosAreas) {
    const dev = devices().find(x => x.key === D.device)!
    dev.releases.push({ ...D.release, binSha256: '' })
    try {
      const build = drive.loadBuild(fromHex(D.build)!)
      assert.ok(build.telos, D.device)
      for (const c of D.cases) {
        const r = drive.check(build, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
        assert.deepEqual(drive.summary(r), c.summary, `${D.device}: ${c.name}`)
        assert.equal(drive.statusText(r), c.status, `${D.device}: ${c.name}`)
        assert.deepEqual(drive.resultLines(r), c.lines, `${D.device}: ${c.name}`)
      }
    } finally {
      dev.releases.pop()
    }
  }
})

test('knob ids: runs and the ids entries name, on a build with F_KNOBS, as drive.py checks them', () => {
  const K = V.knobs
  ANALOG_FOUR_MK2.releases.push({ ...K.release, binSha256: '' })
  try {
    const blk = fromHex(K.build)!
    assert.deepEqual(desc.decode(blk).claims, K.claims)
    const build = drive.loadBuild(blk)
    assert.ok(build.knobs)
    for (const c of K.cases) {
      const r = drive.check(build, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
      assert.deepEqual(drive.summary(r), c.summary, c.name)
      assert.equal(drive.statusText(r), c.status, c.name)
      assert.deepEqual(drive.resultLines(r), c.lines, c.name)
    }
    for (const [hex, want] of K.stores) {     // /mods/.store with runs (format 3; the Rytm's 4), as the twin writes it
      const st = drivestore.decode(fromHex(hex)!)!
      assert.deepEqual({ knobs: st.knobs, freed_knobs: st.freed_knobs, next_knob: st.next_knob }, want)
      assert.equal(toHex(drivestore.encode(st)), hex)
    }
  } finally {
    ANALOG_FOUR_MK2.releases.pop()
  }
})

test('id pools: a build with F_POOLS, as drive.py checks it, and .stores with ids', () => {
  const P = V.pools
  ANALOG_FOUR_MK2.releases.push({ ...P.release, binSha256: '' })
  try {
    const blk = fromHex(P.build)!
    assert.deepEqual(desc.decode(blk).claims, P.claims)
    const build = drive.loadBuild(blk)
    assert.ok(build.idPools)
    for (const c of P.cases) {
      const r = drive.check(build, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
      assert.deepEqual(drive.summary(r), c.summary, c.name)
      assert.equal(drive.statusText(r), c.status, c.name)
      assert.deepEqual(drive.resultLines(r), c.lines, c.name)
    }
    for (const [hex, want, reserve] of P.stores) {   // /mods/.store with ids (format 6; the Rytm's 5), as the twin writes it
      const st = drivestore.decode(fromHex(hex)!)!
      assert.deepEqual({ pool_ids: st.pool_ids, freed_pool_ids: st.freed_pool_ids }, want)
      assert.equal(toHex(drivestore.encode(st)), hex)
      assert.deepEqual(drivestore.reserve(st), reserve)
    }
  } finally {
    ANALOG_FOUR_MK2.releases.pop()
  }
})

test('machine slots: a build with F_MACHINES, as drive.py checks it, and .stores with slots', () => {
  const M = V.machines
  ANALOG_RYTM_MK2.releases.push({ ...M.release, binSha256: '' })
  try {
    const blk = fromHex(M.build)!
    assert.deepEqual(desc.decode(blk).claims, M.claims)
    const build = drive.loadBuild(blk), plain = drive.loadBuild(fromHex(M.noMachines)!)
    assert.ok(build.machines && !plain.machines)
    for (const c of M.cases) {
      const r = drive.check(c.nomachines ? plain : build, c.files.map(([n, f]: [string, any]) => [n, file(f)]))
      assert.deepEqual(drive.summary(r), c.summary, c.name)
      assert.equal(drive.statusText(r), c.status, c.name)
      assert.deepEqual(drive.resultLines(r), c.lines, c.name)
    }
    for (const [hex, want, reserve] of M.stores) {   // /mods/.store with slots (flags bit 1), as the twin writes it
      const st = drivestore.decode(fromHex(hex)!)!
      assert.deepEqual({ machines: st.machines, freed_machines: st.freed_machines }, want)
      assert.equal(toHex(drivestore.encode(st)), hex)
      assert.deepEqual(drivestore.reserve(st), reserve)
    }
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})

test('every host refusal code has a case refused with it and one that loads', () => {
  const host = Object.values(drive.CODES).map(([n]) => n)
    .filter(n => !['ok', 'missing', 'changed', 'range', 'busy', 'site', 'flashed', 'early', 'stock', 'region', 'outside',
      'payloads'].includes(n))   // payloads: tests/test_drive_payload_skip.py has its cases
  const cases = [...V.cases, ...V.knobs.cases, ...V.pools.cases, ...V.machines.cases]   // ids and pool: on the A4's builds; machines: the Rytm's
  for (const code of host) {
    assert.ok(cases.some((c: any) => c.name === `${code}: refused` && c.summary.choices.some((x: any) => x.reason === code)), code)
    assert.ok(cases.some((c: any) => c.name === `${code}: loads` && c.summary.choices.every((x: any) => x.state === 'loaded')), code)
  }
})

test('the data container: the Python\'s bytes, and its refusals', () => {
  const body = fromHex(V.container.body)!
  const raw = container.wrap(body, 2, 5, 0x30313736)
  assert.equal(toHex(raw), V.container.wrapped)
  const [head, got] = container.parse(raw)
  assert.deepEqual(got, body)
  assert.deepEqual([head.family, head.device, head.release, head.type, head.file_version, head.compressed],
    [2, 5, 0x30313736, container.EMOD, 2, false])
  assert.equal(toHex(container.rewrap(head, got)), V.container.wrapped)
  assert.deepEqual(container.headerOf(raw), head)
  for (const [i, why] of [[40, 'hash'], [raw.length - 1, 'magic']] as [number, string][]) {
    const bad = raw.slice()
    bad[i] ^= 1
    assert.throws(() => container.parse(bad), (e: Error) => e instanceof ModError && e.message.includes(why))
  }
  // the build descriptor in a container reads as the bare one
  ANALOG_RYTM_MK2.releases.push({ ...V.release, binSha256: '' })
  try {
    assert.equal(drive.loadBuild(fromHex(V.container.build)!).crc, drive.loadBuild(fromHex(V.build)!).crc)
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})

test('/mods/active is written and read as the Python does', () => {
  assert.equal(drive.activeText([['a.elemod', enc.encode('x')], ['b c.elemod', new Uint8Array(0)]]), V.active.text)
  for (const [text, parsed] of V.active.parsed) assert.deepEqual(drive.parseActive(text), parsed, text)
  for (const bad of ['#x', ' a', 'a\nb', '']) assert.throws(() => drive.activeText([[bad, new Uint8Array(0)]]), ModError)
})

test('payload skip: files staged as the Python stages them, and /mods/active\'s CRC of the staged file', () => {
  for (const [f, staged, pay] of V.stage) {
    const [got, p] = drive.stage(fromHex(f)!)
    assert.equal(toHex(got), staged, f.slice(0, 80))
    assert.deepEqual(p, pay, f.slice(0, 80))
  }
  ANALOG_RYTM_MK2.releases.push({ ...V.release, binSha256: '' })
  try {
    const b = drive.loadBuild(fromHex(V.active.skip.build)!)
    assert.ok(b.payloadSkip)
    assert.equal(drive.activeText(V.active.skip.files.map(([n, h]: [string, string]) => [n, fromHex(h)!]), b), V.active.skip.text)
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})

test('the 7-bit packing: the Python\'s bytes, and back', () => {
  for (const [data, packed] of V.pack7) {
    assert.equal(toHex(datarpc.pack7(fromHex(data)!)), packed)
    assert.equal(toHex(datarpc.unpack7(fromHex(packed)!)), data)
  }
})

/** A port that replays `elekloader mods`' recorded exchange: each message sent must be the one the CLI sent, and the
 * replies come back as the fake unit gave them. */
class Replay implements datarpc.Port {
  log: [string, string][]
  queue: Uint8Array[] = []
  constructor(log: [string, string][]) { this.log = [...log] }
  send(raw: Uint8Array) {
    const next = this.log.shift()
    assert.ok(next && next[0] === 'send', 'a message the CLI did not send')
    assert.equal(toHex(raw), next[1])
    while (this.log.length && this.log[0][0] === 'reply') this.queue.push(fromHex(this.log.shift()![1])!)
  }
  async receive() { return this.queue.shift() ?? null }
}

test('the Data router client: the CLI\'s requests, byte for byte, over its recorded exchange', async () => {
  ANALOG_RYTM_MK2.releases.push({ ...V.release, binSha256: '' })
  try {
    let seq = 0, head: container.Head | null = null
    for (const s of V.exchanges) {
      const port = new Replay(s.log), mods = new datarpc.Mods(new datarpc.Client(port, 200))
      mods.c.seq = seq
      let out: unknown
      try {
        if (s.op === 'build') {
          const [h, body] = await mods.get('.build')
          head = h
          out = { crc: drive.loadBuild(body).crc, head: h }
        } else if (s.op === 'put') out = (await mods.put(s.args[0], fromHex(s.args[1])!, head!)) ?? null
        else if (s.op === 'ls') out = await mods.ls()
        else if (s.op === 'get') out = toHex((await mods.get(s.args[0]))[1])
        else if (s.op === 'rm') out = (await mods.rm(s.args[0])) ?? null
        else if (s.op === 'upload') out = (await mods.upload(s.args[0], fromHex(s.args[1])!, head!)) ?? null
        else throw new Error(`a step this test doesn't know: ${s.op}`)
      } catch (e) {
        if (!(e instanceof ModError)) throw e
        out = { error: e.message }
      }
      assert.deepEqual(out, s.out, `${s.op} ${s.args[0] ?? ''}`)
      assert.equal(port.log.length, 0, `${s.op}: the CLI sent more`)
      seq = mods.c.seq
    }
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})

/** A unit serving one file; as stock, an unfinished read can't be closed. `deliver` is its port to the host. */
class OneFileUnit implements datarpc.Port {
  queue: Uint8Array[] = []
  jobs = new Map<number, [Uint8Array, number]>()
  done = new Set<number>()
  nj = 1
  body: Uint8Array
  constructor(body: Uint8Array) { this.body = body }
  send(raw: Uint8Array) {
    const msg = datarpc.unframe(raw)!, seq = (msg[0] << 8) | msg[1], cmd = msg[4], a = msg.subarray(5)
    const u32 = (b: Uint8Array, at: number) => ((b[at] << 24) | (b[at + 1] << 16) | (b[at + 2] << 8) | b[at + 3]) >>> 0
    const be = (...v: number[]) => Uint8Array.from(v.flatMap(x => [x >>> 24, (x >>> 16) & 255, (x >>> 8) & 255, x & 255]))
    let ok = 1, extra = new Uint8Array(0)
    if (cmd === datarpc.ROPEN) {
      const j = ++this.nj, chunk = u32(a, a.indexOf(0) + 1)
      this.jobs.set(j, [container.wrap(this.body, 2, 5, 0x30313736), chunk])
      extra = Uint8Array.of(...be(j, chunk), 0)
    } else if (cmd === datarpc.READ) {
      const j = u32(a, 0), s = u32(a, 4), [data, c] = this.jobs.get(j)!
      const d = data.subarray(s * c, (s + 1) * c), last = (s + 1) * c >= data.length ? 1 : 0
      if (last) this.done.add(j)
      extra = Uint8Array.of(...be(j, s, 0), last, ...be(0, d.length), ...d)
    } else if (cmd === datarpc.RCLOSE) {
      ok = this.done.has(u32(a, 0)) ? 1 : 0
      extra = Uint8Array.of(...a.subarray(0, 4), 0, 0, 0, 0)
    }
    this.deliver(datarpc.frame(Uint8Array.of(0, 0, seq >> 8, seq & 255, cmd | 0x80, ok, ...extra)), cmd)
  }
  deliver(reply: Uint8Array, _cmd: number) { this.queue.push(reply) }
  async receive() { return this.queue.shift() ?? null }
}

/** Through a host whose MIDI input drops SysEx over 1 KB (Firefox's Web MIDI on Windows): every reply longer than
 * that is lost. */
class SmallBufferUnit extends OneFileUnit {
  deliver(reply: Uint8Array, _cmd: number) { if (reply.length <= 1024) this.queue.push(reply) }
}

/** A port that damages read replies, F0 and F7 intact: `cut` replies lose 480 SysEx bytes from their middle (T463),
 * then `flip` replies have one data bit changed (T460). tests/test_drive.py's DamagingUnit. */
class DamagingUnit extends OneFileUnit {
  cut: number; flip: number; at: number; reads = 0
  constructor(body: Uint8Array, cut = 0, flip = 0, at = 1) { super(body); this.cut = cut; this.flip = flip; this.at = at }
  deliver(reply: Uint8Array, cmd: number) {
    if (cmd === datarpc.READ && ++this.reads >= this.at && reply.length >= 6 + 8 * 70) {
      if (this.cut) {
        this.cut--
        reply = Uint8Array.of(...reply.subarray(0, 6 + 8 * 8), ...reply.subarray(6 + 8 * 8 + 480))
      } else if (this.flip) {
        this.flip--
        reply = reply.slice()
        reply[6 + 8 * 40 + 3] ^= 1
      }
    }
    this.queue.push(reply)
  }
}

const big = () => new Uint8Array(256 * 110).map((_, i) => i & 255)   // 28,160 bytes: four 8 KB chunks

/** Read replies carrying what the Rytm's route answers at +10, the same word for every chunk (0x40170bd8), not the
 * chunk asked for. tests/test_drive.py's RouteWordUnit. */
class RouteWordUnit extends OneFileUnit {
  deliver(reply: Uint8Array, cmd: number) {
    if (cmd === datarpc.READ) {
      const msg = datarpc.unframe(reply)!.slice()
      new DataView(msg.buffer).setUint32(10, 0x40170bd8)
      reply = datarpc.frame(msg)
    }
    this.queue.push(reply)
  }
}

test('the route\'s word at +10 is not taken for the chunk', async () => {
  const client = new datarpc.Client(new RouteWordUnit(big()), 100)
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], big())
  assert.deepEqual(client.damaged, [])
})

test('a read reply cut short is read again, and the damaged read is kept with why (T463)', async () => {
  const client = new datarpc.Client(new DamagingUnit(big(), 1, 0, 2), 100)
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], big())
  assert.equal(client.damaged.length, 1)
  const [path, chunk, why, raw] = client.damaged[0]
  assert.deepEqual([path, chunk, why], ['/mods/big.elemod', 0x800,
    'chunk size 2048, chunk 1: the reply carries 1628 bytes; it says 2048'])
  assert.equal(raw.length, big().length + container.HEADER + container.FOOTER - 420)
  assert.equal(client.readChunk, 0x800)
})

test('a read whose hash is wrong is read again (T460)', async () => {
  const client = new datarpc.Client(new DamagingUnit(big(), 0, 1), 100)
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], big())
  assert.deepEqual(client.damaged.map(d => d[2]), ['chunk size 2048: the data container\'s hash does not match its body'])
})

test('reads damaged every time are an error that says why', async () => {
  const unit = new DamagingUnit(big(), 99), client = new datarpc.Client(unit, 100)
  await assert.rejects(client.get('/mods/big.elemod'), (e: unknown) => e instanceof datarpc.DamagedRead &&
    e.message.startsWith('reading /mods/big.elemod: every one of 3 reads came through damaged (') &&
    e.raw === client.damaged[client.damaged.length - 1][3])
  assert.deepEqual(client.damaged.map(d => d[1]), [0x800, 0x800, 0x300])
  assert.equal(client.readChunk, 0x800)
  unit.cut = 0
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], big())
})

test('a read whose replies are lost starts again with small chunks, and the client keeps that size', async () => {
  const body = new Uint8Array(256 * 44).map((_, i) => i & 255)
  const client = new datarpc.Client(new SmallBufferUnit(body), 100)
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], body)
  assert.equal(client.readChunk, 0x300)
  assert.deepEqual(container.parse(await client.get('/mods/big.elemod'))[1], body)
  assert.equal(client.readChunk, 0x300)
})

test('Mods.walk stops at DEPTH folders, and path() refuses a file a fourth folder down', async () => {
  // a route that did list a folder inside a third-level folder (the loader's own listing hides it)
  const tree = ['~T NAV/', '~T NAV/a.elemod', '~T NAV/~T A/', '~T NAV/~T A/b.elemod', '~T NAV/~T A/~T B/',
    '~T NAV/~T A/~T B/c.elemod', '~T NAV/~T A/~T B/~T C/', '~T NAV/~T A/~T B/~T C/d.elemod']
  const asked: string[] = []
  const client = {
    async ls(path: string) {
      asked.push(path)
      const rel = path === '/mods' ? '' : path.slice('/mods/'.length)
      return tree.filter(t => {
        const d = t.replace(/\/$/, '')
        return (d.includes('/') ? d.slice(0, d.lastIndexOf('/')) : '') === rel
      }).map(t => [t.replace(/\/$/, '').split('/').pop(), t.endsWith('/') ? 1 : 2, 100])
    },
  } as unknown as datarpc.Client
  const mods = new datarpc.Mods(client)
  assert.equal(datarpc.DEPTH, 3)
  assert.deepEqual((await mods.walk()).map(([p]) => p),
    ['~T NAV/a.elemod', '~T NAV/~T A/b.elemod', '~T NAV/~T A/~T B/c.elemod'])
  assert.ok(!asked.includes('/mods/~T NAV/~T A/~T B/~T C'))
  assert.equal(mods.path('~T NAV/~T A/~T B/c.elemod'), '/mods/~T NAV/~T A/~T B/c.elemod')
  assert.throws(() => mods.path('~T NAV/~T A/~T B/~T C/d.elemod'), ModError)
})

test('Mods.mkdir uploads nothing to FOLDER/.dir, then finds the folder in its parent, as the Python does', async () => {
  const calls: [string, string, Uint8Array?][] = []
  const client = {
    async put(path: string, data: Uint8Array) { calls.push(['put', path, data]) },
    async ls(path: string) { calls.push(['ls', path]); return path === '/mods/~T A' ? [['~T B', 1, 0]] : [] },
  } as unknown as datarpc.Client
  const mods = new datarpc.Mods(client)
  const head = { family: 2, device: 5, release: 0x30313736 } as container.Head
  await mods.mkdir('~T A/~T B', head)
  assert.equal(calls[0][1], '/mods/~T A/~T B/.dir')
  assert.equal(container.parse(calls[0][2]!)[1].length, 0)
  assert.deepEqual(calls[1], ['ls', '/mods/~T A'])
  await assert.rejects(mods.mkdir('~T C', head), ModError)
  calls.length = 0
  for (const bad of ['', '.x', '~T A/.x', 'a//b', 'a/b/c/d', '../x']) await assert.rejects(mods.mkdir(bad, head), ModError, bad)
  assert.equal(calls.length, 0)
})

test('Mods.move uploads "FROM\\nTO" to .mv, then reads both listings, as the Python does', async () => {
  const calls: string[] = []
  const listing: Record<string, datarpc.Entry[]> = { '/mods': [['~T A', 1, 0], ['~T C', 1, 0]], '/mods/~T A': [['x.elemod', 2, 9]], '/mods/~T C': [] }
  const client = {
    async put(path: string, data: Uint8Array) {
      calls.push(`put ${path} ${new TextDecoder().decode(container.parse(data)[1])}`)
      listing['/mods/~T C'] = [['x.elemod', 2, 9]]; listing['/mods/~T A'] = []
    },
    async ls(path: string) { calls.push(`ls ${path}`); return listing[path] },
    async get(path: string): Promise<Uint8Array> { calls.push(`get ${path}`); throw new datarpc.RpcError('no .status') },
  } as unknown as datarpc.Client
  const mods = new datarpc.Mods(client)
  const head = { family: 2, device: 5, release: 0x30313736 } as container.Head
  await mods.move('~T A/x.elemod', '~T C/x.elemod', head)
  assert.equal(calls[1], 'put /mods/.mv ~T A/x.elemod\n~T C/x.elemod')
  listing['/mods/~T C'] = [['x.elemod', 2, 9]]
  await assert.rejects(mods.move('~T C/x.elemod', '~T A/y.elemod', head, false), ModError)
  calls.length = 0
  for (const [from, to, folder] of [['~T A/x.elemod', '~T A/x.txt', false], ['active', 'a.elemod', false], ['~T A', '~T A/~T B', true],
    ['~T A', 'a/b/c/d', true], ['~T A', '.x', true], ['~T A', '~T A', true], ['a.elemod', 'a/b/c/d/a.elemod', false]] as [string, string, boolean][])
    await assert.rejects(mods.move(from, to, head, folder), ModError, `${from} ${to}`)
  assert.equal(calls.length, 0)
})

test('a file in use: its upload is pending, active reads its update, rm and move say to restart, as the Python does', async () => {
  const head = { family: 2, device: 5, release: 0x30313736 } as container.Head
  const files: Record<string, Uint8Array> = { 'x.elemod': enc.encode('OLD'), 'y.elemod': enc.encode('Y') }
  let last = '-'
  const held = new Set(['x.elemod'])
  const status = () => enc.encode(`drive-loader route\nlast: ${last}\npayloads: 1 kept, 0 lost\n` +
    [...held].map(n => `payload 0000abcd 3 /mods/${n}\n`).join(''))
  const client = {
    async put(path: string, data: Uint8Array) {
      const name = path.slice('/mods/'.length), body = container.parse(data)[1]
      if (held.has(name)) { files[name + '.new'] = body; last = `pending restart: ${name}` } else { files[name] = body; last = `saved ${name}` }
    },
    async get(path: string) {
      const name = path.slice('/mods/'.length)
      const body = name === '.status' ? status() : files[name]
      if (!body) throw new datarpc.RpcError('no such file')
      return container.wrap(body, 2, 5, 0x30313736)
    },
    async ls(path: string) { return path === '/mods' ? Object.keys(files).map(n => [n, 2, files[n].length]) : [] },
    async clear(path: string) {
      const name = path.slice('/mods/'.length)
      if (held.has(name)) throw new datarpc.RpcError('the unit refused command 0x5c')
      delete files[name]; last = `deleted ${name}`
    },
  } as unknown as datarpc.Client
  const mods = new datarpc.Mods(client)
  assert.equal(await mods.upload('y.elemod', enc.encode('Y2'), head), 'saved')
  assert.equal(await mods.upload('x.elemod', enc.encode('NEW'), head), 'pending')
  assert.deepEqual([new TextDecoder().decode(files['x.elemod']), new TextDecoder().decode(files['x.elemod.new'])], ['OLD', 'NEW'])
  assert.equal(new TextDecoder().decode((await mods.getNext('x.elemod'))[1]), 'NEW')
  assert.equal(new TextDecoder().decode((await mods.getNext('y.elemod'))[1]), 'Y2')
  assert.equal(await mods.inUse('x.elemod'), true)
  assert.equal(await mods.inUse('x.elemod.new'), false)
  await assert.rejects(mods.rm('x.elemod'), (e: Error) => e instanceof ModError && !(e instanceof datarpc.RpcError) &&
    e.message === '/mods/x.elemod is in use (its mod runs with a payload the unit keeps): restart the unit first')
  await assert.rejects(mods.move('x.elemod', 'z.elemod', head, false), /is in use .* restart the unit first/)
  await mods.rm('x.elemod.new')
  assert.equal(files['x.elemod.new'], undefined)
})

test('a name starting with a space is refused before sending, as the Python does (decided 2026-11-09)', async () => {
  const mods = new datarpc.Mods(null as unknown as datarpc.Client)
  for (const bad of [' x.elemod', 'a/ b/x.elemod'])
    assert.throws(() => mods.path(bad), ModError, bad)
  assert.throws(() => mods.folderPath(' Jazz Kit'), ModError)
  await assert.rejects(mods.move('a.elemod', ' a.elemod', null, false), ModError)
  assert.equal(mods.path('Jazz Kit /x .elemod'), '/mods/Jazz Kit /x .elemod')
})

test('the upload room: the Rytm loader\'s stage: line and the A4 MKII loader\'s room: line (drive.stage_of)', () => {
  assert.equal(drive.stageOf('drive-loader route\nstage: 3932160 bytes at 0x40c40000, free tail\n'), 3932160)
  assert.equal(drive.stageOf('drive-loader-a4mk2 route\nroom: 249229312 bytes in one run, 249229312 free; directory generation 0\n'), 249229312)
  assert.equal(drive.stageOf('drive-loader route\nlast: -\n'), null)
})

test('a build from a main OS image: its descriptor found as desc.find finds it', () => {
  ANALOG_RYTM_MK2.releases.push({ ...V.release, binSha256: '' })
  try {
    const blk = fromHex(V.build)!, img = new Uint8Array(blk.length + 300)
    img.set(Uint8Array.of(0x45, 0x4c, 0x4b, 0x44, 0, 1), 10)          // a false start: not a whole descriptor
    img.set(blk, 101)
    assert.deepEqual(desc.find(img), [101])
    assert.equal(drive.loadBuild(img).label(), V.label)
    assert.throws(() => drive.loadBuild(new Uint8Array(64)), /the build has no build descriptor/)
  } finally {
    ANALOG_RYTM_MK2.releases.pop()
  }
})
