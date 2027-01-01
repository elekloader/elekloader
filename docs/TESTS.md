[elekloader docs](README.md) › Tests

# Tests

Each suite runs with plain Python (or Node for the TypeScript engine and the
page) and takes its input files from environment variables. A test whose
input files are not given is skipped, not passed: say which ran. Firmware
files never go in this repository.

The docs have a check of their own, which needs no files and runs on every
pull request:
`python .claude/skills/doc-hygiene/scripts/doc_audit.py --strict --ratchet origin/main`.
It fails on a broken link or section reference, and when a change makes the
docs worse than main has them
([the doc-hygiene skill](../.claude/skills/doc-hygiene/SKILL.md) says what
that means, and each failure prints its fix).

`test_units.py` also runs the `test_sharc*.py` files. With
`ELEKLOADER_DN2_SYX` they check the real stock file too, and with
`ELEKLOADER_CROSS` they build core with its bridge. With `SELACHE`, a clean
checkout of the pinned Selache built with `cargo build --release`,
`test_sharc_kernels.py` packages kernels from C and assembly and checks
that machines-dn2's `dispatch.sharc.json` matches `dispatch.s`. The
toolchain test needs Git, and skips without it.
The same command checks the DN2 machine registry. The
[external C example](https://github.com/simonjohansson/digitone-2-mod-hack)
checks its producer and kernels with `mise run test`.
With `ELEKLOADER_DN2_SYX`, `ELEKLOADER_CROSS` and `ELEKLOADER_CF_CALL` set
to DigiKit's `cf_call` executable, the registry suite also executes the
compiled readers: parameter lookup maps a custom filter to its host type,
LOWPASS 4, identity reads keep saved IDs, and registers and the
stack are preserved. It also boots a build with a paged SHARC synth and
reads its pages and rows through the stock accessors, and one with a full
40-knob synth and a filter with G, whose row must follow the synth's and
leave the stock filters' slot 66 alone; one with two synths and two
filters with G from two mods, whose shared rows take the active track's
machine's labels and defaults; and one with an SDK machine with a render,
whose own type reaches the DSP. With DigiKit
(`ELEKLOADER_DIGIKIT`, a coupled `ELEKLOADER_DIGI_EMUD_COUPLED` and the ready inputs in
`ELEKLOADER_DN2_EMU_READY`), `test_dn2_filter_capture.py` plays stock
LOWPASS 4 and a custom filter side by side in the coupled emulator, with the
filter envelope and an LFO moving the cutoff: the custom voice's captured
cutoff and resonance must equal the stock voice's in every block, and its
input must carry the G that CC 18 set. `test_dn2_machine_memory.py` fills
the 128 KiB machine pool and both L1 stacks with a pattern, plays every track with sweeps,
and checks that stock wrote none of it. `test_dn2_machine_stack.py` runs a
filter that uses 1 KB of stack, and one that overruns its 4 KiB stack and
must be muted while the emulator keeps running. `test_dn2_dsp_peek.py`
reads a stack guard and a known data pattern back through core-dn2's DSP
peek and checks that a peripheral address is refused. The capture, stack
and peek tests build their kernels with Selache, so they need `SELACHE`
too. `test_dn2_dispatch.py` runs machines-dn2's dispatcher, placed as the
linker places it, in DigiKit's SHARC runner with `ELEKLOADER_DIGIKIT` and
`SELACHE`: each kernel's input (an mk2 synth's, an mk2 filter's and an SDK
machine's `struct elek_voice`, its knobs equal to `sdk_alpha_map`'s), the
state zeroed on a machine change, examples/sdk-sine, several synths and
filters side by side, and an overrun that mutes only its machine. Its
knob arithmetic check needs nothing.

The **tests** workflow runs `test_units.py`, `test_link_refusals.py`, the
TypeScript engine's tests (`node --test "js/test/*.test.ts"`) and
`test_web.mjs`, on a site with the latest release's cores and no shop mods,
on every pull request and every push to `main`. `test_web.mjs` runs
`test_units.py` in Pyodide with only the files it copies in: when a unit test
reads a new one, add it to the list there. The suites that need stock files do not run
there, so say in the pull request which of them you ran.

```bash
python tests/test_units.py        # includes SHARC; missing optional inputs are reported as skips
python tests/test_link_refusals.py   # needs nothing: every refusal of the linker, refused and passed
python tests/test_core_ar2_scale.py   # needs a C compiler (cc): core-ar2's dial scale; test_units.py runs it too
python tests/test_core_extio_guard.py   # needs cc on x86-64 Linux: core-ar2's and core-a4mk2's extension when the guard lifts; test_units.py runs it too
python tests/test_core_ar2_sample.py  # needs the unicorn module and m68k-linux-gnu (or ELEKLOADER_CROSS); skipped without them
python tests/test_core_ar2_fx_sends.py   # the same needs: core-ar2 0.27's ev_fx_sends, run on a ColdFire
ELEKLOADER_STOCK=Digitakt_OS1.53.syx ELEKLOADER_MODS=path/to/mods python tests/test_link.py
ELEKLOADER_STOCK=... ELEKLOADER_STOCK_154=Digitakt_OS1.54.syx ELEKLOADER_MODS=... python tests/test_sdk.py   # the example needs the cross compiler
ELEKLOADER_RELEASES=folder/of/stock/files python tests/test_releases.py   # every known release, and its cores
ELEKLOADER_STOCK=... ELEKLOADER_BUNDLE=bundle.elemod ELEKLOADER_CTOOL_SYX=its-build.syx python tests/test_patcher.py
ELEKLOADER_OT_SYX=OCTATRACK_OS1.40C.syx ELEKLOADER_OT_BIN=OCTATRACK_OS1.40C.bin python tests/test_octatrack.py
ELEKLOADER_OT_SYX=... ELEKLOADER_OCTABAM=path/to/octabam python tests/test_octabam.py   # octabam optional
ELEKLOADER_OT_SYX=... ELEKLOADER_OT_EMU=path/to/octabam/out/emu/ot_emu python tests/test_octatrack_boot.py   # the boot gate
ELEKLOADER_DN_SYX=Digitone_and_Digitone_Keys_OS1.43.syx python tests/test_digitone.py
ELEKLOADER_DT2_SYX=Digitakt_II_OS1.17.syx python tests/test_digitakt2.py
ELEKLOADER_AR2_SYX=Analog-Rytm_MKII_OS1.74.syx python tests/test_rytm_mk2.py   # or 1.73
ELEKLOADER_A4_SYX=Analog-Four_MKII_OS1.56.syx python tests/test_analog_four_mk2.py
ELEKLOADER_AR2_SYX=... ELEKLOADER_A4_SYX=... python tests/test_portable.py   # one std1 mod on several devices
ELEKLOADER_AR1_SYX=Analog-Rytm_OS1.74.syx python tests/test_rytm_mk1.py    # the Analog Rytm MKI (1.74 only)
ELEKLOADER_DN2_SYX=Digitone_II_OS1.12.syx ELEKLOADER_DN2_ZIP=Digitone_II_OS1.12_dist.zip python tests/test_digitone2.py
ELEKLOADER_MC_SYX=Model_Cycles_OS1.13.syx ELEKLOADER_MS_SYX=Model_Samples_OS1.13.syx python tests/test_model_cycles.py   # core-mc 0.5 against 0.4, 0.3, 0.2 and 0.1, its exports, ev_boot; core-ms 0.5 against 0.4; the std maps and std-check-mc
python tests/test_models_key_leds.py   # needs the unicorn module and m68k-linux-gnu (or ELEKLOADER_CROSS), skipped without them: core-mc and core-ms 0.5's ev_key_leds on a ColdFire
ELEKLOADER_DN2_SYX=... ELEKLOADER_CROSS=... ELEKLOADER_DIGIKIT=... ELEKLOADER_DIGI_EMUD_COUPLED=... ELEKLOADER_DN2_EMU_READY=... SELACHE=... python tests/test_dn2_filter_capture.py
ELEKLOADER_DN2_SYX=... ELEKLOADER_CROSS=... ELEKLOADER_DIGIKIT=... ELEKLOADER_DIGI_EMUD_COUPLED=... ELEKLOADER_DN2_EMU_READY=... python tests/test_dn2_machine_memory.py
ELEKLOADER_DN2_SYX=... ELEKLOADER_CROSS=... ELEKLOADER_DIGIKIT=... ELEKLOADER_DIGI_EMUD_COUPLED=... ELEKLOADER_DN2_EMU_READY=... SELACHE=... python tests/test_dn2_machine_stack.py
ELEKLOADER_DN2_SYX=... ELEKLOADER_CROSS=... ELEKLOADER_DIGIKIT=... ELEKLOADER_DIGI_EMUD_COUPLED=... ELEKLOADER_DN2_EMU_READY=... SELACHE=... python tests/test_dn2_dsp_peek.py
ELEKLOADER_DIGIKIT=... SELACHE=... python tests/test_dn2_dispatch.py   # the dispatcher, in DigiKit's SHARC runner
ELEKLOADER_CATALOG_DIR=folder/of/catalog/files ELEKLOADER_STOCK=... python tests/test_catalog_link.py   # the catalog against core 3.0
ELEKLOADER_STOCK=... ELEKLOADER_STOCK_154=... ELEKLOADER_OT_SYX=... ELEKLOADER_MODS=... python tests/test_gui.py   # the window, hidden (Tk)
node tests/test_web.mjs build/site   # the web page's engine, in Pyodide (packaging/build_web.py first)
```

Four tests in the Digitone II suite compare with core-dn2 0.1. Give them a
core-dn2 0.1 `.elemod` in `ELEKLOADER_DN2_CORE_01`, and a DN2 DigiHealth
`.elemod` in `ELEKLOADER_DN2_DIGIHEALTH`, with the stock files above:

```bash
ELEKLOADER_DN2_SYX=Digitone_II_OS1.12.syx \
ELEKLOADER_DN2_ZIP=Digitone_II_OS1.12_dist.zip \
ELEKLOADER_DN2_CORE_01=path/to/core-dn2-0.1.elemod \
ELEKLOADER_DN2_DIGIHEALTH=path/to/digihealth.elemod \
python tests/test_digitone2.py
```

They check that 0.2 keeps 0.1's control side, building the same firmware
for mods without SHARC code, DigiHealth included, and that the SHARC
examples pick core 0.2.
All four need the 0.1 core, and the DigiHealth one needs that mod too; a
missing file skips them. The suite builds the current core and examples
with the ColdFire tools. Keep the `.elemod` files out of the repository.

## The shared machine SDK

`test_units.py` runs the SDK's firmware-free suites: `test_sdk_alpha.py`
(the builder: registrations, layouts, refusals; its build checks need
`ELEKLOADER_STOCK_154`, `ELEKLOADER_STOCK_DN1_144`, `ELEKLOADER_DN2_SYX`
and `ELEKLOADER_CROSS`, and the Digitone II's render `SELACHE`), `test_sdk_alpha_render.py` (the sample helpers
and examples/sdk-sine, compiled with the host compiler as Q31 and as float,
and the shared `mods/sdk-alpha/machine.c` with each mk1 adapter) and
`test_sdk_alpha_host.py` (`sdk_alpha_host` on the examples).

The other `test_sdk_alpha_*.py` files boot the machines they define on
each device's emulator: machines, knobs, labels, value texts, hiding, glyphs, LFO
destinations, saving, defaults, sound and MIDI CCs. Device facts (addresses,
navigation, screen geometry) live in `tests/sdk_alpha_devices.py`. Run one
file at a time, as `tests/sdk_alpha_harness.py` says. The Digitakt and
the Digitone mk1 run in digiemu, with its Python:

```bash
ELEKLOADER_DIGIEMU=<digiemu> ELEKLOADER_STOCK_154=<Digitakt_OS1.54.syx> \
ELEKLOADER_STOCK_DN1_144=<Digitone_and_Digitone_Keys_OS1.44.syx> ELEKLOADER_CROSS=m68k-elf- \
uv run --project "$ELEKLOADER_DIGIEMU" python tests/test_sdk_alpha_hiding.py
```

`test_sdk_alpha_midi.py` sends MIDI to digiemu's MIDI input; on the
Digitone mk1 the harness first sets INPUT FROM to MIDI+USB, which the
setup leaves at USB.

The Digitone II runs in DigiKit's ColdFire emulator, and its sound
(`test_sdk_alpha_sound.py`, `test_sdk_alpha_midi.py`, with MIDI through
`midi.usb.in`) in DigiKit's coupled emulator, which runs the
DSP too: `ELEKLOADER_DIGI_EMUD_COUPLED` is a digi-emud built with coupled
audio, `ELEKLOADER_DN2_EMU_READY` its ready inputs, and `SELACHE` assembles
the test machines' SHARC renders. The probes such a render keeps are read
from the DSP's memory.

```bash
ELEKLOADER_DIGIKIT=<digikit> ELEKLOADER_DIGI_EMUD=<digi-emud> \
ELEKLOADER_DIGI_EMUD_COUPLED=<coupled digi-emud> ELEKLOADER_DN2_EMU_READY=<ready inputs> SELACHE=<selache> \
ELEKLOADER_DN2_SYX=<Digitone_II_OS1.12.syx> ELEKLOADER_CROSS=m68k-elf- \
python tests/test_sdk_alpha_sound.py
```

DigiKit builds these inputs in its checkout. The ready inputs need the text of
ADI's ADSP-2156x Hardware Reference in `out/refs/adsp-2156x-hwr/` (DigiKit's
docs/sharc/SOURCES.md; `tools/devtools/refstext.py` extracts it, with
`pdftotext`):

```bash
cd <digikit>
mise run gen:core                                   # the shared core, out/native/shared-core/gen
SHARC_GEN_DIR=$PWD/out/native/shared-core/gen uv run python -m tools.emulator.ready dn2 --syx <Digitone_II_OS1.12.syx> --force
                                                    # ELEKLOADER_DN2_EMU_READY: out/snapshots/dn2-audio-ready-cold-2026-10-20
DIGI_EMU_SYX=<Digitone_II_OS1.12.syx> mise run perf:aot -- dn2
                                                    # the DSP core with the OS's code compiled: out/native/dn2-audio/gen
mise run emu:serve -- --build-only --cf-only        # ELEKLOADER_DIGI_EMUD: out/native/target/nogen/release/digi-emud
SHARC_GEN_DIR=$PWD/out/native/dn2-audio/gen uv run python -m tools.emulator.native_emu --daemon --coupled --build-only
                                                    # ELEKLOADER_DIGI_EMUD_COUPLED: out/native/target/prod/release/digi-emud
```

`perf:aot` (about 4 minutes, then about 6 for the coupled build) compiles
the hot DSP code of the stock OS, which makes the sound tests three to four
times faster than on the shared core alone. A block whose code a mod changed
runs interpreted. When a DigiKit update changes its `CORE_FINGERPRINT`, the
build refuses the core as stale: run `perf:aot` again.

`perf:aot -- dn2` needs [DigiKit PR 377](https://github.com/ElekLabs/digikit/pull/377);
DigiKit's `main` takes only `dt2` until it lands. Until then, run the steps
from that PR's branch:

```bash
cd <digikit>
git fetch https://github.com/simonjohansson/digikit.git aot-gen-dn2
git switch --detach FETCH_HEAD
```

`SDK_WATCH=1` shows the emulated screen, the actions and the result in a
window (`0.25` runs slower, `4` faster). A device whose files are not
given is skipped. The emulator runs check the UI, defaults and sound
through the native output; they do not measure timing or render load on a
unit.

## The refusal fixtures

`tests/test_link_refusals.py` needs no firmware. For every message the linker
and the mod loader can refuse with (`link.py`, and the loader's functions in
`elemod.py`) it holds a fixture that must be refused with that message and one
that must link: the smallest change that makes the first one pass, through
`link.link` whole, so the image check runs on it too. The fixtures run on made-up
releases (an image of nops as long as the real one) of three real profiles, so
the profile's protected and kept ranges, free areas, RAM and fast SRAM are the
ones a build meets.

`test_every_refusal_has_a_fixture` reads the messages out of the sources by
their syntax and fails for a message no row names (and for a row whose message
is gone), so a new refusal arrives with its fixtures. `test_units.py` runs it
too, because that is the file the workflows run. The DSP refusals need the
real payload and keep their fixtures in `tests/test_octatrack.py`; the test
checks their text is still there. Whole builds (format 1) have their own tests
(`test_patcher.py`, `test_octatrack.py`) and are listed in the test, not covered
by it.

When the check that refuses is itself the thing under test (the image check
behind the site checks), the fixture makes the earlier check say nothing, as a
bug in it would, and expects the later one to refuse.

More inputs some suites take:
- `ELEKLOADER_CROSS`: the cross toolchain's prefix, when it is not
  `m68k-linux-gnu-` (Homebrew's is `m68k-elf-`). The suites that build code
  need it on the path: test_sdk, test_releases, test_catalog_link,
  test_octatrack, test_octabam, test_digitakt2, test_core_ar2_sample and
  test_core_ar2_fx_sends (these two also need the unicorn module,
  `pip install unicorn`, and run core-ar2 0.23's sample intake and mute
  and 0.27's `ev_fx_sends` on a ColdFire).
- `ELEKLOADER_DN_SYX` and `ELEKLOADER_DN_SYX_144` (the Digitone's 1.43 and
  1.44 files) for test_sdk's Digitone core and its 1.44 port;
  `ELEKLOADER_CORE_21` (a released `core-2.1.elemod`) for its core 3.0
  checks.
- `ELEKLOADER_DSP_ASM` (octabam's `dsp_asm`) for test_octatrack's and
  test_octabam's DSP code.
- `ELEKLOADER_OT_EMU` (octabam's built `ot_emu`; or `ELEKLOADER_OCTABAM`, a
  checkout that has `out/emu/ot_emu`) for test_octatrack_boot. Without it the
  suite's emulator tests are skipped, and its no-emulator ones run.
- `ELEKLOADER_DN_MODS`, a folder of Digitone mods, for test_gui.
- `ELEKLOADER_DN2_SYX` and `ELEKLOADER_DN2_MODS` for test_gui's Digitone II
  test: a folder with core-dn2 and its mods, and another device's core and
  mods, which must not fit (test_digitone2 builds its own with the cross
  toolchain).
- `ELEKLOADER_MODS` for test_gui: `core-2.1.elemod` and `core-2.1-os1.54.elemod`,
  and, for the two-core test, `core-3.0.elemod` and the newest
  `machine-pages-*.elemod` for 1.53.

The Octatrack's seq-events (mods/seq-events-ot) is also checked in octabam's
ColdFire port, with the Octatrack's own sequencer running: the sites and the
build are in test_octatrack, and `tests/probe_octatrack_seq_events.py` boots
the images in `ot_emu` (build it with `make emu-cf` in an octabam checkout) and
checks that alone it is stock, that each stage does what it says in the
pending step records and in the MIDI out, and that the pattern is put back:

```bash
python tests/probe_octatrack_seq_events.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

`tests/probe_octatrack_dsp_feed.py` runs usb-ot's `ot_dsp_feed` in `ot_emu` with a
block at each offset from a 32-byte buffer: an aligned block is taken, one that is not
16-byte aligned is refused:

```bash
python tests/probe_octatrack_dsp_feed.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

The Octatrack's trig-events (mods/trig-events-ot) is checked the same way:
`tests/probe_octatrack_track_trig.py` (it borrows the seq-events probe's
fixture and driver) runs the images in `ot_emu` with `--watch-pc` on the
machine's trig call, and checks that alone it is stock (the registers and the
stack at every call, the pending records, the frame records, the MIDI out),
that a handler sees every trig, and that a veto stops the machine's call for
that trig and nothing else:

```bash
python tests/probe_octatrack_track_trig.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

The Octatrack's intercepts get the same treatment for `ev_midi_note_key`, the
one that runs in the sequencer tick: `tests/probe_octatrack_note_key.py`
(`tests/fixtures/octatrack-note-key` is its record) checks that alone it is
stock (the registers and the stack at every pass, the MIDI out, the frame
records), that claims is given the MIDI track, and that a record can rewrite a
note, drop it, send it or hand it to stock's KEY correction:

```bash
python tests/probe_octatrack_note_key.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

`tests/probe_octatrack_step_built.py` does the same for `ev_step_built`, the
record the stock builder has staged: that a handler on it leaves the pending
records stock's, is given the arguments and the words the tick later copies out,
and can do what PLOCKS P2's fill, MIDI SCENES' staged row and REC TRIG MUTE do at
the builders (cancel a step, set a lock, move a time, mute a recorder trig,
snapshot a row, key a table by the build), also beside seq-events' own stages and
in a build nested in a build:

```bash
python tests/probe_octatrack_step_built.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

`tests/probe_octatrack_tail_kill.py` does it for trig-events 0.2's `ev_tail_kill`, with
the held-track byte poked so that STOP's tail kill is on: that alone it is stock, that the
handlers are told of each pass with the record and the track, and that a byte a handler
stores in the record reaches the next handler and the DSP's copies:

```bash
python tests/probe_octatrack_tail_kill.py --emulator path/to/octabam --stock OCTATRACK_OS1.40C.syx
```

## The boot gate

`tests/test_octatrack_boot.py` boots a linked Octatrack image in octabam's
emulator (`ot_emu`, built from octabam's `tools/emu`) and checks what the
build can claim only by reading its own bytes: that they are the bytes that
run. It builds `mods/core-ot` and some mods, links them, and boots the image
with `--watch-pc` on `boot` and `--mem-dump` at the stop.

| check | how |
|---|---|
| `.boot` ran once, and the RTOS handoff was reached | the watch's hit count; the stop line says `HANDOFF` |
| the reserve holds the linked RAM image | the dump against the blob the linker appended, byte for byte, except the bytes a test declares mutable (none for the RAM image) |
| `.bss` holds zeros | the same dump, except the bytes core writes itself: its boot record and the meter's counts-per-frame guess |
| the hash `.boot` took is the linker's | `ot_boot_info` against `__run_hash` and the test's own x33 over the dump |
| a wrong copy halts the boot | one byte of the image inverted at its first, middle and last word: the stop is the emulator's `FAULT -- unrecognised spin` inside `core_boot_fatal`, never `HANDOFF`, and the record says `OT_BOOT_FAIL` with the linker's hash and the planted copy's |
| the pages the reserve gave back hold nothing | the dump from the reserve's end to the end of the profile's `ddr`, all zero at the handoff |

The tests that need no emulator (the comparison with planted differences, the
hash against the linker's) always run; the rest are skipped without
`ELEKLOADER_OT_EMU`, and say so. The checks were tried against code made
wrong: with `.boot`'s seed changed the clean boots halt, and with its compare
removed the planted copies run on.

What it cannot see: the caches (the emulator has none, so it says nothing of
`.boot`'s use of the uncached alias for the copy and the read-back), the recorder,
anything after the handoff, and who wrote a byte. The built `ot_emu` of octabam 363861e has no
`--foreign-writes`, which octabam's gate uses to tell a store from stock's code
from a store from a module's; so a write into the given-back pages is seen only
when it is nonzero at the handoff. A mod's own writes to its `.run` after the
handoff are out of sight too: a mod that keeps state there declares it in a
test as mutable.
The TypeScript engine has its own tests, which need no firmware, and a
parity run that compares it with the Python on your own files
([js/README.md](../js/README.md)):

```bash
cd js && node --test "test/*.test.ts"
```
