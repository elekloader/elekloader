# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes js/test/telos-vectors.json: what TELOS's own tools/telos.py (elekloader/telos) sends and gets for its `unit`
commands against the fake unit of its tests (tests/test_telos.py's FakeUnit, upload.c's rules over a card image), so
test/telos.test.ts can check telos.ts sends the same bytes and says the same. Also its requests, reply parsing and
mod_entry. The protocol's home is the telos repository (upload.c and tools/telos.py), so this reads a checkout of it.
Run from the repository root:

    python js/tools/telos_vectors.py --telos <telos checkout>
"""
import argparse
import contextlib
import io
import json
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT)

from elekloader.elemod import ModError                     # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('--telos', required=True, help='a checkout of elekloader/telos (tools/telos.py, tests/test_telos.py)')
ap.add_argument('--out', default=os.path.join(ROOT, 'js', 'test', 'telos-vectors.json'))
a = ap.parse_args()
sys.path.insert(0, os.path.join(a.telos, 'tools'))
sys.path.insert(0, os.path.join(a.telos, 'tests'))
import telos                                               # noqa: E402
from test_telos import FakeUnit                            # noqa: E402

telos.time.sleep = lambda s: None                          # BUSY's wait: the replay has no clock
telos.prog = lambda: 'telos'                               # how a hint names the tool: as installed


def lcg(seed, n):
    """tools/vectors.py's generator (test/helpers.ts lcg)."""
    out, s = bytearray(n), seed & 0xFFFFFFFF
    for i in range(n):
        s = (s * 1664525 + 1013904223) & 0xFFFFFFFF
        out[i] = s >> 24
    return bytes(out)


class Recorder:
    """A port that records each request and the replies read after it."""

    def __init__(self, inner, noise=False):
        self.inner, self.log, self.noise = inner, [], noise

    def send(self, raw):
        self.log.append({'send': bytes(raw).hex(), 'replies': []})
        self.inner.send(raw)
        if self.noise:                     # what the client skips: a message of someone else's, a stale reply
            r = self.inner.replies
            r.insert(0, b'\xf0\x00\x20\x3c\x10\x00\x01\x02\xf7')
            r.insert(1, telos.HDR + bytes((raw[4] | 0x40, (raw[5] - 1) & 0x7F)) + b'\x00\x00\xf7')

    def receive(self, timeout):
        raw = self.inner.receive(timeout)
        self.log[-1]['replies'].append(None if raw is None else bytes(raw).hex())
        return raw


class Silent:
    def send(self, raw):
        self.sent = bytes(raw)

    def receive(self, timeout):
        return None


class States(FakeUnit):
    """Entries with boot states and codes, as a unit reports them after a boot."""

    def do(self, cmd, b):
        st, out = super().do(cmd, b)
        if cmd == telos.C_ENTRY and not st:
            out = bytes((out[0], b[0] % 4, 21 if b[0] % 4 == 2 else 0)) + out[3:]
        return st, out


class WriteFails(FakeUnit):
    """A card write that fails at the second DATA: the client aborts the upload."""

    def do(self, cmd, b):
        if cmd == telos.C_DATA and int.from_bytes(b[:4], 'big'):
            return 9, b''
        return super().do(cmd, b)


class Args:
    port, off, device = None, False, 'digitone-mk1'

    def __init__(self, cmd, **kw):
        self.cmd, self.mods, self.name = cmd, [], None
        self.__dict__.update(kw)


def mod(name, device='digitone-mk1', title='HELLO (TELOS)', pad=0, **more):
    m = {'format': 2, 'id': name.split('.')[0], 'version': '0.1', 'title': title, 'target': {'device': device}}
    m.update(more)
    m['pad'] = lcg(len(name), pad).hex() if pad else ''
    data = json.dumps(m).encode()
    with open(name, 'wb') as f:
        f.write(data)
    return data


def err(f):
    try:
        f()
    except ModError as e:
        return str(e)
    return None


out = {'chunk': telos.CHUNK, 'hint': {str(k): v for k, v in getattr(telos, 'HINT', {}).items()}, 'requests': [],
       'replies': [], 'sessions': [], 'entries': []}
tmp = tempfile.mkdtemp()
os.chdir(tmp)                                              # the files by bare name: mod_entry's path is its name
files = {'hello.elemod': mod('hello.elemod', pad=700), 'big-one.elemod': mod('big-one.elemod', title='Big: one', pad=60),
         'quiet.elemod': mod('quiet.elemod', title='', pad=10)}

# ---- requests and replies ------------------------------------------------------------------------------------------
for cmd, seq, n in ((1, 1, 0), (2, 127, 1), (3, 128, 57), (4, 5, 516), (6, 0x55, 33), (10, 200, 0), (4, 9, 13)):
    body = lcg(cmd * 1000 + n, n)
    out['requests'].append({'cmd': cmd, 'seq': seq, 'body': body.hex(), 'raw': telos.request(cmd, seq, body).hex()})
from elekloader.datarpc import pack7                       # noqa: E402
for raw in (telos.HDR + bytes((0x41, 3)) + pack7(b'\x00' + lcg(7, 30)) + b'\xf7',
            telos.HDR + bytes((0x44, 9)) + pack7(b'\x07') + b'\xf7',
            telos.HDR + bytes((0x01, 3)) + pack7(b'\x00\x01\x02') + b'\xf7',        # a request, not a reply
            b'\xf0\x7d\x54\x4d\x41\x03\x00\x00\x00\xf7',                              # another id
            telos.HDR + bytes((0x41, 3)) + b'\xf7',                                    # too short
            telos.HDR + bytes((0x41, 3, 0, 0)) + b'\xf7' + b''):                       # nothing in the groups
    r = telos.parse_reply(raw)
    out['replies'].append({'raw': raw.hex(), 'parsed': None if r is None else [r[0], r[1], r[2], r[3].hex()]})


# ---- sessions: the CLI's commands and Unit's calls, against the fake unit ----------------------------------------
def session(name, unit, steps, noise=False, device='digitone-mk1'):
    rec = Recorder(unit, noise)
    u = telos.Unit(rec, device_key=device)
    res = []
    for step in steps:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                v = step(u, rec)
            res.append({'ok': v})
        except ModError as e:
            res.append({'error': str(e)})
    out['sessions'].append({'name': name, 'device': device, 'steps': [s.args for s in steps], 'results': res,
                            'log': rec.log})


def cli(cmd, **kw):
    def f(u, rec):
        telos.unit_main(Args(cmd, **kw), rec)
        return None
    f.args = {'cmd': cmd, **kw}
    return f


def call(what, *args):
    def f(u, rec):
        v = getattr(u, what)(*args)
        return v
    f.args = {'call': what, 'args': list(args)}
    return f


open('a.img', 'wb').close()
session('a fresh unit: add formats, then sends, list, on, off, remove, restart', FakeUnit('a.img'), [
    call('info'),
    cli('add', mods=['hello.elemod', 'big-one.elemod']),
    cli('add', mods=['quiet.elemod'], off=True),
    call('read'),
    cli('off', name='hello.elemod'),
    cli('on', name='quiet.elemod'),
    cli('add', mods=['hello.elemod']),                       # the same name again: removed, then sent
    cli('remove', name='big-one.elemod'),
    call('read'),
    cli('restart'),
    cli('off', name='nope.elemod'),                          # refused: not in the store
    cli('format'),
    call('info'),
])
open('b.img', 'wb').close()
fake = FakeUnit('b.img', busy=3)
session('busy, and replies to skip', fake, [call('info'), call('format'), call('read')], noise=True)
open('c.img', 'wb').close()
st = States('c.img')
st.store = True
session('boot states and codes', st, [cli('add', mods=['hello.elemod', 'big-one.elemod', 'quiet.elemod']), call('read')])
open('d.img', 'wb').close()
wf = WriteFails('d.img')
wf.store = True
session('a write that fails: the upload is aborted', wf, [cli('add', mods=['hello.elemod']), call('read')])
open('e.img', 'wb').close()
session('no store yet', FakeUnit('e.img'), [call('read'), cli('on', name='hello.elemod')])

# ---- the Analog Rytm MKII: its Drive Loader answers TELOS on /mods (tests/test_telos.py's FakeRytm) --------------
RYTM = 'analog-rytm-mk2'
files['rytm-hello.elemod'] = mod('rytm-hello.elemod', device=RYTM, pad=300)
files['rytm-solo.elemod'] = mod('rytm-solo.elemod', device=RYTM, title='Solo', pad=1500)
files['rytm-big.elemod'] = mod('rytm-big.elemod', device=RYTM, pad=3000)
files['rytm-pfill.elemod'] = mod('rytm-pfill.elemod', device=RYTM, title='Payload fill')
from test_telos import FakeRytm                            # noqa: E402
r = FakeRytm()
session('the Rytm: add with no format or removal, off, remove, restart, and the refusals', r, [
    call('info'),
    cli('add', mods=['rytm-hello.elemod', 'rytm-solo.elemod'], device=RYTM),
    call('read'),
    cli('add', mods=['rytm-solo.elemod'], device=RYTM),     # the same name again: over the file, no DELETE
    cli('remove', name='rytm-solo.elemod', device=RYTM),    # refused S_IN_USE: in /mods/active
    cli('off', name='rytm-hello.elemod', device=RYTM),
    cli('remove', name='rytm-hello.elemod', device=RYTM),
    cli('restart', device=RYTM),
    cli('format', device=RYTM),                             # refused S_RUNNING
    call('read'),
], device=RYTM)
r = FakeRytm()
r.misfit['rytm-pfill.elemod'] = (33, 64, '')
r.misfit['rytm-big.elemod'] = (17, 0, 'ram 12 KB')
session('the Rytm: a file the build would not load with is saved and left off', r, [
    cli('add', mods=['rytm-hello.elemod', 'rytm-pfill.elemod', 'rytm-big.elemod'], device=RYTM),
    call('read'),
    call('set', 'rytm-pfill.elemod', True),
], device=RYTM)
session('the Rytm: a file over the stage is refused before anything is sent', FakeRytm(largest=2), [
    cli('add', mods=['rytm-hello.elemod', 'rytm-big.elemod'], device=RYTM),
    call('read'),
], device=RYTM)

# ---- the Analog Four MKII: the same handler over its loader's own store (tests/test_telos.py's FakeA4) -----------
A4 = 'analog-four-mk2'
files['a4-hello.elemod'] = mod('a4-hello.elemod', device=A4, pad=300)
files['a4-solo.elemod'] = mod('a4-solo.elemod', device=A4, title='Solo', pad=6000)
files['a4-new.elemod'] = mod('a4-new.elemod', device=A4, title='New', pad=6000)
from test_telos import FakeA4                              # noqa: E402
r = FakeA4()
session('the A4: add, the same name over its file, off, remove, restart and the refusals', r, [
    call('info'),
    cli('add', mods=['a4-hello.elemod', 'a4-solo.elemod'], device=A4),
    call('read'),
    cli('add', mods=['a4-solo.elemod'], device=A4),         # the same name again: over the file, no DELETE
    cli('remove', name='a4-solo.elemod', device=A4),        # refused S_IN_USE: in /mods/active
    cli('off', name='a4-hello.elemod', device=A4),
    cli('remove', name='a4-hello.elemod', device=A4),
    cli('restart', device=A4),
    cli('format', device=A4),                               # refused S_RUNNING
    call('info'),
], device=A4)
r = FakeA4(sectors=60)
session('the A4: no free run for a replacement stops the send, nothing removed', r, [
    cli('add', mods=['a4-solo.elemod'], device=A4),
    cli('add', mods=['a4-new.elemod', 'a4-solo.elemod'], device=A4),
    call('read'),
], device=A4)
session('the A4: a file over the largest free run is refused before anything is sent', FakeA4(sectors=8), [
    cli('add', mods=['a4-hello.elemod', 'a4-solo.elemod'], device=A4),
], device=A4)
r = FakeA4(most=1)
session('the A4: past the names it lists', r, [
    cli('add', mods=['a4-hello.elemod', 'a4-new.elemod'], device=A4),
], device=A4)

sil = Silent()
out['silent'] = err(lambda: telos.Unit(sil, timeout=0.01).info())

# ---- mod_entry ----------------------------------------------------------------------------------------------------
docs = {
    'hello.elemod': files['hello.elemod'],
    'big-one.elemod': files['big-one.elemod'],
    'quiet.elemod': files['quiet.elemod'],
    'notitle.elemod': json.dumps({'id': 'my-mod', 'target': {'device': 'digitone-mk1'}}).encode(),
    'noid.elemod': json.dumps({'target': {'device': 'digitone-mk1'}}).encode(),
    'top.elemod': json.dumps({'device': 'digitone-mk1', 'title': 'a very long title, longer than fourteen'}).encode(),
    'other.elemod': json.dumps({'id': 'x', 'target': {'device': 'digitakt-mk1'}}).encode(),
    'nodevice.elemod': json.dumps({'id': 'x'}).encode(),
    'list.elemod': b'[1, 2]',
    'utf8.elemod': json.dumps({'title': 'möde (x)', 'target': {'device': 'digitone-mk1'}}).encode(),
    'a-file-name-that-is-too-long-for-it.elemod': json.dumps({'target': {'device': 'digitone-mk1'}}).encode(),
    # store_name: Modwerk's names, its .modwerk ending, a long name cut with its CRC tag, a cut inside UTF-8
    'cc-recall-0.1.0-experimental-os1.54.elemod': json.dumps({'id': 'cc-recall', 'target': {'device': 'digitone-mk1'}}).encode(),
    'midi-expression-0.13.0-experimental-os1.54.elemod': json.dumps({'target': {'device': 'digitone-mk1'}}).encode(),
    'kitbank-0.2.0.modwerk': json.dumps({'id': 'kitbank', 'target': {'device': 'digitone-mk1'}}).encode(),
    'quick-velocity-aftertouch-assign-0.8.0-experimental-os1.74.elemod': json.dumps({'target': {'device': 'digitone-mk1'}}).encode(),
    'möde-mit-einem-sehr-langen-namen-für-den-speicher.modwerk': json.dumps({'target': {'device': 'digitone-mk1'}}).encode(),
}
for n, data in docs.items():
    with open(n, 'wb') as f:
        f.write(data)
    for dev in ('digitone-mk1', 'digitakt-mk1'):
        try:
            e = telos.mod_entry(n, telos._Dev(dev))
            r = {'name': e['name'], 'title': e['title'], 'on': e['on']}
        except ModError as x:
            r = {'error': str(x)}
        out['entries'].append({'name': n, 'device': dev, 'raw': data.hex(), 'result': r})
with open('bad.elemod', 'wb') as f:
    f.write(b'{x')
out['bad_json'] = err(lambda: telos.mod_entry('bad.elemod', telos._Dev('digitone-mk1')))
out['files'] = {n: d.hex() for n, d in files.items()}

with open(a.out, 'w', newline='\n') as f:
    json.dump(out, f, indent=1)
    f.write('\n')
print('wrote %s: %d sessions, %d requests' % (a.out, len(out['sessions']), sum(len(s['log']) for s in out['sessions'])))
