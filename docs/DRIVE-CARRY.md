# Mod data between built in and loaded

A mod's storage keeps its places, and so its saved data, when the mod moves
between the flashed build and the +Drive. It takes a build whose loader
exports `drive_layout` (drive-loader-ar2 0.26, drive-loader-a4mk2 0.13) and
the build's lockfile. The rest of the allocator is [DRIVE.md](DRIVE.md),
"+Drive storage"; the bytes are in [DRIVE-BYTES.md](DRIVE-BYTES.md).

## Places the flashed build keeps

The lockfile keeps the place of every field a build dropped (`freed`:
[FORMAT.md](FORMAT.md), "Mod storage"). With `F_LAYOUT` the build
descriptor lists them for the boot allocator: the layout record has the
lockfile's fields, live and freed, and its freed lock codes, pool ids and
machine slots. A lockfile with more than 1,024 fields or freed codes gives
no record, with a note, and the loader places as without one.

- **Back home.** A loaded mod's field takes the place kept for it when the
  mod id, symbol, scope, width, init, count or bytes, and cold or not, are
  the same, and its `"inline"` and `"offset"` allow the place; of several,
  the newest. A place `.store` already has for the field, live or parked,
  comes first. The field takes no new room and is not in `.store`.
- **Around them.** An item scope's other fields go around the listed
  places, from the room's top down, so the bits between and below them are
  free too. An extension or a cold scope's go above its used bits.
- **Codes, ids, slots.** A field back home takes the lock code kept for
  it; the mod's pool ids and machine slots come back by its id and index.
  New ones avoid what the build keeps for other mods until nothing else is
  left.
- **Layout ID.** Fields and codes on kept places are the flashed layout's
  own, so a set with only such fields runs under the flashed ID.
- **Repack.** `.store` keeps, per item scope, how many bits above its low
  mark the build listed for named fields. A build that lists more there,
  other than for fields `.store` holds, may have given out bits the +Drive
  used: the scope repacks.
- **First extension or cold field.** A build's first one puts all its
  extension (or both cold) scopes at generation 1. Where the build has no
  field in a scope, the loader (drive-loader-ar2 0.28, drive-loader-a4mk2
  0.15) keeps the scope at its own generation, with its data; where it has
  one, the scope repacks if the loader had given out bits there.
- **Sounds and kits** of a layout the loader knows keep the flashed fields'
  bits, and freed ones', while the flashed layout is the same or an
  ancestor and no build repacked the scope (the loaders' PROJECTS.md, "The files").

## A build given the unit's .store

`elekloader.patch --drive-store .store` (with `--drive-units .units` where
the loader splits them) hands the whole state to the linker
(`patch.read_drive_state`, `build(drive=...)`; `readDriveState` and `build`
in `js/src/patch.ts`). `drive_store.carry` puts it into the lockfile
before anything is placed:

- each field `.store` holds is a freed field of the lockfile's at the
  loader's place, so a mod now built in takes it back with its values;
- bits given out for a field since forgotten are freed fields with no name,
  which nothing takes until the scope is repacked;
- the +Drive's lock codes, pool ids and machine slots are freed ones of
  their mods', except where a flashed mod holds the number;
- the live layout ID, the flashed one `.store` was written under, the
  lockfile's next 7 and the last live ones are ancestors, 15 at most, so
  projects saved with the mod loaded read as they are. A note names the
  lockfile's IDs that drop off. After a repack the loader converts a sound
  or kit saved under an older build only while that build's ID, and that of
  each layout a build since took over, is in the list: about four builds
  back when each took over a repack. Older ones, not saved since, load
  their mod data at defaults;
- each scope has the loader's generation. The loader's repacks move no
  flashed field, so a scope it repacked carries over like the others: what
  was saved since its last repack reads. The build's loader (drive-loader-ar2
  0.28, drive-loader-a4mk2 0.15) knows by the ancestors that the generation
  is its own and repacks nothing; an older one repacks the scope again.

The lockfile is then format 5 when an extension or a cold scope is still at
generation 0, the loader's for a build with no such field or with its first
one in another scope.

It is all or nothing. The build says so in a note, and takes only the
codes, ids and slots to keep off (DRIVE.md, "A later build"), when:

- there is no lockfile, or `.store` was written under a layout the lockfile
  doesn't know;
- the build repacked a scope since;
- the build gave a field bits, or room past its low mark, that the loader
  had given out;
- the build's own loader has no `drive_layout`.

## In the app and on the web page

Both ask only on a device with a Drive Loader (`gui.has_drive`), when the
build has a storage field that the profile's lockfile has no live field
for: a mod new in the build, or a new field of one already in it, whose bits
the loader may have given out. The lockfile is the profile's own, so the
profile (and on the page, the browser) must be the one that built the
firmware on the unit; without a lockfile they say that nothing carries over.

- **The app** takes the file: **Choose the unit's .store...** under the
  check. A `.units` beside it, with the same name, is read with it. The
  file is the TELOS view's **Save mod data (.store)** (one file, the
  `.units` merged in) or `elekloader mods get .store`.
- **The web page** reads `.store` and `.units` from the unit over TELOS
  (READ, so drive-loader-ar2 0.21 or drive-loader-a4mk2 0.9), or takes the
  file ([WEB.md](WEB.md), "Mod data from the +Drive").

The live check links with the lockfile and the `.store`, so it says before
the build whether the data carries over, and why not (`link.link`'s
`drive_carry`, also in the build's manifest). A `.store` serves one build:
the lockfile that build gives holds its places.

`elekloader.patch` warns after a build with a Drive Loader that gains a
field its lockfile had no live one for and got no `--drive-store`.

## After a build without the .store

The loader then repacks a scope whose bits the build took, at the next boot,
and what loaded mods saved in it reads as empty. What the emulator showed:

- a project not saved since reads again after a build given the `.store`
  from before that boot and the lockfile from before that build, or after
  flashing the old build;
- a project saved on that build stays empty in both;
- a `.store` read after that boot brings nothing back.

## Tests

`tests/test_drive_carry.py` (the allocator, with random switches),
`tests/test_drive_carry_boot.py` (whole builds and the C boot linkers of
both devices), `js/test/drivecarry.test.ts` (the port, against
`js/tools/drivecarry_vectors.py`), `tests/test_drive_handover.py` (the app
and the page's calls), `tests/test_telos_view.mjs` (the page, against a
mocked unit).
