# drive-loader: TELOS over SysEx

The Analog Rytm MKII Drive Loader's TELOS transfer (`telos.c`), from 0.21 the only way in from a computer (no `/mods` route); the store, boot link and page are in
[README.md](README.md) and [PAGE.md](PAGE.md).

`telos.c` answers TELOS's SysEx transfer (telos's `upload.c`, `tools/telos.py`) on `ev_sysex_in`,
so the computer manages the Rytm's `/mods` as it does the other boxes' mods. Requests are
`F0 7D 54 4C <cmd> <seq> <body> F7`, replies `<cmd | 0x40> <seq> <status> <body>`, bodies in
Elektron's 7-bit groups; the commands' bodies are at the top of `telos.c`.

The unit shows the computer a flat list: the hidden library's entries ([LIBRARY.md](LIBRARY.md)),
by file name, so each name lists once; a name over 31 bytes isn't listed, and at most 256 entries
list (`TL_MAX`: ENTRY's index is one byte); the rest stay on the unit unlisted, and an upload
of a new name then gets `S_DIR_FULL`. An upload goes to the
entry of its name, committed as the route's were (over `<name>.new` while the entry is in use). A
new entry gets a pointer in `/mods/transfers/` (made when missing; `<name>-2` to `-99` when that
name is another entry's there); a re-upload keeps its pointers and adds none (decided 2026-11-30).

| command | here |
|---|---|
| INFO | protocol 3 from 0.24 (folders, long names, `.store` back), 2 from 0.21 (READ), 1 before; `u16` every entry at +26 from 3; `largest`, `free` and `sectors` are the live stage in 512-byte sectors: the largest upload the unit takes |
| ENTRY | flags bit 0: in `/mods/active`; the last boot's state and code; the CRC is `/mods/active`'s for a file in it, else 0 |
| BEGIN, DATA, END, ABORT | the stage is the upload's until END or ABORT, or 10 s without DATA. END with `on`, or for a file in `/mods/active`, also runs SET on |
| SET | the MODS page's check (`dl_check`) on `/mods/active` with the file added or left out; `/mods/active` is written only when every mod in it loads, else `S_NO_FIT` (12) with the first refusal: u8 code, u8 0, u16 arg, 32 bytes detail (docs/FORMAT.md, "+Drive refusal codes") |
| DELETE | `S_IN_USE` (13) while the entry is in `/mods/active` or in use; else every pointer to it, the entry and its `.new` go; its saved data stays parked |
| FORMAT | `S_RUNNING` (14) while any +Drive mod runs; else everything under `/mods` goes, the library too |
| RESTART | the reply, then APPLY & RESTART's restart (the working project kept) |
| READ (0.21, protocol 2) | `u32 offset, name[32]` -> `u32 total, u32 offset`, then up to 384 bytes from the offset (so a reply, packed, stays under the core's 512-byte SysEx send): `.build` (the build descriptor), `.status` (the loader's status text), `.store`, `.units`, `active`, or a listed entry's name (its library file). `S_NOT_FOUND` (10) for any other name or one that isn't there, `S_NO_ROOM` (6) when `.status` has no memory |
| READ `.tree` (0.24, protocol 3) | the folders and files below `/mods` to 3 folders deep, a line each: `D <path>/`, `P <path>\t<entry>` (a pointer and the library entry it names), `F <path>\t<size>` (any other file); `.lib`, dot files and `active` left out; `S_NO_ROOM` past 16 KB |
| LINK 0C (0.24) | `path[128], entry[64]`: the pointer `path` (its folders made) to the listed entry; `S_NOT_FOUND` for no such entry, `S_BAD` for a path past 3 folders, with an empty, dot- or space-led part, or not ending `.elemod`, `S_EXISTS` when a file of another entry or no pointer is there (one naming that entry: `S_OK`) |
| UNLINK 0D (0.24) | `path[128]`: that pointer goes, never its entry (the next boot drops an entry no pointer and no line of `active` names: [LIBRARY.md](LIBRARY.md)); `S_BAD` for a file that is no pointer |
| MKDIR 0E (0.24) | `path[128]`: the folder and those above it, to 3 deep |
| ENTRY2 0F (0.24) | ENTRY with a 64-byte name: `u8 flags, state, code, 0, u32 size, u32 CRC, name[64], title[16]`, for every index to INFO's `u16` at +26; ENTRY's indexes stay the names under 32 bytes (INFO +2), so an older host lists those as before |
| BEGIN `.store`, `.units` (0.24) | the upload (no `on`) goes to `<name>.new` once END finds its CRC right and the boot's own reader (`ds_decode`) takes it (`S_BAD` else); the next boot puts it in place before anything reads it (`boot.c` `take_pending`), as the running core holds the live one's fields; READ and DELETE take `.store.new`, `.units.new` to see or drop a pending one |

DATA, END and ABORT run in the MIDI task under `dl_lock`; the rest runs a step a tick in the UI
task (`dl_telos_tick`, from `dl_tick`), which answers when done, so a listing takes a tick an
entry. One request at a time: another meanwhile gets `S_BUSY`. While SET's check runs the
page's checks wait (`dl_telos_busy`); while the page saves, SET, DELETE, FORMAT and RESTART get
`S_BUSY`; a SET that writes `/mods/active` bumps `dl_active_gen` and the page reads it again.

From protocol 3 (0.24) a name field (BEGIN, SET, DELETE, READ) is 32 bytes or 64, told by the body's length, so names to 63 bytes
are listed and named; a 32-byte field still works for the short ones. `elekloader/telos_unit.py`'s `backup()` and
`restore()` use these: the mods, the folder layout, `/mods/active`'s order, and `.store` and `.units` for the next boot.
