# +Drive mods: the link and the tools

How the Analog Rytm MKII's Drive Loader (`mods/drive-loader-ar2/`) links
the +Drive mods `/mods/active` names at boot, and the computer's tools that
do the same. What a +Drive mod may hold, `/mods/active`'s lines, the refusal
codes and the data container are in [FORMAT.md](FORMAT.md), "+Drive mods";
the loader's firmware side is in its
[README](../mods/drive-loader-ar2/README.md). The Analog Four MKII's loader
(`mods/drive-loader-a4mk2/`) links the same way over a file store of its own,
since the A4's +Drive has no file system; its
[README](../mods/drive-loader-a4mk2/README.md) has the store.

## The boot link

The link runs in this order:
1. *Pass 1*, each line in order: a missing file or a different CRC is
   dropped; a file larger than the room it is read into (the +Drive area
   on a build whose descriptor has `F_STAGE_TOP`, else the staging buffer)
   is refused; then the
   file's own rules, first failure wins: JSON, format (`elemod` 2, the id,
   the version), target (`target.device` and `target.os` against the
   descriptor's), the fields above, sections, regions, relocations,
   contributions (with `F_STD_MAP`, `events` is `"std1"` or none and a
   `"std": true` contribution names a standard event, which the
   descriptor's claims of kind 3 map to the core's table; one they don't
   map is a `std` refusal; with `F_COLLECTIONS`, a `to` the build lacks is
   kept for the check rounds), exports, then storage fields (on a build that keeps
   +Drive storage: each a global name, as an export is; a field the core
   can't keep is a `format` refusal), then, with `F_COLLECTIONS`, the
   tables it declares ("+Drive collections").
2. *Check rounds* over the living mods in id order (UTF-8 bytes; of two
   files with one id the earlier line counts first), again until a round
   refuses nothing; a mod refused earlier in a round stops counting.
   First failure wins: its id is a flashed module's or an earlier living
   mod's; `resources.core` is newer than module 0's version; a `requires`
   is neither flashed nor a living mod; a `conflicts` is flashed, or an
   earlier living mod names it or is named by it (of a pair, the later one
   goes); an export (a +Drive table's `NAME` and `NAME_n` too) is a flashed
   name or an earlier living mod's; a resource name is claimed by the build
   or an earlier living mod; an import is none of the names above and not
   weak; with `F_COLLECTIONS`, a contribution to a table the build lacks has
   no living mod declaring it, or its data is not whole entries of that
   table (`table`). Then each table in
   descriptor order: while its count plus the living mods' entries pass its
   capacity, the last living mod in id order with an entry there is
   refused. Then the storage room ("+Drive storage", `fit`), one refusal
   at a time (`store`), and the rounds again, until neither refuses.
3. *Layout* from the area's start: every `.run` in placement order at its
   alignment (at least 4), then every `.bss` likewise, each block ending
   4-aligned, then with `F_COLLECTIONS` each +Drive table. Past the area's end, the last living mod in id order is
   refused and the check runs again. Then the living mods' storage fields
   are placed from `/mods/.store` ("+Drive storage"), which gives each
   field's symbol its descriptor. The Drive Loader stages files at the
   area's top (decided 2026-11-11; `dl_stage_top`, the descriptor's
   `F_STAGE_TOP`, `Build.stage_top`): pass 1 reads each file at the area's
   start and pass 2 just under its end, so the placement order is by file
   length, the longest first (ties in id order), and the layout also
   refuses when a mod's file, read there, would reach below the end of its
   own `.run`; the refusal's KB is the worse of the two overruns. Without
   the flag, the placement order is the id order.
4. *Pass 2*, in placement order: `.run` decoded into place (a `stock` part is
   copied from the running OS), `.bss` zeroed, relocations applied (a
   symbol is the mod's own first, then a global name, then `core_zero` for
   a weak import). A `pc16` or `abs16` out of range refuses the mod and the check
   runs again. With the stage at the top, every `.bss` and the bytes above
   it, to the highest a read reached, are zeroed after pass 2.
5. *Merge*: each table that gets an entry is rewritten with the flashed
   entries and the new ones sorted by (order, id, then the flashed position
   or the contribution's index and entry), the entries' relocations applied
   at their final address, then zero entries to capacity + 1. Other tables
   are not touched. A +Drive table is written the same way, with no
   flashed entries and one zero entry.
6. *Storage*: `core_store_ids` gets the live layout ID and its ancestors,
   `core_store_gens` each scope's live generation, and `core_lock_codes`,
   `core_lock_ccs`, `core_field_inits` and `core_handles` the +Drive fields'
   entries after their flashed ones. This happens on every boot that links,
   also when nothing loads (every field then parks) or no set is chosen
   but `/mods/.store` is there, and on a boot with [NO] held (no mods, the
   fields parked, `.store` not written); a boot the crash guard skips
   touches nothing. Then `/mods/.store` is written, as `.store.tmp` and a
   rename under the loader's mutex, when its bytes changed. `.status` has a
   line `store: id 0x..., N fields, M parked, kept|written|write failed`.
7. *Sites*: each loaded mod's sites, in id order, written over the running
   main OS (below, "Sites").

**Status records**: one of 32 bytes for each line of `/mods/active` (none
past 256 lines): u8 state, u8 code, u16 argument, then the id (the file
name until pass 1 reads the mod's id), NUL-padded to 28 bytes; and beside
them a detail string of 32 bytes each (a name the refusal is about,
NUL-terminated); their codes are FORMAT.md's, "+Drive refusal codes". The loader takes them from the heap at boot, sized to the
lines.

**The loader's room**: the link's working memory comes from the heap for
the link and goes back after it. Its pools are sized to the area, per
started MB of it (at least 1), each at most 65,520: 12,288 bytes of names
and 1,024 list items over all files (a refused file keeps its share of
these two), 1,024 global names past the flashed build's own, 1,024 symbols
in one file, 256 entries and 2,048 bytes of them with 256 relocations. A
merge has room for the biggest table +Drive entries can go to. Global names
are found through hash buckets, in the order a scan would find them.

## Payloads on the +Drive

A loader whose descriptor has `F_PAYLOAD_SKIP` (drive-loader-a4mk2 and
drive-loader-ar2) keeps a mod's `.payload` on the +Drive: its bytes never take
room in the area. The `.elemod` stays one JSON file.

- **Skippable.** A `.payload` whose `"len"` and 64-digit `"sha256"` come
  before `"parts"`, and whose `"parts"` is one `["hex", "..."]` part, as the
  SDK's build writes it (the linker checks a `.payload`'s `sha256`). While the boot stages a file (`skip.c`,
  `dl_stage_file`), it follows the JSON a byte at a time; at that hex
  string's opening quote it notes the file offset, length and sha256, seeks
  past the hex and stages on from the closing quote, so the staged JSON has
  `""` there and the linker reads it unchanged. Reads turn to 64 bytes once
  the `.payload` object opens, so the hex passes through the stage only
  within a read, and is never kept.
- **Linked.** The linker takes a `.payload` left as one empty hex part and
  places nothing for it. Any other `.payload` is a `feature` refusal
  (`.payload`), and so is a relocation to `sec:.payload`, in `relocs` or an
  entry's (`relocs into .payload`): the payload is never in RAM. A symbol in
  `.payload` is no symbol to the loader, so a reference to it is an
  `import` refusal.
- **Staged length and CRC.** Everything that sizes or checks a file uses the
  staged file: the room it needs, the placement by length and the CRC
  `/mods/active` names (`drive.stage`, `drive.staged`, `active_text(...,
  build)`). A file with no skippable payload stages as it is.
- **The table.** After the link the boot keeps, for each loaded mod with a
  payload, {id (FNV-1a of the mod's id, as `core_payloads`), length, hex
  offset, the file's first sector and size, sha256, path} in
  `drive_payloads` (64 entries), before the mods' `drive_init`. From
  drive-loader-ar2 0.13 and drive-loader-a4mk2 0.3 the checks keep the living mods with a payload within
  64: past that, the last in id order is refused with `payloads` (33), as a
  full table's last adder, so a mod that loads always has its payload in the
  table; the notes start again with each round's pass 2, which stages only
  the living mods. `drive_payload_find(id)` looks one up and
  `dl_payload_read(p, at, out, n)` decodes n bytes from byte at, under the
  loader's mutex, from a task only (drive-loader-ar2 0.12: one seek a call,
  the hex read into `out` and decoded in place, so a 4 KB buffer moves 2 KB
  a read at first, halving, and the last 64 bytes go through the stack;
  drive-loader-a4mk2 0.2 the same, with each read of a sector or more cut
  to end on a card sector, so the store reads whole sectors straight into
  `out`: a 4 KB read takes 7 to 10 card reads, not 64 to 80);
  it refuses (-2) when the file's sector
  or size changed since the boot (on the Rytm's ekFS, which has no sector,
  the size alone: `sector` is 0), so a reader still checks the sha256 of
  what it ships. A file staged twice (pass 2) counts once.
- **The API** (drive-loader-ar2 0.12, drive-loader-a4mk2 0.2;
  `analog-rytm-mk2/drivepay.h`, `analog-four-mk2/drivepay.h`, the same calls). The
  word `drive_payload_abi` (1) and `drive_payload_count`, `drive_payload_at`,
  `drive_payload_find`, `drive_payload_info` (id, length, sha256) and
  `dl_payload_read` on an opaque handle; `struct drive_payload` stays the
  loader's. sidecar-core imports them weakly, so `drive_payload_abi` reads
  0 without a loader, and a flashed or +Drive sidecar-core uses the same
  names. At the Pi's connect it walks `core_payloads` (a flashed mod's, in
  RAM), then entries 0..count-1, sends {id, length, sha256} for each and
  streams the ones the Pi lacks; caching on the Pi by hash is its side.
- **In use** (drive-loader-ar2 0.12, drive-loader-a4mk2 0.2). A file the boot loaded whose payload
  the table keeps can't be deleted or moved until the next boot: its route
  entry and listing have no Clear, a `.mv` of it or of a folder holding it
  is refused (`In use: restart first`), and the MODS page's DELETE refuses
  it (`IN USE: RESTART FIRST`). An upload over it is kept as `<name>.new`
  (the route's note `pending restart: <name>`); the next boot renames each
  `/mods/active` line's `<name>.new` over `<name>` before staging (the old
  file to `<name>.old` first; on the A4 one write of the store's directory,
  `ds_swap`, with no `.old`). A line with an update takes the new file's
  CRC, and `/mods/active` is written with it before the swaps, so a power
  cut never leaves the new file under the old CRC: the next boot finishes
  the swap. A swap that fails keeps the old file and the `.new` and puts
  its line's old CRC back. On the Rytm, an `active.tmp` a cut left with no
  `active` goes in at the next boot. A name below `/mods` with no
  room for `.new` in the A4 store's paths (over 118 bytes) refuses an upload
  over a file in use (`In use: restart first`). On the Rytm, stock's
  SAMPLES browser and Transfer can still change such a file:
  `dl_payload_read`'s -2 is the backstop; on the A4 nothing else reaches the
  store, not even FORMAT +DRIVE (drive-loader-a4mk2 0.5), so -2 is only a
  backstop there. `.status` lists `payloads: N
  kept`, `updates at boot: N applied, M failed` after a boot that
  had any, a `payload ID LEN PATH` line per entry and a `pending PATH` line
  per waiting update.

## +Drive collections

A loader whose descriptor has `F_COLLECTIONS` (drive-loader-a4mk2 and
drive-loader-ar2) links tables +Drive mods declare, so a flashed mod's
`collections` and the contributions to them load from the +Drive unchanged.
Flashed code never reads a +Drive table: its link is done at build.

- **Declaring.** Pass 1 reads each table of a mod's `collections`: a name
  of 1 to 59 bytes and an `"entry"` that is a multiple of 4 (at most
  65,535), else `format`. A DSP table (`"space"`) is a `feature` refusal
  (`collections`). `"spare"`, `"max"` and `"render"` size a flashed build's
  tables and are ignored here. `NAME` and `NAME_n` are the mod's global
  names, checked as its exports are, so of two mods declaring one name the
  later in id order goes (`export`), and so does one naming a flashed
  table, export or `NAME_n`.
- **Adding.** A contribution whose `to` the build lacks waits for the check
  rounds: there it goes to the first living mod in id order that declares
  that table, and is refused (`table`) when none does or its data is not
  whole entries; when a declarer is refused, its adders go in the next
  round, as a `requires` does. The order of `/mods/active` doesn't matter.
- **Placed.** The layout puts each living mod's tables after every `.bss`,
  in id order and the order the mod lists them: its living entries and a
  zero entry, 4-aligned, so the area's end counts them. `NAME` is its
  address and `NAME_n` its entries. The merge sorts them as it sorts a
  flashed table's, by (order, id, the contribution's index and entry), and
  applies their relocations there.
- **Room.** A +Drive table has no capacity: its entries are bounded by the
  entry bytes' pool, and the merge's room grows to fit them. The tables
  come from a pool of their own (64 per started MB of the area).

## Knob ids on the +Drive

A loader whose descriptor has `F_KNOBS` (drive-loader-a4mk2 and
drive-loader-ar2) gives +Drive mods knob ids by count, as the
linker gives flashed mods theirs (docs/ADAPTING.md, "Knob ids by count
(Analog Four MKII)"), so a flashed mod's `"knobs"` and its `__knobs`
relocations load from the +Drive unchanged. The flashed ids are below
0x4000; the +Drive's are 0x4000..0x7fff on both devices (the profile's
`drive_knobs`), so a reflash never moves them. The rules below are the
device profile's `param_ids`, which each loader's dl.h has as constants:
the A4's are given here, the Rytm's are the core's 469..554, own ids from
555 (0x22b), and four tables (`core_params`, and `core_param_locks`,
`core_knob_looks` and `core_knob_flags`, whose entries take own ids only).

- **The flashed ids.** The descriptor names the ids each flashed module's
  entries in those tables take, its run included, as
  claims of kind 4 (`"<first> <last>"`, hex).
- **Form.** `"knobs"` is 0..1024 and `__knobs` no mod's symbol; a relocation
  to `__knobs` is `abs32` or `abs16` (`abs16` on a build with `F_ABS16`)
  with an addend below `"knobs"` (else `format`). `__knobs` is the import of a mod with `"knobs"` only.
- **Fixed ids.** The ids a mod's entries name in its own `.run` bytes
  follow the linker's rules, in the check rounds after `claim`: none of the
  core's 0x127..0x1ff, a `core_knob_looks` entry's from 0x200 up, and from
  0x200 up none a flashed module's or an earlier living mod's in id order
  (`ids`, its detail the ids and whose).
- **Runs.** After the room, each living `"knobs"` mod gets its run as
  store.knobs gives a lockfile's: a run stays while its mod asks for as
  many and no fixed id is in it; a freed run waits for its mod until the
  never-used ids run out, then goes out again. A mod with no run left is
  refused (`ids`, `run of N: none free`), and the rounds start again.
- **Kept.** The runs, the freed runs (the latest 512) and the next id go into
  `/mods/.store` (format 3 on the A4, format 4 on the Rytm). A link that never settles keeps the old ones;
  FORGET DATA keeps them too.

## Id pools on the +Drive

A loader whose descriptor has `F_POOLS` (drive-loader-ar2 0.20 and
drive-loader-a4mk2 0.8) gives +Drive mods ids from id pools
(docs/ADAPTING.md, "Id pools"), so a mod's `"pool_ids"` and its
`__pool_<name>` relocations load from the +Drive unchanged, and so does a
mod's `"id_pools"`. The +Drive's ids come from the ids the flashed build
left free in the pool; `/mods/.store` keeps them across boots, and a build
given that `.store` keeps them free ("+Drive storage", "A later build").

- **The flashed pools.** The descriptor names each pool a flashed module
  declares as a claim of kind 5 (`"<name> <first> <last>"`, hex) by that
  module, and the ids each flashed module holds as claims of kind 6 (the
  same form, one per run of consecutive ids) by the holding module.
- **Form.** Pass 1 reads `"id_pools"` and `"pool_ids"` as the linker does:
  a pool's name of 1 to 32 letters, digits or `_`, a declared span in
  0..65535 of at most 4096 ids, a count of 1 to 4096 (else `format`). A
  relocation to `__pool_<name>` is `abs32` or `abs16` with an addend below
  the mod's count from that pool (`format`), and `__pool_<name>` is the
  import of a mod that asks that pool only. The loader keeps 64 pool
  records per started MB of the area, and 512 asked ids in all (`limit`).
- **Owners.** In the check rounds after `ids`, as +Drive collections go: a
  pool a flashed module or an earlier living mod in id order declares is
  refused (`pool`, `NAME taken`), and so is a mod asking a pool that neither
  the flashed build nor a living mod declares (`NAME undeclared`). When a
  declarer is refused its askers go in the next round; the order of
  `/mods/active` doesn't matter.
- **Ids.** After the knob runs, each living mod gets its ids as
  store.pool_ids gives a lockfile's, by pool name, then mod id: an id stays
  with its mod while the mod asks for it; a new one is the highest id of the
  pool that no flashed module holds and that was never given out, so the
  +Drive's ids grow down from the top while a flashed build's grow up from
  the bottom; a freed id waits for its mod until those run out. An id a
  flashed module holds now is given up, and its mod gets another. A mod
  with no id left is refused (`pool`, `NAME full`), and the rounds start
  again. The relocation's value is the mod's addend-th id, not a sum.
- **Kept.** The ids and the freed ids (the latest 512) go into
  `/mods/.store` (the header's flags bit 0, after the knob runs, in any
  format that has them: [DRIVE-BYTES.md](DRIVE-BYTES.md), "/mods/.store"); ids whose pool
  is gone are freed. A link that never settles keeps the old ones; FORGET
  DATA keeps them too.

## Sites

On a build whose descriptor has a site map (ABI 1.2), a +Drive mod may
change the main OS with `sites` and read it with `copied` blocks, as a
flashed mod does. The checks:

- *Pass 1*, after the exports, each file alone: every site's form (`addr`,
  `len`, `new` of that length, `kind` `code` or `data`, a 64-digit
  `stock_sha256`, relocations `abs32`, `pc32` or `pc16`, and `abs16` with
  `F_ABS16`, inside it) and
  every copied block's (`lo` < `hi`, `to`), each inside the main OS (from
  its load address to the build's boot copier), else `format`; past the
  loader's room for them, `limit`. Then, refused `clash` (code 30): a site that
  overlaps a range of the site map (kind 1: the flashed build's sites,
  copied blocks, protected and kept ranges and appended code) or a
  pre-link range (kind 3), then a site whose bytes aren't its
  `stock_sha256` (kind 4), then a copied block over a flashed site (kind 1).
- *Check rounds*, after the imports: a site or copied block that shares a
  byte with an earlier living mod's site, or a site that shares one with an
  earlier mod's copied block (kind 2, the line the earlier mod's): the
  later in id order goes. Two copied blocks may overlap.
- *Pass 2*: each site's `new` bytes, its relocations applied at the site's
  own address (a `pc16` or `abs16` out of range is `range`).

A `clash` refusal's argument is its kind << 8, plus the earlier mod's line
for kind 2; its detail is the site's, block's or claim's address as 8 hex
digits, then for kind 1 the flashed owner's name when the site map names a
module.

After the merge, the loader keeps each site's stock bytes (`dl_sites`, from
the heap; with no room, nothing loads: skip `memory`), then writes each
site with interrupts masked (SR 0x2700) and pushes the data cache's lines
over it; the cache flush after the link invalidates the instruction cache.
A later check of a set (the MODS page's) reads a site's stock bytes through
the ones kept, so the mods the boot loaded still pass. `/mods/.status`
lists every applied site (`site ID 0xADDRESS LENGTH`), and after a boot that
applied one the crash guard (`/mods/.armed`) stays on until 60 s have passed
and the MODS page doesn't show, whichever is later.

On the computer, `link --device-layout` writes each site's bytes to
`sites/ADDRESS.bin` and lists them in `summary.json`; the stock bytes are
checked only against a built image (a `.build` file alone has none).

## Claims

On a build whose descriptor has `F_CLAIMS` (both +Drive loaders,
`drive_claims`),
a +Drive mod's contribution may carry `claims`, `[[lo, hi], ...]`: byte
ranges of the main OS its entry relies on, which no other mod may change or
claim, as the build's linker checks them (link.py `check`). Nothing is
written for a claim. The site map then also lists each flashed
contribution's claims (kind 7, by its module). The checks are the sites':

- *Pass 1*, after the sites: each claim's form (two numbers, `lo` < `hi`,
  inside the main OS), else `format`; claims count toward the loader's room
  for sites (`limit`). Then refused `clash`: a claim over any range of the
  site map (kind 1, with the flashed owner's name for a site, copied block
  or claim) or a pre-link range (kind 3).
- *Check rounds*, with the sites: a claim that shares a byte with an
  earlier living mod's site or claim, or a site that shares one with an
  earlier mod's claim (kind 2): the later in id order goes. A claim and a
  copied block may overlap.

A +Drive site over a flashed claim is refused as one over a flashed site.
Without the flag (an older loader), `claims` is the feature refusal
`claims`.

## Regions on the A4

The A4's +Drive takes no `resources.regions`: it is the feature refusal
`regions`. A region is a fixed address that nothing zeroes, kept across the
boot link; since core-a4mk2
0.6 the A4's free areas sit inside the mods' own RAM, where the +Drive area
and the flashed mods' `.bss` are, so a region there would overlap memory
the link places and zeroes. A +Drive mod that needs RAM of its own uses
`.bss`.

## On the computer

`elekloader/drive.py` links the same way on the computer:
`elekloader check BUILD MODS...` (the build-checker) and `elekloader link
--device-layout BUILD MODS... --out DIR` (the boot linker's twin). BUILD
is a built `.syx` or main OS image, or the descriptor alone (`/mods/.build`,
as `elekloader mods get .build` saves it), which is enough to check but not
for the tables' flashed bytes. The twin writes `area.bin` (the area from its
start to the layout's end), `tables/NAME.bin` for each table it rewrites
(its capacity + 1 entries, the address in `summary.json`), `status.bin` and
`detail.bin` (the status records, "The boot link" above), `sites/ADDRESS.bin` (each site's
patched bytes, "Sites" above), `status.txt` and `summary.json`. The same
inputs give the same bytes.

`elekloader mods` moves files over USB MIDI (`elekloader/datarpc.py`; on
Windows through winmm, `elekloader/winmm.py`, as python-rtmidi drops SysEx
over 1 KB there; elsewhere with `mido` and `python-rtmidi`): `ls [FOLDER]`, `get NAME` (also `.build`,
`.status` and `.store`), `put FILES... [--into FOLDER]` (`check` runs them against the unit's `.build` first;
nothing is uploaded if one is refused; the folders are made as needed; after each upload the
`last:` line of `/mods/.status` must read `saved NAME`, as the route can't refuse a commit that
fails, else it stops with that line and no `UPLOADED`), `rm NAME` (a file, or an empty
folder; the route refuses a folder with anything in it, `Folder not empty`) and `active NAMES...` (writes `/mods/active` when the set loads, checked against `last:` as an upload is; with no NAMES, a `#` line, as the A4's store keeps no empty file). A NAME is a path below
`/mods`, in up to 3 folders (`fx/delays/x.elemod`); the route lists a folder as an item whose
children byte is 1, as stock's `/soundbanks` lists its banks, and `Mods.walk` lists every folder. `--folder` names the route's
folder (`/mods`). `room` prints the most bytes one upload or read takes on
the unit now: the `stage:` line of `/mods/.status`, the Drive Loader's live
stage ([STAGE.md](../mods/drive-loader-ar2/STAGE.md)), which changes with each boot's set; `put`
refuses a file over it before sending anything. Reads count the bytes they
get and never use the router's per-mille progress, which wraps past
4,294,967 bytes. Each read reply must be for the job asked for and at
least as long as it says (its word at +10 is not the chunk: the Rytm's
route answers the same address there for every chunk), and the whole read must pass its container's length
and CRC-32; a read that came through damaged (a reply cut short on the way,
as behind the Sidecar Pi in T463) is read again, three reads in all, the
last in 768-byte chunks, and each damaged one is kept in
`Client.damaged` with its bytes. The TypeScript engine has `check` (`js/src/drive.ts`),
the container and the same requests (`container.ts`, `datarpc.ts`, over any
port: Web MIDI on a page), with the same results and bytes
(`js/test/drive.test.ts`).

## +Drive storage

A +Drive mod's storage fields go in the same bytes as the flashed build's,
so saves, write-through, SysEx and library sounds carry them as they carry
flashed fields. The loader places them at boot; `elekloader/drive_store.py`
is that allocator on the computer, and `js/src/drivestore.ts` its port (the
same placements, `.store` bytes and notes: `js/test/drivestore.test.ts`).
The loader (`mods/drive-loader-ar2/dstore.c`) is its port to C, checked
against the same vectors (`tests/test_drive_store_host.py`, which also runs
random sets against `drive_store.py`), and `elekloader link --device-layout
--store FILE` runs it inside the boot link's twin (`store.bin`,
`store_gens.bin` and the five tables; `tests/test_drive_link_store.py`
compares the C link and the twin through a run of boots). A build keeps
+Drive storage when its descriptor has the six scopes, the five tables and
core 0.14's `core_store_gens`; elsewhere pass 1 refuses `storage` as before. A field the core can't keep (a
`"track"`, a `"mod"` kit field, FORMAT.md's "Mod storage" rules) is a `format`
refusal; a room refusal (`store`) has the detail `WHAT NEED HAVE`: a scope,
`codes` or a table (`core_lock_codes`, `core_field_inits`, `core_handles`),
what the set needs and what there is.
A `.store` past the loader's own room (64 KB, 512 fields or parked fields,
256 of each code and CC list) reads as none, as a bad one does.

It reads only what the unit can read: each scope's room, used bits and
generation (the descriptor's storage record), the layout ID and ancestors
(`core_store_ids`), the codes, CCs and inits the build gives its own
fields (`core_lock_codes`, `core_lock_ccs`, `core_field_inits`), and
whether the core exports `core_lfo_dsts`. The
descriptor alone (`/mods/.build`) is enough for `fit`, not for placing. On a
build with extension storage (core-ar2 0.28) the check still places the
fields from the descriptor alone, as if the build held no codes or CCs of
its own, to find the extension's RAM and so where the mods' code starts:
the places and the RAM come out as the built image's; where a `"lfo"`
field shares a scope with the build's own, it may count the core's LFO
destination field too and so a little more RAM.

- **Pool**: a scope's bits from the build's used bits to its room. Fields
  go in from the room's top down, in (mod id, symbol) order (UTF-8 bytes),
  so a later flashed build that grows from its used bits meets them late.
- **Kept**: a field keeps its bits while its mod declares it with the same
  scope, width and init.
- **Parked**: a field no chosen mod declares keeps its bits and values; the
  core counts it as owned, and it gets its place back when its mod
  returns. `forget` (FORGET DATA on the MODS page: mods/drive-loader-ar2/PAGE.md,
  "Saved data") drops a parked mod's fields, codes and CCs; their bits are given out again only by a repack.
- **Repack**: when a scope's never-used bits (below its low mark) run out,
  or the flashed build repacked the scope, grew into a field or has less
  room, the scope gets a new generation, its parked fields are dropped and
  its fields are packed again from the top. Items saved before load the
  scope at defaults, flashed fields too. A flashed repack alone gives the
  scope the build's generation.
- **Codes**: from the range's top down (127, 126, ...), past the build's
  highest code; kept while the field keeps its place, kept for a parked
  field, and the one freed longest ago is given out once the codes above
  the build's are gone. A code the build has taken since is given up. On
  the Analog Four MKII all of this is per track kind (0x70..0x7f each): a
  sound field's code is the synth tracks', a kit field's the FX track's, or
  the CV track's with `"track": "cv"`; a code freed in one kind is given out
  again only in that kind, and a field whose kind changes takes a new code.
- **CCs**: from the device's pool, from its end, past the build's own; a
  kit field skips those stock maps on the FX channel (on the A4, those the
  FX or CV tables map). A full `core_lock_ccs` leaves a field on its NRPN
  only.
- **LFO destinations**: an `"lfo"` field is an LFO destination only where
  the core keeps the LFO's code in its own field of that scope
  (`core_lfo_dst` sound, `core_fx_lfo_dst` kit, 7 bits each). A build
  places one only for a flashed `"lfo"` field, so with a core that keeps
  them live (core-ar2 0.14's `core_lfo_dsts`) the allocator places the
  core's field as one more field of the core's id, only while a chosen mod
  has an `"lfo"` field of that scope and the build places none, and the
  loader writes its descriptor into `core_lfo_dsts`. It counts in the room,
  parks and comes back like a mod's field. The A4 has none of this: its
  LFOs take `"mod"` fields, so the link refuses `"lfo"`, and a kit field
  may be `"mod"`.
- **Offset** (`F_OFFSETS`): a field's `"offset"` is placed as flashed, and
  refused only for bits that are not there: [DRIVE-OFFSETS.md](DRIVE-OFFSETS.md).
- **Room**: `fit` refuses the last mod in id order while a scope, the free
  codes (on the A4 each kind's: `codes-synth`, `codes-fx`, `codes-cv`), or
  `core_lock_codes`', `core_field_inits`' or `core_handles`' spare entries
  are short, and checks again.
- **Layout ID**: the flashed ID while `.store` holds nothing and no
  generation moved; otherwise the first 4 bytes of a SHA-256 of `ELKDRIVE`,
  the flashed ID, each scope's generation, every field (parked too: u8
  scope, u8 bits, u16 offset, u32 init, then the mod id and symbol, each a
  u8 length and its bytes, by scope then offset) and every code and freed
  code (u8 code, the two names, by code; on the A4 by kind then code, each
  after its kind's number), 0 read as 1. A park moves no bit,
  so it keeps the ID. The ancestors are the last 15 live IDs, then the
  flashed ID and its ancestors, at most 15.

**A later build** keeps the +Drive's codes and CCs free when it is given the
unit's `.store` (`elekloader mods get .store`, then `elekloader.patch
--drive-store .store`, with `--drive-units .units` when the loader's are split:
[PROJECTS.md](../mods/drive-loader-ar2/PROJECTS.md), [the A4's](../mods/drive-loader-a4mk2/PROJECTS.md)). The lockfile keeps
what it read under `"drive"` (each scope's low mark, the codes and CCs the
+Drive's fields and parked fields hold; on the A4 the codes per track kind,
and a field skips only its own kind's), so later builds keep them free too
until another `.store` replaces it (`--drive-store none` drops it). A new
flashed code or CC skips the +Drive's, and a freed one is given out again
only when it is not one of them; only when nothing else is left does the
build take one, with a note, and the loader gives the +Drive field another.
Bits can't be kept so, as the loader reads the used bits as one mark: a build that grows past a scope's low mark, or repacks a scope the
+Drive keeps bits in, is placed as before, and a note names the scope the
loader repacks at its next boot.

**/mods/.store**, the loader's state (each scope's marks, the layout IDs,
the fields, parked fields, codes and CCs, the knob runs), is rewritten only
when its bytes change; a missing, short or bad file reads as none, a fresh
placement. Its formats: [DRIVE-BYTES.md](DRIVE-BYTES.md), "/mods/.store".

### Extension storage on the +Drive

With core-ar2 0.28 (core-a4mk2 0.14 on the A4) a +Drive mod's field goes where it would go flashed
(FORMAT.md, "Mod storage"; decided 2026-12-09): `"inline": true` in its
item's spare bits (refused without room there), `false` in its item's
extension record, and `"prefer"` (the default) in the spare bits while they
have room, else the extension. An array (`"count"`) or a blob (`"bytes"`) is
always the extension's. Nothing in a mod's JSON is particular to the +Drive.

The build keeps extension storage for the +Drive when its descriptor has
the extension record (ABI 1.4), the core exports `core_ext_layout`, and the
table `core_ext_fields` is there; else every field is inline, and an array,
a blob or `"inline": false` is a `store` refusal (`extension`). The
allocator places the extension fields as the linker does: each extension
scope from its used bits, a field kept while its mod declares it alike, a
parked one keeping its place, a scope repacked (new generation) when it runs
out. A field that is not one plain field of at most 32 bits in an extension
scope (an array, a blob, a wider one) takes an entry in `core_ext_fields`
after the flashed build's, parked ones too; past the table's spare entries
the oldest parked ones are dropped, with a note, and a live set that still
doesn't fit is refused (`core_ext_fields`). A set needing more than a
project's sectors (4061) is refused (`extension NEED 4061`).

At boot the loader writes the six layout words into `core_ext_layout` and the
entries into `core_ext_fields`; core's `core_boot_drive` sets the extension up
again under that layout before the boot's project load reads it
(`core_ext_relayout`). The records stay at `__ext_ram`, last in the flashed
build's .bss: the loader grows them in place, up into the +Drive area
(decided 2026-12-09), zeroing the part past the flashed layout's bytes. The
mods' code then starts past the grown RAM, on a 4 KB step, so a set that no
longer fits refuses its last mod in id order (`room`), as any set past the
area does. A parked extension field keeps its RAM until FORGET DATA or a
repack.

### Cold blobs on the +Drive

With core-ar2 0.29 a +Drive mod's cold blob (`"cold": true`; ADAPTING.md,
"Cold blobs") goes where it would go flashed: into `cproject` or `cglobal`,
from the flashed build's used bits up, a byte blob each with a
`core_ext_fields` entry of kind 3. The build keeps cold blobs for the +Drive
when it keeps extension storage, its descriptor's extension record has the
two cold rows (`cproject`, `cglobal`: bits used, generation) and the core
exports `core_ext_cold`; else a cold blob is a `store` refusal (`cproject 1
0` or `cglobal 1 0`), the others loading. A set past a project's part
(500,000 bytes) or a global slot's (32,000) refuses its last mod in id order
that has a cold blob there (`cproject NEED HAVE`, in bits). Cold blobs take
no RAM. A cold blob kept or parked keeps its place; a blob that turns cold,
or stops being cold, moves, as it does flashed. At boot the loader
writes the two cold layout words into `core_ext_cold` (`__xcold1`,
`__xcold2`: the project part's bytes; the generations and a global slot's
bytes), and `core_boot_drive` sets the cold area up again under them
(`core_ext_cold_relayout`) before the boot's project load, after the
extension's.

### Scene, perf, step and sample fields on the +Drive

With core-ar2 0.30 a loaded mod's field of scope `"scene"`, `"perf"`,
`"step"` (or its alias `"steps": true`) or `"sample"` (ADAPTING.md) goes where
it would go flashed: the loader expands it as the linker does (a kit array of 12, a track array of 64,
a project array of 127 or a project blob of 127 times its bytes, cold where
the field is), places it in the extension, and flags its `core_ext_fields`
entry (bit 22 scene, 21 perf, 20 step, 23 sample), so the core moves it with
stock's scene, performance, step and sample-slot operations as it moves a
flashed one. The build keeps them when it keeps extension storage and its
core exports `core_scene_moved` (scenes and perfs), `core_perf_moved`
(perfs), `core_step_moved` (steps) or `core_sample_field` (samples); else
the field is a `store` refusal (`scene-fields 1 0`, `perf-fields`,
`step-fields`, `sample-fields`), the others loading. A core keeps at most 32
scene, perf and step fields each, flashed ones included (`scene-fields NEED
HAVE`). When a loaded mod has a sample field and the flashed build has none,
the loader also places the core's sample identities (`core_sample_ids`, a
2048-byte project blob) and writes its descriptor into `core_sample_field` at
boot. A keyed field parks and comes back like any other; `.store` keeps its
key ([DRIVE-BYTES.md](DRIVE-BYTES.md), "/mods/.store"). On the A4
(drive-loader-a4mk2 0.5, core-a4mk2 0.14) perf and step fields work the same
way; a scene or sample field is refused (`scene-fields 1 0`,
`sample-fields 1 0`): the A4 has no scenes and its core keeps no sample
fields.

### Cold blobs on the +Drive (A4)

On the A4 (drive-loader-a4mk2 0.6, core-a4mk2 0.15) a loaded mod's cold
blob is placed, refused, kept and set up at boot as on the Rytm ("Cold
blobs on the +Drive"), its `core_ext_fields` entry under its x scope's
number. `.store` is then format 8 (format 7 with the cold scopes); a build
without cold storage drops their fields from it. A loader before 0.6 reads
a descriptor with the cold rows as one with no extension storage.

`js/tools/drivestore_vectors.py` writes the runs in
`js/test/drivestore-vectors.json` and, for the A4,
`js/test/drivestore-a4-vectors.json` (placements, notes and `.store`
bytes); each loader's host test replays its file
(tests/test_drive_store_host.py, tests/test_drive_a4_dstore_host.py).

## The build descriptor

A build that will link more mods on the unit (the +Drive mods loader)
needs to know what was flashed. When a mod imports `core_desc`, the
linker writes one block, the build descriptor, into the RAM image after
the tables, and defines `core_desc` as its address. A build without such
a mod is the same as before, byte for byte. `elekloader/desc.py` writes
and reads it; `python -m elekloader.desc dump <built .syx or main OS
image>` prints it.

- **Spare entries.** Each table gets spare zero entries after its zero
  entry, so a loader can merge more entries in at boot: 16, or the
  table's `"spare"` in the declaring mod's `collections`. A `"max"` there
  caps the table's entries in all: the spare ones are only what the
  build's own entries leave of it (none when they reach it), so
  core-ar2's `core_machines` (`"max": 10`) leaves the +Drive mods the
  hidden slots the flashed mods' machines don't take. Where the
  collection gives no `"spare"`, `core_lock_params` gets 32. The storage
  tables the linker fills, `core_store_ids` (16: a layout ID and 15
  ancestors), `core_lock_codes`, `core_lock_ccs` (32 each) and
  `core_field_inits` (32, at most 63 in all) and `core_handles` (32),
  are open to the loader alone (flag bit 3): it adds the +Drive mods'
  fields there, and a mod's own entries for them are refused.
  `core_payloads`, the `.fast` copy table and DSP tables get none.
  `NAME_n` stays the count of entries the build has. The spare entries
  and the block count toward the RAM budget.
- **The site map.** Every byte range of the flashed main OS that is
  taken: each site and copied block with its module, the device's
  protected and kept ranges, the boot copier, the RAM image's copy and
  the lockfile's trailer, and with `F_CLAIMS` each contribution's claims
  with its module, so the loader can refuse a +Drive site or claim that
  overlaps one.
- **Pre-link ranges.** Main OS code and data the OS is done with before
  the boot link runs (the release's `prelink` in its device profile), so
  no +Drive site goes where it would never run. The Analog Rytm MKII
  1.74's come from a Ghidra trace of its boot (main() up to the hook at
  0x401009e0, the reset path, the start task, the RTOS init, the boot
  project load and the static constructors).
- **The +Drive area.** On a device whose profile has `drive_align` (the
  Analog Rytm MKII's and the Analog Four MKII's are 4 KB), the +Drive mods' area is what the flashed
  build leaves of the core's linker area: from the build's RAM end (its
  last `.bss`, the Drive Loader's own included) rounded up to `drive_align`,
  to the top of that area (0x47FFF000 with core-ar2 0.11, 0x47C00000 with core-a4mk2 0.6). A bigger flashed
  build leaves a smaller area; the linker's own RAM limit is the only cap.
- **The stock shadow.** On a device whose profile has `drive_shadow` (the
  Digitone mk1, for TELOS), the descriptor carries the stock bytes of every
  range the flashed build writes (ABI 1.2), and a claim of kind 2 for each
  region a flashed mod claims. TELOS's linker (`dlink.c` built with
  `DL_SITES` and `DL_REGIONS`) then takes mods' sites and regions: a site
  must be stock's on the unit, not over the flashed build's or another
  mod's, and is written when no task is stopped in it; a region may not
  overlap a flashed or earlier mod's and must lie in a free DDR area outside core's linker area, where
  the flashed mods and the +Drive area are; no SRAM area takes one (FORMAT.md, codes 21 to 28). A mod's
  stock part over a flashed site copies the shadow's bytes. Such a loader
  takes no boot-linked sites (above), and the twins skip them on a build
  with the shadow. The twins
  (drive.py, js/src/drive.ts) check the same, leaving the stock hash to the
  unit when they have the descriptor alone.
  A loader that exports `drive_stock_shadow` (the A4's, and the Rytm's from
  drive-loader-ar2 0.8) gets the same shadow
  for its stock parts alone, with flags bit 6 `F_STOCK_SHADOW`: the build
  matches each run of a mod's own code against the whole stock OS, so a
  part can name an address a flashed site wrote, where the running OS no
  longer holds stock's bytes. Its `dlink.c` lays the shadow over each stock
  part it copies (`shadow_over`), and the twins take the build for no TELOS:
  its sites keep the boot-linked sites' checks.
- **Orders.** Each entry's order is kept whole, a signed 32-bit number,
  so a +Drive entry sorts against core-ar2 0.13's screen handlers (at
  -1,000,000 and 1,000,000) as the flashed build's linker sorted them. An
  order must be -2,147,483,648 to 2,147,483,646; the linker's own entries
  (storage, payloads, `.fast` copies) have 2,147,483,647.

Its bytes (ABI 1.4): [DRIVE-BYTES.md](DRIVE-BYTES.md), "The descriptor's bytes".
