# Id pools on the +Drive

A loader whose descriptor has `F_POOLS` (drive-loader-ar2 0.20 and
drive-loader-a4mk2 0.8) gives +Drive mods ids from id pools
(docs/ADAPTING.md, "Id pools"), so a mod's `"pool_ids"` and its
`__pool_<name>` relocations load from the +Drive unchanged, and so does a
mod's `"id_pools"`. The +Drive's ids come from the ids the flashed build
left free in the pool; `/mods/.store` keeps them across boots, and a build
given that `.store` keeps them free ([DRIVE.md](DRIVE.md), "+Drive storage", "A later build").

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
  is gone are freed. With `F_LAYOUT` a mod's id kept by the build's
  lockfile comes back too ([DRIVE-CARRY.md](DRIVE-CARRY.md)). A link that never settles keeps the old ones; FORGET
  DATA keeps them too.
