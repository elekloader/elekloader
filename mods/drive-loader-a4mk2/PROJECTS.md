# drive-loader: per-project mods and storage

The A4's per-project mods (`proj.c`, `projunit.c`, `proj.h`) follow the Rytm's
([PROJECTS.md](../drive-loader-ar2/PROJECTS.md); TELOS parity step 3, design signed off 2026-12-01),
built on core-a4mk2 0.12's per-project calls and `ev_store_adopt`. The A4's own store and item bytes
are what this page covers. The allocator is [docs/DRIVE.md](../../docs/DRIVE.md)'s; the route, boot link
and page are in [README.md](README.md) and [PAGE.md](PAGE.md).

A project slot has an entry that names its mod list and its own +Drive layout. A load of a
project whose list or layout differs from the running one asks first. CCs and knob ids stay
unit-wide.

## The files

The allocator is unchanged; what changes is which files hold its input.

- **`/mods/.store`** is the live layout only: format 2 (lock codes per track kind), no CC records
  and no knob runs.
- **`/mods/.units`** holds what stays unit-wide, the CCs, freed CCs and knob runs, in a file with
  `.store`'s header: format 2, or 3 with runs. A `.units` of the other format (the Rytm's) merges as
  none. The merge, the split and `patch --drive-units` are the Rytm's ([PROJECTS.md](../drive-loader-ar2/PROJECTS.md),
  "The files").
- **`/mods/.projects/`** is hidden, as `.lib` is, and its files (`sNNN`, `Lxxxxxxxx`, `known`,
  `legacy`) are the Rytm's as well.
- **Conversion** (`ev_store_adopt`) works as on the Rytm. The loader reads an item's mod bytes and
  generation at core-a4mk2 store.c's places (a sound's 4 bytes at +0xdc, +0xdd, +0xe8, +0xe9 and
  its generation at +0xf3; a kit's 16 at +0x5b0..+0x5bf and its generation at +0x5c4), and a change
  there changes `projunit.c`'s block with them.

## The boot

After the link writes `.store` and `.units` (`pj_boot`, from `boot.c`):

- **Migration, the converter's table and the slots' map** are the Rytm's.
- **The guard.** `core_store_guard_auto(1)`, as there. On the A4 the boot's link runs in
  `ev_boot_drive`, before stock's boot load of the working project, so that load is the boot's own
  load; core takes its slot from the working copy's active-slot byte.

Per-project mode needs a boot that linked normally (no skip) and placed +Drive storage.

## Loading a project

At the tick after `ev_project` (a load), with the slot and the image's layout ID from core:

| case | what happens |
|---|---|
| entry whose layout doesn't read the image (Transfer or SysEx wrote the slot), not the boot's load | the entry goes; as no entry |
| the boot's load, entry whose layout doesn't read the image (the working copy's ID, not the slot's) | the entry stays; nothing when the live layout reads both, else as no entry |
| image record | as no entry |
| entry, its layout live (or an ancestor of the live one) and its list the running one | nothing; the guard off |
| the boot's own load, entry layout live, list different | nothing (S3) |
| entry, anything else | LOAD PROJECT MODS; LOAD PROJECT MOD DATA when only the layout differs |
| no entry, the image's ID a known layout's (or its ancestor's), not live | LOAD PROJECT MOD DATA; an image record of that layout (not at the boot's load) |
| no entry, the image's ID live | nothing; the guard off; an image record of the live layout (not at the boot's load) |
| no entry, the image's ID unknown or 0 | nothing; the guard off, so it loads as today |
| CREATE NEW | nothing |

One question at most per load, in stock's confirm window, as stock's own project load prompt does
(decided 2026-12-02: no list of mods): `LOAD PROJECT MODS` or `LOAD PROJECT MOD DATA` over `AND
RESTART? Y/N`. A line's CRC is the staged CRC of the library entry, as `/mods/active` names it.

- **YES** is the Rytm's: `/mods/active` from the entry (LOAD PROJECT MODS only), the layout file,
  `.projects/after`, then the restart of APPLY & RESTART with `RESTARTING` in stock's message box.
  After that boot's load of the slot, if mods of the list are still missing (not in the library, or
  another version there) or refused or dropped by the boot, a message box counts them once (`1 MOD
  FAILED TO LOAD`), 3 s after that load (past the stock UI's stall at the first load after a boot),
  once no stock window has been up for 0.5 s. A mod the library lost stays in the boot's set as
  dropped, so the boot's state counts it.
- **NO** is the Rytm's: the running mods stay, the project's saved mod data stays as saved through
  its saves, and the MODS page opens with `PROJECT MODS NOT LOADED` over `SAVES KEEP ITS MOD DATA`
  (`.status` says so).

Stock's window takes the keys while it shows and calls the loader back with YES or NO (`win.c`);
the MODS page keeps its own boxes, drawn in its page. It waits for 0.5 s without a stock window
(LOAD OK), since stock takes away what lies over the panel when LOAD OK closes, and shows again
three times if taken away unanswered, then counts as NO. After YES the loader takes every key and
encoder turn until the restart.

## Saves and slot events

`ev_project_save` and `ev_project_slot` are queued (8 deep) and done at the next tick, after a save
that didn't fail:

| event | the slot's entry |
|---|---|
| SAVE PROJECT, SAVE PROJECT AS, a new project's first save, not kept (guarded, or after NO) | the running list and the live layout; its layout file written and indexed when new |
| SAVE PROJECT, kept | unchanged |
| SAVE PROJECT AS, kept | a copy of the source slot's entry or image record (core copies its mod bytes) |
| CLEAR (the PROJECT list, MANAGE PROJECTS, Transfer), INIT (Transfer's clear of the live project) | removed |
| PASTE | a copy of the copied slot's entry or record; removed when core doesn't know the source |

The running list is the boot's set, so an entry records what runs, not what LOAD TO BUILD or TELOS
SET saved since.

## FORGET DATA

While the project is kept the command is refused (`LOAD PROJECT MODS FIRST`, S7). Otherwise the
rewritten `.store` takes a new ID with the old one as its first ancestor (`pj_rekey`); the live
slot's entry and a new layout file follow at once, and the old layout file stays for any other
slot that names it.

## Core

Core's per-project hooks (slot, image ID, guard, converter, the pasted slot's source) are all
called from one block at the top of `projunit.c`, so a change of that API changes only it.

## Tests

`tests/test_drive_a4_proj.py` (the pure half, `tests/drive_a4_proj_host.c`, against
`tests/drive_projects_model.py` with the A4's item sizes; the `.store`/`.units` split against
`drive_store.py`; `js/test/drivestore.test.ts` the port) and
`tests/test_drive_a4_projunit.py` (the unit's half over a made-up store and core,
`tests/drive_a4_projunit_host.c`: migration, saves, slot events, prompts, YES and NO, stale entries,
the converter, image records, the sweep, FORGET DATA).

## Not yet proven on the unit

The stock addresses in `win.c` (the confirm window, the message box, the view controller's list)
and core-a4mk2 0.12's slot sites (the slot load, the slot clear) come from the Rytm's by matching and from Ghidra; whether the
message box splits a line at `\n` and whether the confirm window calls back on NO are not yet
seen on the unit (a window gone without an answer counts as NO either way). The global slot's
conversion is not ported (sounds and kits only, as on the Rytm).
