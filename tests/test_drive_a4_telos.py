# SPDX-License-Identifier: GPL-2.0-or-later
"""TELOS's SysEx on the A4 MKII (drive-loader-a4mk2 0.3, telos.c), drive-loader-ar2's over the
A4's own store: the other boxes' commands, as TELOS's tools/telos.py sends them, mapped onto /mods.
From 0.4 the list is the hidden library (/mods/.lib, lib.h); an upload is written straight to a
reserved run of sectors and replaces the same-name entry, its pointers kept, or makes a new entry
with a pointer in transfers/; SET through the MODS page's check, written to /mods/active only when
the whole set loads; DELETE refused for a mod in the build or in use, else the entry and every
pointer to it go; FORMAT refused while mods run; RESTART as APPLY & RESTART; USB only.
tests/drive_a4_telos_host.c builds telos.c and store.c for the computer over a card in RAM, the
check stubbed.

    python tests/test_drive_a4_telos.py

Needs a C compiler (cc)."""
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
A4 = os.path.join(ROOT, 'mods', 'drive-loader-a4mk2')
INC = os.path.join(ROOT, 'elekloader', 'sdk', 'include')
DS_DATA, DS_END = 0x3000 + 2 * 320 + 8, 0x7a000      # fs.h: the store's data sectors

HDR = bytes((0xF0, 0x7D, 0x54, 0x4C))
INFO, ENTRY, BEGIN, DATA, END, SET, DELETE, RESTART, ABORT, FORMAT, READ, LINK, UNLINK, MKDIR, ENTRY2 = range(1, 16)
OK, BUSY, BAD, NO_STORE, EXISTS, DIR_FULL, NO_ROOM, ORDER, CRC, WRITE, NOT_FOUND, NO_UPLOAD = range(12)
NO_FIT, IN_USE, RUNNING = 12, 13, 14


def pack7(data):
    out = bytearray()
    for i in range(0, len(data), 7):
        g = data[i:i + 7]
        out.append(sum(0x40 >> j for j, b in enumerate(g) if b & 0x80))
        out += bytes(b & 0x7F for b in g)
    return bytes(out)


def unpack7(data):
    out = bytearray()
    for i in range(0, len(data), 8):
        hi = data[i]
        for j, b in enumerate(data[i + 1:i + 8]):
            out.append(b | (0x80 if hi & (0x40 >> j) else 0))
    return bytes(out)


def req(cmd, seq, body=b''):
    return 'sx ' + (HDR + bytes((cmd, seq)) + pack7(body) + b'\xf7').hex()


def name(s, n=32):
    b = s.encode()[:n - 1]
    return b + bytes(n - len(b))


def parse(line):
    raw = bytes.fromhex(line.split()[1])
    assert raw[:4] == HDR and raw[-1] == 0xF7 and raw[4] & 0x40, raw
    plain = unpack7(raw[6:-1])
    return raw[4] & 0x3F, raw[5], plain[0], plain[1:]


def mod(text):
    return text.replace(' ', '_')


class TelosTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, 'drive_a4_telos_host')
        subprocess.run(['cc', '-O1', '-Wall', '-Wno-unused-function', '-Wno-format-truncation', '-DDL_HOST', '-DDL_PAYLOAD_SKIP',
                        '-I', A4, '-I', INC, '-o', cls.exe, os.path.join(HERE, 'drive_a4_telos_host.c'),
                        os.path.join(A4, 'telos.c'), os.path.join(A4, 'store.c'), os.path.join(A4, 'lib.c')],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def run_(self, *lines):
        r = subprocess.run([self.exe], capture_output=True, text=True, check=True, input='\n'.join(lines) + '\n')
        for bad in ('TOO LONG', 'NOSTAGE', 'PUT FAILED'):
            self.assertNotIn(bad, r.stdout)
        return r.stdout.splitlines()

    def replies(self, *lines):
        return [parse(o) for o in self.run_(*lines) if o.startswith('OUT ')]

    TREE = ['file .lib/a.elemod AAAA', 'file .lib/b.elemod BBBBBB', 'file .lib/c.elemod C',
            'file .lib/a-2.elemod DUP', 'file a.elemod LIB:', 'file drums/b.elemod LIB:',
            'file drums/kicks/c.elemod LIB:', 'file drums/a.elemod LIB:a-2.elemod', 'file x/notes.txt n',
            'file active .lib/a.elemod %08x|' % zlib.crc32(b'AAAA'),
            'file .lib/' + 'q' * 40 + '.elemod long', 'boot .lib/a.elemod 1 0', 'boot .lib/b.elemod 2 17']

    def listing(self, *extra):
        lines = list(self.TREE) + list(extra) + [req(INFO, 1), 'tick 30']
        out = self.replies(*lines)
        cmd, seq, st, body = out[0]
        n = struct.unpack_from('>H', body, 2)[0]
        for i in range(n):                       # one at a time, each answered at the next tick
            lines += [req(ENTRY, 2 + i, bytes((i,))), 'tick 1']
        return self.replies(*lines)

    def test_info_and_entries_list_the_tree_flat(self):
        out = self.listing()
        room = [o for o in self.run_(*self.TREE, 'room') if o.startswith('ROOM')][0].split()
        cmd, seq, st, body = out[0]
        self.assertEqual((cmd, seq, st), (INFO, 1, OK))
        proto, store, n, most, secs, free, largest = struct.unpack_from('>BBHHIII', body)
        self.assertEqual((proto, store, n, most), (3, 1, 4, 256))   # protocol 3 (0.11); ENTRY's: the short names
        self.assertEqual(struct.unpack_from('>H', body, 26)[0], 5)  # every entry, the long one too (ENTRY2's)
        # the store's data sectors, its free ones and its largest free run
        self.assertEqual((secs, free, largest), (DS_END - DS_DATA, int(room[2]) // 512, int(room[1]) // 512))
        self.assertLess(free, secs)
        self.assertEqual(body[18:21], b'0.5')
        ents = {}
        for cmd, seq, st, b in out[1:]:
            self.assertEqual((cmd, st), (ENTRY, OK))
            nm = b[12:44].rstrip(b'\0').decode()
            ents[nm] = (b[0], b[1], b[2], struct.unpack_from('>II', b, 4), b[44:60].rstrip(b'\0').decode())
        # the library's entries, each once: drums/a.elemod points to a-2.elemod; the long name, the
        # pointers and notes.txt not listed
        self.assertEqual(ents, {
            'a.elemod': (1, 1, 0, (4, zlib.crc32(b'AAAA')), 'a'),
            'b.elemod': (0, 2, 17, (6, 0), 'b'),
            'c.elemod': (0, 0, 0, (1, 0), 'c'),
            'a-2.elemod': (0, 0, 0, (3, 0), 'a-2'),
        })

    def read(self, nm, off=0, *extra):
        out = self.replies(*self.TREE, *extra, req(READ, 9, struct.pack('>I', off) + name(nm)), 'tick 30')
        cmd, seq, st, body = out[-1]
        self.assertEqual((cmd, seq), (READ, 9))
        if st != OK:
            return st, None, None
        total, at = struct.unpack_from('>II', body)
        self.assertEqual(at, off)
        return st, total, body[8:]

    def test_read_gives_the_build_status_files_and_entries(self):
        """READ (0.9, protocol 2): with no /mods route, TELOS is the only way to read them"""
        self.assertEqual(self.read('.build'), (OK, 16, b'ELKD\0\0\0\x01\0\0\0\x10\x01\x02\x03\x04'))
        self.assertEqual(self.read('.status'), (OK, 31, b'drive-loader route\nhost status\n'))
        st, total, data = self.read('active')
        self.assertEqual((st, data), (OK, ('.lib/a.elemod %08x\n' % zlib.crc32(b'AAAA')).encode()))
        self.assertEqual(self.read('b.elemod'), (OK, 6, b'BBBBBB'))           # a listed entry: its library file
        self.assertEqual(self.read('b.elemod', 4), (OK, 6, b'BB'))
        self.assertEqual(self.read('b.elemod', 6), (OK, 6, b''))              # at the end: the size only
        self.assertEqual(self.read('.store', 0, 'file .store SSSS'), (OK, 4, b'SSSS'))
        self.assertEqual(self.read('.store')[0], NOT_FOUND)
        self.assertEqual(self.read('notes.txt')[0], NOT_FOUND)                # not a listed entry
        self.assertEqual(self.read('.lib')[0], NOT_FOUND)

    def test_read_takes_384_bytes_a_reply_from_any_offset(self):
        """384 a reply: packed, a full one stays under core_midi_try_send's 512 bytes"""
        big = 'file .lib/big.elemod ' + ''.join(chr(65 + i % 26) for i in range(1300))
        raw = [o for o in self.run_(*self.TREE, big, req(READ, 9, struct.pack('>I', 0) + name('big.elemod')),
                                    'tick 30') if o.startswith('OUT ')][-1]
        self.assertLessEqual(len(bytes.fromhex(raw.split()[1])), 512)
        st, total, data = self.read('big.elemod', 0, big)
        self.assertEqual((st, total, data), (OK, 1300, big[21:21 + 384].encode()))
        st, total, data = self.read('big.elemod', 1000, big)              # not on a sector
        self.assertEqual((st, total, data), (OK, 1300, big[21 + 1000:].encode()))

    def test_entry_past_the_end_and_a_bad_command(self):
        out = self.replies(*self.TREE, req(ENTRY, 5, b'\x09'), 'tick 30', req(0x22, 6))
        self.assertEqual([(c, s, st) for c, s, st, _b in out], [(ENTRY, 5, NOT_FOUND), (0x22, 6, BAD)])

    def test_a_request_while_one_is_carried_out_is_busy(self):
        out = self.replies(*self.TREE, req(INFO, 1), req(INFO, 2), 'tick 30', req(INFO, 3), 'tick 30')
        self.assertEqual([(c, s, st) for c, s, st, _b in out], [(INFO, 2, BUSY), (INFO, 1, OK), (INFO, 3, OK)])

    def test_not_telos_is_not_taken(self):
        out = self.run_('sx f000203c7d01f7')
        self.assertEqual(out, ['NOT TAKEN'])

    def upload(self, nm, data, on=0, seq=10, crc=None, chunk=512):
        c = zlib.crc32(data) if crc is None else crc
        lines = [req(BEGIN, seq, struct.pack('>IIB', len(data), c, on) + name(nm) + name(nm[:15], 16)), 'tick 30']
        for i, off in enumerate(range(0, len(data), chunk)):
            lines.append(req(DATA, seq + 1 + i, struct.pack('>I', off) + data[off:off + chunk]))
        lines += [req(END, (seq + 100) & 0x7F), 'tick 40']
        return lines

    def test_an_upload_goes_to_transfers_and_a_same_name_one_replaces_where_it_is(self):
        new = b'N' * 1300
        out = self.run_(*self.TREE, *self.upload('new.elemod', new), 'tree')
        r = [parse(o) for o in out if o.startswith('OUT ')]
        self.assertEqual([st for _c, _s, st, _b in r], [OK, OK, OK, OK, OK])
        self.assertEqual(struct.unpack('>I', r[1][3])[0], 512)        # DATA answers where it got to
        self.assertIn('.lib/new.elemod=1300', out[-1])               # the entry, and its pointer
        self.assertIn('transfers/new.elemod=4', out[-1])
        out = self.run_(*self.TREE, *self.upload('c.elemod', b'C2' * 10), 'tree')
        self.assertIn('.lib/c.elemod=20', out[-1])                   # the entry replaced, its pointer kept
        self.assertIn('drums/kicks/c.elemod=4', out[-1])
        self.assertNotIn('transfers', out[-1])                       # no second pointer
        out = self.run_(*self.TREE, 'file transfers/new.elemod LIB:a.elemod', *self.upload('new.elemod', b'N'), 'tree')
        self.assertIn('transfers/new-2.elemod=14', out[-1])          # the name taken there: -2, naming new
        self.assertIn('transfers/new.elemod=12', out[-1])            # the other one's, kept

    def test_upload_order_crc_and_abort(self):
        data = b'Z' * 1100
        lines = self.TREE + [req(BEGIN, 1, struct.pack('>IIB', len(data), zlib.crc32(data), 0) + name('z.elemod')
                                 + name('z', 16)), 'tick 30',
                             req(DATA, 2, struct.pack('>I', 512) + data[512:1024]),       # out of order
                             req(DATA, 3, struct.pack('>I', 0) + data[:512]),
                             req(ABORT, 4), req(DATA, 5, struct.pack('>I', 512) + data[512:1024]),
                             'busy']
        out = self.run_(*lines)
        r = [parse(o) for o in out if o.startswith('OUT ')]
        self.assertEqual([st for _c, _s, st, _b in r], [OK, ORDER, OK, OK, NO_UPLOAD])
        self.assertEqual(out[-1], 'BUSY 0 0')                        # the stage was never taken
        out = self.replies(*self.TREE, *self.upload('z.elemod', data, crc=1234))
        self.assertEqual(out[-1][2], CRC)
        out = self.run_(*self.TREE, req(BEGIN, 1, struct.pack('>IIB', (DS_END - DS_DATA) * 512, 0, 0) + name('big.elemod')
                                        + name('b', 16)), 'tick 30',
                        req(BEGIN, 2, struct.pack('>IIB', 5, 0, 0) + name('../x.elemod') + name('b', 16)),
                        'tick 30', req(BEGIN, 3, struct.pack('>IIB', 5, 0, 0) + name('x.txt') + name('b', 16)),
                        'tick 30')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT ')], [NO_ROOM, BAD, BAD])

    def test_an_upload_left_gives_its_run_back(self):
        big = 64 << 20
        out = self.run_(*self.TREE, 'room', req(BEGIN, 1, struct.pack('>IIB', big, 0, 0) + name('z.elemod')
                                                + name('z', 16)), 'tick 30', 'room', 'tick 250', 'room')
        rooms = [int(o.split()[2]) for o in out if o.startswith('ROOM')]
        self.assertEqual(rooms[0] - rooms[1], big)                   # reserved while it lasts
        self.assertEqual(rooms[2], rooms[0])                         # 10 s without DATA: back

    def test_the_bytes_land_on_the_card_and_read_back(self):
        data = bytes(range(0x20, 0x7f)) * 11 + b'tail'               # two whole sectors and a part
        out = self.run_(*self.TREE, *self.upload('bytes.elemod', data), 'cat .lib/bytes.elemod')
        self.assertEqual(out[-1], 'CAT ' + data.decode())

    def test_a_route_upload_and_telos_keep_their_own_runs(self):
        """TELOS's reservation is a slot of its own (DS_RES_TELOS): the store's others don't drop it."""
        data = b'R' * 700
        lines = [req(BEGIN, 10, struct.pack('>IIB', len(data), zlib.crc32(data), 0) + name('r.elemod')
                     + name('r', 16)), 'tick 30', 'file other.elemod written meanwhile']
        lines += [req(DATA, 11, struct.pack('>I', 0) + data[:512]), req(DATA, 12, struct.pack('>I', 512) + data[512:]),
                  req(END, 13), 'tick 40', 'tree']
        out = self.run_(*self.TREE, *lines)
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, OK, OK, OK])
        self.assertIn('.lib/r.elemod=700', out[-1])
        self.assertIn('other.elemod=', out[-1])

    def test_set_on_checks_the_whole_set_and_writes_active(self):
        out = self.run_(*self.TREE, req(SET, 1, b'\x01' + name('c.elemod')), 'tick 60', 'cat active')
        checks = [o for o in out if o.startswith('CHECK')]
        self.assertEqual(checks, ['CHECK 2 .lib/a.elemod .lib/c.elemod'])
        self.assertEqual(parse([o for o in out if o.startswith('OUT')][0])[2], OK)
        self.assertEqual(out[-1], 'CAT # chosen over TELOS|.lib/a.elemod %08x|.lib/c.elemod %08x|'
                         % (zlib.crc32(b'AAAA'), zlib.crc32(b'C')))

    def test_set_refused_names_the_refusal_and_writes_nothing(self):
        out = self.run_(*self.TREE, 'file .lib/c.elemod REFUSE', req(SET, 1, b'\x01' + name('c.elemod')),
                        'tick 60', 'cat active')
        cmd, seq, st, body = parse([o for o in out if o.startswith('OUT')][0])
        self.assertEqual((cmd, st), (SET, NO_FIT))
        code, _z, arg = struct.unpack_from('>BBH', body)
        self.assertEqual((code, arg, body[4:].rstrip(b'\0')), (17, 5, b'x'))
        self.assertEqual(out[-1], 'CAT .lib/a.elemod %08x|' % zlib.crc32(b'AAAA'))

    def test_set_off_leaves_the_file_out(self):
        out = self.run_(*self.TREE, req(SET, 1, b'\x00' + name('a.elemod')), 'tick 60', 'cat active')
        self.assertIn('CHECK 0', out)
        self.assertEqual(out[-1], 'CAT # chosen over TELOS|')

    def test_set_waits_for_the_pages_save(self):
        out = self.replies(*self.TREE, 'pagebusy 1', req(SET, 1, b'\x01' + name('c.elemod')), 'tick 60')
        self.assertEqual(out[0][2], BUSY)

    def test_end_with_on_sets_it_and_answers_for_both(self):
        out = self.run_(*self.TREE, *self.upload('new.elemod', b'NEW', on=1), 'cat active')
        self.assertIn('CHECK 2 .lib/a.elemod .lib/new.elemod', out)
        self.assertEqual(parse([o for o in out if o.startswith('OUT')][-1])[:3:2], (END, OK))
        self.assertIn('.lib/new.elemod %08x' % zlib.crc32(b'NEW'), out[-1])

    def test_an_upload_over_a_file_in_the_build_gives_its_line_the_new_crc(self):
        out = self.run_(*self.TREE, *self.upload('a.elemod', b'A2'), 'cat active')
        self.assertIn('CHECK 1 .lib/a.elemod', out)
        self.assertEqual(out[-1], 'CAT # chosen over TELOS|.lib/a.elemod %08x|' % zlib.crc32(b'A2'))

    def test_an_upload_over_a_file_in_use_waits_as_new(self):
        out = self.run_(*self.TREE, 'held .lib/a.elemod', *self.upload('a.elemod', b'A2', on=1), 'tree', 'cat active')
        self.assertFalse([o for o in out if o.startswith('CHECK')])  # the next boot gives it the new CRC
        self.assertIn('.lib/a.elemod.new=2', out[-2])
        self.assertEqual(out[-1], 'CAT .lib/a.elemod %08x|' % zlib.crc32(b'AAAA'))

    def test_delete_refuses_the_build_and_in_use(self):
        out = self.run_(*self.TREE, 'held .lib/b.elemod', 'file .lib/c.elemod.new N', 'file loose/c.elemod LIB:',
                        req(DELETE, 1, name('a.elemod')), 'tick 30',
                        req(DELETE, 2, name('b.elemod')), 'tick 30', req(DELETE, 3, name('c.elemod')), 'tick 30',
                        req(DELETE, 4, name('nope.elemod')), 'tick 30', req(DELETE, 5, name('a-2.elemod')),
                        'tick 30', 'tree')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [IN_USE, IN_USE, OK, NOT_FOUND, OK])
        self.assertNotIn('c.elemod', out[-1])                        # the entry, its update and every pointer
        self.assertNotIn('a-2', out[-1])
        self.assertNotIn('drums/a.elemod', out[-1])                  # a-2's pointer, of another name
        self.assertIn(' a.elemod=4', out[-1])                        # a.elemod's own, kept

    def test_format_refused_while_mods_run_then_wipes_everything(self):
        out = self.replies(*self.TREE, req(FORMAT, 1), 'tick 30')
        self.assertEqual(out[0][2], RUNNING)
        tree = [l for l in self.TREE if not l.startswith('boot')] + ['file .store S', 'dir empty/deeper']
        tree += ['file f%02d.elemod x' % i for i in range(40)]
        out = self.run_(*tree, req(FORMAT, 1), 'tick 30', 'tree')
        self.assertEqual(parse([o for o in out if o.startswith('OUT')][0])[2], OK)
        self.assertEqual(out[-1], 'TREE')

    def test_restart_answers_first(self):
        out = self.run_(*self.TREE, req(RESTART, 1), 'tick 1', req(INFO, 2), 'tick 20')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, BUSY])
        self.assertEqual(out[-3:], ['KEEP', 'GUARD OFF', 'RESTART'])
        out = self.run_(*self.TREE, 'sendfail 3', req(RESTART, 1), 'tick 30')
        self.assertEqual(out[-4:], ['OUT ' + out[-4].split()[1], 'KEEP', 'GUARD OFF', 'RESTART'])

    def test_din_is_left_to_stock(self):
        out = self.run_(*self.TREE, 'din ' + req(INFO, 1)[3:], 'tick 30')
        self.assertEqual(out, ['NOT TAKEN'])

    def test_a_reply_waits_for_the_sender(self):
        out = self.run_(*self.TREE, 'sendfail 2', req(INFO, 1), 'tick 30')
        self.assertEqual(len([o for o in out if o.startswith('OUT')]), 1)


    # ---- protocol 3 (0.25): the folder layout, long names, .store back ----

    LONG = 'q' * 40 + '.elemod'

    def read_all(self, nm, *lines):
        """READ nm whole, its 64-byte name field (protocol 3), after lines"""
        got, data, seq = 0, b'', 20
        while True:
            out = self.replies(*lines, req(READ, seq, struct.pack('>I', got) + name(nm, 64)), 'tick 60')
            cmd, s, st, body = out[-1]
            if st != OK:
                return st, None
            total, at = struct.unpack_from('>II', body)
            data += body[8:]
            got += len(body) - 8
            if got >= total:
                return st, data

    def test_tree_lists_folders_pointers_and_files(self):
        st, text = self.read_all('.tree', *self.TREE, 'dir empty', 'file a/b/c/d/deep.elemod LIB:')
        self.assertEqual(st, OK)
        lines = sorted(text.decode().splitlines())
        self.assertEqual(lines, sorted([
            'P a.elemod\ta.elemod', 'D drums/', 'P drums/b.elemod\tb.elemod', 'D drums/kicks/',
            'P drums/kicks/c.elemod\tc.elemod', 'P drums/a.elemod\ta-2.elemod', 'D x/', 'F x/notes.txt\t1',
            'D empty/', 'D a/', 'D a/b/', 'D a/b/c/']))      # 3 folders deep; .lib, .store and active left out

    def test_entry2_lists_the_long_names_after_the_short(self):
        out = self.replies(*self.TREE, req(ENTRY2, 1, b'\x04'), 'tick 30', req(ENTRY, 2, b'\x04'), 'tick 30',
                           req(ENTRY2, 3, b'\x00'), 'tick 30')
        (c1, _, s1, b1), (c2, _, s2, _b2), (c3, _, s3, b3) = out
        self.assertEqual((c1, s1, len(b1)), (ENTRY2, OK, 92))
        self.assertEqual(b1[12:76].rstrip(b'\0').decode(), self.LONG)
        self.assertEqual(b1[76:92].rstrip(b'\0').decode(), 'q' * 15)
        self.assertEqual(struct.unpack_from('>I', b1, 4)[0], 4)
        self.assertEqual(s2, NOT_FOUND)                               # past ENTRY's short names
        self.assertEqual(b3[12:76].rstrip(b'\0').decode(), 'a.elemod')

    def test_a_long_name_reads_sets_and_deletes_by_its_64_byte_field(self):
        st, data = self.read_all(self.LONG, *self.TREE)
        self.assertEqual((st, data), (OK, b'long'))
        out = self.run_(*self.TREE, req(SET, 1, b'\x01' + name(self.LONG, 64)), 'tick 60', 'cat active')
        self.assertIn('CHECK 2 .lib/a.elemod .lib/' + self.LONG, out)
        out = self.run_(*self.TREE, req(DELETE, 1, name(self.LONG, 64)), 'tick 30', 'tree')
        self.assertEqual(parse([o for o in out if o.startswith('OUT')][0])[2], OK)
        self.assertNotIn(self.LONG, out[-1])
        out = self.replies(*self.TREE, req(DELETE, 1, name(self.LONG)), 'tick 30')
        self.assertEqual(out[0][2], NOT_FOUND)                        # a 32-byte field cuts it short

    def test_a_long_name_uploads(self):
        nm = 'r' * 50 + '.elemod'
        c = zlib.crc32(b'RR')
        lines = [req(BEGIN, 10, struct.pack('>IIB', 2, c, 0) + name(nm, 64) + name('r', 16)), 'tick 30',
                 req(DATA, 11, struct.pack('>I', 0) + b'RR'), req(END, 12), 'tick 40', 'tree']
        out = self.run_(*self.TREE, *lines)
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, OK, OK])
        self.assertIn('.lib/%s=2' % nm, out[-1])
        self.assertIn('transfers/%s=4' % nm, out[-1])

    def link(self, path, entry, seq=1):
        return req(LINK, seq, name(path, 128) + name(entry, 64))

    def test_link_puts_a_pointer_and_its_folders(self):
        out = self.run_(*self.TREE, self.link('kits/909/b.elemod', 'b.elemod'), 'tick 30',
                        self.link('kits/k2.elemod', 'a-2.elemod', 2), 'tick 30', 'tree')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, OK])
        self.assertIn(' kits/909/b.elemod=4', out[-1])               # the same name: the tag alone
        self.assertIn(' kits/k2.elemod=14', out[-1])                 # LIB:a-2.elemod
        st, text = self.read_all('.tree', *self.TREE, self.link('kits/k2.elemod', 'a-2.elemod', 2), 'tick 30')
        self.assertIn('P kits/k2.elemod\ta-2.elemod', text.decode())

    def test_link_refusals(self):
        out = self.replies(*self.TREE,
                           self.link('kits/n.elemod', 'nope.elemod', 1), 'tick 30',       # no such entry
                           self.link('a/b/c/d/x.elemod', 'a.elemod', 2), 'tick 30',       # 4 folders
                           self.link('.lib/x.elemod', 'a.elemod', 3), 'tick 30',          # the library
                           self.link('../x.elemod', 'a.elemod', 4), 'tick 30',
                           self.link('x/notes.txt', 'a.elemod', 5), 'tick 30',            # not .elemod
                           self.link('drums/b.elemod', 'a.elemod', 6), 'tick 30',         # names another
                           self.link('drums/b.elemod', 'b.elemod', 7), 'tick 30',         # already: fine
                           self.link('a/b/c/x.elemod', 'a.elemod', 8), 'tick 30',         # 3 folders: fine
                           'pagebusy 1', self.link('z/x.elemod', 'a.elemod', 9), 'tick 30')
        self.assertEqual([st for _c, _s, st, _b in out],
                         [NOT_FOUND, BAD, BAD, BAD, BAD, EXISTS, OK, OK, BUSY])

    def test_unlink_drops_one_pointer_never_an_entry(self):
        out = self.run_(*self.TREE, req(UNLINK, 1, name('drums/b.elemod', 128)), 'tick 30',
                        req(UNLINK, 2, name('x/notes.txt', 128)), 'tick 30',
                        req(UNLINK, 3, name('gone.elemod', 128)), 'tick 30',
                        req(UNLINK, 4, name('a.elemod', 128)), 'tick 30', 'tree')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, BAD, NOT_FOUND, OK])
        self.assertNotIn(' a.elemod=', out[-1])
        self.assertNotIn('drums/b.elemod', out[-1])
        self.assertIn('.lib/a.elemod=4', out[-1])                    # the entries stay, b's with no pointer left
        self.assertIn('.lib/b.elemod=6', out[-1])
        out = self.replies(*self.TREE, 'file loose.elemod MODBYTES', req(UNLINK, 1, name('loose.elemod', 128)),
                           'tick 30')
        self.assertEqual(out[0][2], BAD)                              # a mod file itself: no pointer

    def test_mkdir_makes_folders(self):
        out = self.run_(*self.TREE, req(MKDIR, 1, name('new/deeper/3rd', 128)), 'tick 30',
                        req(MKDIR, 2, name('a/b/c/d', 128)), 'tick 30', req(MKDIR, 3, name('.hide', 128)), 'tick 30',
                        'tree')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, BAD, BAD])
        st, text = self.read_all('.tree', *self.TREE, req(MKDIR, 1, name('new/deeper/3rd', 128)), 'tick 30')
        self.assertIn('D new/deeper/3rd/', text.decode())

    def store_upload(self, nm, data, crc=None):
        c = zlib.crc32(data) if crc is None else crc
        lines = [req(BEGIN, 10, struct.pack('>IIB', len(data), c, 1) + name(nm) + name('s', 16)), 'tick 30']
        for i, off in enumerate(range(0, len(data), 512)):
            lines.append(req(DATA, 11 + i, struct.pack('>I', off) + data[off:off + 512]))
        return lines + [req(END, 30), 'tick 40']

    def test_store_put_waits_as_new_and_reads_back(self):
        data = b'DLST' + b's' * 900
        out = self.run_(*self.TREE, 'file .store OLD', *self.store_upload('.store', data), 'tree', 'cat active')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')], [OK, OK, OK, OK])
        self.assertFalse([o for o in out if o.startswith('CHECK')])  # no SET, `on` or not
        self.assertIn('.store.new=904', out[-2])
        self.assertIn('.store=3', out[-2])                           # the live one until the boot
        self.assertNotIn('transfers', out[-2])
        st, got = self.read_all('.store.new', *self.TREE, *self.store_upload('.store', data))
        self.assertEqual((st, got), (OK, data))
        out = self.run_(*self.TREE, *self.store_upload('.units', b'DLSTu'), 'tree')
        self.assertIn('.units.new=5', out[-1])
        out = self.run_(*self.TREE, *self.store_upload('.store', data), req(DELETE, 40, name('.store.new')),
                        'tick 30', 'tree')
        self.assertEqual([parse(o)[2] for o in out if o.startswith('OUT')][-1], OK)
        self.assertNotIn('.store.new', out[-1])

    def test_store_put_refuses_a_bad_file(self):
        out = self.replies(*self.TREE, *self.store_upload('.store', b'JUNK' * 10))
        self.assertEqual(out[-1][2], BAD)                             # ds_decode refuses it
        out = self.replies(*self.TREE, *self.store_upload('.store', b'DLST', crc=5))
        self.assertEqual(out[-1][2], CRC)
        out = self.run_(*self.TREE, *self.store_upload('.store', b'JUNK'), 'tree')
        self.assertNotIn('.store.new', out[-1])
        out = self.replies(*self.TREE, *self.store_upload('.build', b'DLST'))
        self.assertEqual(out[0][2], BAD)                              # only .store and .units



if __name__ == '__main__':
    unittest.main()
