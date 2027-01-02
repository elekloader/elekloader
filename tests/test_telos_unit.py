# SPDX-License-Identifier: GPL-2.0-or-later
"""elekloader.telos_unit: TELOS's SysEx client and `elekloader mods` over it (drive-loader-ar2 0.21,
drive-loader-a4mk2 0.9: no /mods route), against a made-up unit that answers as the loaders' telos.c."""
import os
import struct
import sys
import unittest
import zlib

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from elekloader import telos_unit as T  # noqa: E402
from elekloader.datarpc import pack7, unpack7  # noqa: E402
from elekloader.elemod import ModError  # noqa: E402


class FakeUnit:
    """A port: send() takes a request, receive() gives its reply, as telos.c answers."""

    def __init__(self, files, on=(), protocol=2):
        self.files = dict(files)              # name -> bytes: the listed mods
        self.extra = {}                       # .build, .status, .store, .units, active
        self.on = list(on)
        self.protocol = protocol
        self.out = []
        self.up = None
        self.reads = 0

    def send(self, raw):
        raw = bytes(raw)
        assert raw[:4] == T.HDR and raw[-1] == 0xF7
        cmd, seq, body = raw[4], raw[5], unpack7(raw[6:-1])
        st, rb = self.handle(cmd, body)
        self.out.append(T.HDR + bytes((cmd | 0x40, seq)) + pack7(bytes((st,)) + rb) + b'\xf7')

    def receive(self, timeout):
        return self.out.pop(0) if self.out else None

    def names(self):
        return sorted(self.files)

    def handle(self, cmd, b):
        if cmd == T.C_INFO:
            return 0, struct.pack('>BBHHIII', self.protocol, 1, len(self.files), 256, 100, 90, 80) + b'0.5\0\0\0\0\0'
        if cmd == T.C_ENTRY:
            n = self.names()[b[0]]
            return 0, (bytes((n in self.on, 0, 0, 0)) + struct.pack('>II', len(self.files[n]), 0)
                       + T.field(n, 32) + T.field(n[:-7], 16))
        if cmd == T.C_READ:
            if self.protocol < 2:
                return 2, b''
            self.reads += 1
            off, n = struct.unpack_from('>I', b)[0], T.cstr(b[4:36])
            data = self.extra.get(n, self.files.get(n) if not n.startswith('.') else None)
            if data is None:
                return T.S_NOT_FOUND, b''
            return 0, struct.pack('>II', len(data), off) + data[off:off + 384]
        if cmd == T.C_BEGIN:
            size, crc, on = struct.unpack_from('>IIB', b)
            self.up = [T.cstr(b[9:41]), size, crc, bytearray()]
            return 0, b''
        if cmd == T.C_DATA:
            self.up[3] += b[4:]
            return 0, struct.pack('>I', len(self.up[3]))
        if cmd == T.C_END:
            name, size, crc, data = self.up
            if zlib.crc32(data) != crc or len(data) != size:
                return 8, b''
            self.files[name] = bytes(data)
            return 0, b''
        if cmd == T.C_SET:
            n = T.cstr(b[1:33])
            if n not in self.files:
                return T.S_NOT_FOUND, b''
            if b[0] and n not in self.on:
                self.on.append(n)
            if not b[0] and n in self.on:
                self.on.remove(n)
            return 0, b''
        if cmd == T.C_DELETE:
            n = T.cstr(b[:32])
            if n in self.on:
                return T.S_IN_USE, b''
            if self.files.pop(n, None) is None:
                return T.S_NOT_FOUND, b''
            return 0, b''
        return 2, b''


class TelosModsTest(unittest.TestCase):
    def test_an_older_loader_keeps_its_route(self):
        self.assertIsNone(T.telos_mods(FakeUnit({}, protocol=1)))

    def test_lists_flat_and_reads_any_size(self):
        big = bytes(range(256)) * 5
        u = FakeUnit({'a.elemod': b'AAAA', 'big.elemod': big})
        u.extra['.status'] = b'drive-loader route\n'
        m = T.telos_mods(u)
        self.assertEqual(m.ls(), [('a.elemod', 2, 4), ('big.elemod', 2, 1280)])
        self.assertEqual(m.get('big.elemod'), (None, big))
        self.assertEqual(u.reads, 4)                       # 384 bytes a reply, as the loaders give
        self.assertEqual(m.status(), 'drive-loader route\n')
        self.assertEqual(m.room(None), 80 * 512)
        with self.assertRaises(ModError):
            m.get('.store')                                # not there
        for bad in (lambda: m.ls('drums'), lambda: m.mkdir('x'), lambda: m.move('a.elemod', 'b.elemod'),
                    lambda: m.path('drums/a.elemod')):
            with self.assertRaises(ModError):
                bad()

    def test_upload_remove_and_active(self):
        u = FakeUnit({'a.elemod': b'A', 'b.elemod': b'B'}, on=['a.elemod'])
        m = T.telos_mods(u)
        data = os.urandom(1300)
        self.assertEqual(m.upload('c.elemod', data), 'saved')
        self.assertEqual(u.files['c.elemod'], data)
        m.set_active(['c.elemod', 'b.elemod'])
        self.assertEqual(u.on, ['c.elemod', 'b.elemod'])
        with self.assertRaises(ModError):
            m.rm('b.elemod')                               # in the build
        m.rm('a.elemod')
        self.assertNotIn('a.elemod', u.files)


class ActiveNames(unittest.TestCase):
    def test_names_with_spaces_and_comments(self):
        raw = b'# chosen over TELOS\n.lib/~T a b.elemod 0123abcd\n.lib/kick.elemod DEADBEEF\n\n'
        self.assertEqual(T.active_names(raw), ['~T a b.elemod', 'kick.elemod'])


if __name__ == '__main__':
    unittest.main()
