# SPDX-License-Identifier: GPL-2.0-or-later
"""TELOS's SysEx on a Drive Loader unit, and `elekloader mods` over it (drive-loader-ar2 0.21,
drive-loader-a4mk2 0.9 and newer: no /mods Data route, so TELOS is the only way in).

The requests are telos's tools/telos.py's (elekloader/telos, GPL-2.0-or-later), byte for byte:
F0 7D 54 4C, the command, a 7-bit sequence number, the body in Elektron's 7-bit groups, F7; the reply
has the command | 0x40, the same sequence number, then a status byte and the reply's body. The
commands are in the loaders' TELOS.md; READ (protocol 2) reads .build, .status, .store, .units,
active and any listed mod, up to 384 bytes a reply (the loop goes by each reply's own length).

The unit shows the computer a flat list of mods (the hidden library's entries, by file name): folders
and moves are the MODS page's, so `elekloader mods mkdir` and `mv` are refused here.
"""
import struct
import time
import zlib

from . import drive
from .datarpc import pack7, unpack7
from .elemod import ModError

HDR = bytes((0xF0, 0x7D, 0x54, 0x4C))
C_INFO, C_ENTRY, C_BEGIN, C_DATA, C_END, C_SET, C_DELETE, C_RESTART, C_ABORT, C_FORMAT, C_READ = range(1, 12)
CHUNK = 512                                   # a DATA's bytes
READ_PROTOCOL = 2                             # INFO's protocol from which READ is there
S_BUSY, S_NOT_FOUND, S_NO_FIT, S_IN_USE = 1, 10, 12, 13
STATUS = {1: 'busy', 2: 'a message it could not read', 3: 'no store yet', 4: 'a file of that name is there',
          5: 'the unit lists 256 mods at most', 6: 'no room for it', 7: 'out of order',
          8: 'the CRC read back does not match', 9: 'the store write failed', 10: 'not on the unit',
          11: 'no upload in progress', 12: 'the build would not load with it',
          13: 'it is in the build or running: switch it off first (and restart, if it runs)',
          14: '+Drive mods are running: switch them off and restart, then format'}
NAME = 32                                     # a name's field: 31 bytes and a NUL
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
        return {'protocol': b[0], 'entries': n, 'most': most, 'sectors': sectors, 'free': free,
                'largest': largest, 'version': cstr(b[18:26])}

    def entries(self):
        out = []
        for i in range(self.info()['entries']):
            b = self.call(C_ENTRY, bytes((i,)))
            size, crc = struct.unpack_from('>II', b, 4)
            out.append({'name': cstr(b[12:44]), 'on': bool(b[0] & 1), 'size': size, 'crc': crc,
                        'state': b[1], 'code': b[2]})
        return out

    def read_file(self, name):
        """READ, chunk by chunk: the whole of `name` (.build, .status, .store, .units, active, a mod)."""
        out, total = bytearray(), None
        while total is None or len(out) < total:
            b = self.call(C_READ, struct.pack('>I', len(out)) + field(name, NAME))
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
                  + field(name, NAME) + field(title, TITLE))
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
        self.call(C_SET, bytes((1 if on else 0,)) + field(name, NAME))

    def remove(self, name):
        self.call(C_DELETE, field(name, NAME))


class TelosMods:
    """`elekloader mods` (datarpc.run) on a unit with no /mods route: the same calls, over TELOS."""

    folder = '/mods'

    def __init__(self, unit):
        self.u = unit

    def path(self, name):
        if not name or '/' in name or len(name.encode('latin-1', 'replace')) >= NAME:
            raise ModError('%r is not a mod name on the unit (flat, up to %d bytes): %s' % (name, NAME - 1,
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
        raise ModError(NO_FOLDERS)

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
