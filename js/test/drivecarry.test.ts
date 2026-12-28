// SPDX-License-Identifier: GPL-3.0-or-later
// Mod storage that carries over between a mod built in and the same mod on the +Drive (docs/DRIVE.md, "Places the
// flashed build keeps"), against what elekloader's Python gave (test/drivecarry-vectors.json, from
// tools/drivecarry_vectors.py), call for call.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { Bridge } from '../src/bridge.ts'
import { fromHex, sha, toHex } from '../src/bytes.ts'
import * as desc from '../src/desc.ts'
import { devices } from '../src/devices.ts'
import * as drive from '../src/drive.ts'
import * as ds from '../src/drivestore.ts'
import * as store from '../src/store.ts'
import { ModError } from '../src/elemod.ts'
import { Mod2, link } from '../src/link.ts'
import { PatchError, readDriveState } from '../src/patch.ts'

const V = JSON.parse(readFileSync(process.env.DRIVECARRY_VECTORS ?? new URL('./drivecarry-vectors.json', import.meta.url), 'utf8'))

const base = (j: any) => new ds.Base(j.device, j.scopes, j.flashed_id, j.ancestors, j.codes, j.ccs, j.inits, j.room, 0,
  j.live_dst, 'core', j.ext, j.nfields, j.cold, j.keeps, j.flashed_keys, [], j.layout)

const run: Record<string, (c: any) => unknown> = {
  carry(c) {
    const [lock, keep, notes] = ds.carry(c.lock, ds.decode(fromHex(c.store))!, c.device, c.core)
    return [lock === null ? null : store.dumps(lock), keep, notes]
  },
  fit: c => ds.fit(base(c.base), new ds.Want(c.mods)),
  allocate: c => ds.allocate(base(c.base), c.prev === null ? null : ds.decode(fromHex(c.prev)), new ds.Want(c.mods)).summary(),
  'store.place': c => store.place(c.lock, c.decls, new Map(c.where.map(([m, s, v]: [string, string, store.Where]) => [m + '\0' + s, v])),
    c.device, 'core', c.core, c),
  'store.allocate'(c) {
    const [lock, notes] = store.allocate(c.lock, c.decls, c.device, c.core, c.locks, c.ccs, c.inits, c.cvs, c.drive, c.pins,
      c.moves, c.counts, c.blobs, c.carried)
    return [store.dumps(lock), notes]
  },
}

test('a build that takes the +Drive\'s places, and a boot on a build that lists its own: the Python\'s, call for call', () => {
  V.calls.forEach((c: any, i: number) => {
    const what = `call ${i + 1}, ${c.call}`
    let got: unknown
    try {
      got = run[c.call](c)
    } catch (e) {
      if (!(e instanceof ModError)) throw e
      assert.equal(e.message, c.error, what)
      return
    }
    assert.equal(c.error, undefined, what)
    assert.deepEqual(got, c.out, what)
  })
})

test('whole builds given a lockfile and a .store: link.py\'s images, descriptors, lockfiles and notes; drive.check on them', () => {
  for (const B of V.builds) {
    const dev = devices().find(d => d.key === B.device)!
    const image = new Uint8Array(B.release.mainLen)
    for (let i = 0; i < image.length; i += 2) image.set([0x4e, 0x71], i)   // nops, as the Bench's image
    dev.releases.push({ ...B.release, binSha256: '' })
    try {
      for (const c of B.cases) {
        const what = `${B.device}: ${c.name}`
        const out = link(c.docs.map((d: Record<string, any>) => new Mod2(structuredClone(d), d.id)), image, c.lock, null,
          c.state === null ? null : ds.decode(fromHex(c.state)))
        assert.equal(store.dumps(out.store!), c.store, what)
        assert.deepEqual(out.storeNotes, c.notes, what)
        assert.deepEqual(out.driveCarry, c.carry, what)
        const br = new Bridge(), { mods, ...says } = c.page
        Object.assign(br.model, { stock: { ok: true }, dev, rel: dev.releases.at(-1), img: image })
        const enabled = c.docs.map((d: Record<string, any>) => br.addMod({ name: d.id + '.elemod' }, new TextEncoder().encode(JSON.stringify(d))).mod!.path)
        const given = c.state === null ? null : { store: Buffer.from(c.state, 'hex').toString('base64') }
        const live: Record<string, unknown> = br.check({ enabled, store: c.lock, drive: given })
        assert.deepEqual(Object.fromEntries(Object.entries(live).filter(([k]) => k.startsWith('drive_'))), says, what)
        if (given) assert.deepEqual(br.readDrive({ drive: given }).mods, mods, what)
        const blk = fromHex(c.desc)!, d = desc.decode(blk)
        assert.deepEqual(d.abi, d.layout ? [1, 5] : [1, 4], what)
        assert.equal(toHex(desc.encode(d)), c.desc, what)
        assert.equal(sha(out.image), c.image_sha256, what)
        for (const k of c.checks) {
          const r = drive.check(drive.loadBuild(blk), k.files.map(([n, f]: [string, string]) => [n, new TextEncoder().encode(f)]))
          assert.deepEqual(drive.summary(r), k.summary, what)
        }
      }
    } finally {
      dev.releases.pop()
    }
  }
})

test('a page\'s .store that is none: read_drive, check and build say so', async () => {
  const br = new Bridge(), drive = { store: 'AAAA' }
  const r = br.readDrive({ drive })
  assert.equal(r.ok, false)
  assert.match(r.error!, /^the unit's \.store is not a \.store or \.units the Drive Loader wrote/)
  assert.equal(br.check({ enabled: [], drive }).headline, 'The unit\'s .store cannot be read')
  br.model.stock = { ok: true, path: '/work/stock/x.syx' }
  assert.equal((await br.build({ enabled: [], version: '', name: 'x', drive })).error, r.error)
  assert.deepEqual(br.info().devices.filter(d => d.drive_store).map(d => d.key), ['analog-rytm-mk2', 'analog-four-mk2'])
})

test('readDriveState: the unit\'s .store and .units, and what it says of another file', () => {
  const whole = fromHex(V.builds[0].cases.find((c: any) => c.state).state)!, [store_, units] = ds.splitUnits(whole)!
  assert.deepEqual(ds.encode(readDriveState({ path: '.store', data: store_ }, { path: '.units', data: units })), whole)
  assert.throws(() => readDriveState({ path: 'x', data: whole.slice(1) }), (e: Error) => e instanceof PatchError
    && e.message.startsWith('x is not a .store or .units the Drive Loader wrote'))
})
