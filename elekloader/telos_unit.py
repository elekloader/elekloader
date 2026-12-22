# SPDX-License-Identifier: GPL-2.0-or-later
"""TELOS's SysEx on a Drive Loader unit, and `elekloader mods` over it (drive-loader-ar2 0.21,
drive-loader-a4mk2 0.9 and newer: no /mods Data route, so TELOS is the only way in).

The requests are telos's tools/telos.py's (elekloader/telos, GPL-2.0-or-later), byte for byte:
F0 7D 54 4C, the command, a 7-bit sequence number, the body in Elektron's 7-bit groups, F7; the reply
has the command | 0x40, the same sequence number, then a status byte and the reply's body. The
commands are in the loaders' TELOS.md; READ (protocol 2) reads .build, .status, .store, .units,
active and any listed mod, up to 384 bytes a reply (the loop goes by each reply's own length).

The unit shows the computer a flat list of mods (the hidden library's entries, by file name): moves
are the MODS page's, so `elekloader mods mv` is refused here.

Protocol 3 (drive-loader-ar2 0.25, -a4mk2 0.11) adds the MODS page's folders and the rest a backup
needs: READ .tree (the folders, pointers and other files below /mods), LINK, UNLINK and MKDIR, names
to 63 bytes (64-byte name fields, ENTRY2), and .store and .units sent back (each waits as
<name>.new until the next boot). backup() and restore() use them: restore() puts the mods, the
folder layout and /mods/active back as backup() read them, and .store and .units for the next boot.
"""
import struct
import time
import zlib

from . import drive
from .datarpc import pack7, unpack7
from .elemod import ModError

HDR = bytes((0xF0, 0x7D, 0x54, 0x4C))
(C_INFO, C_ENTRY, C_BEGIN, C_DATA, C_END, C_SET, C_DELETE, C_RESTART, C_ABORT, C_FORMAT, C_READ,
 C_LINK, C_UNLINK, C_MKDIR, C_ENTRY2) = range(1, 16)
CHUNK = 512                                   # a DATA's bytes
READ_PROTOCOL = 2                             # INFO's protocol from which READ is there
TREE_PROTOCOL = 3                             # and from which .tree, LINK, UNLINK, MKDIR, ENTRY2, long names
S_BUSY, S_NOT_FOUND, S_NO_FIT, S_IN_USE = 1, 10, 12, 13
STATUS = {1: 'busy', 2: 'a message it could not read', 3: 'no store yet', 4: 'a file of that name is there',
          5: 'the unit lists 256 mods at most', 6: 'no room for it', 7: 'out of order',
          8: 'the CRC read back does not match', 9: 'the store write failed', 10: 'not on the unit',
          11: 'no upload in progress', 12: 'the build would not load with it',
          13: 'it is in the build or running: switch it off first (and restart, if it runs)',
          14: '+Drive mods are running: switch them off and restart, then format'}
NAME = 32                                     # a name's field: 31 bytes and a NUL
LONG = 64                                     # protocol 3's: 63 bytes and a NUL
PATH = 128                                    # LINK, UNLINK, MKDIR's path field
TITLE = 16
NO_FOLDERS = ('the unit has no /mods route (drive-loader-ar2 0.21, -a4mk2 0.9): folders and moves are '
              'the MODS page\'s, and TELOS lists the mods flat')


class UnitRefused(ModError):
    def __init__(self, text, status, body=b''):
        super().__init__(text)
        self.status, self.body = status, body


def request(cmd, seq, body=b''):
    return HDR + bytes((cmd, seq & 0x7F)) + pack7(body) + b'\xf7'


def parse_reply(raw):
    """-> (cmd, seq, status, body), or None for a message that isn't a TELOS reply"""
    raw = bytes(raw)
    if len(raw) < 8 or raw[:4] != HDR or raw[-1] != 0xF7 or not raw[4] & 0x40:
        return None
    plain = unpack7(raw[6:-1])
    if not plain:
        return None
    return raw[4] & 0x3F, raw[5], plain[0], plain[1:]


def field(s, n):
    b = s.encode('latin-1')[:n - 1]
    return b + bytes(n - len(b))


def cstr(b):
    return bytes(b).split(b'\0', 1)[0].decode('latin-1')


class Unit:
    """TELOS on a unit through a port (send(bytes), receive(timeout) -> one SysEx message or None)."""

    def __init__(self, port, timeout=5.0):
        self.port, self.timeout, self.seq = port, timeout, 0
        self.protocol = None

    def _name(self, name):
        """a name's field: 64 bytes from protocol 3, else 32"""
        if self.protocol is None:
            self.info()
        return field(name, LONG if self.protocol >= TREE_PROTOCOL else NAME)

    def _need_tree(self, what):
        if self.protocol is None:
            self.info()
        if self.protocol < TREE_PROTOCOL:
            raise ModError('%s needs TELOS protocol 3 (drive-loader-ar2 0.25, -a4mk2 0.11); the unit has %d'
                           % (what, self.protocol))

    def call(self, cmd, body=b''):
        for _ in range(100):                  # BUSY: the last request is still being carried out
            self.seq = (self.seq + 1) & 0x7F
            self.port.send(request(cmd, self.seq, body))
            end = time.monotonic() + self.timeout
            while True:
                left = end - time.monotonic()
                raw = self.port.receive(left) if left > 0 else None
                if raw is None:
                    raise ModError('no reply from the unit to TELOS command 0x%02x' % cmd)
                r = parse_reply(raw)
                if r and r[0] == cmd and r[1] == self.seq:
                    break
            if r[2] != S_BUSY:
                break
            time.sleep(0.05)
        if r[2]:
            raise UnitRefused('the unit refused TELOS command 0x%02x: %s' % (cmd, STATUS.get(r[2], r[2])),
                              r[2], r[3])
        return r[3]

    def info(self):
        b = self.call(C_INFO)
        n, most = struct.unpack_from('>HH', b, 2)
        sectors, free, largest = struct.unpack_from('>III', b, 6)
        self.protocol = b[0]
        every = struct.unpack_from('>H', b, 26)[0] if b[0] >= TREE_PROTOCOL and len(b) >= 28 else n
        return {'protocol': b[0], 'entries': n, 'all': every, 'most': most, 'sectors': sectors, 'free': free,
                'largest': largest, 'version': cstr(b[18:26])}

    def entries(self):
        """every listed mod: from protocol 3 by ENTRY2, so names to 63 bytes too"""
        out, inf = [], self.info()
        long_ = inf['protocol'] >= TREE_PROTOCOL
        for i in range(inf['all'] if long_ else inf['entries']):
            b = self.call(C_ENTRY2 if long_ else C_ENTRY, bytes((i,)))
            size, crc = struct.unpack_from('>II', b, 4)
            out.append({'name': cstr(b[12:12 + (LONG if long_ else NAME)]), 'on': bool(b[0] & 1), 'size': size,
                        'crc': crc, 'state': b[1], 'code': b[2]})
        return out

    def read_file(self, name):
        """READ, chunk by chunk: the whole of `name` (.build, .status, .store, .units, active, a mod)."""
        out, total = bytearray(), None
        while total is None or len(out) < total:
            b = self.call(C_READ, struct.pack('>I', len(out)) + self._name(name))
            total, at = struct.unpack_from('>II', b)
            if at != len(out):
                raise ModError('READ %s: the unit answered offset %d for %d' % (name, at, len(out)))
            if len(b) == 8 and len(out) < total:
                raise ModError('READ %s: no bytes at %d of %d' % (name, len(out), total))
            out += b[8:]
        if len(out) != total:
            raise ModError('READ %s: %d bytes for %d' % (name, len(out), total))
        return bytes(out)

    def add(self, name, data, on=False):
        title = name[:-7] if name.endswith('.elemod') else name
        self.call(C_BEGIN, struct.pack('>IIB', len(data), zlib.crc32(data), 1 if on else 0)
                  + self._name(name) + field(title, TITLE))
        try:
            for off in range(0, len(data), CHUNK):
                self.call(C_DATA, struct.pack('>I', off) + data[off:off + CHUNK])
            self.call(C_END)
        except UnitRefused as x:
            if x.status != S_NO_FIT:          # only END answers it: saved, its SET on refused
                self._abort()
            raise
        except ModError:
            self._abort()
            raise

    def _abort(self):
        try:
            self.call(C_ABORT)
        except ModError:
            pass

    def set(self, name, on):
        self.call(C_SET, bytes((1 if on else 0,)) + self._name(name))

    def remove(self, name):
        self.call(C_DELETE, self._name(name))

    # ---- protocol 3 ----

    def tree(self):
        """READ .tree -> [('D', 'drums/', None), ('P', 'drums/kick.elemod', 'kick.elemod'),
        ('F', 'x/notes.txt', 12)]: the folders, the pointers with the library entry each names, and
        the other files below /mods, to 3 folders deep"""
        self._need_tree('READ .tree')
        out = []
        for line in self.read_file('.tree').decode('latin-1').splitlines():
            kind, rest = line[:1], line[2:]
            if kind == 'D':
                out.append(('D', rest, None))
            elif kind in 'PF' and '\t' in rest:
                path, val = rest.rsplit('\t', 1)
                out.append((kind, path, int(val) if kind == 'F' else val))
        return out

    def link(self, path, entry):
        """a pointer at `path` (below /mods, its folders made) to the listed mod `entry`"""
        self._need_tree('LINK')
        self.call(C_LINK, field(path, PATH) + field(entry, LONG))

    def unlink(self, path):
        """the pointer at `path` goes; the mod stays (the next boot drops one nothing names)"""
        self._need_tree('UNLINK')
        self.call(C_UNLINK, field(path, PATH))

    def mkdir(self, path):
        self._need_tree('MKDIR')
        self.call(C_MKDIR, field(path, PATH))

    def put_store(self, name, data):
        """.store or .units sent back: checked, it waits as <name>.new and the next boot puts it in place"""
        if name not in ('.store', '.units'):
            raise ModError('%r: only .store and .units are sent back' % name)
        self._need_tree('sending %s back' % name)
        self.add(name, data)

    def drop_pending(self, name):
        """a .store.new or .units.new sent and not yet put in place, dropped"""
        self._need_tree('dropping %s' % name)
        self.call(C_DELETE, self._name(name))


def _read_or_none(u, name):
    try:
        return u.read_file(name)
    except UnitRefused as x:
        if x.status == S_NOT_FOUND:
            return None
        raise


def active_names(raw):
    """/mods/active's lines ("<path> <CRC, 8 hex>"; a path may hold spaces, as "~T " names do) -> the
    file names, in order"""
    out = []
    for line in bytes(raw).decode('latin-1').splitlines():
        line = line.rstrip('\r\n')
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        head, _sp, crc = line.rpartition(' ')
        path = head if head and len(crc) == 8 and all(c in '0123456789abcdefABCDEF' for c in crc) else line
        out.append(path.rsplit('/', 1)[-1])
    return out


TRANSFERS = ('transfers/', '~T TRANSFERS/')   # the loaders' upload folder; a test build's (DL_TEST_DIR)


def switch_off_all(u):
    """Every mod in /mods/active off, last line first: SET checks the set left after each, so a mod
    another one requires (smpl-machines under temposlice) goes after the mods that need it."""
    for name in reversed(active_names(_read_or_none(u, 'active') or b'')):
        u.set(name, False)


def backup(u):
    """Everything restore() needs, read over TELOS (protocol 3): {'mods': {name: bytes}, 'tree':
    u.tree(), 'active': [names in order], 'active_raw', 'store', 'units' (bytes or None)}. Each mod is
    checked against its listed size."""
    u._need_tree('backup')
    mods = {}
    for e in u.entries():
        data = u.read_file(e['name'])
        if len(data) != e['size']:
            raise ModError('backup: %s read %d bytes for %d' % (e['name'], len(data), e['size']))
        mods[e['name']] = data
    active_raw = _read_or_none(u, 'active') or b''
    active = active_names(active_raw)
    return {'mods': mods, 'tree': u.tree(), 'active': active, 'active_raw': active_raw,
            'store': _read_or_none(u, '.store'), 'units': _read_or_none(u, '.units')}


def restore(u, b, store=True):
    """Put backup() `b` back: each mod uploaded (a same-name one replaced), the folders made, every
    pointer linked, the transfers/ pointers the uploads made and the backup didn't have unlinked, the
    mods in /mods/active switched on in their order (the others off), and with `store` .store and
    .units sent to wait for the next boot. Then the tree and the list are read again and compared:
    -> a list of what differs (empty when it all came back)."""
    u._need_tree('restore')
    before = {p for k, p, _v in u.tree() if k == 'P'}
    for name, data in b['mods'].items():
        u.add(name, data)
    for kind, path, val in b['tree']:
        if kind == 'D':
            u.mkdir(path.rstrip('/'))
    want = {(p, v) for k, p, v in b['tree'] if k == 'P'}
    for path, entry in sorted(want):
        u.link(path, entry)
    paths = {p for p, _v in want}
    for kind, path, _v in u.tree():
        if kind == 'P' and path.startswith(TRANSFERS) and path not in paths and path not in before:
            u.unlink(path)
    switch_off_all(u)                     # all off, then on in order: SET on appends a line
    for name in b['active']:
        u.set(name, True)
    if store:
        for name, key in (('.store', 'store'), ('.units', 'units')):
            if b.get(key):
                u.put_store(name, b[key])
    diffs = []
    now = {(k, p, v if k == 'P' else None) for k, p, v in u.tree()}
    for k, p, v in b['tree']:
        if (k, p, v if k == 'P' else None) not in now and k != 'F':
            diffs.append('missing %s %s' % ({'D': 'folder', 'P': 'pointer'}[k], p))
    ents = {e['name']: e for e in u.entries()}
    for name, data in b['mods'].items():
        if name not in ents or ents[name]['size'] != len(data):
            diffs.append('mod %s not back whole' % name)
    got = active_names(_read_or_none(u, 'active') or b'')
    if got != b['active']:
        diffs.append('active is %s, was %s' % (got, b['active']))
    return diffs


class TelosMods:
    """`elekloader mods` (datarpc.run) on a unit with no /mods route: the same calls, over TELOS."""

    folder = '/mods'

    def __init__(self, unit):
        self.u = unit

    def path(self, name):
        most = (LONG if (self.u.protocol or 0) >= TREE_PROTOCOL else NAME) - 1
        if not name or '/' in name or len(name.encode('latin-1', 'replace')) > most:
            raise ModError('%r is not a mod name on the unit (flat, up to %d bytes): %s' % (name, most,
                                                                                          NO_FOLDERS))
        return '%s/%s' % (self.folder, name)

    def ls(self, sub=''):
        if sub:
            raise ModError(NO_FOLDERS)
        return [(e['name'], 2, e['size']) for e in self.u.entries()]

    def walk(self):
        return [(n, size) for n, _k, size in self.ls()]

    def get(self, name):
        """-> (None, the bytes): no container on TELOS"""
        if not name.startswith('.') and name != 'active':
            self.path(name)
        return None, self.u.read_file(name)

    def get_next(self, name):
        return self.get(name)

    def status(self):
        try:
            return self.u.read_file('.status').decode('utf-8', 'replace')
        except ModError:
            return None

    def room(self, build):
        """the largest upload the unit takes now: INFO's largest run (or stage), in bytes"""
        return self.u.info()['largest'] * 512 or None

    def build(self):
        return drive.load_build(self.u.read_file('.build')), None

    def upload(self, name, raw, head=None):
        self.path(name)
        self.u.add(name, bytes(raw))
        return 'saved'

    def rm(self, name):
        self.path(name)
        try:
            self.u.remove(name)
        except UnitRefused as x:
            if x.status == S_IN_USE:
                raise ModError('%s is in the build or in use: switch it off (and restart) first' % self.path(name))
            raise

    def set_active(self, names):
        """/mods/active as `names`, in order: the others off, then each on (SET checks the set each time)"""
        names = [n.rsplit('/', 1)[-1] for n in names]
        for e in self.u.entries():
            if e['on'] and e['name'] not in names:
                self.u.set(e['name'], False)
        for n in names:
            self.u.set(n, True)

    def mkdir(self, sub, head=None):
        if (self.u.protocol or 0) < TREE_PROTOCOL:
            raise ModError(NO_FOLDERS)
        self.u.mkdir(sub.strip('/'))

    def move(self, frm, to, head=None, folder=None):
        raise ModError(NO_FOLDERS)

    def is_folder(self, sub):
        return False


def telos_mods(port):
    """-> TelosMods when the unit answers TELOS with READ (protocol 2), else None (an older loader:
    its /mods route, datarpc.Mods)."""
    u = Unit(port, timeout=2.0)
    try:
        inf = u.info()
    except ModError:
        return None
    if inf['protocol'] < READ_PROTOCOL:
        return None
    u.timeout = 5.0
    return TelosMods(u)
