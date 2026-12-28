# drive-loader: per-project mods and storage

The Analog Rytm MKII Drive Loader's per-project mods (`proj.c`, `projunit.c`, `proj.h`; TELOS
parity step 3, design signed off 2026-12-01), on core-ar2 0.24's per-project calls and
`ev_store_adopt`. The allocator is [docs/DRIVE.md](../../docs/DRIVE.md)'s; the route, boot link
and page are in [README.md](README.md) and [PAGE.md](PAGE.md).

Each project slot has an entry naming its mod list and its own +Drive layout. Loading a project
whose list or layout isn't the running one asks; CCs and knob ids stay unit-wide.

## The files

The allocator is unchanged; what changes is which files hold its input.

- **`/mods/.store`** is the live layout only: format 1 with no CC records
  and no knob runs.
- **`/mods/.units`** holds what stays unit-wide: a `.store`-format file with
  the same header (IDs, generations, low marks) and only the CCs, the freed
  CCs and the knob runs (format 1, or 4 with runs). The boot reads the two
  merged into one state (`drive_store.merge_units`, `ds_units_merge`), places
  as before, and writes them split again (`split_units`). A field keeps its
  CC by its mod id and symbol in every project's layout. A `.store` from
  before the split carries its own CCs and runs, and the first boot moves
  them out. FORGET DATA leaves `.units` as it is. The route serves both read
  only; `elekloader.patch --drive-store .store --drive-units .units` keeps
  their codes and CCs free.
- **`/mods/.projects/`** is hidden, as `.lib` is: `sNNN` a slot's entry
  (`DLPJ`, u16 format 1, u8 slot, u8 flags, u32 layout ID, u32 CRC-32 of the
  file with this word 0, then `/mods/active`'s lines), or with flag 1 an image
  record (no lines: the layout the slot's image carries, see "The slots' map");
  `Lxxxxxxxx` a layout's
  `.store` bytes, by its ID in hex, shared by every slot naming it;
  `known`, the converter's index (`DLKN`, u16 format 1, u16 count, u32 size,
  u32 CRC, then per layout its ID, flashed ID, ancestors, sound and kit
  generations (its own and the flashed build's, 0 in an index from before 0.26), and its sound and kit fields, live then parked, as `.store`'s
  field records); `legacy`, the ID of the layout the first boot found
  (L0), kept until FORMAT.
- **Conversion** (`ev_store_adopt`). A sound or kit whose ID is a known layout's or one of its
  ancestors', with that layout's generation, has each field moved to the
  live layout's place of the same mod id, symbol, bits and init, live or
  parked, or the one the flashed build lists for it ([DRIVE-CARRY.md](../../docs/DRIVE-CARRY.md)).
  The bits the flashed build lists stay (without a list, those below its used mark) when the flashed
  IDs match, or, with a list, when the layout's flashed ID is one of the live build's or layout's ancestors and the
  flashed generation is the same, or was until the build took over the loader's; a field with no place is zeroed. Any other item is zeroed, as before.
  `ev_store_adopt` passes the stored item; the loader reads its mod bytes and
  generation at core-ar2 store.c's places (`SOUND_SPARE`, `SOUND_SPARE2`,
  `KIT_SPARE`), and a change there changes `projunit.c`'s block with them.

## The boot

After the link writes `.store` and `.units` (`pj_boot`, from `boot.c`):

- **Migration.** With no `.projects/legacy`, the live layout becomes layout file L0, recorded in
  `legacy` and `known`. No entry is made, so every project from before loads under it as now.
- **The layout before a repack.** Where the sounds' or kits' generation, live or flashed, differs
  from the `.store` the boot read, that layout is indexed in `known` with no layout file: sounds and
  the working project saved under it convert, and a build that took its repack over finds older
  builds' places through it. The project prompt passes over a record with no file.
- **The converter's table.** Each layout in `known` gets a move list against the live layout, read
  from RAM by `dl_store_adopt` (`ev_store_adopt`) in whatever task loads a sound or kit: an item of
  a known layout gets its bits at the live places, set field-run by field-run so other handlers'
  fields stay.
- **The guard.** `core_store_guard_auto(1)`: core guards by itself any load whose layout isn't the
  live one or an ancestor of it, the boot's own load too.
- **The slots' map.** One entry a tick is read in the background. Once all 128 are read, layout
  files no entry or image record names go, except L0 and the live layout, and leave `known`, but for
  the record of a layout the loader had repacked to
  (decided 2026-12-01: a layout a project image still uses stays). The loader learns an image's
  layout only when it loads or saves the slot: a slot Transfer wrote keeps its layout file from
  its first load on, and until then only while another slot names it.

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

A load asks at most once. The question is stock's confirm window, as stock's project load prompt
(decided 2026-12-02: no list of mods): `LOAD PROJECT MODS` or `LOAD PROJECT MOD DATA` over `AND
RESTART? Y/N`. A line's CRC is the library entry's staged CRC, as `/mods/active` names it.

- **YES** writes `/mods/active` from the entry (LOAD PROJECT MODS only), the layout file over
  `.store` unless the live layout already reads it (it is live or an ancestor), and the slot to
  `.projects/after`, then restarts as APPLY & RESTART does (2 s, the working project kept, the
  crash guard off, `core_restart`), stock's message box saying `RESTARTING` meanwhile. The kept working project carries the layout that ran before:
  a guarded load kept the project's own bytes and ID, an unguarded one the live layout's, which
  the next boot's layout keeps as an ancestor. A link that repacks a scope keeps the ancestor and
  bumps that scope's generation: sounds and kits then convert through `ev_store_adopt`, and the
  other scopes' fields there read as zero, as after any repack (docs/DRIVE.md). That boot's load
  of the slot keeps its entry. If it finds mods of the list still missing (not in the library, or
  another version there) or refused by the boot, a message box counts them once (`1 MOD FAILED TO
  LOAD`).
- **NO** keeps the running mods, and the project's saved mod data stays as saved through its saves
  and the working copy: a layout the live one can't read is held by core's guard, which its load
  turned on; one it reads (live, or an ancestor) loaded unguarded and stays so, since the live
  project holds its bytes (the guard would keep the working copy's mod bytes from before the
  load). Either way the project is kept ("kept" below) until the next load. The MODS page opens with `PROJECT MODS NOT LOADED` over `SAVES KEEP ITS
  MOD DATA`, and `.status` says so.

Stock's window takes the keys while it shows and calls the loader back with YES or NO (`win.c`, the
MODS page's confirm and boxes too). It is shown once no stock window (LOAD OK) has been up for
0.5 s, since stock takes away what lies over the panel when LOAD OK closes. A window taken away
unanswered shows again, three times, then counts as NO. After YES the loader takes every key and encoder turn until
the restart.

## Saves and slot events

`ev_project_save` and `ev_project_slot` are queued (8 deep) and done at the next tick, after a save
that didn't fail:

| event | the slot's entry |
|---|---|
| SAVE PROJECT, SAVE PROJECT AS, a new project's first save, not kept (guarded, or after NO) | the running list and the live layout; its layout file written and indexed when new |
| SAVE PROJECT, kept | unchanged |
| SAVE PROJECT AS, kept | a copy of the source slot's entry or image record (core copies its mod bytes) |
| CLEAR, INIT | removed |
| PASTE | a copy of the copied slot's entry or record; removed when core doesn't know the source |

The running list is the boot's set, so an entry records what runs, not what LOAD TO BUILD or TELOS
SET saved since.

## FORGET DATA

Refused while kept (`LOAD PROJECT MODS FIRST`, S7). Otherwise the rewritten `.store` takes a new
ID whose first ancestor is the old one (`pj_rekey`), and the live slot's entry and a new layout file
follow at once; the old layout file stays for any other slot naming it.

## Core

Every call to core's per-project hooks is in one block at the top of `projunit.c` (slot, image ID,
guard, converter, the pasted slot's source), so a change of that API changes only it.

## Tests

`tests/test_drive_proj.py` (the pure half, `tests/drive_proj_host.c`, against
`tests/drive_projects_model.py`; the `.store`/`.units` split against `drive_store.py`;
`js/test/drivestore.test.ts` the port) and
`tests/test_drive_projunit.py` (the unit's half over a made-up file store and core,
`tests/drive_projunit_host.c`: migration, saves, slot events, prompts, YES and NO, stale entries,
the converter, image records, the sweep, FORGET DATA).
