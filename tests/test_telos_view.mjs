// SPDX-License-Identifier: GPL-2.0-or-later
// The page's TELOS view (the shop's site/index.html#telos and telos.js) in a browser, against a mocked Web MIDI port, needing no
// firmware and no unit. The mock answers TELOS's requests as the Analog Rytm MKII's Drive Loader does
// (mods/drive-loader-ar2/TELOS.md; telos's tests/test_telos.py FakeRytm, in JavaScript): a flat list of /mods' files,
// a same-name upload over the file where it is, END with `on` running SET, SET refused S_NO_FIT by the build's check,
// DELETE refused S_IN_USE for a file that is on or running, FORMAT refused S_RUNNING while anything runs. Then as the
// Analog Four MKII's (mods/drive-loader-a4mk2/TELOS.md; FakeA4): the same over the loader's own store, whose INFO gives
// its free room and largest run, and whose BEGIN is refused S_NO_ROOM when no free run holds the upload (a replaced
// file's room comes back only at END).
// The patcher's own engine (Pyodide) is not on this test's site: only the view is tested. The old +Drive mods view's
// address (#drive) opens it. Last, the Build view's step for a mod's data (elekloader's docs/DRIVE-CARRY.md): it reads
// .store and .units from the mocked unit and hands them to a stand-in for the engine's worker.
//
//   node tests/test_telos_view.mjs      (Playwright with its Chromium; it skips without them)
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, mkdirSync, readFileSync, rmSync, copyFileSync, existsSync, writeFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { crc32 } from 'node:zlib';
import { tmpdir } from 'node:os';
import { dirname, extname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = dirname(fileURLToPath(import.meta.url)), ROOT = dirname(HERE);
let chromium;
try { ({ chromium } = createRequire(import.meta.url)('playwright')); } catch {
  console.log('SKIP: Playwright is not installed');
  process.exit(0);
}

let failed = 0;
function check(what, ok, detail = '') {
  console.log(`${ok ? 'ok    ' : 'FAIL  '} ${what}${detail ? ': ' + detail : ''}`);
  if (!ok) failed++;
}

// ---- the site: the page and its engine, as packaging/build_web.py lays them out --------------------------------
const site = mkdtempSync(join(tmpdir(), 'telos-page-'));
// the page from where it is kept (the shop's repository: $ELEKLOADER_WEB, else build/shop-list/site), the worker from here
const WEB = process.env.ELEKLOADER_WEB || join(ROOT, 'build', 'shop-list', 'site');
if (!existsSync(join(WEB, 'app.js'))) {
  console.log(`SKIP: no page at ${WEB} (git clone https://github.com/elekloader/shop build/shop-list)`);
  process.exit(0);
}
for (const n of ['index.html', 'style.css', 'app.js', 'telos.js']) copyFileSync(join(WEB, n), join(site, n));
copyFileSync(join(ROOT, 'web', 'worker.js'), join(site, 'worker.js'));
execFileSync('node', [join(ROOT, 'js', 'tools', 'build.ts'), join(site, 'engine')], { stdio: 'ignore' });

const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json' };
const server = createServer((req, res) => {
  const p = join(site, decodeURIComponent(new URL(req.url, 'http://x').pathname));
  try {
    const b = readFileSync(p);
    res.writeHead(200, { 'content-type': TYPES[extname(p)] || 'application/octet-stream' });
    res.end(b);
  } catch { res.writeHead(404); res.end(); }
}).listen(0);
const base = `http://127.0.0.1:${server.address().port}/index.html`;

// ---- the mocked unit, in the page: the Rytm's, or with `sectors` the A4's store ---------------------------------
function mock(cfg) {
  const HDR = [0xf0, 0x7d, 0x54, 0x4c];
  const pack7 = d => { const o = []; for (let i = 0; i < d.length; i += 7) { const g = d.slice(i, i + 7); let hi = 0; g.forEach((b, k) => { if (b & 0x80) hi |= 0x40 >> k; }); o.push(hi, ...g.map(b => b & 0x7f)); } return o; };
  const unpack7 = d => { const o = []; for (let i = 0; i < d.length; i += 8) { const hi = d[i]; d.slice(i + 1, i + 8).forEach((b, k) => o.push(b | (hi & (0x40 >> k) ? 0x80 : 0))); } return Uint8Array.from(o); };
  const be = (v, n) => Array.from({ length: n }, (_, k) => Math.floor((v >>> 0) / 2 ** (8 * (n - 1 - k))) & 0xff);
  const u32 = (d, o) => ((d[o] << 24) | (d[o + 1] << 16) | (d[o + 2] << 8) | d[o + 3]) >>> 0;
  const cstr = (d, o, n) => { let e = o; while (e < o + n && d[e]) e++; return new TextDecoder().decode(d.slice(o, e)); };
  const field = (s, n) => { const b = [...new TextEncoder().encode(s)].slice(0, n - 1); return [...b, ...new Array(n - b.length).fill(0)]; };
  // cfg.files, cfg.active, cfg.running: what the unit holds when the page opens
  const U = { files: { ...(cfg.files || {}) }, active: [...(cfg.active || [])], running: new Set(cfg.running || []), misfit: {}, largest: 200,
    up: null, log: [], sectors: cfg.sectors };
  const crcOf = d => { let c = ~0; for (const b of d) { c ^= b; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1)); } return ~c >>> 0; };
  const secs = n => Math.ceil(n / 512);
  const free = () => U.sectors - Object.values(U.files).reduce((t, d) => t + secs(d.length), 0) - (U.up ? secs(U.up.size) : 0);
  window.__unit = U;
  const set = (name, on) => {
    const want = U.active.filter(n => n !== name).concat(on ? [name] : []);
    for (const n of want) if (U.misfit[n]) { const [c, a, d] = U.misfit[n]; return [12, [c, 0, ...be(a, 2), ...field(d, 32)]]; }
    U.active = want;
    return [0, []];
  };
  function answer(cmd, b) {
    const names = Object.keys(U.files).sort();
    if (cmd === 1) {
      const [n, f, l] = U.sectors ? [U.sectors, free(), free()] : [U.largest, U.largest, U.largest];
      return [0, [cfg.files ? 2 : 1, 1, ...be(names.length, 2), ...be(256, 2), ...be(n, 4), ...be(f, 4), ...be(l, 4), ...field('0.5', 8)]];
    }
    if (cmd === 2) {
      const n = names[b[0]];
      if (!n) return [10, []];
      const on = U.active.includes(n);
      // the CRC is /mods/active's for a file in it, else 0 (drive-loader-ar2's TELOS.md)
      return [0, [on ? 1 : 0, U.running.has(n) ? 1 : 0, 0, 0, ...be(U.files[n].length, 4), ...be(on ? crcOf(U.files[n]) : 0, 4), ...field(n, 32), ...field(n.slice(0, -7).toUpperCase(), 16)]];
    }
    if (cmd === 3) {
      const size = u32(b, 0);
      U.up = null;
      if (secs(size) > (U.sectors ? free() : U.largest)) return [6, []];
      U.up = { name: cstr(b, 9, 32), on: !!b[8], data: [], size };
      return [0, []];
    }
    if (cmd === 4) { if (!U.up) return [11, []]; U.up.data.push(...b.slice(4)); return [0, be(U.up.data.length, 4)]; }
    if (cmd === 5) {
      const u = U.up; U.up = null;
      if (!u) return [11, []];
      U.files[u.name] = u.data;
      return u.on || U.active.includes(u.name) ? set(u.name, true) : [0, []];
    }
    if (cmd === 6 || cmd === 7) {
      const name = cmd === 6 ? cstr(b, 1, 32) : cstr(b, 0, 32);
      if (!(name in U.files)) return [10, []];
      if (cmd === 6) return set(name, !!b[0]);
      if (U.active.includes(name) || U.running.has(name)) return [13, []];
      delete U.files[name];
      return [0, []];
    }
    if (cmd === 8) { U.running = new Set(U.active); return [0, []]; }
    if (cmd === 9) { U.up = null; return [0, []]; }
    if (cmd === 10) { if (U.running.size) return [14, []]; U.files = {}; U.active = []; return [0, []]; }
    if (cmd === 11) {                      // READ: 384 bytes from the offset
      const f = (cfg.files || {})[cstr(b, 4, 32)], at = u32(b, 0);
      return f ? [0, [...be(f.length, 4), ...be(at, 4), ...f.slice(at, at + 384)]] : [10, []];
    }
    return [2, []];
  }
  const input = { id: 'in-1', name: cfg.port, manufacturer: 'Elektron', onmidimessage: null };
  const output = {
    id: 'out-1', name: cfg.port, manufacturer: 'Elektron',
    send(raw) {
      const cmd = raw[4], seq = raw[5], body = unpack7([...raw.slice(6, -1)]);
      U.log.push(cmd);
      const [st, out] = answer(cmd, body);
      const reply = Uint8Array.from([...HDR, cmd | 0x40, seq, ...pack7([st, ...out]), 0xf7]);
      setTimeout(() => input.onmidimessage && input.onmidimessage({ data: reply }), 1);
    },
  };
  // ports of other units or emulators listed before the unit's own (cfg.others): they never answer
  const others = (cfg.others || []).map((name, k) => [{ id: `in-x${k}`, name, manufacturer: '', onmidimessage: null },
    { id: `out-x${k}`, name, manufacturer: '', send() {} }]);
  const access = { inputs: new Map([...others.map(([i]) => [i.id, i]), [input.id, input]]),
    outputs: new Map([...others.map(([, o]) => [o.id, o]), [output.id, output]]), onstatechange: null };
  navigator.requestMIDIAccess = async () => access;
}

function elemod(name, extra = {}, device = 'analog-rytm-mk2') {
  return { name, mimeType: 'application/json', buffer: Buffer.from(JSON.stringify({ format: 2, id: name.split('.')[0], version: '0.1', title: name.split('.')[0], target: { device }, ...extra })) };
}

/** What the page's worker is here: the bridge's replies, with what check and build were given kept in __calls. */
const WORKER = `
const dev = { key: 'analog-rytm-mk2', name: 'Analog Rytm MKII', releases: ['1.74'], container: 'ele3', version_len: 4, exact_len: true,
  recovery: 'x', card_file: false, linkable: true, converters: [], default_version: '2.0a', drive_store: true };
const mod = { path: '/work/mods/chop.elemod', file: 'chop.elemod', id: 'chop', title: 'Chop', label: 'chop 1', version: '1', format: 2, fits: true, sites: [], requires: [],
  conflicts: [], names: [], events: [], adds_to: [], tables: [], regions: [], for_device: dev.key, os: '1.74', sha256: 'aa', ram: 0, fast: 0 };
let added = false, reason = 'the build repacked its sound storage';
const carry = a => !a.drive ? null : a.store && a.store.id === 'L1' ? { ok: true, why: '', lockfile: true } : { ok: false, why: reason, lockfile: false };
const on = {
  init: () => ({ info: { version: '0', supported: '', devices: [dev], exts: ['.elemod'] }, build: {}, python: '3', pyodide: '0', ms: {}, fetched: [] }),
  set_stock: a => ({ ok: true, file: a.name, sha256: 'cc', device: dev.name, os: '1.74', dev, ms: 1 }),
  add_mod: () => { added = true; return { ok: true, mod }; },
  mods: () => added ? [mod] : [], tick: a => [...new Set([...a.enabled, a.path])],
  read_drive: a => atob(a.drive.store).startsWith('EDST') ? { ok: true, id: '0x00000001', mods: ['chop'] } : { ok: false, error: "the unit's .store is not a .store" },
  check: a => ({ ok: true, format: 2, ms: 1, status: {}, order: ['chop 1'], load_order: {}, ram: [0, 1], fast: [0, 0], blob: 0, sites: 0,
    drive_new: a.store && a.store.id === 'L2' ? [] : ['Chop'], drive_lock: !!a.store, drive_carry: carry(a) }),
  version: () => ({ ok: true, name: 'x.syx' }),
  build: a => ({ ok: true, files: [], log: [], device: dev.name, os: '1.74', sha256: 'dd', bytes: 1, version: '2.0a', flash_end: '0', headroom: 0, gap: 0, mods: ['chop 1'],
    untouched: [], recovery: 'x', store: { id: 'L2' }, drive_carry: carry(a) }),
};
self.onmessage = e => { const { id, cmd, args } = e.data;
  if (cmd === 'check' || cmd === 'build') new BroadcastChannel('calls').postMessage({ cmd, args });
  self.postMessage({ id, ok: true, result: on[cmd](args) }); };`;

async function keepView() {
  const store = [...Buffer.from('EDST'), ...Array.from({ length: 1000 }, (_, k) => k & 0xff)], units = [1, 2, 3, 250];
  const page = await browser.newPage({ deviceScaleFactor: process.env.TELOS_SHOTS ? 2 : 1 });
  page.on('pageerror', e => check('no page error (Build view)', false, e.message));
  await page.route('**/worker.js*', r => r.fulfill({ contentType: 'text/javascript', body: WORKER }));
  await page.addInitScript(mock, { port: 'Elektron Analog Rytm MKII', files: { '.store': store, '.units': units } });
  await page.addInitScript(() => { window.__calls = []; new BroadcastChannel('calls').onmessage = e => window.__calls.push(e.data); });
  await page.goto(base + '#build');
  await page.waitForFunction(() => document.getElementById('engine').classList.contains('ok'));
  const file = name => ({ name, mimeType: 'application/octet-stream', buffer: Buffer.from('x') });
  const keep = re => page.waitForFunction(s => !document.getElementById('keep').hidden && new RegExp(s).test(document.getElementById('keep').textContent), re.source,
    { timeout: 10000 }).then(() => true, () => false);
  const says = () => page.$eval('#keep', e => e.textContent);
  const press = name => page.click(`#keep button:has-text("${name}")`);
  const shot = async n => { if (process.env.TELOS_SHOTS) await (await page.$('#step-check')).screenshot({ path: join(process.env.TELOS_SHOTS, `${n}.png`) }); };
  await page.setInputFiles('#stock-file', file('stock.syx'));
  await page.waitForFunction(() => document.querySelector('#stock.ok'));
  check('nothing about mod data without a mod that keeps any', await page.$eval('#keep', e => e.hidden) || !/Chop/.test(await says()));
  await page.evaluate(() => { const d = new DataTransfer(); d.items.add(new File(['x'], 'chop.elemod')); document.dispatchEvent(new DragEvent('drop', { dataTransfer: d, bubbles: true, cancelable: true })); });
  check('no lockfile: it says so, and offers no read', await keep(/no lockfile/) && !/Read it from the unit/.test(await says()), await says());
  await shot('keep-no-lockfile');

  const lock = id => page.evaluate(v => {
    const s = JSON.parse(localStorage.getItem('elekloader.settings'));
    localStorage.setItem(`elekloader.store.${s.current}.analog-rytm-mk2`, JSON.stringify({ id: v }));
  }, id);
  const recheck = async () => { await page.click('#disable-all'); await page.click('#enable-all'); };
  await lock('L0');
  await recheck();
  check('a lockfile, and a mod new to the build: it offers to read the unit', await keep(/Did you run any mods from the \+Drive\?/), await says());
  await shot('keep-offer');
  await press('Read it from the unit');
  check('read, and why it does not carry over', await keep(/does not carry over.*the build repacked its sound storage.*build in the browser, and with the profile/), await says());
  await shot('keep-lost');
  const given = await page.evaluate(() => window.__calls.filter(c => c.cmd === 'check').at(-1).args);
  check('the check got the .store and .units whole, and the lockfile', JSON.stringify(given.drive) === JSON.stringify({ store: Buffer.from(store).toString('base64'), units: Buffer.from(units).toString('base64') })
    && given.store.id === 'L0', JSON.stringify(given).slice(0, 200));
  check('only INFO and READ were sent to the unit', await page.evaluate(() => window.__unit.log.length > 2 && window.__unit.log.every(c => c === 1 || c === 11)));
  await press('Build without it');
  check('without it: the offer again', await keep(/Did you run any mods/), await says());

  await lock('L1');
  await recheck();
  await page.setInputFiles('#keep-pick', [file('unit.store')]);
  check('a file that is no .store is refused', await keep(/Not read: the unit's \.store is not a \.store/), await says());
  await page.setInputFiles('#keep-pick', [{ ...file('unit.units'), buffer: Buffer.from(units) }, { ...file('unit.store'), buffer: Buffer.from(store) }]);
  check('the files chosen carry over', await keep(/✓ Mod data carries over.*\(chop\)/), await says());
  await shot('keep-ok');
  await page.waitForFunction(() => !document.getElementById('build').disabled);
  await page.click('#build');
  await page.waitForFunction(() => /Firmware built/.test(document.getElementById('result').textContent));
  check('the build got them, and its result says so', await page.evaluate(() => !!window.__calls.find(c => c.cmd === 'build').args.drive.units)
    && /Mod data\s*carries over/.test(await page.$eval('#result', e => e.textContent)));
  await page.waitForFunction(() => window.__calls.at(-1).cmd === 'check' && document.getElementById('keep').hidden, null, { timeout: 10000 }).catch(() => {});
  check('after the build the .store is done with', await page.$eval('#keep', e => e.hidden) && await page.evaluate(() => !window.__calls.at(-1).args.drive), await says());

  // the unit without one, and the TELOS view's own way to save it
  await page.goto(base + '#telos');
  await page.waitForFunction(() => document.getElementById('tm-port').options.length > 0);
  await page.click('#tm-connect-btn');
  await page.waitForFunction(() => !document.getElementById('tm-store').hidden && !document.getElementById('view-telos').dataset.busy);
  const [dl] = await Promise.all([page.waitForEvent('download'), page.click('#tm-save-store')]);
  check('Save mod data gives the .store as a file', dl.suggestedFilename() === 'analog-rytm-mk2.store' && readFileSync(await dl.path()).equals(Buffer.from(store)), dl.suggestedFilename());
  await page.close();
}

const browser = await chromium.launch();
try {
  const page = await browser.newPage();
  page.on('pageerror', e => check('no page error', false, e.message));
  page.on('dialog', d => d.accept());
  await page.addInitScript(mock, { port: '2 - Elektron Analog Rytm MKII', others: ['rytm-emu in'] });
  await page.goto(base + '#drive');
  await page.waitForFunction(() => !document.getElementById('view-telos').hidden);
  check('#drive opens the TELOS view', await page.evaluate(() => location.hash) === '#telos');
  check('no +Drive mods tab', await page.evaluate(() => !document.getElementById('nav-drive') && !document.getElementById('tab-drive') && !document.getElementById('view-drive')));

  await page.waitForFunction(() => document.getElementById('tm-port').options.length > 1);
  check('the Rytm\'s own port ("2 - Elektron ...") over a loopMIDI one', await page.$eval('#tm-device', s => s.value) === 'analog-rytm-mk2' &&
    await page.$eval('#tm-port', s => s.value) === 'out-1');
  await page.click('#tm-connect-btn');
  await page.waitForFunction(() => /Connected/.test(document.getElementById('tm-conn').textContent));
  const info = await page.$eval('#tm-info', e => e.textContent);
  check('INFO shows /mods and the largest upload', /below the \+Drive's \/mods/.test(info) && /up to 100 KB each/.test(info), info);
  check('the list is /mods\'s', await page.$eval('#tm-store-title', e => e.textContent) === 'The mods in /mods');

  const idle = () => page.waitForFunction(() => !document.getElementById('view-telos').dataset.busy);
  const msg = () => page.$eval('#tm-msg', e => e.textContent);
  const row = n => page.$(`#tm-list tr[data-name="${n}"]`);

  await page.setInputFiles('#tm-pick', [elemod('hello.elemod')]);
  await idle();
  let U = await page.evaluate(() => ({ files: Object.keys(window.__unit.files), active: window.__unit.active, log: window.__unit.log }));
  check('a send lands in /mods, on', U.files.includes('hello.elemod') && U.active.includes('hello.elemod'), JSON.stringify(U));
  check('no format and no removal before it', !U.log.includes(10) && !U.log.includes(7), JSON.stringify(U.log));
  check('the row is there', !!(await row('hello.elemod')));

  await page.evaluate(() => { window.__unit.log = []; });
  await page.setInputFiles('#tm-pick', [elemod('hello.elemod', { version: '0.2' })]);
  await idle();
  U = await page.evaluate(() => ({ log: window.__unit.log, n: Object.keys(window.__unit.files).length }));
  check('a same-name send goes over the file, no DELETE', !U.log.includes(7) && U.n === 1, JSON.stringify(U));

  await page.evaluate(() => { window.__unit.misfit['pfill.elemod'] = [33, 64, '']; });
  await page.setInputFiles('#tm-pick', [elemod('pfill.elemod')]);
  await idle();
  let m = await msg();
  check('a file the build would not load with is sent but left off', /left off/.test(m) && /pfill\.elemod \(E33 payloads 64/.test(m), m);
  check('it is saved, off', await page.evaluate(() => 'pfill.elemod' in window.__unit.files && !window.__unit.active.includes('pfill.elemod')));

  await page.click('#tm-list tr[data-name="hello.elemod"] button[aria-label^="Remove"]');
  await idle();
  m = await msg();
  check('a mod that is on is not removed', /switch it off first/.test(m) && await page.evaluate(() => 'hello.elemod' in window.__unit.files), m);

  await page.click('#tm-list tr[data-name="pfill.elemod"] button[aria-label^="Switch"]');
  await idle();
  m = await msg();
  check('switching on a misfit names the refusal', /E33 payloads 64/.test(m), m);

  await page.click('#tm-list tr[data-name="hello.elemod"] button[aria-label^="Switch"]');
  await idle();
  check('off for the next boot', await page.evaluate(() => !window.__unit.active.includes('hello.elemod')));
  await page.click('#tm-list tr[data-name="hello.elemod"] button[aria-label^="Remove"]');
  await idle();
  check('then removed', !(await row('hello.elemod')) && await page.evaluate(() => !('hello.elemod' in window.__unit.files)));

  await page.evaluate(() => { window.__unit.running = new Set(['pfill.elemod']); });
  await page.click('#tm-format-btn');
  await idle();
  m = await msg();
  check('no format while +Drive mods run', /restart, then format/.test(m), m);
  await page.evaluate(() => { window.__unit.running = new Set(); });
  await page.click('#tm-format-btn');
  await idle();
  m = await msg();
  check('the format empties /mods', /Removed everything under \/mods/.test(m) && await page.evaluate(() => !Object.keys(window.__unit.files).length), m);

  await page.click('#tm-restart-btn');
  await idle();
  const c = await page.$eval('#tm-conn', e => e.textContent);
  check('restart is APPLY & RESTART', /APPLY & RESTART/.test(c), c);

  // ---- a shop card's Send to TELOS (app.js sendToTelos -> telos.js sendShop): held until Connect, then sent ---------
  const shopPage = await browser.newPage();
  shopPage.on('pageerror', e => check('no page error (shop send)', false, e.message));
  await shopPage.addInitScript(mock, { port: 'Elektron Analog Rytm MKII' });
  await shopPage.goto(base + '#telos');
  await shopPage.waitForFunction(() => document.getElementById('tm-port').options.length > 0);
  const long = 'a-long-modwerk-mod-0.1.0-experimental-os1.74.modwerk';
  await shopPage.evaluate(async ([n, body]) => {
    const m = await import('./telos.js');
    m.sendShop([new File([body], n)], 'analog-rytm-mk2', 'A Long Mod 0.1.0');
  }, [long, elemod('a-long-modwerk-mod.elemod').buffer.toString()]);
  const held = await shopPage.$eval('#tm-pending', e => (e.hidden ? '' : e.textContent));
  check('a shop file waits for Connect, named in the view', /Ready to send A Long Mod 0\.1\.0/.test(held) &&
    await shopPage.evaluate(() => !Object.keys(window.__unit.files).length), held);
  await shopPage.click('#tm-connect-btn');
  await shopPage.waitForFunction(() => Object.keys(window.__unit.files).length > 0 && !document.getElementById('view-telos').dataset.busy);
  const sent = await shopPage.evaluate(() => ({ files: Object.keys(window.__unit.files), pending: document.getElementById('tm-pending').hidden }));
  check('then goes once connected, under its store name', sent.pending && sent.files.length === 1 &&
    sent.files[0].endsWith('.elemod') && new TextEncoder().encode(sent.files[0]).length <= 31, JSON.stringify(sent));
  await shopPage.evaluate(async () => {
    const m = await import('./telos.js');
    m.sendShop([new File(['{}'], 'other.elemod')], 'analog-four-mk2', 'An A4 Mod');
  });
  const wrong = await shopPage.$eval('#tm-pending', e => (e.hidden ? '' : e.textContent));
  check('a file for another device is held, not sent to this unit', /connected unit is an Analog Rytm MKII/.test(wrong) &&
    await shopPage.evaluate(() => Object.keys(window.__unit.files).length === 1), wrong);
  await shopPage.close();

  // ---- the Analog Four MKII: the same view over its loader's own store (48 sectors: 24 KB) ---------------------
  const a4 = await browser.newPage();
  a4.on('pageerror', e => check('no page error (A4)', false, e.message));
  a4.on('dialog', d => d.accept());
  await a4.addInitScript(mock, { port: 'Elektron Analog Four MKII', sectors: 48, others: ['rytm-emu', 'Analog Rytm MKII (virtual)'] });
  await a4.goto(base + '#telos');
  await a4.waitForFunction(() => document.getElementById('tm-port').options.length > 2);
  check('with Rytm-named ports listed first, the unit\'s own port picks the A4', await a4.$eval('#tm-device', s => s.value) === 'analog-four-mk2' &&
    await a4.$eval('#tm-port', s => s.value) === 'out-1');
  await a4.click('#tm-connect-btn');
  await a4.waitForFunction(() => /Connected/.test(document.getElementById('tm-conn').textContent));
  let i4 = await a4.$eval('#tm-info', e => e.textContent);
  check('INFO shows the store\'s free room and largest run', /below the \+Drive's \/mods/.test(i4) && /24 KB of 24 KB \(largest run 24 KB/.test(i4), i4);
  check('the A4\'s list is /mods\'s', await a4.$eval('#tm-store-title', e => e.textContent) === 'The mods in /mods');
  const idle4 = () => a4.waitForFunction(() => !document.getElementById('view-telos').dataset.busy);
  const msg4 = () => a4.$eval('#tm-msg', e => e.textContent);
  const pad = n => ({ pad: 'x'.repeat(n) });
  let m4;

  await a4.setInputFiles('#tm-pick', [elemod('big.elemod', pad(12000), 'analog-four-mk2')]);
  await idle4();
  let A = await a4.evaluate(() => ({ files: Object.keys(window.__unit.files), active: window.__unit.active, log: window.__unit.log }));
  check('an A4 send lands in /mods, on, with no format', A.files.includes('big.elemod') && A.active.includes('big.elemod') && !A.log.includes(10), JSON.stringify(A));
  i4 = await a4.$eval('#tm-info', e => e.textContent);
  check('the free room follows the store', /12 KB of 24 KB/.test(i4), i4);

  await a4.check('#tm-off');
  await a4.setInputFiles('#tm-pick', [elemod('quiet.elemod', {}, 'analog-four-mk2')]);
  await idle4();
  m4 = await msg4();
  check('a file sent off is not said to load after a restart', /Sent quiet\.elemod \(off\)\. Switch it on to load it at a restart\./.test(m4) && !/loads after/.test(m4), m4);
  await a4.uncheck('#tm-off');
  await a4.click('#tm-list tr[data-name="quiet.elemod"] button[aria-label^="Remove"]');
  await idle4();

  await a4.setInputFiles('#tm-pick', [elemod('huge.elemod', pad(14000), 'analog-four-mk2')]);
  await idle4();
  m4 = await msg4();
  check('a file over the largest free run is refused before anything is sent', /takes uploads up to .* \(its store's largest free run\); nothing was sent/.test(m4) && await a4.evaluate(() => !('huge.elemod' in window.__unit.files)), m4);

  await a4.evaluate(() => { window.__unit.log = []; });
  await a4.setInputFiles('#tm-pick', [elemod('small.elemod', {}, 'analog-four-mk2'), elemod('big.elemod', { version: '0.2', ...pad(12000) }, 'analog-four-mk2')]);
  await idle4();
  m4 = await msg4();
  A = await a4.evaluate(() => ({ files: Object.keys(window.__unit.files), log: window.__unit.log }));
  check('no free run for a replacement: stopped, nothing removed, the earlier file named', /big\.elemod not sent: no free run/.test(m4) && /Nothing was removed/.test(m4) && /Sent before it: small\.elemod/.test(m4) && !/telos unit/.test(m4), m4);
  check('the old file is kept and no DELETE was sent', A.files.includes('big.elemod') && A.files.includes('small.elemod') && !A.log.includes(7), JSON.stringify(A));

  await a4.click('#tm-list tr[data-name="small.elemod"] button[aria-label^="Switch"]');
  await idle4();
  await a4.click('#tm-list tr[data-name="small.elemod"] button[aria-label^="Remove"]');
  await idle4();
  check('an A4 mod switched off, then removed', await a4.evaluate(() => !('small.elemod' in window.__unit.files)));

  // ---- updates from the shop: files on the unit known by size and CRC-32 (or, off, by store name), newer versions offered
  const shopFile = (id, version, telosState = 'loads') => {
    const file = `${id}-${version}-os1.74.elemod`, b = elemod(file, { id, version, title: id.toUpperCase() }).buffer;
    writeFileSync(join(site, 'shop', file), b);
    return [file, b, { file, id, version, repo: 'o/r', device: 'analog-rytm-mk2', os: '1.74', available: true, title: id.toUpperCase(),
      size: b.length, crc32: crc32(b), sha256: createHash('sha256').update(b).digest('hex'), telos: { state: telosState, tag: '', note: '' } }];
  };
  mkdirSync(join(site, 'shop'), { recursive: true });
  const F = Object.fromEntries([['dac', '1.1'], ['dac', '1.2'], ['kit', '1.0'], ['kit', '1.1'], ['lfo', '1.0'], ['lfo', '1.1', 'needs-flashed']]
    .map(a => { const r = shopFile(...a); return [`${a[0]}-${a[1]}`, r]; }));
  writeFileSync(join(site, 'shop', 'index.json'), JSON.stringify(Object.values(F).map(r => r[2])));
  const up = await browser.newPage();
  up.on('pageerror', e => check('no page error (updates)', false, e.message));
  const onUnit = ['dac-1.1', 'kit-1.0', 'lfo-1.0'];
  await up.addInitScript(mock, { port: 'Elektron Analog Rytm MKII', files: Object.fromEntries(onUnit.map(k => [F[k][0], [...F[k][1]]])),
    active: [F['dac-1.1'][0]], running: [F['dac-1.1'][0]] });
  await up.goto(base + '#telos');
  await up.waitForFunction(() => document.getElementById('tm-port').options.length > 0);
  await up.click('#tm-connect-btn');
  await up.waitForFunction(() => /Connected/.test(document.getElementById('tm-conn').textContent) && !document.getElementById('tm-updates').hidden);
  const idleU = () => up.waitForFunction(() => !document.getElementById('view-telos').dataset.busy);
  const cell = n => up.$eval(`#tm-list tr[data-name="${n}"] td:nth-child(3)`, e => e.textContent);
  let box = await up.$eval('#tm-updates', e => e.textContent);
  const allTitle = await up.$eval('#tm-update-all', e => e.title);
  check('the shop\'s newer versions are offered, on (by CRC) and off (by name), counted, not named', /2 updates from the Mod Shop: Update all \(2\)/.test(box) &&
    !/DAC 1\.1 to 1\.2/.test(box) && /DAC 1\.1 to 1\.2/.test(allTitle) && /KIT 1\.0 to 1\.1/.test(allTitle), `${box} | ${allTitle}`);
  check('a row gives its version and its update', /v1\.1 Update to v1\.2/.test(await cell(F['dac-1.1'][0])), await cell(F['dac-1.1'][0]));
  const lfo = await cell(F['lfo-1.0'][0]);
  check('a newer version that needs a new flash is named, with no button', /v1\.0 \(v1\.1: it needs a new flash\)/.test(lfo) &&
    !(await up.$(`#tm-list tr[data-name="${F['lfo-1.0'][0]}"] button[aria-label^="Update"]`)), lfo);

  await up.evaluate(() => { window.__unit.log = []; });
  await up.click('#tm-update-all');
  await idleU();
  let V = await up.evaluate(() => ({ files: Object.keys(window.__unit.files).sort(), active: window.__unit.active, log: window.__unit.log }));
  const um = await up.$eval('#tm-msg', e => e.textContent);
  check('Update all sends each new file, on or off as the old one was', V.files.includes(F['dac-1.2'][0]) && V.active.includes(F['dac-1.2'][0]) &&
    V.files.includes(F['kit-1.1'][0]) && !V.active.includes(F['kit-1.1'][0]), JSON.stringify(V));
  check('the old copy that was on goes off first, and the one off is removed', V.log.indexOf(6) < V.log.indexOf(3) && !V.active.includes(F['dac-1.1'][0]) &&
    !V.files.includes(F['kit-1.0'][0]), JSON.stringify(V));
  check('one that ran this boot is kept until a restart, and said so', V.files.includes(F['dac-1.1'][0]) && /Updated DAC 1\.1 to 1\.2, KIT 1\.0 to 1\.1\. Restart the unit to use the new versions\./.test(um) &&
    /keeps dac-1\.1-os1\.74\.elemod \(off\) until it restarts/.test(um), um);
  box = await up.$eval('#tm-updates', e => e.textContent);
  check('then no more updates, and the old copy is offered for removal', /no newer versions/.test(box) && /Remove old copies/.test(box), box);

  await up.click('#tm-restart-btn');
  await idleU();
  await up.click('#tm-connect-btn');
  await up.waitForFunction(() => /Connected/.test(document.getElementById('tm-conn').textContent));
  await up.click('#tm-remove-old');
  await idleU();
  V = await up.evaluate(() => Object.keys(window.__unit.files).sort());
  check('after a restart, Remove old copies removes it', !V.includes(F['dac-1.1'][0]) && V.includes(F['dac-1.2'][0]) &&
    !(await up.$('#tm-remove-old')), JSON.stringify(V));

  await up.close();

  // an update the build would not load with: the new file is left off and the old one is on again
  const mis = await browser.newPage();
  mis.on('pageerror', e => check('no page error (update left off)', false, e.message));
  await mis.addInitScript(mock, { port: 'Elektron Analog Rytm MKII', files: { [F['dac-1.1'][0]]: [...F['dac-1.1'][1]] }, active: [F['dac-1.1'][0]] });
  await mis.goto(base + '#telos');
  await mis.waitForFunction(() => document.getElementById('tm-port').options.length > 0);
  await mis.evaluate(n => { window.__unit.misfit[n] = [33, 64, '']; }, F['dac-1.2'][0]);
  await mis.click('#tm-connect-btn');
  await mis.waitForFunction(n => document.querySelector(`#tm-list tr[data-name="${n}"] button[aria-label^="Update"]`), F['dac-1.1'][0]);
  await mis.click(`#tm-list tr[data-name="${F['dac-1.1'][0]}"] button[aria-label^="Update"]`);
  await mis.waitForFunction(() => !document.getElementById('view-telos').dataset.busy && /left off/.test(document.getElementById('tm-msg').textContent));
  V = await mis.evaluate(() => ({ files: Object.keys(window.__unit.files).sort(), active: window.__unit.active }));
  const mm = await mis.$eval('#tm-msg', e => e.textContent);
  check('an update the build would not load with leaves the new file off and the old one on', V.active.join() === F['dac-1.1'][0] &&
    V.files.includes(F['dac-1.2'][0]) && /E33 payloads 64/.test(mm) && /dac-1\.1-os1\.74\.elemod is on again/.test(mm), JSON.stringify(V) + ' ' + mm);
  await mis.close();
  // the Build view: a mod new to the build that may have run from the +Drive
  if (!readFileSync(join(WEB, 'index.html'), 'utf8').includes('id="keep"')) console.log('SKIP: this page has no step for the unit\'s .store');
  else await keepView();
} finally {
  await browser.close();
  server.close();
  rmSync(site, { recursive: true, force: true });
}
console.log(failed ? `${failed} FAILED` : 'all passed');
process.exit(failed ? 1 : 0);
