# drive-loader-a4mk2: the hidden mod library

The Analog Four MKII Drive Loader's mod library (`lib.c`, `lib.h`): drive-loader-ar2 0.14's
library on the loader's own store (README.md, "The store"). The route, boot link, page and TELOS are in [README.md](README.md),
[PAGE.md](PAGE.md) and [TELOS.md](TELOS.md).

## Layout

The A4's loader keeps one copy of each mod, in the hidden flat folder `/mods/.lib` (`DL_LIB`), and
every folder below `/mods` holds **pointers** to it: small files that carry the mod's file name and
name a library entry, as the Rytm's loader does ([LIBRARY.md](../drive-loader-ar2/LIBRARY.md), "Layout"). This page has the A4's differences.

- A pointer's data (the whole file: the store keeps no header) is `LIB:` (`DL_LIB_TAG`), then the
  entry's file name, left out when it is the pointer's own, so the usual pointer is 4 bytes and
  the sizes in a folder listing alone tell it (`dl_list_dir` takes each file's size from the
  store's directory).
- Each pointer is one more entry of the store's directory (`DS_MAX`, 1,024 files and folders) and
  takes a run of its own (4 KB).
- `.lib` is left out of the route's listings, TELOS's walk of the folders and the MODS page.
- An entry keeps its mod's file name, `/mods/active` names entries, and an `.elemod` below `/mods`
  that is no pointer is its own entry until the boot moves it in, as on the Rytm.

## Who changes what

| action | pointers | entry |
|---|---|---|
| route upload of `FOLDER/x.elemod` | written if `x` was no pointer | the pointer's entry, or `.lib/x.elemod`, committed as before (over `.new` while in use) |
| route upload of `active` | | its lines naming pointers are rewritten to their entries (`dl_lib_fix_active`); a second line of one entry goes |
| route Clear of a pointer | that one deleted | goes when no other pointer, no line of `active` and no running mod holds it (`dl_lib_release`) |
| route `.mv`, MODS page MOVE | moved; a renamed pointer gets the entry's name in its data | unchanged |
| MODS page DELETE | the open folder's ticked ones | as a route Clear |
| TELOS upload | a new entry gets one in `/mods/transfers` (`-2` to `-99` when the name is taken there); a re-upload adds none | `.lib/<name>` |
| TELOS DELETE | every one naming it | deleted with its `.new`; refused while in `active` or in use |
| TELOS LINK (0.11) | one written, its folders made | unchanged |
| TELOS UNLINK (0.11) | that one deleted | kept, even with no pointer left: the next boot drops it then |
| TELOS FORMAT | all | all (everything under `/mods`; FORMAT +DRIVE leaves the store alone) |

A route read or size of a pointer gives its entry's, so a client sees the mod in each folder.

## A pointer on the route

Stock's +Drive entry (kind 2) points at a byte offset on the card, and a Clear's writer erases or
zeroes the first sector it points at (README.md, "No /mods route", which keeps the block writer). So a pointer's entry points
at the pointer's own run with its entry's size: a Clear never reaches the library entry. `+0x1c`,
which stock calls before a read stream and before an upload's first chunk but not before a Clear,
points the copy at the entry's run, so a read streams the mod; an upload's `+0x3c` then points it
at its reservation as before. That a read's stream is made from the copy `+0x1c` sees is
`[I]` until the emulator gate (a read of a pointer returning `LIB:` would show it).

## The boot

In `dl_boot`, `dl_lib_boot` follows the skip checks and comes before the read of `/mods/active`,
with the crash guard (`.armed`) written around it; an empty `/mods` ends it at once. Otherwise:

1. **Migrate.** Each `.elemod` below `/mods` (to 3 folders, `/mods`' own files first) that is no
   pointer moves into the library under its name: the store renames it in its directory and the
   sectors stay. An entry of that name with the same bytes takes it (merged: the pointer is
   written over the file); one with other bytes gets it as `<name>-2` to `-99` (renamed), its
   pointer keeping the original name. A waiting `<name>.new` moves along. A file that can't move,
   or whose pointer finds no room in the directory (it moves back), stays and still loads as its
   own entry (failed).
2. **Fix active** as for an upload.
3. **Sweep.** Entries that no pointer and no line of `active` names go with their `.new`, which
   a crash between an entry's write and its pointer's leaves, or a last pointer deleted while the
   entry was in the build. Nothing goes if the walk runs out of memory.

The migration keeps no backup of `/mods`, as the Rytm's (decided 2026-12-01). `/mods/.status`
shows the counts: `library: moved N, merged N, renamed N, dropped N, failed N`. A second boot
changes nothing.

## Tests

`tests/drive_a4_lib_host.c` builds `lib.c` and `store.c` for the computer over a card in RAM;
`tests/test_drive_a4_lib.py` checks the migration, a second boot, `.new`, the sweep, pointers and
links, release, fixing `active`, and a full directory. The route's, TELOS's and the page's tests
build with the library (`tests/test_drive_a4_route.py`, `tests/test_drive_a4_telos.py`,
`tests/test_drive_a4_page.py`).
