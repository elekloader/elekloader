// SPDX-License-Identifier: GPL-2.0-or-later
// The page's TELOS view (web/index.html#telos, web/telos.js) in a browser, against a mocked Web MIDI port, needing no
// firmware and no unit. The mock answers TELOS's requests as the Analog Rytm MKII's Drive Loader does
// (mods/drive-loader-ar2/TELOS.md; telos's tests/test_telos.py FakeRytm, in JavaScript): a flat list of /mods' files,
// a same-name upload over the file where it is, END with `on` running SET, SET refused S_NO_FIT by the build's check,
// DELETE refused S_IN_USE for a file that is on or running, FORMAT refused S_RUNNING while anything runs.
// The patcher's own engine (Pyodide) is not on this test's site: only the view is tested. The old +Drive mods view's
// address (#drive) opens it.
//
//   node tests/test_telos_view.mjs      (Playwright with its Chromium; it skips without them)
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, copyFileSync } from 'node:fs';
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
for (const n of ['index.html', 'style.css', 'app.js', 'worker.js', 'telos.js']) copyFileSync(join(ROOT, 'web', n), join(site, n));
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

// ---- the mocked Rytm, in the page ------------------------------------------------------------------------------
function mock() {
  const HDR = [0xf0, 0x7d, 0x54, 0x4c];
  const pack7 = d => { const o = []; for (let i = 0; i < d.length; i += 7) { const g = d.slice(i, i + 7); let hi = 0; g.forEach((b, k) => { if (b & 0x80) hi |= 0x40 >> k; }); o.push(hi, ...g.map(b => b & 0x7f)); } return o; };
  const unpack7 = d => { const o = []; for (let i = 0; i < d.length; i += 8) { const hi = d[i]; d.slice(i + 1, i + 8).forEach((b, k) => o.push(b | (hi & (0x40 >> k) ? 0x80 : 0))); } return Uint8Array.from(o); };
  const be = (v, n) => Array.from({ length: n }, (_, k) => Math.floor((v >>> 0) / 2 ** (8 * (n - 1 - k))) & 0xff);
  const u32 = (d, o) => ((d[o] << 24) | (d[o + 1] << 16) | (d[o + 2] << 8) | d[o + 3]) >>> 0;
  const cstr = (d, o, n) => { let e = o; while (e < o + n && d[e]) e++; return new TextDecoder().decode(d.slice(o, e)); };
  const field = (s, n) => { const b = [...new TextEncoder().encode(s)].slice(0, n - 1); return [...b, ...new Array(n - b.length).fill(0)]; };
  const U = { files: {}, active: [], running: new Set(), misfit: {}, largest: 200, up: null, log: [] };
  window.__unit = U;
  const set = (name, on) => {
    const want = U.active.filter(n => n !== name).concat(on ? [name] : []);
    for (const n of want) if (U.misfit[n]) { const [c, a, d] = U.misfit[n]; return [12, [c, 0, ...be(a, 2), ...field(d, 32)]]; }
    U.active = want;
    return [0, []];
  };
  function answer(cmd, b) {
    const names = Object.keys(U.files).sort();
    if (cmd === 1) return [0, [1, 1, ...be(names.length, 2), ...be(256, 2), ...be(U.largest, 4), ...be(U.largest, 4), ...be(U.largest, 4), ...field('0.5', 8)]];
    if (cmd === 2) {
      const n = names[b[0]];
      if (!n) return [10, []];
      const on = U.active.includes(n);
      return [0, [on ? 1 : 0, U.running.has(n) ? 1 : 0, 0, 0, ...be(U.files[n].length, 4), ...be(0, 4), ...field(n, 32), ...field(n.slice(0, -7).toUpperCase(), 16)]];
    }
    if (cmd === 3) {
      const size = u32(b, 0);
      if (size > U.largest * 512) return [6, []];
      U.up = { name: cstr(b, 9, 32), on: !!b[8], data: [] };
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
    return [2, []];
  }
  const input = { id: 'in-1', name: 'Elektron Analog Rytm MKII', manufacturer: 'Elektron', onmidimessage: null };
  const output = {
    id: 'out-1', name: 'Elektron Analog Rytm MKII', manufacturer: 'Elektron',
    send(raw) {
      const cmd = raw[4], seq = raw[5], body = unpack7([...raw.slice(6, -1)]);
      U.log.push(cmd);
      const [st, out] = answer(cmd, body);
      const reply = Uint8Array.from([...HDR, cmd | 0x40, seq, ...pack7([st, ...out]), 0xf7]);
      setTimeout(() => input.onmidimessage && input.onmidimessage({ data: reply }), 1);
    },
  };
  const access = { inputs: new Map([[input.id, input]]), outputs: new Map([[output.id, output]]), onstatechange: null };
  navigator.requestMIDIAccess = async () => access;
}

function elemod(name, extra = {}) {
  return { name, mimeType: 'application/json', buffer: Buffer.from(JSON.stringify({ format: 2, id: name.split('.')[0], version: '0.1', title: name.split('.')[0], target: { device: 'analog-rytm-mk2' }, ...extra })) };
}

const browser = await chromium.launch();
try {
  const page = await browser.newPage();
  page.on('pageerror', e => check('no page error', false, e.message));
  page.on('dialog', d => d.accept());
  await page.addInitScript(mock);
  await page.goto(base + '#drive');
  await page.waitForFunction(() => !document.getElementById('view-telos').hidden);
  check('#drive opens the TELOS view', await page.evaluate(() => location.hash) === '#telos');
  check('no +Drive mods tab', await page.evaluate(() => !document.getElementById('nav-drive') && !document.getElementById('tab-drive') && !document.getElementById('view-drive')));

  await page.waitForFunction(() => document.getElementById('tm-port').options.length > 0);
  check('the Rytm port picks the Rytm', await page.$eval('#tm-device', s => s.value) === 'analog-rytm-mk2');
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
} finally {
  await browser.close();
  server.close();
  rmSync(site, { recursive: true, force: true });
}
console.log(failed ? `${failed} FAILED` : 'all passed');
process.exit(failed ? 1 : 0);
