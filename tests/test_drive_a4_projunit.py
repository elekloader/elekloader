# SPDX-License-Identifier: GPL-2.0-or-later
"""Per-project mods on the Analog Four MKII, the unit's half (mods/drive-loader-a4mk2/projunit.c, PROJECTS.md), built
for the computer by tests/drive_a4_projunit_host.c over a made-up ekFS and core:

- the migration: the first boot makes today's layout L0 (legacy, the known index), a second boot changes
  nothing;
- saves: SAVE writes the slot's entry (the running list, the live layout) and its layout file; a guarded
  SAVE leaves it; a guarded SAVE AS copies the source's entry; CLEAR and INIT remove it; PASTE copies the
  copied slot's, an unknown source removes the target's;
- loads: an entry whose list and layout are live asks nothing; another list asks LOAD PROJECT MODS / AND
  RESTART? Y/N in stock's confirm window and YES writes /mods/active and .store from the entry, shows
  RESTARTING, then restarts with the project kept; NO turns the guard on; the window waits for stock's
  own to go, and one taken away unanswered shows again (three times, then as NO); another layout only, or an entry-less project of a known layout, asks LOAD PROJECT MOD DATA; an
  unknown one loads as today with the guard off; a stale entry (an image of another layout) goes; the
  boot after a YES counts what didn't load in a box;
- the converter (ev_store_adopt): an item of a known layout gets its fields at the live places, and
  only those bits are set; an unknown one is left alone;
- image records: a load of a known layout's image with no entry (or a stale one) keeps a record of the
  layout, a guarded SAVE AS copies it, and the sweep keeps every layout an entry or a record names;
- the sweep: a layout file no entry or record names goes, L0 and the live one stay;
- FORGET DATA: a new ID, the live slot's entry and layout file follow, the old layout file stays for
  the other slot.

    python tests/test_drive_projunit.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)
from elekloader import drive_store as ds  # noqa: E402
import drive_projects_model as pm  # noqa: E402
from test_drive_a4_proj import layout, F  # noqa: E402

MOD = os.path.join(os.path.dirname(HERE), "mods", "drive-loader-a4mk2")
SDK = os.path.join(os.path.dirname(HERE), "elekloader", "sdk", "include")
SAME, OTHER, NEW = 1, 2, 3

LIVE = layout(0x1111, [F('duck', 'amt', 20, 6)], ids=[0x1000])
OLD = layout(0x2222, [F('duck', 'amt', 10, 6), F('gone', 'g', 4, 3)], ids=[0x2000])
RUN = [('.lib/duck.elemod', 0xd0c)]


def run_words(v):
    return "%d %s" % (len(v), " ".join("%s %x" % (n, c) for n, c in v))


class Unit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.work.name, "drive_a4_projunit_host")
        inc = os.environ.get("ELEKLOADER_CORE_INCLUDE")   # a core's headers ahead of the SDK's, if given
        subprocess.run(["cc", "-O1", "-w", "-DDL_HOST", "-I", MOD] + (["-I", inc] if inc else []) + ["-I", SDK,
                        "-o", cls.exe, os.path.join(HERE, "drive_a4_projunit_host.c"),
                        os.path.join(MOD, "projunit.c"), os.path.join(MOD, "proj.c"), os.path.join(MOD, "dstore.c"),
                        os.path.join(MOD, "sha256.c"), os.path.join(MOD, "dlink.c"), os.path.join(MOD, "json.c"),
                        "-Wl,--unresolved-symbols=ignore-all"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def ask(self, *lines, files=()):
        setup = ["lay " + ds.encode(LIVE).hex(), "run " + run_words(RUN), "lib .lib/duck.elemod d0c"]
        setup += ["put %s %s" % (n, b.hex()) for n, b in files]
        r = subprocess.run([self.exe], input="\n".join(setup + list(lines)) + "\n", capture_output=True,
                           text=True, check=True)
        return r.stdout.splitlines()

    def test_migration(self):
        out = self.ask("boot", "ls", "cat .projects/legacy")
        self.assertEqual(out[0], "BOOT 1 1 1")
        self.assertEqual(out[1], "LS L00001111 known legacy")
        self.assertEqual(bytes.fromhex(out[2][4:]), b"00001111\n")
        known = pm.known_index([LIVE])
        lay = ds.encode(LIVE)
        again = self.ask(files=[(".projects/legacy", b"00001111\n"), (".projects/L00001111", lay),
                                (".projects/known", known)], *["boot", "ls"])
        self.assertEqual(again, ["BOOT 1 1 0", "LS L00001111 known legacy"])

    def test_saves_and_slot_events(self):
        entry = pm.entry_encode(4, 0x1111, RUN)
        out = self.ask("boot", "core 4 0x1111", "save %d 4" % SAME, "cat .projects/s004",
                       "save %d 9" % OTHER, "slot 3 12 9", "slot 3 13 255", "ls",
                       "slot 1 9 0", "ls")
        self.assertEqual(out[1], "CAT " + entry.hex())
        self.assertEqual(out[2], "LS L00001111 known legacy s004 s009 s012")
        self.assertEqual(out[3], "LS L00001111 known legacy s004 s012")

    def test_guarded_saves(self):
        e7 = pm.entry_encode(7, 0x2222, [('.lib/old.elemod', 5)])
        files = [(".projects/s007", e7), (".projects/L00002222", ds.encode(OLD))]
        out = self.ask("boot", "core 7 0x2222", "load", "key no", "guarded", "save %d 7" % SAME,
                       "cat .projects/s007", "save %d 20" % OTHER, "cat .projects/s020", files=files)
        self.assertEqual(out[1], "ASK 1 guarded=0")
        self.assertEqual(out[2], "ASK 0 guarded=1")
        self.assertEqual(out[4], "CAT " + e7.hex())            # a guarded SAVE: the entry stays
        self.assertEqual(out[5], "CAT " + pm.entry_encode(20, 0x2222, [('.lib/old.elemod', 5)]).hex())

    def test_load_prompts(self):
        same = pm.entry_encode(2, 0x1111, RUN)
        other = pm.entry_encode(5, 0x2222, [('.lib/old.elemod', 5)])
        known = pm.known_index([LIVE, OLD])
        files = [(".projects/s002", same), (".projects/s005", other), (".projects/known", known),
                 (".projects/legacy", b"00001111\n"), (".projects/L00002222", ds.encode(OLD)),
                 (".projects/L00001111", ds.encode(LIVE))]
        out = self.ask("boot", "core 2 0x1111", "load", "core 5 0x2222", "load", "key yes",
                       "cat active", "cat .store", files=files)
        self.assertEqual(out[1:4], ["ASK 0 guarded=0", "ASK 1 guarded=0", "RESTART kept=1"])
        self.assertEqual(bytes.fromhex(out[4][4:]), b".lib/old.elemod 00000005\n")
        self.assertEqual(bytes.fromhex(out[5][4:]), ds.encode(OLD))

    def test_prompt_windows(self):
        # stock's confirm window and message boxes (decided 2026-12-02): no list of mods; YES's box;
        # the window waits for stock's own (LOAD OK) to go; one taken away unanswered shows again,
        # three times, then counts as NO
        mods = pm.entry_encode(5, 0x2222, [('.lib/old.elemod', 5)])
        data = pm.entry_encode(8, 0x2222, RUN)
        files = [(".projects/s005", mods), (".projects/s008", data), (".projects/known", pm.known_index([LIVE, OLD])),
                 (".projects/legacy", b"00001111\n"), (".projects/L00002222", ds.encode(OLD))]
        ask = "AND RESTART? Y/N"
        out = self.ask("boot", "core 5 0x2222", "load", "win", "key yes", "win", files=files)
        self.assertEqual(out[1:], ["ASK 1 guarded=0", "WIN LOAD PROJECT MODS|" + ask, "RESTART kept=1",
                                   "WIN RESTARTING"])
        data_win = "WIN LOAD PROJECT MOD DATA|" + ask
        out = self.ask("boot", "core 8 0x2222", "overlay 2", "load", "win", "overlay 0", "ticks 9", "win",
                       "ticks 1", "win", "close", "win", "close", "close", "close", "guarded", "kept", "win",
                       files=files)
        self.assertEqual(out[1:5], ["ASK 1 guarded=0", "WIN none", "WIN none", data_win])
        self.assertEqual(out[5:7], ["ASK 1 guarded=0", data_win])
        self.assertEqual(out[7:], ["ASK 1 guarded=0", "ASK 1 guarded=0", "ASK 0 guarded=1", "GUARDED 1",
                                   "KEPT 1", "WIN " + ";".join([data_win[4:]] * 2)])
        out = self.ask("boot", "core 30 0x2000", "load", "win", "key no", "win", files=files)
        self.assertEqual(out[1:], ["ASK 1 guarded=0", "WIN LOAD PROJECT MOD DATA|" + ask, "ASK 0 guarded=1",
                                   "WIN none"])

    def test_report_after_yes(self):
        # the boot after a YES: a mod of the project's list the library lacks is counted in a box, shown 3 s
        # after the boot's load (past the first load's stall)
        e = pm.entry_encode(123, 0x1111, [('.lib/old.elemod', 5), ('.lib/duck.elemod', 0xd0c)])
        files = [(".projects/s123", e), (".projects/known", pm.known_index([LIVE])),
                 (".projects/legacy", b"00001111\n"), (".projects/after", b"0000007b\n")]
        out = self.ask("boot", "core 123 0x1111", "load", "win", "ticks 60", "win", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "WIN none", "WIN 1 MOD FAILED TO LOAD"])   # 3 s after the load

    def test_report_counts_the_boots_drops(self):
        # a line the library lost stays in the boot's set as dropped, with the entry's CRC: the diff
        # passes it as running, the boot's state counts it (the PRJ emulator spike, 2026-12-02); a
        # line the diff counted already (another version named) is not counted again
        old, duck = ('.lib/old.elemod', 5), ('.lib/duck.elemod', 0xd0c)
        e = pm.entry_encode(123, 0x1111, [old, duck])
        files = [(".projects/s123", e), (".projects/known", pm.known_index([LIVE])),
                 (".projects/legacy", b"00001111\n"), (".projects/after", b"0000007b\n")]
        out = self.ask("run " + run_words([old, duck]), "state 0 3", "boot", "core 123 0x1111", "load", "ticks 60", "win",
                       files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "WIN 1 MOD FAILED TO LOAD"])
        out = self.ask("run " + run_words([old, duck]), "state 0 3", "state 1 2", "boot", "core 123 0x1111",
                       "load", "ticks 60", "win", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "WIN 2 MODS FAILED TO LOAD"])
        out = self.ask("run " + run_words([('.lib/old.elemod', 6), duck]), "state 0 3", "boot",
                       "core 123 0x1111", "load", "ticks 60", "win", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "WIN 1 MOD FAILED TO LOAD"])
        out = self.ask("run " + run_words([old, duck]), "boot", "core 123 0x1111", "load", "ticks 60", "win", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "WIN none"])

    def test_yes_on_an_ancestor_layout(self):
        # the entry's layout 0x1000 is an ancestor of the live 0x1111: YES keeps .store, and the boot
        # after it loads the kept working project (carrying 0x1111) with the entry kept, no prompt
        old = [('.lib/old.elemod', 5)]
        e = pm.entry_encode(123, 0x1000, old)
        files = [(".projects/s123", e), (".projects/known", pm.known_index([LIVE])),
                 (".projects/legacy", b"00001111\n")]
        out = self.ask("boot", "core 2 0", "load", "core 123 0x1000", "load", "key yes", "cat active",
                       "cat .store", "cat .projects/after", files=files)
        self.assertEqual(out[2:4], ["ASK 1 guarded=0", "RESTART kept=1"])
        self.assertEqual(bytes.fromhex(out[4][4:]), b".lib/old.elemod 00000005\n")
        self.assertEqual(out[5], "CAT none")                       # .store left as it was
        self.assertEqual(bytes.fromhex(out[6][4:]), b"0000007b\n")
        out = self.ask("run " + run_words(old), "lib .lib/old.elemod 5", "boot", "core 123 0x1111", "load",
                       "cat .projects/s123", files=files + [(".projects/after", b"0000007b\n")])
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "CAT " + e.hex()])

    def test_boot_load_is_the_working_copy(self):
        # the boot's load reads the working copy, whose ID needn't be the slot's saved image's: the
        # entry stays (an ancestor's entry under the live layout, an unread ID), no record is written
        e = pm.entry_encode(122, 0x1000, RUN)
        o = pm.entry_encode(50, 0x2222, RUN)
        files = [(".projects/s122", e), (".projects/s050", o), (".projects/L00002222", ds.encode(OLD)),
                 (".projects/known", pm.known_index([LIVE, OLD])), (".projects/legacy", b"00001111\n")]
        out = self.ask("boot", "core 122 0x1111", "load", "cat .projects/s122", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "CAT " + e.hex()])
        out = self.ask("boot", "core 50 0x3333", "load", "cat .projects/s050", "ls", files=files)
        self.assertEqual(out[1:], ["ASK 0 guarded=0", "CAT " + o.hex(),
                                   "LS L00002222 known legacy s050 s122"])
        out = self.ask("boot", "core 2 0", "load", "core 122 0x7777", "load", "cat .projects/s122", files=files)
        self.assertEqual(out[3], "CAT none")       # a load from the slot after the boot: stale, as before

    def test_no_on_a_live_layout(self):
        # an entry whose layout is live but whose list isn't: NO leaves core's guard off (the live
        # project holds the project's bytes, and the working copy and saves keep them), and still
        # keeps the entry through saves and refuses FORGET DATA
        e = pm.entry_encode(24, 0x1111, [('.lib/old.elemod', 5)])
        files = [(".projects/s024", e), (".projects/known", pm.known_index([LIVE])),
                 (".projects/legacy", b"00001111\n")]
        out = self.ask("boot", "core 2 0", "load", "core 24 0x1111", "load", "key no", "guarded", "kept",
                       "save %d 24" % SAME, "cat .projects/s024", "save %d 25" % OTHER, "cat .projects/s025",
                       files=files)
        self.assertEqual(out[2:6], ["ASK 1 guarded=0", "ASK 0 guarded=0", "GUARDED 0", "KEPT 1"])
        self.assertEqual(out[6], "CAT " + e.hex())
        self.assertEqual(out[7], "CAT " + pm.entry_encode(25, 0x1111, [('.lib/old.elemod', 5)]).hex())

    def test_old_and_unknown_projects(self):
        known = pm.known_index([LIVE, OLD])
        files = [(".projects/known", known), (".projects/legacy", b"00002222\n"),
                 (".projects/L00002222", ds.encode(OLD))]
        out = self.ask("boot", "core 30 0x2000", "load", "key no", "core 31 0x9999", "load", "guarded",
                       files=files)
        self.assertEqual(out[1:3], ["ASK 1 guarded=0", "ASK 0 guarded=1"])   # an ancestor of OLD: DATA
        self.assertEqual(out[3:5], ["ASK 0 guarded=0", "GUARDED 0"])          # unknown: as today

    def test_stale_entry_goes(self):
        e = pm.entry_encode(6, 0x2222, RUN)
        files = [(".projects/s006", e), (".projects/L00002222", ds.encode(OLD)),
                 (".projects/known", pm.known_index([OLD]))]
        out = self.ask("boot", "core 2 0", "load", "core 6 0x7777", "load", "cat .projects/s006", files=files)
        self.assertEqual(out[2:], ["ASK 0 guarded=0", "CAT none"])

    def test_adopt(self):
        files = [(".projects/known", pm.known_index([LIVE, OLD])), (".projects/legacy", b"00001111\n")]
        bits = bytearray(4)
        for i, b in enumerate('101101'):                                       # amt = 0b101101 at 10..15
            if b == '1':
                bits[(10 + i) >> 3] |= 0x80 >> ((10 + i) & 7)
        bits[0] |= 0x0e                                                        # gone, no live place
        out = self.ask("boot", "adopt 1 0x2222 1 %s ab" % bits.hex(), "adopt 1 0x2000 1 %s 00" % bits.hex(),
                       "adopt 1 0x9999 1 %s 00" % bits.hex(), "adopt 1 0x2222 2 %s 00" % bits.hex(),
                       files=files)
        self.assertEqual(out[1], "LIVE ab000b40")          # amt at 20..25; the other handler's byte stays
        self.assertEqual(out[2], "LIVE 00000b40")          # an ancestor's ID
        self.assertEqual(out[3:5], ["LIVE 00000000"] * 2)  # unknown; another generation

    def test_image_records(self):
        stale = pm.entry_encode(6, 0x1111, RUN)                   # Transfer put an OLD image in slot 6
        files = [(".projects/s006", stale), (".projects/L00002222", ds.encode(OLD)),
                 (".projects/legacy", b"00001111\n"), (".projects/known", pm.known_index([LIVE, OLD]))]
        out = self.ask("boot", "core 2 0", "load", "core 6 0x2222", "load", "key no", "cat .projects/s006",
                       "core 30 0x2000", "load", "key no", "cat .projects/s030",
                       "save %d 31" % OTHER, "cat .projects/s031",
                       "core 40 0x1111", "load", "cat .projects/s040",
                       "slot 1 30 0", "slot 1 31 0", "ticks 130", "ls", files=files)
        rec = lambda slot, lay: "CAT " + pm.entry_encode(slot, lay, [], pm.IMAGE).hex()
        self.assertEqual(out[2:5], ["ASK 1 guarded=0", "ASK 0 guarded=1", rec(6, 0x2222)])
        self.assertEqual(out[5:8], ["ASK 1 guarded=1", "ASK 0 guarded=1", rec(30, 0x2222)])   # an ancestor
        self.assertEqual(out[8], rec(31, 0x2222))                 # the guarded SAVE AS copy
        self.assertEqual(out[9:11], ["ASK 0 guarded=0", rec(40, 0x1111)])
        self.assertEqual(out[11], "LS L00001111 L00002222 known legacy s006 s040")   # slot 6 keeps 2222

    def test_sweep_and_forget(self):
        e5 = pm.entry_encode(5, 0x2222, RUN)
        files = [(".projects/s005", e5), (".projects/L00002222", ds.encode(OLD)),
                 (".projects/L00003333", ds.encode(layout(0x3333, []))), (".projects/legacy", b"00001111\n"),
                 (".projects/known", pm.known_index([OLD, layout(0x3333, [])]))]
        out = self.ask("boot", "ticks 130", "ls", files=files)
        self.assertEqual(out[1], "LS L00002222 known legacy s005")    # 3333: no entry; 1111 live, no file
        new = pm.rekey(ds.encode(LIVE))
        out = self.ask("boot", "core 8 0x1111", "save %d 8" % SAME, "forget " + ds.encode(LIVE).hex(),
                       "cat .projects/s008", files=files)
        nid = ds.decode(new)['id']
        self.assertEqual(out[1], "FORGOT %08x" % nid)
        self.assertEqual(out[2], "CAT " + pm.entry_encode(8, nid, RUN).hex())

    def test_the_layout_before_a_repack_is_indexed(self):
        # the loader repacked at the last boot and no project was saved since: the boot of a build that took the
        # repack over indexes that layout, with no file; the sweep and a slot's image leave it so
        ran = layout(0x3333, [], ids=[0x3000], gens={'sound': 2})
        now = layout(0x1111, LIVE['fields'], ids=[0x3333], gens={'sound': 2}, fgen=2)
        old = layout(0x4444, [])
        files = [(".projects/legacy", b"00001111\n"), (".projects/known", pm.known_index([old]))]
        def run(prev, live, *lines, files=files):
            text = ["lay " + ds.encode(live).hex(), "run " + run_words(RUN), "prev " + ds.encode(prev).hex()]
            text += ["put %s %s" % (n, b.hex()) for n, b in files]
            return subprocess.run([self.exe], input="\n".join(text + list(lines)) + "\n", capture_output=True, text=True,
                                  check=True).stdout.splitlines()
        want = "CAT " + pm.known_index([old, ran]).hex()
        self.assertEqual(run(ran, now, "boot", "ticks 130", "cat .projects/known", "ls"),
                         ["BOOT 1 2 0", want, "LS known legacy"])
        self.assertEqual(run(ran, now, "boot", "core 2 0x3000", "load")[1], "ASK 0 guarded=0")
        # saved under too, and its slot gone since: the file goes, the record stays
        filed = files[:1] + [(".projects/known", pm.known_index([old, ran])), (".projects/L00003333", ds.encode(ran))]
        self.assertEqual(run(now, now, "boot", "ticks 130", "cat .projects/known", "ls", files=filed)[1:],
                         [want, "LS known legacy"])
        # the loader's own repack: the layout before it; and none where only the set changed
        self.assertEqual(run(old, ran, "boot", "cat .projects/known", files=files[:1])[1], "CAT " + pm.known_index([old]).hex())
        self.assertEqual(run(OLD, LIVE, "boot", "cat .projects/known")[1], "CAT " + pm.known_index([old]).hex())

    def test_forget_with_a_full_history(self):
        # 15 ancestors fill the live list: FORGET DATA's new ID still counts as live, so a project saved
        # right after it loads with no prompt
        full = layout(0x1111, LIVE['fields'], ids=list(range(0x1000, 0x100f)))
        new = ds.decode(pm.rekey(ds.encode(full)))['id']
        r = subprocess.run([self.exe], input="\n".join([
            "lay " + ds.encode(full).hex(), "run " + run_words(RUN), "lib .lib/duck.elemod d0c", "boot",
            "core 2 0", "load", "core 8 0x1111", "forget " + ds.encode(full).hex(),
            "save %d 9" % OTHER, "core 9 0x%x" % new, "load", "cat .projects/s009"]) + "\n",
            capture_output=True, text=True, check=True).stdout.splitlines()
        self.assertEqual(r[2], "FORGOT %08x" % new)
        self.assertEqual(r[3:], ["ASK 0 guarded=0", "CAT " + pm.entry_encode(9, new, RUN).hex()])


if __name__ == "__main__":
    unittest.main()
