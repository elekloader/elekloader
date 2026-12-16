# The stage (drive-loader, Analog Rytm MKII)

Where the loader holds a file while it moves it: the boot link and the MODS page's checks. From
0.21 the `/mods` route's reads and uploads go straight to the store's sectors (README, "The /mods
route"); only its `.mv` and `.dir` uploads use the floor.

Top-staging (decided 2026-11-11; docs/DRIVE.md, "The boot link"): the boot reads each file into
the +Drive area itself, pass 1 at its start and pass 2 just under its end. After the link, the
MODS page stages in the area's free tail, from the layout's end (rounded up to 16)
to the area's end, when that is larger than the 64 KB floor, else in the floor
(`dl_stage_tail`). `dl_stage_at` and `dl_stage_len` (route.c) are the only start and size
anything uses. The tail is memory no mod uses on that boot, and nothing is reserved for it: a
set that fills the area leaves the floor.

- **The MODS page.** A file over the stage but within the area is read for its size and CRC
  alone (`dl_read_more`), shows its size, and is saved with the set unchecked
  (`SAVED: BIG FILE CHECKED AT NEXT BOOT`); the boot gives its verdict.
- **Progress.** Stock's per-mille read progress (`0x4008c9d6..0x4008c9e8`) wraps past
  4,294,967 bytes, so the clients count bytes.

Tests: `tests/test_drive_route.py` (the `.status` line, the stage in a guarded arena),
`tests/test_drive_page.py` (`Reader`: a file over the stage),
`tests/test_drive_top_stage.py` (the boot link against its twin), and in the TypeScript
engine `js/test/drive.test.ts` (the `top:` cases).
