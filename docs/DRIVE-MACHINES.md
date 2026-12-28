# Machine slots on the +Drive

A loader whose descriptor has `F_MACHINES` (drive-loader-ar2 0.24) gives
+Drive mods hidden machine slots by count (docs/ADAPTING.md, "Machine slots
and page ids"), so a mod's `"machine_knobs"` and its `__machines`
relocations load from the +Drive unchanged, and its `core_machines` entries
name the slots it was given. The A4 has no machine slots, so its loader
takes none.

- **The slots it may take.** The descriptor names each slot the flashed
  build leaves +Drive mods as a claim of kind 7 (`"<slot> <knobs>"`, hex,
  by the core): the profile's slots for the core's version (core-ar2 0.13 and
  later: 34..52), less those a flashed mod claims by number
  (`machine:<n>`, a `core_machines` entry that names its slot) and those
  the build's lockfile holds or keeps freed (`machines`, `freed_machines`).
  With `F_LAYOUT` a freed one goes to its own mod's machine, and to another
  only when no other slot is left ([DRIVE-CARRY.md](DRIVE-CARRY.md)).
  `<knobs>` is how many knobs from the first have a record in that slot.
- **Form.** Pass 1 reads `"machine_knobs"` as the linker does: a list of at
  most 64 whole numbers 0..16, else `format`. A relocation to `__machines`
  is `abs32` or `abs16` (`abs16` on a build with `F_ABS16`) with an addend
  below the mod's machines (`format`), `__machines` is no mod's symbol
  (`format`), and it is the import of a mod with machines only. The loader
  keeps 64 machines in all over the files it reads (`limit`).
- **Slots.** After the pools' ids, each living mod's machines get their
  slots as store.machines gives a lockfile's, by mod id: a machine keeps its
  slot while the slot has its knobs; a new one takes the slot with the
  fewest knobs that has enough, then the lowest, past the slots held and
  the freed ones; a freed slot waits for its machine until no never-used
  slot fits, then goes out again. A slot the build no longer leaves, or
  that a living mod claims by number (its `resources.names`), is given up,
  and its machine gets another. A mod whose machine gets none is refused
  (`machines`, `N knobs: none free`), and the rounds start again. The
  relocation's value is the machine's slot, not a sum. `core_machines`
  holds 19 entries, flashed and +Drive together: past that the table's last
  adder is refused (`table`), as for any full table.
- **Kept.** The slots and the freed slots (the latest 64) go into
  `/mods/.store` (the header's flags bit 1, after the pool ids, in format 4
  or later: [DRIVE-BYTES.md](DRIVE-BYTES.md), "/mods/.store"). A link that
  never settles keeps the old ones; FORGET DATA keeps them too: a saved
  sound names its machine by slot.
- **A later build.** Given that `.store` (`--drive-store`), a mod now built in
  keeps its slot (DRIVE-CARRY.md); where that does not carry over, the lockfile's
  `drive` gets `machines` (the slots the +Drive holds and keeps freed), and
  store.machines gives new flashed machines other slots until no other is
  left; a +Drive machine whose slot a flashed build then takes moves at the
  next boot, and sounds saved with it load another machine.
