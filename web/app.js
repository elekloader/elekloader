// SPDX-License-Identifier: GPL-2.0-or-later
// elekloader in the browser: the page. Your files go only to the worker in
// this tab (worker.js, which runs elekloader in Pyodide), and the downloads are
// made here from what it returns. Nothing is sent anywhere.
//
// The logic is the desktop window's (gui.py): the same check, the same
// statuses and wording, ticking a mod ticks what it requires, profiles are
// named sets of ticked mods (here, one set of profiles per device).

const $ = id => document.getElementById(id);

// The site's version, as index.html names this file (app.js?v=...): every file the page and the worker
// load from the site carries it, so a tab never mixes one deploy's files with another's from the cache.
const V = new URL(import.meta.url).search;
const site = path => new URL(path + V, import.meta.url);

// Elements are built with text only: a mod's title and description come from
// its file, so nothing from a file is ever parsed as HTML.
function el(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v == null || v === false) continue;
    if (k === 'class') e.className = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (typeof v === 'boolean') e[k] = v;
    else e.setAttribute(k, String(v));
  }
  for (const k of kids.flat(Infinity)) {
    if (k != null && k !== false) e.append(k instanceof Node ? k : String(k));
  }
  return e;
}

const kb = n => (n / 1024).toFixed(1) + ' KB';
const mb = n => (n / 1048576).toFixed(2) + ' MB';
const secs = ms => (ms / 1000).toFixed(1) + ' s';
const hex = n => '0x' + n.toString(16).padStart(8, '0');
const base = p => p.slice(p.lastIndexOf('/') + 1);

// authors name their mods' kinds freely: the names that mean the same kind go under one
const KIND_SAME = { Effects: 'Effect', Utilities: 'Utility', MIDI: 'MIDI and USB', 'Machines and the sequencer': 'Machines' };
const kindOf = c => KIND_SAME[(c || '').trim()] || (c || '').trim();

// ---- the engine (worker.js) ---------------------------------------------------------

class Engine {
  constructor() {
    this.worker = new Worker(site('./worker.js'), { type: 'module' });
    this.next = 1;
    this.waiting = new Map();
    this.worker.onmessage = e => {
      const m = e.data;
      const w = this.waiting.get(m.id);
      if (!w) return;
      if ('log' in m) { if (w.onlog) w.onlog(m.log, m.t); return; }
      this.waiting.delete(m.id);
      if (m.ok) w.resolve(m.result); else w.reject(new Error(m.error));
    };
    this.worker.onerror = e => {
      e.preventDefault();
      for (const w of this.waiting.values()) w.reject(new Error(e.message || 'the engine stopped'));
      this.waiting.clear();
    };
  }

  // data: an ArrayBuffer, copied (the page keeps its own for IndexedDB)
  call(cmd, args = {}, data = null, onlog = null) {
    const id = this.next++;
    return new Promise((resolve, reject) => {
      this.waiting.set(id, { resolve, reject, onlog });
      const buf = data ? data.slice(0) : null;
      this.worker.postMessage({ id, cmd, args, data: buf }, buf ? [buf] : []);
    });
  }
}

// ---- what is kept in this browser ------------------------------------------------------

const KEY = 'elekloader.settings';
// profiles: [{id, name, device, os, sha, file, mods}], each with one stock OS (its device key,
// OS version, sha256 and file name; null until it has one) and the mod files ticked for it;
// current: the id of the one in use; versions: {device key: the last version field}
const S = Object.assign({ profiles: [], current: null, versions: {}, remember: false, showOther: false },
  (() => { try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch { return {}; } })());
const newId = () => Date.now().toString(36) + Math.random().toString(36).slice(2, 7);
if (!Array.isArray(S.profiles)) {      // before: {device key: {name: [file names]}}, none with a stock OS
  S.profiles = Object.entries(S.profiles || {}).flatMap(([device, sets]) => Object.entries(sets)
    .map(([name, mods]) => ({ id: newId(), name, device, os: null, sha: null, file: null, mods })));
  const was = Object.entries(S.profile || {}).map(([d, n]) => S.profiles.find(p => p.device === d && p.name === n))
    .find(Boolean);
  S.current = (was || S.profiles[0] || {}).id || null;
  delete S.profile;
}

function saveSettings() {
  try { localStorage.setItem(KEY, JSON.stringify(S)); } catch { /* storage off: fine */ }
}

// The stock file and the mods, only when the user ticks "Keep my stock file
// and mods in this browser". IndexedDB keeps them on this computer.
const Files = {
  db: null,
  open() {
    if (this.db) return this.db;
    this.db = new Promise((resolve, reject) => {
      const r = indexedDB.open('elekloader', 1);
      r.onupgradeneeded = () => r.result.createObjectStore('files');
      r.onsuccess = () => resolve(r.result);
      r.onerror = () => reject(r.error);
    });
    return this.db;
  },
  async run(mode, fn) {
    const db = await this.open();
    return new Promise((resolve, reject) => {
      const t = db.transaction('files', mode);
      const r = fn(t.objectStore('files'));
      t.oncomplete = () => resolve(r && r.result);
      t.onerror = () => reject(t.error);
    });
  },
  put(key, value) { return this.run('readwrite', s => s.put(value, key)); },
  get(key) { return this.run('readonly', s => s.get(key)); },
  del(key) { return this.run('readwrite', s => s.delete(key)); },
  clear() { return this.run('readwrite', s => s.clear()); },
  async all() {
    const keys = await this.run('readonly', s => s.getAllKeys());
    const vals = await this.run('readonly', s => s.getAll());
    return keys.map((k, i) => [k, vals[i]]);
  },
};

// ---- the state --------------------------------------------------------------------------

const engine = new Engine();
const st = {
  ready: false, info: null, build: null,
  stock: null,            // set_stock's answer
  stockFiles: new Map(),  // sha256 -> {name, data}: the stock files given this visit (a profile each)
  modFiles: new Map(),    // file name -> data: the mods the user added, for IndexedDB
  mods: [],               // describe() of every listed mod
  enabled: new Set(),     // paths in the worker
  wanted: new Set(),      // file names: the mods added while no stock file they fit was here (tickWanted)
  check: null, checking: null, checkedFor: null,
  selected: null, busy: false, nameEdited: false, versionOk: false,
  urls: [],
};

const dev = () => (st.stock && st.stock.ok ? st.stock.dev : null);
const desc = p => st.mods.find(d => d.path === p);

// ---- the library -------------------------------------------------------------------------
// The shop's mods (shop/index.json: packaging/build_web.py, from catalog.json;
// their files are on this site, next to it) and the mods you added yourself,
// as one collection of cards, one per mod.

const shop = { items: [], all: [], devices: null, sections: [], optional: [] };
// The shop's opt-in groups (shop/optional.json: optional.json): mods it carries but shows only once you tick their
// group (Modwerk's, say). shop.all is every item; shop.items, which the rest of the page reads, leaves out the
// groups you haven't ticked (S.include, kept in this browser).
const optGroup = it => shop.optional.find(g => g.repos.includes(it.repo) || g.files.includes(it.file));
function applyOptional() {
  shop.items = shop.all.filter(it => { const g = optGroup(it); return !g || (S.include || {})[g.id]; });
}
// The page this build is (build_web.py --page): the whole shop, or elekloader's builder for your own .elemod files,
// whose shop links go to the shop's own site (<html data-page="builder" data-shop-url>).
const BUILDER = document.documentElement.dataset.page === 'builder';
const SHOP_URL = document.documentElement.dataset.shopUrl || 'https://elekloader.github.io/shop/';
// The shop's own sections (shop/sections.json: sections.json): whole repositories listed on a page of their own,
// #s/<id>, instead of the Mod Shop's shelves. -> the section a repository's mods are in, or undefined.
const sectionOf = repo => shop.sections.find(x => x.packs.some(p => p.repo === repo));
// the section open now: its own page (#s/<id>), or one of its tools (#splash is Splash & screens')
const openSection = () => shop.sections.find(x => location.hash === '#s/' + x.id
  || (x.tools || []).some(t => t.href === location.hash));
const sectionId = () => (location.hash.match(/^#s\/([a-z0-9-]+)$/) || [])[1] || null;
const lib = { device: S.libDevice || (S.profiles.find(p => p.id === S.current) || {}).device || null,
  type: S.libType || null, sort: S.libSort || 'collection', query: '' };
const OWN = '\u0000own';                         // the "Your files" kind
const cmpVer = (a, b) => String(a).localeCompare(String(b), undefined, { numeric: true });
// Of these cores, the newest, if it is at least `need` (elemod.pick_core) -> a core, or undefined. What a build takes
// of the site's cores also depends on the mods ticked: coreFor.
function pickCore(cores, need) {
  const ok = cores.filter(c => !need || cmpVer(c.version, need) >= 0);
  return ok.sort((a, b) => cmpVer(a.version, b.version)).pop();
}
const shopItem = d => shop.items.find(e => e.available && e.sha256 === d.sha256);
// why a shop file is not on the site: its release is not out, or its commit's file could not be fetched
const unpublished = e => (e.commit ? `Its file at ${e.commit.slice(0, 7)} could not be fetched.`
  : `Its release (${e.tag}) is not published yet.`);
const owned = e => st.mods.find(d => !d.builtin && d.sha256 === e.sha256);

// What a file holds that no other mod in one build may share: a shop file's footprint (packaging/build_web.py), or
// the same from describe() for your own files (without the claims and exports describe does not list).
function footprint(x) {
  const f = x.footprint || (shopItem(x) || {}).footprint;
  if (f) return { id: x.id, ...f };
  return { id: x.id, format: x.format, conflicts: x.conflicts || [], names: x.names || [], exports: [],
    tables: x.tables || [], spans: (x.sites || []).map(s => [s[0], s[0] + s[1]]),
    regions: (x.regions || []).map(g => [g[1], g[2]]) };
}

// Why two mods' files can never go in one build, by the link check's rules that need no stock file
// (link.check, elemod.common_checks), or '' when nothing here stops them (the check, as you tick, has the last word).
// Two versions of one mod are not a clash here: the card is the same mod.
function clash(a, b) {
  if (a.id === b.id) return '';
  const meets = (p, q) => p.some(([lo, hi]) => q.some(([l, h]) => lo < h && l < hi));
  const both = (p, q) => p.find(x => q.includes(x));
  if (a.format !== b.format) return 'a whole build combines with no separate mod';
  if (a.conflicts.includes(b.id) || b.conflicts.includes(a.id)) return 'one names the other as incompatible';
  if (meets(a.spans, b.spans)) return 'both patch the same place in the firmware';
  let x;
  if ((x = both(a.names, b.names))) return `both claim ${x}`;
  if ((x = both(a.exports, b.exports))) return `both export ${x}`;
  if ((x = both(a.tables, b.tables))) return `both declare the table ${x}`;
  if (meets(a.regions, b.regions)) return 'both use the same memory';
  return '';
}

// The site's cores for the stock OS. The worker loads every core the site lists, and the build list shows one of
// them (shownCore): the one the build takes.
const siteCores = () => st.mods.filter(d => d.builtin && d.id === 'core' && d.fits && !d.error);
// the mods of a build that link: yours and the shop's, without the core
const linked = ds => ds.filter(d => d && !d.error && d.fits && d.id !== 'core' && d.format === 2);
// the core a file needs at least: its own word (resources.core) or the shop's for it, the newer of the two
const needsCore = d => [d.needs_core, (shopItem(d) || {}).needs_core].filter(Boolean).sort(cmpVer).pop();

// Whether a core takes mods (gui.with_core): its RAM holds them, and the link check refuses it with none of them
// (clash). A mod made before a core took a place for every mod still patches that place itself: the newer core does
// not take it, the one before does.
function coreTakes(c, mods) {
  const ram = mods.reduce((n, d) => n + (d.ram_bound || d.ram || 0), 0);
  if (c.ram_area !== undefined && ram + (c.ram_bound || 0) > c.ram_area) return false;
  const fc = footprint(c);
  return !mods.some(d => clash(fc, footprint(d)));
}

// The core a build of these mods takes (gui.with_core): of the site's cores for the stock OS, the newest that is new
// enough for them and takes them; when none does both, the newest that is new enough, for the check to say why.
// -> a core, or undefined when none is new enough.
function coreFor(mods) {
  const need = mods.map(needsCore).filter(Boolean).sort(cmpVer).pop();
  const ok = siteCores().filter(c => !need || cmpVer(c.version, need) >= 0).sort((a, b) => cmpVer(a.version, b.version));
  return ok.filter(c => coreTakes(c, mods)).pop() || ok.pop();
}

// The build's core follows its mods: the site's core that is ticked gives way to the one a build of the ticked mods
// takes (coreFor). A core of your own stays (the engine's tick keeps it while it will do), and so does a build with
// no core, or with two. The page says nothing of it: which core a build takes is the page's business, and a core
// that stops a build shows in the check and on the cards (clashes). -> whether it changed.
function settleCore() {
  const on = [...st.enabled].map(desc).filter(d => d && !d.error);
  const cores = on.filter(d => d.id === 'core');
  if (cores.length !== 1 || !cores[0].builtin) return false;
  const now = coreFor(linked(on));
  if (!now || now.path === cores[0].path) return false;
  st.enabled.delete(cores[0].path);
  st.enabled.add(now.path);
  return true;
}

// Of the site's cores for one device and OS, the build list shows one: the one in the build, else the newest.
function shownCore(d) {
  const same = st.mods.filter(c => c.builtin && c.id === 'core' && !c.error && c.for_device === d.for_device && c.os === d.os);
  return st.enabled.has(d.path) || (!same.some(c => st.enabled.has(c.path))
    && !same.some(c => cmpVer(c.version, d.version) > 0));
}

// A mod other mods build on (machine pages) may be in the shop in several versions: a mod made for an older one,
// which patches a place the newer has since taken, builds with the one it was made for. The shop's files of the mod
// a file is (same repository and id), for the stock OS: one, for most mods.
function shopVersions(x) {
  const e = x && (x.repo ? x : shopItem(x)), sd = dev();
  return e && sd ? shop.items.filter(i => i.available && i.id === e.id && i.repo === e.repo
    && i.device === sd.key && i.os === st.stock.os) : [];
}
// your files of those versions, made for the stock firmware (a file of your own is its only version)
const myVersions = d => (shopItem(d) ? shopVersions(d).map(owned).filter(v => v && v.fits && !v.error) : [d]);

// Of a mod's versions, the one a build with these mods takes (gui.with_requirements): the newest that the link
// check refuses with none of them (clash), the newest when none.
function versionFor(versions, mods) {
  const vs = [...versions].sort((a, b) => cmpVer(a.version, b.version));
  return vs.filter(v => !mods.some(d => d.id !== v.id && clash(footprint(v), footprint(d)))).pop() || vs.pop();
}

// A mod other ticked mods require follows the build as the core does: of the versions of it you have (the shop's Add
// brings them all, shopAdd), the build takes the newest that links with the rest. -> whether it changed.
function settleRequired() {
  const on = linked([...st.enabled].map(desc));
  const required = new Set(on.flatMap(d => d.requires || []));
  let moved = false;
  for (const r of on.filter(d => required.has(d.id))) {
    const mine = myVersions(r);
    if (mine.length < 2 || !st.enabled.has(r.path)) continue;
    const best = versionFor(mine, on.filter(d => d.id !== r.id));
    if (best.path !== r.path) {
      st.enabled.delete(r.path);
      st.enabled.add(best.path);
      moved = true;
    }
  }
  return moved;
}

// an older version of a shop mod you also have a newer one of: ticking everything ticks the newest, and the build
// then takes the one that links (settleRequired)
const olderVersion = d => !d.builtin && myVersions(d).some(v => v !== d && cmpVer(v.version, d.version) > 0);

// A version of such a mod that the build does not take: another version of it is ticked, for a mod that requires
// it. The build list leaves it out, and its card offers nothing: the page picks the version.
function spareVersion(d) {
  if (d.builtin || d.error || st.enabled.has(d.path) || !shopItem(d)) return false;
  const on = [...st.enabled].map(desc).filter(Boolean);
  return myVersions(d).some(v => v !== d && st.enabled.has(v.path)) && on.some(m => (m.requires || []).includes(d.id));
}

// The mods in the build a file clashes with, itself or by a mod it brings along (what it requires and the build does
// not have: of your files of it and the shop's for this OS, the version the build takes with it, versionFor, as Add
// and the tick take it): [{title, why}].
// The site's core in the build is no clash while another of the site's takes the build with the file (settleCore
// swaps them as the file is ticked); when none does, the clash is with the core the build would take, or with the
// mod in the build that cannot link with the core the file needs. Nor is a mod others require a clash while another
// version of it takes the build with the file (settleRequired).
function clashes(x) {
  const sd = dev();
  const build = [...st.enabled].map(desc).filter(d => d && !d.error && d.sha256 !== x.sha256);
  const have = new Set(build.map(d => d.id));
  const newest = list => list.sort((a, b) => cmpVer(a.version, b.version)).pop();
  const along = (x.requires || []).filter(r => r !== 'core' && r !== x.id && !have.has(r)).map(r => {
    const mine = st.mods.filter(d => !d.builtin && !d.error && d.id === r && d.fits);
    const theirs = shopVersions(newest(shop.items.filter(i => i.available && i.id === r && sd && i.device === sd.key
      && i.os === st.stock.os))).filter(i => !owned(i));
    return mine.length + theirs.length ? versionFor([...mine, ...theirs], [x, ...linked(build)]) : null;
  }).filter(Boolean);
  // another version of a mod in the build that takes the build with the file, when the tick can swap them: you
  // have it, or the file requires the mod and so brings its versions (shopAdd)
  const swapFor = d => {
    const vs = shopVersions(d);
    if (vs.length < 2) return null;
    const rest = [x, ...along, ...linked(build).filter(b => b.id !== d.id)];
    const alt = versionFor(vs, rest);
    return (owned(alt) || (x.requires || []).includes(d.id))
      && !rest.some(b => b.id !== alt.id && clash(footprint(alt), footprint(b))) ? alt : null;
  };
  const cores = build.filter(d => d.id === 'core');
  const swaps = cores.length === 1 && cores[0].builtin && x.id !== 'core' && x.format !== 1;
  const out = [];
  for (const d of build) {
    if (swaps && d === cores[0]) continue;
    const fd = footprint(d);
    for (const y of [x, ...along]) {
      const why = clash(footprint(y), fd);
      if (why) {
        if (!swapFor(d)) out.push({ title: d.title || d.id, why: y === x ? why : `it needs ${y.title || y.id}, and ${why}` });
        break;
      }
    }
  }
  if (swaps && !out.length) {
    const mods = linked(build), mine = [x, ...along];
    const c = coreFor([...mods, ...mine]);
    if (c && !coreTakes(c, [...mods, ...mine])) {
      const fc = footprint(c);
      const hit = list => list.map(y => [y, clash(fc, footprint(y))]).find(([, why]) => why);
      const own = hit(mine), theirs = !own && hit(mods);
      const need = mine.map(needsCore).filter(Boolean).sort(cmpVer).pop();
      // the file alone builds with an older core, and a mod in the build needs a newer one than that
      const alone = own && coreFor(mine);
      const newer = alone && coreTakes(alone, mine)
        && mods.find(m => needsCore(m) && cmpVer(alone.version, needsCore(m)) < 0);
      if (newer) {
        out.push({ title: newer.title || newer.id,
          why: `that mod needs core ${needsCore(newer)} or newer, which this one can't link with` });
      } else if (own) {
        out.push({ title: `core ${c.version}`,
          why: own[0] === x ? own[1] : `it needs ${own[0].title || own[0].id}, and ${own[1]}` });
      } else if (theirs && need && coreTakes(coreFor(mods) || c, mods)) {
        out.push({ title: theirs[0].title || theirs[0].id,
          why: `it needs core ${need} or newer, which ${theirs[0].title || theirs[0].id} can't link with` });
      }
    }
  }
  return out;
}
const clashNote = cs => `Can't go in your build with ${cs.map(c => c.title).join(', ')}: ${cs[0].why}.`;

// One card per mod: its files for each OS version of a device (a mod's ports)
// are one card, oldest OS first.
function shopGroups(items) {
  const m = new Map();
  for (const e of items) {
    const k = [e.repo, e.id || e.title, e.version, e.device].join('|');
    if (!m.has(k)) m.set(k, []);
    m.get(k).push(e);
  }
  return [...m.values()].map(g => g.sort((a, b) => cmpVer(a.os || '', b.os || '')));
}

// The file a card offers: the one for the stock file's OS, else its newest OS's.
function shopPick(g) {
  const sd = dev();
  return (sd && g.find(e => e.device === sd.key && e.os === st.stock.os)) || g[g.length - 1];
}

// Every card: {shop: group} for the shop's, {own: [descs]} for your own files
// (a mod not from the shop and not built in), with what the cards show.
function libEntries() {
  const out = [];
  for (const g of shopGroups(shop.items)) {
    const e = g[g.length - 1];
    out.push({ shop: g, title: e.title || e.id, id: e.id || e.title, version: e.version || '',
      device: e.device, category: kindOf(e.category), author: e.author || '', license: e.license || '',
      summary: e.summary || e.description || '', oses: g.map(x => x.os).filter(Boolean),
      available: g.some(x => x.available), onUnit: e.on_unit || '', repo: e.repo,
      telos: g.filter(x => x.telos).map(x => Object.assign({ os: x.os }, x.telos)),
      section: (sectionOf(e.repo) || {}).id || null });
  }
  const own = new Map();
  for (const d of st.mods) {
    if (d.builtin || d.error || shopItem(d)) continue;
    const k = [d.id, d.version, d.for_device].join('|');
    if (!own.has(k)) own.set(k, []);
    own.get(k).push(d);
  }
  for (const ds of own.values()) {
    ds.sort((a, b) => cmpVer(a.os || '', b.os || ''));
    const d = ds[0];
    out.push({ own: ds, title: d.title || d.id, id: d.id, version: d.version || '', device: d.for_device,
      category: kindOf(d.category) || (d.format === 1 ? 'Whole build' : ''), author: d.author || '',
      license: d.license || '', summary: d.description || '', oses: ds.map(x => x.os).filter(Boolean),
      available: true });
  }
  return out;
}

// What a card stands for now: the installed files that are its, the one that
// fits the stock file, whether it is in the build, and what Add would add.
function entryState(en) {
  const sd = dev();
  const mine = en.shop ? en.shop.map(owned).filter(Boolean) : en.own;
  const fitting = mine.find(d => d.fits);
  const inBuild = mine.some(d => st.enabled.has(d.path));
  let toAdd = [];
  if (en.shop) {
    const pick = shopPick(en.shop);
    // with a stock file, the file for its OS; before one, every OS's (the list hides the others)
    const files = sd ? [pick] : en.shop.filter(x => x.available);
    toAdd = files.filter(x => x.available && !owned(x));
  }
  const pick = en.shop ? shopPick(en.shop) : (fitting || mine[0]);
  const otherOs = sd && sd.key === en.device && !fitting && pick && pick.os !== st.stock.os;
  // the file that would go in the build (yours that fits, or the shop's for this OS), against what is ticked
  const cand = fitting || (en.shop && sd && pick && pick.available && pick.device === sd.key && pick.os === st.stock.os
    ? pick : null);
  const clashing = !inBuild && cand ? clashes(cand) : [];
  return { mine, fitting, inBuild, toAdd, pick, otherOs, clashing };
}

async function loadShop() {
  const json = async p => {
    try {
      const r = await fetch(site(p));
      return r.ok ? await r.json() : null;
    } catch {
      return null;
    }
  };
  // the builder shows no shop: only the devices
  const [items, devices, sections, optional] = await Promise.all([BUILDER ? null : json('shop/index.json'), json('devices.json'),
    BUILDER ? null : json('shop/sections.json'), BUILDER ? null : json('shop/optional.json')]);
  shop.all = items || [];
  shop.sections = Array.isArray(sections) ? sections : [];
  shop.optional = Array.isArray(optional) ? optional : [];
  applyOptional();
  shop.devices = devices;
  renderMods();
  renderLibrary();                     // the sections' cards leave the shelves; their links and pages
}

// the devices to pick from: the engine's, or (before it loads) the site's devices.json, the same list;
// without that file, the shop's devices
function pickable() {
  const list = st.info ? st.info.devices : shop.devices;
  if (list) {
    return list.map(d => ({ key: d.key, name: d.name, os: d.releases.join(' or '),
      latest: d.releases[d.releases.length - 1] }));
  }
  const seen = new Map();                         // before the engine: the shop's devices and OS versions
  for (const e of shop.items) {
    if (!seen.has(e.device)) seen.set(e.device, { key: e.device, name: e.device_name || e.device, oses: new Set() });
    if (e.os) seen.get(e.device).oses.add(e.os);
  }
  return [...seen.values()].map(({ oses, ...d }) => {
    const v = [...oses].sort(cmpVer);
    return { ...d, os: v.join(' or '), latest: v[v.length - 1] || '' };
  });
}
const deviceName = key => (pickable().find(d => d.key === key) || {}).name || key;

function setFilter(k, v) {
  lib[k] = v;
  S['lib' + k[0].toUpperCase() + k.slice(1)] = v;
  saveSettings();
  // a section's page keeps its own filters; anywhere else the choice shows in the library
  if (view() !== 'section' && view() !== 'library') location.hash = '#library';
  renderLibrary();
}

function filtered(entries) {
  const q = lib.query.trim().toLowerCase();
  return entries.filter(en => (!lib.device || en.device === lib.device)
    && (!lib.type || (lib.type === OWN ? !!en.own : !en.own && en.category === lib.type))
    && (!q || [en.title, en.id, en.summary, en.category, en.author].join(' ').toLowerCase().includes(q)));
}

function sorted(list) {
  const by = lib.sort;
  if (by === 'name') return [...list].sort((a, b) => a.title.localeCompare(b.title));
  if (by === 'device') {
    return [...list].sort((a, b) => deviceName(a.device).localeCompare(deviceName(b.device))
      || a.title.localeCompare(b.title));
  }
  return list;                                     // the catalog's order, then your files
}

// ---- small drawings: the icons, a card's cover ----

const SVG = 'http://www.w3.org/2000/svg';
const PLUS = 'M12 5v14M5 12h14';
const BOLT = 'M13.5 3.5 6.5 13h5l-1 7.5 7-9.5h-5z';
function icon(d, cls = 'ico') {
  const s = document.createElementNS(SVG, 'svg');
  s.setAttribute('viewBox', '0 0 24 24');
  s.setAttribute('class', cls);
  s.setAttribute('aria-hidden', 'true');
  const p = document.createElementNS(SVG, 'path');
  p.setAttribute('d', d);
  s.append(p);
  return s;
}

function seeded(s) {                               // a small deterministic generator
  let h = 2166136261;
  for (const c of s) h = Math.imul(h ^ c.charCodeAt(0), 16777619);
  return () => ((h = Math.imul(h ^ (h >>> 15), 2246822507) ^ Math.imul(h ^ (h >>> 13), 3266489909)) >>> 0) / 4294967296;
}

// A cover's motif, from keywords in the mod's id and title: what the mod is
// about (a tuner draws a needle, USB audio its channels). First match wins;
// a mod with none is drawn from its kind. `hue` nudges the kind's colour, so a
// shelf of one kind still varies.
const MOTIFS = [
  { re: /digichain/, motif: 'kind', hue: 0 },     // its kind's drawing (Framework: a bus with taps)
  { re: /digimono|digi mono/, motif: 'osc', hue: 0 },
  { re: /digipoly|digi poly/, motif: 'chord', hue: 16 },
  { re: /digimatrix|mod matrix/, motif: 'grid', hue: -14 },
  { re: /digieq|master eq/, motif: 'eq', hue: -28 },
  { re: /digiutils|digi utilities/, motif: 'scope', hue: 0 },
  { re: /tuner/, motif: 'needle', hue: -20 },
  { re: /sophie|percussion|metal/, motif: 'metal', hue: 0 },
  { re: /synth|\bfm\b/, motif: 'fm', hue: 10 },
  { re: /quantiz|scale/, motif: 'steps', hue: 28 },
  { re: /digitables|pitch table/, motif: 'table', hue: 0 },
  { re: /repitch|turntable/, motif: 'record', hue: -36 },
  { re: /jump|chain/, motif: 'jump', hue: 40 },
  { re: /recorder|rlen|loop/, motif: 'loop', hue: -8 },
  { re: /seek/, motif: 'seek', hue: 18 },
  { re: /lofi|lo-fi|crush/, motif: 'crush', hue: -24 },
  { re: /scene|crossfade/, motif: 'fader', hue: 0 },
  { re: /(^|[-\s])cc[-\s]/, motif: 'knobs', hue: 22 },
  { re: /usb-audio|usb-io|usb audio|usb io/, motif: 'meters', hue: -16 },
  { re: /crossbar/, motif: 'grid', hue: 34 },
  { re: /usb/, motif: 'usb', hue: -34 },
  { re: /midi/, motif: 'din', hue: 12 },
];

function motifOf(en) {
  const words = `${en.id || ''} ${en.title || ''}`.toLowerCase();
  return MOTIFS.find(m => m.re.test(words)) || null;
}

// a USB audio mod's channel counts, from its id: [out, in]
function channelsOf(id) {
  const out = /tracks-main-cue/.test(id) ? 20 : /tracks/.test(id) ? 16 : /main-cue/.test(id) ? 4 : 2;
  const inn = !/usb-io/.test(id) ? 0 : /abcd/.test(id) ? 4 : 2;
  return [out, inn];
}

// a cover's line: drawn from the mod's motif or kind, varied by its name
// A shop card's thumbnail, when its author gave one (catalog.json's "thumb", docs/SHOP.md): the site's copy,
// a 128x64 1-bit PNG (packaging/thumbs.py), drawn pixel for pixel with its lit pixels in the card's colour.
const cardPicture = en => (en.shop ? (shopPick(en.shop) || {}).thumb || (en.shop.find(x => x.thumb) || {}).thumb : null);
function screen(path) {
  const c = el('canvas', { width: 128, height: 64, 'aria-hidden': 'true' });
  const img = new Image();
  img.onload = () => {
    const x = c.getContext('2d');
    x.drawImage(img, 0, 0);
    x.globalCompositeOperation = 'multiply';         // white (lit) takes the colour, black stays black
    x.fillStyle = `hsl(${c.parentNode ? c.parentNode.style.getPropertyValue('--h') || 200 : 200} 80% 74%)`;
    x.fillRect(0, 0, 128, 64);
  };
  img.src = site('shop/' + path);
  return c;
}
// the "Report a picture" form, about this card
const reportPicture = (en, path) => `https://github.com/${shopRepository()}/issues/new?template=report-picture.yml`
  + `&title=${encodeURIComponent('Picture: ' + en.title)}`
  + `&mod=${encodeURIComponent(`${en.title} (${(en.shop[0] || {}).repo || ''}, ${path})`)}`;

function trace(en) {
  const svg = document.createElementNS(SVG, 'svg');
  svg.setAttribute('viewBox', '0 0 200 100');
  svg.setAttribute('aria-hidden', 'true');
  const add = (tag, a) => {
    const e = document.createElementNS(SVG, tag);
    for (const [k, v] of Object.entries(a)) e.setAttribute(k, String(v));
    svg.append(e);
    return e;
  };
  const rnd = seeded(en.id + en.device);
  const line = { fill: 'none', stroke: 'currentColor', 'stroke-width': 2.4, 'stroke-linejoin': 'round', 'stroke-linecap': 'round' };
  const faint = { stroke: 'currentColor', 'stroke-opacity': 0.4, 'stroke-width': 1.5, 'stroke-dasharray': '3 5' };
  const dot = (cx, cy, r) => add('circle', { cx, cy, r, fill: 'currentColor' });
  const pt = (cx, cy, r, deg) => [cx + r * Math.cos(deg * Math.PI / 180), cy + r * Math.sin(deg * Math.PI / 180)];
  const pts = [];
  const m = motifOf(en);
  if (m && drawMotif(m.motif, en, { add, rnd, line, faint, dot, pt })) return svg;
  if (en.category === 'Sampling') {                // a hit that decays, cut into slices
    for (let x = 0; x <= 200; x += 2) {
      const t = x / 200, env = Math.min(1, t * 14) * Math.exp(-3.2 * t);
      pts.push(`${x},${64 - 30 * env * Math.sin(x * 0.8 + 6 * rnd()) * (0.75 + 0.25 * rnd())}`);
    }
    for (const t of [0.2, 0.4, 0.62, 0.82]) add('line', { ...faint, x1: t * 200, y1: 34, x2: t * 200, y2: 94 });
    add('polyline', { ...line, points: pts.join(' ') });
  } else if (en.category === 'Performance') {      // a load that settles under a ceiling
    let y = 88;
    for (let x = 0; x <= 200; x += 8) {
      y = Math.max(42, Math.min(90, y + (rnd() - 0.62) * 13));
      pts.push(`${x},${y}`);
    }
    add('line', { ...faint, x1: 0, y1: 36, x2: 200, y2: 36 });
    add('polyline', { ...line, points: pts.join(' ') });
  } else if (en.category === 'Framework') {        // a bus with taps
    add('line', { ...line, x1: 0, y1: 70, x2: 200, y2: 70 });
    for (let i = 0; i < 5; i++) {
      const x = 16 + i * 38 + 8 * rnd(), up = i % 2 ? -1 : 1;
      add('polyline', { ...line, points: `${x},70 ${x},${70 - up * 20} ${x + 14},${70 - up * 20}` });
      add('circle', { cx: x + 14, cy: 70 - up * 20, r: 3.5, fill: 'currentColor' });
    }
  } else {                                         // a pulse train
    let x = 0, hi = false;
    pts.push('0,88');
    while (x < 200) {
      x += 10 + 24 * rnd();
      pts.push(`${x},${hi ? 50 : 88}`, `${x},${hi ? 88 : 50}`);
      hi = !hi;
    }
    add('polyline', { ...line, points: pts.join(' ') });
  }
  return svg;
}

// The motifs, in the cover's 200 x 100 box below its name (y 34..96). Each is
// varied by the mod's own generator, so two mods with one motif differ.
function drawMotif(motif, en, { add, rnd, line, faint, dot, pt }) {
  const poly = (pts, extra = {}) => add('polyline', { ...line, ...extra, points: pts.map(p => p.join(',')).join(' ') });
  const arc = (cx, cy, r, a0, a1, extra = {}) => {
    const [x0, y0] = pt(cx, cy, r, a0), [x1, y1] = pt(cx, cy, r, a1);
    add('path', { ...line, ...extra, d: `M${x0},${y0} A${r},${r} 0 ${a1 - a0 > 180 ? 1 : 0} 1 ${x1},${y1}` });
  };
  const arrowHead = (x, y, deg, s = 7) => poly([pt(x, y, s, deg + 150), [x, y], pt(x, y, s, deg - 150)]);
  switch (motif) {
  case 'needle': {                                 // a tuner: a scale, its ticks, the needle
    const cx = 100, cy = 98, r = 58;
    arc(cx, cy, r, 205, 335);
    for (let a = 210; a <= 330; a += 10) {
      const [x0, y0] = pt(cx, cy, r - (a % 30 === 0 ? 10 : 6), a), [x1, y1] = pt(cx, cy, r, a);
      add('line', { ...line, 'stroke-width': a === 270 ? 2.4 : 1.4, x1: x0, y1: y0, x2: x1, y2: y1 });
    }
    const [nx, ny] = pt(cx, cy, r - 4, 270 + (rnd() - 0.5) * 40);
    add('line', { ...line, x1: cx, y1: cy, x2: nx, y2: ny });
    dot(cx, cy - 2, 4);
    return true;
  }
  case 'metal': {                                  // a struck metal's spectrum: its partials miss the harmonics (ticks)
    const u = 17 + 3 * rnd(), x0 = 10 + 4 * rnd(), pts = [];
    const peaks = [1, 2.76, 5.4, 8.93].map((r, i) => [x0 + r * u, (54 - 11 * i) * (0.8 + 0.2 * rnd())]);
    for (let k = 1; x0 + k * u <= 196; k++) add('line', { ...faint, 'stroke-dasharray': 'none', x1: x0 + k * u, y1: 94, x2: x0 + k * u, y2: 99 });
    for (let x = 4; x <= 196; x += 0.5) {
      pts.push([x, 92 - peaks.reduce((s, [px, h]) => s + h / (1 + ((x - px) / 1.8) ** 2), 0)]);
    }
    poly(pts);
    return true;
  }
  case 'fm': {                                     // a carrier bent by its modulator
    const f = 3 + 2 * rnd(), mod = 1 + rnd(), idx = 1.5 + 2 * rnd(), pts = [];
    for (let x = 0; x <= 200; x += 2) {
      const t = x / 200;
      pts.push([x, 66 - 24 * Math.sin(2 * Math.PI * f * t + idx * Math.sin(2 * Math.PI * mod * f * t))]);
    }
    poly(pts);
    return true;
  }
  case 'steps': {                                  // a pitch line snapped to a scale's degrees
    const ph = 6 * rnd(), smooth = [], snapped = [];
    for (let x = 0; x <= 200; x += 2) smooth.push([x, 65 - 26 * Math.sin(x / 32 + ph)]);
    add('polyline', { ...faint, fill: 'none', points: smooth.map(p => p.join(',')).join(' ') });
    for (let x = 0; x <= 200; x += 14) {
      const y = 65 + 9 * Math.round(-26 * Math.sin((x + 7) / 32 + ph) / 9);
      snapped.push([x, y], [Math.min(200, x + 14), y]);
    }
    poly(snapped);
    return true;
  }
  case 'table': {                                  // a pitch table as its editor draws it: an
    // arpeggio's steps around the zero line, and a strum whose ADD steps are hollow
    const zero = 66, k = Math.floor(8 * rnd()), s = 1 + Math.floor(6 * rnd());
    const arp = [0, 12, 7, 3, -5, 0, 5, 9];
    const chord = [[0, 4, 7, 12], [0, 3, 7, 10], [0, 7, 12, 16]][Math.floor(3 * rnd())];
    add('line', { ...faint, x1: 0, y1: zero, x2: 200, y2: zero });
    for (let i = 0; i < 12; i++) {
      const x = 6 + i * 16, j = i - s, adds = j > 0 && j < 4;
      const h = 2 * Math.max(-13, Math.min(13, j >= 0 && j < 4 ? chord[j] : arp[(i + k) % 8]));
      const y = h ? Math.min(zero, zero - h) : zero - 1, height = Math.max(2, Math.abs(h));
      if (adds) add('rect', { ...line, 'stroke-width': 1.8, x: x + 0.9, y, width: 7.2, height });
      else add('rect', { x, y, width: 9, height, fill: 'currentColor' });
    }
    return true;
  }
  case 'record': {                                 // a turntable: the record, its grooves, the arm
    const cx = 74 + 10 * rnd(), cy = 66;
    add('circle', { ...line, cx, cy, r: 30 });
    for (const r of [24, 18]) add('circle', { ...faint, fill: 'none', cx, cy, r });
    dot(cx, cy, 3.5);
    const px = 160, py = 36;
    dot(px, py, 4);
    poly([[px, py], [px - 6, py + 34], [cx + 16, cy + 6]]);
    arc(cx, cy, 38, 300 + 20 * rnd(), 350 + 20 * rnd());
    return true;
  }
  case 'jump': {                                   // steps, and a jump from one to a later one
    const n = 8, w = 16, gap = 6, x0 = 100 - (n * w + (n - 1) * gap) / 2, y = 74;
    const from = 1 + Math.floor(rnd() * 3), to = from + 3 + Math.floor(rnd() * 2);
    for (let i = 0; i < n; i++) {
      add('rect', { ...line, 'stroke-width': 1.6, x: x0 + i * (w + gap), y, width: w, height: 14, rx: 2,
        fill: i === from || i === to ? 'currentColor' : 'none', 'fill-opacity': 0.35 });
    }
    const xa = x0 + from * (w + gap) + w / 2, xb = x0 + to * (w + gap) + w / 2;
    add('path', { ...line, d: `M${xa},${y - 4} Q${(xa + xb) / 2},${y - 50} ${xb},${y - 6}` });
    arrowHead(xb, y - 6, 70);
    return true;
  }
  case 'loop': {                                   // a recording that comes round again
    const cx = 100, cy = 64, r = 26, a0 = 20 + 60 * rnd();
    arc(cx, cy, r, a0, a0 + 300);
    const [hx, hy] = pt(cx, cy, r, a0 + 300);
    arrowHead(hx, hy, a0 + 300 + 90);
    dot(cx, cy, 7);
    const pts = [];
    for (let x = 0; x <= 200; x += 4) if (x < 62 || x > 138) pts.push([x, 64 - 10 * Math.sin(x / 6 + 5 * rnd())]);
    poly(pts.filter(p => p[0] < 62), { 'stroke-width': 1.6 });
    poly(pts.filter(p => p[0] > 138), { 'stroke-width': 1.6 });
    return true;
  }
  case 'seek': {                                   // a playhead that seeks back instead of restarting
    const pts = [];
    for (let x = 0; x <= 200; x += 2) pts.push([x, 68 - 18 * Math.sin(x / 9) * (0.6 + 0.4 * Math.sin(x / 41 + 3 * rnd()))]);
    poly(pts, { 'stroke-width': 1.8 });
    const xh = 110 + 50 * rnd();
    add('line', { ...line, x1: xh, y1: 36, x2: xh, y2: 96 });
    add('path', { ...line, d: `M${xh - 4},40 Q${xh - 30},30 ${xh - 52},40` });
    arrowHead(xh - 52, 40, 200);
    return true;
  }
  case 'crush': {                                  // a wave, sampled and held
    const hold = 8 + Math.floor(6 * rnd()), pts = [];
    for (let x = 0; x <= 200; x += hold) {
      const y = 66 + 10 * Math.round(-2.6 * Math.sin(x / 18));
      pts.push([x, y], [x + hold, y]);
    }
    poly(pts);
    return true;
  }
  case 'fader': {                                  // the crossfader, and its two scenes
    add('line', { ...line, 'stroke-width': 3, x1: 36, y1: 74, x2: 164, y2: 74 });
    for (const [x, s] of [[24, 'A'], [176, 'B']]) {
      add('circle', { ...line, 'stroke-width': 1.8, cx: x, cy: 74, r: 9 });
      add('text', { x, y: 78, 'text-anchor': 'middle', 'font-size': 11, 'font-weight': 700, fill: 'currentColor' }).textContent = s;
    }
    const fx = 60 + 80 * rnd();
    add('rect', { x: fx - 7, y: 62, width: 14, height: 24, rx: 3, fill: 'currentColor' });
    if (/midi/.test(en.id || '')) {                // driven over MIDI: a small socket above
      add('circle', { ...line, 'stroke-width': 1.8, cx: 100, cy: 44, r: 10 });
      for (const a of [180, 225, 270, 315, 0]) { const [x, y] = pt(100, 44, 5.5, a); dot(x, y, 1.4); }
    } else if (/p2/.test(en.id || '')) {           // page 2: a second row of the same
      add('line', { ...line, 'stroke-width': 2, 'stroke-opacity': 0.6, x1: 36, y1: 44, x2: 164, y2: 44 });
      add('rect', { x: 200 - fx - 6, y: 36, width: 12, height: 16, rx: 3, fill: 'currentColor', 'fill-opacity': 0.6 });
    } else {
      add('path', { ...faint, fill: 'none', d: `M36,50 C${fx},${36} ${fx},${60} 164,44` });
    }
    return true;
  }
  case 'knobs': {                                  // a row of knobs, each at its value
    for (let i = 0; i < 4; i++) {
      const cx = 34 + i * 44, cy = 66, a = 135 + 270 * rnd();
      arc(cx, cy, 15, 135, 405, { 'stroke-width': 1.4, 'stroke-opacity': 0.5 });
      add('circle', { ...line, cx, cy, r: 10 });
      const [x, y] = pt(cx, cy, 10, a);
      add('line', { ...line, x1: cx, y1: cy, x2: x, y2: y });
    }
    if (/feedback/.test(en.id || '')) {            // the values going back out
      add('path', { ...line, 'stroke-width': 1.8, d: 'M166,44 Q100,22 36,42' });
      arrowHead(36, 42, 170, 6);
    }
    return true;
  }
  case 'meters': {                                 // its channels as meters; with an input, both ways
    const [out, inn] = channelsOf(en.id || '');
    const right = inn ? 140 : 196, w = Math.min(22, (right - 8) / out), bw = Math.max(2, Math.min(14, w * 0.64));
    const x0 = 8 + ((right - 8) - out * w) / 2;     // a few channels sit centred, at a meter's width
    for (let i = 0; i < out; i++) {
      const h = 12 + 38 * rnd(), x = x0 + i * w + (w - bw) / 2;
      add('rect', { x, y: 94 - h, width: bw, height: h, rx: 1, fill: 'currentColor', 'fill-opacity': 0.85 });
    }
    if (inn) {
      poly([[146, 50], [160, 50]]); arrowHead(146, 50, 180, 6);
      poly([[146, 70], [160, 70]]); arrowHead(160, 70, 0, 6);
      const wi = 30 / inn;
      for (let i = 0; i < inn; i++) {
        const h = 14 + 30 * rnd();
        add('rect', { ...line, 'stroke-width': 1.4, x: 166 + i * wi + 1, y: 94 - h, width: wi - 3, height: h, rx: 1 });
      }
    }
    return true;
  }
  case 'grid': {                                   // a crossbar: lines, and the points that connect
    for (let i = 0; i < 4; i++) {
      add('line', { ...line, 'stroke-width': 1.4, x1: 40, y1: 44 + i * 15, x2: 160, y2: 44 + i * 15 });
      add('line', { ...line, 'stroke-width': 1.4, x1: 55 + i * 30, y1: 36, x2: 55 + i * 30, y2: 96 });
    }
    for (let i = 0; i < 4; i++) dot(55 + Math.floor(rnd() * 4) * 30, 44 + i * 15, 4.5);
    return true;
  }
  case 'usb': {                                    // the USB trident
    const y = 66;
    dot(40, y, 7);
    poly([[40, y], [158, y]]);
    poly([[150, y - 8], [164, y], [150, y + 8], [150, y - 8]], { fill: 'currentColor' });
    poly([[70, y], [86, y - 22], [110, y - 22]]);
    add('circle', { ...line, cx: 116, cy: y - 22, r: 6 });
    poly([[88, y], [104, y + 20], [124, y + 20]]);
    add('rect', { x: 124, y: y + 15, width: 11, height: 11, fill: 'currentColor' });
    return true;
  }
  case 'osc': {                                    // a voice's waveforms, two periods each: sine, saw, pulse
    const p = 200 / 6, amp = 20 + 6 * rnd(), duty = 0.3 + 0.3 * rnd(), pts = [];
    for (let x = 0; x <= 200; x++) {
      const shape = Math.min(2, Math.floor(x / (2 * p))), t = (x % p) / p;
      pts.push([x, 66 - amp * (shape === 0 ? Math.sin(2 * Math.PI * t) : shape === 1 ? 1 - 2 * t : t < duty ? 1 : -1)]);
    }
    poly(pts);
    return true;
  }
  case 'chord': {                                  // chords in a piano roll: stacked notes on each trig
    const chords = [[0, 4, 7], [0, 3, 7, 10], [0, 5, 9], [0, 4, 7, 11]];
    for (let i = 0; i < 4; i++) {
      const c = chords[Math.floor(rnd() * chords.length)], root = Math.floor(rnd() * 4), x = 8 + i * 48;
      for (const n of c) add('rect', { x, y: 92 - 4 * (root + n), width: 28 + 8 * rnd(), height: 4, rx: 1, fill: 'currentColor' });
    }
    return true;
  }
  case 'eq': {                                     // a 4-band EQ's response, a handle on each band
    const zero = 66, bands = [0.12, 0.36, 0.62, 0.88].map(f => [f * 200 + 10 * (rnd() - 0.5), 44 * (rnd() - 0.45), 14 + 16 * rnd()]);
    const gain = x => Math.max(-28, Math.min(28, bands.reduce((s, [c, h, w]) => s + h * Math.exp(-(((x - c) / w) ** 2)), 0)));
    add('line', { ...faint, x1: 0, y1: zero, x2: 200, y2: zero });
    const pts = [];
    for (let x = 0; x <= 200; x += 2) pts.push([x, zero - gain(x)]);
    poly(pts);
    for (const [c] of bands) dot(c, zero - gain(c), 3.5);
    return true;
  }
  case 'scope': {                                  // a scope's graticule, and the live wave across it
    for (let x = 25; x < 200; x += 50) add('line', { ...faint, x1: x, y1: 36, x2: x, y2: 96 });
    add('line', { ...faint, x1: 0, y1: 66, x2: 200, y2: 66 });
    const f = 2 + 2 * rnd(), ph = 6 * rnd(), pts = [];
    for (let x = 0; x <= 200; x += 2) {
      const a = 2 * Math.PI * f * x / 200;
      pts.push([x, 66 - 19 * Math.sin(a) - 7 * Math.sin(3 * a + ph)]);
    }
    poly(pts);
    return true;
  }
  case 'din': {                                    // a MIDI DIN socket
    const cx = 100, cy = 66;
    add('circle', { ...line, cx, cy, r: 27 });
    for (const a of [180, 225, 270, 315, 0]) { const [x, y] = pt(cx, cy, 15, a); dot(x, y, 3.2); }
    add('rect', { x: cx - 5, y: cy + 21, width: 10, height: 7, fill: 'currentColor' });
    return true;
  }
  }
  return false;
}

// ---- the first visit: the three steps; then, with a stock file in, what's next ----

// where Elektron publishes each device's stock OS (docs/INSTALL.md, "The stock OS file")
const DOWNLOADS = {
  'digitakt-mk1': { label: 'Digitakt', url: 'https://www.elektron.se/support-downloads/digitakt' },
  'digitakt-mk2': { label: 'Digitakt II', url: 'https://www.elektron.se/support-downloads/digitakt-ii' },
  'digitone-mk1': { label: 'Digitone and Digitone Keys', url: 'https://www.elektron.se/support-downloads/digitone' },
  'digitone-mk2': { label: 'Digitone II', url: 'https://www.elektron.se/support-downloads/digitone-ii' },
  octatrack: { label: 'Octatrack (MKI and MKII use the same file)', url: 'https://www.elektron.se/support-downloads/octatrack-mkii' },
};

function renderStart(all) {    // all: the Mod Shop's entries, not the sections' (a splash is on its own page)
  const s = st.stock, sd = dev();
  $('lib-head').hidden = !sd;
  $('list-title').hidden = !!sd;
  if (sd) renderNext();
}

function renderNext() {
  const sd = dev();
  const n = [...st.enabled].map(desc).filter(d => d && !d.builtin).length;
  const p = cur();
  $('lib-eyebrow').textContent = `${p ? p.name + ' · ' : ''}${sd.name} · OS ${st.stock.os}`;
  const sep = () => el('span', { class: 'next-sep', 'aria-hidden': 'true' }, '→');
  $('next').replaceChildren(
    el('span', { class: 'next-step done' }, `✓ Stock OS ${st.stock.os}`), sep(),
    n ? el('span', { class: 'next-step done' }, `✓ ${n} mod${n === 1 ? '' : 's'} in your build`)
      : el('span', { class: 'next-step now' }, 'Now: + Add the mods you want, below'), sep(),
    n ? el('a', { class: 'btn primary', href: '#build' }, 'Build your firmware →')
      : el('span', { class: 'next-step' }, 'Then: build'),
    // with TELOS in the build: which button does what
    [...st.enabled].map(desc).some(isTelos)
      ? el('p', { class: 'next-note' }, 'TELOS is in this build. Flash it once; after that, ', el('strong', {}, 'Send'),
        ' puts a TELOS-ready mod on your unit with no new firmware (', el('a', { href: '#telos' }, 'TELOS mods'),
        '). ', el('strong', {}, '+ Add'), ' builds a mod into the firmware itself.') : '');
}

// ---- the library: the kinds in the sidebar, device chips, a shelf per kind ----

const KIND_HUE = { Sampling: 196, Performance: 268, Framework: 24, 'Whole build': 140, Synthesis: 232,
  Sequencer: 176, Sound: 290, Utility: 48, Machines: 68,
  // octabam's kinds (elekloader.sdk.octabam takes its CATEGORY_TITLE)
  'Parts, Kits and scenes': 104, 'MIDI and USB': 312, Fixes: 350 };

// ---- the filter field: the search, with the device and the kind as chips in it ----
let facets = { devices: [], kinds: [] };
let secDevices = [];                               // a section's page offers its own devices
let popAt = -1;                                    // the highlighted suggestion, -1 for none

function kindDot(hue) {
  const d = el('span', { class: 'kdot' + (hue == null ? ' own' : ''), 'aria-hidden': 'true' });
  if (hue != null) d.style.setProperty('--h', String(hue));
  return d;
}

// the chips in the field: the device and the kind picked, each with its ×
function filterChips() {
  const chip = (what, value, off) => el('span', { class: 'fchip' }, el('b', {}, what), value,
    el('button', { type: 'button', 'aria-label': `Remove the ${what} filter, ${value}`,
      onclick: e => { e.stopPropagation(); off(); $('search').focus(); } }, '\u00d7'));
  const d = pickable().find(x => x.key === lib.device);
  const chips = [];
  if (lib.device) chips.push(chip('device', d ? d.name : lib.device, () => setFilter('device', null)));
  if (lib.type && view() !== 'section') {
    chips.push(chip('category', lib.type === OWN ? 'Your files' : lib.type, () => setFilter('type', null)));
  }
  $('filter-chips').replaceChildren(...chips);
  $('search').placeholder = chips.length ? 'Filter more' : 'Filter mods by name, device or category';
}

// what the list under the field offers for the words typed so far
function filterOptions() {
  const q = $('search').value.trim().toLowerCase();
  const hit = s => !q || s.toLowerCase().includes(q);
  const devs = (view() === 'section' ? secDevices : facets.devices).filter(d => d.key !== lib.device && hit(d.name));
  const kinds = view() === 'section' ? [] : facets.kinds.filter(k => k.k !== lib.type && hit(k.label));
  return [...devs.map(d => ({ group: 'Devices', label: d.name, n: d.n, pick: () => setFilter('device', d.key) })),
    ...kinds.map(k => ({ group: 'Categories', label: k.label, n: k.n, hue: k.hue, dot: true, pick: () => setFilter('type', k.k) }))];
}

function renderPop(open) {
  const pop = $('filter-pop'), input = $('search');
  const opts = open ? filterOptions() : [];
  popAt = Math.min(popAt, opts.length - 1);
  pop.hidden = !opts.length;
  input.setAttribute('aria-expanded', String(!!opts.length));
  input.removeAttribute('aria-activedescendant');
  let group = '';
  pop.replaceChildren(...opts.flatMap((o, i) => {
    const head = o.group !== group ? [el('li', { class: 'grp', role: 'presentation' }, o.group)] : [];
    group = o.group;
    const li = el('li', { id: 'fopt-' + i, class: 'opt' + (i === popAt ? ' active' : ''), role: 'option',
      'aria-selected': String(i === popAt), onmousedown: e => e.preventDefault(), onclick: () => chooseFilter(o) },
    o.dot ? kindDot(o.hue) : '', o.label, el('span', { class: 'n' }, String(o.n)));
    if (i === popAt) {
      input.setAttribute('aria-activedescendant', li.id);
      requestAnimationFrame(() => li.scrollIntoView({ block: 'nearest' }));
    }
    return [...head, li];
  }));
  pop.opts = opts;
}

function chooseFilter(o) {
  $('search').value = '';
  lib.query = '';
  popAt = -1;
  o.pick();
  renderPop(true);
}

function wireFilter() {
  const input = $('search');
  input.addEventListener('focus', () => renderPop(true));
  input.addEventListener('blur', () => { popAt = -1; renderPop(false); });
  input.addEventListener('keydown', e => {
    const opts = $('filter-pop').opts || [];
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      popAt = e.key === 'ArrowDown' ? Math.min(popAt + 1, opts.length - 1) : Math.max(popAt - 1, -1);
      renderPop(true);
    } else if (e.key === 'Enter' && popAt >= 0 && opts[popAt]) {
      e.preventDefault();
      chooseFilter(opts[popAt]);
    } else if (e.key === 'Escape' && !$('filter-pop').hidden) {
      e.preventDefault();
      popAt = -1;
      renderPop(false);
    } else if (e.key === 'Backspace' && !input.value && (lib.type || lib.device)) {
      // the last chip goes, as in any field of tags
      setFilter(lib.type && view() !== 'section' ? 'type' : 'device', null);
      renderPop(true);
    }
  });
  // a click on the field's padding or its chips' gaps types into it
  $('filter').addEventListener('mousedown', e => {
    if (e.target === $('filter') || e.target === $('filter-chips')) { e.preventDefault(); input.focus(); }
  });
}

function renderLibrary() {
  const every = libEntries();
  const all = every.filter(en => !en.section);     // the Mod Shop's shelves: the sections have pages of their own
  const sd = dev();
  const devs = pickable();
  renderStart(all);
  renderSections(every);
  const forDev = lib.device ? all.filter(en => en.device === lib.device) : all;
  const kinds = [...new Set(all.filter(en => !en.own).map(en => en.category).filter(Boolean))];
  const ownN = forDev.filter(en => en.own).length;
  // the opt-in groups: a chip each, which brings its mods onto the shelves (and its count of mods)
  $('opt-groups').replaceChildren(...shop.optional.map(g => {
    const on = !!(S.include || {})[g.id];
    const n = new Set(shop.all.filter(it => optGroup(it) === g).map(it => it.id || it.file)).size;
    return el('button', { type: 'button', class: 'chip opt' + (on ? ' on' : ''), 'aria-pressed': String(on), title: g.blurb,
      onclick: () => {
        S.include = Object.assign({}, S.include, { [g.id]: !on });
        saveSettings();
        applyOptional();
        renderMods();
        renderLibrary();
      } }, on ? '✓ ' + g.label : '+ ' + g.label, el('span', { class: 'n' }, String(n)));
  }));
  // the devices with mods (or the one picked): a device without any would only be an empty list
  const withMods = devs.filter(d => d.key === lib.device || all.some(en => en.device === d.key));
  // what the filter field offers: each device with its count of mods (yours marked), and the kinds, the biggest first
  const kindN = k => forDev.filter(en => !en.own && en.category === k).length;
  facets = {
    devices: withMods.map(d => ({ key: d.key, name: d.name + (sd && sd.key === d.key ? ' (yours)' : ''),
      n: all.filter(en => en.device === d.key).length })),
    kinds: [...kinds.filter(k => kindN(k)).sort((a, b) => kindN(b) - kindN(a) || a.localeCompare(b))
      .map(k => ({ k, label: k, n: kindN(k), hue: KIND_HUE[k] ?? 330 })),
    ...ownN ? [{ k: OWN, label: 'Your files', n: ownN, hue: null }] : []] };
  filterChips();
  $('f-sort').value = lib.sort;
  const chosen = devs.find(d => d.key === lib.device);
  $('device-note').textContent = !chosen
    ? (sd ? `Every device's mods. Your stock file is for the ${sd.name}.`
      : 'Every device\'s mods. Pick your device in the filter to see the ones that fit it.')
    : sd && sd.key === chosen.key ? `For your ${sd.name}, OS ${st.stock.os}: what you add for that OS is ticked for your build.`
      : sd ? `Your stock file is for the ${sd.name}, so mods for the ${chosen.name} can't go into this build.`
        : `Mods for the ${chosen.name}. To build, you need its stock OS ${chosen.os} file.`;
  $('device-note').className = 'device-note' + (chosen && sd && sd.key !== chosen.key ? ' warn' : '');
  const list = sorted(filtered(all));
  const shelves = new Map();                       // in the order the kinds first appear; your files last
  for (const en of list) {
    const k = en.own ? 'Your files' : en.category || 'Other';
    if (!shelves.has(k)) shelves.set(k, []);
    shelves.get(k).push(en);
  }
  const own = shelves.get('Your files');
  if (own) { shelves.delete('Your files'); shelves.set('Your files', own); }
  $('lib-cards').replaceChildren(...[...shelves].map(([name, ens]) => el('section', { class: 'shelf' },
    el('h2', {}, name, el('span', { class: 'n' }, String(ens.length))), el('div', { class: 'cards' }, ...ens.map(card)))));
  // each section, as one row that opens its page; with a search, what matches there
  $('lib-sections').replaceChildren(...shop.sections.map(x => {
    const q = lib.query.trim().toLowerCase();
    const ens = every.filter(en => en.section === x.id && (!lib.device || en.device === lib.device)
      && (!q || [en.title, en.id, en.summary, en.category, en.author].join(' ').toLowerCase().includes(q)));
    if (!ens.length) return '';
    return sectionPromo(x, ens, !!lib.query.trim());
  }));
  if (!list.length && !$('lib-sections').childElementCount) {
    $('lib-cards').append(el('p', { class: 'empty' }, lib.query.trim() ? 'No mod matches that.'
      : `No mods ${chosen ? 'for the ' + chosen.name + ' ' : ''}here yet. Add your own with + Add your own .elemod.`));
  }
  renderNeed();
  renderHome(every);
}

// ---- the front page (#home, and the shop's address alone): a tile per device, which opens its mods ----

// The devices' pictures (web/devices/<art>-poster.webp and the rest; line drawings of our own models, see
// docs/WEB.md, "The front page"), each device's colour, and what it is. `soon`: a device elekloader has no profile for.
const DEVICE_TILES = [
  { key: 'digitakt-mk1', art: 'digitakt', name: 'Digitakt', blurb: '8 voice drum computer & sampler', colour: '#f2c230' },
  { key: 'digitone-mk1', art: 'digitone', name: 'Digitone', blurb: 'Polyphonic digital synthesizer', colour: '#2fb5a8' },
  { key: 'octatrack', art: 'octatrack', name: 'Octatrack', blurb: '8 track performance sampler', colour: '#dc143c' },
  { key: 'analog-rytm-mk2', art: 'rytm', name: 'Analog Rytm MKII', blurb: '8 voice analog drum computer & sampler' },
  { key: 'analog-four-mk2', art: 'analog-four', name: 'Analog Four MKII', blurb: '4 voice analog synthesizer' },
  { key: 'digitakt-mk2', art: 'digitakt2', name: 'Digitakt II', blurb: '16 track drum computer & stereo sampler', colour: '#f2c230' },
  { key: 'digitone-mk2', art: 'digitone2', name: 'Digitone II', blurb: '16 track polyphonic digital synthesizer', colour: '#2fb5a8' },
  { key: 'model-samples', art: 'model-samples', name: 'Model:Samples', blurb: '6 track sample based groovebox', colour: '#e8501e' },
  { key: 'model-cycles', art: 'model-cycles', name: 'Model:Cycles', blurb: '6 track FM based groovebox', colour: '#3f86c9' },
  { art: 'syntakt', name: 'Syntakt', blurb: '12 track drum computer & synthesizer', colour: '#ff7a2a', soon: true },
  { art: 'analog-heat', name: 'Analog Heat', blurb: 'Dynamic sound processor', colour: '#ff5a36', soon: true },
];
let homeTiles = null;                              // the tiles, built once: [{ t, meta }]

// to the Mod Shop with this device in the filter (null: every device's mods)
function browseDevice(key) {
  Object.assign(lib, { device: key, type: null, query: '' });
  Object.assign(S, { libDevice: key, libType: null });
  saveSettings();
  $('search').value = '';
  location.hash = '#library';
}

function renderHome(every) {
  if (BUILDER) return;
  if (!homeTiles) {
    homeTiles = DEVICE_TILES.map(t => {
      const meta = el('p', { class: 'meta' }, t.soon ? 'Not supported yet. Want to help add it?' : '\u00a0');
      const thumb = el('div', { class: 'device-thumb', 'aria-hidden': 'true' });
      thumb.dataset.art = t.art;
      const a = el('a', { class: 'device-tile' + (t.soon ? ' soon' : ''), href: t.soon ? '#contribute' : '#library',
        onclick: t.soon ? null : e => { e.preventDefault(); browseDevice(t.key); } },
      // the picture, and over it the mouse's light on its border (style.css; outside the picture's mask, so it can glow)
      el('div', { class: 'device-pic' }, thumb, el('div', { class: 'device-glint', 'aria-hidden': 'true' }, el('i'))),
      el('h3', {}, t.name), el('p', { class: 'blurb' }, t.blurb), meta);
      if (t.colour) a.style.setProperty('--dev', t.colour);
      return { t, meta, a };
    });
    $('home-devices').replaceChildren(...homeTiles.map(x => x.a));
    $('home-all').addEventListener('click', e => { e.preventDefault(); browseDevice(null); });
    deviceThumbs(homeTiles.map(x => x.a.firstChild.firstChild));
  }
  const sd = dev();
  for (const { t, meta, a } of homeTiles) {
    if (t.soon) continue;
    const n = every.filter(en => !en.own && en.device === t.key).length;
    const yours = !!sd && sd.key === t.key;
    a.classList.toggle('yours', yours);
    meta.textContent = (shop.all.length ? (n ? `${n} mod${n === 1 ? '' : 's'}` : 'No mods yet') : '\u00a0')
      + (yours ? ` · yours, OS ${st.stock.os}` : '');
  }
}

// The tiles' pictures float: each drifts a pixel or two on its own, and the mouse moving past pushes it gently the
// way it goes; a spring brings it back. A picture is one drawing used as a mask (the ink is the text colour), with
// the device's coloured parts as a second mask over it. <art>-turn.webp holds COLS x ROWS views of the device, so a
// picture that has drifted aside also shows the view from a little to that side: a slight sway in depth, with a few
// degrees of tilt between two views. The mouse's light glints in the device's colour on the device's border only
// (<art>-edge-*.webp: the outline without the panel's lines; style.css, --lx/--ly), with a soft glow around it.
// Everything is set on the picture's box (.device-pic), which holds the drawing and the light. The sheets are fetched for
// the tiles on screen once the mouse first moves.
// Without a mouse, or when the visitor asked for less motion, the still picture stays (?motion in the address
// moves it anyway, for trying it where the browser asks for less).
function deviceThumbs(thumbs) {
  const COLS = 9, ROWS = 5;
  const MAX = 9, TURN = 0.5;                       // px a picture drifts at most; the part of the sheet's views it uses
  const K = 38, C = 4.6, PUSH = 0.2, NEAR = 230;   // the spring, its damping, the mouse's push and how far it reaches
  const url = (t, part) => `url("${site(`devices/${t.dataset.art}-${part}.webp`)}")`;
  for (const t of thumbs) {
    t.parentNode.style.setProperty('--poster', url(t, 'poster'));
    t.parentNode.style.setProperty('--accent-poster', url(t, 'accent-poster'));
    t.parentNode.style.setProperty('--edge-poster', url(t, 'edge-poster'));
  }
  if (!matchMedia('(hover: hover) and (pointer: fine)').matches
      || (matchMedia('(prefers-reduced-motion: reduce)').matches && !new URLSearchParams(location.search).has('motion'))) return;
  $('home-devices').classList.add('moving');
  thumbs.forEach((t, i) => Object.assign(t, { x: 0, y: 0, vx: 0, vy: 0, phase: i * 1.7, col: COLS >> 1, row: ROWS >> 1 }));
  const visible = new Set();                       // only pictures on screen are fetched and moved
  let mx = 0, my = 0, moved = false, stale = true, lit = false, running = false, last = 0;
  const load = t => {
    if (t.asked) return;
    t.asked = true;
    // decoded first, so the still picture stays until the sheets can be drawn
    Promise.all(['turn', 'accent-turn', 'edge-turn'].map(part => {
      const img = new Image();
      img.src = site(`devices/${t.dataset.art}-${part}.webp`).href;
      return img.decode();
    })).then(() => {
      t.parentNode.style.setProperty('--sheet', url(t, 'turn'));
      t.parentNode.style.setProperty('--accent-sheet', url(t, 'accent-turn'));
      t.parentNode.style.setProperty('--edge-sheet', url(t, 'edge-turn'));
      t.parentNode.classList.add('turning');
      t.shown = '';
    }, () => {});
  };
  function tick(now) {
    if (!visible.size) { running = false; return; }
    requestAnimationFrame(tick);
    const dt = Math.min(0.05, (now - last) / 1000 || 0), s = now / 1000;
    last = now;
    if (stale) {                                   // where each picture rests; read again only after a scroll or a resize
      for (const t of visible) {
        const r = t.getBoundingClientRect();
        Object.assign(t, { x0: r.left - t.x, y0: r.top - t.y, w: r.width, h: r.height });
      }
      stale = false;
      lit = moved;
    }
    for (const t of visible) {
      // the spring pulls toward a point that wanders slowly: the drift of something afloat
      t.vx += (-K * (t.x - 2.2 * Math.sin(s * 0.55 + t.phase)) - C * t.vx) * dt;
      t.vy += (-K * (t.y - 1.8 * Math.sin(s * 0.43 + t.phase * 1.3)) - C * t.vy) * dt;
      t.x = Math.max(-MAX, Math.min(MAX, t.x + t.vx * dt));
      t.y = Math.max(-MAX, Math.min(MAX, t.y + t.vy * dt));
      const nx = t.x / MAX, ny = t.y / MAX;
      const pose = `perspective(700px) translate(${t.x.toFixed(1)}px, ${t.y.toFixed(1)}px) `
        + `rotateY(${(nx * 5).toFixed(1)}deg) rotateX(${(-ny * 4).toFixed(1)}deg)`;
      if (pose !== t.pose) t.parentNode.style.transform = t.pose = pose;
      if (lit) {                                   // where the light is, from the picture's corner
        t.parentNode.style.setProperty('--lx', (mx - t.x0 - t.x).toFixed(0) + 'px');
        t.parentNode.style.setProperty('--ly', (my - t.y0 - t.y).toFixed(0) + 'px');
      }
      if (!t.parentNode.classList.contains('turning')) continue;
      // the view for where it has drifted; it changes only once well past the middle between two views
      const col = (nx * TURN + 1) / 2 * (COLS - 1), row = (ny * TURN + 1) / 2 * (ROWS - 1);
      if (Math.abs(col - t.col) > 0.62) t.col = Math.round(col);
      if (Math.abs(row - t.row) > 0.62) t.row = Math.round(row);
      const shown = t.col + ',' + t.row;
      if (shown === t.shown) continue;
      t.shown = shown;
      t.parentNode.style.setProperty('--px', t.col / (COLS - 1) * 100 + '%');
      t.parentNode.style.setProperty('--py', t.row / (ROWS - 1) * 100 + '%');
    }
    lit = false;
  }
  const run = () => { if (!running && visible.size) { running = true; last = performance.now(); requestAnimationFrame(tick); } };
  const io = new IntersectionObserver(es => {
    for (const e of es) {
      if (e.isIntersecting) { visible.add(e.target); if (moved) load(e.target); } else visible.delete(e.target);
    }
    stale = true;
    run();
  });
  thumbs.forEach(t => io.observe(t));
  addEventListener('pointermove', e => {
    if (!visible.size) return;
    const dx = moved ? e.clientX - mx : 0, dy = moved ? e.clientY - my : 0;
    mx = e.clientX; my = e.clientY;
    if (!moved) { moved = true; visible.forEach(load); }
    lit = true;
    for (const t of visible) {                     // the push: the mouse's own movement, weaker with distance
      if (t.w == null) continue;
      const ax = mx - (t.x0 + t.w / 2), ay = my - (t.y0 + t.h / 2);
      const f = PUSH * Math.exp(-(ax * ax + ay * ay) / (2 * NEAR * NEAR));
      t.vx = Math.max(-70, Math.min(70, t.vx + dx * f));
      t.vy = Math.max(-70, Math.min(70, t.vy + dy * f));
    }
  }, { passive: true });
  const shifted = () => { stale = true; };
  $('content').addEventListener('scroll', shifted, { passive: true });
  addEventListener('scroll', shifted, { passive: true });
  addEventListener('resize', shifted);
}

// ---- the shop's sections (shop/sections.json): a page each, #s/<id>, a pack (one repository) per shelf ----

const SECTION_ICON = 'M3 6.5A1.5 1.5 0 0 1 4.5 5h15A1.5 1.5 0 0 1 21 6.5v11a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5zM7 14.5 10 11l2.5 2.5L14.5 11l2.5 3.5';

// the row in the Mod Shop that opens a section: a few of its screens, its name, how many; with a search, the matches
function sectionPromo(x, ens, searching) {
  const pics = ens.map(cardPicture).filter(Boolean).slice(0, 4);
  return el('a', { class: 'section-promo', href: '#s/' + x.id },
    el('span', { class: 'promo-pics', 'aria-hidden': 'true' }, ...pics.map(p => el('span', { class: 'promo-pic' }, screen(p)))),
    el('span', { class: 'promo-text' },
      el('strong', {}, searching ? `${ens.length} match${ens.length === 1 ? '' : 'es'} in ${x.title}` : x.title),
      el('span', {}, searching ? 'Open the section to see them.'
        : `${ens.length} mod${ens.length === 1 ? '' : 's'} from ${x.packs.map(p => p.title).join(' and ')}, on a page of their own.`)),
    el('span', { class: 'promo-go', 'aria-hidden': 'true' }, '→'));
}

function renderSections(every) {
  const sid = sectionId(), on = view() === 'section';
  const forDev = en => !lib.device || en.device === lib.device;
  const count = x => every.filter(en => en.section === x.id && forDev(en)).length;
  const open = openSection();    // the section whose page, or one of whose tools, is showing
  // a section's pages: its mods, then its tools (the sidebar under its link, and a row of chips on each page)
  const pages = x => [{ href: '#s/' + x.id, title: 'Mods', n: count(x) }, ...(x.tools || [])];
  const here = p => p.href === location.hash;
  $('nav-sections').replaceChildren(...shop.sections.flatMap(x => [
    el('a', { class: 'nav-link' + (x === open ? ' on' : ''), href: '#s/' + x.id,
      'aria-current': on && sid === x.id ? 'page' : null },
    icon(SECTION_ICON), x.nav, el('span', { class: 'badge' }, String(count(x)))),
    x === open ? el('div', { class: 'side-sub' }, ...pages(x).map(p => el('a', {
      class: 'sub-link' + (here(p) ? ' on' : ''), href: p.href, 'aria-current': here(p) ? 'page' : null }, p.title)))
      : '']));
  for (const nav of document.querySelectorAll('[data-secnav]')) {
    if (!open || nav.closest('.view').hidden) { nav.replaceChildren(); continue; }
    nav.replaceChildren(...pages(open).map(p => el('a', { class: 'chip' + (here(p) ? ' on' : ''), href: p.href,
      'aria-current': here(p) ? 'page' : null }, p.title, p.n != null ? el('span', { class: 'n' }, String(p.n)) : '')));
  }
  const tool = open && (open.tools || []).find(here);   // the maker's page says which section it is in
  $('splash-eyebrow').replaceChildren(...(tool ? [el('a', { href: '#library' }, 'Mod Shop'), ' / ',
    el('a', { href: '#s/' + open.id }, open.title)] : ['No coding needed']));
  if (!on) return;
  const x = shop.sections.find(s => s.id === sid);
  if (!x) {
    $('sec-title').textContent = shop.sections.length ? 'No such section' : 'Loading…';
    $('sec-sub').textContent = '';
    $('sec-packs').replaceChildren();
    return;
  }
  document.title = x.title + ' · elekloader';
  $('sec-title').textContent = x.title;
  $('sec-sub').textContent = x.blurb;
  const mine = every.filter(en => en.section === x.id);
  const sd = dev();
  // the filter field offers this section's devices here
  secDevices = pickable().filter(d => d.key === lib.device || mine.some(en => en.device === d.key))
    .map(d => ({ key: d.key, name: d.name + (sd && sd.key === d.key ? ' (yours)' : ''), n: mine.filter(en => en.device === d.key).length }));
  const q = lib.query.trim().toLowerCase();        // the device and the search; the Mod Shop's kinds are not here
  const shown = sorted(mine.filter(en => forDev(en)
    && (!q || [en.title, en.id, en.summary, en.category, en.author].join(' ').toLowerCase().includes(q))));
  $('sec-packs').replaceChildren(...x.packs.map(p => {
    const ens = shown.filter(en => en.repo === p.repo);
    if (!ens.length) return '';
    return el('section', { class: 'shelf pack' },
      el('h2', {}, p.title, el('span', { class: 'n' }, String(ens.length)),
        el('a', { class: 'pack-src', href: 'https://github.com/' + p.repo, rel: 'noreferrer', target: '_blank' }, p.repo)),
      p.blurb ? el('p', { class: 'pack-blurb' }, p.blurb) : '',
      el('div', { class: 'cards' }, ...ens.map(card)));
  }));
  if (!shown.length) {
    $('sec-packs').append(el('p', { class: 'empty' }, lib.query.trim() ? 'Nothing here matches that.'
      : `Nothing here ${lib.device ? 'for the ' + deviceName(lib.device) + ' ' : ''}yet.`));
  }
}

// what a card's button does now, if anything
function action(en, s) {
  const sd = dev();
  if (!en.available) return null;
  if (s.inBuild) {
    return { kind: 'in', label: `Take ${en.title} out of your build (it stays in your mods)`, disabled: st.busy || !sd,
      run: () => untick(s.mine.map(d => d.path)) };
  }
  if (s.clashing.length) return { kind: 'clash', label: clashNote(s.clashing), disabled: true };
  if (s.fitting && sd && spareVersion(s.fitting)) return null;   // the build takes another version of it
  if (s.fitting && sd) {
    return { kind: 'add', label: `Add ${en.title} to your build`, disabled: st.busy,
      run: async () => { await tickWithCore(s.fitting.path); remember(); changed(); } };
  }
  if (s.toAdd.length) {
    return { kind: 'add', label: `Add ${en.title}`, disabled: !st.ready || st.busy, run: ev => shopAdd(s.toAdd, ev.currentTarget) };
  }
  return null;                                     // in your mods already, for another device or OS
}

function card(en) {
  const s = entryState(en);
  const act = action(en, s);
  const pick = s.pick || {};
  const open = () => openSheet(en);
  const pic = cardPicture(en);
  const cover = el('button', { type: 'button', class: 'cover' + (pic ? ' screen' : ''), onclick: open,
    'aria-label': `About ${en.title}` }, ...(pic ? [screen(pic)] : [trace(en), el('span', { class: 'name' }, en.title)]));
  const m = motifOf(en);
  cover.style.setProperty('--h', String(Math.round((KIND_HUE[en.category] ?? 330) + (m ? m.hue : 0)
    + (m ? 16 : 36) * seeded(en.id)() - (m ? 8 : 18))));
  const button = act
    ? el('button', { type: 'button', class: 'add' + (act.kind === 'in' ? ' in' : act.kind === 'clash' ? ' clash' : ''),
      disabled: act.disabled, title: act.label, onclick: act.run },
      act.kind === 'in' ? '✓ In build' : act.kind === 'clash' ? 'Clashes' : '+ Add')
    : el('button', { type: 'button', class: 'add have', disabled: true }, en.available ? '✓ Added' : 'Soon');
  const sites = en.shop ? pick.sites : (pick.sites || []).length;
  return el('article', { class: 'card' + (s.inBuild ? ' live' : '') + (en.available ? '' : ' unavailable')
    + (s.clashing.length ? ' clashing' : '') },
    cover,
    el('div', { class: 'card-body' },
      el('div', { class: 'card-main' },
        el('div', { class: 'card-title' },
          el('div', {},
            el('h3', {}, en.title, en.version ? el('span', { class: 'ver' }, 'v' + en.version) : ''),
            el('p', { class: 'meta' }, [deviceName(en.device), en.oses.length ? 'OS ' + en.oses.join(', ') : '']
              .filter(Boolean).join(' · '))),
          button),
        el('p', { class: 'summary' }, en.summary),
        s.otherOs ? el('p', { class: 'note' }, `Made for OS ${pick.os}; your stock file is OS ${st.stock.os}.`) : '',
        s.clashing.length ? el('p', { class: 'note' }, clashNote(s.clashing)) : '',
        !en.available && en.shop ? el('p', { class: 'note' }, unpublished(en.shop[0])) : ''),
      el('div', { class: 'card-foot' },
        el('span', {}, en.available && sites != null ? `${sites} patch sites` : ''),
        (p => p ? el('span', { class: 'pill ' + p.cls, title: p.title }, p.text) : '')(en.shop ? telosPill(en) : null),
        el('span', { class: 'links' },
          el('button', { type: 'button', class: 'linkish', onclick: open }, 'Details'),
          s.mine.length && !st.busy ? el('button', { type: 'button', class: 'linkish',
            onclick: () => removeMods(s.mine.map(d => d.path)) }, 'Remove') : '',
          (x => x.length ? el('button', { type: 'button', class: 'linkish', title: 'Send it to the TELOS store on your unit',
            'aria-label': `Send ${en.title} to TELOS`, onclick: () => (x.length === 1 ? sendToTelos(x[0], en) : open()) }, 'Send') : '')(telosSendable(en)),
          en.shop ? el('a', { href: en.available ? en.shop[0].homepage : en.shop[0].release_url, rel: 'noreferrer' }, 'Source') : ''))));
}

// Send to TELOS: the card's files the TELOS store takes (the shop's 'telos', not refused), the one for your stock
// file's OS alone once you have dropped one in; one file goes at once, several make the details sheet offer each
function telosSendable(en) {
  const ok = (en.shop || []).filter(x => x.available && x.telos && x.telos.state !== 'refused');
  const sd = dev();
  const mine = sd && sd.key === en.device ? ok.filter(x => x.os === st.stock.os) : [];
  return mine.length ? mine : ok;
}

// the file, from the site, into the TELOS view (telos.js sendShop), which sends it to the connected unit with the
// view's checks, or holds it until Connect
async function sendToTelos(x, en) {
  let file;
  try {
    const r = await fetch(site('shop/' + x.file));
    if (!r.ok) throw new Error(`${r.status} ${r.statusText}`);
    file = new File([await r.arrayBuffer()], x.file);
  } catch (e) {
    note(`${x.file} could not be read from the site: ${e.message}`);
    return;
  }
  location.hash = '#telos';
  openTelos();
  (await telosView).sendShop([file], x.device, `${en.title} ${x.version || en.version}`.trim());
}

// TELOS-ready (the shop's 'telos', elekloader.telos_ready): whether the card's files load from the TELOS store,
// a pill for the card ({cls, text, title}) or null; a mod the store refuses gets none, its sheet says why
function telosPill(en) {
  const t = en.telos || [];
  const say = x => `OS ${x.os}: ${x.note}`;
  const ready = t.filter(x => x.tag === 'TELOS-ready');
  if (ready.length) {
    return { cls: 'ok', title: t.map(say).join('\n'),
      text: ready.length === t.length ? 'TELOS-ready' : `TELOS-ready on OS ${ready.map(x => x.os).join(', ')}` };
  }
  if (t.some(x => x.state === 'needs-flashed')) return { cls: 'warn', text: 'TELOS + flash', title: t.map(say).join('\n') };
  return null;
}

// a card's details: what an installed file says about itself, or the catalog's
function openSheet(en) {
  const s = entryState(en);
  const d = s.fitting || s.mine[0];
  $('sheet-title').textContent = `${en.title} ${en.version ? 'v' + en.version : ''}`;
  let parts;
  if (d) {
    parts = detailParts(d);
  } else {
    const e = s.pick;
    const needs = (e.requires || []).map(r => (r === 'core' && e.needs_core ? `core ${e.needs_core} or newer` : r));
    parts = [
      el('p', { class: 'muted' }, [deviceName(en.device), en.oses.length && 'OS ' + en.oses.join(', '),
        en.category, en.author && 'by ' + en.author, en.license].filter(Boolean).join(' · ')),
      el('p', { class: 'desc' }, e.description || en.summary || ''),
      e.available ? el('h4', {}, 'What it changes') : '',
      e.available ? el('p', { class: 'muted' }, [`${e.sites} patch sites`, e.ram ? `${kb(e.ram)} of RAM` : '',
        needs.length ? 'needs ' + needs.join(', ') : '', e.conflicts && e.conflicts.length
          ? 'not with ' + e.conflicts.join(', ') : ''].filter(Boolean).join(' · ')) : '',
      el('h4', {}, en.shop.length > 1 ? 'Files' : 'File'),
      el('p', { class: 'muted mono' }, en.shop.filter(x => x.available)
        .map(x => `${x.file}${en.shop.length > 1 ? ` (OS ${x.os})` : ''}\nsha256 ${x.sha256}`).join('\n')
        || unpublished(e)),
    ];
  }
  // what has been checked on real hardware (the catalog's on_unit), under the description
  if (en.onUnit) {
    const i = parts.findIndex(p => p && p.classList && p.classList.contains('desc'));
    parts.splice(i < 0 ? parts.length : i + 1, 0, el('h4', {}, 'On a unit'), el('p', { class: 'muted' }, en.onUnit));
  }
  // whether it loads from the TELOS store, per OS (the shop's 'telos')
  if (en.telos && en.telos.length) {
    const sendable = telosSendable(en);
    parts.push(el('h4', {}, 'From the TELOS store'),
      ...en.telos.map(x => el('p', { class: 'muted' }, `OS ${x.os}: ${x.note}`)),
      sendable.length ? el('p', {}, ...sendable.map(x => el('button', { type: 'button', class: 'btn outline',
        onclick: () => { $('mod-sheet').close(); sendToTelos(x, en); } },
        sendable.length > 1 ? `Send the OS ${x.os} file to your TELOS unit` : 'Send to your TELOS unit'))) : '');
  }
  if (s.clashing.length) parts.unshift(el('p', { class: 'note' }, clashNote(s.clashing)));
  const pic = cardPicture(en);
  if (pic) {
    parts.push(el('p', { class: 'muted small' }, 'The picture on this card is its author\'s. ',
      el('a', { href: reportPicture(en, pic), rel: 'noreferrer', target: '_blank' }, 'Report it'),
      ' if it shouldn\'t be here.'));
  }
  // what you can do with it: the card's action, Remove, its source
  const act = action(en, s);
  const close = () => $('mod-sheet').close();
  const acts = el('div', { class: 'sheet-acts' },
    act ? el('button', { type: 'button', class: 'btn ' + (act.kind === 'in' ? 'outline' : 'primary'), disabled: act.disabled,
      onclick: ev => { close(); act.run(ev); } }, act.kind === 'in' ? 'Take it out of the build'
      : act.kind === 'clash' ? 'Clashes with your build' : 'Add') : '',
    s.mine.length && !st.busy ? el('button', { type: 'button', class: 'btn outline',
      onclick: () => { close(); removeMods(s.mine.map(x => x.path)); } }, 'Remove') : '',
    en.shop ? el('a', { class: 'btn outline', rel: 'noreferrer',
      href: en.shop[0].available ? en.shop[0].homepage : en.shop[0].release_url }, 'Source') : '');
  $('sheet-body').replaceChildren(acts, ...parts);
  $('mod-sheet').showModal();
}

// shop files into your mods, each checked as the file the shop lists; none is ticked -> add_mod's answers
async function bring(items) {
  const out = [];
  for (const x of items) {
    const r0 = await fetch(site('shop/' + x.file));
    if (!r0.ok) throw new Error(`${x.file}: ${r0.status} ${r0.statusText}`);
    const r = await addMod(x.file, await r0.arrayBuffer(), false, x.sha256);
    if (!r.ok) throw new Error(r.error);
    out.push(r);
  }
  if (items.length) await refresh();
  return out;
}

// a card's files (one, or before a stock file every OS's): added, and the one
// that fits the stock file ticked
async function shopAdd(files, btn) {
  btn.disabled = true;
  btn.textContent = 'Adding…';
  const e = files[0];
  // the shop mods these need besides the core (machine pages for DT-FM), for the same OS: added first, so ticking
  // finds them. Every version the shop lists of one comes, the newest's repository's: the tick takes the newest
  // that links with the build (the engine's tick, and settleRequired)
  const needs = new Set(files.flatMap(x => (x.requires || []).filter(r => r !== 'core')));
  const extra = [];
  for (const id of needs) {
    for (const os of new Set(files.map(x => x.os))) {
      const all = shop.items.filter(i => i.available && i.id === id && i.os === os && files.some(x => x.device === i.device))
        .sort((a, b) => cmpVer(a.version, b.version));
      const top = all[all.length - 1];
      if (top) extra.push(...all.filter(i => i.repo === top.repo && !owned(i)));
    }
  }
  try {
    let ticked = false;
    await bring(extra);                           // not ticked: the mod's own tick brings the version the build takes
    for (const x of files) {
      const [r] = await bring([x]);
      if (dev() && r.mod.fits) {
        await tickWithCore(r.mod.path);
        ticked = true;
      } else {
        st.wanted.add(r.mod.file);                // for the stock file it fits, when that comes (tickWanted)
      }
    }
    remember();
    changed();
    const also = extra.length ? ` with ${[...new Set(extra.map(x => x.title))].join(', ')}, which it needs,` : '';
    toast(`${e.title} ${e.version} added` + also + (ticked ? ' and ticked.' : files.length > 1
      ? ` to your mods, for OS ${files.map(x => x.os).join(' and ')}.` : ' to your mods.'));
  } catch (err) {
    note('Not added: ' + err.message);
    renderLibrary();
  }
}

async function untick(paths) {
  for (const p of paths) st.enabled.delete(p);
  remember();
  changed();
}

// the base firmware's hint: which stock file the device you picked needs
function renderNeed() {
  const p = !dev() && cur();
  const d = !dev() && pickable().find(x => x.key === lib.device);
  $('stock-need').hidden = !((p && p.sha) || d);
  if (p && p.sha) $('stock-need').textContent = `Profile "${p.name}" uses ${osLabel(p)}: ${p.file}.`;
  else if (d) {
    const dl = DOWNLOADS[d.key];
    $('stock-need').replaceChildren(`For the ${d.name}: Elektron's OS ${d.os} file`, ...(dl
      ? [', from ', el('a', { href: dl.url, rel: 'noreferrer', target: '_blank' }, "Elektron's site"), ` (OS ${d.latest})`] : []), '.');
  }
}

// (two at once stack)
function toast(text) {
  const t = el('div', { class: 'toast', role: 'status' }, text);
  if (!$('toasts')) document.body.append(el('div', { id: 'toasts' }));
  $('toasts').append(t);
  setTimeout(() => t.classList.add('gone'), 4000);
  setTimeout(() => t.remove(), 4600);
}

// ---- the frame: the three views, your setup, the counts ----

const view = () => !BUILDER && ['', '#', '#home'].includes(location.hash) ? 'home'      // the shop's front page
  : location.hash === '#build' ? 'build' : location.hash === '#submit' ? 'submit'
  : location.hash === '#make' ? 'make' : location.hash === '#splash' ? 'splash'
  : location.hash === '#telos' ? 'telos'
  : /^#s\//.test(location.hash) ? 'section'
  : /^#contribute(\/|$)/.test(location.hash) ? 'contribute' : 'library';
// Contribute's pages: #contribute is the overview, #contribute/<page> the others (index.html, cp-<page>)
const CPAGES = ['overview', 'start', 'core', 'pr', 'test'];
const cpage = () => {
  const p = location.hash.split('/')[1];
  return CPAGES.includes(p) ? p : 'overview';
};

function route() {
  // the +Drive mods view's old address: the Rytm's and A4's mods are in the TELOS view now
  if (location.hash === '#drive') history.replaceState(null, '', '#telos');
  if (BUILDER) {
    // the shop's pages are on its own site; anything else that isn't the builder's opens the build
    const h = location.hash;
    if (h === '#library' || /^#s\//.test(h) || h === '#splash' || h === '#submit') {
      location.replace(SHOP_URL + h);
      return;
    }
    if (!['build', 'make', 'contribute', 'telos'].includes(view())) history.replaceState(null, '', '#build');
  }
  const v = view(), cp = cpage();
  for (const n of ['home', 'library', 'build', 'make', 'splash', 'section', 'submit', 'contribute', 'telos']) $('view-' + n).hidden = v !== n;
  // one filter field: in the Mod Shop, or in the section's page that shows
  const fh = $(v === 'section' ? 'sec-filter-host' : 'lib-filter-host');
  if ($('filter').parentNode !== fh) fh.append($('filter'));
  for (const p of CPAGES) $('cp-' + p).hidden = p !== cp;
  for (const a of document.querySelectorAll('[data-cpage]')) {
    a.classList.toggle('on', v === 'contribute' && a.dataset.cpage === cp);
    if (v === 'contribute' && a.dataset.cpage === cp) a.setAttribute('aria-current', 'page');
    else a.removeAttribute('aria-current');
  }
  $('nav-csub').hidden = v !== 'contribute';
  const page = v === 'contribute' && cp !== 'overview' ? $('cp-' + cp).querySelector('h1').textContent : null;
  document.title = (page || { build: 'Build Firmware', make: 'Make your own mod!', splash: 'Splash screen maker', section: 'Mod Shop', submit: 'Submit your mod', contribute: 'Contribute', library: 'Mod Shop', telos: 'TELOS mods', home: 'Mods for Elektron devices' }[v]) + ' · elekloader';
  if (v === 'splash') openSplash();
  $('content').scrollTop = 0;
  $('topbar').classList.remove('solid');
  window.scrollTo(0, 0);
  renderLibrary();
  renderChrome();
  if (v === 'contribute' && cp === 'overview') renderTodo();
  if (v === 'telos') openTelos();
}

// ---- TELOS mods: TELOS's store on a unit over Web MIDI (telos.js, loaded the first time the view opens) ----

let telosView = null;
function openTelos() {
  if (!telosView) telosView = import(site('./telos.js').href);
  telosView.then(m => { m.open(); const k = tgDevice || (dev() || {}).key; if (k) m.prefer(k); },
    e => { $('tm-conn').textContent = `The TELOS view did not load: ${e.message}`; });
}

// The TELOS page's first step (index.html, #tg-step-build): your device, its stock OS file, then Add TELOS to your
// build, which brings the shop's TELOS file for that OS (id 'telos') with its core, ticks it and opens the build.
// Flashing stays yours (step 2). The builder has no shop to add from: its button opens the shop's TELOS page.
// TELOS on the Analog Rytm MKII and Analog Four MKII is their Drive Loader (mod id drive-loader), the same view's unit;
// TELOS's own file for them keeps that id with the title TELOS, so the title names it
const TELOS_IDS = ['telos', 'drive-loader'];
const isTelos = d => !!d && TELOS_IDS.includes(d.id);
const telosName = it => (it.id === 'telos' || it.title === 'TELOS' ? `TELOS ${it.version}` : `TELOS (Drive Loader ${it.version})`);
const telosItems = () => shop.items.filter(i => isTelos(i) && i.available);
let tgDevice = '';

function renderTelosGuide() {
  if (view() !== 'telos') return;
  const items = telosItems(), sd = dev();
  const devs = pickable().filter(d => items.some(i => i.device === d.key));
  if (!tgDevice && sd && devs.some(d => d.key === sd.key)) tgDevice = sd.key;
  const sel = $('tg-device');
  sel.hidden = BUILDER;                             // the builder has no shop to pick TELOS from
  sel.replaceChildren(el('option', { value: '' }, devs.length ? 'Choose your device…' : 'Loading the shop…'),
    ...devs.map(d => el('option', { value: d.key },
      `${d.name} · OS ${items.filter(i => i.device === d.key).map(i => i.os).join(', ')}`)));
  sel.value = devs.some(d => d.key === tgDevice) ? tgDevice : '';
  const key = sel.value, its = items.filter(i => i.device === key);
  if (key && telosView) telosView.then(m => m.prefer && m.prefer(key), () => {});   // Connect looks for this unit
  const oses = its.map(i => i.os);
  const dl = DOWNLOADS[key];
  const text = [], act = [];
  let drop = false, done = false;
  if (BUILDER) {
    text.push('TELOS comes from the Mod Shop: build it there, with your stock OS file. It never leaves your browser.');
    act.push(el('a', { class: 'btn primary', href: SHOP_URL + '#telos' }, 'Build TELOS in the Mod Shop'));
  } else if (!key) {
    text.push('Pick your device. TELOS is a mod like any other: the page builds it into your OS with its core.');
  } else if (!sd || sd.key !== key) {
    drop = true;
    text.push('Add your device\'s stock OS file, ', el('strong', {}, `OS ${oses.join(' or ')}`), ', from ',
      dl ? el('a', { href: dl.url, rel: 'noreferrer', target: '_blank' }, 'Elektron\'s site') : 'Elektron\'s site',
      ': the .syx, or the .zip just as you downloaded it.');
  } else {
    const item = its.find(i => i.os === st.stock.os && i.title === 'TELOS') || its.find(i => i.os === st.stock.os);
    const inBuild = [...st.enabled].map(desc).some(isTelos);
    if (!item) {
      drop = true;
      text.push(`Your stock file is OS ${st.stock.os}. ${its[0] ? telosName(its[0]) : 'TELOS'} is for `,
        el('strong', {}, `OS ${oses.join(' or ')}`), ': update the unit to that OS, or add that stock file.');
    } else if (inBuild) {
      done = true;
      text.push(el('strong', {}, `✓ ${telosName(item)} is in your build`), ` for OS ${item.os}, with its core. `,
        'Build it, download the .syx, then flash it (step 2).');
      act.push(el('a', { class: 'btn primary', href: '#build' }, 'Build your firmware →'));
    } else {
      text.push(`Your stock OS: `, el('strong', {}, `${sd.name} OS ${st.stock.os}`), '. ',
        `${telosName(item)} goes in your build with the core it needs; mods you already ticked stay in it.`);
      act.push(el('button', { type: 'button', class: 'btn primary', id: 'tg-add', disabled: !st.ready || st.busy,
        onclick: async ev => {
          await shopAdd([item], ev.currentTarget);
          if ([...st.enabled].map(desc).some(isTelos)) location.hash = '#build';
          else renderTelosGuide();
        } }, st.ready ? 'Add TELOS to your build' : 'Starting the build engine…'));
    }
  }
  $('tg-build-text').replaceChildren(...text);
  $('tg-drop').hidden = !drop;
  $('tg-act').replaceChildren(...act);
  $('tg-step-build').classList.toggle('done', done);
}

// The TELOS banner: on the shop's Mods view and the builder's Build view, until its × hides it for this browser
function renderTelosBanner() {
  const v = view();
  $('telos-banner').hidden = !!S.telosBannerHidden || !(BUILDER ? v === 'build' : v === 'library');
}

// ---- the Splash screen maker (splash.js, loaded the first time its view opens) ----

let splashUi = null, splashLoading = null;
function openSplash() {
  if (splashUi) { splashUi.refresh(); return; }
  if (splashLoading) return;
  splashLoading = import(site('./splash.js')).then(mod => {
    splashUi = mod.mount({
      engine,
      info: () => (st.ready ? st.info : null),
      // the device and OS of the stock file in use, else of the current profile
      target: () => {
        if (dev()) return { device: dev().key, os: st.stock.os, name: dev().name };
        const p = cur();
        return p && p.device && p.os ? { device: p.device, os: p.os, name: deviceName(p.device) } : null;
      },
      // the made .elemod, added as a file of yours (ticked when it is for the stock file in use)
      add: async (name, data) => {
        if (st.busy) return { ok: false, error: 'Wait for the build to finish.' };
        const r = await addMod(name, data);
        if (!r.ok) return r;
        await refresh();
        remember();
        changed();
        return { ok: true, ticked: st.enabled.has(r.mod.path) };
      },
      toast,
    });
    splashUi.refresh();
  }).catch(e => {
    splashLoading = null;
    note('The Splash screen maker did not load: ' + e.message);
  });
}

// ---- Contribute: the leaderboard (shop/claims.json) and the to-do list for the core (shop/bounties.json) ----

const todo = { data: null, claims: null, open: new Set() };
const KIND = { core: 'A core event', partly: 'Partly: some sites move onto the core',
  migration: 'Move onto the core' };
// the board's links go to GitHub only (the data is the pull requests' own)
const gh = (path, text) => el('a', { href: 'https://github.com/' + path, rel: 'noreferrer', target: '_blank' }, text);
const ghPr = c => /^https:\/\/github\.com\/[\w.-]+\/[\w.-]+\/pull\/\d+$/.test(c.url || '')
  ? el('a', { href: c.url, rel: 'noreferrer', target: '_blank' }, `#${c.pr}`) : `#${c.pr}`;

async function renderTodo() {
  if (!todo.data) {
    const json = async (p, empty) => {
      try {
        const r = await fetch(site(p));
        return r.ok ? await r.json() : empty;
      } catch {
        return empty;
      }
    };
    [todo.data, todo.claims] = await Promise.all([json('shop/bounties.json', { devices: [] }),
      json('shop/claims.json', { claims: [], board: [] })]);
  }
  renderBoard();
  const devs = (todo.data.devices || []).filter(d => d.score.mods > 0);
  if (!devs.length) {
    $('todo').replaceChildren(el('p', { class: 'muted' }, 'The list is not on this site yet.'));
    return;
  }
  $('todo').replaceChildren(...devs.map(todoDevice),
    el('p', { class: 'muted small lib-foot' }, `Made on ${todo.data.made} from the ${todo.data.files} files on this site: the shop's mods and the cores`
      + ((todo.data.upstream || []).length ? `, and the stock code the newer modules of ${todo.data.upstream.map(u => `${u.from}@${u.commit}`).join(', ')} hook. ` : '. ')
      + 'The site holds no firmware, so sites are grouped by distance rather than by routine.'));
}

// the leaderboard: one row a contributor, most points first (a tie: the earlier first claim)
function renderBoard() {
  const board = (todo.claims && todo.claims.board) || [];
  if (!board.length) {
    $('board').replaceChildren(el('p', { class: 'muted' }, 'No claims yet. The first merged claim tops the board.'));
    return;
  }
  let rank = 0, last = null;
  $('board').replaceChildren(el('ol', { class: 'board' }, board.map((b, i) => {
    if (b.points !== last) { rank = i + 1; last = b.points; }
    return el('li', { class: rank <= 3 ? 'top' + rank : '' },
      el('span', { class: 'rank' }, String(rank)),
      el('span', { class: 'who' }, gh(encodeURIComponent(b.login), b.login)),
      el('span', { class: 'pts' }, `${b.points} point${b.points === 1 ? '' : 's'}`),
      el('span', { class: 'claims' }, [...b.claims.reduce((m, c) => m.set(c.pr, [...(m.get(c.pr) || []), c]),
        new Map()).values()].map(cs =>
        el('span', { class: 'claim', title: cs.map(c => c.id).join('\n') }, ghPr(cs[0]),
          cs.length > 1 ? ` ×${cs.length}` : ''))));
  })));
}

// a mod's sites in an entry: the symbols they jump to, a few of them; an upstream list's sites apart, marked
function todoHooks(e) {
  const by = new Map();
  for (const w of Object.values(e.at)) {
    for (const s of w.sites) {
      const k = s.mod + (s.from ? '\u0000' + s.from : '');
      if (!by.has(k)) by.set(k, { mod: s.mod, from: s.from, xs: [] });
      for (const x of s.label.split(',')) if (!by.get(k).xs.includes(x)) by.get(k).xs.push(x);
    }
  }
  return [...by].sort((a, b) => a[0].localeCompare(b[0])).map(([, { mod, from, xs }]) =>
    el('span', { class: 'hook' }, el('strong', {}, mod),
      from ? el('span', { class: 'up', title: `In ${from}'s newer modules, not in a shop file yet` }, 'upstream') : '',
      ' ', xs.slice(0, 3).join(', '), xs.length > 3 ? ` +${xs.length - 3}` : ''));
}

// the core's and companions' sites in an entry's routine on other bytes (its near), on the oldest OS it has one for,
// as sdk.bounties' beside_text words them: "core hooks this routine at 0x40010bd0 (core_midi_out)"
function todoBeside(e) {
  const near = e.near || [];
  if (!near.length) return '';
  const os = near[0].os, by = new Map();
  for (const x of near.filter(x => x.os === os)) {
    if (!by.has(x.mod)) by.set(x.mod, []);
    by.get(x.mod).push(x.site + (x.target === '?' ? '' : ` (${x.target.replace(/,/g, ', ')})`));
  }
  const named = e.id.slice(e.id.indexOf('@') + 1, e.id.lastIndexOf(':'));     // the OS the entry's id names
  return el('div', { class: 'beside', title: 'Hooked beside these sites, on other bytes, so the kind stays: '
    + 'the event there may already be what these mods need' },
  [...by].map(([mod, xs], i) => [i ? '; ' : '', el('strong', {}, mod), i ? ' at ' : ' hooks this routine at ',
    xs.slice(0, 3).join(', '), xs.length > 3 ? ` +${xs.length - 3}` : '']),
  os === named ? '' : ` (on ${os})`);
}

function todoDevice(d) {
  const sc = d.score, pct = Math.round(100 * sc.no_own_code / sc.mods);
  const all = d.entries, open = todo.open.has(d.device), shown = open ? all : all.slice(0, 8);
  const fill = el('span', { class: 'fill' });
  fill.style.width = pct + '%';
  const meter = el('div', { class: 'meter', role: 'img', 'aria-label': `${pct}% of the mods use only the core` },
    el('span', { class: 'track' }, fill));
  const claimed = new Map(((todo.claims && todo.claims.claims) || []).map(c => [c.id, c]));
  return el('section', { class: 'todo-dev' },
    el('div', { class: 'todo-head' },
      el('h3', {}, d.device, el('span', { class: 'muted small' }, ` OS ${d.oses.join(', ')}`)),
      el('p', { class: 'todo-score' }, el('strong', {}, `${sc.no_own_code} of ${sc.mods}`),
        ' mods use only the core', el('span', { class: 'muted' },
          ` · ${d.routines} to do, ${d.shared} hooked by more than one mod`)),
      d.upstream ? el('p', { class: 'muted small todo-up' }, `${d.upstream.only} of them only upstream: `
        + `${d.upstream.hooking} newer modules of ${d.upstream.from.join(', ')} hook stock code the shop's files do not `
        + `(${d.upstream.not_here} not in the shop yet). Their sites are marked upstream.`) : '',
      meter),
    all.length ? el('ol', { class: 'todo-list' }, shown.map(e => el('li', {},
      el('div', { class: 'todo-top' },
        el('span', { class: 'kind ' + e.kind }, KIND[e.kind] || e.kind),
        el('code', { class: 'todo-id', title: 'Claim it: put "Claims: ' + e.id + '" in your pull request\'s description' }, e.id),
        el('span', { class: 'muted small' }, `${e.mods.length} mod${e.mods.length === 1 ? '' : 's'}`
          + (e.missing_os.length ? ` · no address on ${e.missing_os.join(', ')}` : '')),
        e.upstream_only ? el('span', { class: 'up', title: 'Only upstream\'s newer modules hook this: no shop file has it yet' },
          'Upstream only') : '',
        claimed.has(e.id) ? el('span', { class: 'claimed' }, 'Claimed by ',
          gh(encodeURIComponent(claimed.get(e.id).login), claimed.get(e.id).login), ' in ', ghPr(claimed.get(e.id))) : ''),
      el('div', { class: 'hooks' }, todoHooks(e)), todoBeside(e)))) : el('p', { class: 'muted' }, 'Nothing left to do here.'),
    all.length > 8 ? el('button', { type: 'button', class: 'btn outline small', onclick: () => {
      if (open) todo.open.delete(d.device); else todo.open.add(d.device);
      renderTodo();
    } }, open ? 'Show fewer' : `Show all ${all.length}`) : '');
}

// a row in Your setup: a square, a title, a line under it
function setupRow({ thumb, title, sub, n = null, on, current, need, label, href, onclick }) {
  return el('li', {}, el(href ? 'a' : 'button', {
    class: ['row', on ? 'on' : '', current ? 'current' : '', need ? 'need' : ''].join(' '), 'aria-label': label,
    title: need ? 'Drop its stock OS file in to use this profile' : null,
    ...(href ? { href } : { type: 'button', onclick }) },
  thumb, el('span', { class: 'row-text' }, el('strong', {}, title), el('span', {}, sub)),
  n != null ? el('span', { class: 'n', title: 'Mods ticked' }, String(n)) : ''));
}

function renderChrome() {
  const s = st.stock, sd = dev();
  const n = [...st.enabled].map(desc).filter(d => d && !d.builtin).length;   // your mods; the core comes with them
  const v = view(), build = v === 'build';
  for (const id of ['cfg-count', 'nav-count', 'tab-count']) {
    $(id).textContent = String(n);
    $(id).classList.toggle('on', n > 0);
  }
  if (splashUi) splashUi.refresh();
  for (const [id, on] of [['nav-library', v === 'library'], ['nav-build', build], ['nav-make', v === 'make'],
    ['nav-submit', v === 'submit'], ['nav-contribute', v === 'contribute'], ['tab-library', v === 'library'],
    ['tab-build', build], ['tab-make', v === 'make'], ['tab-submit', v === 'submit'],
    ['tab-contribute', v === 'contribute'], 
    ['nav-telos', v === 'telos'], ['tab-telos', v === 'telos']]) {
    $(id).classList.toggle('on', on);
    if (on) $(id).setAttribute('aria-current', 'page'); else $(id).removeAttribute('aria-current');
  }
  $('cfg-btn').hidden = build;
  const p = cur();
  $('build-eyebrow').textContent = p ? 'Profile' : 'Build';
  $('build-title').textContent = p ? p.name : 'Your firmware';
  $('build-sub').textContent = sd
    ? `${sd.name} · OS ${s.os} · ${n} mod${n === 1 ? '' : 's'} ticked · changes save in this browser`
    : p && p.sha ? `${osLabel(p)}: drop its stock OS file in to use this profile.`
      : 'Drop in your stock OS file, check the mods you ticked, and build.';
  // the profiles, each with its stock OS under its name
  const rows = S.profiles.map(x => {
    const here = inUse(x);
    const th = el('span', { class: 'thumb profile' }, x.name.slice(0, 1).toUpperCase());
    th.style.setProperty('--h', String(Math.round(360 * seeded(x.id)())));
    const m = userMods(x).length;
    return setupRow({ thumb: th, title: x.name, n: x.sha ? m : null,
      sub: x.sha ? osLabel(x) : 'No stock OS yet',
      on: build && x.id === S.current, current: x.id === S.current, need: x.id === S.current && !here,
      label: `${x.name}: ${x.sha ? `${osLabel(x)}, ${m} mod${m === 1 ? '' : 's'}` : 'no stock OS yet'}`
        + (x.id === S.current && x.sha && !here ? ', its stock OS file is needed' : ''),
      onclick: () => { switchProfile(x.id); location.hash = '#build'; } });
  });
  if (!rows.length) rows.push(el('li', { class: 'side-empty' }, 'Your first stock OS file makes your first profile. + makes another.'));
  $('side-rows').replaceChildren(...rows);
  $('save-profile').disabled = st.busy;
  renderTelosBanner();
  renderTelosGuide();
}

// ---- profiles: a name, one stock OS, and the mods ticked for it ----

const cur = () => S.profiles.find(p => p.id === S.current) || null;
const inUse = p => !!(p.sha && st.stock && st.stock.ok && st.stock.sha256 === p.sha);
const osLabel = p => (p.device ? deviceName(p.device) + (p.os ? ' · OS ' + p.os : '') : 'No stock OS yet');
const userMods = p => (p.mods || []).filter(f => !f.startsWith('core-'));   // the core comes with them

function uniqueName(base) {
  let name = base;
  for (let i = 2; S.profiles.some(p => p.name === name); i++) name = `${base} ${i}`;
  return name;
}

// a new profile, with the stock OS given (set_stock's answer) or none yet
function makeProfile(name, stock = null) {
  const p = { id: newId(), name, device: stock ? stock.dev.key : null, os: stock ? stock.os : null,
    sha: stock ? stock.sha256 : null, file: stock ? stock.file : null, mods: [] };
  S.profiles.push(p);
  return p;
}

// the window's _remember: the ticked mods are the current profile's
function remember() {
  const p = cur();
  if (!p || !inUse(p)) return;
  const away = p.mods.filter(f => !f.startsWith('core-') && !st.mods.some(d => d.file === f));   // named, not added here
  p.mods = [...new Set([...st.enabled].map(base).concat(away))].sort();
  saveSettings();
}

// a profile's mods ticked: the ones that are here and fit. The site's core it names gives way to the one a build of
// its mods takes now (changed, settleCore), and so does a core the site no longer has.
function tickProfile(p, warn) {
  st.enabled = new Set(st.mods.filter(d => d.fits && p.mods.includes(d.file)).map(d => d.path));
  const gone = p.mods.filter(f => !st.mods.some(d => d.file === f));
  const coreOn = st.mods.some(d => d.id === 'core' && st.enabled.has(d.path));
  if (!coreOn && gone.some(f => f.startsWith('core-'))) {
    const core = pickCore(st.mods.filter(d => d.fits && d.id === 'core'));
    if (core) st.enabled.add(core.path);
  }
  const missing = gone.filter(f => !f.startsWith('core-'));
  if (warn && missing.length) note('This profile also names mods that are not added here: ' + missing.join(', '));
}

// a profile's first ticks: the newest core (pickCore), and (unless it starts empty) the mods you added that fit;
// the core then follows them (the engine's tick, and settleCore)
async function freshTicks(withMods) {
  const fits = st.mods.filter(d => d.fits);
  const core = pickCore(fits.filter(d => d.id === 'core').sort((a, b) => a.file.localeCompare(b.file)));
  let on = core ? [core.path] : [];
  if (withMods) {
    for (const d of fits.filter(x => !x.builtin && x.format === 2 && x.id !== 'core' && !olderVersion(x))) {
      on = await engine.call('tick', { enabled: on, path: d.path });
    }
  }
  return new Set(on);
}

// another profile: its stock OS in (from this visit or this browser), then its mods;
// without its file here, the page asks for it
async function switchProfile(id) {
  const p = S.profiles.find(x => x.id === id);
  if (!p || st.busy) return;
  S.current = p.id;
  saveSettings();
  if (inUse(p)) {
    tickProfile(p, true);
    renderProfiles();
    changed();
    return;
  }
  let f = p.sha && st.stockFiles.get(p.sha);
  if (!f && p.sha && S.remember) {
    try { f = await Files.get('stock:' + p.sha); } catch { /* not kept */ }
  }
  if (f) {
    await setStock(f.name, f.data);
    return;
  }
  st.stock = null;
  st.enabled.clear();
  if (p.device) lib.device = p.device;
  renderStock();
  renderLibrary();
  renderCheck(null);
  renderProfiles();
  changed();
}

// ---- actions ----------------------------------------------------------------------------

async function boot() {
  const t0 = performance.now();
  const tick = setInterval(() => {
    $('engine').textContent = `Starting the build engine… ${secs(performance.now() - t0)}`;
  }, 200);
  try {
    const r = await engine.call('init');
    st.info = r.info;
    st.build = r.build;
    // the shop's forms (submit, remove), in the repository its list comes from
    for (const a of document.querySelectorAll('a[data-shop-form]')) {
      a.href = `https://github.com/${shopRepository()}/issues/new?template=${a.dataset.shopForm}`;
    }
    const got = r.fetched.filter(f => /\/(pyodide\/|elekloader\.zip|bridge\.py|core\/|build\.json)/.test(f.url));
    const over = got.reduce((a, f) => a + f.transferred, 0);
    $('engine').textContent = `Engine ready: elekloader ${st.info.version}, Python ${r.python}, `
      + `loaded in ${secs(performance.now() - t0)}`
      + (over ? `, ${mb(over)} downloaded` : ', from the cache');
    $('engine').classList.add('ok');
    renderAbout(r);
    st.ready = true;
    if (splashUi) splashUi.refresh();  // what the Splash screen maker can make
    renderLibrary();                   // its devices, and its Add buttons on
    if (st.held) { const h = st.held; st.held = null; takeFiles(h); }   // a file dropped while it loaded
  } catch (e) {
    $('engine').textContent = 'The build engine did not load: ' + e.message;
    $('engine').classList.add('bad');
    return;
  } finally {
    clearInterval(tick);
  }
  if (S.remember) {
    $('remember').checked = true;
    $('forget').hidden = false;
    try {
      const kept = await Files.all();
      for (const [k, v] of kept) if (k.startsWith('mod:')) await addMod(v.name, v.data, false);
      const p = cur();
      const s = (p && p.sha && kept.find(([k]) => k === 'stock:' + p.sha)) || kept.find(([k]) => k === 'stock');
      if (s) {
        if (s[0] === 'stock') Files.del('stock').catch(() => {});   // kept as stock:<sha256> from now on
        await setStock(s[1].name, s[1].data);
      }
    } catch (e) {
      note('Your kept files could not be read from this browser: ' + e.message);
    }
  }
  await refresh();
}

async function setStock(name, data) {
  $('stock').hidden = false;
  $('stock').replaceChildren(el('p', { class: 'muted' }, `Reading ${name}…`));
  const r = await engine.call('set_stock', { name }, data);
  st.stock = r;
  if (r.ok) {
    st.stockFiles.set(r.sha256, { name, data });
    if (S.remember) Files.put('stock:' + r.sha256, { name, data }).catch(() => {});
  }
  await refresh();
  if (r.ok) {
    const k = r.dev.key;
    // one stock OS per profile: the current one takes this file if it has none yet; another
    // file goes to the profile that has it, or to a new one
    let p = cur();
    let fresh = false;
    if (p && !p.sha && (!p.device || p.device === k)) {
      Object.assign(p, { device: k, os: r.os, sha: r.sha256, file: r.file });
      fresh = !p.mods.length;
      if (fresh) st.enabled = await freshTicks(!p.empty); else tickProfile(p, false);
      delete p.empty;
    } else if (p && p.sha === r.sha256) {
      tickProfile(p, false);
    } else {
      const had = p;
      p = S.profiles.find(x => x.sha === r.sha256);
      if (p) {
        tickProfile(p, false);
      } else {
        p = makeProfile(uniqueName(had ? `${r.dev.name} ${r.os}` : 'Default'), r);
        st.enabled = await freshTicks(true);
        fresh = true;
      }
      if (had) toast(`Profile "${p.name}": ${osLabel(p)}. Each profile keeps its own stock OS.`);
    }
    S.current = p.id;
    const late = await tickWanted();   // the mods added before this file was here
    if (fresh || late) remember(); else saveSettings();
    $('version').value = S.versions[k] || r.dev.default_version;
    st.nameEdited = false;
    lib.device = k;                    // the library follows the stock file
  } else {
    st.enabled.clear();
  }
  renderStock();
  renderLibrary();
  renderCheck(null);                   // no stale result while the check runs again
  renderProfiles();
  await versionChanged();
  changed();
}

// sha256: from the shop, the file it lists (the worker refuses any other)
async function addMod(name, data, tickIt = true, sha256 = null) {
  const r = await engine.call('add_mod', sha256 ? { name, sha256 } : { name }, data);
  if (!r.ok) return r;
  st.modFiles.set(r.mod.file, data);
  if (S.remember) Files.put('mod:' + r.mod.file, { name: r.mod.file, data }).catch(() => {});
  if (tickIt && dev() && r.mod.fits) {
    st.enabled = new Set(await engine.call('tick', { enabled: [...st.enabled], path: r.mod.path }));
  } else if (tickIt) {
    st.wanted.add(r.mod.file);                    // for the stock file it fits, when that comes
  }
  return r;
}

// The mods added before the stock file they are for (the shop's Add, a file dropped in) go in its build, as a mod
// added with the stock file here does. One that cannot go in with what the profile has ticked stays out, and the
// page says why. -> how many it ticked.
async function tickWanted() {
  let n = 0;
  for (const d of st.mods.filter(x => x.fits && !x.error && st.wanted.has(x.file))) {
    st.wanted.delete(d.file);
    if (st.enabled.has(d.path)) continue;
    const cs = clashes(d);
    if (cs.length) {
      toast(`${d.title} is in your mods, not in the build. ${clashNote(cs)}`);
      continue;
    }
    await tickWithCore(d.path);
    n++;
  }
  return n;
}

// Tick a mod with what it requires (gui.with_requirements). A build has one
// core: a shop mod that needs a newer core than the one ticked gets the core
// pickCore takes for it, in its place, and the site's core follows the mods
// ticked (settleCore): an older one for a mod the newest cannot link with.
async function tickWithCore(p) {
  const d = desc(p);
  const want = d && (shopItem(d) || {}).needs_core;
  const was = st.mods.find(x => x.id === 'core' && st.enabled.has(x.path));
  if (want) {
    const cores = st.mods.filter(x => x.id === 'core' && x.fits);
    if (was && cmpVer(was.version, want) < 0) {
      const best = pickCore(cores, want);
      if (best) {
        st.enabled.delete(was.path);
        st.enabled.add(best.path);
      }
    }
  }
  // the engine's tick swaps the core too (with_core): for a file whose own resources.core asks for a newer one, for
  // mods whose RAM is more than the core's area holds (core-dn1 4.0 has 1.25 MB, 3.2 128 KB), and for a mod that
  // patches a place the core does
  st.enabled = new Set(await engine.call('tick', { enabled: [...st.enabled], path: p }));
  settleRequired();
  settleCore();
}

async function addMods(files) {
  const bad = [];
  for (const f of files) {
    const r = await addMod(f.name, await f.arrayBuffer());
    if (!r.ok) bad.push(r.error);
  }
  await refresh();
  remember();
  changed();
  if (bad.length) note('Not added:\n' + bad.join('\n'));
}

async function removeMod(p) {
  return removeMods([p]);
}

// several files, one question (a shop card's files for each OS)
async function removeMods(paths) {
  const ds = paths.map(desc).filter(d => d && !d.builtin);
  if (!ds.length) return;
  if (!confirm(`Remove ${ds[0].title} (${ds.map(d => d.file).join(', ')})?`)) return;
  for (const d of ds) {
    await engine.call('remove_mod', { path: d.path });
    for (const p of S.profiles) p.mods = p.mods.filter(f => f !== d.file);
    st.modFiles.delete(d.file);
    st.wanted.delete(d.file);
    Files.del('mod:' + d.file).catch(() => {});
    st.enabled.delete(d.path);
    if (st.selected === d.path) st.selected = null;
  }
  await refresh();
  remember();
  changed();
}

async function toggle(p) {
  const d = desc(p);
  if (!d || st.busy || !dev()) return;
  if (st.enabled.has(p)) return untick([p]);
  if (!d.fits) return;                              // made for other firmware
  await tickWithCore(p);
  remember();
  changed();
}

async function refresh() {
  if (!st.ready) return;
  st.mods = await engine.call('mods');
  const have = new Set(st.mods.map(d => d.path));
  st.enabled = new Set([...st.enabled].filter(p => have.has(p)));
  renderMods();
}

// a change to the ticked mods: the mods others require and the site's core follow them (a profile's ticks, Enable
// all, a mod removed), then check again, after a pause (the window waits 120 ms)
let pending = null;
function changed() {
  const moved = settleRequired();       // (both run: the core follows the version taken)
  if (settleCore() || moved) remember();
  renderMods();
  renderCheck(null);                   // "Checking…" from now: the last result is stale
  clearTimeout(pending);
  pending = setTimeout(runCheck, 120);
  versionChanged();
}

async function runCheck() {
  if (!st.ready) return;
  const paths = [...st.enabled].sort();
  st.checking = paths.join('\n');
  renderCheck(null);
  const r = await engine.call('check', { enabled: paths });
  if (st.checking !== [...st.enabled].sort().join('\n')) return;   // stale: a newer one is coming
  st.check = r;
  st.checkedFor = st.checking;
  renderMods();
  renderCheck(r);
}

async function versionChanged() {
  if (!st.ready || !dev()) return renderBuildButton();
  const v = $('version').value;
  const r = await engine.call('version', { version: v, enabled: [...st.enabled].sort() });
  if (v !== $('version').value) return;
  st.versionOk = r.ok;
  $('version-error').hidden = r.ok;
  $('version-error').textContent = r.ok ? '' : r.error;
  if (!st.nameEdited) $('out-name').value = r.name;
  if (r.ok) { S.versions[dev().key] = v; saveSettings(); }
  renderBuildButton();
}

async function build() {
  const paths = [...st.enabled].sort();
  st.busy = true;
  for (const u of st.urls) URL.revokeObjectURL(u);
  st.urls = [];
  $('step-result').hidden = true;
  renderBuildButton();
  renderMods();
  const t0 = performance.now();
  const log = $('progress-log');
  log.replaceChildren();
  $('progress').hidden = false;
  $('progress').classList.add('running');
  let stage = 'Reading the stock file and the mods';
  const stages = [
    [/^stock:/, 'Loading the mods', 0.06],
    [/^the mods combine/, 'Linking', 0.14],
    [/^linked /, 'Packing the main OS (the longest step)', 0.18],
    [/^packed /, 'Writing the files and verifying them', 0.8],
    [/^verified/, 'Saving', 0.97],
  ];
  let frac = 0.02;
  let over = false;
  const show = () => {
    $('progress-stage').textContent = `${stage}${over ? ':' : '…'} ${secs(performance.now() - t0)}`;
    $('progress-fill').style.width = (100 * frac).toFixed(1) + '%';
  };
  show();
  const timer = setInterval(show, 100);
  const onlog = (line, t) => {
    log.append(el('li', {}, el('span', { class: 't' }, secs(t)), ' ', line));
    for (const [re, next, f] of stages) {
      if (re.test(line)) { stage = next; frac = f; }
    }
    if (/^the mods combine/.test(line) && !paths.some(p => (desc(p) || {}).format === 2)) {
      stage = 'Packing the main OS (the longest step)';
    }
    show();
  };
  try {
    const r = await engine.call('build', {
      enabled: paths, version: $('version').value, name: $('out-name').value,
    }, null, onlog);
    clearInterval(timer);
    frac = 1;
    over = true;
    stage = r.ok ? 'Built and verified' : 'Not built';
    show();
    renderResult(r, performance.now() - t0);
  } catch (e) {
    clearInterval(timer);
    over = true;
    stage = 'Not built';
    show();
    renderResult({ ok: false, error: e.message, log: [] }, performance.now() - t0);
  } finally {
    $('progress').classList.remove('running');
    st.busy = false;
    renderBuildButton();
    renderMods();
  }
}

// ---- rendering ----------------------------------------------------------------------------

function note(text) {
  alert(text);
}

// the repository the site was built from (build.json), or elekloader's
const repository = () => (/^[\w.-]+\/[\w.-]+$/.test(st.build?.repository || '') ? st.build.repository : 'elekloader/elekloader');
// the repository the shop's list and its forms are in (build.json's, the build's SHOP_REPO), or elekloader's shop
const shopRepository = () => (/^[\w.-]+\/[\w.-]+$/.test(st.build?.shop_repository || '') ? st.build.shop_repository : 'elekloader/shop');

function renderAbout(r) {
  const b = r.build || {};
  const commit = b.commit ? b.commit.slice(0, 7) : '';
  $('about').replaceChildren(...[
    `elekloader ${st.info.version}`,
    b.release ? (b.same_as_release ? ` (the package of release ${b.release})`
      : ` (newer than release ${b.release}: the package as of`) : '',
    commit ? [b.release && !b.same_as_release ? ' ' : ' · commit ',
      el('a', { href: `https://github.com/${repository()}/commit/${b.commit}`, rel: 'noreferrer' }, commit),
      b.release && !b.same_as_release ? ')' : ''] : '',
    ` · Python ${r.python} in Pyodide ${r.pyodide}`,
    b.zip_sha256 ? ` · elekloader.zip sha256 ${b.zip_sha256.slice(0, 16)}…` : '',
  ].flat());
}

function renderStock() {
  const s = st.stock;
  const box = $('stock');
  if (!s) { box.hidden = true; return; }
  box.hidden = false;
  if (s.ok) {
    box.className = 'stock ok';
    box.replaceChildren(
      el('p', { class: 'big' }, `✓ ${s.device} · OS ${s.os}`),
      el('p', { class: 'muted' }, `${s.file} · sha256 ${s.sha256}`),
      el('p', { class: 'muted' }, s.dev.card_file
        ? 'You get a .syx and the card file (.bin) for this device.'
        : 'You get a .syx for this device.'),
    );
  } else {
    box.className = 'stock bad';
    box.replaceChildren(
      el('p', { class: 'big' }, `✗ ${s.file} is not a stock OS file elekloader knows`),
      el('p', {}, s.error),
      s.supported ? el('p', { class: 'muted' }, 'Supported: ' + s.supported + '.') : '',
    );
  }
}

function rowStatus(d) {
  const on = st.enabled.has(d.path);
  if (d.error) return ['err', 'Invalid file'];
  if (!d.fits && dev()) return ['off', 'For ' + (d.for_label || '?')];
  if (!on) return ['off', dev() ? 'Disabled' : 'Choose your stock file'];
  const s = st.check && st.check.status && st.check.status[d.path];
  return s || ['off', 'Checking…'];
}

// A ticked mod that needs a mod that is not ticked (machines, for a Digitone machine you added yourself): a + beside
// its "Needs ..." for each one this page can provide. It ticks yours when you have one for this stock OS, or adds the
// shop's (the newest for this OS, with what that one needs) and ticks it.
function needButtons(d, on, cls) {
  if (!on || cls !== 'warn' || !dev()) return [];
  const have = new Set([...st.enabled].map(desc).filter(Boolean).map(x => x.id));
  const newest = xs => xs.sort((a, b) => cmpVer(a.version, b.version)).pop();
  return (d.requires || []).filter(r => r !== 'core' && !have.has(r)).map(r => {
    const mine = newest(st.mods.filter(x => x.fits && !x.error && x.id === r));
    const item = !mine && newest(shop.items.filter(i => i.available && i.id === r && i.device === dev().key
      && i.os === st.stock.os));
    if (!mine && !item) {
      return BUILDER ? el('a', { class: 'add-need', href: SHOP_URL, title: `Find ${r} in the Mod Shop`,
        'aria-label': `Find ${r} in the Mod Shop` }, '\u2197') : null;
    }
    const name = (mine || item).title || r;
    return el('button', {
      type: 'button', class: 'add-need', disabled: st.busy,
      title: `Add ${name} to the build` + (item ? ', from the shop' : ''), 'aria-label': `Add ${name} to the build`,
      onclick: async ev => {
        if (mine) {
          await tickWithCore(mine.path);
          remember();
          changed();
          toast(`${name} ticked.`);
        } else {
          try {
            await bring(shopVersions(item).filter(i => !owned(i)));
            await tickWithCore(d.path);          // the mod that needs it: its tick takes the version the build links with
            remember();
            changed();
            toast(`${name} added and ticked.`);
          } catch (err) {
            note('Not added: ' + err.message);
          }
        }
      },
    }, '+');
  }).filter(Boolean);
}

function renderMods() {
  const rows = $('mod-rows');
  const order = (st.check && st.check.load_order) || {};
  let hidden = 0;
  const shown = st.mods.filter(d => {
    if (d.builtin && d.id === 'core' && !shownCore(d)) return false;   // the site's other cores for that OS
    if (spareVersion(d)) return false;                                 // another version of it is in the build
    const other = !d.error && !d.fits && dev();
    if (other && !st.enabled.has(d.path) && !S.showOther) { hidden++; return false; }
    return true;
  });
  shown.sort((a, b) => {
    const oa = order[a.path] || 0, ob = order[b.path] || 0;
    return ((oa === 0) - (ob === 0)) || (oa - ob) || ((a.id !== 'core') - (b.id !== 'core'))
      || a.id.localeCompare(b.id) || a.file.localeCompare(b.file);
  });
  rows.replaceChildren(...shown.map(d => {
    const on = st.enabled.has(d.path);
    const [cls, text] = rowStatus(d);
    const box = el('input', {
      type: 'checkbox', checked: on, disabled: st.busy || !dev() || (!d.fits && !on),
      'aria-label': (on ? 'Disable ' : 'Enable ') + d.title,
      onchange: () => toggle(d.path),
    });
    return el('tr', {
      class: ['row-' + cls, st.selected === d.path ? 'sel' : ''].join(' '),
      onclick: e => {
        if (e.target.closest('input,button')) return;
        st.selected = d.path;
        renderMods();
      },
    },
    el('td', { class: 'on' }, box),
    el('td', {}, el('span', { class: 'title' }, d.title || d.file),
      el('span', { class: 'file' }, d.builtin ? `${d.file} · built in`
        : shopItem(d) ? `${d.file} · from the shop` : d.file)),
    el('td', {}, d.version || ''),
    el('td', { class: 'state' }, el('span', { class: 'pill ' + cls }, text), ...needButtons(d, on, cls)),
    el('td', { class: 'num' }, d.error ? '' : kb(d.ram || 0)),
    el('td', { class: 'num' }, order[d.path] || ''),
    el('td', { class: 'x' }, d.builtin ? '' : el('button', {
      type: 'button', class: 'remove', title: 'Remove ' + d.file, 'aria-label': 'Remove ' + d.file,
      disabled: st.busy, onclick: () => removeMod(d.path),
    }, '×')));
  }));
  if (!shown.length) {
    rows.append(el('tr', {}, el('td', { colspan: 7, class: 'empty' },
      dev() ? 'No mods for this firmware yet: add one from the library, or your own .elemod file, below.'
        : 'Add mods from the library, or your own .elemod files, below.')));
  }
  const n = shown.filter(d => st.enabled.has(d.path)).length;
  $('mod-count').textContent = `${n} of ${shown.length} mods enabled`
    + (hidden ? ` · ${hidden} for other firmware hidden` : '');
  $('enable-all').disabled = $('disable-all').disabled = st.busy || !dev();
  renderDetails();
  renderLibrary();                     // what is owned and ticked shows on its cards
  renderChrome();
}

function renderDetails() {
  const box = $('details');
  const d = st.selected && desc(st.selected);
  if (!d) { box.replaceChildren(el('p', { class: 'muted' }, 'Select a mod to see what it does and what it changes.')); return; }
  box.replaceChildren(...detailParts(d));
}

// what a mod file says about itself (the build view's details, and a card's sheet)
function detailParts(d) {
  const [cls, text] = rowStatus(d);
  const sec = (title, ...kids) => [el('h4', {}, title), ...kids];
  const parts = [
    el('h3', {}, d.title || d.file),
    el('p', { class: 'muted' }, [d.id, d.version && 'version ' + d.version, d.category, d.file].filter(Boolean).join(' · ')),
    el('span', { class: 'pill ' + cls }, text.toUpperCase()),
  ];
  if (d.error) {
    parts.push(el('p', { class: 'bad' }, d.error));
  } else {
    parts.push(el('p', { class: 'desc' }, d.description || 'No description.'));
    if (d.format === 1) {
      parts.push(...sec('Whole build', el('p', { class: 'muted' },
        'This file is one complete CFW build. It cannot be combined with separate mods.')));
    }
    parts.push(...sec('For', el('p', { class: d.fits ? '' : 'warn' }, d.for_label || '?')));
    const ids = new Set([...st.enabled].map(p => (desc(p) || {}).id));
    parts.push(...sec('Requires', d.requires.length
      ? el('ul', {}, d.requires.map(r => el('li', { class: ids.has(r) ? 'ok' : 'bad' },
        (ids.has(r) ? '✓ ' : '✗ ') + r + (ids.has(r) ? '  enabled' : '  not enabled'))))
      : el('p', { class: 'muted' }, 'Nothing.')));
    if (d.conflicts.length) parts.push(...sec('Incompatible with', el('p', { class: 'muted' }, d.conflicts.join(', '))));
    const mem = [];
    if (d.ram) mem.push(kb(d.ram) + ' of RAM');
    if (d.fast) mem.push(d.fast + ' bytes of fast SRAM');
    for (const [name, lo, hi] of d.regions || []) mem.push(`${name}: ${hex(lo)}-${hex(hi)}`);
    if (mem.length) parts.push(...sec('Memory', el('p', { class: 'muted' }, mem.join('; '))));
    parts.push(...sec(`Patch sites in the main OS (${d.sites.length})`, el('ul', { class: 'sites' },
      d.sites.map(([addr, n, kind, tgt]) => el('li', {}, el('code', {}, hex(addr)),
        ` ${n} bytes, ${kind}${tgt ? '  → ' + tgt : ''}`)))));
    if (d.events && d.events.length) {
      parts.push(...sec('Handles (through core)', el('ul', {}, d.events.map(([ev, ord, fn]) =>
        el('li', {}, `${ev} → ${fn} (order ${ord})`)))));
    }
    if (d.adds_to && d.adds_to.length) parts.push(...sec('Adds entries to', el('p', { class: 'muted' }, d.adds_to.join(', '))));
    if (d.tables && d.tables.length) parts.push(...sec('Provides tables', el('p', { class: 'muted' }, d.tables.join(', '))));
    if (d.names && d.names.length) parts.push(...sec('Claims', el('p', { class: 'muted' }, d.names.join(', '))));
    parts.push(...sec('Licence', el('p', { class: 'muted' }, d.license || 'not stated')));
    parts.push(...sec('File', el('p', { class: 'muted mono' }, `${d.file}\nsha256 ${d.sha256}`)));
  }
  return parts;
}

function renderCheck(r) {
  const box = $('check');
  if (!dev()) {
    box.replaceChildren(el('p', { class: 'muted' }, 'Choose your stock OS file first.'));
  } else if (!r) {
    box.replaceChildren(el('p', { class: 'muted' }, 'Checking…'));
  } else if (r.ok) {
    const kids = [el('p', { class: 'head ok' },
      `✓ No conflicts: ${r.order.length} mods, ${r.sites} patch sites. Ready to build.`)];
    if (r.format === 2) {
      kids.push(el('p', { class: 'muted' }, 'Load order (fixed by the linker, the same result in any order): '
        + r.order.join('  ›  ')));
      const meter = (label, [used, size], fmt) => el('div', { class: 'meter' },
        el('span', { class: 'label' }, label),
        el('span', { class: 'track' }, el('span', { class: 'fill' })),
        el('span', { class: 'muted' }, size ? fmt(used, size) : 'none on this device'));
      const ram = meter('RAM', r.ram, (u, s) => `${(u / 1024).toFixed(1)} / ${(s / 1024).toFixed(0)} KB`);
      const fast = meter('Fast SRAM', r.fast, (u, s) => `${u} / ${s} bytes`);
      ram.querySelector('.fill').style.width = (r.ram[1] ? 100 * r.ram[0] / r.ram[1] : 0) + '%';
      fast.querySelector('.fill').style.width = (r.fast[1] ? 100 * r.fast[0] / r.fast[1] : 0) + '%';
      kids.push(ram, fast);
    } else {
      kids.push(el('p', { class: 'muted' }, `A whole build: ${r.order.join(', ')}.`));
    }
    kids.push(el('p', { class: 'muted small' }, `Checked in ${r.ms} ms.`));
    box.replaceChildren(...kids);
  } else {
    box.replaceChildren(
      el('p', { class: 'head ' + (r.empty ? 'muted' : 'bad') }, (r.empty ? '' : '⚠ ') + r.headline),
      r.problems.length ? el('ul', { class: 'problems' }, r.problems.map(x => el('li', {}, x))) : '',
      r.empty ? el('p', { class: 'muted' }, 'Tick mods in the list to enable them.') : '',
    );
  }
  renderBuildButton();
}

function renderBuildButton() {
  const d = dev();
  $('version-rule').textContent = d
    ? (d.exact_len ? `exactly ${d.version_len} characters` : `1 to ${d.version_len} characters`) : '';
  $('build').disabled = !(st.ready && d && st.check && st.check.ok && st.versionOk && !st.busy
    && st.checkedFor === [...st.enabled].sort().join('\n'));
  $('build').textContent = st.busy ? 'Building…' : 'Build firmware';
  for (const id of ['version', 'out-name']) $(id).disabled = st.busy || !d;
  for (const id of ['add-mods', 'save-profile', 'profile']) $(id).disabled = st.busy;
  $('delete-profile').disabled = st.busy || !cur();
}

function renderProfiles() {
  const sel = $('profile');
  sel.replaceChildren(...S.profiles.map(p => el('option', { value: p.id }, `${p.name} (${osLabel(p)})`)));
  sel.value = S.current || '';
  renderChrome();
}


function renderResult(r, ms) {
  $('step-result').hidden = false;
  const box = $('result');
  if (!r.ok) {
    box.replaceChildren(
      el('p', { class: 'head bad' }, '✗ The firmware was not built'),
      el('pre', { class: 'error' }, r.error),
      el('p', { class: 'muted small' }, `After ${secs(ms)}.`),
    );
    box.scrollIntoView({ behavior: 'smooth', block: 'start' });
    return;
  }
  const d = dev();
  const facts = [
    ['Device', `${r.device}, OS ${r.os}`],
    ['Mods', r.mods.join(', ')],
    ['OS version shown', r.version],
    ['sha256 (.syx)', r.sha256],
    ['Size', mb(r.bytes)],
    ['Untouched', r.untouched.join('; ')],
    ['Main OS', r.gap != null ? `unpacks in place with ${(r.gap / 1024).toFixed(0)} KB to spare`
      : `depacks to the patched image (${r.inplace})`],
    ['Flash', `ends ${r.flash_end}, ${(r.headroom / 1048576).toFixed(1)} MB to spare`],
    ['Built in', `${secs(ms)}, in this browser`],
  ];
  const ack = el('input', { type: 'checkbox', id: 'ack' });
  const links = el('div', { class: 'downloads' }, r.files.map(f => {
    const url = URL.createObjectURL(new Blob([f.data], {
      type: f.name.endsWith('.json') ? 'application/json' : 'application/octet-stream' }));
    st.urls.push(url);
    const main = /\.(syx|bin)$/.test(f.name);
    return el('a', { class: 'dl ' + (main ? 'main' : ''), href: url, download: f.name,
      'aria-disabled': 'true', tabindex: '-1' },
    el('span', {}, `Download ${f.name}`),
    el('span', { class: 'muted small' }, `${main ? mb(f.bytes) : kb(f.bytes)} · sha256 ${f.sha256.slice(0, 16)}…`));
  }));
  const gate = () => {
    for (const a of links.querySelectorAll('a')) {
      a.setAttribute('aria-disabled', ack.checked ? 'false' : 'true');
      a.tabIndex = ack.checked ? 0 : -1;
    }
  };
  links.addEventListener('click', e => { if (!ack.checked) e.preventDefault(); });
  ack.addEventListener('change', gate);
  box.replaceChildren(
    el('p', { class: 'head ok' }, '✓ Firmware built and verified'),
    el('table', { class: 'facts' }, facts.map(([k, v]) => el('tr', {}, el('th', {}, k),
      el('td', { class: k.startsWith('sha') ? 'mono' : '' }, v)))),
    el('div', { class: 'recovery' },
      el('h3', {}, 'Before you flash: how to get back to stock'),
      el('p', {}, 'Only the main OS changes and the bootloader is never touched, so your stock OS '
        + 'file always recovers the unit. If the custom OS does not start: '
        + (r.recovery || (d && d.recovery) || 'see the README') + '.'),
      el('p', {}, 'Flash it like any OS update, with your own SysEx tool or, for the Octatrack, '
        + 'the card. This page never talks to your device. ',
      el('a', { href: 'https://github.com/irpina/elekloader#flash-it', rel: 'noreferrer' },
        'How to flash, and how to recover')),
      el('label', { class: 'ack' }, ack, ' I know how to get my unit back to stock')),
    links,
    el('details', {}, el('summary', {}, 'The build log'),
      el('ol', { class: 'log' }, r.log.map(([t, line]) => el('li', {}, el('span', { class: 't' }, t.toFixed(2) + ' s'), ' ', line)))),
  );
  box.scrollIntoView({ behavior: 'smooth', block: 'start' });
}

// ---- New profile: a name, and the stock OS in now or another file ----

function openNewProfile() {
  const sd = dev();
  $('ps-name').value = uniqueName(S.profiles.length ? 'Profile' : 'Default');
  $('ps-same-row').hidden = !sd;
  $('ps-same-label').textContent = sd ? `${sd.name} · OS ${st.stock.os}` : '';
  $(sd ? 'ps-same' : 'ps-other').checked = true;
  $('ps-error').hidden = true;
  renderNewProfile();
  $('profile-sheet').showModal();
  $('ps-name').select();
}

function renderNewProfile() {
  $('ps-copy-row').hidden = !(dev() && $('ps-same').checked);
}

async function createProfile() {
  const name = $('ps-name').value.trim();
  const clash = S.profiles.some(p => p.name === name);
  $('ps-error').hidden = !!name && !clash;
  $('ps-error').textContent = !name ? 'Give it a name.' : 'There is a profile with that name already.';
  if (!name || clash) return;
  const same = dev() && $('ps-same').checked;
  const copy = $('ps-copy').checked;
  $('profile-sheet').close();
  if (same) {
    const p = makeProfile(name, st.stock);
    S.current = p.id;
    if (!copy) st.enabled = await freshTicks(false);
    remember();
    renderProfiles();
    changed();
    toast(`Profile "${name}": ${osLabel(p)}.`);
  } else {
    const p = makeProfile(name);
    p.empty = true;                    // its stock file ticks the core only
    await switchProfile(p.id);
    location.hash = '#build';
    toast(`Profile "${name}" made. Now drop in its stock OS file.`);
  }
}

// ---- wiring ---------------------------------------------------------------------------------

const STOCK_MAX = 64 << 20, MOD_MAX = 16 << 20;

async function takeFiles(list) {
  if (!st.ready) {                                // held, and taken as soon as the engine is ready
    st.held = [...list];
    note('The build engine is still loading: your file goes in as soon as it is ready.');
    return;
  }
  if (st.busy) { note('Wait for the build to finish.'); return; }
  const files = [...list];
  const exts = (st.info.exts || ['.elemod', '.modwerk', '.dtmod']);
  const mods = files.filter(f => exts.some(x => f.name.toLowerCase().endsWith(x)));
  const rest = files.filter(f => !mods.includes(f));
  const big = mods.filter(f => f.size > MOD_MAX).concat(rest.filter(f => f.size > STOCK_MAX));
  if (big.length) note('Too large to be a stock OS file or a mod: ' + big.map(f => f.name).join(', '));
  const okMods = mods.filter(f => f.size <= MOD_MAX);
  if (okMods.length) await addMods(okMods);
  const stock = rest.filter(f => f.size <= STOCK_MAX);
  if (stock.length > 1) note('Drop one stock OS file at a time.');
  else if (stock.length) await setStock(stock[0].name, await stock[0].arrayBuffer());
}

function wire() {
  // the builder: its links to the shop's site, and its home is the build
  for (const a of document.querySelectorAll('[data-shop-link]')) a.href = SHOP_URL;
  if (BUILDER) {
    const brand = document.querySelector('.brand');
    brand.href = '#build';
    brand.setAttribute('aria-label', 'elekloader: build firmware');
  }
  // a drop zone opens its file chooser on a click or Enter (a drop anywhere is taken below)
  for (const [drop, input] of [['stock-drop', 'stock-file'], ['mods-drop', 'mod-files']]) {
    $(drop).addEventListener('click', () => $(input).click());
    $(drop).addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); $(input).click(); } });
  }
  $('stock-file').addEventListener('change', e => { takeFiles(e.target.files); e.target.value = ''; });
  $('tg-device').addEventListener('change', e => { tgDevice = e.target.value; renderTelosGuide(); });
  $('tg-drop').addEventListener('click', () => $('stock-file').click());
  $('tg-drop').addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); $('stock-file').click(); } });
  $('telos-banner-close').addEventListener('click', () => { S.telosBannerHidden = true; saveSettings(); renderTelosBanner(); });
  $('add-mods').addEventListener('click', () => $('mod-files').click());
  // the shop's More menu: shut by a pick in it, or a click anywhere else
  document.addEventListener('click', e => {
    for (const m of document.querySelectorAll('details.more-menu[open]')) {
      if (!m.contains(e.target) || e.target.closest('.more-pop a')) m.open = false;
    }
  });
  $('mod-files').addEventListener('change', e => { takeFiles(e.target.files); e.target.value = ''; });
  // drop anywhere: mods by their extension, anything else as the stock file
  document.addEventListener('dragover', e => { e.preventDefault(); document.body.classList.add('dragging'); });
  document.addEventListener('dragleave', e => { if (!e.relatedTarget) document.body.classList.remove('dragging'); });
  document.addEventListener('drop', e => {
    e.preventDefault();
    document.body.classList.remove('dragging');
    if (e.dataTransfer && e.dataTransfer.files.length) takeFiles(e.dataTransfer.files);
  });
  $('enable-all').addEventListener('click', () => {
    // every mod that links, with one of the site's cores: the one a build of them takes
    const mods = st.mods.filter(d => d.format === 2 && d.fits && !(d.builtin && d.id === 'core') && !olderVersion(d));
    const core = coreFor(linked(mods));
    st.enabled = new Set([...mods, core].filter(Boolean).map(d => d.path));
    remember();
    changed();
  });
  $('disable-all').addEventListener('click', () => { st.enabled.clear(); remember(); changed(); });
  $('show-other').checked = S.showOther;
  $('show-other').addEventListener('change', e => { S.showOther = e.target.checked; saveSettings(); renderMods(); });
  $('profile').addEventListener('change', e => switchProfile(e.target.value));
  $('save-profile').addEventListener('click', openNewProfile);
  $('ps-create').addEventListener('click', createProfile);
  $('ps-cancel').addEventListener('click', () => $('profile-sheet').close());
  $('ps-name').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); createProfile(); } });
  for (const id of ['ps-same', 'ps-other']) $(id).addEventListener('change', renderNewProfile);
  $('delete-profile').addEventListener('click', async () => {
    const p = cur();
    if (!p || !confirm(`Delete the profile "${p.name}"? (Its mods stay added.)`)) return;
    S.profiles = S.profiles.filter(x => x !== p);
    if (p.sha && !S.profiles.some(x => x.sha === p.sha)) Files.del('stock:' + p.sha).catch(() => {});
    const next = S.profiles.find(inUse) || S.profiles[0];
    if (next) {
      await switchProfile(next.id);
    } else {                                 // none left: the stock file in makes a Default
      S.current = dev() ? makeProfile('Default', st.stock).id : null;
      remember();
      saveSettings();
      renderProfiles();
    }
  });
  $('version').addEventListener('input', () => versionChanged());
  $('out-name').addEventListener('input', () => { st.nameEdited = $('out-name').value.trim() !== ''; });
  $('build').addEventListener('click', build);
  $('remember').checked = S.remember;
  $('remember').addEventListener('change', async e => {
    S.remember = e.target.checked;
    saveSettings();
    $('forget').hidden = !S.remember;
    try {
      if (S.remember) {
        for (const [sha, f] of st.stockFiles) await Files.put('stock:' + sha, f);
        for (const [name, data] of st.modFiles) await Files.put('mod:' + name, { name, data });
      } else {
        await Files.clear();
      }
    } catch (err) {
      note('This browser would not keep the files: ' + err.message);
    }
  });
  $('forget').addEventListener('click', async () => {
    S.remember = false;
    saveSettings();
    $('remember').checked = false;
    $('forget').hidden = true;
    try { await Files.clear(); } catch { /* nothing kept */ }
  });
  $('search').addEventListener('input', e => {
    lib.query = e.target.value;
    if (view() !== 'library' && view() !== 'section') location.hash = '#library';
    renderLibrary();
    popAt = -1;
    renderPop(true);
  });
  wireFilter();
  $('f-sort').addEventListener('change', e => setFilter('sort', e.target.value || 'collection'));
  // Make your own mod and Submit your mod: the agent prompts, copied (the text is selectable if the clipboard is blocked)
  for (const [button, prompt, note] of [['copy-make', 'make-prompt', 'make-note'], ['copy-prompt', 'agent-prompt', 'copy-note']]) {
    $(button).addEventListener('click', async () => {
      let ok = false;
      try { await navigator.clipboard.writeText($(prompt).textContent); ok = true; } catch { /* selected below */ }
      if (!ok) {
        const r = document.createRange();
        r.selectNodeContents($(prompt));
        const s = getSelection();
        s.removeAllRanges();
        s.addRange(r);
      }
      $(note).textContent = ok ? 'Copied.' : 'Selected: press Ctrl+C (Cmd+C on a Mac).';
    });
  }
  // the sheets: their close buttons, and a click on the backdrop
  for (const [sheet, close] of [['mod-sheet', 'sheet-close'], ['about-sheet', 'about-close'], ['profile-sheet', 'ps-close']]) {
    $(close).addEventListener('click', () => $(sheet).close());
    $(sheet).addEventListener('click', e => { if (e.target === $(sheet)) $(sheet).close(); });
  }
  for (const id of ['about-open', 'tab-about']) $(id).addEventListener('click', () => $('about-sheet').showModal());
  // the top bar goes solid once the page scrolls under it
  $('content').addEventListener('scroll', () => $('topbar').classList.toggle('solid', $('content').scrollTop > 48),
    { passive: true });
  window.addEventListener('hashchange', route);
}

wire();
route();
renderMods();
renderBuildButton();
loadShop();
boot();
