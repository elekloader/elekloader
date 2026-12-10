# store-check (Analog Rytm MKII)

A test for [core-ar2](../../mods/core-ar2)'s mod storage (core 0.3). From
1.1 it is for OS 1.74 only, as core 0.3 is; 1.0, with core 0.2, was for 1.73
and 1.74.
It declares a field in every scope and does nothing until asked:

| field | scope | bits |
|---|---|---|
| `sc_track` | pattern track | 16 |
| `sc_pattern` | pattern | 32 |
| `sc_sound`, `sc_sound_b` | sound | 24 and 32: the 56 bits core 0.3 keeps a sound |
| `sc_kit_a`, `sc_kit_b` | kit | 32 each |
| `sc_global_a`, `sc_global_b` | global slot | 32 and 8 |
| `sc_project_a`, `sc_project_b` | project | 32 and 7 |
| `sc_array` | project, extension | 300 elements of 20 bits (`"count"`), across two sector payloads |
| `sc_blob` | project, extension | 1,000 bytes (`"bytes"`), across sectors |
| `sc_wide` | project, extension | 32, pinned at bit 70,000 (past the descriptor's 16-bit offset) |
| `sc_sound_x` | sound, extension | 32 (`"inline": false`), from 1.5: counted in the kit and pool sound columns |

Selecting STORE CHECK in SETTINGS writes a marker into every field of every
item, through `core_store_set`: the 13 tracks and the pattern of each of the
128 patterns (not the working pattern, which the stock OS rebuilds from the
current one), the sounds of every kit and of the pool, every kit, the four
global slots and the project. Each marker depends on the item and the
field, and is never 0.

From 1.3 a marker depends on the item, the field's width and a constant of
its own, not on the field's descriptor: a build that moves a field
(core-ar2 0.28 moves fields into the extension and converts old items)
expects the markers an older build wrote, so empty columns after such a
flash mean the conversion kept every one.
A bar right of the seven columns (x 56..59, y 0..15) shows that core-ar2
0.28 or later dropped an extension write (`core_ext_dropped` is not 0);
built with an older core it reads 0, and the bar stays off.

Seven columns at the bottom left then count the markers `core_store_get` no
longer reads back, left to right: pattern tracks, patterns, kit sounds, pool
sounds, kits, globals, project. Each grows a pixel per bad marker, up to 16;
globals have only 8 markers (4 slots x 2 fields) and the project 2, so those
two columns are full at 8 and 2 pixels.
From 1.2 the columns are counted in the background, one column every fourth
UI tick (all seven in about 1.4 s), and the screen only shows the last
counts, redrawing the screen only when a count changes or a round of all
seven ends. 1.1 walked every column on every frame and forced a redraw every
eighth tick, which kept the CPU so busy that an OS upgrade sent to a unit
running it could stall.
The screen's y counts from the bottom row (y 0 is the bottom edge). Up to
1.2 the columns, the bar and the square were drawn at y 47..63, which is the
top of the screen, over the stock header; 1.2.1 draws them at y 0..16.
Empty columns after a save, a power cycle, or loading the project back after
a save mean everything survived (loading it back without a save brings back
the slot's saved copy, from before STORE CHECK, as it does for stock edits); full columns after loading another project, or with a
build whose layout can't read this one, mean the data was dropped to zeros
as it should be. A 3x3 square at the right end of the same edge changes each
time all seven columns have been counted (about every 1.4 s) while the mod
runs.

Right of the project events (x 64..124, y 6..16, beside stock's footer;
with core-ar2 0.28 or later, and empty with an older core) it reads the
extension:

| where (x, y) | what |
|---|---|
| 64..123, 7..8 | junk: a bar 2 pixels for each item the core's last scan saw naming no extension record (garbage, or a kit, sound or pattern pasted from another project), up to 30 (`core_ext_junk`) |
| 64..99, 14..16 | the working kit's record handle, 12 bits, most significant left, a 2x3 block a set bit; a block at x 102 when it is junk |
| 64..99, 10..12 | the same for the working pattern; junk block at x 102 |
| 108, 113 at 14..16 | the last load: left block, records loaded; right block, none (no extension, or another project's stamp); both, failed (`core_ext_last`) |
| 108, 10..12 | the last load found a bad sector (`core_ext_bad`) |
| 108..110, 0..2 | (1.5) the working kit's track 1 sound reads its markers in `sc_sound` and `sc_sound_b` (inline) |
| 113..115, 0..2 | (1.5) the same for `sc_sound_x` (its extension record) |
| 118..123, 0..16 | the extension column: a pixel for each array element, blob byte or wide field whose marker reads back wrong, up to 16 |

An item whose handle names no record here (garbage, or a paste that
brought another project's handle) lengthens the junk bar, and the working
kit or pattern shows its junk block, until a write gives it a record of its
own. A project whose extension area holds garbage or another project's
stamp loads with the right dot.

It also counts `ev_project`: right of the columns, a bar two pixels longer
for each project event (it wraps at 16), and beside it a dot when the last
event was a load (none for CREATE NEW), then one dot for each scope that
load dropped: global, track, pattern, project.

It names the live objects and two firmware routines itself (core exports
none), at their 1.74 addresses (`mod.json`'s `os`; 1.0 had 1.73 as its `os`
and 1.74 in `ports`, as hooks-check-ar2 has).

Checked in an emulator and on a unit, on 1.73 and 1.74 (19 Oct 2026; 1.0,
with core 0.2), and 1.1 with core 0.3 in an emulator (20 Oct 2026): see
core-ar2's README. 1.1 adds `sc_sound_b` and needs core 0.3.

```bash
# needs m68k-linux-gnu binutils and gcc (or set ELEKLOADER_CROSS to another prefix)
python -m elekloader.sdk.build mods/core-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build examples/store-check-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.patch --stock Analog-Rytm_MKII_OS1.74.syx \
    --mod mods/core-ar2/out/core-0.3.elemod --mod examples/store-check-ar2/out/store-check-1.3.0.elemod \
    --out rytm-store.syx --version SC01 --lockfile rytm-store.lock.json
```

Keep `rytm-store.lock.json`: a later build made with it reads the projects
this one saved. The same mods built without it get the same layout, so they
read them too. For a build that can't, give it an edited copy of the
lockfile, with another `id` and no `ancestors`.
