# drive-loader-ar2: the store

The loader's files live in a store of its own in raw eMMC sectors, not on the +Drive's sample
file system (ekFS), so the +Drive stays the samples': `store.c`, layout in `fs.h`,
drive-loader-a4mk2's store on the Rytm's block driver. Stock's code never addresses these
sectors (KB emmc-map):

| bytes (sectors) | what |
|---|---|
| `00600000..00608000` | kept clear: a refused sound upload overruns into it |
| `00608000` (`0x3040`) + 320 sectors | directory copy A: a header sector, then the entries (144 bytes each, up to 1,024) |
| `00630000` (`0x3180`) + 320 sectors | directory copy B |
| `00658000` (`0x32c0`) | a scratch sector no file gets: a route entry with no file of its own points here |
| `00659000` (`0x32c8`) .. `0a23e000` (`0x511f0`) | files, each one run of sectors from a 4 KB boundary (about 156 MiB) |
| `0a23e000..0f400000` | core-ar2's cold blob areas |

- **Two copies.** A change writes the whole directory into the copy that isn't the newest, its
  entries first and its header (generation, CRC of the entries, its own CRC) last. A power cut
  mid-write leaves that copy invalid and the other stands; a torn newer copy falls back to the
  older one. A read that fails (not a copy that doesn't check) leaves the store unread, so no
  write goes over a directory that is there.
- **Write, then name.** A file is written into sectors no entry holds and becomes the file only when
  the directory names it, replacing an older one of that name. A failed or cut write loses only
  itself. The route's uploads write into a reserved run and commit it (`ds_reserve`, `ds_commit`);
  the boot's `.tmp` and rename steps stay, and still work.
- **No header on the files.** ekFS needed 16 zero bytes in front of each file, because stock's
  SAMPLES browser lists every ekFS folder and LOAD TO PROJECT of a raw `.elemod` hangs 1.74.
  SAMPLES never sees the store, so the files are the data alone.
- **Not on the +Drive.** FORMAT +DRIVE and Transfer leave the store alone; TELOS's FORMAT
  empties `/mods` ([TELOS.md](TELOS.md)). A card with no store (new, or never used by the loader) reads as an
  empty one; the first change writes it.
- **Sector I/O** is the block driver core-ar2's extension uses (`0x40092436` read, `0x40092606`
  write), one sector a call through the store's own aligned buffer; the driver takes the card's
  mutex and waits on its interrupt, so the store runs from tasks only.

The calls keep the ekFS calls' names and meaning (`dl_fs_open`, `read`, `seek`, `write`, `close`,
`delete`, `rename`, `mkdir`, `rmdir`, `file_size`, `dl_list_dir`), so the route, the linker, the
page and TELOS keep their logic. `dl_list_dir`'s count leaves out `.` and `..`.

## Moving off ekFS

The first boot of 0.21 (`migrate.c`, from `dl_boot`, before the [NO] key check and the crash guard,
since both read `.armed` and `.store` in the store) finds a 0.20 or older loader's ekFS `/mods` and
moves it:

1. **Copy.** Every file that starts with the loader's 16 zero bytes is copied into the store at
   the same path, without them, and read back: same size, same CRC-32. Folders are made as found.
   All copies and the marker `/mods/.moved` go in as one batch: the directory names them in a
   single write at the end.
2. **Or nothing.** A copy, check or store write that fails drops the batch: the store is as it was,
   ekFS `/mods` is untouched, and the next boot tries again. `.status` names the file
   (`moved from ekFS: failed at ...`).
3. **Delete.** Then ekFS `/mods` is deleted, files first, each folder once empty. A file that isn't
   the loader's (no 16 zero bytes) is neither copied nor deleted, so it and its folders stay. While
   anything is left, each boot tries the deletes again (`.moved` says the copies are in, so nothing
   is copied over the store's newer files). Once ekFS `/mods` is gone, `.moved` goes too.

`.status`'s `room:` line gives the store's largest free run, its free room and its generation (the
A4 loader's line, which `elekloader mods room` reads), and `moved from ekFS:` the move's result.

## The route on the store

A file below `/mods` (and `.store`, `.units`) is an eMMC entry (kind 2) over its own run, with no
RAM stage, as on the A4 (README, "The /mods route", for the rest).
Stock's kind-2 reader and writer (`0x40032034`) take `+0x0c` as an absolute byte address on the
card and bound nothing, so the route only ever gives them the store's own sectors: a file's run,
a run it reserved, or the store's scratch sector (above).

- **Reads** stream from the run, at any size; a pointer's `+0x1c` points the copy at its library
  entry's run.
- **Uploads** go straight to sectors. `+0x1c` sees the payload size (stock puts the header's size
  in the entry's copy first) and refuses one larger than the largest free run (`No room in the
  store`, see `.status`'s `room:`); `+0x3c`, which stock calls on the same copy just before it makes the writer, reserves
  the run (`ds_reserve`) and writes its address into the copy's `+0x0c`; `+0x6c` checks the
  header against the reservation; `+0x4c`, after the writer reported every byte and the CRC
  passed, makes the file's missing folders (`make_parent`) and the run the file (`ds_commit`). A
  failed upload never reaches `+0x4c`, and a reservation is only in memory. Every std::function
  slot holds its own copy of the closure, so the upload in flight is the route's own record
  (`up`), tagged with its resolution's serial: `+0x3c` reserves only for the same resolution.
  `+0x4c` can't refuse, so the clients read `.status`'s `last:` line after each upload.
- **Uploads in more than one chunk.** The writer has the A4's bound bug: it takes at most the
  larger of the bytes it still has to write and the bytes it still has to accept, so the last
  chunk swallows the container's footer and WriteClose refuses the upload. The site `0x4003204e`
  (2 bytes, `bls.b` to `bra.b`, the A4's `0x4001da16`) makes the bound always the bytes still to
  accept; a write that fits what is left is unchanged, so stock's other writers behave as before.
  The linker checks the stock bytes at build time.
- **A new name** resolves to the scratch sector with size 0 and no Clear permission; a Clear of a
  file trims or zeroes at most its own first sector, then deletes it.
- **Permissions** are read, write and clear only: Copy and Swap would make writers without a
  reservation.
- `+0x1c` also refuses with "busy" while a loader part holds the stage (`dl_staging_take`).
