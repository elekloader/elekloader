# drive-loader (Analog Rytm MKII)

The +Drive mods loader's flashed part, for core-ar2 0.24 and newer on OS 1.74. It imports
`core_desc`, so the linker writes the build descriptor into every build that has it
(docs/DRIVE.md, "The build descriptor"). It exports its staging buffer's floor as
`drive_staging` and `drive_staging_size` (64 KB, its `.bss`; `DL_STAGING_SIZE` in `fs.h` and
the `.space` in `route.s`, which change together), which the descriptor's area record names,
and `drive_stage_top`, which sets the descriptor's `F_STAGE_TOP` (ABI 1.3). The boot reads
each file into the +Drive area itself, then the route and the MODS page use the area's free
tail (STAGE.md), so a mod file may be as large as the area.

It links the mods `/mods/active` names into the +Drive mods' area at boot, adds the MODS page in SETTINGS > GLOBAL, which writes `/mods/active`, and
answers TELOS's SysEx transfer ([TELOS.md](TELOS.md)). Mods are stored once, in the
hidden library `/mods/.lib`, the folders holding pointers ([LIBRARY.md](LIBRARY.md)).
What a +Drive mod may hold, the refusal codes and skip reasons are docs/FORMAT.md's,
"+Drive mods"; the link's checks and order are docs/DRIVE.md's, "The boot link".

## No /mods route

Stock's Data router (the one Transfer and Elektroid use for `/projects` and `/soundbanks`) has no
`/mods`: the Data root doesn't list it, so Transfer, Elektroid and the Data listing neither see nor
hold the loader's files, and no open read there can keep the MODS page from staging
(`dl_staging_take_idle`). TELOS's SysEx ([TELOS.md](TELOS.md)) is the only way in from a computer:
INFO, ENTRY, BEGIN/DATA/END, SET, DELETE, FORMAT, RESTART and READ, which gives `.build` (the
build descriptor), `.status` (the loader's status text), `.store`, `.units`, `active` and any
listed mod. Folders and moves are the MODS page's.

`route.c` and `route.s` keep the staging buffer, the commit TELOS's END uses (`dl_commit_file`),
`.status`'s text (`dl_status_now`) and the readers' bookkeeping; the Data router handler's code
there has no caller and is not registered (no site at 0x400a005e).

### Files

From 0.21 the files live in the loader's own store in raw eMMC sectors beside the +Drive
(`store.c`), not on the +Drive's ekFS, so SAMPLES, Transfer and FORMAT +DRIVE never reach them and
they carry no header; the first boot moves an older loader's ekFS `/mods` in (`migrate.c`). Layout,
safety and the move: [STORE.md](STORE.md).

A build for a unit test run sets `-DDL_TEST_DIR` (mod.json `cflags`), which makes the folder
`/~T MODS`. The test rules allow only `~T` items.
A unit test build may also set `-DDL_TEST_ARMED`, which lets the route take an upload of `.armed` too, so a
test can plant the crash flag (`elekloader mods`' clients do this on purpose only). Without it, the name is
refused like any other dot file. Neither flag is set by default.

### Firmware calls

All addresses are OS 1.74's. They were read in Ghidra.

| what | address |
|---|---|
| resolver, its getter's guard | `0x419438cc`, `0x419438c8` |
| add a handler | `0x4002da4a` |
| pattern compile (a route's entry is 0x1c bytes: the pattern's segments, a std::function; the route grows a table itself) | `0x4002f1d0` |
| std::string ctor, dtor, the empty string | `0x401bcff0`, `0x401bb540`, `0x419f2a0c` |
| operator new, delete | `0x40082a40`, `0x40082a4c` |
| block driver read, write (sector, bytes, buffer; 0 done; each takes the card mutex `0x42f92118`) | `0x40092436`, `0x40092606` |
| ekFS file ctor (0x2c bytes; 0 read), dtor, read, node, node size (less 16, for FsSample's own header): the move off ekFS only | `0x4007dcfa`, `0x4007d956`, `0x4007d822`, `0x4007d9d2`, `0x4007d9ec` |
| ekFS delete (files only), rmdir (an empty folder only; `0x4007daa4` is its bool wrapper): the move off ekFS only | `0x4007da78`, `0x4007bef8` |
| Directory ctor (0x130 bytes), dtor, count, child (+0 its node, +0x14 its name), shared_ptr release: the move off ekFS only | `0x4007ed48`, `0x4007ee02`, `0x4007e1bc`, `0x4007e794`, `0x40170bd8` |
| mutex lock, unlock | `0x400010bc`, `0x400011ee` |

## Linking at boot

`dl_boot` (`boot.c`) runs in core's `ev_boot_drive` (core-ar2's README, "+Drive storage at
boot"): ekFS is mounted and the audio start and the UI task haven't run, so nothing reads the
tables the link rewrites.

- **Skip.** No link when the eMMC or ekFS is down, [NO] is held (`skip_key`) or `/mods/.armed`
  is there (deleted, [NO] or not). A skip with `.store` or `.units` there turns
  `core_store_guard_auto` on: a save on that boot keeps the mod data.
- **The link** (`dlink.c`, with the JSON reader `json.c`) reads one file at a time into the
  +Drive area (STAGE.md) and works from `core_desc` only: pass 1, the checks in id order, the layout,
  pass 2 and the tables' merge. A pass-2 refusal starts the checks again without that mod. It
  writes the status records `/mods/.status` shows.
- **Limits and memory.** Up to 256 lines of `/mods/active` (`DL_MAX_MODS`); past that nothing
  loads (`count`). Nothing the boot keeps per line is in `.bss`: it reads `/mods/active` whole
  into the heap (stock's operator new, `0x40082a40`, set up and in use by `main()`'s static
  constructors before the site), counts its lines, and takes the set, the status records, the
  detail strings and the init list from the heap for that many. The link's working memory (the
  mods, the names, the symbols and their hash buckets, the entries) is also taken from the
  heap, sized to the +Drive area (docs/DRIVE.md, "The boot link": about 270 KB for the Rytm's
  4.3 MB area) and given back when the link returns; the MODS page's checks do the same. When
  the heap has no room the boot skips (`memory`, `NO MEMORY`).
- **The area** is what the flashed build leaves of core 0.11's: from the build's RAM end (this
  loader's own `.bss`, the 64 KB floor, included) rounded up to 4 KB, to 0x47FFF000.
  The descriptor's area record names it; the loader reads it from there.
- **Lookups.** Global names (the build's exports, the tables, `NAME_n` and the mods' exports)
  are found through hash buckets built after pass 1, each chain in the order the names were
  added: a lookup finds what an in-order scan would, in near-linear time.
- **The cache.** `dl_flush` pushes the used area's data-cache lines by address (set-and-way
  pushes nothing here), then sets CACR to `0xA40CE100`: stock's value without DCINVA.
- **The crash guard.** With a set chosen, it writes `/mods/.armed` before the link, so a link
  that faults or hangs is caught, and inits. When the link loads nothing it
  deletes `.armed` at once; otherwise it calls each `drive_init` in id order and deletes
  `.armed` 200 `ev_tick`s (10 s; sites: DRIVE.md) on.
- **The time.** `dl_boot` reads DTIM0's count (`0xfc07000c`, free running from the 132 MHz bus
  clock) as it starts, after the checks, after the link and the flush, and as it ends. `/mods/.status` shows it as `boot: N us (checks N, link N, inits N)`
  (the skip key's query alone is 20 ms of the checks); a part the boot didn't reach is 0.

- **std1**: as [drive-loader-a4mk2](../drive-loader-a4mk2/README.md#std1). **Id pools** (0.20): [DRIVE-POOLS.md](../../docs/DRIVE-POOLS.md).

`tests/test_drive_link.py` checks the linker, built for the computer (`tests/drive_link_host.c`), on
a made-up Rytm build, and the MODS page's `dl_check`.

| what | address |
|---|---|
| panel lock, send, unlock; sleep (µs); key held; DTIM0's count | `0x40001bf6`, `0x400019e4`, `0x40001c06`; `0x40098c84`; `0x40081c28`; `0xfc07000c` |

## The MODS page

A MODS row in SETTINGS > GLOBAL opens the page (`page.c`, `page.s`): stock's SAMPLES-style
two-pane browser on the `.elemod` files in `/mods` and its folders, whose ticked files are the
build. LOAD TO BUILD saves them to `/mods/active` only when the boot's own checks (`dl_check`)
pass them; the build list shows what the next boot keeps, adds and drops. Its keys, messages,
background checks and firmware calls are in [PAGE.md](PAGE.md).

## Files and tests

- `lib.c`, `lib.h`: the library; tests in LIBRARY.md.
- `store.c`, `fs.h` (the store, the mutex, the stage's owner), `migrate.c`, `ekfs.c`, `ekfs.h` (the
  move off ekFS): tests `tests/drive_store_ar2_host.c`, `tests/test_drive_store_ar2.py` (over a
  card in RAM and a made-up ekFS).
- `route.c`, `route.s`, `names.inc` (the name rules): the
  route. Tests: `tests/drive_route_names_host.c`, `tests/drive_depth_host.c` (the 3-deep
  limit), `tests/drive_move_host.c` (moves, uploads and Clears on a made-up file store),
  `tests/test_drive_route.py`; `tests/drive_ar2_route_host.c`, `tests/test_drive_ar2_route.py`
  (uploads in stock's order over the store on a card in RAM, the A4 loader's test).
- `flush.s`, `boot.c`, `dlink.c`, `json.c`, `sha256.c`: the boot link. Tests: `tests/drive_link_host.c`,
  `tests/test_drive_link.py`, `tests/test_drive_top_stage.py`, `test_drive_boot_skip.py`.
- `skip.c`, `payload.c`: payloads. Tests: `tests/test_drive_payload_skip.py`, `tests/test_drive_payload.py`.
- `telos.c`: TELOS. Tests: `tests/drive_telos_host.c`, `tests/test_drive_telos.py`.
- `proj.c`, `projunit.c`, `proj.h`, `win.c`: [PROJECTS.md](PROJECTS.md).
- `page.c`, `page.s`, `clip.inc` (the build list's label clip), `park.c` (parked data, the build list's saved data `*`): the
  MODS page. Tests: `tests/drive_page_clip_host.c`, `tests/drive_build_rows_host.c` (the build
  list after folder changes and moves over USB, parked data against `elekloader/drive_store.py`),
  `tests/drive_check_tick_host.c`, `tests/drive_reader_host.c` (a file over the stage),
  `tests/test_drive_page.py`.

`tools/modsrpc.py`: a Data RPC client (list, get, put, rm) for an emulator's `--usb-midi-tcp` port.

```bash
python -m elekloader.sdk.build mods/core-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build mods/drive-loader-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.patch --stock Analog-Rytm_MKII_OS1.74.syx --mod core-0.24.elemod --mod drive-loader-0.23.elemod --out dl.syx --version 1.74
```
