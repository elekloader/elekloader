// SPDX-License-Identifier: GPL-3.0-or-later
// The bridge without firmware: what it says about files that are not stock or not mods, its device list, and the core
// its tick takes.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { Bridge } from '../src/bridge.ts'
import { sha } from '../src/bytes.ts'
import { parseVariant } from '../src/elemod.ts'
import { type Desc, oneCore, suggestedName, withRequirements } from '../src/model.ts'
import { VERSION } from '../src/version.ts'
import { lcg } from './helpers.ts'

test('tick: the newest core, and one with more RAM in place of a core chosen by hand that is too small (test_units.py\'s cases)', () => {
  const kb = 1024
  const d = new Map<string, Desc>([
    ['app/core-dn1-2.3.elemod', { id: 'core', version: '2.3', fits: true, requires: [], ram_bound: 4 * kb, ram_area: 128 * kb }],
    ['app/core-dn1-3.2.elemod', { id: 'core', version: '3.2', fits: true, requires: [], ram_bound: 6 * kb, ram_area: 128 * kb }],
    ['app/core-dn1-4.0.elemod', { id: 'core', version: '4.0', fits: true, requires: [], ram_bound: 6 * kb, ram_area: 1280 * kb }],
    ['lib/tiny.elemod', { id: 'tiny', fits: true, requires: ['core'], ram_bound: kb }],
    ['lib/whole.elemod', { id: 'whole', fits: true, format: 1 }],
    ['lib/huge.elemod', { id: 'huge', fits: true, requires: ['core'], needs_core: '3.2', ram_bound: 2000 * kb }],
  ])
  const pedals = [1, 2, 3, 4, 5].map(i => `lib/pedal${i}.elemod`)
  pedals.forEach((p, i) => d.set(p, { id: `pedal${i + 1}`, fits: true, requires: ['core'], needs_core: '3.2', ram_bound: 30 * kb }))
  const [c23, c32, c40] = ['app/core-dn1-2.3.elemod', 'app/core-dn1-3.2.elemod', 'app/core-dn1-4.0.elemod']
  const tick = (on: Iterable<string>, p: string) => withRequirements(d, on, p)
  const is = (got: Set<string>, want: string[]) => assert.deepEqual([...got].sort(), [...want].sort())
  let on = new Set<string>()
  pedals.forEach((p, k) => {                                      // the newest core, 4.0, for a small selection too
    on = tick(on, p)
    is(on, [...pedals.slice(0, k + 1), c40])
  })
  is(tick([], 'lib/tiny.elemod'), ['lib/tiny.elemod', c40])
  is(tick([c32], pedals[0]), [c32, pedals[0]])                    // a core chosen by hand that will do is kept
  is(tick([c23], 'lib/tiny.elemod'), [c23, 'lib/tiny.elemod'])
  on = new Set([c32])
  pedals.slice(0, 4).forEach((p, k) => {                         // 3.2 by hand: up to 120 KB + its 6 KB, it holds them
    on = tick(on, p)
    is(on, [...pedals.slice(0, k + 1), c32])
  })
  is(tick(on, pedals[4]), [...pedals, c40])                       // 150 KB: 4.0 in 3.2's place
  d.set('lib/edge.elemod', { id: 'edge', fits: true, requires: ['core'], needs_core: '3.2', ram_bound: 122 * kb })
  is(tick([c32], 'lib/edge.elemod'), ['lib/edge.elemod', c32])
  d.get('lib/edge.elemod')!.ram_bound += 1
  is(tick([c32], 'lib/edge.elemod'), ['lib/edge.elemod', c40])
  is(tick([], 'lib/huge.elemod'), ['lib/huge.elemod', c40])     // held by no core: the newest
  is(tick([c32], 'lib/huge.elemod'), ['lib/huge.elemod', c32])  // or the one chosen by hand
  is(tick(['lib/whole.elemod', c23], 'lib/tiny.elemod'), ['lib/whole.elemod', 'lib/tiny.elemod', c23])
  is(oneCore(d, [c23, c32, c40, ...pedals]), [...pedals, c40])
  is(oneCore(d, [c23, c32, c40, 'lib/tiny.elemod']), [c40, 'lib/tiny.elemod'])
})

test('tick: a mod that patches a place the newest core took takes the newest core that leaves it (test_units.py\'s cases)', () => {
  const code = (addr: number, n = 6) => [addr, n, 'code', '']
  const d = new Map<string, Desc>([
    ['app/core-4.0.elemod', { id: 'core', version: '4.0', fits: true, requires: [], format: 2, sites: [code(0x40010000)] }],
    ['app/core-4.1.elemod', { id: 'core', version: '4.1', fits: true, requires: [], format: 2, sites: [code(0x40010000), code(0x400721e6)] }],
    ['lib/tone.elemod', { id: 'tone', fits: true, requires: ['core'], format: 2, sites: [code(0x400721e6), code(0x40184628, 4)] }],
    ['lib/health.elemod', { id: 'health', fits: true, requires: ['core'], format: 2, sites: [code(0x40020000, 4)] }],
    ['lib/before.elemod', { id: 'before', fits: true, requires: ['core'], format: 2, sites: [code(0x400721e0)] }],
    ['lib/master.elemod', { id: 'master', fits: true, requires: ['core'], format: 2, needs_core: '4.1', sites: [] }],
    ['lib/whole.elemod', { id: 'whole', fits: true, format: 1, sites: [code(0x400721e6)] }],
  ])
  const [c40, c41] = ['app/core-4.0.elemod', 'app/core-4.1.elemod']
  const [tone, health, master] = ['lib/tone.elemod', 'lib/health.elemod', 'lib/master.elemod']
  const tick = (on: Iterable<string>, p: string) => withRequirements(d, on, p)
  const is = (got: Set<string>, want: string[]) => assert.deepEqual([...got].sort(), [...want].sort())
  is(tick([], health), [health, c41])                             // the newest, for a mod that leaves its places alone
  is(tick([], tone), [tone, c40])                                 // 4.0, the newest that does not patch what the mod does
  is(tick([c41], tone), [tone, c40])                              // also in 4.1's place
  is(tick([c41, health], tone), [tone, health, c40])
  is(tick([tone, c40], health), [tone, health, c40])              // and 4.0 stays for what is ticked after it
  is(tick([c41], 'lib/before.elemod'), ['lib/before.elemod', c41])   // a site that ends where the core's begins
  d.get('lib/before.elemod')!.sites = [code(0x400721e1)]
  is(tick([c41], 'lib/before.elemod'), ['lib/before.elemod', c40])   // a byte further is on it
  is(tick([tone, c40], master), [tone, master, c41])              // no core takes both: the newest that is new enough
  is(tick([], master), [master, c41])
  is(tick(['lib/whole.elemod', c41], health), ['lib/whole.elemod', health, c41])   // a whole build moves no core
  is(oneCore(d, [c40, c41, tone, health]), [tone, health, c40])
  is(oneCore(d, [c40, c41, health]), [health, c41])
})

test('tick: a required mod comes in the newest version the selection links with (test_units.py\'s cases)', () => {
  const code = (addr: number, n = 6) => [addr, n, 'code', '']
  const d = new Map<string, Desc>([
    ['app/core-4.1.elemod', { id: 'core', version: '4.1', fits: true, requires: [], format: 2, sites: [] }],
    ['lib/machine-pages-1.2.elemod', { id: 'pages', version: '1.2', fits: true, requires: ['core'], format: 2, sites: [code(0x40030000)] }],
    ['lib/machine-pages-1.7.elemod', { id: 'pages', version: '1.7', fits: true, requires: ['core'], format: 2, sites: [code(0x40030000), code(0x40010d50)] }],
    ['lib/machine-pages-1.10.elemod', { id: 'pages', version: '1.10', fits: false, requires: ['core'], format: 2, sites: [code(0x40030000), code(0x40010d50)] }],
    ['lib/ob1.elemod', { id: 'ob1', fits: true, requires: ['core', 'pages'], format: 2, sites: [code(0x40010d50)] }],
    ['lib/fm.elemod', { id: 'fm', fits: true, requires: ['core', 'pages'], format: 2, sites: [code(0x40040000)] }],
    ['lib/cc.elemod', { id: 'cc', fits: true, requires: ['core'], format: 2, sites: [code(0x40010d52, 2)] }],
  ])
  const [core, p12, p17] = ['app/core-4.1.elemod', 'lib/machine-pages-1.2.elemod', 'lib/machine-pages-1.7.elemod']
  const [ob1, fm, cc] = ['lib/ob1.elemod', 'lib/fm.elemod', 'lib/cc.elemod']
  const tick = (on: Iterable<string>, p: string) => withRequirements(d, on, p)
  const is = (got: Set<string>, want: string[]) => assert.deepEqual([...got].sort(), [...want].sort())
  is(tick([], fm), [fm, p17, core])                               // the newest made for the stock firmware
  is(tick([], ob1), [ob1, p12, core])                             // 1.2, the newest that leaves the mod's place alone
  is(tick([fm, p17, core], ob1), [fm, ob1, p12, core])            // 1.2 in the place of 1.7, enabled for another mod
  is(tick([ob1, p12, core], fm), [ob1, fm, p12, core])            // and it stays 1.2 for what is ticked after it
  is(tick([p12, core], fm), [fm, p12, core])                      // a version enabled that takes the selection is kept
  is(tick([fm, p17, core], cc), [fm, cc, p12, core])              // for a mod that requires nothing of it, too
  d.get(p12)!.sites.push(code(0x40010d50))
  is(tick([fm, p17, core], ob1), [fm, ob1, p17, core])            // no version takes the selection: the one enabled
  is(tick([], ob1), [ob1, p17, core])                             // or the newest, for the check to say why
  d.get('lib/machine-pages-1.10.elemod')!.fits = true
  is(tick([], fm), [fm, 'lib/machine-pages-1.10.elemod', core])   // versions as numbers
})

test('the version is elekloader\'s', () => {
  const init = readFileSync(new URL('../../elekloader/__init__.py', import.meta.url), 'utf8')
  assert.equal(VERSION, /__version__ = '([^']+)'/.exec(init)![1])
})

test('info: every device, as bridge.py lists them', () => {
  const i = new Bridge().info()
  assert.deepEqual(i.devices.map(d => [d.key, d.releases, d.default_version, d.linkable]), [
    ['digitakt-mk1', ['1.53', '1.54'], '2.0a', true],
    ['digitakt-mk2', ['1.17'], '2.0a', true],
    ['digitone-mk1', ['1.43', '1.44'], '2.0a', true],
    ['octatrack', ['1.40C'], '', true],
    ['model-cycles', ['1.13'], '', true],
    ['model-samples', ['1.13'], '', true],
    ['analog-rytm-mk2', ['1.73', '1.74'], '2.0a', true],
    ['analog-four-mk2', ['1.56'], '2.0a', true],
    ['digitone-mk2', ['1.12'], '2.0a', true],
    ['analog-rytm-mk1', ['1.74'], '2.0a', true],
  ])
  assert.deepEqual(i.exts, ['.elemod', '.modwerk', '.dtmod'])
  assert.match(i.supported, /^Digitakt mk1 1\.53, Digitakt mk1 1\.54, Digitakt II 1\.17, /)
})

test('a file that is not a stock OS is refused, and not kept', async () => {
  const b = new Bridge()
  const junk = lcg(5, 4000)
  const st = await b.setStock({ name: '..\\dir\\junk.syx' }, junk)
  assert.equal(st.ok, false)
  assert.equal(st.file, 'junk.syx')
  assert.equal(st.error, `not a stock firmware elekloader knows (sha256 ${sha(junk)}). Supported: ${b.info().supported}`)
  assert.equal(b.store.list('/work/stock').length, 0)
  const check = b.check({ enabled: [] })
  assert.equal(check.headline, 'Choose your stock firmware first')
})

test('a zip without a known OS file names what it holds', async () => {
  const b = new Bridge()
  const P = JSON.parse(readFileSync(new URL('./vectors.json', import.meta.url), 'utf8'))
  const zip = Uint8Array.from(P.python.zip.hex.match(/../g).map((h: string) => parseInt(h, 16)))
  const st = await b.setStock({ name: 'x.zip' }, zip)
  assert.equal(st.error, `the zip holds no stock firmware elekloader knows (deflated.syx, stored.bin). Supported: ${b.info().supported}`)
})

test('mods: the name, the JSON, the format', () => {
  const b = new Bridge()
  assert.deepEqual(b.addMod({ name: 'readme.txt' }, new Uint8Array(1)),
    { ok: false, file: 'readme.txt', error: 'readme.txt is not a mod: the file name must end .elemod or .modwerk or .dtmod' })
  assert.deepEqual(b.addMod({ name: 'a.elemod', sha256: '00' }, new Uint8Array(1)),
    { ok: false, file: 'a.elemod', error: 'a.elemod is not the file the shop lists' })
  assert.deepEqual(b.addMod({ name: 'a.elemod' }, new TextEncoder().encode('{"elemod": 2,}')),
    { ok: false, file: 'a.elemod', error: '/work/mods/a.elemod: not JSON (Illegal trailing comma before end of object: line 1 column 13 (char 12))' })
  assert.deepEqual(b.addMod({ name: 'a.elemod' }, new TextEncoder().encode('{"elemod": 2}')),
    { ok: false, file: 'a.elemod', error: 'a.elemod: no "id"' })
  // Modwerk's .modwerk is the same format 2 file under another name: it passes the name check
  assert.deepEqual(b.addMod({ name: 'a.modwerk' }, new TextEncoder().encode('{"elemod": 2}')),
    { ok: false, file: 'a.modwerk', error: 'a.modwerk: no "id"' })
  assert.deepEqual(b.mods(), [])
  assert.throws(() => b.removeMod({ path: '/work/core/x.elemod' }), /only mods you added can be removed/)
})

test('the version field and the file name', () => {
  const b = new Bridge()
  assert.deepEqual(b.version({ version: '2.0a', enabled: [] }), { ok: true, name: 'custom-2.0a.syx' })
})

test('a build of many mods gets a short file name (issue #406)', () => {
  const few = ['digihealth', 'digislicer'].map(id => ({ id }) as Desc)
  assert.equal(suggestedName(few, '1.54'), 'custom-1.54-digihealth+digislicer.syx')
  const many = Array.from({ length: 25 }, (_, i) => ({ id: `some-mod-${i}` }) as Desc)
  assert.equal(suggestedName(many, '1.54'), 'custom-1.54-25-mods.syx')
})

test('tick: one build of a mod (resources.variant), as test_units.py\'s test_a_tick_takes_one_build_of_a_mod', () => {
  const full = { id: 'full', name: 'Full', default: true }, lite = { id: 'lite', name: 'Lite' }
  const x = (version: string, variant: unknown, addr: number) => ({ id: 'x', version, fits: true, requires: [], format: 2, variant, sites: [[addr, 6, 'code', '']] })
  const d = new Map<string, Desc>([
    ['full-1', x('1', full, 0x40010000)], ['full-2', x('2', full, 0x40020000)], ['lite-1', x('1', lite, 0x40010000)],
    ['lite-2', x('2', lite, 0x40020000)], ['lite-3', x('3', lite, 0x40010000)],
    ['user', { id: 'user', fits: true, requires: ['x'], format: 2, sites: [] }],
    ['hook', { id: 'hook', fits: true, requires: ['x'], format: 2, sites: [[0x40020000, 6, 'code', '']] }],
  ] as [string, Desc][])
  const is = (on: string[], p: string, want: string[], ds = d) => assert.deepEqual([...withRequirements(ds, on, p)].sort(), want)
  is(['full-2'], 'lite-2', ['lite-2'])
  is(['full-2'], 'full-1', ['full-1'])
  is([], 'user', ['full-2', 'user'])
  is(['lite-1'], 'user', ['lite-1', 'user'])
  is(['lite-2'], 'hook', ['hook', 'lite-3'])
  is([], 'user', ['lite-3', 'user'], new Map([...d].filter(([k]) => !k.startsWith('full'))))
})

test('resources.variant: read, or refused as elemod.parse_variant refuses it', () => {
  const read = (variant: unknown) => parseVariant({ resources: { variant } }, 'm')
  assert.equal(parseVariant({}, 'm'), null)
  assert.deepEqual(read({ id: 'lite', name: 'Lite' }), { id: 'lite', name: 'Lite' })
  for (const bad of ['lite', [], { id: 'lite' }, { id: 'Lite', name: 'L' }, { id: 'lite', name: ' ' }, { id: 'lite', name: 'x'.repeat(33) },
    { id: 'lite', name: 'L', default: 1 }, { id: 'lite', name: 'L', of: 'x' }])
    assert.throws(() => read(bad), /^(Mod)?Error: m: resources.variant is/)
})
