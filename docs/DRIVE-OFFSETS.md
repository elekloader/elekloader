# Fields with an offset on the +Drive

A storage field's `"offset"` ([FORMAT.md](FORMAT.md), "Mod storage") is its
first bit in a loaded mod as in a flashed one, so one `mod.json` serves
both. The loader says it places them with its export `drive_offsets`, which
sets the descriptor's `F_OFFSETS` ([DRIVE-BYTES.md](DRIVE-BYTES.md)); its
`mod.json` names the version. For a loader without the flag the key is a
`format` refusal, on the unit and in its twin (`elekloader/drive.py`). The
rest of the allocator is [DRIVE.md](DRIVE.md), "+Drive storage".

- **Where.** `"inline": true`: the item's bits. `"inline": false`, an array
  or a blob: its extension record, a cold blob its cold part. The default:
  the item's bits when the field's bits lie in what the flashed build
  leaves of them, else its record.
- **The others** of an item's scope go around it: the `"inline": true`
  fields from the top down in (mod id, symbol) order, then each default one
  the same way while it lies above the build's bits, else in its record. A
  record's fields take the lowest free bits after the pinned ones.
- **Refused** (`store`, detail `offset BITS 0`; the MODS page shows
  `offset: BITS bits taken`), the mod alone, only for bits that are not
  there: the flashed build's, past the scope's room, across a sector's
  payload in a record (an array longer than one starts a payload), or on a
  field's `"offset"` earlier in the set (mods in id order).
- **Repacked.** A new offset on an item's bits from the low mark up (a
  field holds or held them), or on a record's bits below its low mark
  (likewise: a forgotten field's stay unused), repacks the scope: a new generation, its parked fields dropped. A
  field whose `"offset"` changes moves there, and its data is dropped.

Tests: the "offset" runs of `js/test/drivestore-vectors.json`, the random
sets of `tests/test_drive_store_host.py`, and
`tests/test_drive_link_store.py`.
