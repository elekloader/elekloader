# drive-loader: the hidden mod library

The Analog Rytm MKII Drive Loader's mod library (`lib.c`, `lib.h`; TELOS parity step 2,
decided 2026-11-30). The route, boot link and page are in [README.md](README.md),
[PAGE.md](PAGE.md) and [TELOS.md](TELOS.md).

## Layout

Every mod is stored once, in the hidden flat folder `/mods/.lib` (`DL_LIB`). The folders below
`/mods` hold **pointers**: small files with the mod's file name that name a library entry.

- A pointer's data (the whole file; before 0.21, after ekFS's 16-byte header: STORE.md) is
  `LIB:` (`DL_LIB_TAG`), then the entry's file name. When the entry has the pointer's own file
  name the name is left out, so the usual pointer is 4 bytes and a folder listing's sizes alone
  tell it, with no file opened (`dl_list_dir` gives each file's size from the store's directory).
- An entry keeps its mod's file name, so a same-name upload replaces the one entry every folder
  points to.
- `/mods/active` names entries (`.lib/<name>.elemod CRC`), so the boot link, the payload table,
  the `.new` swap and the MODS page's checks read entries as they read any file below `/mods`.
- An `.elemod` below `/mods` that is no pointer (one from before the library) is its own entry
  until the next boot moves it in.
- `.lib` is a dot folder, so the route's listings and the MODS page leave it out (SAMPLES never
  sees the store: STORE.md).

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
| TELOS LINK (0.24) | one written, its folders made | unchanged |
| TELOS UNLINK (0.24) | that one deleted | kept, even with no pointer left: the next boot drops it then |
| TELOS FORMAT | all | all (everything under `/mods`) |

A route read or size of a pointer gives its entry's, so a client sees the mod in each folder.

## The boot

`dl_lib_boot` runs in `dl_boot` after the skip checks and before `/mods/active` is read, with the
crash guard (`.armed`) written around it. With `/mods` empty it does nothing. Otherwise:

1. **Migrate.** Each `.elemod` below `/mods` (to 3 folders, `/mods`' own files first) that is no
   pointer moves into the library under its name. A same-name entry with the same bytes takes it
   (merged); one with other bytes leaves it `<name>-2`, `-3`, ... `-99` (renamed), its pointer
   keeping the original name. A waiting `<name>.new` moves with it. A file that can't move stays
   where it is and still loads as its own entry (failed).
2. **Fix active** as for an upload.
3. **Sweep.** An entry no pointer and no line of `active` names goes with its `.new`: one left by a
   crash between an entry's write and its pointer's, or one whose last pointer was deleted while
   it was in the build. If the walk runs out of memory nothing goes.

`/mods/.status` shows the counts: `library: moved N, merged N, renamed N, dropped N, failed N`.
A second boot changes nothing.

## Tests

`tests/drive_lib_host.c` builds `lib.c` for the computer over a made-up ekFS;
`tests/test_drive_lib.py` checks the migration, a second boot, `.new`, the sweep, pointers and
links, release, and fixing `active`. The route's, TELOS's and the page's tests build with it
(`tests/test_drive_route.py`, `tests/test_drive_telos.py`, `tests/test_drive_page.py`).
