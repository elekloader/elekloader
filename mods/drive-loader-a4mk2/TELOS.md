# drive-loader-a4mk2: TELOS over SysEx

The Analog Four MKII Drive Loader's TELOS transfer (`telos.c`), drive-loader-ar2 0.14's `telos.c`
over the A4's own store; the store, boot link and page are in [README.md](README.md) and
[PAGE.md](PAGE.md), the library in [LIBRARY.md](LIBRARY.md).

`telos.c` answers TELOS's SysEx transfer (telos's `upload.c`, `tools/telos.py`) on std1's
`ev_sysex_in` (core-a4mk2's `std_sysex_in` table), so the computer manages the A4's `/mods` like
the other boxes'. Requests are `F0 7D 54 4C <cmd> <seq> <body> F7`, replies `<cmd | 0x40> <seq>
<status> <body>`, with bodies in Elektron's 7-bit groups (the commands' bodies are at the top of
`telos.c`). Only USB is answered: core-a4mk2 has no DIN send that never waits, so a DIN request
goes to stock.

The unit shows the computer a flat list: the hidden library's entries (`/mods/.lib`), by
file name, so each name lists once; a name over 31 bytes isn't listed, and the list holds at most
256 entries (`TL_MAX`). An upload goes to the library entry of its name: a new one gets a pointer
in `/mods/transfers/` (made when missing; `<name>-2` .. `-99` when that name is another entry's
pointer there), and one already there is replaced with its pointers kept, adding none.

| command | here |
|---|---|
| INFO | protocol 3 from 0.11 (folders, long names, `.store` back), 2 from 0.9 (READ), 1 before; `u16` every entry at +26 from 3; `sectors`, `free` and `largest` are the store's: its data sectors, the free ones, and its largest free run (the largest upload the unit takes), in 512-byte sectors |
| ENTRY | flags bit 0: in `/mods/active`; the last boot's state and code; the CRC is `/mods/active`'s for a file in it, else 0 |
| BEGIN, DATA, END, ABORT | BEGIN reserves a run of the store for the upload (a reservation of its own, `DS_RES_TELOS`, so a route upload doesn't drop it), DATA writes each 512-byte chunk straight to its sector, END checks the CRC and makes the run the file, or `<name>.new` while the file is in use (as the route commits). The run is the upload's until END or ABORT, or 10 s without DATA. END with `on`, or for a file in `/mods/active`, also runs SET on |
| SET | the MODS page's check (`dl_check`) on `/mods/active` with the file added or left out; `/mods/active` is written only when every mod in it loads, else `S_NO_FIT` (12) with the first refusal: u8 code, u8 0, u16 arg, 32 bytes detail (docs/FORMAT.md, "+Drive refusal codes") |
| DELETE | `S_IN_USE` (13) while the entry is in `/mods/active` or in use; else every pointer naming it, the entry and its `.new` go; its saved data stays parked |
| FORMAT | `S_RUNNING` (14) while any +Drive mod runs; else everything under `/mods` goes, the library too, in one directory write (`ds_clear`) |
| RESTART | the reply, then APPLY & RESTART's restart (the working project kept) |
| READ (protocol 2) | as the Rytm's ([drive-loader-ar2's TELOS.md](../drive-loader-ar2/TELOS.md)): the bytes of `.build`, `.status`, `.store`, `.units`, `active` or a listed entry, up to 384 a reply |
| protocol 3 (0.11) | as the Rytm's 0.25 ([drive-loader-ar2's TELOS.md](../drive-loader-ar2/TELOS.md)): READ `.tree`, LINK 0C, UNLINK 0D, MKDIR 0E, ENTRY2 0F, 64-byte name fields, and `.store` or `.units` sent back to wait as `<name>.new` for the next boot. Here the upload is written straight to its reserved run, then read back whole (64 KB at most) for the boot's reader (`ds_decode`) to check; one it refuses is deleted (`S_BAD`) |

As on the Rytm, DATA, END and ABORT run in the MIDI task under `dl_lock`, and the rest a step a tick
in the UI task (`dl_telos_tick`, from `dl_tick`), so a listing takes a tick an entry. One request
runs at a time (another gets `S_BUSY`). SET's check holds the page's checks off (`dl_telos_busy`);
a page save makes SET, DELETE, FORMAT and RESTART answer `S_BUSY`; a SET that writes `/mods/active`
bumps `dl_active_gen`, and the page reads it again.

