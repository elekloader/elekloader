# +Drive mods: the bytes

The byte layouts behind [DRIVE.md](DRIVE.md): the Drive Loader's `/mods/.store`
and the build descriptor. DRIVE.md says what each is for.

## /mods/.store

Format 1 is big-endian, its records 4-aligned (formats 2, 3, 7 and 8 on the A4,
4 to 6 on the Rytm); a file whose magic, format, size or CRC is off reads as
none:

| offset | |
|---|---|
| +0x00 | `DLST`, u16 format, u16 flags (0 before drive-loader-ar2 0.20 and -a4mk2 0.8), u32 size, u32 CRC-32 of the file with this word 0 |
| +0x10 | u32 the flashed layout ID it was written for, u32 the live layout ID |
| +0x18 | u8 next code, u8 ID count, u16 counts: fields, parked fields, codes, freed codes, CCs, freed CCs; u16 0 |
| +0x28 | per scope (sound, kit, global, track, pattern, project): u8 flashed generation, u8 live generation, u16 the bits from the low mark up the build's layout record lists for named fields (0 without one), u32 low mark |
| then | the IDs, u32 each, newest first |
| then | fields (by scope, offset), then parked fields (oldest first): u8 scope, u8 bits, u16 offset, u32 init, u8 and u8 the names' lengths, u16 0, the names, zeros to 4 |
| then | codes (by code), freed codes (oldest first), CCs (by CC), freed CCs: u8 code or CC, u8 and u8 the names' lengths, u8 0, the names, zeros to 4 |

Format 2 (the A4, codes per track kind) is format 1 with: +0x18 the synth
tracks' next code, +0x26 the FX track's and +0x27 the CV track's (format 1's
u16 0); each code and freed code record's last header byte its kind (1 synth,
2 FX, 3 CV); codes by kind, then code.

Format 3 (the A4 with +Drive knob ids, written only when there are any) is
format 2 with, after the CC records: u16 runs, u16 freed runs, u32 the next
knob id, then each run and freed run (oldest first): u32 first id, u16
count, u8 the mod's name length, u8 0, the name, zeros to 4. Not part of the
layout ID.

Format 4 (the Rytm with +Drive knob ids, drive-loader-ar2 0.8; written only
when there are any) is format 1 with the same runs after the CC records. A
loader before 0.8 reads a format 4 file as none: going back to one after a
boot that gave knob ids places +Drive storage afresh.

Format 5 (the Rytm with extension storage, drive-loader-ar2 0.18 and
core-ar2 0.28; written once a field is in an extension scope or an
extension generation moved) is format 4 with: the six extension scopes'
records (`xsound` ... `xproject`, as the six above) after the six scopes',
and field records of 20 bytes: u8 scope (1..12), u8 bits, u8 kind (0 field,
1 array, 2 blob), u8 key (0 none; a keyed field's: 1 scene, 2 perf, 3
sample, 4 step), u32 offset, u32 init, u32 the array's count or the blob's
bytes (0 for a field), u8 and u8 the names' lengths, u16 0, the names. A key
is not part of the layout ID.
The knob runs are always there. The layout ID adds `X` and the six
extension generations once an extension field exists or an extension
generation moved, and an extension field's record in it is 16 bytes (the
scope, bits and kind bytes, u8 0, u32 offset, u32 init, u32 count or bytes).
A loader before 0.18 reads a format 5 file as none.
An array (a keyed field too) may have an init, a blob none; a loader before
drive-loader-ar2 0.27 or drive-loader-a4mk2 0.14 reads a file with such an
array as none.

Format 6 (the Rytm with cold blobs, core-ar2 0.29; written while the
flashed build keeps cold blobs) is format 5 with the two cold scopes'
records (`cproject`, `cglobal`) after the extension scopes'. Their field
records have scope 14 or 15, kind 3, bits 8 and an offset on a byte, in bits
from the start of the scope's part of the cold area. The layout ID adds `C`
and the two cold generations once a cold blob exists or a cold generation
moved, a cold blob's record in it in the 16-byte form. A loader that reads
format 5 but not 6 reads a format 6 file as none.

Format 7 (the A4 with extension storage, drive-loader-a4mk2 0.5 and
core-a4mk2 0.14; written when format 5 would be) is format 3 with format 5's
extension scope records and 20-byte field records, keys included; the knob
runs are always there. The layout ID is format 5's. A loader before 0.5
reads a format 7 file as none.

Format 8 (the A4 with cold blobs, drive-loader-a4mk2 0.6 and core-a4mk2
0.15) is format 7 with format 6's cold scope records and layout ID. A
loader before 0.6 reads a format 8 file as none.

Flags bit 0 (drive-loader-ar2 0.20, drive-loader-a4mk2 0.8; set only when the +Drive mods hold ids
from id pools, in a format with the knob runs: 3, 4 or later) adds, after the knob runs: u16 ids, u16
freed ids, then each id (by pool, then id) and each freed id (freed longest ago first): u16 id, u16 the
mod's index of it, u8 the pool name's length, u8 the mod id's length, u16 0, the two names, zeros to 4.
Not part of the layout ID. A flag set in format 1 or 2, or any other bit, reads as none; so does a file
with bit 0 to a loader before those versions (it reads the section as bytes past the end).

Flags bit 1 (drive-loader-ar2 0.24; set only when the +Drive mods hold or keep freed machine slots, in
format 4 or later) adds, after the pool ids (or the knob runs, without bit 0): u16 machines, u16 freed
machines, then each machine (by slot) and each freed one (the latest 64): u8 slot, u8 the mod's index
of it, u8 the knobs it asked for, u8 the mod id's length, the mod id, zeros to 4. Not part of the layout
ID. A loader before 0.24, and the A4's, read a file with bit 1 as none.

## The descriptor's bytes

The build descriptor (DRIVE.md, "The build descriptor"), ABI 1.4 (1.5 with the layout record), is big-endian, its records 4-byte aligned, and its
names offsets into its string pool (UTF-8, NUL-terminated):

| offset | field |
|---|---|
| +0x00 | `'ELKD'`, u16 ABI major, u16 minor, u32 size, u32 CRC-32 of the block with this word zeroed |
| +0x10 | u16 data family, u16 data device id, u32 OS release: the data container's (0 where the profile does not know them) |
| +0x18 | u32 string pool offset, u32 its size |
| +0x20 | u16 counts: modules, exports, tables, claims |
| +0x28 | u32 offsets: modules, exports, tables, claims, key arrays, area record, storage record |
| +0x44 | u32 the device key, u32 the OS version (names) |
| +0x4c | ABI 1.2: u32 offset of the site map, u16 its count, u16 the pre-link count, u32 offset of the pre-link ranges |
| +0x58 | u32 the shadow's offset, u32 its range count (ABI 1.2; 0 without one) |
| +0x60 | ABI 1.3: u32 flags, bit 0 `F_STAGE_TOP`: the loader reads each file into the +Drive area itself at boot (a module's export `drive_stage_top`, nonzero); bit 1 `F_PAYLOAD_SKIP`: it stages each file without its `.payload`'s hex ("Payloads on the +Drive"; the export `drive_payload_skip`); bit 2 `F_ABS16`: its boot linker takes `abs16` relocations (the export `drive_abs16`); bit 3 `F_STD_MAP`: it maps std1 subscriptions through the core's `std` map, which the claims of kind 3 carry (the export `drive_std_map`); bit 4 `F_COLLECTIONS`: +Drive mods may declare tables ("+Drive collections"; the export `drive_collections`); bit 5 `F_CLAIMS`: its boot linker takes contributions' `claims`, and the site map lists the flashed ones ("Claims"; the export `drive_claims`); bit 6 `F_STOCK_SHADOW`: the descriptor carries the shadow for the loader's stock parts alone, not as TELOS's (the export `drive_stock_shadow`; "The stock shadow" above); bit 7 `F_KNOBS`: +Drive mods get knob ids, and the claims of kind 4 carry the flashed ones ("Knob ids on the +Drive"; the export `drive_knobs`); bit 8 `F_OFFSETS`: its boot allocator places a storage field's `"offset"` ("+Drive storage"; the export `drive_offsets`); bit 9 `F_POOLS`: it gives loaded mods ids from id pools ([DRIVE-POOLS.md](DRIVE-POOLS.md); the export `drive_id_pools`; claims of kinds 5 and 6); bit 10 `F_MACHINES`: it gives loaded mods hidden machine slots ([DRIVE-MACHINES.md](DRIVE-MACHINES.md); the export `drive_machines`; claims of kind 7); bit 11 `F_LAYOUT`: loaded mods take the places the lockfile keeps for them ([DRIVE-CARRY.md](DRIVE-CARRY.md); the export `drive_layout`; the layout record) |
| +0x64 | ABI 1.4: u32 offset of the extension record (0 for a core without extension storage) |
| +0x68 | ABI 1.5, only with `F_LAYOUT` (else the header ends at +0x68): u32 offset of the layout record |

| record | bytes | fields |
|---|---|---|
| module | 16 | name, version, u8 kind (0 core, 1 flashed mod, 2 a mod that imports `core_desc`), u8 flags (bit 0: has sites), u16 index, u16 first export, u16 export count. Index 0 is the core, then the mods by id |
| export | 8 | name, u32 address. Grouped by module in module order, by name within a module. A module's `storage_requests` are exports too, each `?mod:sym` with address 0 (no mod's export can have that name): the Drive Loader places a +Drive mod's `"on_request"` field they name (DRIVE.md, "+Drive storage") |
| table | 24 | name, u32 address, u16 entry size, u16 count, u16 capacity (count + spare), u16 flags (bit 0: more entries may be added; bit 1: a render table, the collection's `"render": true`; bit 2: a DSP table; bit 3: the loader may add entries of its own, a mod's may not), u32 offset of its keys, u32 offset of its orders (0 in ABI 1.0) |
| keys | 4 an entry | `order << 16 \| module index`, in table order, the order held to 0..65,534 (the linker's own entries 65,535) for an ABI 1.0 reader |
| claim | 8 | u16 kind (1: a resource name; 2: a region, `"<lo> <hi> <name>"` in hex; 3, with `F_STD_MAP`: the core's `std` map, `"<event> <table>"`, one a standard event, by the core, in event order; 4, with `F_KNOBS`: the knob ids a module's entries take, `"<first> <last>"` in hex; 5, with `F_POOLS`: an id pool a module declares, `"<name> <first> <last>"` in hex; 6, with `F_POOLS`: ids a module holds in a pool, the same form, one per run; 7, with `F_MACHINES`: a hidden machine slot +Drive mods may take and the knobs it has records for, `"<slot> <knobs>"` in hex, by the core, by slot), u16 module index, u32 the name |
| area | 20 | the flashed build's RAM end, the +Drive area's start and end, the staging buffer's address and size (the exports `drive_staging` and `drive_staging_size`, else 0) |
| storage | 12 + 16 a scope | u32 address and u32 length of the lockfile's trailer in the main OS image (for the host: nothing on the unit reads it), u16 scope count, u16 0; per scope: name, u32 room in bits, u32 bits used, u32 generation |
| shadow | 8 + bytes a range | u32 address, u32 length, the stock bytes padded to 4; by address, before the string pool (ABI 1.2, where the profile asks; a block without one is ABI 1.1) |
| orders | 4 an entry | s32: each entry's order, in table order; after the storage record (ABI 1.1). An ABI 1.0 block has none, and its keys' orders stand |
| site map | 12 a range | u32 start, u32 end (exclusive), u16 kind (1 site, 2 copied block, 3 the device's protected or kept range, 4 boot copier, 5 the RAM image's copy, 6 lockfile trailer, 7 a contribution's claim, with `F_CLAIMS`), u16 module index (0xFFFF: none); sorted by start, end, kind, module, and ranges may overlap; after the orders (ABI 1.2) |
| pre-link | 12 a range | u32 start, u32 end, u16 kind (1 code, 2 data), u16 0; after the site map (ABI 1.2) |
| extension | 16 + 16 a scope | ABI 1.4 (core-ar2 0.28): u32 the extension's RAM (`__ext_ram`, last in the flashed build's .bss), u32 the bytes the flashed layout takes there (0 with no extension field), u32 a project's sectors (4061), u16 scope count, u16 0; per extension scope (`xsound` ... `xproject`): name, u32 0, u32 bits used, u32 generation; with a core that keeps cold blobs (core-ar2 0.29, core-a4mk2 0.15), two more rows, `cproject` and `cglobal`, bits used in a project's and a global slot's part. After the pre-link ranges. The Drive Loader grows the RAM from there up into the +Drive area for its mods' extension fields |
| layout | 8 + its parts | ABI 1.5: u16 counts: fields, freed codes, freed pool ids, freed machine slots; then each part, in the lockfile's order (the last of a name is the newest). After the extension |
| its field | 24 | u8 scope (1..12, 14, 15), u8 bits, u8 kind (0 field, 1 array, 2 blob, 3 cold blob), u8 flags (bit 0: freed), u32 first bit, u32 init, u32 count or bytes, u32 mod, u32 symbol (names, both empty for bits the +Drive gave out to a field since forgotten); the live fields, then the freed |
| its code | 12 | u8 code, u8 kind (1 synth, 2 FX, 3 CV, 0 where codes have none), u16 0, u32 mod, u32 symbol |
| its pool id | 12 | u16 id, u16 the mod's index of it, u32 pool, u32 mod |
| its machine slot | 8 | u8 slot, u8 the mod's index of it, u8 the knobs it has records for, u8 0, u32 mod |

A loader accepts any minor of its major; a minor adds fields in reserved
space or records at the end, a major changes a record.
