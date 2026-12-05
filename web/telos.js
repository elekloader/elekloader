// SPDX-License-Identifier: GPL-2.0-or-later
// The TELOS mods view (#telos): TELOS's store on a unit over Web MIDI (docs/WEB.md, "The TELOS view"). app.js imports
// this module the first time the view opens, and calls open() each time it does. The engine is js/'s TypeScript as
// the site serves it (engine/): telos.js, TELOS's tools/telos.py `unit` commands byte for byte, and drive.js, the
// build-checker. TELOS's protocol carries no build descriptor, so a file is checked against a build only when the
// user gives this view the build's .syx; the unit's boot checks every file again and shows its code (E<n>). On the
// Analog Rytm MKII and Analog Four MKII (telos.DEVICES' `drive`) TELOS is the Drive Loader, which answers the same
// requests on the +Drive's /mods: no store to format first, a file replaced where it is, and an on its build would not
// load with refused. The A4's (`driveStore`) is over the loader's own store: INFO gives its free room and largest run.

const V = new URL(import.meta.url).search;
const ENGINE = document.querySelector('meta[name="engine"]')?.content || 'engine';
const site = path => new URL(path + V, import.meta.url);
const [telos, drive] = await Promise.all([
  import(site(`./${ENGINE}/telos.js`).href), import(site(`./${ENGINE}/drive.js`).href)]);

const $ = id => document.getElementById(id);
function el(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === null || v === undefined || v === false) continue;
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else e.setAttribute(k, v === true ? '' : v);
  }
  for (const k of kids.flat()) if (k !== null && k !== undefined && k !== false) e.append(k instanceof Node ? k : String(k));
  return e;
}
const kb = n => (n >= 10240 ? `${Math.round(n / 1024)} KB` : n >= 1024 ? `${(n / 1024).toFixed(1)} KB` : `${n} B`);
const say = (id, text, cls = '') => { const e = $(id); e.textContent = text; e.className = `small ${cls}`; };

// ---- the port ------------------------------------------------------------------------------------------------

/** A Web MIDI input and output as telos.Unit's port: SysEx messages only, whole (F0 to F7). */
class MidiPort {
  constructor(input, output) {
    this.input = input; this.output = output; this.queue = []; this.waiting = null;
    input.onmidimessage = e => {
      if (e.data[0] !== 0xf0) return;
      const raw = new Uint8Array(e.data);
      if (this.waiting) { const w = this.waiting; this.waiting = null; w(raw); } else this.queue.push(raw);
    };
  }
  send(raw) { this.output.send(raw); }
  receive(ms) {
    if (this.queue.length) return Promise.resolve(this.queue.shift());
    return new Promise(res => {
      const t = setTimeout(() => { this.waiting = null; res(null); }, ms);
      this.waiting = raw => { clearTimeout(t); res(raw); };
    });
  }
  close() { this.input.onmidimessage = null; }
}

// ---- the state -------------------------------------------------------------------------------------------------

const WANTED = 'elekloader.telos.device';             // the device last chosen or connected, in this browser
const S = {
  access: null, port: null, unit: null, portName: '',
  info: null, entries: [],
  build: null,            // drive.Build from the user's .syx, for the check before a send
  pending: null,          // {files, device, title}: a shop card's files, sent once a unit is connected (sendShop)
  busy: false,
  wanted: (() => { try { return localStorage.getItem(WANTED) || ''; } catch { return ''; } })(),
};

async function busy(f) {
  if (S.busy) return;
  S.busy = true;
  $('view-telos').dataset.busy = '1';                    // for tests: a request is under way
  const held = [...$('view-telos').querySelectorAll('button, select')].filter(b => !b.disabled);
  for (const b of held) b.disabled = true;
  try { return await f(); } finally {
    S.busy = false;
    delete $('view-telos').dataset.busy;
    for (const b of held) b.disabled = false;
  }
}

const deviceKey = () => $('tm-device').value;

// ---- connect ---------------------------------------------------------------------------------------------------

function listDevices() {
  $('tm-device').replaceChildren(...telos.DEVICES.map(d => el('option', { value: d.key }, d.name)));
}

/** The device the user chose or last connected: it wins when several units' ports are there. */
function want(key) {
  S.wanted = key;
  try { localStorage.setItem(WANTED, key); } catch { /* storage off: this page only */ }
}

/** A unit's own USB port: its name starts "Elektron", maybe after Windows's "2 - " (an emulator's or a
 * virtual port's, loopMIDI's "rytm-emu in", doesn't). */
const unitPort = name => /^(\d+\s*-\s*)?elektron\b/i.test(name.trim());

/** The outputs a device matches (telos.deviceForPort), best first: the wanted device's, then a unit's own port. */
function ranked(outs) {
  const rank = ([o, d]) => (d.key === S.wanted ? 0 : 2) + (unitPort(o.name) ? 0 : 1);
  return outs.map(o => [o, telos.deviceForPort(o.name)]).filter(([, d]) => d).sort((a, b) => rank(a) - rank(b));
}

/** The chosen device's best output (a unit's own port first), if it has one. */
function pickPort() {
  const outs = S.access ? [...S.access.outputs.values()] : [];
  const hit = ranked(outs).find(([, d]) => d.key === deviceKey());
  if (hit) $('tm-port').value = hit[0].id;
}

async function listPorts() {
  const sel = $('tm-port');
  if (!navigator.requestMIDIAccess) {
    say('tm-conn', 'This browser has no Web MIDI. Chrome, Edge, Opera and Firefox have it.', 'bad');
    $('tm-connect-btn').disabled = true;
    return;
  }
  try {
    S.access = await navigator.requestMIDIAccess({ sysex: true });
  } catch (e) {
    say('tm-conn', `MIDI with SysEx was not allowed (${e.message || e}).`, 'bad');
    return;
  }
  const outs = [...S.access.outputs.values()];
  sel.replaceChildren(...outs.map(o => el('option', { value: o.id }, o.name)));
  const best = ranked(outs)[0];
  if (best) $('tm-device').value = best[1].key;
  pickPort();
  if (!outs.length) say('tm-conn', 'No MIDI ports. Connect the unit over USB, with USB CONFIG set to a mode with MIDI.', 'warn');
  S.access.onstatechange = () => { if (!S.port) listPorts(); };
}

function inputFor(out) {
  const ins = [...S.access.inputs.values()];
  return ins.find(i => i.name === out.name) || ins.find(i => i.manufacturer === out.manufacturer && i.name.split(' ')[0] === out.name.split(' ')[0]);
}

async function connect() {
  const out = S.access && S.access.outputs.get($('tm-port').value);
  if (!out) return;
  const input = inputFor(out);
  if (!input) { say('tm-conn', `No input port goes with ${out.name}.`, 'bad'); return; }
  if (S.port) S.port.close();
  S.port = new MidiPort(input, out);
  S.portName = out.name;
  S.unit = new telos.Unit(S.port, deviceKey());
  await busy(async () => {
    say('tm-conn', `Asking ${out.name}…`);
    try {
      await refresh();
    } catch (e) {
      $('tm-store').hidden = true;
      say('tm-conn', `${out.name}: ${e.message}`, 'bad');
      return;
    }
    want(S.unit.dev.key);
    say('tm-conn', `Connected: ${out.name}, TELOS ${S.info.version}`, 'ok');
  });
  if (S.info && S.pending) sendPending();
}

// ---- the store -------------------------------------------------------------------------------------------------

async function refresh() {
  S.info = await S.unit.info();
  S.entries = S.info.store ? await S.unit.read() : [];
  render();
}

function stateText(e) {
  const st = telos.STATE[e.state] ?? '?';
  if (!e.code) return st || 'not loaded';
  if (telos.HINT[e.code]) return `${st} E${e.code}: ${telos.HINT[e.code]}`;
  const c = drive.CODES[e.code];              // the unit gives the code alone, not the detail
  return `${st} E${e.code}` + (c ? `: ${c[1].replace('{detail}', '…').replace('{arg}', '?').replace('{why}', '…')}` : '');
}

function render() {
  const i = S.info, onDrive = S.unit.dev.drive;
  $('tm-store').hidden = false;
  $('tm-store-title').textContent = onDrive ? 'The mods in /mods' : 'The store';
  $('tm-info').replaceChildren(
    el('dt', {}, 'TELOS'), el('dd', {}, i.version),
    ...(onDrive ? [
      el('dt', {}, 'Mods'), el('dd', {}, `${i.entries} .elemod files below the +Drive's /mods`),
      ...(S.unit.dev.driveStore
        ? [el('dt', {}, 'Free'), el('dd', {}, `${kb(i.free * 512)} of ${kb(i.sectors * 512)} (largest run ${kb(i.largest * 512)}, the largest upload)`)]
        : [el('dt', {}, 'Uploads'), el('dd', {}, `up to ${kb(i.largest * 512)} each`)])] : [
      el('dt', {}, 'Store'), el('dd', {}, i.store ? `${i.entries} of ${i.most} mods` : 'none yet: the first send formats it'),
      ...(i.store ? [el('dt', {}, 'Free'), el('dd', {}, `${kb(i.free * 512)} of ${kb((i.sectors - telos.DATA) * 512)} (largest run ${kb(i.largest * 512)})`)] : [])]));
  const rows = S.entries.map(e => el('tr', { 'data-name': e.name },
    el('td', { title: e.title }, el('code', {}, e.name)),
    el('td', {}, e.title),
    el('td', { class: 'dm-num' }, kb(e.size)),
    el('td', { class: e.code ? 'bad' : e.state === 1 ? 'ok' : 'muted' }, stateText(e)),
    el('td', {},
      el('button', { type: 'button', class: 'dm-mini', 'aria-label': `Switch ${e.name} ${e.on ? 'off' : 'on'}`, onclick: () => toggle(e) }, e.on ? 'ON' : 'off'), ' ',
      el('button', { type: 'button', class: 'dm-mini dm-danger', 'aria-label': `Remove ${e.name}`, onclick: () => remove(e) }, 'Remove'))));
  if (!rows.length) rows.push(el('tr', {}, el('td', { colspan: 5, class: 'muted' }, onDrive ? 'No mods in /mods yet.' : 'No mods in the store yet.')));
  $('tm-list').replaceChildren(
    el('tr', {}, el('th', {}, 'File'), el('th', {}, 'Title'), el('th', { class: 'dm-num' }, 'Size'), el('th', {}, 'Last boot'), el('th', {}, 'Next boot')),
    ...rows);
}

async function toggle(e) {
  await busy(async () => {
    try { await S.unit.set(e.name, !e.on); } catch (x) { say('tm-msg', `${e.name}: ${x.message}`, 'bad'); return; }
    await refresh();
    say('tm-msg', `${e.name} is ${e.on ? 'OFF' : 'ON'} from the next boot.`, 'ok');
  });
}

/** Remove a mod from the store at once (no second press). */
async function remove(e) {
  await busy(async () => {
    try { await S.unit.remove(e.name); } catch (x) { say('tm-msg', `${e.name}: ${x.message}`, 'bad'); return; }
    await refresh();
    say('tm-msg', `Removed ${e.name}.`, 'ok');
  });
}

async function restart() {
  const onDrive = S.unit?.dev.drive;
  await busy(async () => {
    try { await S.unit.restart(); } catch (x) { say('tm-msg', x.message, 'bad'); return; }
    $('tm-store').hidden = true;
    if (S.port) S.port.close();
    S.port = S.unit = null;
    say('tm-conn', onDrive
      ? 'The unit restarts as the MODS page\'s APPLY & RESTART does, keeping the working project. Connect again once it is up to see what loaded.'
      : 'The unit restarts and links the store\'s mods that are on. Connect again once it is up to see what loaded.', 'ok');
  });
}

async function format() {
  const onDrive = S.unit?.dev.drive;
  if (!window.confirm(onDrive
    ? `Remove everything under /mods on ${S.portName}? Every mod file and folder in it is gone, and /mods/active with them. The unit refuses while +Drive mods run: switch them off and restart first.`
    : `Format TELOS's store on ${S.portName}? Every mod in it is gone (the unit keeps running the ones it loaded until it restarts).`)) return;
  await busy(async () => {
    try { await S.unit.format(); } catch (x) { say('tm-msg', x.message, 'bad'); return; }
    await refresh();
    say('tm-msg', onDrive ? 'Removed everything under /mods: it is empty.' : 'Formatted the store: it is empty.', 'ok');
  });
}

// ---- sending ---------------------------------------------------------------------------------------------------

/** The user's build, for the check: its .syx. */
async function pickBuild(file) {
  try {
    const b = drive.loadBuild(new Uint8Array(await file.arrayBuffer()));
    const dk = S.unit ? S.unit.dev.key : deviceKey();
    if (b.deviceKey !== dk) throw new Error(`it is a build for ${b.deviceKey}, and the ${S.unit ? 'unit connected' : 'device chosen'} is ${dk}`);
    S.build = b;
    say('tm-build', b.label(), 'mono');
  } catch (e) {
    S.build = null;
    say('tm-build', `${file.name}: ${e.message}`, 'bad');
  }
}

/** Read each file as the store keeps it (telos.modEntry), check them against the build if one is given (each with the
 * others sent with it), then send them all, or none. */
async function send(list) {
  if (!S.unit) return;
  const off = $('tm-off').checked;
  await busy(async () => {
    const files = await Promise.all([...list].map(async f => ({ name: f.name, raw: new Uint8Array(await f.arrayBuffer()) })));
    const entries = [];
    for (const f of files) {
      if (!/\.(elemod|modwerk)$/i.test(f.name)) { say('tm-msg', `REFUSED: ${f.name} is not an .elemod file; nothing was sent`, 'bad'); return; }
      try { entries.push(telos.modEntry(f.name, f.raw, S.unit.dev.key, !off)); } catch (e) { say('tm-msg', `REFUSED: ${e.message}; nothing was sent`, 'bad'); return; }
    }
    if (S.build) {
      const r = drive.check(S.build, entries.map(e => [e.name, e.data]));   // under their store names
      const bad = r.choices.filter(c => c.state !== drive.LOADED);
      if (bad.length) {
        say('tm-msg', `REFUSED: nothing was sent. ${bad.map(c => `${c.name}: E${c.code} ${c.why()}${c.code === 15 ? ` (${telos.HINT[15]})` : ''}`).join('; ')}`, 'bad');
        return;
      }
    }
    const progress = (e, d, n) => say('tm-msg', `Sending ${e.name}: ${Math.round(100 * d / n)}%`);
    let left = [];
    try {
      if (S.unit.dev.drive) left = await telos.sendDrive(S.unit, entries, progress);
      else await telos.send(S.unit, entries, progress);
    } catch (e) {
      // no free run for it (the A4's store): the view's own words, not telos.py's command line
      say('tm-msg', e instanceof telos.NoRoom
        ? `${e.file} not sent: no free run on the unit holds its ${e.kb} KB. Nothing was removed: remove a mod you no longer need below, then send again.` +
          (e.sent.length ? ` Sent before it: ${e.sent.join(', ')}.` : '')
        : e.message, 'bad');
      try { await refresh(); } catch { /* the message above says enough */ }
      return;
    }
    await refresh();
    const leftOff = new Set(left.map(l => l.name)), sent = entries.filter(e => !leftOff.has(e.name));
    const sentOn = sent.filter(e => e.on), sentOff = sent.filter(e => !e.on);
    const text = (sent.length ? `Sent ${sent.map(e => `${e.name} (${e.on ? 'on' : 'off'})`).join(', ')}${S.build ? ', each checked against the build' : ''}.` +
      (sentOn.length ? ` ${sentOn.length === sent.length ? (sentOn.length === 1 ? 'It loads' : 'They load') : `${sentOn.map(e => e.name).join(', ')} ${sentOn.length === 1 ? 'loads' : 'load'}`} after a restart.` : '') +
      (sentOff.length ? ` Switch ${sentOff.length === sent.length ? (sentOff.length === 1 ? 'it' : 'them') : sentOff.map(e => e.name).join(', ')} on to load ${sentOff.length === 1 ? 'it' : 'them'} at a restart.` : '') : '') +
      (left.length ? `${sent.length ? ' ' : ''}Sent but left off, the build would not load with ${left.length === 1 ? 'it' : 'them'}: ${left.map(l => `${l.name} (${l.why})`).join('; ')}.` : '');
    say('tm-msg', text, left.length ? 'bad' : 'ok');
  });
}

/** The device the page's TELOS steps are about (app.js: step 1's device, or your stock file's): chosen here too, while
 * no unit is connected, so Connect looks for that unit's port. */
export function prefer(device) {
  if (S.unit || !device || !telos.DEVICES.some(d => d.key === device) || deviceKey() === device) return;
  $('tm-device').value = device;
  want(device);
  pickPort();
}

// ---- a shop card's files ---------------------------------------------------------------------------------------

/** A card's Send to your TELOS unit (app.js): `files` are Files the shop lists for `device`, sent as a dropped file
 * is, with the same checks. Not connected yet: they wait, the device is chosen, and they go once Connect succeeds. */
export function sendShop(files, device, title) {
  S.pending = { files, device, title };
  if (S.unit && S.info && S.unit.dev.key === device) { sendPending(); return; }
  if (!S.unit) {
    $('tm-device').value = device;
    want(device);
    pickPort();
  }
  showPending();
}

function showPending() {
  const p = S.pending, box = $('tm-pending');
  box.hidden = !p;
  if (!p) return;
  const dev = telos.DEVICES.find(d => d.key === p.device);
  box.replaceChildren(`Ready to send ${p.title} (${p.files.map(f => f.name).join(', ')}) to your ${dev ? dev.name : p.device}: `,
    S.unit && S.unit.dev.key !== p.device ? `the connected unit is ${/^[AEIOU]/.test(S.unit.dev.name) ? 'an' : 'a'} ${S.unit.dev.name}. Connect your ${dev ? dev.name : p.device} to send it. `
      : 'connect it below and it is sent. ',
    el('button', { type: 'button', class: 'linkish', onclick: () => { S.pending = null; showPending(); } }, 'Cancel'));
}

async function sendPending() {
  const p = S.pending;
  if (!p || !S.unit || S.unit.dev.key !== p.device) { showPending(); return; }
  S.pending = null;
  showPending();
  await send(p.files);
}

// ---- wiring ----------------------------------------------------------------------------------------------------

listDevices();
$('tm-device').addEventListener('change', () => { want(deviceKey()); pickPort(); S.build = null; say('tm-build', ''); });
$('tm-port').addEventListener('change', () => {
  const out = S.access && S.access.outputs.get($('tm-port').value), d = out && telos.deviceForPort(out.name);
  if (d) { $('tm-device').value = d.key; want(d.key); }
});
$('tm-connect-btn').addEventListener('click', connect);
$('tm-restart-btn').addEventListener('click', restart);
$('tm-format-btn').addEventListener('click', format);
$('tm-build-pick').addEventListener('change', e => { const f = e.target.files[0]; e.target.value = ''; if (f) pickBuild(f); });
$('tm-pick').addEventListener('change', e => { const f = [...e.target.files]; e.target.value = ''; send(f); });
const drop = $('tm-drop');
drop.addEventListener('dragover', e => { e.preventDefault(); drop.classList.add('dm-over'); });
drop.addEventListener('dragleave', () => drop.classList.remove('dm-over'));
drop.addEventListener('drop', e => { e.preventDefault(); drop.classList.remove('dm-over'); send(e.dataTransfer.files); });
drop.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); $('tm-pick').click(); } });
let started = false;
/** The view is open: ask for MIDI the first time (the browser's prompt comes then, not when the page loads). */
export function open() {
  if (started) return;
  started = true;
  listPorts();
}
