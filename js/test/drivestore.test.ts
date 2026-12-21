// SPDX-License-Identifier: GPL-3.0-or-later
// +Drive storage against what elekloader's Python gave (test/drivestore-vectors.json and drivestore-a4-vectors.json, from
// tools/drivestore_vectors.py):
// the same placements, /mods/.store bytes, notes and refusals, run by run.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { fromHex, toHex } from '../src/bytes.ts'
import * as ds from '../src/drivestore.ts'
import { ModError } from '../src/elemod.ts'

const V0 = JSON.parse(readFileSync(new URL('./drivestore-vectors.json', import.meta.url), 'utf8'))
// the Analog Four MKII's: lock codes per track kind, /mods/.store format 2
const A4 = JSON.parse(readFileSync(new URL('./drivestore-a4-vectors.json', import.meta.url), 'utf8'))

const base = (j: any) => new ds.Base(j.device, j.scopes, j.flashed_id, j.ancestors, j.codes, j.ccs, j.inits, j.room, 0,
  j.live_dst ?? false, 'core', j.ext ?? null, j.nfields ?? 0, j.cold ?? null, j.keeps ?? [], j.flashed_keys ?? null,
  j.requests ?? [])

test('the allocator: drive_store.py\'s placements, bytes and notes, step by step', () => {
  for (const [V, run] of [...V0.runs.map((r: any) => [V0, r]), ...A4.runs.map((r: any) => [A4, r])]) {
    let st: ds.State | null = null
    run.steps.forEach(([bj, [op, arg]]: [any, [string, any]], i: number) => {
      const want = run.results[i], what = `${run.name}, step ${i + 1}`
      const b = base(bj)
      if (op === 'fit') {
        assert.deepEqual({ fit: ds.fit(b, new ds.Want(arg.map((k: string) => V.mods[k]), b.requests)) }, want, what)
      } else if (op === 'forget') {
        const [s, changed] = ds.forget(st!, arg)
        st = s
        assert.deepEqual({ store: toHex(ds.encode(st)), changed }, want, what)
      } else {
        let p: ds.Placed
        try {
          p = ds.allocate(b, st, new ds.Want(arg.map((k: string) => V.mods[k]), b.requests))
        } catch (e) {
          assert.ok(e instanceof ModError, what)
          assert.deepEqual({ error: (e as Error).message }, want, what)
          return
        }
        assert.deepEqual(p.summary(), want, what)
        st = ds.decode(p.bytes)
        assert.ok(st !== null, what)
        assert.equal(toHex(ds.encode(st!)), want.store, what)
      }
    })
  }
})

test('a bad .store reads as none', () => {
  const good = fromHex(V0.runs[1].results[0].store)!
  assert.ok(ds.decode(good) !== null)
  const flip = new Uint8Array(good); flip[0x20] ^= 1
  for (const bad of [null, new Uint8Array(0), good.subarray(0, good.length - 1), new Uint8Array([...good, 0]), flip])
    assert.equal(ds.decode(bad), null)
})

test('the .store / .units split: drive_store.split_units and merge_units', () => {
  for (const run of [...V0.runs, ...A4.runs]) {    // the A4's too: codes per track kind stay in the layout
    for (const want of run.results) {
      if (!want.store) continue
      const whole = fromHex(want.store)
      const st = ds.decode(whole)
      if (st === null) continue
      const [lay, units] = ds.splitUnits(whole)!
      assert.deepEqual(ds.decode(lay)!.ccs, [])
      assert.equal(ds.decode(lay)!.knobs, undefined)
      assert.deepEqual(ds.decode(units)!.fields, [])
      assert.equal(toHex(ds.mergeUnits(lay, units)!), toHex(ds.encode(st)))
      assert.equal(toHex(ds.mergeUnits(whole, null)!), toHex(ds.encode(st)))
      assert.equal(toHex(ds.mergeUnits(null, units)!), toHex(units))
    }
  }
  assert.equal(ds.mergeUnits(null, null), null)
})

test('a .units of the other device\'s format merges as none', () => {
  const rytm = A4.runs.length && V0.runs.flatMap((r: any) => r.results).find((w: any) => w.store &&
    typeof ds.decode(fromHex(w.store))?.next_code === 'number')
  const a4 = A4.runs.flatMap((r: any) => r.results).find((w: any) => w.store && ds.decode(fromHex(w.store)) !== null)
  assert.ok(rytm && a4)
  const [, units] = ds.splitUnits(fromHex(rytm.store))!
  const lay = fromHex(a4.store)
  assert.equal(toHex(ds.mergeUnits(lay, units)!), toHex(ds.encode(ds.decode(lay)!)))
})

test('a keyed field needs a core that keeps them for loaded mods: fit refuses its mod, allocate says why', () => {
  const m = { id: 'm', storage: [{ sym: 's', scope: 'sample', bits: 4 }] }
  const j = V0.runs.find((r: any) => r.name === 'none then cold').steps[1][0]
  assert.deepEqual(ds.fit(base(j), new ds.Want([m])), [['m', 'sample-fields', 1]])
  assert.throws(() => ds.allocate(base(j), null, new ds.Want([m])), (e: Error) => e instanceof ModError
    && e.message === `m: storage field 's': a sample-scope field ("scope": "sample") needs a flashed core that keeps them for loaded mods (core_sample_field), which this build's does not`)
})

test('a cold blob (core-ar2 0.29) needs a build with cold storage, as drive_store refuses it', () => {
  const m = { id: 'm', storage: [{ sym: 'c', scope: 'project', bytes: 64, cold: true }] }
  const j = V0.runs.find((r: any) => r.name === 'none then cold').steps[0][0]
  assert.throws(() => ds.fit(base(j), new ds.Want([m])), (e: Error) => e instanceof ModError
    && e.message === `m: storage field 'c': a cold blob ("cold": true) needs cold storage, which the flashed build keeps none of (core-ar2 0.29)`)
})

test('a keyed field the core does not keep is refused, as drive_store._no_cv refuses it', () => {
  const ext = { used: { xsound: 0, xkit: 0, xglobal: 0, xtrack: 0, xpattern: 0, xproject: 0 },
    gen: { xsound: 1, xkit: 1, xglobal: 1, xtrack: 1, xpattern: 1, xproject: 1 }, ram: 0x47b00000, bytes: 0, sectors: 4061 }
  const room = { sound: 32, kit: 128, global: 64, track: 16, pattern: 32, project: 18224 } as Record<string, number>
  const b = new ds.Base('analog-four-mk2', Object.fromEntries(Object.entries(room).map(([s, r]) => [s, [r, 0, 1]])) as any,
    0x5a17c0de, [0x1234], [], [], 0, null, 0, false, 'core', ext, 0, null, ['perf'])
  const m = { id: 'm', storage: [{ sym: 's', scope: 'step', bits: 4 }] }
  assert.throws(() => ds.allocate(b, null, new ds.Want([m])), (e: Error) => e instanceof ModError
    && e.message === `m: storage field 's': a step-scope field ("scope": "step") needs a flashed core that keeps them for loaded mods (core_step_moved), which this build's does not`)
})

