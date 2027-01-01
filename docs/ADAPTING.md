# How to adapt your mod to elekloader

This guide is for people and for coding agents. Every step has a command
and the output that means it worked; the last sections map every refusal to
its fix and give a definition of done. The format itself is
[FORMAT.md](FORMAT.md); the Digitakt mk1 addresses below are OS 1.53's, the
Digitone mk1's 1.43's. Building for another OS version (1.54, 1.44) is 3.10.

## 0. Pick a path

| you have | do | result |
|---|---|---|
| code that should run next to other mods | **Path B**: a linkable mod (format 2), built with the SDK | combines with any other mod that does not conflict |
| a byte or two to change (a constant, a limit) | **Path B** with `bytes` sites and no sources | the same; no compiler needed |
| a custom firmware you already build as one piece (one `.syx`) | **Path A**: a whole-build mod (format 1), made with `mkmod` | quick, but it cannot be combined with anything |
| an octabam module (Octatrack) | `elekloader.sdk.octabam` converts it to Path B (section 4b) | a linkable mod, checked against octabam's own account of its bytes |

Path B is the one to aim for. Path A is a stopgap for an existing
monolithic build; section 4 says how to go from A to B.

## 1. What you need

- Python 3.9 or newer, and this repository (no dependencies).
- The stock OS file for the device and release you target, exactly as the
  manufacturer publishes it. elekloader knows it by hash: the README lists
  the supported releases, [INSTALL.md](INSTALL.md#the-stock-os-file) where
  to get each file, and `devices/` holds their profiles.
- For code (Path B with sources): the device's cross toolchain, from its
  profile's `toolchain`. For the Digitakt mk1 that is m68k binutils and
  gcc: on Debian or Ubuntu, `apt install binutils-m68k-linux-gnu
  gcc-m68k-linux-gnu`; on Windows, inside WSL; on a Mac, with Homebrew,
  `brew install m68k-elf-binutils m68k-elf-gcc`, then
  `export ELEKLOADER_CROSS=m68k-elf-`. Set `ELEKLOADER_CROSS` whenever
  your tools have another prefix. The profiles' C flags pin `-std=gnu17`,
  so a gcc that defaults to C23 (15 and later) compiles the same code; a
  mod's own `cflags` may name another standard after it.
  The SDK also adds `-fno-fold-mem-offsets` (GCC 14 and later) and
  `-fno-late-combine-instructions` (GCC 15 and later), each when the
  compiler takes it: both passes can miscompile m68k code (#448; GCC
  PR 123853). GCC 13 has neither pass and builds as before.
- For linkable mods: the **core** mod for your device (`core-*.elemod`).
  It owns the shared hook sites, copies every mod's code into RAM at boot,
  and turns the shared sites into events your mod subscribes to. Every
  format-2 mod set needs exactly one core. `mods/core/core.s` is its one
  source (with `settings.s`, `render.s` and `fast.s` where the device
  uses them); `mods/core` builds it for the Digitakt mk1
  (`python -m elekloader.sdk.build mods/core --stock Digitakt_OS1.53.syx`),
  `mods/core-dn1` for the Digitone mk1, `mods/core-dt2` for the
  Digitakt II, `mods/core-dn2` for the Digitone II (experimental) and
  `mods/core-ar2` for the Analog Rytm MKII. The
  Octatrack's core, `mods/core-ot`, has a hook bus of its own from 0.2, with the Octatrack's events ("The hook bus on the
  Octatrack" below).
- For a SHARC mod on the Digitone II: its compiled code, or the tools the
  sine example uses to make it ("SHARC mods (core-dn2 0.2, Digitone II)"
  below).

## 2. The rules

The loader checks all of these before it builds anything; each rule says
what you see when it is broken (section 5 has the fixes).

1. **Only the main OS changes**, and on the Digitone II 1.12 the DSP's
   section 7 for a SHARC mod ("SHARC mods" below). The bootloader and the
   other sections stay stock, so the stock OS file always recovers the
   device.
   Some main OS bytes stay stock too: the Octatrack's copy of its
   bootloader, and 16 zero bytes after a table that its stock DELAY reads
   (docs/DEVICES.md, `protected` and `keep`). *"protected on the ..."*,
   *"stays stock on the ..."*.
2. **Ship no firmware bytes.** Call firmware routines by address; do not
   copy stock code into your sources. When your bytes do repeat stock bytes
   (the instruction a hook displaced, say), runs of 8 bytes or more are
   stored as references and filled in from the user's own file.
3. **Patch whole instructions.** A code site covers whole stock
   instructions, and so do its new bytes: typically a 6-byte `jsr`/`jmp`
   over one or more instructions, and the routine it calls does their work
   itself. *"ends mid-instruction"*, *"sweeps land on the start"*.
4. **Do not patch the shared sites: subscribe.** On the Digitakt mk1 the
   core mod owns the sites in the table below. Subscribe to their events
   instead of hooking them. *"... overlap"*.
5. **One owner per byte.** No two mods may patch overlapping bytes, or bytes
   another mod's table entries claim. *"... overlap"*.
6. **Let the linker place you.** Your code and data go in sections; never
   hard-code the address of your own code or data. Budgets are shared by
   every mod: on the Digitakt mk1, 128 KB of RAM (`.run` + `.bss`), or
   256 KB with core 4.0, and 2304 bytes of fast SRAM (`.fast`); on the
   Digitone mk1 128 KB, or 1.25 MB with core-dn1 4.0 ("The mods' RAM"
   below); on the Analog Rytm MKII 128 KB, and no fast SRAM, so a mod with
   `.fast` code is refused there (*"has .fast code, which needs the mod that
   declares a .fast copy table"*). *"the mods need RAM
   to ..."*.
7. **Only relocatable references.** The linker relocates 32-bit absolute and
   32/16-bit PC-relative references. Use the device's compiler flags (the
   SDK does) and 32-bit addressing for your own symbols. Firmware addresses
   are plain numbers and need no relocation. *"relocation type N"*.
8. **One namespace.** Every global symbol a mod defines is an export, seen
   by every mod: prefix yours with your mod's id (`hello_draw`), and make
   internals `static`. `"exports": ["hello_draw"]` in mod.json exports only
   the names listed; a hidden global (`-fvisibility=hidden`,
   `__attribute__((visibility("hidden")))`, `.hidden`) is never exported.
   *"both export ..."*.
9. **Claim what you use.** List named resources in `resources.names`: SysEx
   device ids (`sysex:0x7d`), SETTINGS rows (`settings:MY ROW`), +Drive
   paths (`drive:/cfw/mine.bin`), key combinations (`ui:SRC page:hold YES`).
   Memory you use outside the linker's areas goes in `resources.regions`.
   *"both claim ..."*.
10. **Inside another mod's copied block, be absolute.** FAST AUDIO copies the
    render block 0x400716c0-0x4007629a to SRAM at run time. A site of yours
    in that block runs from the copy too, so it may not be PC-relative and
    may not touch the bytes the copy's fix-ups rewrite. *"PC-relative,
    inside ... copied block"*.
11. **Say what you need.** `requires` names the mods yours depends on (always
    `core` for format 2); `conflicts` names the ones it cannot live with.
    *"X requires Y"*. `resources.core` names the core you built for: the
    file keeps building as newer cores come
    ([CORES.md](CORES.md), "A mod and newer cores").
12. **One file, one release.** A mod targets one stock release by hash.
    Porting to another OS version means finding every address again.

### The hook bus (core's events): the Digitakt mk1, the Digitone mk1, the Digitakt II, the Digitone II, the Analog Rytm MKII and the Analog Four MKII

Handlers are C functions (arguments on the stack; d0-d1/a0-a1 free,
everything else kept; the result in d0). `order` sorts handlers of one
event (lower first; the shipped mods use 10-90).

| event | when | C prototype | notes |
|---|---|---|---|
| `ev_tick` | 30 times a second, UI task | `void f(void *ctrl)` | set `*((unsigned char *)ctrl + 0x20) = 1` to redraw |
| `ev_draw` | after each frame is drawn | `void f(void *bmp, void *ctrl)` | draw over the frame; y = 0 is the bottom row |
| `ev_key` | each key event | `int f(void *brain, void *ev)` | return nonzero to take it: nothing later sees it. `ev+12` key id, `ev+16` flags (1 pressed, 8 repeat, 2 FUNC held; measured on the Digitone mk1: 8 comes once, about 0.4 s into a key held on its own, 4 marks a double press, 0x10 a release) |
| `ev_enc` | each encoder turn | `int f(void *brain, void *ev)` | `ev+12` encoder 1-8 (A-H), `ev+16` delta |
| `ev_settings` | the SETTINGS menu is built | `void f(void *menu)` | add a row with `core_additem(menu, row)`; `row` is four callbacks (label, select, draw, change) in the firmware's MenuItem conventions, which this guide does not document yet. On the Digitone, from core-dn1 4.1.1, the rows take none of the heap (mods/core-dn1/rows.s): with 4.1 and before, two rows could stall a first boot |
| `ev_render_in` | audio render entry, 1500 times a second | `void f(void)` | interrupt level: keep it short |
| `ev_render_out` | audio render exit | `void f(void)` | the same |
| `ev_hold` | Digitone mk1 only (core-dn1 2.2): a track key held on its own, UI task | `int f(void *brain, void *event, int track)` | return nonzero to take it; when none does, core opens the Mod Menu ("The Mod Menu" below) |
| `ev_personalize` | Digitakt II (core-dt2) and Digitone II (core-dn2 0.1): SETTINGS > PERSONALIZE is built | `void f(void *menu)` | add a row with `core_additem(menu, row)`, after the last row (TRK SELECT on the Digitakt II, NOTE EDIT MENU on the Digitone II); a row redraws the menu with `View::invalidate(menu + 0x38)`, as from SETTINGS; a checkbox is drawn as mods/core-dt2/README.md describes |
| `ev_voice_on` | Digitone mk1 only (core-dn1 2.1): a voice starts a note, in the render | `void f(int voice, int track, void *event)` | interrupt level. The voice's pitch word (`0x41391f80` + 4 x voice, the note << 16) is already written and may be changed: the render reads it every block. The voice's sound and the step's locks load after this, so read the voice's parameters from `ev_render_out` |
| `ev_midi_cc` | Digitakt mk1 (core 4.3), Digitone mk1 (core-dn1 3.2) and Digitone II (core-dn2 0.4): each MIDI CC the unit receives on a track's channel or the auto channel, before the stock applies it; the MIDI task | `int f(int track, int cc, int value, int flags)` | `track` by MIDI CONFIG's channels: on the Digitakt 0-7 the audio tracks, 8-15 the MIDI tracks, 16 FX; on the Digitone 0-8 (channels 1-9 by default); on the Digitone II 0-15, 16 FX. A CC on the auto channel comes as the active track, with `flags` bit 0 (`CORE_MIDI_CC_AUTO`) set. Return nonzero to take it: the stock does not apply it. Only what MIDI CONFIG lets in arrives (PORT CONFIG > INPUT FROM). The router keeps a few CCs for itself (NRPN and data entry among them), which never arrive. On the Digitone, a mod that patches the CC router's entry, 0x400ed94e (Tone+FX), sees a CC before core |
| `ev_midi_pc` | Digitone mk1 only (core-dn1 4.0): each program change the unit receives, on any channel, before the stock applies it; the MIDI task | `int f(int channel, int program, int flags)` | `channel` 0-15, `program` 0-127; `flags` bit 0 (`CORE_MIDI_CC_AUTO`): it came on the auto channel; bit 1 (`CORE_MIDI_PC_STOCK`): the stock would apply it (MIDI CONFIG receives program changes, and it came on PROG CH IN's channel). Return nonzero to take it: the stock does not change the pattern. Only what MIDI CONFIG lets in arrives (PORT CONFIG > INPUT FROM) |
| `ev_key_leds` | Digitone mk1 (core-dn1 3.3) and Digitakt II (core-dt2 1.1): the key-LED frame, every UI frame, after the frame clears the LEDs and before the stock views set theirs; UI task | `void f(void *mgr)` | `mgr` the LedManager. The first setter of an LED wins, so what a handler sets stays over the stock view's: a mod shows its state on the keys while the stock page keeps the rest |
| `ev_frame_params` | Digitakt II only (core-dt2 1.1): each frame's per-track parameter values, before the stock modulators and LFOs add theirs; the frame interrupt | `void f(int16_t *values, int stride)` | interrupt level, once a frame. Track t's value j (the Sound array's index, the modulation destinations') at `values[stride * t + j]`, stride 71; add to them, held in each parameter's range. The kit and the pages are untouched, so what a handler adds is never saved |
| `ev_render_params` | Digitone mk1 only (core-dn1 3.3): each block's sound parameter words, before the controller stage and the LFOs, in the render | `void f(int16_t *words)` | interrupt level, ~1500 times a second. Voice v's slot k at `words[79 * v + k]` (8.8, `CORE_PARAMS_VOICE`), the global FX at record 8; the smoother writes them again every block, so a change lasts one block and the kit is untouched. The words of a block are rendered in the next two; `fw_voice_track[v]` is voice v's track ("Each block's sound parameters" below) |
| `ev_voice_ready` | Digitone mk1 only (core-dn1 4.2): a voice starting a note, once it holds its sound and the event's p-locks, in the render | `void f(int voice, int track, void *event)` | interrupt level, after `ev_voice_on` in the same pass. What the voice has here is what plays; `fw_voice_locks` puts more locks into it as the render puts a step's ("Parameter pages and the starting voice" below) |
| `ev_param_turn` | Digitone mk1 only (core-dn1 4.2): a knob turn on a parameter page that the stock would put into the track's sound (no trig held); UI task | `int f(void *view, int id, int delta, int knob)` | return nonzero to take it: the stock neither edits the sound nor shows its pop-up. `delta` is the stock's step (8.8). GRID REC's held trigs keep their turns and are never asked |
| `ev_param_value` | Digitone mk1 only (core-dn1 4.2): the value a parameter page shows on a knob, every frame it draws them; UI task | `int f(void *view, int id, int32_t *value, uint8_t *locked)` | return nonzero to answer: `*value` is shown, inverted as a p-lock when `*locked` is 1 |
| `ev_live_note` | Digitakt mk1 (core 4.2) and Digitone mk1 (core-dn1 5.3): a note played live on a track (the trig keys, keyboard mode, the preview, a MIDI note on its channel), before its voice; the UI or the MIDI task. The sequencer's trigs do not pass here | `int f(int track, int note, int vel, int on, int source)` | return nonzero to take it: the stock neither counts the key nor plays (or releases) it. On a release `vel` is the source; `source` 0x40 the panel, 2 MIDI on the Digitakt; 0x40 or 0x80 KEYBOARD mode, the port (8 or 0x10 DIN, 2 or 4 USB) for MIDI on the Digitone. `fw_note_on` and `fw_note_off` (core3.h) play a note past the event; each counts the key, so pair them |

The events, their prototypes and their conventions are the same on every
device; only the sites differ, and `ev_voice_on`,
`ev_render_params`, `ev_midi_pc`, `ev_voice_ready`, `ev_param_turn` and
`ev_param_value` exist on the Digitone only, `ev_key_leds` on it and the Digitakt II, `ev_frame_params` on the Digitakt II only, and `ev_live_note` on the two mk1s only. The Digitakt II's core (mods/core-dt2) has `ev_tick`, `ev_draw`,
`ev_key`, `ev_enc`, `ev_settings`, its own `ev_personalize`,
`ev_frame_params` and `ev_key_leds` ("Project data, kit data and value rows (core-dt2 1.1, Digitakt II)" below), and no
render events: its audio
renders on the DSP. It copies `.fast` code into SRAM itself, on the first
`ev_tick` (`core_fast`): subscribe only `.run` code to `ev_key` and
`ev_enc` there, since a key can come before that tick (`ev_draw` cannot:
the tick site runs first).

The Digitone II's core (mods/core-dn2, from 0.1) has the same six UI events as the
Digitakt II's, at the Digitone II's sites, and no render events (its audio
renders on the DSP). It has no `.fast`: SRAM is not qualified there, so a
mod with `.fast` code is refused. Its tick rate has not been measured.

### Standard events (std1)

A mod that writes `"events": "std1"` in its mod.json subscribes to the
standard events instead of the core's own: one prototype each on every core
that serves it, in `elekloader/sdk/include/std1.h` (`#include <std1.h>`),
with its return kind and context. The `subscribe` entries name them as
usual. A core serves them through its `std` map, from each standard name to
one of its tables: the native table when the prototype is the same or its
first part, or a table of its own that it calls with converted arguments.
std and native mods go in one build. A subscription to an event the core's
map lacks is refused at link time, and by the Drive Loader at boot for a
+Drive mod (`std`); each core's README lists what it maps.
The core's own events never change, so a mod without the flag builds as
before.

To see which devices a std1 mod links on, give the checker the stock files you
have (or a folder of them):

```
python -m elekloader.portable mods/my-mod --stock-dir ~/stock
```

For each device and OS it copies the mod, points the copy there, builds it and
links it with that device's core (the tree's, or a `--core` file): `ok`,
`missing` (the core's map lacks events the mod subscribes to, named),
`refused` (the linker's reasons, such as a table that core has not), `build`
or `no core`. It proves the events, tables and resources line up; what the mod
does on each device is for that device's emulator or a unit.

### Remote panel input and SysEx (core-dn2 0.1, Digitone II)

Include `digitone-mk2/core.h` and require `resources.core: "0.1"`.
On the UI task, `core_keys_set(group, synthetic_mask)` merges a group's
synthetic buttons with the physical panel; `core_keys_clear()` releases
only synthetic ownership. The result is `CORE_KEYS_OK`, `CORE_KEYS_INVALID`,
`CORE_KEYS_BUSY` or `CORE_KEYS_OVERLAP`. Refuse overlap, retry a busy release on a later tick, and
bound every hold using unsigned `core_millis()` differences. Its resolution
is 8/9 ms from the stock periodic callback; it leaves DTIM0 stopped.
`core_encoder_turn(encoder, detents)` accepts encoder 1..9 and nonzero
-30..30 detents, subject to queue bounds. Driver acceptance does not prove
that a view handled the input: read back the resulting state.

`ev_sysex` is `void f(const unsigned char *message, unsigned length,
unsigned source)` on the MIDI task, before stock routing. Every observer
must validate its header, lengths and source (2/4 USB, 8/16 DIN). It cannot
take a message: stock routing continues. `fw_sysex_send(data, length,
abort, port)` is the stock sender; port 2 selects USB. Keep UI actions out
of the MIDI task; queue bounded work for `ev_tick`. The DigiHealth DN2
port is an example of using all of this without owning stock sites.

### The DSP peek (core-dn2 0.3, Digitone II)

A build with a SHARC mod lets the ColdFire read the DSP's memory; a mod
that calls the peek sets `"resources": {"core": "0.3"}`. From any
task, `core_dsp_peek(address, count)` starts a read of 1..`CORE_DSP_PEEK_MAX`
(1024) words from a word-aligned L1 or L2 address and ends the last one;
`core_dsp_peek_status(&received, &total)` says how many halfwords have
arrived (`CORE_DSP_PEEK_BUSY` until all have, `CORE_DSP_PEEK_REFUSED` for an
address outside L1 and L2 RAM), and `core_dsp_peek_data()` gives them, low
halfword of each word first. One halfword arrives per audio block, about
3 KB/s. Without a SHARC mod the DSP side is absent and a read stays busy.
`core_dsp_span(&latest, &peak)` gives the block handler's span as stock
measures it (EMUCLK cycles); it is not the DSP's load. DigiHealth's
`dsppeek` uses these. The protocol is in [SHARC-DN2.md](SHARC-DN2.md#the-dsp-peek).
`CORE_DSP_BUSY_RECORD` is the DSP address of a record, read with the peek,
of how busy the DSP is: the share of cycles outside FreeRTOS's idle task
over the last 1024 blocks and over the busiest such window. Add the
code-free [dspbusy-dn2 companion](../mods/dspbusy-dn2/README.md) to enable
it; it requires core 0.3 and a SHARC mod. Without it the record stays zero
and the peek still works. It is not headroom (SHARC-DN2.md says why);
DigiHealth's `dspbusy` reads it.

`core_dsp_post(word)` (core-dn2 0.4) sends a 25-bit word to DSP code, from
any task or interrupt: each frame to the DSP carries the newest
`CORE_DSP_POSTS` (5) posts, numbered, in its tail after the peek's request.
DSP code takes the ones numbered after the last it took, oldest first;
more than five between two frames lose the oldest. The layout is in
`digitone-mk2/core.h`, and machines-dn2's dispatcher is the reader
([SHARC-DN2.md](SHARC-DN2.md#the-dsp-peek)).

The Analog Rytm MKII's core (mods/core-ar2) has `ev_tick`, `ev_draw`,
`ev_key`, `ev_enc`, `ev_settings`, `ev_render_in` and `ev_render_out`, and
from 0.2 mod storage and the event `ev_project` ("Mod storage (core-ar2 0.2,
Analog Rytm MKII)"). What differs there:
- `ev_tick` comes about 20 times a second, not 30.
- The render events cover the audio interrupt's digital path: the sample
  voices, the delay and the reverb. The drum voices are analog and are not
  in it.
- From 0.4, `core_audio_load` (a `uint32_t`, `analog-rytm-mk2/load.h`) is
  the last audio block's time as a share of the block, in 256ths, timed by
  core from its own `ev_render_in` (order 0) to its `ev_render_out` (order
  100). Stock alone peaks near 84% while a pattern plays. Work a mod can
  skip without changing the sound (an estimate, a meter) should stand aside
  while it is high, so the audio and the UI keep their time; never thin the
  sound itself for it. comp-preview stands aside above 95% and comes back
  below 88%.
- A SETTINGS row is listed after SYSTEM.
- The key and encoder events are built as the Digitakt mk1's are, by
  constructors with the same fields, so the table's `ev` offsets hold
  (`ev+12` the key or encoder, `ev+16` the flags or the delta; read in the
  1.74 image). The key ids are the Rytm's own.
- core-ar2 exports no firmware locations (`fw_*`): a mod names each
  firmware address itself, for each OS (3.10).

The Analog Four MKII's core (mods/core-a4mk2 0.1, OS 1.56) is core-ar2 0.3 at
the A4's sites: the same events, `ev_project` and mod storage ("Mod storage
(core-a4mk2 0.1, Analog Four MKII)"), with the same differences from the
Digitakt mk1. On the A4, the SETTINGS menu is the GLOBAL key's, and its rows
come after SYSTEM; the render events cover the audio interrupt's digital
path (the effects and the inputs), since the voices are analog. core-a4mk2
exports no firmware locations either. From 0.2 it has core-ar2 0.4's
parameter routines and `core_audio_load` ("Parameter pages (core-a4mk2 0.2,
Analog Four MKII)"), and from 0.3 core-ar2 0.6's `core_page_fns`. `examples/hello-marker-a4`, `hooks-check-a4mk2`,
`store-check-a4mk2`, `ddr-canary-a4mk2` and `pages-check-a4mk2` are mods for it.

The sites core owns (do not patch them):
- Digitakt mk1 1.53 and 1.54: 0x40000538, 0x4000a770, 0x4000a7d6,
  0x4000b770, 0x4000b7ba, 0x40058800, 0x40077428, 0x400784c8;
- Digitone mk1 1.43: 0x40000538, 0x4001900c, 0x40019072, 0x40019d9c,
  0x40019de4, 0x40072a34, 0x4009d108, 0x4009e51c, from core-dn1 2.1
  0x4009e928, from 3.1 0x4009e078 and 0x400207b8, and from 3.2
  0x4009e07e, 0x4009e146 and 0x400ed96e, from 3.3 0x40018332 and
  0x4009db80, and from 4.0 0x400ea1a8;
- Digitone mk1 1.44: the same, but 0x40072a54, 0x4009d128 and 0x4009e53c
  for the last three of the eight, 0x4009e948, 0x4009e098, 0x400207b8,
  0x4009e09e, 0x4009e166, 0x400edbe2, 0x40018332, 0x4009dba0 and
  0x400ea41c;
- Digitakt II 1.17: 0x40000538, 0x40032ad4, 0x40032b3a, 0x40033d94,
  0x40033dde, 0x400a5eac, 0x4009e2a2, 0x4002e90c, 0x400311a2,
  0x400dbee4, 0x400db8be, 0x400df932, 0x400df99c and 0x40136388;
- Digitone II 1.12: 0x40000538, 0x4002e464, 0x4002e4ca, 0x4002f20c,
  0x4002f256, 0x4009ff88, 0x400987a2, 0x4011fc8c, 0x4011f8c4,
  0x4012197a;
- Analog Rytm MKII 1.73: 0x400008c0, 0x400a2bee, 0x400a2c56, 0x400a47cc,
  0x400a4816, 0x400db87e, 0x4011fb02, 0x40121656;
- Analog Rytm MKII 1.74: 0x400008c0, 0x400a2c5a, 0x400a2cc2, 0x400a4838,
  0x400a4882, 0x400db8ea, 0x4011fb6e, 0x401216c2;
- from core-ar2 0.2, on both Rytm releases, 22 more for mod storage, and
  from 0.3, which is for 1.74 only (0.2 is the last core with 1.73), 10
  more (32 in all; listed under "Mod storage");
- Analog Four MKII 1.56: 0x40001180, 0x40098898, 0x40098900, 0x400999f8,
  0x40099a40, 0x400d05d2, 0x401013c6, 0x401040f6, and 28 more for mod
  storage (mods/core-a4mk2/README.md lists them); from core-a4mk2 0.2, 0x400f6212,
  0x40023d54, 0x400232e2 and 0x4009ea68 (the page routines), 0x400c2370
  and 0x400c4202 (the views), and the bytes at 0x400add22, 0x400add28,
  0x4000a758, 0x4000a774 and 0x4000a790 (the current view's range).

A firmware routine your mod calls has its own address on each device and
each OS version: look it up for the release you target, and build one
`.elemod` per device and OS (a mod's `device` and `os`, or one of its
`ports`, pick the stock file: 3.10).

### Raw SHARC payloads (Digitakt II 1.17)

Experimental. On the Digitakt II 1.17 a mod can add code and data to the DSP's
boot stream with `sharc_raw` ([FORMAT.md](FORMAT.md#digitakt-ii-raw-sharc-payload)):
relocatable DSP objects (digikit's `.dko.json`), which the linker places in the
L2 the stock stream leaves unused, tables mods add rows to, and patches of whole
stock instructions that reach the new code. There is no bridge and no callback
contract here: the core that declares the tables and patches the stock voice
loop defines what a row means. In `mod.json`, `"sharc_raw": "sharc_raw.json"`
names the file the SDK reads (`objects` may name a `.dko.json` in the mod's
folder). The DSP side is the Digitone II's kernels' counterpart; its machines are
not SDK machines.

### SHARC mods (core-dn2 0.2, Digitone II)

Experimental. On the Digitone II 1.12 a mod can run code on the DSP, at the
master output. Core-dn2 0.2's bridge calls it once a block with 32 mono
samples at 48 kHz, which it may replace or change, and then copies them to
both channels. A build has at most one such mod. It is not a machine you
pick for a sound, an effect on a track or a polyphonic voice. The
[callback contract](SHARC-DN2-ABI.md) says what its code must do: the
registers it keeps, the NOP guard, the pitch and the gate, and its stack (at
most 428 bytes declared; more code or data adds none).

**Start from the [sine example](../examples/sharc-sine/README.md).** After a
one-time setup of the tools and your stock file, `mise run build-c` or
`mise run build-asm`, in `examples/sharc-sine`, compiles the current source,
makes the artifact, builds core and the mod, lints them and writes verified
firmware. Both use the 32 KiB layout, so you choose no addresses, and
neither uses the maintainers' reference scripts or the checked-in artifact.
Set `"resources": {"core": "0.2"}` in your mod.json, as the examples do, so
the loader picks a core with the bridge.

**Any compiler will do.** elekloader takes the compiled code as an artifact
([FORMAT.md](FORMAT.md#digitone-ii-sharc-mod)); its SDK only packages it.
Link the code for the mod's area, loader `[0x20090000,0x20098000)`, and give
offsets from its start: changing the `abi` string does not move code linked
for another address. Your code, data and callback offsets may change from
build to build with nothing added to elekloader; only core's bridge is
pinned. With an artifact in hand you need no SHARC compiler:

```sh
python -m elekloader.sdk.build examples/sharc-sine --stock "$DN2_STOCK"
python -m elekloader.lint examples/sharc-sine/out/sharc-sine-0.1.elemod --stock "$DN2_STOCK" --with "$DN2_CORE" --json
python -m elekloader.patch --stock "$DN2_STOCK" --mod "$DN2_CORE" --mod examples/sharc-sine/out/sharc-sine-0.1.elemod --out sine.syx --version SK02
```

The build prints `BUILT`, lint reports `"ok": true`, and patch prints
`verified: sections 2, 4, 5, 8, byte for byte`. These package the
checked-in artifact; they do not compile an edited source. As for every
format-2 mod, you need a matching core `.elemod`, and building it from
source needs the ColdFire tools. The
[assembly example](../examples/sharc-sine-asm/README.md) shares the core, the
note range and the gain ramp; pick one of the two per build. The
`rebuild.py` scripts rebuild the reference artifacts exactly, for
elekloader's own development.

The checks cover the packaging: the guard, the 32 KiB covered in full, the
stack and the firmware's size limits. They cannot prove what the
instructions do, what they write, or that they meet the audio deadline.

Two things the pinned Selache gets wrong halt a real DSP while the emulator
runs them. A shift by a negative immediate (`LSHIFT R1 BY -16`) is encoded
without its sign extension: put the count in a register (`R2=-16; R1=LSHIFT
R1 BY R2;`). lint notes each place in a mod's own SHARC code that looks like
one; the scan cannot see instruction boundaries, so check each in the
listing. A C function whose locals sit more than about 63 words from its
frame pointer, such as one large local array, is compiled wrongly: keep
large buffers static or in the voice state.
[SHARC-DN2.md](SHARC-DN2.md) has what the emulator and a unit showed for
the sine variants, and the limits that remain.

### The hook bus on the Octatrack (core-ot 0.2)

The Octatrack's firmware is not the Digitakt's, so its events carry what
its own routines have. The conventions are the same: C handlers, `order`,
and `subscribe` in mod.json. A mod that subscribes to one of these is
refused with core-ot 0.1 (*"adds to table ev_tick, which no given mod
declares"*).

| event | when | C prototype | notes |
|---|---|---|---|
| `ev_tick` | 60 times a second, sys task | `void f(void)` | the task `ev_key`, `ev_enc` and (nearly always) `ev_draw` run in, so their handlers never interrupt one another |
| `ev_draw` | each composed frame, before the bytes that changed go to the LCD | `void f(unsigned char *frame)` | 1024 bytes: 128 rows of 8 bytes, one per screen column x (0 at the left); line y (0 at the top) is bit 63 - y of the row, counting from its first byte's most significant bit. The frame is cleared and composed again each time: what you draw stays one frame. `examples/hello-marker-ot` |
| `ev_key` | each key press and release | `int f(int code, int pressed)` | the firmware's key code (PLAY 0x28, YES 0x31, NO 0x32, UP 0x33: octabam's docs/firmware/PANEL.md); `pressed` nonzero on a press, 0 on a release. Return nonzero to take it: the firmware never sees it. Auto-repeat does not come here |
| `ev_enc` | each encoder turn | `int f(int encoder, int delta)` | the firmware's encoder index, 0-7; return nonzero to take it |
| `ev_midi` | each MIDI message in, MIDI thread | `int f(const unsigned char *msg)` | `msg[0]` the status, then its data bytes; return nonzero to take it: the firmware's handler for it is not called |
| `ev_frame` | the frame interrupt, every 16 samples (2,756 a second) | `void f(void)` | interrupt level: keep it short. It runs before the interrupted task's EMAC state is put back, so it may use the EMAC |
| `ev_frame_end` (0.4) | the frame interrupt's last point, every 16 samples | `void f(void)` | after `ev_frame`, TUNER's counter store and USB audio's tail. The interrupt's EMAC restore runs again after the handlers, so it may use the EMAC too |
| `ev_midi_out` (0.4) | each MIDI message the firmware sends (midi_send) | `void f(const unsigned char *msg, unsigned len)` | before stock sends it; it runs where the sender runs (a task or an interrupt): keep it short |
| `ev_midi_out_rt` (0.4) | each realtime byte the firmware sends (the priority sender) | `void f(unsigned byte)` | the same |
| `ev_frame_begin` (0.5) | the frame interrupt's first point, every 16 samples | `void f(void)` | before the interrupt saves the interrupted task's EMAC state: a handler must not touch the EMAC. Core's frame meter stamps first, so a handler's time counts in the meter |
| `ev_transport` (0.5) | the sequencer starts, resumes or stops | `void f(unsigned what, unsigned playing)` | `what` is `OT_TRANSPORT_START` (0), `_RESUME` (1) or `_STOP` (2); `playing` the sequencer's word as stored (1, 1, 2). It runs in the task that called the transport routine (the sys task for the panel's keys; MIDI start, continue and stop come in another), right after the store: do not call into the sequencer or send MIDI from it |
| `ev_boot_done` (0.5) | once, when main has made its last init call | `void f(void)` | the OS's tasks exist, no project is loaded yet. In the main task |
| `ev_idle` (0.5) | main's idle loop, over and over | `void f(void)` | the lowest priority: runs when nothing else does. It must not wait for anything: if main blocks, nothing is left to run. A build with an `ev_idle` handler runs main's idle loop in the core; without one main parks in the stock `bras .` |
| `ev_tick120` (0.5) | the key-repeat task, 120 times a second | `void f(void)` | after the key-repeat step; that task has 2 KB of stack. Core's paced MIDI drains first |
| `ev_project` (0.6) | a whole project was loaded (LOAD PROJECT, the power-up's load, RELOAD) or made (CREATE EMPTY PROJECT), when the firmware's job has ended | `void f(int how, unsigned dropped)` | as core-ar2's and core-a4mk2's: `how` is `CORE_PROJECT_NEW` (0) or `CORE_PROJECT_LOADED` (1); `dropped` has `OT_DROPPED_PROJECT` when the project's blocks hold zeros, `OT_DROPPED_CARD` (the first event only) when the card's do. In the engine task, which may use the file calls. One load can bring it more than once |
| `ev_banks_load` (0.6) | a load of banks | `void f(unsigned pre, unsigned mask)` | 1 before, 0 after; `mask` bit n is bank n. Engine task |
| `ev_banks_write` (0.6) | the bank writer (background saves, SAVE PROJECT, SAVE AS, a new project) | `void f(unsigned pre, unsigned mask)` | 1 before the first bank file, after the project folder is made; 0 after. Engine task |
| `ev_project_store` (0.6) | SAVE PROJECT's copy of each `.work` file to `.strd` | `void f(unsigned pre, unsigned unused)` | 1 before, 0 after. Engine task |
| `ev_project_reload` (0.6) | RELOAD's copy of each `.strd` back to `.work` | `void f(unsigned pre, unsigned unused)` | 1 before, 0 after; `ev_project` follows. Engine task |
| `ev_cs1_bank` (0.6) | the current bank's working copy into battery RAM, or back from it at power-up | `void f(unsigned to, unsigned bank)` | `to` 1: before stock copies it in; 0: after it came back |
| `ev_part_saved`, `ev_part_cleared` (0.6) | Part Save, and Part Clear | `void f(unsigned part, unsigned unused)` | the current bank. Part Clear ends in Part Save, so a clear brings both |
| `ev_voice_start` (0.7) | a DSP command was posted for a track this frame (not 0) | `unsigned f(unsigned trk, unsigned cmd)` | in the frame interrupt. Returns the command the next handler, the packer and the DSP get |
| `ev_voice_release` (0.7) | the AMP release of a track | `void f(unsigned trk, unsigned word)` | frame interrupt; the mailbox word, bit 6 set |
| `ev_voice_kill` (0.7) | a voice was reset (STOP, a pattern change, the loaders, the preview) | `void f(unsigned trk)` | every interrupt masked, from a task or the frame interrupt |
| `ev_voice_bind` (0.7) | the binder is about to write a voice's arena pointers | `int f(unsigned trk, void *voice)` | frame interrupt; nonzero leaves them (the voice stays unbound and is reset once or twice a frame) |
| `ev_voice_seek` (0.7) | the binder is about to count a (re)start of a voice | `int f(unsigned trk, void *voice, unsigned same)` | frame interrupt; nonzero leaves the counter, so the DSP seeks the voice |
| `ev_trig_apply` (0.7) | a trig's locks reached the track's lane | `void f(unsigned trk, unsigned flags)` | frame interrupt |
| `ev_dsp_trig` (0.7) | a track's per-trig flag bits are about to be built into its DSP word | `int f(unsigned trk, unsigned flags)` | frame interrupt; nonzero builds the word as for a frame with no trig |
| `ev_dsp_record` (0.7) | a track's 64-byte record for the DSP has its FX ids | `void f(unsigned trk, uint16_t *rec)` | frame interrupt, 8 times a frame; a store here lands last |
| `ev_clip` (0.8) | a pattern or an audio track goes between the bank and the clipboard or the undo buffer: COPY, SNAPSHOT, PASTE, UNDO | `int f(unsigned pre, const struct ot_clip *c)` | sys task; 1 before, 0 after. Before a PASTE or an UNDO that stock asked for, nonzero refuses it (below) |
| `ev_part_saving` (0.8) | Part Save is about to copy a Part to its saved copy | `void f(unsigned part, unsigned unused)` | sys task; `ev_part_saved` follows |
| `ev_part_reload` (0.8) | Part Reload (RELOAD, FUNC+CUE) | `void f(unsigned how, unsigned part)` | sys task; `how` 1 before; after, 0 when it reloaded, 2 when the Part had no saved copy |
| `ev_part_select` (0.8) | the panel's Part change | `void f(unsigned phase, const struct ot_part_select *s)` | sys task, when the Part does change: `OT_PSEL_BEGIN`, `_APPLIED`, `_DONE` |
| `ev_part_init` (0.8) | a Part is set to its defaults (the bank init, Part Clear) | `void f(unsigned pre, unsigned part)` | `part` a pointer to it, in any bank's RAM; 1 before, 0 after |
| `ev_project_init` (0.8) | every bank is about to be emptied: the start of LOAD PROJECT and of a new project | `void f(unsigned job, unsigned unused)` | engine task; `job` is the stock job (4 LOAD PROJECT; 9, 10, 13 a new project; 12) |
| `ev_voice_reset` (0.8) | a track's voice is about to be reset (the routine `ev_voice_kill` fires in, at its entry) | `int f(unsigned trk)` | a task or the frame interrupt, interrupts not yet masked; nonzero keeps the voice, and no `ev_voice_kill` follows |
| `ev_boot_early` (0.8) | once, at boot, before the OS | `void f(void)` | core's code and data are in place and the on-chip SRAM has its stock values; no task, interrupt or OS call yet |
| `ev_track_icon` (0.8) | an audio track's box on the screen | `unsigned f(unsigned trk, unsigned state)` | returns the state the box shows (chained). Stock's: bit 0 the track plays, bits 1-2 its recorder |
| `ev_track_icon_draw` (0.8) | a box in a state stock has no glyph for (above 3) | `int f(unsigned trk, unsigned state, int x, int y)` | draw it (`ot_blit`) and return nonzero; 0 leaves the box empty |
| `ev_track_tab_draw` (0.17) | a track tab, right after stock drew its machine letter | `void f(unsigned trk, int x, int y)` | draw beside the letter (`ot_blit`); the UI task |
| `ev_setup_dial` (0.8) | a page-2 knob of AMP, FX1 or FX2 SETUP is about to be drawn | `void f(struct ot_dial *d)` | change the value, the widget's flags or the widget (chained) |

The sites core-ot owns (Octatrack 1.40C): the boot site 0x4000050c, the 28
arena writes listed in its `mod.json`, 0x40061e94, 0x40013cae, 0x40061dc8,
0x40061e00, 0x40005572 and 0x4000d94e; from 0.4 0x4000d9a6, 0x40010bd0 and
0x400108c4; from 0.5 0x4000aad0, 0x4009c3d4, 0x4009c4d4, 0x4009f5c6,
0x4001fc96 and 0x40055966; from 0.6 the engine task's loop (0x4008484e,
0x4008485e) and the routines its jobs call (0x40090504, 0x400905d4,
0x400917c8, 0x400918aa, 0x4008ee74, 0x4008f180, 0x4000faf0, 0x40025808,
0x4004a9c4, 0x4004a9d0); from 0.7 the voice (0x4000c63c, 0x4000b4f6,
0x40006862, 0x4000f4dc, 0x4000f82c, 0x4000c59e, 0x40004c72, 0x40004d40); from
0.8 the clipboard's and the undo buffer's routines (0x40026eb0, 0x40026ef0,
0x4002b9b0, 0x40029754, 0x4002b654), the Parts (0x4004a908, 0x4004aab4,
0x400621da, 0x40062216, 0x40005638, 0x40005a38), the empty project
(0x400909d8), the voice reset's entry (0x40006820), the boot (0x40000512),
the track icons (0x4004bee2, 0x4004c00c) and the SETUP knobs (0x4003786a,
0x40037c06, 0x4003690c); and its draw gate at 0x400c46ea-0x400c4702. They keep clear of every byte that the
converted octabam modules (4b) patch.

The transport events are the sequencer's own start, resume and STOP routines
(0x4009b964 and 0x4009f5bc): the keys, MIDI start/continue/stop and the
`--sequencer` start all come through them. The sequencer's timer interrupt
(0x400a1e0c) also sets its word to 1 at three places in its own state machine
(0x400a220a, 0x400a24d0 and 0x400a27e2; the first sends MIDI start): starts
the sequencer makes itself, which are not events in 0.5.

#### What core-ot 0.5 exports (`octatrack/core.h`)

```c
#include "octatrack/core.h"
```

- **Where the panel is.** `OT_UI_TRACK` (0x100b14cc), `OT_PART`
  (0x80000003), `OT_PATTERN` (0x80000004), `OT_BANK`; `OT_PLAYING_BANK(t)`
  and `OT_PLAYING_PART(t)` (0x8000182a, 0x80001832: the bank and Part each
  track plays, 0xff while it is not); `OT_PLAYING` (0x800065b8: 0 stopped,
  1 playing, 2 what the STOP routine leaves it at). The edits you make with
  `ot_page2_write` go to `OT_PART`, which is not the Part a track plays when
  a pattern change is queued; `OT_PART_FX1(p, t)`, `OT_PART_FX2(p, t)` and
  `OT_PART_MACHINE(p, t)` read what is on a track in a Part.
- **The frame budget meter.** `ot_meter` (`struct ot_frame_meter`) is kept
  in every build: each frame interrupt's length in DMA timer 3 counts
  (132 MHz; a frame is 47,891), from `ev_frame_begin`'s first instruction to
  `ev_frame_end`'s last, so it includes every handler and the DMA interrupt
  nested in it. `last`, `worst`, `total`/`frames` (the mean), `overruns`
  (frames longer than a frame), `late` (frames that began 1.5 frames after
  the one before) and `tpf` (the counts a frame takes, measured over the last
  1,024). `ot_meter_reset()` starts the counts again. OT HEALTH can read it
  instead of stamping the timer itself.
- **`ot_page2_write(trk, page, slot, val)`** writes a page-2 knob the way the
  panel's editor does: the Part's byte, its battery-backed copy, the dirty
  flags and the engine's live lane, with the value clamped to the knob's
  range. `page` is `OT_P2_PLAYBACK`, `_AMP`, `_FX1` or `_FX2`; it returns the
  value stored, or `OT_P2_REFUSED`. CC MAP, TEMPO BUS and MODE DEFAULTS in
  octabam each make these stores by hand.
- **`ot_boot_info`** (`struct ot_boot_info`: `state`, `want`, `got`) is what
  `.boot` found when it checked its copy of the RAM image (core-ot 0.7.1).
  The linker computes `want` (`__run_hash`) from the image; `.boot` hashes what
  it copied into the reserve (`got`) and halts, before any mod code runs, if
  they differ. A mod that runs sees `state == OT_BOOT_OK` and `want == got`; the
  halted state, `OT_BOOT_FAIL`, is for an emulator or a debugger.
- **`ot_midi_send_paced(msg, len)`** queues a MIDI message (1-255 bytes) and
  core sends one per 120 Hz tick, while the DIN ring has room and the engine
  is idle. The firmware's `midi_send` has no flow control: a burst larger than
  its 4 KB ring hangs the unit (it waits with interrupts masked for an
  interrupt to empty the ring), and a controller that gets hundreds of
  messages a second locks up. Returns 0 when the queue (512 bytes) is full.

#### Project data on the Octatrack (core-ot 0.6)

A mod keeps its own bytes with the project, or on the card for every
project, with the Digitone's descriptor (its code builds for both), in
`octatrack/core.h`:

```c
static uint32_t my_bytes[16];
static void my_loaded(int32_t found) { /* found 0: zeros, set your defaults */ }
const struct core_projdata my_block = { OT_TAG('M', 'I', 'N', 'E'), sizeof my_bytes, my_bytes, my_loaded };
/* after a change: */ core_projdata_dirty(my_block.tag);
```

```json
"contribute": [{"to": "core_projdata", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_block", 0]]}],
"resources": {"core": "0.6", "names": ["projdata:MINE"]}
```

- **Where.** `core_projdata` blocks go in `<set>/<project>/elekloader.work`
  and `.strd`, and `core_carddata` blocks in `/ELEKLOADER/card.work` and
  `.strd`. The stock OS ignores these files.
- **Loading.** After every project load core puts each block's bytes in
  `data` and calls `loaded(1)`. When there are none (a new project, a
  project saved without the mod, or a block of another size), `data` holds
  zeros and core calls `loaded(0)`. This runs in the engine task, before
  `ev_project`.
- **Saving.** `.work` is written from the engine task about 2 s after the
  last `core_projdata_dirty` call, and at SAVE PROJECT. `.strd` is copied
  where stock copies its own `.work` files to `.strd` (SAVE PROJECT), and
  copied back on RELOAD. After a SAVE AS, the next bank write puts the file
  in the new folder.
- **Damaged files.** A file that does not read back (its CRCs) is never
  written over. Core uses `.strd` when `.work` is damaged. When neither
  reads back, core asks at the next encoder turn: NO keeps the file (mods
  run without it until the next load), YES starts fresh, with the old file
  copied to `.bak` first.
- **Other mods' records.** Records of mods that are not in the build are
  kept, and written back.
- **Battery RAM.** A mod contributes an `ot_sram` claim (`{tag, size,
  &pointer}`, claimed as `cs1:<tag>`). At main's end, before
  `ev_boot_done`, core writes the claim's address in battery RAM to the
  pointer (0x100f859c..0x100fff00, a range stock never touches; 0 when it is
  full). The bytes survive a power cycle while the build keeps the same
  claims in the same order; a claim that moved is zeroed. Use it for state
  that should outlive a power cycle without a save, as stock's own working
  copy does, and for settings needed before the card mounts. Whether CS1
  holds with the power off is to be measured on a unit.
- **Card work of your own.** `ot_engine_post(fn, arg)` runs `fn(arg)` in the
  firmware's engine task, between its own jobs. The file calls
  (`ot_file_open`, `ot_file_read`, `ot_file_write`, `ot_file_close`,
  `ot_file_copy`, `ot_mkdir`, `ot_project_dir`) are for there.
- **Settings.** Core declares the `ot_settings` table (`struct ot_setting`)
  for the settings companion (below).

#### Settings on the Octatrack (settings 0.1)

A mod declares a setting by contributing a pointer to a `struct ot_setting`
to core's `ot_settings` table. The struct holds:
- its tag and key, the identity under which the value is stored;
- its kind: binary, option or number;
- its scope: the card, or the project, optionally `| OT_SET_EARLY`;
- its heading and label;
- its range and option labels;
- the mod's variable and its default;
- an optional `changed()`.

The mod reads its variable as it likes. With `mods/settings-ot` (id
`settings`) in the build:
- the MAIN MENU gets a fifth category, MODS, listing every mod's settings
  under its heading, with the value at the right;
- YES steps a value and an encoder turns it;
- values are kept through core's card and project data;
- early ones are also kept in battery RAM and set at `ev_boot_done`.

Without the companion the variable keeps its default. mods/settings-ot/README.md has
an example.

A choice the firmware makes early in the boot needs an early setting
(`OT_SET_CARD | OT_SET_EARLY`). A card setting that is not early reaches
its variable after the project load, once the card is read; an early one is
set from battery RAM at `ev_boot_done`, before it. USB's descriptors are
composed at the controller's init, which the firmware runs in its system
task. In ot_emu that is some 440,000 instructions after main's end, so a USB
function reads an early setting there (`mods/usb-audio-ot`'s layout is one).
It takes effect at the next boot, and the value reaches battery RAM when it
is edited or loaded.

A stock routine that returns a pointer returns it in d0. GCC's m68k ABI
reads a returned pointer from a0, so declare such a routine as returning an
integer, and cast.

#### Voice events on the Octatrack (core-ot 0.7)

The frame interrupt's builder turns each track's mailbox word into the DSP
command byte, the live lanes and the 64-byte record the DSP receives, and the
binder ties a track's voice to its sample. Octabam's synth machines, MUTE
MODES, TEMPO SYNC, PLOCKS P2 and the recorder fixes each detour a few of
those places, and only one module can. The events (`octatrack/core.h` has
their arguments' locations, `OT_DSP_CMD`, `OT_MAILBOX` and `OT_VOICE`):

```c
#include "octatrack/core.h"

/* a synth track's START is always the panel key's clean form */
unsigned my_start(unsigned trk, unsigned cmd)
{
    return (cmd & 0x30) && my_is_synth(trk) ? 0x30 : cmd;
}
```

```json
"subscribe": [{"event": "ev_voice_start", "fn": "my_start", "order": 50}],
"resources": {"core": "0.7"}
```

| event | the call | what a handler may do |
|---|---|---|
| `ev_voice_start(trk, cmd)` | the builder has a DSP command for the track, `cmd` (not 0): a trig the sequencer posted (0x10 plus the sub-frame position), a panel key (0x30), a MIDI note | return the command to use; the next handler gets it, and so do the packer and the DSP. It cannot start a voice (no command, no call) |
| `ev_voice_release(trk, word)` | the track's mailbox word has bit 6, the AMP release (the last key up, a note-off, whatever the sequencer posts); bit 2 is a START in the same word | read; the release bytes 0x80001828/9 are read after the handlers, so they can be changed |
| `ev_voice_kill(trk)` | the reset routine 0x40006820 has cleared the voice's byte in the CF voice array: STOP, a pattern change, the loaders, the preview, a voice that has played to its end, a track with no sample | read. Every interrupt is masked, and the caller may be a task or the frame interrupt |
| `ev_voice_bind(trk, voice)` | the binder is about to write the voice's arena pointers | return nonzero to leave them; the voice is then unbound, and the renderer resets it once or twice a frame |
| `ev_voice_seek(trk, voice, same)` | the binder is about to count a (re)start (`OT_V_STARTS`); `same`: the voice already has this sample | return nonzero to leave the counter, so the frame builder does not send the voice as new (the DSP seeks it) |
| `ev_trig_apply(trk, flags)` | a trig's locks reached the lane; `flags` bit 31 no apply, bit 6 no restore, bit 2 keep the record | read, and write the lane (0x80000810 + 72 t) |
| `ev_dsp_trig(trk, flags)` | the writer is about to build the track's per-trig flag bits into its DSP word | return nonzero to build the word as for a frame with no trig |
| `ev_dsp_record(trk, rec)` | the track's 64-byte DSP record has its FX ids | write it: a store lands last in the frame |

Which octabam module needs what:

| module | its detours | the events |
|---|---|---|
| CX OSC, SYNTH | the start rewrite (`po_retrig`), the release (`po_rel`), the kill (`po_kill`), `po_assign`, `po_machwin`, `po_machlist` | `ev_voice_start`, `ev_voice_release`, `ev_voice_kill`; the last three are machines-ot's (below) |
| OCTA303 | the start rewrite (`o3_retrig`) | `ev_voice_start` |
| BLACKPYRAMIDS-303 | the live release (0x4000b4f6) | `ev_voice_release` |
| PLOCKS P2 | the join of the restore and apply paths | `ev_trig_apply` (its other places are the step events') |
| MUTE MODES | the pointer stores (`mt_rebind`), the DSP word's flags (`trigflag`) and, in its other hooks, the reset's body | `ev_voice_bind`, `ev_dsp_trig`; not the reset's body (it would have to unwind two saved registers, and ordinary trigs do not pass through it) |
| TEMPO SYNC | the FX id store | `ev_dsp_record` |
| RECORDER LOOP FIX | the counter (FLEX SEEKBIND), with its same-sample test (0x4000f8cc) | `ev_voice_seek`; the same-sample test is still its own |

**Not here: `ev_machine_set`.** The three places where a track's machine or
slot is committed (0x400795ba, 0x40079816, 0x4005a848) belong to machines-ot,
which owns the chooser's and SRC SETUP's commits right after them and, from
0.2, the slot assigner's (0x40079520). It decides there whether a commit
happens and what the final byte is, and reads a track's machine from the
Part's signature. An event at the stock writes would run before that
decision, with a byte machines-ot may still refuse. machines-ot 0.2 fires
`ev_machine_set(part, track, from, to)` after the commit (below).

**The sites are not octabam's.** SYNTH (octabam2elemod v1.0) detours 0x4000c634,
0x4000b51a, 0x4000685c, 0x400795ba, 0x40079816 and 0x4005a848, and FLEX
SEEKBIND 0x4000f834. Each event is on the instruction beside the one they
take, so those files link with core-ot 0.7 and a build with both runs both
(SYNTH's `jmp` back into the builder ends at an event's stub).

#### Edits, Parts and the screen on the Octatrack (core-ot 0.8)

A mod that keeps data of its own beside a pattern, a track or a Part has to
follow what the firmware does to them: a copy, a paste, an undo, a Part
saved, reloaded, changed or reset. Octabam's KITS, PLOCKS P2, VARISPEED, CX
OSC, MIDI SCENES and BATCH BUGFIXES each detour those routines, and only one
module can take a place. Core-ot 0.8 gives each place an event, and does the
same for four more places several modules want: the voice reset's entry, the
boot before the OS, the track icons and the SETUP windows' knobs. The
structures are in `octatrack/core.h`.

A mod that keeps a byte per pattern, and follows the clipboard:

```c
#include "octatrack/core.h"

static uint8_t mine[16][16];            /* [bank][pattern] */
static uint8_t on_clip, on_undo;        /* what the clipboard and the undo buffer hold of it */

int my_clip(unsigned pre, const struct ot_clip *c)
{
    if (pre || c->what != OT_CLIP_PATTERN)
        return 0;
    uint8_t *b = &mine[c->bank][c->pattern];
    switch (c->how) {
    case OT_CLIP_COPY:     on_clip = *b; break;
    case OT_CLIP_SNAPSHOT: on_undo = *b; break;
    case OT_CLIP_PASTE:    *b = on_clip; break;
    case OT_CLIP_UNDO:     *b = on_undo; break;
    }
    return 0;
}
```

```json
"subscribe": [{"event": "ev_clip", "fn": "my_clip", "order": 50}],
"resources": {"core": "0.8"}
```

- **The clipboard.** `ev_clip` comes for the five routines that move a whole
  pattern or audio track: the copy (FUNC+REC), the snapshot a paste or a
  clear takes first, and the two stores that paste and undo. `op` says why a
  snapshot was taken (the number stock keeps with its undo buffer: 0x11 a
  pattern paste, 0x12 a pattern clear, 7 a track paste). MIDI tracks and the
  other clipboard kinds (trigs, Parts, slots) do not come here.
- **Refusing a paste.** Before a PASTE or an UNDO, a handler may return
  nonzero: the bank is left as it was, no later handler is asked, no "after"
  call comes, and stock goes on as when there is nothing to paste or undo
  (an undo that finds nothing pastes the clipboard instead, and that paste
  comes here too). Only stock's own paste and undo can be refused: a refusal
  of a call another mod made is ignored. A handler must not call the copy
  and store routines itself.
- **The Parts.** `ev_part_saving` comes before Part Save (SAVE, SAVE ALL,
  and the end of Part Clear) and `ev_part_saved` (0.6) after it.
  `ev_part_reload` says whether the Part had a saved copy. `ev_part_select`
  comes in three steps, only when the Part changes: BEGIN before anything
  moves; APPLIED when every track has gone to the new Part, with the old
  Part's machine bytes; DONE after the screen and the machine page.
  `ev_part_init` comes for each Part set to its defaults (264 of them in a
  power-up's load), with a pointer to it.
- **The project's start.** `ev_project_init` comes in the engine task before
  every bank is emptied, at the start of LOAD PROJECT and of a new project:
  the place to drop what a mod holds of the old project. `ev_project` (0.6)
  comes when the job has ended.
- **The voice reset.** `ev_voice_reset` comes at the entry of the routine
  `ev_voice_kill` fires in, before it masks the interrupts: a handler may keep
  the voice (MUTE MODES keeps a muted track's). The call that resets every
  track comes once for each.
- **The boot.** `ev_boot_early` comes once, after the on-chip SRAM's init and
  before stock clears its RAM above 0x46025de0: no task, interrupt or OS call
  exists yet. Core's reserve is below that RAM, so a mod's own data set here
  stays.
- **The track icons.** `ev_track_icon` may change the state an audio track's
  box shows; stock draws it again when it changes. For a state above 3
  `ev_track_icon_draw` draws it: `ot_blit(&bitmap, OT_SCREEN_PLANE, x, y)`
  with a `struct ot_bitmap` (a long a column, the top pixel at bit 31).
  REC THRESHOLD blinks an armed track's box and REC TRIG MUTE shows a muted
  one with its own glyph: as two handlers they no longer exclude each other.
- **The SETUP knobs.** `ev_setup_dial` comes for each page-2 knob AMP, FX1 and
  FX2 SETUP draw (the knob's enable bit set). A handler may show another
  value (a signed byte: SCENES P2 shows a held scene's lock, PLOCKS P2 a held
  step's), mark it with the widget's flags, or draw it with another widget
  (VARISPEED's quantised dial).

Which octabam module needs what:

| module | its detours | the events |
|---|---|---|
| KITS | the pattern copy, snapshot and store | `ev_clip`; its FUNC+PART and FUNC+CUE handlers replace stock's and stay its own |
| PLOCKS P2 | 21 memcpy calls, told apart by their length | `ev_clip` for patterns and audio tracks; `ev_setup_dial` for its mark |
| VARISPEED | the track store, Part Reload, three SETUP knobs | `ev_clip`, `ev_part_reload`, `ev_setup_dial` |
| CX OSC | its guard before a track paste or undo | `ev_clip`'s refusal |
| BATCH BUGFIXES | the Part change's start and its tail | `ev_part_select`: BEGIN and APPLIED |
| MIDI SCENES | after the Part change (the newest); SAVE, SAVE ALL and RELOAD's calls (octabam2elemod v1.0's) | `ev_part_select` DONE; `ev_part_saving`, `ev_part_reload` |
| MIDI PART STATE | the Part initialiser, the boot after core's | `ev_part_init`, `ev_boot_early` |
| BRAIN, BUFFER SAVER, STORE | the Part initialiser's end; LOAD PROJECT's call of the empty project's RAM; the routine itself | `ev_part_init`, `ev_project_init` |
| MUTE MODES | the voice reset's entry | `ev_voice_reset` |
| BOOT TRACE | the boot after core's | `ev_boot_early` |
| REC THRESHOLD, REC TRIG MUTE | the track icons and tabs | `ev_track_icon`, `ev_track_icon_draw`, `ev_track_tab_draw` |
| SCENES P2 | the FX SETUP knobs' Part byte | `ev_setup_dial` |

**Not in 0.8.** The ATTRIBUTES page and the playback rate (REPITCH in
octabam2elemod v1.0 patches those bytes), the TEMPO window's opener (TUNER),
the pattern switch (DIRECT JUMP) and the MIDI step builder's end (MIDI SCENES
v1.0) are places where a shop file holds the bytes, so core leaves them. The
OS's entry (REMIX SWITCH's chainloader), the scheduler (BRAIN), MIDI injected
as input (MIDI LOOPBACK) and the bank pointer's stores (MIDI SCENES v1.0) are
one module's each.

#### Track mutes on the Octatrack (core-ot 0.9)

`ev_mute` fires each time a track's mute word changes, from the panel, MIDI,
the mixer or a project job, in the task that changed it. The handler gets
the word just stored live and returns the word the Part keeps, which a SAVE
writes; what plays stays stock's. The words and their Part copies are in
`octatrack/core.h` (`OT_MUTES_AUDIO`, `OT_PART_MUTES_AUDIO`, ...). A mod
that keeps mutes per pattern returns the Part's old word:

```c
#include "octatrack/core.h"

unsigned my_mute(unsigned kind, unsigned word)
{
    remember(kind, word);                   /* yours: per pattern, say */
    return kind == OT_MUTE_MIDI ? OT_PART_MUTES_MIDI : OT_PART_MUTES_AUDIO;
}
```

`"subscribe": [{"event": "ev_mute", "fn": "my_mute", "order": 50}]`, and
`"resources": {"core": "0.9"}`. `tests/fixtures/octatrack-mute` is a probe.

#### The sequencer's moments on the Octatrack (core-ot 0.10)

Observers, each before the stock routine runs; handlers return nothing.

| event | when | handler | runs in |
|---|---|---|---|
| `ev_part_apply` | a pattern's Part is applied to the engine: a pattern change, the transport's start, a load, the power-up and a Part change (the heavy apply, 0.21) | `void f(bank, part)` | the sys task and the frame interrupt: keep it short |
| `ev_chain_add` | [PTN] adds a pattern to the chain; stock may still leave it out (full at 16, or already in it) | `void f(pattern)` | the sys task |
| `ev_seq_reset` | the sequencer's stop and reset: STOP while stopped, and every menu that stops it first | `void f(void)` | the caller's task |
| `ev_midi_panic` | the stop and reset is about to send CC 123 on each channel the MIDI tracks use | `void f(void)` | the caller's task |
| `ev_ui_tick` (0.15) | each tick of the UI task, the task that draws the screen (60 a second), before its own timers | `void f(void)` | the UI task |

Two more (core-ot 0.12) run in the sequencer's tick, a timer interrupt: keep them to a few dozen instructions.

| event | when | handler |
|---|---|---|
| `ev_track_length` | each track's advance: its step counter has moved on and is compared with the length it wraps at | `int f(trk, len)`: the length (chained); `trk` 0-7 the audio tracks, 8-15 the MIDI tracks |
| `ev_pattern_wrap` | the master pattern wrapped and goes on (a queued pattern is now playing) | `void f(bank, pattern, old_bank, old_pattern)` |

`ev_rec_length` (core-ot 0.13) runs in the recorder (from the frame interrupt and the sys task): every way a take's
length is worked out (RLEN 1-64, MAX, free and sequencer-armed takes) ends with `int f(trk, len)`,
the length in samples, which the handler returns (chained). The Part's RLEN byte says which way it
came. A mod that gives RLEN a new value (a PLEN, say) sets the length here.

`ev_track_pattern` (core-ot 0.14) picks the pattern each track plays: `int f(trk, pattern, step,
peek)` returns it (chained), at the four places stock passes the playing pattern to a track's step
routine: the tick's audio and MIDI passes (the sequencer's interrupt, `peek` 0) and the rebuild after
an edit (the sys task, `peek` 1: answer the same, change nothing). With `ev_track_length` it gives
each track a pattern of its own, as octabam's TRACK PATTERNS does.

System observers (core-ot 0.16, 0.18):

| event | when | handler | runs in |
|---|---|---|---|
| `ev_card_cmd` | the CF card's dispatcher has issued a command (the 22-byte record, the ATA command byte at +5); `result` -1 means it is done, another value that the card's interrupt finishes it | `void f(const void *cmd, int result)` | a task or the card's interrupt |
| `ev_task_switch` | at every RTOS switch, the outgoing task's registers saved in its block | `void f(void *task)` | that task's stack, every interrupt masked: a counter or a time stamp, nothing more |
| `ev_card_done` (0.18) | a command left in flight has finished, in the card's interrupt, before the next one starts (the record still holds it) | `void f(const void *cmd)` | the card's interrupt |
| `ev_settings_load` (0.18) | stock has just copied the battery-RAM settings record (0x100fff00, 100 bytes) to the live settings (0x80000070): at boot and two panel actions; `fresh` 1 when it wrote its defaults first | `void f(unsigned fresh)` | the caller's task |

`tests/fixtures/octatrack-seq` is a probe of these and of `ev_track_tab_draw`; `"resources": {"core": "0.19"}`.

`ev_lfo_step` (core-ot 0.19) runs in the frame interrupt for each of the three LFOs of every track,
audio and MIDI (24 calls a frame): `int f(void *rec, unsigned lfo, int inc)` returns the phase
increment this frame (chained): divide it for slower LFOs, as octabam's SLOW LFO does (its larger
MULT range is a data site on the page table). The EMAC's accumulator is live there: handlers must
not use it, and must be short.

The audio inputs need no event of their own: each frame interrupt advances `OT_INPUT_INDEX` (0-7) and
points the input DMA at that 256-byte page, `OT_INPUT_PAGE(i)` (`octatrack/core.h`); read them from
`ev_frame_begin` or `ev_frame_end`, as a level meter or a record threshold would.

#### Held edits, copies and MIDI notes on the Octatrack (core-ot 0.11)

The places octabam's EVENTS module holds for PLOCKS P2 and MIDI FOLLOW (MIT).

| event | when | handler | runs in |
|---|---|---|---|
| `ev_edit_held` | an encoder turned while a trig is held (the held-step editor) | `int f(enc, delta)`: nonzero = taken; the first taker wins and stock's editor does not run | the sys task |
| `ev_scene_knob` (0.20) | an encoder turned while a scene is held (the scene-lock knob handler) | `int f(enc, delta)`: as `ev_edit_held` | the sys task |
| `ev_arp_knob` (0.21) | an encoder turned on ARP SETUP | `int f(enc, delta)`: as `ev_edit_held` | the sys task |
| `ev_tempo_open` (0.21) | the TEMPO key is about to open the TEMPO window | `int f(void)`: nonzero = taken, the window does not open (open your own) | the sys task |
| `ev_copy` | before one of the pattern data's copies (the clipboard, the undo buffer, the bank: 22 memcpy places, not every copy) | `void f(dst, src, len)` | the sys task |
| `ev_midi_note_sent` | a MIDI track's note has gone out | `void f(trk, note, vel, pool)`; pool 1 is the arpeggiator's | the sequencer's task |

`tests/fixtures/octatrack-held` is a probe of these, `ev_knob_draw`, `ev_leds` and `ev_trig_box_draw`; `"resources": {"core": "0.27"}`.

`ev_setup_dial` covers every SETUP window that draws its knobs with the stock widget: AMP, FX1 and
FX2 SETUP, SRC / NOTE SETUP (`page` `OT_P2_PLAYBACK`) and MIDI ARP SETUP (`page` `OT_SETUP_ARP`; both
core-ot 0.22), and the MIDI tracks' CTRL pages (`page` `OT_PAGE_CTRL`, core-ot 0.26).

`ev_knob_draw` (core-ot 0.23) is the other knob widget's entry (0x400467a4): the pages whose parameter
descriptors name it, RECORDING SETUP and two more drawers. `void f(struct ot_knob *k)` gets the widget's
own arguments (x, y, mode, value, flags, formatter, canvas; `octatrack/core.h`) and may change the value,
the flags or the formatter before it draws: RLEN PLEN's and REC THRESHOLD's formatters, say.

`ev_leds` (core-ot 0.24) runs at the LED flush, just before the LED map (`OT_LED_MAP`, 17 bytes, a bit an
LED) goes out to the panel: `void f(uint8_t *map)` sets or clears bits (`OT_LED_ON`, `OT_LED_OFF`). Stock
rewrites its own bits on its next pass, so a handler sets its LEDs at every flush. The UI task, the
key-repeat task and the redraws flush.

`ev_trig_box_draw` (core-ot 0.25) runs as the trig mode box's drawer leaves (the keyboard of CHROMATIC,
the slots, the arp): `void f(unsigned mode)` draws over the box (`ot_blit`); `mode` is `OT_TRIG_MODE`.

`ev_bank_copied` (core-ot 0.27) runs on the engine task right after a per-bank SAVE (`.work` to `.strd`) or
RELOAD (`.strd` to `.work`) copies the bank's file: `void f(const char *dst, const char *src, int result)`.
`ev_project_store` and `ev_project_reload` see the whole-set copies; a mod that keeps a file per bank copies
it here.

### LFO waves on the Octatrack (core-ot 0.28)

A mod adds a waveform to every audio and MIDI LFO's WAVE list by contributing a pointer to a
`struct ot_lfo_wave {name, fn}` to `ot_lfo_waves` (`octatrack/core.h`):

```c
static void pulse(struct ot_lfo *l, int32_t restart)
{
    l->out = l->phase < 0x200000u ? 0x7fffff : -0x800000;    /* a 25 % pulse */
}
const struct ot_lfo_wave my_wave = {"PLS", pulse};
```

```json
"contribute": [{"to": "ot_lfo_waves", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_wave", 0]]}],
"resources": {"core": "0.28"}
```

- **Where it shows.** After stock's 19 waves (TRI to RND, T1-T8), in the table's order: the first mod
  wave is value 19. The WAVE cell shows its name (up to 4 characters) as text; stock's waves keep their
  icons. Up to 13 waves; a project that names a wave whose mod is gone plays SAW there.
- **The handler** runs every frame in the frame interrupt for each LFO set to it. `lfo->phase` runs
  0 to 0x7fffff over one cycle; write `lfo->out`, where -0x800000 to 0x7fffff is full depth. `restart`
  is nonzero when the LFO restarts. `state[]` is the LFO's own, shared with RND. Keep it short and leave
  the EMAC alone.
- `tests/fixtures/octatrack-lfo-wave` adds two (PLS and HALF).

### Popup rows on the Octatrack (core-ot 0.29)

Every popup list opens through one routine: the sample editor's SLICE, TRIM and EDIT menus, the file
browser's, LFO DESIGN's, and every titled list dialog. `ev_popup` runs as one is about to open, with core's
copies of its rows (`struct ot_popup`, `octatrack/core.h`). A handler changes them or adds rows:

```c
static void my_action(void) { /* the row was chosen: the list has closed */ }
void my_popup(struct ot_popup *p)
{
    if (p->menu == OT_POPUP_SLICE)                   /* the SLICE menu, on a slice */
        ot_popup_add(p, "MY ACTION", my_action);
}
```

```json
"subscribe": [{"event": "ev_popup", "fn": "my_popup", "order": 50}],
"resources": {"core": "0.29"}
```

- **Which list.** `menu` is the caller's own labels array (`OT_POPUP_SLICE`, `OT_POPUP_SLICE_ADD`,
  `OT_POPUP_VIEW`, or any other list's address) and `ret` the caller's return address.
- **Rows.** Up to `OT_POPUP_MAX` (32); the list scrolls past four. On YES the list closes, stores the row
  in `*out` when `out` is not 0, and calls the row's callback, `void f(void)`, in the UI task. A list no
  handler changed opens exactly as stock opens it.
- `tests/fixtures/octatrack-popup` adds PROBE ROW to the SLICE, CHANGE VIEW and LFO DESIGN lists.

### The playback increment on the Octatrack (core-ot 0.30)

`ev_play_increment` runs for each STATIC, FLEX and PICKUP track every frame, in the frame interrupt:
`int32_t f(unsigned trk, int32_t inc)` gets stock's playback increment (Q26: 0x04000000 plays at the
sample's own speed; PTCH and RATE applied) and returns the one the track plays. Handlers chain. core keeps
stock's value per track, so a frame where stock reuses the stored increment hands handlers stock's again,
not what they returned. Keep it short and leave the EMAC alone. The sites sit beside octabam REPITCH's
(0x40004100), which keeps working beside it; `tests/fixtures/octatrack-rate` is a probe.

### PATTERN SETTINGS rows on the Octatrack (core-ot 0.31)

PATTERN SETTINGS (FUNC+PTN) lists 24-byte rows (`struct ot_menu_row`, `octatrack/core.h`): a label, an
`edit(delta)` that runs on an encoder turn (delta +-) and on YES (0), and a `text()` that returns the value
shown at the right; a row with neither is a heading. Each pane is a table: `ot_ptn_rows` (PAT),
`ot_track_rows` (every audio track's), `ot_midi_rows` (every MIDI track's). core puts stock's six rows first;
a mod's rows follow in contribution order, and the pane scrolls past six. `ot_pset_track()` says which track
the pane shows (-1 on PAT). `tests/fixtures/octatrack-pset` adds a row to the audio tracks' panes.

### PERSONALIZE rows on the Octatrack (core-ot 0.32)

PROJECT > SYSTEM > PERSONALIZE keeps three parallel arrays, so a row is one entry in each of `ot_pers_label`
(`const char *`), `ot_pers_get` (`const char *get(void)`, the value text) and `ot_pers_set`
(`void set(int32_t delta, int32_t press)`; stock saves the settings after it). Contribute one entry to each,
with the same order; core puts stock's 16 first. On an MKI, whose list stops before LED BRIGHTNESS, a mod's
rows bring that row into view too. `tests/fixtures/octatrack-pers` adds one.

### The time-stretch helper on the Octatrack (core-ot 0.33)

The time-stretch helper is a task of its own; each pass it works out the stretch of every track whose
machine stretches. `ev_tstretch` runs before each such track: `int f(unsigned trk)` returns nonzero to skip
it this pass (the first taker wins), for a mod that plays the track itself or saves the work.
`tests/fixtures/octatrack-tstretch` is a probe.

### The card file calls on the Octatrack (core-ot 0.34)

`ev_file` sees each call of stock's card file layer before it runs, from every task:
`void f(unsigned op, void *f, const void *a, uintptr_t b)`, op 0 open (a = path, b = mode), 1 read and
2 write (a = buffer, b = length), 3 close. A handler's own file calls do not come back to it; keep it short,
as a card write may be waiting. `tests/fixtures/octatrack-file` counts them.

### What a double tap and a SETUP key open on the Octatrack (core-ot 0.35)

Both run in the UI task; a handler returns nonzero to take the gesture (the first taker wins), and stock
then opens nothing, so the mod opens its own window. `int ev_track_double(unsigned trk)`: the current
track's TRACK key tapped twice (stock opens the machine pool on an audio track, nothing in MIDI mode).
`int ev_setup_open(unsigned kind)`: a page's SETUP window is about to open from FUNC + the page key, a
double tap or a page change; kind 0 SRC/NOTE, 1 LFO, 2 AMP/ARP, 3 FX1/CTRL1, 4 FX2/CTRL2.
`tests/fixtures/octatrack-opens` takes both.

### A pattern's check and an effect's choice on the Octatrack (core-ot 0.36)

`void ev_pattern_check(void *pattern)` runs just before stock's pattern validator checks a pattern: at
boot's restore (all 16, before any mod's project data is back) and at every bank load. Stock clamps what it
does not know, so a mod that keeps values in pattern bytes puts them right here. `int ev_fx_choose(unsigned
slot, unsigned trk, unsigned id)` runs when YES in the FX1 (slot 0) or FX2 (slot 1) chooser is about to put
effect `id` on track `trk`; nonzero refuses it (the first taker wins) and the chooser stays open.
`tests/fixtures/octatrack-guard` is a probe of both.

### The start-up art on the Octatrack (core-ot 0.37)

`int ev_boot_frame(unsigned frame, void *plane)` runs at the start of each frame of the start-up
animation, before any project loads: return nonzero after drawing the frame on `plane` yourself
(`ot_blit`), and stock draws none of its logo; the screen flush and the LED sweep go on either way.
`tests/fixtures/octatrack-bootart` draws a bar instead of the logo. A SETUP page that needs a knob with more
labels than stock's widget shows (Modwerk's "wide dial") swaps the widget in `ev_setup_dial`; no site of its
own.

### A trig's START and the renderers' time on the Octatrack (core-ot 0.39)

`ev_track_start(unsigned trk, unsigned type, stock)` runs in the frame interrupt as a track's trig is about
to call its machine type's START: return a START to call instead (`start(trk, arg, flags)`, as stock's) or 0
for the next handler; declare it returning `uint32_t`, since the bus reads d0. `ot_render_meter` (core.h)
holds each track's renderer time, both of the frame builder's calls, on the frame meter's counter: last,
worst, calls and total per track. `tests/fixtures/octatrack-start` and `octatrack-rmeter` use them.

### A block to DSP core 1 on the Octatrack (core-ot 0.39)

`ev_dsp_feed1` runs once a frame in the frame transfer's interrupt, after stock's push to DSP core 1, as
usb-ot's `ev_dsp_feed` does for core 0. A handler may call `ot_dsp_feed1(block, words, at)` once to send
core 1 one more block; core.h gives the limits and where the words land (the frame's bank, as stock's own
block). Core 1 has no event bus of its own, so the mod owns the DSP memory it writes and the DSP code that
reads it. `tests/fixtures/octatrack-dsp1` sends 32 words to $6320, just past stock's block.

### The engine task's jobs on the Octatrack (core-ot 0.40)

`ev_engine_job(type, msg)` runs in the engine task as each stock job (0..45) starts, with its message, and
again with msg 0 when it has ended; core.h names job 16, the sample editor's render/commit. It only
watches: card work of a mod's own goes through `ot_engine_post`. `tests/fixtures/octatrack-job` counts them.

### Tempo, scenes, the card, previews and the recorders on the Octatrack (core-ot 0.41)

Six events from the routine map, signatures in core.h: `ev_tempo` sees a tempo commit and may change it,
`ev_scene_load` a scene loaded into A or B, `ev_card` the card's state after a mount, removal or remount,
`ev_usb_disk` the start and end of USB DISK MODE (stop using the card between 1 and 0), `ev_preview` an
audio preview's start and stop, `ev_rec_cmd` a recorder command from a REC key or MIDI note. All but
`ev_tempo` only watch. Probes: `tests/fixtures/octatrack-tempo`, `-scene`, `-card`, `-preview`.

### Pages, tracks, windows, patterns and the arrangement on the Octatrack (core-ot 0.42)

Ten events from the firmware sweep (signatures in core.h): `ev_page`, `ev_track_select` (refusable),
`ev_window` (open and close, named by the caller's return address), `ev_crossfader` (may change the
value), `ev_tempo_set` (the tempo knob, TAP and the rest `ev_tempo` leaves out), `ev_pattern_select`
(refusable for user picks), `ev_pattern_edited`, `ev_arr_mode`, `ev_arr_row` and `ev_track_play`
(refusable). `ev_scene_knob` now covers SCENE B too. Probe: `tests/fixtures/octatrack-ui42`.

### SEQUENCER rows on the Octatrack (seqrows 0.1)

PROJECT > CONTROL > SEQUENCER works as PERSONALIZE does, with `ot_seq_label`, `ot_seq_get` and `ot_seq_set`
(stock's three first), but they come from `mods/seqrows-ot`, a companion: octabam's SCALE QUANTIZER v1.0
patches the same places for its own rows, and the two refuse each other. A mod with rows there requires
`"seqrows"`; the list scrolls past three. `tests/fixtures/octatrack-seqrows` adds one.

### Timers and interrupt vectors on the Octatrack

Two firmware services are calls in `octatrack/core.h`, no core site. `ot_timer_start(ticks, fn)` runs
`fn` every `ticks` UI ticks (60 a second) in the UI task until `ot_timer_cancel(slot)`; it returns the slot,
or -1 when stock's 32 are taken. `ot_vector_get(n)` and `ot_vector_set(n, handler)` read and write the
interrupt vector table by the number stock installs with (0x41 the frame interrupt). `ot_vector_get`
returns a `uint32_t`: the routine answers in d0, and GCC takes a returned pointer from a0.
`tests/fixtures/octatrack-timer` uses both.

### The DSP bus on the Octatrack (dspbus 0.1)

`mods/dspbus-ot` is a second, optional bus, for code that runs on DSP core
0 ("DSP code" in 3.4). It frees SPATIALIZER's 261 words of DSP memory for
mods' DSP code, and takes SPATIALIZER off both FX menus to do it
(mods/dspbus-ot/README.md). A mod with DSP code requires it:
`"requires": ["core", "dspbus"]`. Start from `examples/dsp-tone-ot`.

| event | when | handler | notes |
|---|---|---|---|
| `ev_dsp_rx` | DSP core 0, the head of every audio frame (2,756 a second), before anything reads the current RX block | DSP code, reached by `jsr`, ending in `rts` | the RX block is at `x:>$202`: 16 samples x 4 slots (2 input A, 3 input B, 0 and 1 C and D). Use `a`, `x1`, `r0`, `r1` and the condition codes; keep every other register. Subscribe with `subscribe_dsp` |

DSP code that wants data from the ColdFire every frame gets it through
usb-ot's DSP feed (usb 0.3, "USB functions on the Octatrack" below): a
block of up to 160 words that lands at `r6 + $320` in the frame's bank.
`mods/usb-audio-in-ot` is the example: its `ev_dsp_feed` handler sends the
host's samples, its `ev_dsp_rx` handler (`inject.asm`) writes them over the
inputs.

### Intercepts on the Octatrack (intercepts 0.2)

`mods/intercepts-ot` is a companion beside core-ot 0.3.1 for places in the
firmware a mod intercepts, one mod at a time: MIDI notes on a listening
track, the CHROMATIC keyboard, p-locks and knobs, the settings and the
project file (20 events; the table is in mods/intercepts-ot/README.md). 0.2
adds the MIDI tracks' notes on their way out, `ev_midi_note_key`.
Modwerk's Octatrack base has the same events under the same names (its
"take" events), so a record means the same thing on both.

Instead of patching one of these sites, a mod requires intercepts and adds a
record `{claims, entry}` (8 bytes) to the event's table. The first record
whose `claims` is 0 or returns nonzero for the call (`int claims(unsigned
arg)`) intercepts it: its `entry` runs with every register, the condition
codes and the stack as at the site, as a detour's `jmp` (a jmp event) or
`jsr` (a jsr event) would have entered it, does what the site's stock
instructions did, and goes back to stock itself. When no record intercepts
the call, or its entry is 0, stock runs.

```json
"requires": ["core", "intercepts"],
"contribute": [{"to": "ev_knob_store", "order": 50, "data": "0000000000000000",
                "relocs": [[4, "abs32", "sym:my_knob", 0]]}]
```

A detour you already have converts unchanged: its label is the entry, and
claims 0. `sdk.octabam --intercepts` does this for octabam's modules (4b).

### Machines on the Octatrack (machines 0.2)

`mods/machines-ot` (id `machines`) is a companion beside core-ot 0.3.1 for
source machines: a machine mod adds a row to the track's machine chooser
and to SRC SETUP, below PICKUP, with its own name, page, defaults and
sound. The companion owns the places every source machine would otherwise
patch (the chooser, SRC SETUP, the page resolver, the Part validator and the
FLEX renderer), so machines combine; past six rows the chooser scrolls.

A machine's track stays a FLEX track. What makes it the machine is its
signature in the Part (three bytes at Part + 60 + 30 × track: two letters
and a version, the form octabam's machines write), and its parameters are
FLEX's 12 bytes of the track. The machine contributes a pointer to its
record, `struct ot_machine` (`elekloader/sdk/include/octatrack/machines.h`),
which has the layout and meaning of version 1 of Modwerk's record of the
same name:

```c
#include "octatrack/machines.h"

const struct ot_machine my_machine = {
    .abi = OT_MACHINE_ABI, .sig = {'M', 'Y'}, .sig_lo = 1, .sig_hi = 1,
    .label = "MINE", .flags = OT_MACHINE_PROTECT,
    .defaults = my_defaults,        /* the 12 FLEX bytes a track takes when it becomes MINE */
    .render = my_render,            /* calls ot_stock_render, then changes the samples it shipped */
};
```

```json
"contribute": [{"to": "ot_machines", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_machine", 0]]}],
"requires": ["core", "machines"]
```

- **`render(track, ping, start, end)`** is called for the machine's tracks
  in place of the FLEX renderer, once a 16-sample frame (twice when a trig
  splits it). Call `ot_stock_render` with the same arguments and hand back
  its result; then `ot_render_header()` (read before the stock call) says
  how many samples stock shipped (byte 3), from +16 each as two longs, L
  and R, the 16-bit sample in the high half. The stock call needs a sample
  in the track's FLEX slot to ship any.
- **`PROTECT`** keeps stock's Part validator from clamping the 12 bytes to
  FLEX's ranges, when they mean something else to the machine.
- The other fields (`admit_track`, `assign`, `leave`, `chooser_type`,
  `ui_tick`, `page`, `track_page`, `validate`) are optional; the table in
  [mods/machines-ot/README.md](../mods/machines-ot/README.md) says what
  each does, and which 0.1 does not serve yet (pools, DSP voices).

Start from [examples/crush-machine-ot](../examples/crush-machine-ot): CRUSH
plays its FLEX slot's sample through a 5-bit crusher. octabam's OCTA303
converts onto the companion with `sdk.octabam --machines` (section 4b).

From machines 0.2:
- **`ui_tick`** runs in the UI task's tick body (0x4005221e), before the
  screen's builders read the page table, where octabam's machines publish
  their page. A machine with `track_page` has the current track's page
  published there too, so SRC SETUP and the parameter names follow a page
  that differs by track.
- **`OT_MACHINE_LIST_FIRST`** (elekloader's flag, not Modwerk's): the machine
  window opens on the machine list for the machine's tracks, not on the
  sample-slot list, for a machine that does not play a slot's sample.
- **A sample slot picked in a list** that changes the track's machine (a
  STATIC slot on a machine's track) goes through the companion too: the
  machine's `leave` runs before stock resets the track.
- **`ev_machine_set`**: a track's machine changed, after the commit (the
  machine byte and its battery copy hold the new one), from the chooser,
  SRC SETUP or a slot pick. `from` and `to` are rows: 0-4 stock's, 5 on a
  machine's.

```c
void my_machine_set(volatile uint8_t *part, unsigned track, unsigned from, unsigned to);
```

```json
"subscribe": [{"event": "ev_machine_set", "fn": "my_machine_set", "order": 50}],
"requires": ["core", "machines"]
```

### USB functions on the Octatrack (usb 0.3)

`mods/usb-ot` is a companion beside core-ot 0.3.1 that owns the stock USB
device stack's places once. A USB function (USB MIDI, USB audio, ...) is a
mod of its own, and several combine in one build (mods/usb-ot/README.md).
On its own usb-ot changes nothing: every reply is stock's. A function
contributes a pointer to its record and claims its endpoints:

```json
"contribute": [{"to": "ot_usb_functions", "order": 20, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_function", 0]]}],
"requires": ["core", "usb"],
"resources": {"names": ["usb:ep3-in"]}
```

The record is `struct ot_usb_function` (`#include "octatrack/usb.h"`):

| field | what |
|---|---|
| `abi` | `OT_USB_ABI` (2). A record built for `OT_USB_ABI_1` (usb 0.1's) ends before `enabled` and is always on |
| `interfaces` | how many interfaces it adds; usb-ot numbers them after mass storage's 0, in table order |
| `iad_class`, `iad_subclass`, `iad_protocol` | an interface association before them (class 0: none); with one in the build the device class becomes EF/02/01 |
| `endpoints` | its bits in the ENDPT* registers (`OT_USB_EP_OUT(n)`, `OT_USB_EP_IN(n)`): CLEAR_FEATURE and completions go by them |
| `descriptors(out, first, speed)` | writes its interface and endpoint descriptors (no association) for its first interface number `first`, at `speed` (`OT_USB_FS`, `OT_USB_HS`); returns their length. Called at the controller's init, once per configuration |
| `init()` | the controller's init, after the composition |
| `configured(speed)` | SET_CONFIGURATION: bring its endpoints up |
| `down()` | a bus reset, a session end (the cable pulled), and before `configured` |
| `set_interface(rel, alt)`, `get_interface(rel)` | its interface `rel` (0 = its first); a negative return STALLs. Without them alt 0 is the only one |
| `setup(pkt)` | a class or vendor request for it (by interface or endpoint, or any for the device): return >0 once it sent or ACKed |
| `irq(complete)` | its endpoints' completions, from the USB interrupt; clear the bits it takes in `OT_USB_ENDPTCOMPLETE` |
| `enabled()` | ABI 2. Once at the controller's init, before anything else of the function's: 0 leaves it out of this boot, with no interfaces, no association, no descriptors and none of the calls above; a null pointer is always on. Read an early setting here and latch what `descriptors` needs. usb-ot reads `interfaces` and `endpoints` after it, so a function whose interfaces follow a setting sets them here (its record is then not `const`); they are the same at both speeds |

usb-ot exports `ot_usb_speed`, `ot_usb_first_interface`, `ot_usb_flush`
(a bounded flush, then the completions cleared), `ot_usb_ack`,
`ot_usb_stall`, `ot_usb_send(len, data)` (EP0 data, at most wLength) and
`ot_usb_irq_off` / `ot_usb_irq_restore`. Memory the controller reads or
writes must be reached through `OT_USB_UNCACHED(p)`. EP0 is usb-ot's and
EP1 is mass storage's. `mods/usb-midi-ot` is the example: two interfaces
under an association, EP2 both ways. `mods/usb-audio-ot` is an
isochronous one: a UAC2 AudioControl and AudioStreaming interface (alt 0
and alt 1, through `set_interface` and `get_interface`), its clock's
requests through `setup`, and EP3 IN fed from core-ot 0.4's
`ev_frame_end`. What its stream carries (MAIN, MAIN+CUE, MASTER, TRACKS,
TRACKS+MAIN+CUE, or OFF) is an early card setting, `enabled()` reads it at
the controller's init, and with OFF it adds no interfaces.

`mods/usb-audio-in-ot` (usb-audio-in) adds a stream from the host to
usb-audio's function, into the inputs: a USB streaming input terminal, a
third interface with EP3 OUT, and EP3 IN marked as its implicit feedback.
It is an add-on rather than part of usb-audio because its DSP side needs the
DSP bus, which takes SPATIALIZER off the FX menus: without it usb-audio is
what it was. usb-audio imports its record `usba_in` weakly
(`"weak": ["usba_in"]`, `elekloader/sdk/include/octatrack/usbaudio.h`), and
asks it at `enabled()` how many channels the host sends (0, 2 or 4, its
early setting USB AUDIO / IN), then describes the stream and passes the IN
interface's alternate setting and the vendor request 0xC0/0x56 to it. The
add-on runs EP3 OUT from the DSP feed, below, and writes the samples over
the inputs on the DSP bus's `ev_dsp_rx`.

**The DSP feed (usb 0.3).** Each frame interrupt starts a chain of eDMA
transfers to the DSP; its last state, state 7 (0x40004bc0, eDMA channel 0's
interrupt, level 6), unmasks the frame interrupt. usb-ot holds that place
and runs the event `ev_dsp_feed` there (`void f(void)`, `"subscribe"`),
once a frame after the frame's stock transfers. A handler may call
`ot_dsp_feed(block, words)` once: one more transfer of `words` 16-bit words
(32, 64, ... 160) to DSP core 0, which lands in the frame's bank at + $320,
where an `ev_dsp_rx` handler finds it at `r6 + $320`. The unmask waits for
it. Write the block through `OT_USB_UNCACHED`, aligned to 16 bytes (the eDMA
reads in 16-byte bursts; `ot_dsp_feed` answers 0 for a block that is not);
the DSP reads each word with a stale top byte. A block stays in its bank until the next lands there, and
the banks alternate: a feeder that stops sends its "nothing" block to both.
One mod feeds: claim `dsp:feed`. The handlers run above the frame interrupt
and may interrupt it: no EMAC, few instructions. The feed is not USB's; USB
audio in is its first user.

The USB files of irpina/octabam2elemod v1.0 patch these places themselves
(the USB IO ones state 7 too), so the linker refuses usb-ot beside them.

### SRC machines (core 2.1, Digitakt mk1)

The Digitakt mk1 has four SRC machines: 0 ONESHOT, 1 WERP, 2 REPITCH and
3 SLICE, kept in a sound's byte +0x7E. From core 2.1 a mod can add one: it
contributes to the table `core_machines` a pointer to a descriptor of six
longs:

| offset | field | |
|---|---|---|
| +0 | id | its number, 4-127. Kits store it, so it is fixed for good: claim it as the resource `machine:<id>`. Taken so far: 4 NEIGHBOR, 5 DIGISLICER, 6 Digi Poly's POLY, 7 SOPHIE (also DT-FM 1.1.0 and older), 8 STRING, 9 DT-FM (from 1.2.0), 20-29 Digi Mono's (20-26 in use), 69 OB-1; pick another, and say which in your mod's README |
| +4 | name | its name in the machine menu and the SRC page's title (10 characters fit) |
| +8 | short | its 4-character name (the SRC page's `NAME: sample` title) |
| +12 | icon | an 11 x 7 Bitmap for the menu, in the stock icons' format, or 0 |
| +16 | params | the stock machine (0-3) whose 8 parameters it takes: their defaults on a switch, MIDI CC 16-23 and NRPN 0x80-0x87, the Randomize and Reload pages, the SAMP lookup of the sample browser |
| +20 | render | the machine it plays as: a stock one (0-3) in the audio render and in that machine's features elsewhere (SLICE's slice locks, its keyboard slice pages, its SRC page state); or its own id, for an empty voice window a mod fills |

```json
"contribute": [{"to": "core_machines", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_machine", 0]]}],
"resources": {"names": ["machine:30"]}
```

or, with the SDK, the same in one line: `"machines": [{"id": 30,
"descriptor": "my_machine"}]`.

With it, the menu lists the machine after the stock four (added ones by
id), with its name and icon; the setter takes it, and a loaded kit keeps
it (stock loads any machine past 3 as ONESHOT, and so does core for an id
no installed mod adds). The firmware gives any machine past 3 SLICE's SRC
page; from core 3.0 a machine describes its own instead ("Machine pages",
below). `core_track_machine[t]` (8 bytes) is each track's own machine as the
render last took it, for a mod whose machine renders as a stock one:
`core_machine(id)` returns an added machine's descriptor, or 0.

### Core 3.0 (Digitakt mk1)

Core 3.0 is core 2.1 and more: the same 39 sites with the same bytes, the
same events and tables, and every 2.1 symbol where 2.1 has it (2.1's code
is the start of 3.0's). A mod built for 2.1 links with 3.0 too, and builds
the same bytes it did with 2.1 apart from where the mods are placed.
`tests/test_sdk.py` checks this against the released core 2.1. What 3.0
adds patches nothing:
- **firmware locations as exports**, so a mod can name them instead of
  their addresses (below);
- **`core_machine_ui(id)`**, the page a machine describes (the
  machine-pages mod draws it: "Machine pages").

A mod that needs 3.0 says so in `resources`, which elekloader 0.4.0 and older
ignore:

```json
"resources": {"core": "3.0"}
```

The loader then refuses it beside an older core with *"needs core 3.0 or
newer"*, and an older loader with the imports it cannot resolve. Core 3.0's
files are on the [core-v3.0](https://github.com/elekloader/elekloader/releases/tag/core-v3.0) pre-release and in the
mod shop.

**Which core a build takes.** A builder (the app, the web page, the kit)
takes the newest core it has for the stock OS, which keeps all of every
older one: core 4.0 on the Digitakt mk1, core-dn1 4.0 on the Digitone, for
a selection that needs nothing from 3.0 too. Of the cores new enough for
every selected mod's `resources.core` (the catalog's `needs_core`), it
takes the newest whose RAM holds the mods ("The mods' RAM", below) and
that patches no place one of them patches
([CORES.md](CORES.md), "How a build picks one"). A core chosen by hand that
is new enough and takes the mods is kept.

### Firmware locations (core 3.0, Digitakt mk1)

Core 3.0 exports the firmware data and routines machine mods use as
absolute symbols, with each OS's value in its port. A mod that names them,
and patches no site of its own, builds for another OS version with no
change but a port entry with nothing in it. In C, `#include
"digitakt-mk1/core3.h"` (the SDK has it on the include path); in assembly
use the names as they are.

| name | 1.53 | |
|---|---|---|
| `fw_track_blocks` | 0x80001a18 | the render's block of each track: 32 Q31 samples, 128 bytes a track |
| `fw_render_machine` | 0x800018bc | the machine each track renders as, a byte a track |
| `fw_voice_params` | 0x80002794 | the machine's 8 parameters A-H, 8.8, 106 bytes a track |
| `fw_voice_note`, `fw_voice_vel` | 0x80001f28, 0x80001f18 | the trig's note (16.16) and velocity (8.8) |
| `fw_voice_start` | 0x80001228 | bit t: track t starts a voice this block |
| `fw_amp_env`, `fw_filter_env` (4.4) | 0x4199df54 | the FILTER envelope, despite the first name: phase +0, level +4, 12 bytes a track. Its level follows the filter page, not the sound |
| `fw_amp_level` (4.4) | 0x4199dd64 | the AMP envelope: phase +0 (2 attack, 1 hold, 0 decay), value +4 (negated Q31; in decay the level), 8 bytes a track; all 0 when idle |
| `fw_pitch_tab` | 0x4019b1c0 | 2^((i - 10752) / 2048) in Q29 |
| `fw_active_track` | 0x4197b6b4 | the active track, 0-7 |
| `fw_kit` | 0x4199dc44 | -> the UI kit: track t's sound at +0x20 + 0xa2 t, its machine at +0x7e |
| `fw_slice_layout` | 0x4197cf5c | SLICE's SRC page layout |
| `fw_set_param` | 0x400771e8 | `set_param(value, track, slot)`: a knob's path into the engine |
| `fw_bitmap_vt` | 0x401b73b4 | a Bitmap's vtable (an icon's first long) |
| `fw_fillrect`, `fw_framerect`, `fw_textf`, `fw_font5`, `fw_blit` | | drawing, as `mods/core/fw.s` lists them |
| `fw_op_new` | 0x400d4180 | the firmware's heap |

Each 1.54 value was found by the code that uses it (the render's
locations are the same in both; the rest moved), and is in
`mods/core/mod.json`'s port.

### Firmware locations (core-dn1 3.0, Digitone mk1)

core-dn1 3.0 is core-dn1 2.3 and the firmware locations Digitone mods use,
as exports. It has the same code, sites, tables and symbols, so every mod
built for 2.x links with it as before (`tests/test_sdk.py` checks it
against the released 2.3). A mod that names only these and core-dn1's
tables, and patches no site of its own, builds for 1.43 and 1.44 with an
empty port entry, `"ports": {"1.44": {}}`; it says it needs 3.0 with
`"resources": {"core": "3.0"}`. In C, `#include "digitone-mk1/core3.h"`. It
also declares core-dn1's descriptors (`struct core_param`, `core_page`,
`core_projdata`, `core_menu_item`) and `core_page_open` and
`core_page_shown`. In assembly, use the names as they are. A build takes
the newest core-dn1 for every selection ("Core 3.0" above), so a mod built
for 2.x builds with it too.

| name | 1.43 | 1.44 | |
|---|---|---|---|
| `fw_voice_pitch` | 0x41391f80 | 0x41392f80 | each voice's pitch word, the note << 16 (`ev_voice_on`) |
| `fw_voice_params` | 0x800034c4 | the same | the render's copy of each voice's sound: slot k of voice v at +18 + 158 v + 2 k, 8.8 |
| `fw_voice_len` | 0x80003f14 | the same | each voice's length left, in timeline units (0: none) |
| `fw_gate_off` | 0x80001f74 | the same | bit v: voice v was released in the last block |
| `fw_timeline` | 0x80004614 | the same | the render's timeline: 5,400,000 units a 16th, at any tempo |
| `fw_transpose` | 0x80003fc4 | the same | the transposition, then each track's (+4 + 4 t) |
| `fw_lfo_state` | 0x419ea314 | 0x419eb314 | each voice's LFOs, 0x50 bytes a voice: the destination slot at +0x40, the modulation at +0x44 |
| `fw_ev_alloc`, `fw_ev_free`, `fw_ev_queue` | 0x400ffd7e, 0x400ffdb4, 0x400fff04 | 0x400ffff2, 0x40100028, 0x40100178 | the note queue: an event, freeing one, queueing one at a time on the timeline |
| `fw_lock_alloc`, `fw_locks_free`, `fw_nodes_free` | 0x400ffd2e, 0x419ed230, 0x419ed234 | 0x400fffa2, 0x419ee230, 0x419ee234 | its p-lock lists, and the free lists of those and of its times |
| `fw_kit` | 0x4138e220 | 0x4138f220 | -> the active kit: track t's sound slot k at +0x2c + 326 t + 2 k |
| `fw_slot_ids` | 0x40528644 | 0x40529644 | each sound slot's parameter id |
| `fw_str_amp`, `fw_str_empty` | 0x401d63c3, 0x401ddbcd | 0x401d6793, 0x401ddf9d | "Amp", and the empty string a parameter record's +60 names |
| `fw_fillrect`, `fw_framerect`, `fw_textf`, `fw_font5`, `fw_blit` | | | drawing, as `mods/core-dn1/fw.s` lists them |
| `fw_op_new` | 0x400e944c | 0x400e96c0 | the firmware's heap |
| `fw_voices` (3.1) | 0x80004110 | the same | the render's copy of the DSP's eight voices this block: 32 samples a voice, Q1.31, 128 bytes apart (`ev_render_voices`) |
| `fw_voice_track` (3.1) | 0x80003f8c | the same | each voice's track (an idle voice reads 0) |
| `fw_gate_on` (3.1) | 0x80001f70 | the same | bit v: voice v started in the last block |
| `fw_active_track` (3.1) | 0x41367ce0 | 0x41368ce0 | the active track, 0-3 the synth tracks |
| `fw_params`, `fw_uirecs` (3.1) | 0x4018d104, 0x4136b9fc | 0x4018d454, 0x4136c9fc | the parameter records (60 bytes an id) and their UI records (84 bytes an id) |
| `fw_tempo` (3.2) | 0x40241c94 | 0x40242094 | the tempo the sequencer runs at, x 120 (87.0 BPM: 10440); the timeline moves twice this every block |
| `fw_font_label`, `fw_font_title` (3.2) | 0x4022eb58, 0x4022dc88 | 0x4022ef58, 0x4022e088 | the stock parameter pages' fonts, for `fw_textf`: their labels (FREQ, RESO; capitals 4 x 5) and their title bar (6 pixels, upper and lower case); `fw_font5` is the 3 x 5 one their value boxes use |
| `fw_memcpy`, `fw_memset`, `fw_memchr` (3.3) | 0x400fb864, 0x400fb8ac, 0x4013bfc4 | 0x400fbad8, 0x400fbb20, 0x4013c238 | the firmware's newlib: `memcpy(dst, src, n)`, `memset(p, c, n)`, `memchr(p, c, n)` |
| `fw_strcmp`, `fw_strncmp`, `fw_strchr`, `fw_strncpy` (3.3) | 0x4013cb44, 0x4013cffc, 0x4013c9d8, 0x4013d0ec | 0x4013cdb8, 0x4013d270, 0x4013cc4c, 0x4013d360 | and its strings' |
| `fw_crc32` (3.3) | 0x4010388c | 0x40103b00 | zlib's `crc32(crc, p, n)` |
| `__ashldi3`, `__lshrdi3`, `__ashrdi3` (3.3) | 0x40136ff8, 0x40136fa8, 0x40137048 | 0x4013726c, 0x4013721c, 0x401372bc | libgcc's 64-bit shifts, under their own names (below) |
| `fw_textbox` (3.3) | 0x400de0b8 | 0x400de32c | `textbox(bmp, font, x, y, align, deco, template, fmt, ...)`: clears a box as wide as `template`, then draws `fmt` left (0), centred (1) or right (2); what the stock menus draw values with |
| `fw_transport` (3.3) | 0x4138e208 | 0x4138f208 | the transport, a long: 0 stopped, 1 playing, 2 paused |
| `fw_pattern` (3.3) | 0x4138e214 | 0x4138f214 | -> the active pattern's data: track t at +976 t, its step words at +2 s (bit 0 a note trig, bit 1 a lock trig), NOTE +0x3c0, the per-track length +0x3c5 (big-endian), the keyboard's ROOT +0x3cb and SCALE +0x3ce (`core3.h`'s `FW_TRACK` macros) |
| `fw_project` (3.3) | 0x419efde0 | 0x419f0de0 | -> the project |
| `fw_voice_locks` (4.2) | 0x4009bec8 | 0x4009bee8 | `locks(voice, list, fw_voice_params)`: a p-lock list into a starting voice, as the render puts a step's (`ev_voice_ready`) |
| `fw_voice_locked` (4.2) | 0x431f16b4 | 0x431f26b4 | each voice's slots that locks set as it started, 3 longs a voice: its next note of the same sound loads them from the sound again |
| `fw_param_uirec` (4.2) | 0x400899c4 | 0x400899e4 | `uirec(id)`: a parameter's UI record as the pages use it; bit 0 of its first long: it takes no p-locks |
| `fw_brain_key` (5.0.1) | 0x40016fc0 | 0x40016fc0 | `key(brain, event)`: the stock key dispatch, where `ev_key` hands a key on; a handler may pass it an event of its own (a copy of its own, +12 the key and +16 the flags changed) to replay a key or a combo |
| `fw_sound_load` (5.0.1) | 0x4001d710 | 0x4001d710 | `load(kit, sound, track)`: the kit (the project + 0x250) puts a 0x146-byte sound on a track; `ev_sound_load` sees it |
| `fw_midi_chan` (5.0.1) | 0x41367d30 | 0x41368d30 | MIDI CONFIG > CHANNELS: track t's channel (0-15), a long, t 0-3 the synth tracks |
| `fw_pool_sounds` (5.1) | 0x4135d74a | 0x4135e74a | the project's pool sounds, 0x146 bytes each: what a step's sound lock plays (a note event's +0x2c) |
| `fw_patterns` (5.1) | 0x407fc414 | 0x407fd414 | the 128 patterns, live, 0x1611d bytes apart: `fw_pattern` points at one |

A name marked 3.1, 3.2, 3.3, 4.0, 4.1, 4.2, 5.0.1, 5.1 or 5.2 needs that core-dn1 (`"resources": {"core": "3.1"}`,
`"3.2"`, `"3.3"`, `"4.0"`, `"4.1"`, `"4.2"`, `"5.0.1"`, `"5.1"` or `"5.2"`). Core-dn1 5.0.1's calls (`core_midi_receive`,
`core_pool_load`, `core_mutes`, `core_mute_set`) and its event `ev_seq_midi` are in core3.h's 5.0.1 section and
mods/core-dn1/README.md.

gcc calls libgcc's `__ashldi3`, `__lshrdi3` and `__ashrdi3` for a 64-bit value shifted by a
variable count, and a mod links no libgcc. core-dn1 3.3 and newer export the firmware's
copies under those names, so such calls link with nothing more in the mod, which must not export
these names itself (rule 8; *"... both export __ashldi3"*). With an older core, a mod brings its
own.

Each 1.44 value was found by the code that uses it, which is the same in
both versions but for the addresses in it. The routines marked 3.3 were also called
with random arguments on both versions' images, against Python's (`memcpy`
to `crc32`, 300-2304 calls each). A routine was found by its own
code and compared to its end; data was found through every piece of code
that names it. The render's SRAM is where it was, and the RAM moved by
0x1000. The values are in `mods/core-dn1/mod.json` and its port. The names
are the Digitakt's (above) where they mean the same.

### Firmware locations (core-mc 0.2, Model:Cycles)

core-mc exports the firmware locations Model:Cycles mods use
(`mods/core-mc/fw.s`). A mod that names them says it needs 0.2 with
`"resources": {"core": "0.2"}`, and a build with 0.1 refuses it (*"needs
core 0.2 or newer"*). 0.2 has 0.1's code, sites, tables and symbols, so a
mod built for 0.1 links with it as it did with 0.1. In C,
`#include "model-cycles/core.h"`; in assembly use the names as they are, with
`model-cycles/core.inc` for the constants. `examples/track-marker-mc` is
the smallest mod that uses them.

| name | 1.13 | |
|---|---|---|
| `fw_project` | 0x400cf866 | `project()`: the Project singleton, or 0 |
| `fw_project_tracks` | 0x4000eb90 | `project_tracks(project)`: its track selection |
| `fw_selection_active` | 0x40012412 | `selection_active(selection)`: the active track, 0-5 (core.h's `fw_active_track()` walks the three) |
| `fw_ui_states` | 0x400cf9a8 | `ui_states()`: the UIStates singleton |
| `fw_value_shown`, `fw_trig_held` | 0x4006b704, 0x4006b736 | `(ui_states)`: a parameter's value is on screen; a trig is held, so knobs edit its locks |
| `fw_key_held` | 0x4007faf4 | `key_held(code)`, logical codes: FUNC 1, TRACK 2, RETRIG 4 |
| `fw_kits` | 0x409c9c80 | the 96 patterns' kits, 7094 bytes each: the six track sounds at +28, the pool of 64 at +694, 100 bytes a sound; a sound's machine is its byte +38 |
| `fw_play_kit` | 0x800017e4 | -> the kit the audio side plays, the current pattern's working copy |
| `fw_fill` | 0x400710c6 | `fill(bmp, x0, y0, x1, y1, colour, step)`; y = 0 is the bottom row |
| `fw_text` | 0x40071a04 | `text(bmp, font, x, y, flags, fmt, ...)`: flags 0 from x on, 2 centred on x |
| `fw_font_make`, `fw_font_drop` | 0x40072260, 0x40072080 | a font object from glyphs, and undoing it |
| `fw_font_small`, `fw_font_medium` | 0x40140ab0, 0x4014120c | glyphs, 5 x 9 and 7 x 9 pixels |
| `fw_view_redraw` | 0x40076bee | `view_redraw(view)`: the screen draws the view again |
| `fw_fs_mounted`, `fw_fs_lock_word`, `fw_running_task` | 0x40f07cf4, 0x40fe6df0, 0x422fef30 | the +Drive's file system: mounted, its lock (+0 the task that holds it), the running task |
| `fw_fs_lock`, `fw_fs_unlock` | 0x40001cc4, 0x40001df6 | `(&fw_fs_lock_word)`. The lock lets its holder in again but does not count, so an inner unlock frees it |
| `fw_fs_entry` | 0x4007de78 | `fs_entry(inode, h)`: h = {inode, id, size, inode word 16}; 0 for a file, -1 otherwise |
| `fw_fs_read` | 0x4007baaa | `fs_read(buf, len, fh)`: fh = {inode, position, -, open}; the bytes read, or -1 |
| `fw_fs_find_id`, `fw_fs_ids` | 0x4007dc30, 0x401fb8a4 | the files by id: `{id, inode}` pairs sorted by id, and the index of an id's pair, or -1 |

Call them from the UI task (`ev_tick`, `ev_draw`, `ev_key`, `ev_enc`), and
the file system under its lock.

### Boot (core-mc 0.3, Model:Cycles)

`ev_boot` runs a mod's work once at boot, before the OS starts. `.boot`
copies the mods' RAM image and clears their `.bss`, then calls each
`ev_boot` handler (`void f(void)`, in `order`), then the two stock calls it
replaced (the SRAM copy and the OS's `.bss` clear). A handler runs:
- in supervisor mode, with interrupts off and the data cache off;
- before any firmware routine may be called, so it calls none;
- before the OS clears its own `.bss`, so it writes only the mods' RAM.

It is the place to fill tables the OS reads while it starts, such as a
companion's machine tables. A mod on `ev_boot` says
`"resources": {"core": "0.3"}`. `examples/boot-marker-mc` is the smallest:
it writes a word at boot and draws a square in the bottom-right corner once
the word is there.

**The caches.** The Model:Cycles' bootstrap leaves the instruction and
branch caches on (CACR 0x0008c000), and they do not see the copy `.boot`
makes, so code the copy wrote could run from stale lines. `.boot`
invalidates both (`BOOT_CACR`, 0x000cc100, the bootstrap's own value)
before it calls any handler.

0.3 keeps 0.2's sites, tables, exports and `.run`, with `core_boot_init`
added at the end of `.run`; its `.boot` is 0.2's with the invalidation and
the call inserted.

### Events and std1 (core-mc and core-ms 0.5, Models)

core-mc 0.5 and core-ms 0.5 add the firmware's moments as events, at 24
more sites each (`mods/core-mc/events.s` and `../core/render.s`, built by
both cores with each Model's addresses), and the standard events (std1)
through a `std` map, so a std1 mod links on both Models as on the
Digitakt mk1, the Digitone mk1, the Rytm and the A4. Each Model:Samples
address is its own, read in its image (twin.py, then the code compared);
the two images are not one shift apart. A mod on them says
`"resources": {"core": "0.5"}`; `model-cycles/core.h` has the prototypes.
Handlers get the routine's own arguments; one that may take returns
nonzero.

| event | when | context |
|---|---|---|
| `ev_boot_ui()` | the init task's end: the working project loaded, before the UI task starts | init task |
| `ev_idle()` | over and over where the init task spun (`bra .`) | init task, never block |
| `ev_usb(configured)` | the USB stack configured (1) or dropped (0) the device | its callbacks |
| `ev_seq_tick()` | each sequencer tick, playing or not (about 300 a second in digiemu) | interrupt |
| `ev_pattern_switch(seq)` | the sequencer takes up a pattern: `*(uint32_t *)(seq + 0x77f2) & 0x7f` | UI task or interrupt |
| `ev_midi_in(msg, len, source)`, may take | every message the MIDI task dispatches; source 8 or 0x10 DIN, 2 or 4 USB | MIDI task |
| `ev_midi_cc(track, cc, value, flags)`, may take | a CC at the CC router, before the stock applies it | MIDI task |
| `ev_midi_pc(channel, program, flags)`, may take | a program change | MIDI task |
| `ev_midi_out(len, buf, port)`, may take | each send, and each real-time byte as `(buf, 1, -1)` | the sender's |
| `ev_view(op, container, a, b)` | before the view stack changes: 0 push, 1 replace, 2 pop | UI task |
| `ev_mute(this, track, muted)` | before a track's mute changes (FUNCTION + a pad, the mute CCs) | UI or MIDI task |
| `ev_key_leds(mgr, container)` | each LED frame, before the views' | UI task |
| `ev_settings(menu)` | SETTINGS > Device Config is built (at boot), after its last row | UI task |
| `ev_voice_on(voice, track, event)` | a full trig starts a track's voice (voice = track, 0-5) | the render: interrupt |
| `ev_render_in()`, `ev_render_out()` | the audio render's entry and exit (1500 a second) | interrupt |
| `ev_param_turn(view, id, delta, knob)`, may take | a parameter page's knob, before the edit; delta the stock's step (8.8) | UI task |
| `ev_param_set(this, id, value, track, send)` | a sound parameter set (knobs, CCs), value 8.8 | UI or MIDI task |
| `ev_project_new(project)` | the working project was made a new one | UI or job task |

`id` is the index into the firmware's parameter table (the Cycles' 76
rows, the Samples' 50). `knob` is the knob's encoder number less one, the
number std1's `ev_enc` gives it (`model-cycles/keys.h`).
`fw_led_set(mgr, led, state, 0)` sets an LED: state 2 lit, 1 dark; the
Models' LEDs have one colour. The render events run before the render
saves the EMAC and after it restores it: a handler must not use it.

The Models' SETTINGS menu (the Config Menu) is a list of submenu views,
each a page with an icon, not a list of rows: a row there would need a view
of its own. Device Config is the one submenu built of rows (std::function
MenuItems, as the Digitakt mk1's SETTINGS), so `ev_settings` and
`core_setting_add` put a mod's rows at its end.

std1 (`"events": "std1"`): the map sends `ev_boot` (Model:Cycles only),
`ev_boot_done` (`ev_boot_ui`), `ev_idle`, `ev_tick`, `ev_crash`, `ev_draw`,
`ev_key_leds`, `ev_settings`, `ev_view`, `ev_param_turn`, `ev_midi_cc`,
`ev_midi_pc`, `ev_seq_tick`, `ev_render_in` and `ev_voice_start`
(`ev_voice_on`) to the native tables, and `ev_key`, `ev_enc`, `ev_usb`,
`ev_pattern`, `ev_mute`, `ev_param_set`, `ev_project`, `ev_midi_in`,
`ev_sysex_in` and `ev_midi_out` to `std_` tables that `std.c`'s thunks walk
from core's own handlers, and `ev_mode`, `ev_voice_end` and `ev_clip` to
`std_` tables that `stdext.c` walks, at 15 sites of `stdext.s`
(`model-cycles/ui.h` has their numbers):
- `ev_mode`: grid recording (`MODE_GRID_REC`) and live recording
  (`MODE_LIVE_REC`), the UI state's bytes compared at each tick, so a mode
  set and cleared within one tick is not heard. The Models have no song
  mode or step recording;
- `ev_voice_end(voice)`: in the audio interrupt, at the render's call, for
  a started voice whose track's gate ends in that block (its trig's length
  ran out, a live note off, or the sequencer stopped every track), or
  before a started voice starts again. Each start gets one end; a trig with
  an endless length ends only at the next start;
- `ev_clip(pre, c)`: at the entries of the clipboard's routines, in the UI
  task: pattern (with its kit) copy, paste and clear, from FUNC + RECORD /
  STOP / PLAY, the PATTERN-held selection (once per pattern) and SETTINGS >
  PATTERN > CLEAR; in grid recording the active track's sequence, its page
  (PAGE held) and the held trigs (copy and paste); a track's sound (TRACK
  held). Before (pre 1) a handler's nonzero takes the operation: stock does
  nothing and shows nothing. After (pre 0) only when it acted. An undo (the
  same key again, when stock's one-step history undoes) brings neither.

Not mapped:
- `ev_boot` on the Model:Samples: its core has no `.boot` hook, and one
  would change 0.4's `.boot` (the call sits between the copy and the SRAM
  copy; the Samples' bootstrap's caches were not read);
- `ev_seq_midi`: no MIDI tracks. The tracks' own note sends (the audio
  interrupt's record for the note-out task, which core-ar2 reports on the
  Rytm) are not hooked.

The device numbers are in `model-cycles/keys.h` (the keys, the 16
encoders, `CORE_TICK_HZ`), `leds.h`, `params.h`, `ports.h` and `ui.h`, the
same on both Models; the helpers `core_redraw`, `core_post`, `core_timer`,
`core_setting_add`, `core_px`, `core_fill`, `core_text` (the small font,
9 rows, 6 pixels a character) and `core_blit` are std1.h's.
`examples/std-check-mc` subscribes to each, and builds for both Models.

### Machine pages (core 3.0 and machine-pages, Digitakt mk1)

Every machine mod used to hook the SRC page itself (its layout, labels,
value texts, knob graphics and ranges), the LFO page's names and the
render point after playback, so no two could be in one build. The
`machine-pages` mod (`mods/machine-pages`) owns those places once and
answers each from what a machine describes. A descriptor goes on past
its six longs with a tagged tail, which core 2.1 does not read:

| offset | field | |
|---|---|---|
| +24 | tag | 0x55493330, `"UI30"` |
| +28 | ui | its page, a `struct cm_ui` |

The page (`struct cm_ui`, 336 bytes; `digitakt-mk1/core3.h`):

| offset | field | |
|---|---|---|
| +0 | abi | `cm_ui_v3`, which machine-pages exports: the machine links only beside it; `cm_ui_v31` for a page with a knob that draws itself (`CM_DRAW`), which only machine-pages 1.1 and newer export; `cm_ui_v32` for a page with extra values (below), machine-pages 1.2 and newer; `cm_ui_v33` for one whose extra values have MIDI CCs, 1.4 and newer |
| +4 | page_from | the stock machine whose SRC page it copies (byte): 3 SLICE, 0 ONESHOT |
| +5, +6 | | 0 |
| +8 | group | the LFO page's group for its parameters, or 0 for the stock one |
| +12 | on_switch | `void f(int track, int from, unsigned char *sound)`, called on the UI task when a track of the kit turns to the machine (the machine menu switches as its cursor moves), or 0 |
| +16 | knob[8] | A-H, 40 bytes each |

A knob (`struct cm_knob`); a 0 field is the stock one:

| offset | field | |
|---|---|---|
| +0, +4 | name, lname | its label on the SRC page, and its long name (the pop-up) |
| +8, +12 | lfo, lfo_long | its names on the LFO page: the DEST box's, and the DEST list's (0: name and lname; a blank knob reads "Unused") |
| +16 | look | the parameter id whose UI record and graphic it borrows (byte): how a turn moves it, its knob |
| +17 | flags | 1 blank (it shows and turns nothing), 2 the range min-max, 4 the default def, 8 knob D is not a sample (turning it does not open the sample list; from machine-pages 1.3, SRC keeps a one-page machine's page instead of stepping to the empty waveform view), 16 the machine draws the knob's graphic (`draw`; a `cm_ui_v31` page: on a `cm_ui_v3` page the stock graphic is drawn, and +36 is not called) |
| +18 | cc | on an extra value of a `cm_ui_v33` page: the MIDI CC that sets it (below); else 0 |
| +19 | | 0 |
| +20, +24, +28 | min, max, def | 8.8 |
| +32 | fmt | `int f(char *buf, int value, int ctx, int machine)`: its value's text into buf, returning nonzero (0: the stock text). ctx 0 is the value under a turning knob, about 5 characters; 1 the pop-up, up to 15 |
| +36 | gfx | `int f(int value)`: the value its graphic shows, from the one the firmware gives it (both 8.8) |
| +36 | draw | with flag 16 on a `cm_ui_v31` page, in gfx's place: `int f(void *bmp, int x, int y, int value, int flag)` draws the knob's graphic into the page's Bitmap, in x + 1 to x + 17 and y to y + 16 (y = 0 is the bottom row), from its value (8.8), and returns nonzero; 0 draws the stock graphic. flag is the firmware's, for a stock drawer it calls |

**A graphic that reads another knob (machine-pages 1.5).** Inside a
knob's `gfx` or `draw`, `int cm_src_shown(int k)` gives value k (0-7 the
knobs, 8-14 the extras) of the sound the page shows, 8.8, as the page
shows it: a held step's lock, a sound lock, or the sound's own. That's the
value the sibling knob's own graphic is drawn with. It gives `CM_NO_VALUE`
outside a graphic call, for a k the page has no value for, or when no page
view draws the knob; draw a default then. A machine that calls it links
only beside machine-pages 1.5 and newer. `examples/linked-knobs` draws its
SHAPE knob as a ramp or a pulse by its FORM knob:

```c
static int32_t draw_shape(void *bmp, int32_t x, int32_t y, int32_t value, int32_t flag)
{
    int32_t form = cm_src_shown(2);                     /* knob C, as the page shows it */
    if (form == CM_NO_VALUE)
        return 0;                                       /* the stock graphic */
    ...
}
```

In assembly `digitakt-mk1/core3.inc` has `CM_MACHINE`, `CM_UI` and
`CM_KNOB`; digineighbor 0.7, digislicer 2.3 and SOPHIE's core 3.0 build use
them. `examples/sine-machine` is a whole machine in C to start from: a sine
the trig's note plays and a SHAPE knob folds, its page, its icon, and no
firmware address, so its 1.54 port is empty. A machine with a page needs
core 3.0 and machine-pages:

```json
"machines": [{"id": 30, "descriptor": "my_machine"}],
"requires": ["core", "machine-pages"],
"resources": {"core": "3.0"}
```

Which machine a site answers for: the SRC page's sites, the machine whose
layout the page asked for last (it asks with its track's machine before it
draws or turns a knob); a range, the machine of the sound the parameter
belongs to; the LFO page, the active track's machine. A parameter id is a
knob by the ids of the stock machine the page copies (`0x6c + 8 page_from`
onwards, A-H), or else of its params machine (the ids MIDI, the LFOs and
Randomize use).

**The render event.** machine-pages declares `ev_render_voices`,
`void f(int *blocks)` with `blocks` = `fw_track_blocks`, called after
playback has written every track's block and before the overdrive
(0x40077fba): order 10-49 for a machine that makes a track's sound
(SOPHIE: 20), 50-89 for one that takes or changes sound already made
(NEIGHBOR: 60).

**Extra values on a second page (machine-pages 1.2).** A page that names
`cm_ui_v32` is a `struct cm_ui32` (624 bytes): the `struct cm_ui` above, then
`extra[7]` (+336, knobs as above; each needs flags 2 and 4, min 0, max
0x7F00 and a `look` below 164), `page_count` (+616, 1 or 2) and `pages`
(+620, `struct cm_src_page[page_count]`, 16 bytes each: a title, eight
bytes, each a value 0-14, 8-14 being `extra[0-6]`, or 255 for a blank knob,
then `stock`, a byte whose bit k (`CM_SRC_STOCK(k)`) makes byte k a stock
parameter's id instead, and three zero bytes). A stock knob is one of the
sound's own parameters, the filter's (ids 30-43), the amp's (44-51) or the
LFOs' (52-69), shown on this page too: the firmware's own knob, with its
label, range, locks, LFO and saving; the page's copy, clear and paste take
it with the rest. Any other id refuses the machine's page. SRC flips
the track's page. Only a machine whose params machine is 3 (SLICE's bank)
can have them. They are the sound's slots 46-52, the seven the firmware
leaves unregistered, as parameter ids 164-170: they lock, the LFOs reach
them from their stock DEST list, Randomize and copy/clear/paste take them,
and a sound with them saves as version 4 of the 160-byte record (machine-pages
packs it; the firmware alone cannot read it back). In the render task
`cm_src_value(track, k)` is value k after locks and LFOs. machine-pages
claims `soundslot:46` to `soundslot:52` for them.

**MIDI CCs for the extra values (machine-pages 1.4).** A page that names
`cm_ui_v33` is a `struct cm_ui32` whose extra values may each give `cc`
(+18), the CC that sets the value on the machine's tracks, on the track's
channel. It is clamped to the value's range, as knobs A-H are from 1.3.
Knobs A-H keep their stock CCs, 16-23, and give none. A CC given twice,
or one that MIDI or a stock parameter of a track already uses, refuses
the page. Those left are 8, 9, 11, 12, 24-31, 35-37, 39-59, 64-69, 89-92
and 111. FX, the MIDI tracks and other machines keep the stock answer.
NRPNs and sending a value's CC out are not given. The PARAM fixture
(`tests/fixtures/digitakt-src-parameters`) gives its extras CC 24-30:

```c
.extra = { { .name = "P9", .look = 134, .flags = CM_RANGE | CM_DEFAULT,
             .max = 0x7f00, .cc = 24 }, ... },
```

In assembly, `CM_KNOB cc=24`.

**Sound slots on the Digitakt mk1.** A sound has 53 slots (+0x14, s16);
stock parameters use 1-45. Slot 0 is no parameter's (an LFO's "no
destination" is index 0) and is kept for a machine's own id: no extra
value goes there, and version 4 carries it raw. Slots 46-52 are
machine-pages' (above). No other slot is free.

What it took, and what each port was checked against, is in
`mods/machine-pages/README.md`. A machine that keeps hooking the page
itself (core 2.1's way) still links with core 3.0, but not beside
machine-pages, whose sites it overlaps.

### Parameter slots (core-dn1 2.1, Digitone mk1)

A Digitone mk1 parameter is an id (0-181) with a 60-byte record; the knob
code, its pop-up, its value text, its p-locks, copy and paste all go through
the id. A mod can add ids 182-191 (core-dn1 5.1; 182-184 from 2.1): core
raises the firmware's id bounds (58 of them) and puts the records right after
the stock ones, so the stock UI handles them as its own. The mod contributes to the
table `core_params` a pointer to a descriptor:

| offset | field | |
|---|---|---|
| +0 | id | 182-191 (182-184 before 5.1): claim it as the resource `param:<id>` |
| +4 | group | the page group: 1 Amp, 2 Filter, ... (a sound page's, for a sound parameter) |
| +8 | slot | the sound parameter it edits (0-78): a slot no stock parameter of that kind uses, e.g. 26 on a synth track. The linker claims it for the mod as `soundslot:<slot>` (below). `CORE_SLOT_LANE` (-1, core-dn1 5.1) keeps the values in core instead ("Lane parameters", below) |
| +12, +16, +20 | min, max, default | 8.8 fixed point, as the slot holds them |
| +24 | flags | 0 |
| +28 | cc | MIDI CC (MSB << 16 \| LSB), or -1 for none |
| +32, +36, +40 | | -1, -1, 0 |
| +44, +48, +52 | name, group name, short name | the pop-up's `Name=value`, and the knob's label |
| +56 | format | `void f(int value, char *buf)`: the value's text |
| +60 | | the firmware's empty string: `fw_str_empty` (core-dn1 3.0), `0x401ddbcd` in 1.43 |
| +64 | look | the stock parameter whose knob it borrows (graphic, how a turn moves the value, scale), or 0 for PTIM's (24): a plain knob in whole steps |
| +68 | lane flags | a lane's (5.1): `CORE_LANE_NOLOCK` for a value per track that takes no p-locks |

To put it on a stock page's empty box, contribute a `core_knob` (core-dn1
5.1; "Lane parameters, knobs on pages and TRIG's second page" in
ADAPTING.md), or give it a page of its own ("Mod pages", below).

**Sound slots are scarce.** A Digitone sound is 79 slots, and only three hold
no stock parameter: 0, 26 and 65 (no knob, 0 in every factory sound, no effect
on the sound). Slot 0 is also where an LFO with no destination points. The
machines mod keeps a sound's machine in slot 0; digitables' TBL and SPD are 26
and 65. A mod that keeps anything in a sound slot claims it as the resource
`soundslot:<slot>`, and the linker refuses two mods that claim the same one. A
parameter slot claims its own: the linker reads the slot from the descriptor
(+8, from the mod's bytes or, where the file shares them with the firmware, the
stock image), so a mod whose file says nothing, such as digitables 1.3, claims
26 and 65 all the same. The device profile names the table and the offset
(`slot_claims`).

Core-dn1 2.1 owns these sites too (`mods/core-dn1/mod.json`): the boot call
at 0x40000538 now goes to `core_dn_boot`, which moves two small tables from
0x4018fbac (and 0x4000820a, 0x4000821a and 0x4000b154 follow them) and
installs the records; 0x400899c8 and 0x400899e6, the UI record lookups; and
every `cmpi.l #182`, `cmpi.l #181` and `cmpa.l` id bound but the three loops
over the stock records (0x400078c2, 0x40030f10, 0x40082d6e).

### Mod pages (core-dn1 2.1, Digitone mk1)

A Digitone mk1 parameter page (SYN1's two, AMP's two, ...) is a 44-byte
record: a short and a long title (char pointers; the long one heads the
screen), its eight knobs' parameter ids (0 is an empty box) and a kind (9 for
a sound's page). The firmware has 26, indexed 1-26 and found through one
routine (0x40089a2c); each page key's view keeps the indices of its pages in
a list and steps through them when the key is pressed again. From core-dn1
2.1 a mod can add pages 27-30: it contributes to the table `core_pages` a
pointer to a descriptor, in writable data:

| offset | field | |
|---|---|---|
| +0 | idx | 27-30: claim it as the resource `page:<idx>` |
| +4 | after | the stock page it follows in its key's list: 9 (AMP's second page) makes it AMP's third |
| +8, +12 | short title, title | the title heads the screen, with the page count ("Table (3/3)") |
| +16 | ids | the eight knobs' parameter ids, A to H; 0 is an empty box. Stock ids or a mod's parameter slots |
| +48 | kind | 9 |
| +52 | view | 0: core writes the key's view here when the firmware builds it |
| +56 | pos | core writes the page's place in that view's list |

The stock UI then shows the page, with its key's other pages, and draws,
turns and p-locks its knobs as its own. `int core_page_open(void *brain,
void *event, int key, descriptor *page)`, called from an `ev_key` handler
with its brain and event, opens it: it presses and releases the page's key
(AMP is 24) through the stock key dispatcher until that key's view shows the
page, and returns 0 if the view was never built: from a Mod Menu entry,
say (below). `int core_page_shown(void *brain, descriptor *page)` is 1
while the page is on screen with nothing (a menu, a browser) over it.

From core-dn1 5.2, `int32_t core_page_list(int32_t first, const int32_t *list,
int32_t n)` gives a page key another list of pages for a while: the key
whose stock list starts with page `first` (SYN1 2, SYN2 4, FLTR 6, AMP 8,
LFO 10) steps through `list[0..n-1]` instead, stock pages or mod pages, and
heads the screen with their titles; `n` 0 puts the stock list back. A list
is never longer than the stock one (with the mod pages core put in it), and
the page shown goes back to the first when it is past the new end. Call it
from the UI task (`ev_tick`, `ev_key`), set `ev_tick`'s redraw flag after a
change, and keep one mod per key: the last call wins. A mod page that only
such a list shows takes an `after` no stock list holds (-1). It returns 0
while the key's view is not built yet. machines-dn1 uses it to show an SDK
alpha machine's pages behind SYN2 in place of FM's envelope page, whose
graphs are drawn for page 4 whatever its knobs.

Core-dn1 2.1 owns two more sites, by jmp at their entries: 0x40089a2c, the
page record lookup (`core_page_rec`), and 0x40044490, the routine each
view's constructor gives its page list to (`core_view_init`; from 5.2 it
also notes the view for `core_page_list`).

### Project data (core-dn1 2.1, Digitone mk1)

A Digitone mk1 project is saved as one block, `projectStorage_v14_t` (2782212
bytes): the OS serializes the project in RAM into a storage buffer and
writes that buffer to the project's slot on the card, to the temp area, or
keeps it as its working copy; a load reads a slot into a buffer and
deserializes it. The block starts with a header (0xBEEFBACE, version 14, the
name, ...) whose fields end at +0x1c, and its first record is at +0x200: the
bytes between are written and read with the rest, and the OS neither fills
nor reads them.
From core-dn1 2.1 mods keep data there. A mod contributes to the table
`core_projdata` a pointer to a descriptor:

| offset | field | |
|---|---|---|
| +0 | tag | four characters: claim it as the resource `projdata:<tag>` |
| +4 | size | bytes, a multiple of 4. From core-dn1 4.2, with bit 31 set (`CORE_PROJDATA_VARIABLE`), a block that saves only what it holds: the rest of size is the most it may hold, and the first long of its data the bytes it holds now (that long included) |
| +8 | data | the mod's copy in RAM, which it reads and writes as it likes |
| +12 | loaded | `void loaded(int found)`, or 0: called after a project's data is in RAM; `found` is 0 when the project has none for this tag (saved without the mod, or a new project), and data then holds zeros for the mod to fill with its defaults |

Core puts every block in the gap each time the project is serialized, and
takes them out when one is deserialized or a new one is made: the gap holds
`ELKP`, then per block its tag, its size and its bytes, then a zero tag. A
project saved this way loads on the stock OS, which ignores the gap, and the
stock OS keeps a gap it loaded when it saves. The macro mod keeps its 16
tables there (`TBL1`, 320 bytes).

The list starts at +0x1c and is shared:
a mod that keeps its own record there, written from a patch of the
serializer as KitBank does, keeps it, since each save replaces only the
records of `core_projdata`'s tags and leaves every other tag where it is.
A tool that writes there itself should do the same: rewrite only its own
tag, and start a list (`ELKP`, a zero tag) only where the gap holds none.
A load also finds a list at +0x20, where older cores put it, and the next
save moves it down. Core takes save and new project at each call of their
routines, so a mod may patch those routines' entries.

Blocks go into the gap in the table's order, and one that does not fit in
what is left is left out of that save. A block whose size changes with what
the mod keeps can be a variable one from core-dn1 4.2: it takes only the room it uses, so the blocks after it keep theirs, and
a load copies what was saved and zeroes the rest of the mod's copy, as for
any block. Put such a block late in the table (a high `order`).

Core-dn1 2.1 owns five more sites: 0x4000eb10, the serializer's entry (by
jmp: every save, to a slot, to the temp area or the working copy);
0x400acc40, the deserialize in the load of a slot, and 0x40010cfa, the one in
the load of a block already in RAM (at boot, and from SysEx), both by jsr;
0x4001570e, the new project's builder (CREATE NEW, by jmp), and 0x400acbf4,
the template copy of slot -1's load (by jsr).

### Project data, kit data and value rows (core-dt2 1.1, Digitakt II)

Core-dt2 1.1 keeps mods' data in the saved project, in bytes the stock OS
writes as zeros and never reads, and adds value rows to the menus. The C
names are in `elekloader/sdk/include/digitakt-mk2/core.h`; the smallest mod
that uses them is [examples/kit-memo-dt2](../examples/kit-memo-dt2).

**Project data.** As on the Digitone mk1 ("Project data (core-dn1 2.1,
Digitone mk1)" above): a mod contributes a `core_projdata_t` to
`core_projdata` and claims `projdata:<tag>`. A Digitakt II project file's
header (0xBEEFBACE, version 5) leaves +0x1c to +0x200 unused; core puts
`ELKP` and the blocks there on each save and takes them out on each load,
then calls `loaded(found)`.

**Kit data.** Kit n is pattern n's, and each kit record leaves 194 bytes
after its end mark (+0x573e) unused. A mod contributes a `core_kitdata_t` to
`core_kitdata` and claims `kitdata:<tag>`:

| offset | field | |
|---|---|---|
| +0 | tag | four characters |
| +4 | size | bytes per kit |
| +8 | data | `CORE_KITS` (128) blocks, kit n's at data + n * size |
| +12 | changed | `void changed(int kit, int found)`, or 0: kit's block was loaded or copied; `found` is 0 when the kit had none for this set of kit-data mods, and the block then holds zeros |

The area holds `K`, a 16-bit layout id (a CRC of every block's tag and
size, in the table's order) and the blocks, so 191 bytes for all of them
(`core_kitdata_room()`); a block that does not fit is left out. Core fills
it when the firmware writes a kit record (a project save, SAVE KIT), reads
it when one is loaded, and follows the firmware's copies of a kit in RAM
(`memcpy` calls of a kit's size): pattern copy and paste, PASTE KIT and
undo. A kit copied into a buffer outside the project's kits (the clipboard,
the undo copy) keeps its blocks in one of eight shadows until it is copied
back. `core_kit_on()` gives the kit on (the pattern on's).

Both areas stay readable by the stock OS, which keeps them when it saves a
project it loaded. Core writes only where an area holds zeros or its own
data, and leaves anything else (another tool's, a later OS's) as it was,
counting it in `core_store_conflicts`.

**Value rows.** From `ev_personalize` (or `ev_settings`),
`core_addvalue(menu, &row)` adds a row that shows `label` and, on the right
as LED INTENSITY does, `values[get()]`; LEFT and RIGHT step it, and each
change calls `set(new)` and redraws. Claim the row (`personalize:<label>`).

**Key LEDs.** An `ev_key_leds` handler sets an LED with
`fw_led_set(mgr, logical, 2, value)` (value's high nibble a colour; layer 1
turns it off). Logical ids: the trig keys are key code + 1, the page keys
TRIG to MOD key code + 19. A handler that changes its LEDs asks for a frame
by setting the view controller's byte +0x21 (Brain + 0x40).

The sites, each a whole instruction the core runs too (jsr, except
`memcpy`'s first 12 bytes, by jmp): `ev_frame_params` 0x4002e90c,
`ev_key_leds` 0x400311a2, kit save 0x400dbee4, kit load 0x400db8be,
project save 0x400df932, project load 0x400df99c, `memcpy` 0x40136388.
mods/core-dt2/README.md has what each was.

### Mod storage (core-ar2 0.2, Analog Rytm MKII)

From core-ar2 0.2 a Rytm mod can keep its own values with the project:
per sound, kit, global slot, pattern track, pattern or project. Core-ar2
0.3 is for OS 1.74 only; 0.2 is the last core with 1.73, and stays as it
was released. A 1.73 build takes 0.2, the newest core for that OS, with
0.2's room and saves; a mod that needs 0.3 (`"core": "0.3"` in
`resources`) builds for 1.74 only. They live in
bytes the stock OS never reads or writes (from 0.3 also in bytes it only
ever holds at 0, read where it matters through sites core hooks), so a
project saved with mods still loads on the stock OS, and no stock function
gives up any space. A mod
declares each field in its mod.json:

```json
"storage": [{"sym": "my_accent", "scope": "track", "bits": 4}]
```

`scope` is one of `sound`, `kit`, `global`, `track`, `pattern` and
`project`; `bits` is 1 to 32; `sym` is a C name. Two fields may not share a
`sym`. The mod reads and writes the field through core, with
`elekloader/sdk/include/analog-rytm-mk2/store.h`:

```c
#include "analog-rytm-mk2/store.h"
STORE_FIELD(my_accent);
unsigned v = core_store_get(STORE(my_accent), live_pattern, track);
core_store_set(STORE(my_accent), live_pattern, track, v + 1);
```

| scope | item | index | room per item | kept in |
|---|---|---|---|---|
| `sound` | the live sound (a kit's, or the pool's) | unused | 56 bits (24 with core-ar2 0.2, so on 1.73) | the sound's own spare bytes, so it travels with the sound (library, SysEx, copy and paste); bits 24..55 sit in the velocity routes' amount low bytes, which stock holds at 0 |
| `kit` | the live kit | unused | 64 bits | the kit's own spare bytes, so it travels with the kit |
| `global` | unused | the slot, 0-3 | 40 bits | the global slot's spare bytes |
| `track` | the live pattern | the track, 0-12 | 8 x T bits | the project's tagged store |
| `pattern` | the live pattern | unused | 8 x P bits | the project's tagged store |
| `project` | unused | unused | what is left | the project's tagged store |

A sound's room depends on the core: 0.3 keeps 56 bits, 0.2 24, and the
allocator gives a build what its core keeps (a mod that needs more than 24
says `"core": "0.3"` in `resources`). Bits 0..23 are the same bytes with
either core, so a 0.2 build's lockfile keeps its places with 0.3, and the
sounds it saved load there with the new bits at 0.

A field's default is what it reads where its bits are zero: in a new
project, in a project saved by another layout, and after its scope was reset
(below). That is 0, or from core-ar2 0.10 the field's `init`:

```json
{"sym": "my_cutoff", "scope": "sound", "bits": 7, "lock": true, "init": 127}
```

`init` is 0 to 2^bits - 1. Core keeps the value XOR the init in the field's
bits, so the cleared bits read 127 here, every value round-trips, and
everything core does with a field (p-locks, scenes, performances, MIDI,
`core_param_value`, the LFO and the routes, RANDOMIZE and RELOAD PAGE)
works on the value. A lockable field's `min..max` should include its init.
The init is part of the layout: a field whose `init` changes is a new field
(new bits, a new code, its old data dropped), as one whose width changed.
A build has at most 63 fields with an init, and a core without the table
`core_field_inits` (core-ar2 before 0.10, core-a4mk2) refuses them. Core exports
no firmware locations, so a mod names the live objects it passes as `item`
itself, for each OS. While an item is live its fields sit inside the stock
object, so copy, paste, undo and pattern changes carry them with no extra
code. One byte can hold fields of several mods, so `core_store_get` and
`core_store_set` mask interrupts while they read or write a field: call them
from any context, the audio interrupt too.

**The tagged store.** One byte of each of the 256 entries of the 17 songs in
a project image is never used by the stock OS: 4,352 bytes. Core keeps
there a 10-byte header (the layout ID, then one generation per scope), then
T bytes for each of the 129 x 13 pattern tracks, then P bytes for each of
the 129 patterns, then the project's own bytes. T and P start at 2 and 4,
and grow when the mods need it (T can't reach 3: the store would not fit,
so `track` is limited to 16 bits a track). P growing moves the patterns'
and the project's regions, so their data in older projects loads as zeros;
the pattern tracks come first and keep theirs. The stock OS does not keep these
bytes in a project file, so core also hooks the file save and load
(Transfer's `.arprj` and the card), and the SysEx dump of the working project
in the same routine, which OS 1.74 never reaches. A Total Recall take sends the stored project as it is, so it carries what
the stored project holds.

**When a field reaches the project.** A live item's fields go into the
stored project when stock saves that item there. A sound's or kit's go with
the stock save of that sound or kit. Pattern-track and pattern fields go
whenever stock saves any part of that pattern (from core-ar2 0.3: an edited
track, the pattern's settings, its parameter locks; with 0.2, so on 1.73,
only the whole pattern, at SAVE PROJECT or into a project file), and then the whole
pattern's. From core-ar2 0.7 `core_store_set` also writes the field
straight into the item's stored copy (the current kit and its sounds, the
saved kits and theirs, the pool, the global slots, and the working
pattern's and the 128 patterns' tracks and settings), as stock writes each
parameter edit of the current kit: a field survives a power cycle without a
save, and after SAVE PROJECT AS core copies what the save wrote of its own
bytes into the stored project. With 0.6 and older a field a mod set from
its own page with no stock edit waited for the next of those saves, and a
power cycle before it lost the field.

**The PROCEED prompt.** A project load asks first (ANY CHANGES WILL BE
LOST. PROCEED WITH LOADING?) only when the project is marked modified, and
stock marks it only for its own edits. From core-ar2 0.8 core marks it for
the edits it makes: a turn a mod's page knob takes, a lockable parameter's
CC or NRPN, and RANDOMIZE PAGE and RELOAD PAGE on a mod's knob. A mod whose
own keys, encoders or settings change a field calls `core_project_edited()`
(`store.h`) after it; it may be called from any context, and the mark is
made on the next UI tick. A mod's `ev_project` handler, or anything else
that sets a field without an edit, does not call it.

**The lockfile.** Where each field sits is decided once and then kept, in a
JSON file: `elekloader.patch --lockfile FILE` (default:
`analog-rytm-mk2.lock.json` in the output's folder, so every build written
there shares it); the desktop app keeps one per profile; the web bridge
takes it as `store` and returns the new one. A build that adds a field puts
it in bits no field ever used. A field whose mod leaves the build keeps its
bits, and no other field is given them: when the mod comes back with the
field unchanged (the same `sym`, `scope` and `bits`), the field takes its
old place, with the values it had. A field whose scope or width changes
starts again from zero. Each layout has a 4-byte ID, a hash of the layout,
and a generation per scope: the same mods built without a lockfile always
get the same layout and ID, and two layouts share an ID only when they
place every field alike. Every change gives a new ID, and the build keeps
the last 15 IDs as ancestors, so a project saved by an older layout still
loads. When a scope is full the allocator bumps its generation and packs
that scope's fields again from bit 0: the scope's data in projects saved
before then loads as zeros. Keep the lockfile: a build made without it packs
the fields afresh, which reads the old data only when the mods are the same
as when it was first made. Copies go in the build's manifest (`store`) and in the build
itself, after the mods' image (`ELKSTORE`, its length, then the lockfile's
text; about 1-2 KB, never copied into RAM), so a lost lockfile comes back
from the last .syx: `elekloader.patch --lockfile-from OLD.syx`. The unit
itself can't give it back: it never sends its OS out. On a unit with the
Drive Loader, `--drive-store` keeps its +Drive mods' data for a build that
has them built in ([DRIVE-CARRY.md](DRIVE-CARRY.md)).

**A field on fixed bits.** A mod moving data an older build of its own
kept in these bytes can pin a field to the bits it used, so a project
saved by either build reads the same, with `offset`, the field's first bit
in its scope (bit 0 is the top bit of the scope's first byte; a field is
big-endian):

```json
"storage": [{"sym": "sc_arp", "scope": "sound", "bits": 10, "offset": 30},
            {"sym": "sc_tag", "scope": "sound", "bits": 14, "offset": 42}]
```

The allocator places a pinned field at its offset in every lockfile, the
first build's too, and other mods' fields fill the bits around it: a repack
puts the pinned fields back where they ask and packs the rest around them.
Pins are for that, not for choosing places: they cost room another mod
could use. Leave `init` out of a field that must read an older build's
bits, as core keeps the value XOR the init. The linker refuses:

| what | message |
|---|---|
| two pinned fields on one bit | `the storage fields A (m, bits 30..39) and B (n, bits 35..48) are both pinned on bits 35..39 of sound storage` |
| a pin past the scope's room with the build's core (core's own bytes lie past it; the table above gives each scope's room) | `m: storage field A: offset 30 with 10 bits ends past the 24 bits of sound storage the analog-rytm-mk2 keeps for mods with core 0.2 (56 with core 0.3)` |
| fields that don't fit around the pins | `the mods' sound fields do not fit in the 56 bits of sound storage the analog-rytm-mk2 has, their pinned fields at their offsets` |

A pin on bits another field holds, or a freed field kept for its mod,
repacks the scope (its generation goes up). A field whose `offset` changes
moves there, and its data is dropped. A +Drive mod's `offset` is placed
the same way where the loader takes it ([DRIVE-OFFSETS.md](DRIVE-OFFSETS.md));
an older loader refuses the key as a format error.

**Extension storage (core-ar2 0.28, core-a4mk2 0.14).** With core-ar2 0.28
or core-a4mk2 0.14 a field goes in its item's spare bits while they have room, else in its item's record in the
project's extension, raw eMMC beside the project's slot that the stock OS
never touches. The scopes share its 2 MiB: each
scope's record is as long as its fields, a scope with no extension fields takes
nothing, and the build refuses a layout past 2 MiB. A scope keeps as many
records as a project's items can name at once, so a field costs its bytes
times the scope's records:

| scope | records |
|---|---|
| `sound` | 3224: 12 in each kit of the two kit sets (edited and saved), the 128 pool sounds, and a kit's 12 in each of the copy and undo (Analog Four MKII: 1160, 4 a kit) |
| `kit` | 258: the two kit sets', the copy's and undo's |
| `global` | the 4 slots |
| `track` | 13 (Analog Four MKII: 6) under each pattern's handle |
| `pattern` | 131: the working pattern, the 128, the copy's and undo's |
| `project` | 1 |

No field crosses a sector's 504-byte payload.

A field's `"inline"` says where it goes:

| `"inline"` | where |
|---|---|
| absent, or `"prefer"` | the item's spare bits while they have room after the handle and the `true` fields, else the extension |
| `true` | the item's spare bits, which the stock bytes carry (into the +Drive library, a SysEx dump or another project); the build is refused when they have no room |
| `false` | the extension |

A field stays where the lockfile has it. A `"prefer"` field that is
inline moves to the extension when a `true` field needs its bits, and the
build's notes say so; the core converts older items at load. The mod reads
and writes a field through `core_store_get` and `core_store_set` either
way. Each sound, kit and pattern holds a handle to its record (a field of
core's own, inline, in every build whose core keeps extension storage), and
the project holds a random ID and a save counter that its extension repeats:
an extension whose stamp differs from the project's (the project was saved
by stock or by another unit, or the extension by another project) loads at
defaults. A save into another slot than the records were last saved to
(SAVE PROJECT AS, a pasted project's first save) gives the project a new
ID, so two slots share a stamp only while they hold the same pasted copy;
on the Analog Four MKII a pasted project and its extension take a new ID at
the paste, so no two slots share one.
A field the build moves (into its extension, or to other bits when its
scope is repacked, as the handle's pin at bit 0 does) keeps its value:
the lockfile's `moves` list where it was, under which generation and
split, the linker gives core that list as `core_ext_moves` (12 bytes an
entry), and core reads each old item's old bits into the field when it
loads (sounds and kits before `ev_store_adopt`; global slots, patterns,
their tracks and the project too). It reads only items saved under a
layout ID the build knows, at the generation the move names. A write
into the extension during a project load waits until the project's records
are in: a conversion waits as one entry for its item (room for every item
of a project, whatever its fields), an `ev_store_adopt` handler's write as
one entry for the field (4096 a load), and the handlers' writes go in last.
A read meanwhile gives the handler's value, else the conversion's, else the
default. A record that no item names is given to another item after the
next save; before it only when its scope has no other free record, and
never while the stored project (which a recall restores) names it. After
a power cut that stock's power-fail write missed, the working state it
boots may still name one given again. A write with no room is dropped and counted in
`core_ext_dropped`. Records follow their items through copy and paste of tracks and
projects. An item whose handle stock copies with its memcpy (a pattern to
the copy or undo) shares its record until the next write to either copy,
which gives that one a record of its own. The extension's sectors (as many as the build's fields need, at
most 4,061: a slot's 2 MiB less its header copies and map) are held in RAM
after the mods' `.bss`. A slot keeps two header copies, a map saying which
of its sectors holds each extension sector, and the sectors; a sector
holding only defaults is left out of the map and loads as defaults. A save
to the slot the project was loaded from or last saved to writes only the
sectors that changed since, each into a sector the slot's last save does
not use, then the map sectors naming them and a header copy under the new
save count; the project's stamp, which stock writes with the project, says
which header copy a load uses. So a power cut at any point leaves the
slot's extension wholly at the old save or wholly at the new one, the one
that matches the project stock has. A save to another slot, or a change
larger than the slot's free sectors, writes every sector holding data.
Consecutive sectors go out 128 to a call (64 KiB, the block write's one transfer, staged after the
clipboard's stash), since each call is a blocking eMMC write. A load and a
PASTE PROJECT read the same way: a slot's sectors in the order they sit on
the card, whatever order its saves left them in, up to 128 to a call (a
few unneeded ones between two needed are read along), and a paste writes
them to the target slot in runs too. The working copy
beside stock's state slot holds only the sectors changed since the last
load or save, and reads the rest from that slot; so
a load writes its header alone, and the boot reads the slot under its
changes. Those writes run in a task of core's own at priority 1, below
every stock task but the idle loop, which the UI tick wakes while a sector
waits, so the UI never waits on the card (`core_ext_drained` counts them).
No field crosses a sector, so a power cut leaves each field of the
working copy with its new value or its old one.

The lockfile keeps these scopes as `xsound`, `xkit`, `xglobal`, `xtrack`,
`xpattern` and `xproject` (format 3, all six from the first such field; the
layout ID counts them only then). Core's own inline fields come with them:
`core_xh_sound`, `core_xh_kit` and `core_xh_pattern` (12, 9 and 8 bits, the
Analog Four MKII's sound handle 11, at bit 0 of their scope) and `core_x_id` and `core_x_count` (the project's
bits 0..63), in every build whose core keeps extension storage. A
repack of an item scope zeroes its handles with its fields, so its items'
records load at defaults too. `moves` is not part of the layout: each
entry gives `mod`, `sym`, the old `scope`, `offset` and `bits`, the
scope's `generation` then and the `split` then; an entry goes when its
field's width changes or its scope's generation comes round again, and
the newest 256 are kept. A move from a layout older than the lockfile's
last one is kept only if that build's lockfile recorded it. A field from
bit 65536 of its record, past a descriptor's 16-bit offset, is wide: its
descriptor's scope is 13 and its low 16 bits index the core's table
`core_ext_fields`, whose 12-byte entries give the field's scope and kind
(bits 28..31, 24..27), its first bit and 0; a core without the table
refuses it.

An array is a field with `"count": n`: n elements of its `bits` each, in
its item's extension record (never inline, not lockable, not a handle).
Its entry in `core_ext_fields` has kind 1 and n. Element e sits at
`first + e / per * 4032 + e % per * bits`, `per` being `4032 / bits`, so
no element crosses a sector's payload; an array longer than one payload
starts at a payload's first bit. A mod reads and writes an element with
`core_store_get_at(field, item, index, element)` and
`core_store_set_at(field, item, index, element, value)`; an element past n
reads the field's default and takes no write.

A byte blob is a field with `"bytes": n` and no `bits`: n bytes in its
item's extension record, from a byte boundary, across sector payloads
(never inline, no init, not lockable, not a handle). Its entry has kind 2
and n. `core_store_read(field, item, index, buf, at, len)` and
`core_store_write(field, item, index, buf, at, len)` copy len bytes from
byte `at`, 64 bytes at a time with interrupts kept out, and return the
bytes copied: 0 past the blob's end or while a project loads. A read of an
item that keeps no record gives zeros. The linker defines `__xsz1` (a
sound's and a kit's record bytes, 16 bits each, high to low), `__xszg` and
`__xszp` (a global slot's and the project's, 32 bits), `__xsz3` (a pattern track's part, the
pattern's own), `__xgen1` (the xsound, xkit, xglobal and xtrack
generations), `__xgen2` (xpattern, xproject, then the sectors in the low 16
bits) and `__ext_ram`; each is 0 without an extension field.

**Scene and perf scopes (core-ar2 0.28).** A field with `"scope": "scene"`
keeps one value per scene of a kit, and `"scope": "perf"` one per
performance. The linker lays it out as the kit field it stands for, an
array of 12 (`"count": 12`) in the kit's extension record: scene or
performance n's element is n (0..11), read and written with
`core_store_get_at` and `core_store_set_at` on the kit. This is the layout
of such a field declared by hand, so a lockfile that has one keeps its
place, and its data, when it is declared as a scene or perf field. It takes
`bits` (1 to 32) and `init`, but no `count`, `bytes`, `offset`, lock, handle
or inline. Its entry in `core_ext_fields` carries bit 22 (scene) or bit 21
(perf), and its element width in bits 0..5. A build keeps at most 32 of
each.

Whole-kit moves (kit copy and paste, RELOAD KIT, LOAD KIT, SAVE KIT, project
loads, SysEx) carry the kit's record, so these fields go with them as every
kit field does. Core follows stock's own moves of one scene or performance
(scenekeep.c): COPY copies the element into a shadow of core's own, PASTE
writes it into the target (from another kit too, as stock's locks go), CLEAR
and a clear inside a paste or an undo set it to its default, CLEAR ALL sets
all 12, and UNDO CLEAR and UNDO PASTE give back what was there. A paste or an
undo writes the element only while the clipboard still holds the record core
saw: when another copy replaced it outside core's view, the element stays at
its default. A host that writes a kit's whole scene or performance list
(Overbridge's items 0x11 and 0x10) sends no mod data: core compares the
received locks of each scene or performance (track, parameter and the
value's high byte, which is all the list's transfer keeps; mod parameters'
locks too) with the kit's, in any order, and sets only those that changed
to their default. A performance field moves with a performance where stock's
quick-performance bit does not, and a paste whose 48-lock pool is full
drops some of stock's locks but moves the whole element. A mod with scene or
perf fields is refused with a core that does not export `core_scene_moved`
(the moves made, for stats). A loaded mod's scene and perf fields go where
they would go flashed (DRIVE.md, "Scene, perf, step and sample fields on
the +Drive").

**Step scope.** A field with `"scope": "step"` keeps one value per step of
a pattern track: the linker lays it out as a track array of 64 (step n's
element is n), read and written with `core_store_get_at` and
`core_store_set_at` on the track. `"steps": true` on a track field is the
same field, laid out the same. It takes `bits` (1 to 63) and `init`, as a
scene field does. Its entry in `core_ext_fields` carries bit 20 and its
element width in bits 0..5. Core-ar2 moves the element with its step
through stock's step moves (trig shift, trig copy and paste, page copy and
paste, clears and their undo), keeps it through the trig page's lock
clear, and keeps the steps of patterns outside the live set in a side store
(mods/core-ar2/README.md, "Per-step fields"). A mod with step fields is
refused with a core that does not export `core_step_moved`.

**Cold blobs (core-ar2 0.29).** A byte blob with `"cold": true`, in
project or global scope, is kept only on the eMMC, outside the 2 MiB
extension and outside RAM: in an area of its own per project slot, from
0a23e000 up to the working states (0f400000), above the Drive Loader's mods
store. There are 130 areas of 1,288 sectors: the 128 slots', then one
beside each working-state slot. Each area has two header copies, a map of
6 sectors (each with two homes) and a pool of 1,274 sectors of 500 bytes
for 1,256 data sectors; the project's blobs share the first 1,000 data
sectors (500,000 bytes), and each of the 4 global slots has 64 of the rest
(32,000 bytes). The build refuses a layout past either.
`core_store_read` and `core_store_write` copy a cold blob as they do any
blob, `index` naming the global slot, and return 0 past its end, while a
project loads, and when the core keeps no cold blobs; a cold blob is never
inline, and its entry in `core_ext_fields` has kind 3, its x scope's
number, its first bit in the area's part of that scope, and its bytes.
The copy goes to the eMMC and waits for it, under the extension's mutex:
call them only from a task (`ev_tick`, a mod's own), never from an
interrupt, the audio path or a handler that must stay short.

The live project's blobs are an overlay. A load copies nothing: reads come
from the loaded slot's area, and each written sector goes to the working
area, a bit in the working header's map recording it. A save into the slot
the project was loaded from writes only the mapped sectors, into sectors
the slot's last save does not use, then the map sectors that changed into
their other homes, then a header copy under the new stamp beside the old
one; a load takes the copy carrying the project's stamp, which stock writes
with the project. (A change bigger than the slot's free sectors, only
possible near a full layout, rewrites the whole slot as SAVE PROJECT AS
does.) SAVE PROJECT AS
and the first save of a new project write every sector, and PASTE PROJECT
copies the source's sectors to the target. At boot the working area of the
last power-on is copied into this one's (each power-on alternates, with
the stock working state), so blobs written and not saved come back as the
rest of the working project does. Each area carries the project's stamp;
an area whose stamp differs from the project's, or written under another
layout of that scope (its cold generation), reads as zeros, and so does a
sector whose footer fails (counted in `core_ext_cold_bad`;
`core_ext_cold_last` is 1 + the last load's result, as `core_ext_last`;
`core_ext_cold_copied` and `core_ext_cold_ms` the last save's sectors and
time; `core_ext_cold_clear(area)` zeroes an area, for a test's cleanup).
A power cut during a write loses at most the sector being written. A cut
during a save into the same slot leaves the slot whole at the save before,
the save stock's project has, unless the save rewrites the whole slot;
during SAVE PROJECT AS or such a rewrite it reads as zeros until a save
completes, and a failed one leaves that slot with no cold blobs. The linker defines
`__xcold1` (the project part's bytes) and `__xcold2` (the cproject and
cglobal generations in bits 24..31 and 16..23, a global slot's bytes
below). A mod with cold blobs is refused with a core older than 0.29. On
the +Drive a cold blob goes to the same parts as flashed, the Drive Loader
writing the cold layout at boot (DRIVE.md, "Cold blobs on the +Drive"); a
flashed build without cold blobs refuses it there (`store`).

**Cold blobs on the Analog Four MKII (core-a4mk2 0.15).** The A4 keeps
them the same way, with its own copy of cold.c, in 130 areas of the same
layout from 30000000 to 351c2000, above the slots' extensions: the same
room (500,000 bytes for the project, 32,000 for each global slot) and the
same calls. PASTE PROJECT copies the area under the stamp the A4 gives the
copy (a new ID), and FORMAT +DRIVE first moves the live project's sectors
into the working area, then empties the slots' areas. A mod with cold
blobs is refused with a core older than core-a4mk2 0.15. A loaded mod's
cold blobs go to the same parts (drive-loader-a4mk2 0.6; DRIVE.md, "Cold
blobs on the +Drive (A4)").

**Sample-scope fields (core-ar2 0.30).** A field with `"scope": "sample"`
keeps one value per project sample slot (1 to 127). The linker lays it out
as the project field it stands for: with `bits`, an array of 127
(`"count": 127`); with `"bytes": n`, a blob of 127 parts of n bytes (n at
most 16,513), cold with `"cold": true`. Slot s's element or part is at
s - 1, read and written with `core_store_get_at`, `core_store_set_at`,
`core_store_read` and `core_store_write` (at `(s - 1) * n`). This is the
layout of such a field declared by hand, so a lockfile that has one keeps
its place, and its data, when it is declared as a sample-scope field. A
sample-scope field takes no `count`, `offset`, lock, handle or inline. Its
entry in `core_ext_fields` carries bit 23, and an array's its element width
in bits 0..5. The core keeps `core_sample_ids`, a project blob of 2,048
bytes that the linker places when any mod has a sample-scope field: a
header, then the identity each slot's fields belong to, the slot's 16-byte
reference in the project's pool table (its data + 0x58). Right after each
of stock's slot functions returns (the slot load 0x400b719a, the slot
clear 0x400b730c, the reload of every slot 0x400b739c), and after every
project load and CREATE NEW (the boot's load: at the first slot function
after it), a slot whose reference differs from its identity has every
sample-scope field's element and part back at its default, and the
reference becomes its identity. The clear runs in the task that called
stock's function, before it returns to its caller. A project whose blob has no header yet
(saved before 0.30, or before its first sample-scope field) takes the
slots' references as they are and clears nothing. A mod with sample-scope
fields is refused with a core that does not import `core_sample_ids`. A
loaded mod's sample-scope fields go where they would go flashed (DRIVE.md,
"Scene, perf, step and sample fields on the +Drive").

**Fields placed on request.** A field one mod keeps for others, which only
costs room when a client uses it (smpl-machines' per-slot tempo), takes
`"on_request": true`; a client asks for it in its own mod.json:

```json
"storage_requests": ["smpl-machines:smpl_tempo"]
```

The linker places it only in a build where a mod asks, or that has a Drive
Loader, as a mod loaded later may ask. The Drive Loader places a loaded
mod's while a living mod or a flashed module asks. Elsewhere its symbol is
0, as the LFO destination's is, so the owner tests `STORE(sym) == 0` before
it reads or writes the field. Placed, it is any field: a build without the requester
frees it (the +Drive parks it) and one with the requester again finds it,
values and all, in its old place. A request never changes the field's mod
or shape. It cannot be lockable. A request for a field its mod does not
declare is a note; one for a mod not in the build asks for nothing.

**The sound library (core-ar2 0.30).** A sound's inline fields go into the
+Drive sound library with it, and so does its extension record: the core
keeps a copy for each of the library's 4,096 slots in a device store in raw
eMMC 0fc00000..10000000, outside every project (libkeep.c): one 512-byte
sector a slot in each of two copies, the newer valid one used, each with a
magic, its slot, the layout ID, a key and a CRC. The key is the slot plus a
checksum of the stored sound without its name, tags, project sample slot
and core's spare bytes, so a rename or a tag edit keeps the record, and a
sound written into the slot any other way (Transfer, SysEx, a delete and
another sound) does not match, so its record is not used. Every library
get gives the new sound a project record holding its slot's record, and the
record then goes where the sound goes (a track, the pool, the clipboard);
every library put keeps the sound's record for the slot it is written to,
so a host's swap of two slots and a COPY and PASTE carry records with their
sounds. A record from a layout the build does not read is not used, a
record of more than 488 bytes is not kept, and the extension's moves table
does not convert library records. Fields of +Drive mods are in the same
records, under the layout the Drive Loader set.

**Perf scope on the Analog Four MKII (core-a4mk2 0.14).** The A4 has no
scenes, so core-a4mk2 refuses `"scope": "scene"` and keeps `"perf"` fields:
element n is performance entry n of the kit, macros A..J (0..9) then
CONTROL IN 1 and 2 MOD (10, 11). The A4 keeps them as a fixed array of the
kit, and stock never moves an entry to another index. Core follows PERF
SETUP's copy, paste and clear of all 12, and the PERF menu's copy, paste
and clear of one entry, from another kit too (perfkeep.c); stock's two perf
undo routines have no caller in OS 1.56, so there is no undo to follow. A
host's write of one entry (Overbridge's item 0x10) sets the entry's
elements to their defaults only when its targets or bipolar flag change: a
new name or macro value keeps them. Such a core exports `core_perf_moved`,
not `core_scene_moved`.

**Step scope (core-a4mk2 0.14).** A field with `"scope": "step"` keeps one
value per step of a pattern track. The linker lays it out as the track
field it stands for, an array of 64 (`"count": 64`) in the track's
extension record: step n's element is n, read and written with
`core_store_get_at` and `core_store_set_at` on the pattern and track
index. As with scene and perf fields, this is the hand-declared layout, it
takes `bits` and `init` but no `count`, `bytes`, `offset`, lock, handle or
inline, its `core_ext_fields` entry carries bit 20 and the element width,
and a build keeps at most 32. Whole-pattern moves and the grid record's
track copy and paste carry the track's record. Core follows stock's moves
of steps inside and between tracks (stepkeep.c): track copy, paste, clear
and undo; page copy, paste, clear and undo, and page to page (which the
length change's page fill uses too); trig copy and paste, with stock's wrap
at the target's length; SHIFT's rotation; and FREEZE TRACK, which takes
each step from the euclid map. A paste or an undo writes the elements only
while the clipboard still holds the record core saw. Live record, the
arpeggiator and MIDI in write steps in place and move none. A core that
keeps them exports `core_step_moved`.

**The sound library (core-a4mk2 0.14).** A sound's inline fields go into
the +Drive sound library with it, and so does its extension record: core
keeps a copy for each of the library's 4,096 slots in a device store
in raw eMMC 0fc00000..10000000, outside every project (libkeep.c): one
512-byte sector a slot in each of two copies, the newer valid one used,
each with a magic, its slot, the layout ID, a key and a CRC. The key is the
slot plus a checksum of the stored sound without its name, tags and core's
spare bytes: stock never moves a library sound, and a sound written into
the slot any other way (Transfer, SysEx, a delete and another sound) no
longer matches, so its record is not used. A library put keeps the record,
a library get or copy gives the new sound a record holding it. A record
from a layout the build does not read is not used, and the extension's
moves table does not convert library records.

**The A4's track home.** core-a4mk2 keeps a pattern track's inline fields
at live track +0x371..+0x3b0, the one run of a track no stock code reads or
writes by offset; before 0.14 they were at +0x2ea, which is stock's LOOP
PAGES step list (+0x2e9 its count), whose bytes the sequencer plays as step
numbers while a loop is on. The tagged store is unchanged, so saved track
fields keep their values. The sites of perfkeep.c, stepkeep.c and libkeep.c
are listed in each file's comments.

**What is checked.** Sounds and kits carry the layout ID and their
generation in their own spare bytes and are checked on every load. Pattern
tracks, patterns, the project and globals are checked against the header of
the image they come from. Data that fails the check loads as zeros. A
global slot received as SysEx has no room for an ID, so its mod data is
always dropped, even from the same build: only its stock settings load.
Projects saved before OS 1.70 are not supported.

**Data from before core storage (core-ar2 0.20).** A sound or kit that
fails the check loads with its fields at zero. A mod that kept its data in
the stored sound or kit before it used core storage (in its own detours, or
in an older build of another layout) can take it over once, through
`ev_store_adopt`:

| event | when | C prototype | notes |
|---|---|---|---|
| `ev_store_adopt` | Analog Rytm MKII (core-ar2 0.20): each sound or kit that loads with a layout ID or generation the build does not read, after core zeroed its fields and before anything reads them; on every path a sound or kit loads (project, boot, library, pool, SysEx, copy) | `void f(unsigned scope, void *live, const unsigned char *src, unsigned id)` | `scope` is `STORE_SOUND` or `STORE_KIT` (`STORE_PATTERN` for a pattern: "Patterns" below); `live` the live item, as `core_store_set` takes it; `src` the stored sound (162 B) or stored kit (2610 B) it was loaded from, read only; `id` the layout ID `src` carries, 0 for none (stock, or a build with no fields of that scope). A kit that carries this layout's ID while its sounds carry none comes with 0 too: such a build saved it since, and stock's kit save leaves the kit's spare bytes as they were, so they hold this layout's last bytes or that build's own. Every handler is called. Set your fields with `core_store_set`; they reach storage with the item's next save, which writes the build's ID, so the item is adopted once. Until that save each load calls the handler again with the same bytes: give the same result each time. Leave alone what you don't recognise. From the loading task: keep it short |

Only bytes some build wrote can be adopted. Stock keeps no field data: its
sound save clears the stored sound's spare bytes, so a project saved by
stock, after a build with fields, comes back with those sounds' bytes at 0
and their fields at their defaults, and its kit save leaves the stored
kit's spare bytes as they were. An older build of the mod keeps its data only if its
own detours write it at each save.

It covers storage fields only: lock rows (p-locks) and scene entries of
another layout are dropped as before. A mod that wants its older build to
keep reading the same projects pins its fields to its older bytes with `offset` ("A field on fixed bits",
above); the handler then has nothing to move.

**Patterns (core-ar2 0.38).** After a project load whose image carries a
layout ID the build does not read (0 for a stock project or one saved
before the mod used core storage), once the whole project is in, each of
its 129 patterns comes to the same handlers with `scope` `STORE_PATTERN`:
`live` the live pattern (the working pattern first, then
`core_pattern_item(0..127)`), `src` its stored pattern (13,101 B), `id` the
layout ID its kit carried at that kit's load (the image's when it has no
kit): a project no core with storage saved may hold anything in its store
bytes, and at boot those are what memory held. It comes before `ev_project`, at boot too. A single
pattern's SysEx dump is not handed over: without mod rows it carries no
layout ID, so a dump of this layout's own pattern could not be told from a
stock one. Two calls help a mod whose older build kept its machine's knobs
at other sound indices, so that its patterns' stock p-locks land on the
right knobs (`analog-rytm-mk2/store.h`):

- **`core_pattern_sound(pattern, track)`**: the live sound the pattern's
  kit gives track 0..11 (its machine at +104), 0 for none.
- **`core_pattern_locks_map(pattern, track, map)`**, inside the handler's
  call only: every stock p-lock of the track moves from code `c` (the sound
  index it locks, 0..41; 9..16 are the SYN page's eight knobs) to `map[c]`,
  with its fine part. `map` is a permutation of 0..41, so the rows keep
  their count. Core writes the moved locks into the stored project's rows
  at once (unless the guard keeps it as saved), so the pattern is adopted
  once; later loads read this build's header. 1 moved, 0 nothing to move,
  -1 a bad argument.

**When a project changes.** A mod that keeps its own copy of a field, or
sets things up per project, subscribes to `ev_project`:

| event | when | C prototype | notes |
|---|---|---|---|
| `ev_project` | Analog Rytm MKII (core-ar2 from 0.2) and Analog Four MKII (core-a4mk2 0.1): after CREATE NEW or the project reset (`how` 0, `CORE_PROJECT_NEW`), and after every project load (`how` 1, `CORE_PROJECT_LOADED`: at boot too); the stored project and its mod data are in place | `void f(int how, unsigned dropped)` | `dropped` has `STORE_DROPPED(scope)` set for each of `STORE_GLOBAL`, `STORE_TRACK`, `STORE_PATTERN` and `STORE_PROJECT` that loaded as zeros: saved by another layout, or with no mods. Sounds and kits are checked one by one as they load, so they are not in it. It comes from inside the load: keep it short, and don't start another load or save from it |
| `ev_project_save` | Analog Rytm MKII (core-ar2 0.10) and Analog Four MKII (core-a4mk2 0.6, `analog-four-mk2/store.h`; mods/core-a4mk2/README.md, "The project save (0.6)"): before (`pre` 1) and after (`pre` 0) every whole save of the live project to a +Drive slot: SAVE PROJECT, SAVE PROJECT AS, the project manager's saves, SAVE ... BEFORE LOADING, and LOAD of an empty slot, which writes a new project there | `void f(unsigned pre, unsigned how)` | `CORE_SAVE_KIND(how)`: `CORE_SAVE_SAME` (the active slot), `CORE_SAVE_OTHER` (another slot, or a project with none yet), `CORE_SAVE_NEW` (the empty slot's LOAD, after `ev_project`'s `CORE_PROJECT_NEW`); `CORE_SAVE_SLOT(how)` 0..127, the screen's number less one (255: none); `CORE_SAVE_FAILED` in the call after when the slot was not written. A field set in the call before is in the saved copy. From the save's job, not a UI tick: keep it short, start no load or save, leave MIDI and USB to `ev_tick`, and don't call `core_project_edited` (mods/core-ar2/README.md, "The project save") |

Core-ar2 0.2 owns 22 more sites, the same on 1.73 and 1.74 except the file
save (0x400b0804 on 1.73, 0x400b0870 on 1.74) and the SysEx copies: 0x4000937c and 0x40009146
(the pattern serializers), 0x4000843a and 0x400081f6 (sounds), 0x400088d6
and 0x4000863e (kits), 0x40007a5c and 0x4000763c (global slots), 0x40011ab8
and 0x400118e8 (pattern and track init), 0x400122b6 (sound init),
0x40011d38 (CREATE NEW and the project reset), 0x4000cd2e (every project
load), 0x40034d86 (the SysEx dump of the working project, unreachable on 1.74), the file save, and
0x40035000 (the file load), and the three calls through which the SysEx
project commands copy, write and swap whole stored songs (0x4018b6ec,
0x4018c09a, 0x4018c2bc on 1.73; 0x4018b8b8, 0x4018c266, 0x4018c488 on 1.74)
and whole stored patterns (0x4018ba90, 0x4018c736, 0x4018c968 on 1.73;
0x4018bc5c, 0x4018c902, 0x4018cb34 on 1.74).
Core-ar2 0.3, on 1.74 only, owns those 22 at their 1.74 addresses and 10
more: the calls through which stock saves an edited pattern track, a
pattern's settings and its parameter locks by themselves (0x400bf818,
0x400aacc4, 0x400ac2ce and 0x400ac2ec), and the velocity routes' push to
the engine (0x4011f6a8), the VELOCITY MOD menu's getAmount (0x400c5326),
setAmount (0x400c52b2), setRoute (0x400c51b4) and reset (0x400c542c), and
the aftertouch menu's setRoute (0x4003391e).
`examples/store-check-ar2` uses a field in each
scope and shows which no longer read back.

### Mod storage (core-a4mk2 0.1, Analog Four MKII)

core-a4mk2 has the Rytm's mod storage, above, with the A4's own objects: the
same six scopes, `storage` declarations, lockfile, tagged store, checks and
`ev_project`. A mod includes `elekloader/sdk/include/analog-four-mk2/store.h`
instead, and its lockfile defaults to `analog-four-mk2.lock.json`. What
differs:

| scope | item | index | room per item | kept in |
|---|---|---|---|---|
| `sound` | the live sound (a kit's, or the pool's) | unused | 32 bits | the sound's own spare bytes, with its copy of the layout ID and generation |
| `kit` | the live kit | unused | 128 bits | the kit's own spare bytes (its effects block's unused words) |
| `global` | unused | the slot, 0-3 | 64 bits | the global slot's spare bytes, with its own copy of the ID: a slot sent and received as SysEx by the same layout keeps its mod data |
| `track` | the live pattern | the track, 0-5 (four synth tracks, FX, CV) | 8 x T bits | the project's tagged store (129 x 6 pattern tracks) |
| `pattern` | the live pattern | unused | 8 x P bits | the project's tagged store |
| `project` | unused | unused | what is left | the project's tagged store |

With core-a4mk2 0.14 core's own fields come out of that room first: an
11-bit record handle at bit 0 of every sound, a 9-bit one in every kit, an
8-bit one in every pattern and the project's 64-bit ID and save counter,
so a sound leaves 21 bits and a kit 119 for mods' inline fields.

- The A4 writes each parameter edit of the current kit straight into the
  stored project's copy of that kit, so `core_store_set` writes a field of
  the current kit or its sounds there too: like a stock edit, it survives a
  power cycle without a save. And as stock's own edits do, every mod field
  survives a power cycle straight after SAVE PROJECT AS: core copies what
  the save wrote of its own bytes back into the stored project.
- No velocity routes: the sound's room needs no extra sites.
- Field defaults (core-a4mk2 0.6): a field's `init` works as on the
  Rytm (above), with no new sites: p-locks, destinations, MIDI and
  `core_param_values` work on the value.
- core-a4mk2 owns 28 storage sites (mods/core-a4mk2/README.md lists them), among
  them a kit init the Rytm's core does not need.
- Checked in rytm-emu's A4 build and on a unit (store-check-a4mk2). The spare sound and
  effects words reach an engine slot the stock OS appears not to use; on
  a unit, a pattern sounded the same by ear with every field set.

`examples/store-check-a4mk2` is store-check-ar2 for the A4.

### Parameter pages (core-ar2 0.4, Analog Rytm MKII)

From core-ar2 0.4 core owns the entries of the four stock routines every
parameter page goes through, and a mod adds a page, or changes how a stock
parameter turns or reads, through two tables instead of hooking them
itself. Before 0.4 each mod jumped from the first instructions of these
routines, so two mods with pages could not be in one build. The routines
(OS 1.74):

| routine | entry | what it does |
|---|---|---|
| page_info(page) | 0x400ff5e0 | a page's entry: its name, then the ids on knobs A..H |
| page_get_value(view, id, lock) | 0x40038462 | a knob's value, 8.8 |
| param_apply_delta(view, id, delta, func) | 0x400378a6 | a turn: delta 8.8, func 1 while FUNC is held |
| param_value_text(obj, id, value, buf) | 0x400a864c | the value's text |

A mod contributes to `core_pages` (one entry per page of its own) and to
`core_params` (one entry per range of ids it answers for, its own pages'
or stock's), with `elekloader/sdk/include/analog-rytm-mk2/pages.h`:

```json
"contribute": [
  {"to": "core_pages", "order": 14, "data": "00000000",
   "relocs": [[0, "abs32", "sym:my_page", 0]]},
  {"to": "core_params", "order": 50, "data": "00000000",
   "relocs": [[0, "abs32", "sym:my_params", 0]]}
]
```

```c
#include "analog-rytm-mk2/pages.h"
const struct core_page my_page = {14, "MY PAGE", {449, 450, 0, 0, 0, 0, 0, 0}};
const struct core_param my_params = {449, 450, my_get, my_delta, my_text};
```

- `get(id, &value)` returns 1 with the value in 8.8, or 0 to pass.
- `delta(view, id, delta, func)` returns 1 when it took the turn: core then
  redraws the view, and stock neither applies the turn nor makes a lock.
  0 passes.
- `text(t)` gets param_value_text's own arguments as a `struct core_text`.
  It returns 0 to pass, 1 when it wrote `t->buf`, or 2 to have stock format
  `t->id` and `t->value`, which it may have changed (a page knob shown as a
  stock parameter's text).

Any of the three may be 0. Entries are asked in `order`; the first that
answers wins, then stock.

**A page whose knobs follow the sound (core-ar2 0.6).** A page that leaves a
knob empty for some settings of the selected sound (voice-dac's DAC FILTER
has no RES for its 1-pole types, and neither FRQ nor RES with TYP OFF)
contributes to `core_page_fns` instead of `core_pages`:

```json
{"to": "core_page_fns", "order": 14, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_page_fn", 0]]}
```

```c
static const struct core_page *my_info(int32_t page)
{
    return my_type() ? &my_page : &my_page_short;
}
const struct core_page_fn my_page_fn = {14, my_info};
```

page_info asks `info(page)` on every call, before `core_pages`, and answers
the entry it returns (its own `page` field is not read); 0 passes to
`core_pages` and stock. Every reader of a page calls page_info afresh (the
knobs' draw, the knob -> id lookup of a turn), so the page follows at its
next redraw, and an empty knob draws stock's empty-knob mark and takes no
turn, as on stock's REVERB and DISTORTION pages. `info` runs in the UI
task, with the C convention (d0/d1/a0/a1 scratch). A page id must be one stock does not have
(0..11) and no other mod in the build uses (rytm2_mods use 12 and 13, the
AE ports 14 and 15). Core only passes calls on, so a build with no entries
behaves as stock.

**The page keys' lists.** A page key steps through its view's list of
pages. Core builds each list: stock's pages first, in stock's order, then
the pages mods add through `core_view_pages`, in `order` (ties by mod id),
so the first press of a page key lands where it does on stock and several
mods can add pages behind one key:

```json
{"to": "core_view_pages", "order": 30, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_view_page", 0]]}
```

```c
const struct core_view_page my_view_page = {CORE_VIEW_COMP, 14, 0};
```

The third field, `shown`, is 0 or `int32_t shown(void *view)`: the page key
asks it on each press and steps over the page while it answers 0 (voice-dac
hides DAC FILTER while DAC SUM is off). Core also does two things for every
view, so no mod needs to: it puts the new page's title in the header after
each step (stock showed the title of the page left), and a view keeps its
page when it is shown again (stock sent the FX track's views back to their
first page; the voice track's already kept theirs).

The views are `CORE_VIEW_SRC`, `SAMPLE`, `FILTER`, `AMP`, `LFO` (a voice
track's), `DELAY`, `REVERB`, `DIST`, `COMP` and `FX_LFO` (the FX track's).
A page may be a stock one listed again (comp-preview lists page 11 a
second time); a mod that does so tells its entry apart by the view's
selected index (+0x8c) and list (+0x7c), not by "past the first entry",
since other mods' pages can follow. Lower `order` sits closer to stock's
pages; rytm2_mods and the AE ports use 20 for a key's first added page and
30 after it. A view holds 16 pages at most. Deeper hooks inside these routines (a mod that rewrites
one value's text further in) still work: core resumes each routine where
its own jump ends.

### Lockable parameters (core-ar2 0.8, Analog Rytm MKII)

The first part of core's lock service: a mod parameter kept in a sound
field can be an LFO destination (with `"lfo": true`), and RANDOMIZE PAGE
and RELOAD PAGE reach its page knob. (P-locks, scenes, performances and MIDI build on the same
codes, below.)

A sound-scope storage field declared with `"lock": true` gets a **lock
code**, 42..127, from the build's lockfile, the number core knows the
parameter by. Only sound fields can be lockable, and from core-ar2 0.9 kit
fields, which are the FX track's ("The FX track's parameters", below). Codes follow their fields
as bits do: a field keeps its code while it keeps its place; a field that
leaves the build keeps its code reserved and gets it back when it returns
to its old place; a resized field gets a new code. Once the never-used
codes run out (86 of them; the 56-bit sound scope runs out first), the
oldest reserved code is given to a new field. The lockfile keeps them in
`codes`, `freed_codes` and `next_code`, written only once a build has a
lockable field: a lockfile without them keeps its layout ID. The linker
writes `{field descriptor, code}` for each into core's table
`core_lock_codes`, and refuses lockable fields when the core has no such
table.

The mod registers each one in `core_lock_params`
(`analog-rytm-mk2/lock.h`):

```c
STORE_FIELD(my_depth);
const struct core_lock_param my_depth_param =
    {STORE(my_depth), 449, 0, 127, "DEP", "My Depth", CORE_LOCK_CATEGORY("MINE")};
```

| member | |
|---|---|
| `field` | the lockable field |
| `id` | the page knob's id (`core_params`), or 0 |
| `min`, `max` | the values the field takes; locks and MIDI go up to 16383 |
| `short_name` | the DST value's text and the page knob's label, up to 4 characters |
| `name` | the destination menu's text, up to 32 |
| `category` | the destination menu's text before the colon, up to 4 characters, or 0 for `MOD` |

Write the name in proper case and the category in upper case, as stock
does (`AMP:Reverb Send`, `FILT:Resonance`); core takes them as they are.
Stock's categories are 3 or 4 characters, and `CORE_LOCK_CATEGORY("...")`
makes a longer one a compile error in C. Core shows at most 4 characters
of a short name or a category and 32 of a name, whatever the mod gives:
stock draws a short name with an unbounded `%s` into a 128-byte buffer, so
core never hands it a longer string.

A parameter whose `max` is above 127 is locked as stock locks its fine
parameters: a p-lock and an NRPN hold the whole value (up to 16383), while
a scene lock, a performance depth and a CC hold its coarse step, the value
shifted right until `max` fits in 0..127 (0..1000 moves in steps of 8), as
the kit's file keeps only a stock lock's whole step.

What core does with it:

- **LFO destination.** A lockable field declared with `"lfo": true` as
  well is an LFO destination; one without it is lockable only, and an
  `"lfo"` field must be lockable. Each sound's DST menu lists the LFO
  destinations after stock's, as the category, a colon and the name; the DST value shows
  the short name. The LFO's DST byte holds the code. Stock saves the
  destination through a table of its own parameters only, so core keeps the
  code in a 7-bit sound field of its own, `core_lfo_dst`, which the linker
  places in a build with an `"lfo"` field (the mods' sound fields then have
  49 bits, not 56; a build whose fields are lockable only keeps all 56); the
  saved sound holds stock's own None (META:None), so stock, or a build
  without the code, loads that LFO with no destination and keeps it so
  through its own saves. Stock's LFO block skips a slot above 41;
  there core keeps the track's code and the offset stock would have added,
  and `core_lfo_offset(track, field)` gives it to the mod: 8.8 steps of a
  stock 0..127 knob (one step is 256), 0 when the LFO points elsewhere. The
  mod scales it to its range and adds it where it uses the value. It is
  updated in the audio interrupt, before `ev_render_out`. RANDOMIZE on DST,
  its step and its validity check follow the list. The velocity and
  aftertouch lists list only the `"mod"` ones (next).
- **Velocity and aftertouch destination** (core-ar2 0.9). A lockable field
  declared with `"mod": true` as well (a `"mod"` field must be lockable)
  is listed after stock's in each sound's VELOCITY MOD and AFTERTOUCH
  lists, named there as in the DST menu, and a route to it shows its
  category and short name on its knob; one flag covers both, as stock
  builds both lists with one routine. A route to it keeps the field's code
  in the route's own byte, which the sound's save and load already pass, so
  it takes no room; every route of a sound can take one. Stock's apply
  would read a code above 41 as another track's parameter, so core gives
  such a route stock's empty entry and keeps it, and
  `core_mod_offset(track, field)` gives the mod what stock would have added:
  each route's amount times the trig's velocity or the pressure, summed, in
  8.8 steps of a stock 0..127 knob, 0 when no route is to it; the mod scales
  it and adds it, as the LFO's. A sound loaded with a route to a code the
  build has no `"mod"` parameter for (or from another layout) gets that
  route back as stock's unused one (code 0, amount 0). Stock 1.74, or a
  build of another layout, reads such a sound's mod route as a route to a
  stock parameter with its amount: a sound with mod routes is for this
  build.
- **RANDOMIZE PAGE** gives a knob whose id is a parameter's `id` a value in
  `min..max`, written with `core_store_set` into the knob's sound.
- **RELOAD PAGE** takes it back from the same sound in the current kit's
  saved copy.
- **The knob's label** is the short name, where stock would show the
  borrowed id's own label (an Error record's is ERR).
- **The knob's value text**, where the mod's `core_params` `text` passes,
  is the value as a number (with a trig held, the lock's), where stock
  would check the borrowed id and write ERR.
- **The knob's value**, with a scene's or a performance's pad held, is its
  lock there (a scene's lock, a performance's depth), before the mod's
  `core_params` `get` is asked, as stock's knobs show theirs.

All of these leave the knob to stock when the id is the sound's own stock
parameter (its slot is a stock one and it is common or the sound's
machine's): a page knob borrowing another machine's id is core's only on
the machines that reject it.

Limits: every lockable parameter is listed for every sound, whatever its
machine. The value a randomize or reload writes reaches the mod through
the field, not through its `core_params` delta, so a mod that keeps a copy
elsewhere reads the field again.

### Mod p-locks (core-ar2 0.8, Analog Rytm MKII)

A lockable parameter (above) is p-locked like a stock one: hold a trig and
turn the parameter's page knob (the `id` it registered). The lock is a row
in the pattern's lock pool with the field's lock code, so it is saved,
reloaded, copied and pasted with the pattern, and it shares the pattern's
72 rows with stock's locks (stock's always fit first; core uses at most 71
rows, as stock does).

The mod reads the lock while the trig plays:

```c
#include "analog-rytm-mk2/lock.h"

int v = core_lock_value(track, STORE(my_depth));   /* min..max, or -1: none */
int depth = v >= 0 ? v : core_store_get(STORE(my_depth), sound, 0);
```

`core_lock_value(track, field)` is the lock of the trig last played on the
track (0..12), set with the trig's other locks before it sounds, or -1 when
that trig has none. It stays through STOP and a pattern or kit change until
the track's next trig, as stock's own locks do, and a project load or CREATE
NEW clears it (-1) on every track. A set or a turn moves in whole steps from the sound's
value, clamped to the parameter's `min..max`. A lock above 127 takes two of
the pattern's rows for its track.

Mod locks follow the trigs they belong to through copy, paste, clear and
undo of a trig, page, track or pattern, and through a trig shift.

A pattern's SysEx dump carries its mod locks with a marker of the build's
layout ID, and a received pattern keeps them only when the marker is the
receiving build's own; a project of a layout the build doesn't read loads
without them. Lock codes are a build's own, so a mod lock never lands on
another build's parameter.

Live recording records a mod parameter as it records a stock one: its
knob turned, or its NRPN or CC received, locks the value on the step the
track plays (a lock trig where the step has no trig).

### Locks a mod keeps itself (core-ar2 0.11, Analog Rytm MKII)

A mod that keeps its locks somewhere of its own (in RAM, or on a computer
it talks to) takes stock's lock calls for its knobs instead of core's
ledger. Its knob ids start at 555 (`CORE_PARAM_LOCK_FIRST`): stock's
records are 0..468 and core's lockable parameters take 469..554. With
`analog-rytm-mk2/pages.h`:

```json
{"to": "core_param_locks", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_locks", 0]]}
```

```c
#include "analog-rytm-mk2/pages.h"
const struct core_param_lock my_locks = {560, 563, my_get, my_turn, my_set, my_clear,
                                         my_label, my_name};
```

With a trig held, a turn of one of these knobs on the current track (0..11,
12 on the FX track) calls the entry once for each held trig, with the
track and the step:

- `get(id, track, step)`: the step's lock (8.8), or -1. It runs for every
  knob each time the page draws with a trig held, so it answers from RAM.
- `set(id, track, step, value)`: a turn's first call on a step without a
  lock, with the knob's value without one; also a paste's lock. 1 when kept.
- `turn(id, track, step, delta)`: each turn after it; the new lock, or -1.
  A lock it answers marks the project modified.
- `clear(id, track, step)`: the trig's lock cleared (FUNC held and the knob
  pushed; a push alone sets a lock that isn't there).
- `label(id)`, `name(id)`: the knob's label (4 characters) and the header's
  name (up to 32; the header shows the first 13), on any page that shows
  the id; 0 for stock's, which shows ERR / ERROR above 468.

Live recording calls `turn` with `CORE_LOCK_RECORDING` (0x100) in the step
argument, after a `core_params` entry took the turn of the knob with no
trig held: the step is the one the track plays (`step & 0xff`), and core
has put a lock trig there when it had none, as it does for its own locks.

A `core_params` text entry for the id gets the lock's value with a trig
held; `core_held_step(&track)` gives that trig's step and track (-1: none).
Without a text entry, the knob's value shows as a number.

The linker refuses a `core_params` or `core_param_locks` entry whose ids
take 469..554, a `core_param_locks` entry below 555, and entries of two
mods that share an id from 555.

**Knob ids by count (core-ar2 0.13).** Rather than pick ids from 555 up,
declare how many the mod needs in mod.json, `"knobs": 4`, and use
`__knobs + k` for knob k. The linker gives each mod its own run past every
other mod's ids and keeps it from build to build in the lockfile
("Knob ids" below):

```c
#include "analog-rytm-mk2/pages.h"
CORE_KNOBS;                         /* extern char __knobs[] */
const struct core_page my_page = {14, "MY PAGE", {CORE_KNOB(0), CORE_KNOB(1), CORE_KNOB(2), CORE_KNOB(3)}};
const struct core_param_lock my_locks = {CORE_KNOB(0), CORE_KNOB(3), my_get, my_turn,
                                         my_set, my_clear, my_label, my_name};
```

`CORE_KNOB(k)` is a constant in a const table (an `abs32`); a 16-bit field
in assembly, `.short __knobs + 2`, is an `abs16`. The addend must be below
the mod's `"knobs"`.

Keep your values by `id - CORE_KNOB(0)`, never by the id itself: a build
with other mods may give the mod other ids.

**Page ids by count.** In the same way, `"pages": 2` in mod.json gives the
mod two page ids from 12 up, past the ids other mods' `core_pages`,
`core_page_fns` and `core_view_pages` entries name, and `CORE_PAGE(k)`
(pages.h) is page k's id:

```c
CORE_PAGES;                         /* extern char __pages[] */
const struct core_page my_page = {CORE_PAGE(0), "MY PAGE", {CORE_KNOB(0), 0, 0, 0, 0, 0, 0, 0}};
const struct core_view_page my_view_page = {CORE_VIEW_COMP, CORE_PAGE(0), 0};
```

Page ids are not saved, so they may differ from one build to the next.

### Knob ids

On a device whose profile gives mods knob ids (`param_ids`: the Analog Rytm
MKII's start at 555, the Analog Four MKII's 0x200), a mod declares
`"knobs": n` and the linker gives it n ids in a row, the first its own
symbol `__knobs`. A relocation to `__knobs` is an `abs32` or an `abs16` with
an addend of 0..n-1, else refused, as is `"knobs"` on a device without
`param_ids` or a mod that defines `__knobs` itself.

The linker (`store.knobs`) gives the runs from
the first id up, by mod id, past every id a mod's `core_params` or
`core_param_locks` entry names in its own bytes, and checks the linked
entries again with their runs. The lockfile keeps them in `knobs` and
`freed_knobs` (`mod`, `first`, `count`) and `next_knob`, none of them in
the layout ID. A mod keeps its run while its count holds; one that leaves
keeps it in `freed_knobs` and gets it back when it returns; one whose count
changes keeps its first id when the new run has room there; any other takes
never-used ids from `next_knob` up. Only when those run out (past 65535,
which an `abs16` holds; the A4's 0x3fff) are freed runs
given out again. A build whose core keeps no lockfile gets the same ids for
the same mods. The build's manifest carries the runs as `knobs` (`{mod:
[first, count]}`).

### Machine slots and page ids


On a device whose profile gives mods machine slots (`machine_slots`: the
Analog Rytm MKII's hidden slots 34..52, those of the build's core), a mod declares `"machine_knobs": [k0, k1, ...]`, the knobs each of
its machines needs, and the linker gives machine i a slot whose parameter
records cover knobs 0..ki-1. A relocation to `__machines` with addend i
(an `abs32` or `abs16`) is written as machine i's slot itself, not as a
sum, so it fills a `core_machines` entry's slot field and nothing else.
The linker (`store.machines`, the same in `js/src/store.ts`) never gives
out a slot a mod claims by number (a `core_machines` entry that names its
slot, or a `machine:<n>` resource), and picks for each new machine, by mod
id, the free slot with the fewest knobs that has enough, then the lowest.
A slot is stored data (sounds and kits save their machine's number), so
the lockfile keeps each machine's slot in `machines` and `freed_machines`
(`mod`, `index`, `slot`, `knobs`), outside the layout ID: a machine keeps
its slot while the slot has its knobs; one that leaves keeps its slot in
`freed_machines` and gets it back when it returns; freed slots are given
out again only when no never-used slot fits. A claim by number on a slot
the lockfile gives a machine of the same build is refused, not moved. The
manifest carries them as `machines` (`{mod: [slot, ...]}`).
On a build with the Drive Loader (drive-loader-ar2 0.24), +Drive mods declare
`"machine_knobs"` too: the loader gives them the slots the flashed build
leaves, by the same rules, and keeps them in `/mods/.store`
([DRIVE-MACHINES.md](DRIVE-MACHINES.md)). Given that `.store`
(`--drive-store`), a build's new machines skip the +Drive's slots.

On a device whose profile gives mods page ids (`page_ids`: the Analog
Rytm MKII's start at 12, past stock's 0..11), a mod declares `"pages": n`
and the linker gives it n ids in a row, by mod id, past every id a
`core_pages`, `core_page_fns` or `core_view_pages` entry names in its own
bytes. `__pages` is the first, as `__knobs`. Page ids are not saved, so
the lockfile does not keep them: they can change from one build to the
next. The manifest carries them as `pages` (`{mod: [first, count]}`).
`"machine_knobs"` or `"pages"` on a device without them, or a mod that defines
`__machines` or `__pages` itself, is refused.

### Id pools

A mod may hand out ids of its own to the other mods of a build: a framework
mod's machines, say, whose number each sound saves. It declares the pool,
`"id_pools": {"machines": [1, 30]}`, and a mod that adds to it asks
for a count, `"pool_ids": {"machines": 2}`. A relocation to
`__pool_<name>` with addend i (`abs32` or `abs16`) is written as that mod's
i-th id, not as a sum. The linker (`store.pool_ids`, the same in
`js/src/store.ts`) gives each new id, by mod id, the lowest of the pool's
never-used ids. An id is stored data, so the lockfile keeps them in
`pool_ids` and `freed_pool_ids` (`pool`, `mod`, `index`, `id`), outside the
layout ID: an id stays with its mod while the mod asks for it; one whose mod
leaves (or asks for fewer) moves to `freed_pool_ids` and comes back when it
returns; freed ids are given out again, lowest first, only when no
never-used id is left. Without a lockfile the ids are given out the same
way. The manifest carries them as `pool_ids` (`{pool: {mod: [id, ...]}}`).
Two mods declaring one pool, a mod asking for ids from a pool no given mod
declares, a reference to a pool the mod asks nothing from, more ids asked
for than a pool has, and a mod that defines a `__pool_` symbol itself are
refused.
On a build with the Drive Loader (drive-loader-ar2 0.20, drive-loader-a4mk2 0.8), +Drive mods declare and ask pools
too: the loader gives them the ids the flashed build left free, from the
pool's top down, and keeps them in `/mods/.store` ([DRIVE-POOLS.md](DRIVE-POOLS.md)). Given that `.store` (`--drive-store`), a build's new ids skip
the +Drive's.

### Knob faces (core-ar2 0.15, Analog Rytm MKII)

A mod that gives a stock page a different meaning for some sounds, but
wants the values to stay the sound's own (stored, p-locked, slid, on the
LFO and MIDI), keeps stock's ids and changes their faces. With
`analog-rytm-mk2/pages.h`:

```json
{"to": "core_knob_faces", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_faces", 0]]}
```

```c
static const struct core_knob_face harm = {"HRM", "Harmonics", 94, 0, 0, 127 << 8, 64 << 8};
static const struct core_knob_face *my_face(int32_t id, void *sound)
{
    return id == 39 && runs_mine(sound) ? &harm : 0;    /* 0: stock's face */
}
const struct core_knob_faces my_faces = {39, 46, my_face};
```

- `face(id, sound)`: `sound` is the live sound the page edits, or 0 where
  stock passes only the id (the UI record, the range, the graphic), meaning
  the current track's. It is called in the UI task, often: answer from RAM.
- `label`, `name`: 0 keeps the record's.
- `look`, `ui`: as in `core_knob_looks` (below); 0 and 0 keep the knob's
  own look.
- `min`, `max`, `def`: when min < max, the range and default. Stock's
  setter clamps every write to them, so a value outside stays only until
  it is next turned or locked.

The value's text is a `core_params` entry's, which may answer stock ids.
A mod's own ids (555 up) take faces too, for a knob whose value the mod
keeps but whose face changes with the sound (smpl-knob-c's knob C). The
linker refuses an entry whose ids reach 469..554.

### Knob flags (core-ar2 0.17, Analog Rytm MKII)

A knob of the mod's own (555 up) that should open a destination list when
turned or pushed, as LFO DEST does, sets the list flag stock reads from the
parameter record, which an own id doesn't have. With
`analog-rytm-mk2/pages.h`:

```json
{"to": "core_knob_flags", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_flags", 0]]}
```

```c
CORE_KNOBS;
/* {first, last, flags} */
const struct core_knob_flag my_flags = {CORE_KNOB(0), CORE_KNOB(1), CORE_KNOB_LIST};
```

- `flags`: added to the record's. Only `CORE_KNOB_LIST` is honoured; core
  masks the other bits off.
- Give the ids a look too (`core_knob_looks`, look 67 draws LFO DEST's
  knob); the value and its text stay your `core_params` entry's.
- `core_knob_list_id`: the knob the last list was created for. Own ids all
  have container index -1, so with two list knobs this says whose it is.

Stock ids never change. The linker refuses an entry below 555 and two
mods' entries that share an id. A mod that gated the flag reads itself
(lfo-rnd 1.4) clashes with core 0.17 at those sites.

### Knob looks (core-ar2 0.13, Analog Rytm MKII)

A knob id of the mod's own (555 up) has no stock records: without more,
stock draws it as record 0's dial with a range of 0..0, so its pointer
never moves, whatever the value. To draw it as any stock knob draws (a
switch, a select box, a bipolar dial, a dial with its own steps), give the
ids a look in `core_knob_looks`, with `analog-rytm-mk2/pages.h`:

```json
{"to": "core_knob_looks", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_looks", 0]]}
```

```c
CORE_KNOBS;
/* {first, last, look, ui, min, max} */
const struct core_knob_look my_looks = {CORE_KNOB(0), CORE_KNOB(0), 457, 0, 0, 0};  /* CB TEST's switch */
```

- `look`: a stock id (1..468). The knob takes its UI record (the graphic,
  the parts its flags draw, the turn's steps, its pop-ups) and its range.
  Pick an id whose knob looks as yours should; any id with the same record
  looks the same. `examples/look-check-ar2/looks.h` lists one sample id of
  each of 1.74's 87 looks, and its `looks_table.py` prints their stock names
  and the ids that share each from your own OS file.
- `min`, `max`: when min < max, the knob's range (8.8) in place of look's:
  the pop-ups and the header take it, and core moves the value the graphic
  draws from min..max onto look's range (0..127 where look's is 0..0), so a
  dial is at its start at min and at its end at max.
- `ui(id)`: when not 0, an 84-byte UI record of your own for the id, or 0
  for look's. Build it once from a stock one,
  `memcpy(mine, core_knob_stock_ui(94), 84)`, and change fields (flags +0,
  steps +4..+0x10, delegates +0x14, +0x24 the graphic, +0x34, +0x44): stock
  builds its records at boot, so copy at the first call, not in `ev_boot`.
  Its pointer is read from %a0 (in assembly, return it in %a0 and %d0).

The label and name stay your `core_param_locks` entry's, the value and its
text your `core_params` entry's; nothing else of the stock parameter (its
sound slot, its lists, MIDI) comes with its look. The linker refuses an
entry below 555 and two mods' entries that share an id.

### Step tags (core-ar2 0.11, Analog Rytm MKII)

A mod that keeps a record of its own for some steps (for the Sidecar mods,
on the computer they talk to) gives each such step a tag: a 16-bit handle
(0..65534) to its record. Core moves the tag wherever stock moves the step
(trig copy and paste, a page, track or pattern copy, paste, clear and undo,
a trig shift, a pattern switch, RELOAD PATTERN) and drops it where stock
clears the step. With `analog-rytm-mk2/steps.h`:

```json
{"to": "core_step_owners", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_owner", 0]]},
{"event": "ev_steps", "fn": "my_steps", "order": 50}
```

```c
#include "analog-rytm-mk2/steps.h"
const struct core_step_owner my_owner = {"MINE"};

int me = core_step_owner(&my_owner);              /* 0..7 */
core_step_tag_set(pattern, track, step, me, 17);  /* -1 clears */
int h = core_step_tag(pattern, track, step, me);  /* 17, or -1 */
```

Patterns are 0..127 (A01..H16), tracks 0..12 (12 the FX track), steps
0..63; the calls run in the UI task, and the tables exist from the first
`ev_tick` (`core_step_tables`). `core_step_pattern_now` is the pattern the
UI edits.

Tags are RAM only: never in a saved project, the pattern's rows or a SysEx
dump. The mod keeps its own copy of each pattern's tags and puts them back
with `core_step_tag_set` at `ev_project` and on RELOAD. To keep its copy
current it follows `ev_steps(kind, pattern, track, step, n, owner)`, which
core sends at `ev_tick`, after stock's change:

- `CORE_STEPS_MOVED`: tags came into a run of `n` steps from (track, step),
  counted across tracks (track * 64 + step). Read them with
  `core_step_tag`. A handle may now be on two steps (a paste), so copy the
  record before writing either.
- `CORE_STEPS_DROPPED`: tags left those steps.
- `CORE_STEPS_RELOAD`: patterns `pattern` .. `pattern + n - 1` were loaded
  from storage (project load, a SysEx pattern) and have no tags.
- `CORE_STEPS_LENGTH`: a length or scale setting changed (`n` says which,
  `step` is the value, `track` -1 for the pattern's own).
- `CORE_STEPS_RESYNC`: more changes than the queue holds; read the
  pattern's tags again.

`core_step_tags(owner, fn)` calls `fn` for every tag the owner has: in the
patterns, then in the copies outside them (the clipboards, the undo
buffers) with pattern -1. A handle the walk finds nowhere is free to
reuse. Each owner costs 214,656 bytes of RAM outside core's area; a
pattern switch with every step of both patterns tagged costs about 0.4 ms
of the UI task, and nothing runs in the audio interrupt.

### Moments (core-ar2 0.11, Analog Rytm MKII)

Events and calls for stock moments a mod would otherwise find with its own
sites, with `analog-rytm-mk2/moments.h`:

```json
{"event": "ev_sysex_in", "fn": "my_sysex", "order": 50},
{"event": "ev_kit", "fn": "my_kit", "order": 50},
{"event": "ev_project_slot", "fn": "my_slot", "order": 50}
```

- `int32_t my_sysex(data, len, iface)`: every SysEx message in (not the
  universal F0 7E ones), in the MIDI task, before stock. Return nonzero to
  take it; nothing after you sees it.
- `core_midi_try_send(len, msg)`: one whole MIDI message out of USB, 1 sent
  or 0 not now; it never waits. From the sequencer's or the audio
  interrupt it goes out at once when the sender has room and no task is in
  it, else it is queued (1,024 bytes, at most 128 a message) and sent at
  the next sequencer tick or `ev_tick`, in order. `core_usb_midi_up()`
  says whether USB is on and the host has configured the MIDI port.
- `core_midi_din_try_send(len, msg)` (core 0.15): the same for the DIN MIDI OUT port,
  a whole message of up to 256 bytes into stock's DIN sender, 1 sent or 0
  not now (no room, or OUT PORT FUNC is DIN24 or DIN48); it never waits,
  from any task or interrupt. `core_midi_din_up()` says whether the port
  is a MIDI port.
- `core_track_mutes()` and `core_set_track_mutes(mask)` (core 0.15), bit t for track
  t (0..12): the mutes as the mute screens show them, set the way
  Overbridge's settings write sets them (the engine and the screens follow,
  no MIDI goes out). UI task.
- `core_current_kit()`, `core_current_track()`, `core_current_pattern()`
  (-1 for none) and `core_current_kit_item()`, `core_current_sound_item()`,
  `core_current_pattern_item()` for `core_store_get` and `core_store_set`,
  and `core_kit_item(k)`, `core_pattern_item(p)` for any kit or pattern
  (the items `core_handle_fields` passes);
  `core_project_name()`, 16 bytes (at `ev_project_save`'s pre 1 of a SAVE
  AS, already the new name).
- `my_kit(kit, how)` at `ev_tick`: `CORE_KIT_SELECTED` when the UI's
  current kit changes or is chosen again, `CORE_KIT_PUSHED` when a kit's
  whole data went to the engine (RELOAD KIT, a project load, CREATE NEW, a
  SysEx kit). A select doesn't reach the engine at once: each track takes
  the new kit at its next trig. `CORE_KIT_SAVED` (core 0.37) when the
  working kit is saved into a kit's saved copy (SAVE KIT, a SysEx kit to a
  slot) and `CORE_KIT_RELOADED` when a kit's working copy is set back to
  its saved copy (RELOAD KIT; kit -1 for the reload of every kit).
- `ev_machine_set` (core 0.37), `f(pre, sound, machine, track)` in the UI
  task, before (pre 1) and after (pre 0) stock's SRC machine setter, every
  route to a new SRC machine: the SRC page, MIDI CC 15 and NRPN, a page's
  paste and clear, Overbridge. One site for every mod that follows a
  machine change (smpl-machines 0.7 uses it). Read the sound after: stock
  can return without writing.
- `ev_live_rec` (core 0.37), `int32_t f(track, note, vel, step)`: a trig
  live recording is about to write into the current pattern, before stock
  writes it; nonzero takes it (stock writes nothing).
- `my_slot(slot, how)` at `ev_tick`, for a +Drive slot written outside a
  save: `CORE_SLOT_CLEARED` (the manager's CLEAR or INIT NEW: a new, empty
  project in the slot), `CORE_SLOT_INIT` (the live project initialized in
  place through Transfer's clear; `ev_project` 0 came first; LOAD
  PROJECT's CREATE NEW has no slot event), `CORE_SLOT_PASTED`,
  `CORE_SLOT_RENAMED` and `CORE_SLOT_DELETED` (core 0.37), with
  `CORE_SLOT_FAILED`.
- A storage field declared `"handle": true` holds a handle on something the
  mod keeps elsewhere, 0 for none (no `"lock"`, no `"init"`).
  `core_handle_fields(fn)` calls `fn(field, item, index, value)` for every
  item of the live project whose handle is not 0, so the mod can list every
  handle a project uses. A core without the table `core_handles` refuses
  the mark at link time.

### Moments (core-a4mk2 0.9, Analog Four MKII)

The Rytm's moments, above, with `analog-four-mk2/moments.h`: `core_midi_try_send` and `core_usb_midi_up`,
`core_project_name()`, `"handle": true` fields with
`core_handle_fields` (4 sounds a kit, 6 tracks a pattern, no sound pool),
the current kit, track (0..5: 4 FX, 5 CV) and pattern with their items, and
`ev_kit`. The SysEx handler is std1's
`ev_sysex_in` (core-a4mk2 0.7). What differs is in
mods/core-a4mk2/README.md, "Moments".

### The sequencer (core-ar2 0.11, Analog Rytm MKII)

The sequencer clock's steps and ticks as events, with
`analog-rytm-mk2/seq.h`:

```json
{"event": "ev_seq_step", "fn": "my_step", "order": 50},
{"event": "ev_seq_tick", "fn": "my_tick", "order": 50},
{"event": "ev_transport", "fn": "my_transport", "order": 50}
```

All three run in the clock's interrupt, at the end of a tick (96 a quarter
note): keep them short, never wait, and send MIDI only with
`core_midi_try_send` (sent at once from there when it can, else queued).

- `my_step(steps, trigs)`: on a tick where tracks reached a step boundary,
  bit t of `steps` for each such track (0..12, 12 the FX track), and of
  `trigs` when its next step plays a trig: one step ahead of the sound.
  A trigless lock trig counts as a trig; a step without one, a failed
  condition or probability is no trig;
  microtiming and retrigs add no calls. Each track keeps its own speed.
  The first step after PLAY comes first on the PLAY tick, with
  `CORE_SEQ_FIRST` in `steps`; its mod locks are set then
  (`core_lock_value`).
- `my_tick()` each tick, playing or stopped; `my_transport(state)` when the
  play state changes.
- `core_transport()` (1 playing, 0 stopped), `core_pattern_now()`,
  `core_pattern_next()` (the pattern playing when none is queued),
  `core_tempo()` (BPM x 120), `core_track_speed(t)` (0..6, 2 is 1x) and
  `core_track_step(t)` (the step starting now), `core_track_length(t)`
  (where the track's steps wrap as the clock plays them) and
  `core_step_trig(p, t, step)` (`CORE_STEP_NOTE` a trig that triggers the
  sound, `CORE_STEP_LOCK` a trigless lock trig, 0 none; euclid-aware; pass
  `core_pattern_next()` for a step past a pattern change); the audio block count is
  `core_block` (`analog-rytm-mk2/load.h`).
- `ev_trig_vel` (core 0.37), `int32_t f(track, vel)`: the velocity a
  sequencer trig plays, in the clock's interrupt; each handler gets the one
  before's and returns the velocity to play.
- `core_trig_veto` (core 0.39, `analog-rytm-mk2/voice.h`): a byte per
  track (0..11); while a track's byte is nonzero the audio interrupt's trig
  intake skips its trigs and releases, so its voice is not taken and stock
  plays nothing for it, while the sequencer's MIDI out still goes. A mod
  owns one bit (`CORE_VETO_MACHINE`, `CORE_VETO_LEGATO`, `CORE_VETO_LINK`),
  sets it with `core_trig_veto_set(track, bit)` before the trig it means to
  stop, and clears it with `core_trig_veto_clear`.
- `ev_param_block` (core 0.37), `void f(pre)`: around stock's LFO pass over
  the tracks' parameter words, once an audio block, in the audio interrupt;
  a mod that moves stock's own parameters for a block writes them with
  pre 0, after the LFO and before the voices read them.
- `ev_analog_frame` (core 0.37), `void f(uint32_t *frame)`: the analog
  voices' control frame, once an audio block, before stock sends it;
  `ev_voice_start` and `ev_voice_end` say which track owns each voice.
- `core_track_words(t)` (core 0.37): track t's (0..12) 42 parameter words
  after its p-locks and before the LFO, as `ev_param_block`'s pre 1 sees
  them (the send levels among them).

### Dial scale and held pads (core-ar2 0.11, Analog Rytm MKII)

A lockable parameter narrower than the dial (a 4-bit field, say) whose
knob your `core_params` get shows on 0..127 gets a `core_param_scales`
entry for the knob's id (`analog-rytm-mk2/lock.h`), so a held trig's or
scene's lock, its NRPN or CC and core's text agree with the knob:

```json
{"to": "core_param_scales", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_scale", 0]]}
```

```c
const struct core_param_scale my_scale = {449, 450, 0, 0, 0}; /* core's linear map */
```

- `show(id, field value)` answers the dial's 8.8 and `unshow(id, dial)`
  the field's value; with both 0 core maps round((v - min) * 127 / (max -
  min)) and back. Give both or neither: `show` must not decrease, and core
  clamps the dial to `[show(min), show(max)]` before your `unshow` (0.23).
- A turn with a trig or a scene's pad held moves a whole field step on
  core's map. With your own `show` and `unshow` (0.23) it moves whole dial
  steps through them, keeping the result only if it moves the way the turn
  goes (else one field step): a knob whose `show` is a zone index and
  `unshow` the zone's lowest value moves a zone a detent.
- With a performance's pad held the page gets the depth in dial steps, and
  core writes its text as a signed number unless `flags` has
  `CORE_SCALE_DEPTHS`. `core_held_kind(view)` (`pages.h`) tells a knob you
  draw yourself whether the value is a scene's lock (`CORE_HELD_SCENE`) or
  a depth (`CORE_HELD_PERF`).
- Values a page doesn't read stay the field's: `core_lock_value`,
  `core_scene_value`, `core_perf_offset`, `core_param_value`, stock's copy
  and paste.
- A trig-held lock on a knob that borrows another machine's record goes to
  core (0.11): stock takes a common parameter, or one of the sound's own
  machine, and on the FX track no machine's.

### Payloads (core-ar2 0.11, Analog Rytm MKII)

A mod can ship data with its code, such as code another processor loads,
in a `.payload` section (`analog-rytm-mk2/payload.h`):

```
        .section .payload, "a"
        .globl  my_blob
my_blob:
        .incbin "blob.bin"
```

- The linker places it in the mods' area after every mod's code and tables,
  and the boot copier copies it there with them, before the OS starts. The
  mod's own symbols (`my_blob`) reach it like any other.
- `core_payload(id, &len)` finds a mod's payload by its id,
  `core_payload_id("my-mod")` (the FNV-1a hash of the mod's id), so another
  mod can find it; `core_payloads` lists them all, `{id, addr, len}`, ending
  with a zero entry. One payload a mod.
- Room: with core-ar2 0.21 the mods' area is 0x47B48000-0x47FFF000, 4.7 MB
  for code, tables, payloads and `.bss` (0.11..0.20: from 0x47B10000, 5 MB,
  which reaches stock's USB feedback ring past 221 KB); a build past it is
  refused, with the
  room left for payloads. The tighter limits are the OS file's: the payload
  is part of the main OS the bootloader unpacks in place, so its packed
  size comes out of the flash budget (about 1 MB with core alone), and a
  payload that packs much smaller than it is (long runs, repeated blocks)
  overtakes its own input. The patcher refuses either and says by how much.
  A 1 MB payload that packs to about 80 % fits beside core and a check mod
  (sidecar-check-ar2 part 6).

### Payloads (core-a4mk2 0.6, Analog Four MKII)

The Rytm's payloads, above, with `analog-four-mk2/payload.h`. From
core-a4mk2 0.6 the mods' area is 0x45650000-0x47C00000, 37.7 MB for code,
tables, payloads and `.bss` (docs/DEVICES.md, the Analog Four MKII); a
build with core-a4mk2 0.5 or older keeps the 128 KB at 0x47BE0000. As on
the Rytm, the flash budget is the tighter limit for a payload, and the
patcher says by how much a build is over.

### Screen calls (core-ar2 0.13, Analog Rytm MKII)

Text in stock's own fonts, a key handed back to stock, whether a stock
overlay is up, the TRK LEVEL readout and stock's progress box
(`analog-rytm-mk2/screen.h`; ask for `"core": "0.13"` in `resources`).
All are for the UI task: `ev_tick`, `ev_draw`, `ev_key`, `ev_enc` and what
they call. `examples/screen-check-ar2` uses each of them.

- **Text.** `core_text_draw(bmp, font, x, y, align, str)` draws `str` in
  one of stock's 17 fonts (16 is the main screen's), or font 17
  (`CORE_FONT_LIST`, the menus' small font: SAMPLING, the +Drive
  browser), with stock's own routine, into `ev_draw`'s frame or a bitmap you make over your own
  buffers with `core_bitmap_init` (`CORE_BITMAP_SIZE` bytes; 1 KB of bits
  for 128 x 64). `y` counts from the bottom: for a glass top row `t`, pass
  `64 - core_font_height(font) - t`. `align` is `CORE_ALIGN_LEFT`,
  `_CENTRE` or `_RIGHT`, with `CORE_TEXT_INVERT` for light text on a set
  bar. A `%` in `str` is drawn as a `%`. `core_text_width` measures.
- **Keys back to stock.** `core_stock_key(ev)` hands a key event to stock
  alone, skipping the other mods' handlers. To act on a key and let stock
  have it later, return 1 from `ev_key`, keep a copy of the event
  (`CORE_KEY_EVENT_SIZE` bytes) and hand the copy over from `ev_tick`.
  A key pressed while one of stock's wait popups (DELETING...,
  CLEARING..., WAIT) covers a background job never reaches `ev_key`
  handlers or stock, press, repeats and release, and `core_stock_key`
  answers 1 for its events; encoder turns still arrive (the rule and its
  two tests: the keys section of `mods/core-ar2/screen.c`).
- **Overlays.** `core_stock_overlay()` answers `CORE_OVERLAY_VIEW` while a
  stock menu or overlay view is stacked over the main screen (TEMPO, SCALE,
  the FUNC + key menus, a browser, TRK held), `CORE_OVERLAY_WINDOW` while
  a stock window is up (a popup, a confirm box, a progress box) and
  `CORE_OVERLAY_SCREEN` while the main screen isn't up at all (GLOBAL).
  The pad modes' views don't count. A mod that draws over the screen steps
  aside while it is not 0. A mod that holds the whole screen keeps
  `core_top_view()` from when it opened, and steps aside (no drawing, keys
  to stock) while another view is on top, such as OS upgrade's screen.
- **The TRK LEVEL readout.** After a LEVEL turn that reached stock,
  `core_level_readout()` counts down 47 ticks (2.35 s, inside stock's own
  readout). Save the header's field with `core_level_field_save` before you
  draw over it and put it back with `core_level_field_put`, and stock's
  `TRK LEVEL <v>` shows through your page.
- **The progress box.** `h = core_progress_open("TITLE")` shows stock's
  progress box (up to four at once), `core_progress_set(h, done, total)`
  fills its bar and `core_progress_close(h)` takes it away. The box takes
  no keys: catch NO in your `ev_key` and close it. Stock draws it before
  `ev_draw`, so a mod drawing a full screen there covers it;
  `core_progress_draw(h, bmp)` (core-ar2 0.34) draws it again on top.

### Mod folders in the +Drive browser (core-ar2 0.15, Analog Rytm MKII)

A folder of a mod's own after the +Drive's root entries in SETTINGS >
SAMPLES and the sample slot browser, browsed with the browser's own keys
(`analog-rytm-mk2/drive.h`; the internals in `mods/core-ar2/drive.c`'s
header). `examples/drive-check-ar2` uses each part.

- Contribute a `struct core_drive_folder` to `core_drive_folders`: its
  name and `list`, `entry`, `parent` and `load`. Folder 0 is the mod's
  folder; the mod numbers the others (1..1022) and gives each folder's
  entries in order, subfolders and files (at most 1023).
- `list(folder)` runs in the UI task at each read of the folder, and for
  folder 0 when the root is listed. It must not wait: answer -1 while the
  listing is not in, ask for it, and call `core_drive_refill(f, folder)`
  (any task) once it is complete; the browser reads the folder again at its
  next UI tick.
- `load(folder, i)`: LOAD TO PROJ on a file. Nonzero takes it (it counts
  as loaded, nothing reaches the Rytm's sample memory), 0 refuses it.
- The folder is read-only, as core owns stock's filesystem calls: no
  CREATE DIR, RENAME, DELETE, MOVE or UPLOAD in it, no path for its
  entries, and no real root entry with its name. Real paths pass through
  unchanged, and the USB transfer and the Drive Loader never see a mod
  folder. At most 8 show; a name is 1..23 characters, never `mods`, and a
  real root entry of the same name hides the mod's.

### Pads and LEDs (core-ar2 0.15, Analog Rytm MKII)

A pad strike before stock plays it, and pad and key LEDs a mod colours
(`analog-rytm-mk2/pads.h`; ask for `"core": "0.15"` in `resources`; the
internals in `mods/core-ar2/pads.c`'s header). Both run in the UI task. `examples/pad-check-ar2` uses each.

- **`ev_pad`**, `int32_t f(int32_t pad, int32_t value, int32_t flags)`:
  each of the 12 pads' (0 BD .. 11 CB) strikes (`CORE_PAD_DOWN`, value the
  velocity), releases (`CORE_PAD_UP`) and pressure (`CORE_PAD_PRESSURE`,
  0..32640), with `CORE_PAD_FUNC` while FUNC is held. Return nonzero to a
  strike to take it: stock doesn't play the sound, send the note or select
  the track, and gets neither the pressure nor the release of that touch.
  A strike stock got keeps its release, whatever you answer. The pad's key
  event (ids 0x90..0x9b) still comes to `ev_key`: a strike taken there
  alone still sounds. `core_pads_taken()` gives the pads a mod holds now.
- **`ev_leds`**, `void f(void)`, every UI frame after every mod's
  `ev_tick`: call `core_led(led, colour)` for each LED you want this
  frame, colour an index in the panel's palette (0 dark). It stays over
  whatever stock does with that LED (on, off, blink, the track's colour)
  until a frame in which no handler sets it; then stock's colours come
  back. `led` is stock's LED number: `CORE_LED_TRIG(k)` the trig keys,
  `CORE_LED_PAD(p)` the pads.

### The sample intake and the sample-layer mute (core-ar2 0.23, Analog Rytm MKII)

Both run in the audio interrupt (`analog-rytm-mk2/voice.h`; ask for
`"core": "0.23"` in `resources`).

- **`ev_sample_intake`**, `void f(uint32_t *masks)`, once a block before
  the voices' engines and the sample player: `masks[CORE_INTAKE_START]`
  holds bit v for each voice slot whose sample starts this block,
  `masks[CORE_INTAKE_STOP]` for each that stops. Clear a start bit and the
  sample doesn't start; set a stop bit and stock stops it as it stops any
  sample. Handlers run in `order`, each seeing the last one's masks.
- **`core_sample_mute[8]`**: store 1 into slot v's byte in every block its
  sample layer should be silent, from an `ev_sample_intake` handler or a
  machine's engine. Core clears the byte once used, so never store 0; the
  slot is unmuted in the first block nobody stores 1. A hard cut, whatever
  the skip settings (mods/core-ar2/SKIPS.md, "The sample-layer mute (0.23)").

### The FX send buses (core-ar2 0.27, Analog Rytm MKII)

**`ev_fx_sends`**, `void f(int32_t *delay_bus, int32_t *reverb_bus)`
(`core_fx_sends_fn`, `analog-rytm-mk2/fx.h`; ask for `"core": "0.27"`),
once a block in the audio interrupt, after the send mixer has built the
delay's and the reverb's send buses from the eight voices and before
either effect reads them. Add your own audio to either bus, and it comes
out through the DELAY and the REVERB as a track's send does. Each bus is
`CORE_FX_BUS_FRAMES` (32) stereo frames, L then R, signed 32-bit words.
Handlers run in `order`, each seeing what the earlier ones added. Keep a
handler short, with little stack. It may use the MAC unit: it starts with
the block's MACSR and MASK and the accumulators clear, and core puts all
of it back. The FX skip judges the buses after the handlers
(mods/core-ar2/SKIPS.md, "The FX skip (0.16)"). Modwerk's Rytm base has
the same event under the same name (`modwerk/fx-sends.h`), so its mods
need no companion for it.

### USB input gain (core-ar2 0.15, Analog Rytm MKII)

Stock cuts the USB input before it mixes it in, by the step AUDIO
ROUTING's USB TO MAIN [dB] sets: four steps 6 dB apart, from the most cut
to none. A mod may hold one of those steps in its place
(`analog-rytm-mk2/usbin.h`; the internals in `mods/core-ar2/usbin.s`'s
header). `examples/usb-gain-check-ar2` uses each call.

- **`core_usb_in_gain(who, step)`**, UI task: hold `step`
  (`CORE_USB_IN_CUT18` .. `CORE_USB_IN_NONE`, 0..3) for `who`, any address
  of your mod's own, the same each call; `CORE_USB_IN_RELEASE` lets your
  hold go. 0 done, -1 refused: another mod holds it, `who` is 0 or the
  step is not one of the four. The setting is never written: when you let
  go, it applies again.
- **`core_usb_in_step()`** is the step in force (held or the setting's),
  **`core_usb_in_holder()`** who holds it (0 for nobody).

The Rytm takes one stereo USB pair there, so a held step applies to
whatever arrives on it, a DAW's audio as well as yours: hold it only while
you need it. Only stock's own steps can be held, so the input is never
mixed in louder than stock mixes it with the setting at its top.

### USB return level (core-ar2 0.35, Analog Rytm MKII)

The Rytm mixes the first two channels of its USB input (the host's MAIN
L/R in Overbridge mode) into its digital main with one fixed coefficient,
on every USB mode's path. In Overbridge mode no setting reaches it: USB TO
MAIN [dB] acts only in USB AUDIO/MIDI mode, before this mix. A mod may hold
a factor on that coefficient (`analog-rytm-mk2/usbmix.h`; the site in
`mods/core-ar2/usbmix.s`'s header). `examples/usb-mix-check-ar2` uses each
call.

- **`core_usb_mix_gain(who, factor)`**, UI task: hold `factor` (16.16,
  `CORE_USB_MIX_MIN` x1/16 .. `CORE_USB_MIX_MAX` x2, `CORE_USB_MIX_UNITY`
  is stock's level) for `who`, any address of your mod's own, the same each
  call; `CORE_USB_MIX_RELEASE` lets your hold go. 0 done, -1 refused:
  another mod holds it, `who` is 0, the factor is out of range or the stock
  instruction core reads the coefficient from is not there. Nothing is
  written: when you let go, stock's level applies again. A changed factor
  goes from the old coefficient to the new one in one block.
- **`core_usb_mix_factor()`** is the factor in force (`CORE_USB_MIX_UNITY`
  while nobody holds it), **`core_usb_mix_holder()`** who holds it.

It applies to whatever arrives on those two channels, a DAW's audio as
well as yours: hold it only while you need it. Above unity the return is
louder than stock can mix it, and the mix saturates, so a host's
full-scale return has less headroom than with stock.

### Menu rows (core-ar2 0.37, Analog Rytm MKII)

A mod may add rows to stock's menus (`analog-rytm-mk2/menus.h`; the site in
`mods/core-ar2/menurows.s`, the logic in `menurows.c`). Every stock menu
adds its rows one by one through one routine (0x400727f2, also the base
menu's virtual add); core takes its entry and knows the menu by the
constructor the call comes from. A `core_menu_rows` entry is
`{menu, after, make}`: while stock builds menu `CORE_MENU_*`, right after its
stock row `after` (counting from 1; 0 is before the first), core calls
`make(menu)`, which returns a row (stock's 0x54-byte item) for core to add,
or 0, having added rows itself with `core_additem` or none. Rows a mod or
core adds are not counted as stock's. A menu built again counts from 0
again, and `make` runs again: build the row anew each time. UI task.
`examples/menu-rows-check-ar2` adds two rows to the KIT menu and one to
the TRACK menu.

The menus: SETTINGS's rows, KIT, PATTERN, PROJECT, the sound setup menu,
TRACK, SONG, SEQUENCER and MIDI CONFIG (the constructors in `menus.h`).
`core_sound_rows` (0.34) are the sound setup menu's rows after its row 1,
added before that place's `core_menu_rows` entries. `ev_settings`
(`core_setting_add`) still adds SETTINGS's rows after its last row, at its
own site: that place is not a stock row's count.

### Record events (core-ar2 0.37, Analog Rytm MKII)

For a mod that keeps something of its own per item outside the project,
keyed on the project's stamp `core_x_id`, a scope and the item's extension
record handle (`core_xh_sound`, `core_xh_kit`, `core_xh_pattern`; "Extension
storage" above), core tells what happens to those keys (`analog-rytm-mk2/store.h`;
`mods/core-ar2/extio.c`). `ev_ext` handlers, `f(what, a, b, c)`, run in the
UI task at its tick, with the events queued since the last tick in order and
then the records freed:

- **`CORE_EXT_ID`**: the stamp changed, or a project loaded (told after
  every load, even with the stamp unchanged): `a` the id, `b` the count, `c`
  the id before, and why: `CORE_EXT_NEW` (CREATE NEW, or a project with no
  stamp), `CORE_EXT_LOAD` (LOAD PROJECT: the records as saved in the slot, so
  a reload without a save drops what changed since), `CORE_EXT_KEEP` (the
  boot's working state, or a recall of the project in hand: the records as
  they were), `CORE_EXT_BARE` (a load that came without its records, all at
  defaults), `CORE_EXT_SAVE_AS` (a save into another slot: a new id, count 1)
  or `CORE_EXT_SAVE` (a save into the records' home: the count goes up).
- **`CORE_EXT_SPLIT`**: an item about to write a record it shared (a copy
  not yet saved apart) got a copy of its own: `a` the scope, `b` the handle
  copied, `c` the copy's.
- **`CORE_EXT_GIVEN`**: an item got a record: at defaults on its first
  write, or with the clipboard's or the sound library's bytes.
- **`CORE_EXT_FREED`**: a record no item names was zeroed (after a load, or
  at a save) or may be given again; a later `SPLIT` or `GIVEN` of that handle
  in the same tick drops it.
- **`CORE_EXT_LOST`**: the queue (64 events) was full: read the state again.

The scope is `STORE_SOUND`, `STORE_KIT` or `STORE_PATTERN`. Splits and gives
can come from the audio interrupt (a field's set); the queue is filled with
interrupts masked. **`core_ext_handle(scope, item, make)`** is an item's
handle, 0 for none; with `make` the item first gets a record of its own as a
field's set does, so an item with no fields set yet has a key too.

Subscribing to `ev_ext` is enough: a build with a handler, flashed or a
+Drive mod's, keeps the stamp and gives every sound, kit and pattern a
handle even when no mod declares a storage field. A scope with no field has
records of 0 bytes (no RAM, no card sectors), and with no field at all the
project's extension on the card is its header sector alone, which carries
the stamp the records are read back under. Without a handler, a scope with
no field has no handles.

### USB input gain (core-a4mk2 0.16, Analog Four MKII)

The Analog Four MKII multiplies the USB input by the coefficient AUDIO
ROUTING's USB TO MAIN [dB] picks (0, +6, +12, +18) and adds it to its
outputs, after the point its Overbridge MAIN stream is taken, with a
24-bit clamp after the sum. A mod may hold one of those steps in its place
(`analog-four-mk2/usbin.h`; the site in `mods/core-a4mk2/usbin.s`'s
header) with core-ar2's calls above: `core_usb_in_gain`,
`core_usb_in_step` and `core_usb_in_holder`, the same steps (named from
the top: `CORE_USB_IN_NONE` is +18) and the same rules. A hold that
changes goes from one step to the next without passing through the
setting's. `examples/usb-gain-check-a4mk2` uses each call.

### Routing holds (core-ar2 0.31, Analog Rytm MKII)

AUDIO ROUTING's ROUTE TO MAIN and SEND TO FX each leave tracks out: of the
main mix, and of the send to the effects. A mod may hold more tracks out
(`analog-rytm-mk2/routing.h`; the internals in `mods/core-ar2/routehold.s`'s
header). `examples/route-hold-check-ar2` uses each call. It is for a mod
that takes a track's sound somewhere else and brings it back, such as a
processor on a USB host, so that the track is not heard twice.

- **`core_route_hold(who, main_out, fx_out)`**, UI task: hold the tracks of
  `main_out` out of the main mix and those of `fx_out` out of the send to
  the effects (`CORE_ROUTE_TRACK(t)`, t 0..11), for `who`, any address of
  your mod's own, the same each call. Call it again to change the masks.
  0 done, -1 refused: another mod holds them or `who` is 0.
  **`core_route_release(who)`** lets your hold go, and
  **`core_route_holder()`** is who holds them (0 for nobody).
- The held tracks are added to stock's choice where the audio code reads
  it, once a block. Neither the kit's routing nor the global setting is
  written, so nothing of a hold is saved, and when you let go the user's
  routing applies alone. A hold only takes tracks out: it cannot put back
  one the user's routing leaves out.
- **`core_route_masks(&main_out, &fx_out)`** (0.37), any task or interrupt:
  the two masks the audio code uses, the user's routing with the held
  tracks added (unless the bypass below is set), for a mod that mixes a
  track itself and must leave out what the main mix or the send leaves out.
  Either pointer may be 0; it returns the main mask.
- **`core_route_bypass`**: while this word is not 0 the held masks are left
  out, whoever holds them. Any task or interrupt stores to it. Set it the
  moment the sound stops coming back, so a held track is never silent, and
  clear it when it comes back.
- **`core_usb_stream_block`**: the last audio block (`core_block`'s count)
  in which the unit took audio from an Overbridge host, 0 before the first.
  The unit plays silence for what a host does not send and reports
  nothing, so this is how a mod sees that a host has stopped: in an
  `ev_render_in` handler, `core_block - core_usb_stream_block` of 3 or
  more (a block or two without audio is ordinary while a stream runs).
  It changes only with USB CONFIG at OVERBRIDGE.

With nobody holding, the audio code gets stock's two masks unchanged.

### Sample services (core-ar2 0.34, Analog Rytm MKII)

Services for mods that work with the sample layer and project sample
slots (`analog-rytm-mk2/samples.h`; the internals in
`mods/core-ar2/samples.c`'s header).

- **The span**, `core_sample_span_set(track, start, end)`,
  `core_sample_span_clear(track)` and `core_sample_span_get`: a track's
  (0..11) sample start and end frame, used in place of what stock works
  out from STA and END (length × word / 30,720, so not frame-exact past
  30,720 frames). Playback starts at `start` on the trig and runs towards
  `end`; `end` below `start` plays backwards, as END below STA does. Stock
  still clamps both to the sample, keeps them 141 frames apart and loops
  inside them with LOP. Any task or the audio interrupt (a span per trig
  from `ev_voice_start`); one writer per track. A span stays until it is
  cleared.
- **Live span changes** while the voice loops: `core_sample_span_set`
  mid-note moves the span at once, and a position already past the new
  end (or above the new top, backwards) goes to the loop point, so the
  voice loops at once. `core_sample_span_next(track, start, end)` arms a
  span for the next loop point, where the voice goes on from the new
  start plus the overshoot (frame-exact when the new start is at least
  141 frames before the old end, forward; else up to one block of the old
  start's audio first); `core_sample_span_pending(track)` is 1 while one
  is armed, and a set or clear drops it. Audio interrupt, one writer per
  track. Read from the trace, not yet proven on a unit.
- **`ev_sample_slot`**, `void f(int32_t slot, int32_t how)`: project slot
  1..127 holds another file (`CORE_SAMPLE_ASSIGNED`) or none
  (`CORE_SAMPLE_CLEARED`), from any path (SAMPLES menu, sound or kit load,
  the recorder, Transfer, UNLOAD, the purge, `core_sample_write`). Loading
  the same file again is no change; a project load sends none. UI task, at
  `ev_tick`. `core_sample_slot_ref(slot, out)` reads a slot's 16-byte file
  reference.
- **`core_sample_slot_audio(slot, &audio)`**, any context: project slot
  1..127's audio as the sample layer plays it, `data` (16-bit mono in
  sample RAM), `frames` and `rate`. 1 filled, 0 empty, -1 a bad slot. A
  compaction or a load moves it, so read it again each time.
- **`core_sample_write(prefix, data, frames, rate, done, ctx)`**, UI task:
  writes 16-bit mono audio (a slot's own RAM will do) as
  `/recorded/<prefix>NNNN` and loads it into the first free project slot,
  as the recorder's SAVE and assign do, in a job on stock's background
  worker. 0 queued, -1 refused (one write at a time). `done(ctx, result)`
  comes in the UI task with the slot, or `CORE_SAMPLE_NO_SLOT`,
  `CORE_SAMPLE_FULL`, `CORE_SAMPLE_COMPACT` (fits only after compaction),
  `CORE_SAMPLE_LOAD`, `CORE_SAMPLE_NO_FILE` or `CORE_SAMPLE_NO_NAME`; on
  any of those the file is deleted again. Keep `data` as it is until then.
- **`core_sample_write_as(name, data, frames, rate, done, ctx)`**: the
  same, as `/recorded/<name>` exactly (1..60 printable characters, no
  `/`), the name SAMPLING's SAVE takes from its FILE NAME screen. A file
  of that name is replaced without asking, as SAVE replaces it; the new
  audio goes beside it first and takes its place only once it fits, so a
  refusal leaves the old file. Slots holding the old file keep its audio
  until the project loads again.
- **`core_sample_slot_name(slot, out, max)`**, UI task: the name of the
  file project slot 1..127 holds, in full (the slot lists cut it to 16):
  its length, or -1 for an empty slot.
- **`core_sample_voice_pos(track, &frame)`**, any task: 1 and the frame
  of the slot a track's sample voice is playing (absolute, as
  `core_sample_span_set` takes), 0 while it isn't playing or isn't the
  track's own, as stock's SMPL page playhead reads it.
- **`core_sound_rows`**: rows for the sound setup menu. An entry is
  `void *f(void *view)`, called each time the menu is built, after its
  MACHINE row, in order: return a row (stock's 0x54-byte menu item, as
  smpl-machines builds its SMPL MACH row) or 0. One entry a row. From
  core-ar2 0.37 it is a place of the menu rows below.
- **`core_sample_marks`**: a mod's own STA and END lines on the SMPL
  page's waveform (page 2). An entry is
  `int32_t f(void *view, int32_t *start, int32_t *end, int32_t *frames)`,
  called as page 2 is drawn: answer 1 with frames of the slot and its
  length, and stock's dotted STA and END lines are drawn there for that
  draw (`end == start`: no END line; `start < 0`: neither), or 0 to pass.
  The first entry that answers 1 wins; stock's playhead still follows the
  voice.
- **`core_sample_overdraw`**: `void f(void *view, void *gfx)`, called
  right after page 2 of the SMPL page is drawn, inside the view's draw,
  with its bitmap: what a mod draws there stays under popups and overlays
  (TEMPO, menus), where `ev_draw` would cover them.
- **`core_sample_ranges`**: a part of the slot across page 2's waveform.
  An entry is `int32_t f(void *view, int32_t slot, uint32_t *start,
  uint32_t *end)`, called as page 2 is drawn: answer 1 with frames of the
  slot, and only `start..end` is drawn across the waveform's width, or 0
  to pass; the first that answers 1 wins. Core fills its own copy of
  stock's 124 columns in RAM (at most 64 reads a column) when the slot, the
  part or the slot's audio change, never saved and never writing stock's
  cache; stock's playhead runs across the part (off the screen outside it)
  and `core_sample_marks` frames are drawn where they fall in it.
  `core_sample_wave_range(view, &start, &end)` answers 1 with the part the
  view's last draw showed, for an overdraw that places its own lines.

### Lock room (core-ar2 0.34, Analog Rytm MKII)

`core_lock_room(track, id, cleared)` (`analog-rytm-mk2/lock.h`) answers,
before anything is written, whether a stock p-lock of parameter record `id`
fits on `track` of the current pattern once that track's steps
1..`cleared` are emptied: the rows the pool (71) would have left, `< 0`
when it would not fit. Stock itself writes first and finds out later (LOCK
MEM FULL!, or a lock dropped when the pattern is saved). A (code, track)
pair with a lock takes one row, two with its fine flag; core's mod rows
are left out, since stock's locks win. Counted from the live lock store,
so it is right while stock's mirror jobs are still queued.

### Track edits (core-ar2 0.34, Analog Rytm MKII)

`core_track_edit(track, &e)` (`analog-rytm-mk2/track.h`) copies one track
of the current pattern, its data and its lock block, into core's scratch
copy. A mod edits it there, with plain writes or with
`core_track_edit_clear_step`, `core_track_edit_trig` (a note trig as
stock's trig key sets it) and `core_track_edit_lock` (a stock p-lock, with
the code and fine flag stock's lock set passes). Then
`core_track_edit_done(&e, 1)` writes it back. Core makes each step's lock
count right and sends the two notices stock's CLEAR TRACK sends, one to the
track and one to the lock store. It also adds the kit link a trig makes,
and remakes the step map if the length changed. Stock's per-step setters
send about seven notices for each step, and each queues a job and
re-prepares the playing trigs, so a long write made that way stalls a
playing pattern. An edit sends two notices however many steps change.
Use it from the UI task only, one edit at a time. The lock room is the
caller's to check (`core_lock_room`).

### Euclidean freeze (core-ar2 0.34, Analog Rytm MKII)

`ev_euclid_bake` (`analog-rytm-mk2/seq.h`; `mods/core-ar2/eucbake.c`)
calls a handler `f(track, 0)` just before stock's FREEZE TRACK (FUNC + EUC
off) bakes a track's euclidean sequence into trigs, and `f(track, 1)` just
after. Before, `core_euclid_data_step(track, step)` still gives the step
whose data each hit plays; after, a mod can rewrite the frozen steps with
`core_track_edit`, for instance where its own parameters meant something
different in euclidean mode.

### Knob pushes (core-ar2 0.34, Analog Rytm MKII)

`ev_knob_key` (`analog-rytm-mk2/pages.h`) offers a mod each push, repeat
and release of a knob on a parameter page, with the knob's parameter id
and whether a trig or pad is held, before stock's knob set sees it. A
handler that answers 1 takes the key. Stock has no FUNC + push of its own,
so a mod can give one a meaning without taking anything from stock; a
push with a trig held is stock's lock clear and is best left alone.

### Text prompt (core-ar2 0.34, Analog Rytm MKII)

`core_text_prompt(title, initial, max_len, done, ctx)`
(`analog-rytm-mk2/prompt.h`; `mods/core-ar2/prompt.c`) opens stock's name
screen, the FILE NAME that SAMPLING's SAVE shows, over whatever is on the
screen, with stock's charset and keys.

- YES calls `done(ctx, text)` with the text, trailing spaces cut and `/`
  made `-`, in the screen's key handler; NO calls `done(ctx, 0)` at the
  next `ev_tick`. Exactly once, UI task. Don't block in it: write files in
  a job (`core_sample_write_as`).
- The screen is a stock view: a mod that draws over the screen or takes
  keys itself stops from the call until `done`.
- 0 shown; -1 not (another prompt still open, a bad argument, no UI yet).
  `max_len` 1..128 (SAMPLING uses 60, kit and sound names 16).
- `examples/prompt-check-ar2` uses it from a full-screen overlay, as
  TempoSlice's editor does.

### Mod scene and performance locks (core-ar2 0.8, Analog Rytm MKII)

A lockable parameter is locked to a scene, or given a performance depth,
like a stock one: in scene (or performance) edit, hold the pad and turn the
parameter's page knob. The lock is an entry in the kit's 48 scene (or
performance) locks with the field's lock code, so it is saved with the kit
and copied, pasted and cleared with the scene, and it shares the 48 with
stock's.

The mod reads both while the kit plays:

```c
#include "analog-rytm-mk2/lock.h"

int v = core_lock_value(track, STORE(my_depth));          /* the trig's lock */
if (v < 0)
    v = core_scene_value(track, STORE(my_depth));         /* the active scene's */
if (v < 0)
    v = core_store_get(STORE(my_depth), sound, 0);
v += (core_perf_offset(track, STORE(my_depth)) + core_lfo_offset(track, STORE(my_depth))) / 256;
```

`core_scene_value(track, field)` is the active scene's lock (in `min..max`;
above 127 a coarse step's value) on a drum track (0..11), or -1 when the
scene has none or no scene is active. `core_perf_offset(track, field)` is
what the performances add now, in 8.8 steps of the parameter: each depth
times its pad's pressure, as stock adds a performance's to a stock
parameter. Which of the trig's lock and the
scene's wins is the mod's choice; the order above is one.
`core_param_value` (below) takes stock's order and its smoothing in one
call.

A kit's SysEx dump leaves the mod entries out, and a kit of a layout the
build doesn't read loads without them: lock codes are a build's own.
Stock 1.74 loads a mod entry as a lock on the track's first parameter
(slot 0): a kit with mod scene or performance locks is for this build.
Checked in the emulator only.

### The smoothed value (core-ar2 0.9, Analog Rytm MKII)

A mod that uses a lockable parameter in the audio interrupt reads the
value stock would play for it with one call:

```c
#include "analog-rytm-mk2/lock.h"

int v = core_param_value(track, STORE(my_freq));   /* 8.8 steps, min..max */
int i = v >> 8, frac = v & 0xff;                     /* a table, interpolated */
```

`core_param_value(track, field)` takes the parameter's target, the
sound's value in the kit the audio side plays, with the playing trig's
p-lock in its place and the active scene's lock in place of that; smooths
it with stock's own one-pole (90% of a step in 50 ms, 99% in 100 ms, as
stock's knobs move); then adds the performances, the velocity and
aftertouch routes (`core_mod_offset`) and the LFO, unsmoothed,
as stock adds them to its own parameters, and clamps the sum to
`min..max`. The result is in 8.8 steps of the field (one step is 256), so
a mod that interpolates keeps the fraction; `core_param_int` rounds it to
whole steps. The LFO's offset is scaled from a 0..127 knob's steps to the
parameter's range (`max - min` steps for the LFO's full depth);
`core_param_value_ex(track, field, CORE_PARAM_LFO_RAW)` adds it as it is,
a stock knob's swing in the parameter's own steps. The routes' offset is
scaled the same way, or added as it is with `CORE_PARAM_MOD_RAW` (the two
flags combine). A sound field on track 12, a kit field on 0..11 and a
field with no lock code give `CORE_PARAM_NONE`.

A field whose value must not glide, a type or a mode, is declared
`"smooth": false` (only a lockable field takes it): its value jumps to the
target, with the performances and the LFO still added.

The smoothing is computed when the mod asks, from the blocks since its
last call (`core_block`, `analog-rytm-mk2/load.h`), so a parameter no mod
reads costs nothing, and a mod that reads its parameter every block sees
stock's ramp block by block. Read it from the audio side only
(`ev_render_in`, `ev_render_out`, a machine's render): each call steps the
smoother. A read costs about 0.9% of a block on a unit (core-ar2 0.10,
OS 1.74; about 0.2% in the emulator, whose timer counts differently). A mod that reads every block can look the
field up once with `core_param_handle(field)` and read by the handle with
`core_param_value_h(track, handle, flags)`, which gives the same values;
`core_param_values(track, handles, n, flags, out)` reads several of one
track's parameters in one call, at well under half the cost a read on a
unit (0.37% of a block each for three).
Core keeps a smoother for 32
lockable parameters a track; a build with more gives the rest their
target unsmoothed.

### The FX track's parameters (core-ar2 0.9, Analog Rytm MKII)

A kit-scope storage field declared `"lock": true` is a parameter of the FX
track (track 12), as a lockable sound field is a drum track's. It takes
everything above with track 12, and the kit as its item:

```c
#include "analog-rytm-mk2/lock.h"

STORE_FIELD(my_mix);                     /* "scope": "kit", "lock": true, "lfo": true, "cc": true */
const struct core_lock_param my_mix_param =
    {STORE(my_mix), 3, 0, 127, "MIX", "My Mix", CORE_LOCK_CATEGORY("MINE")};

int v = core_param_value(12, STORE(my_mix));   /* the FX track's value, 8.8 */
```

- Its page goes on an FX view (`CORE_VIEW_DELAY` ... `CORE_VIEW_FX_LFO`,
  `analog-rytm-mk2/pages.h`), and the knob's `get` and `delta` read and
  write the field in the current kit. Borrow an id no FX slot takes (1..7,
  as on a sound's page): the FX setter takes any id whose slot is 0..41.
- With `"lfo"`, the FX LFO's DST menu lists it after stock's, and
  `core_lfo_offset(12, field)` gives the FX LFO's offset. Core keeps the
  code in a 7-bit kit field of its own, `core_fx_lfo_dst`, placed in a
  build with a kit `"lfo"` field; the saved kit holds stock's None there,
  as for a sound's LFO.
- A p-lock with a trig held on the FX track, a scene lock and a
  performance depth on the FX track, read with `core_lock_value(12, ...)`,
  `core_scene_value(12, ...)` and `core_perf_offset(12, ...)`.
- MIDI on the FX track's channel: NRPN 4 / code - 42, and with `"cc"` a CC
  from the pool, never 84 or 85, which stock uses on the FX channel.
- `"smooth"` as on a sound field; `"mod"` is refused, as the FX track has
  no velocity or aftertouch routes.

A build whose core does not keep FX parameters (no `core_fx_lfo_dst`) refuses
lockable kit fields. [lock-check](../examples/lock-check-ar2) has one, K.

### Mod parameters on MIDI (core-ar2 0.8, Analog Rytm MKII)

A lockable parameter is NRPN MSB 4, LSB its lock code - 42, on its track's
channel (or the auto channel, for the active track), with its value in the
data entry MSB (above 127: the whole value, in the MSB and the LSB). A
lockable field declared with `"cc": true` as well also gets a CC, from the
33 a track's channel leaves unused: 8, 9, 48..63, 65..69, 84, 85,
110..116, 119, given in that order. Core sets the parameter
in the track's sound of the current kit when either comes in, clamped to
the parameter's `min..max`, and sends it when the mod's page knob
turns it, as stock sends a stock parameter: while PARAM OUTPUT is on, as an
NRPN or a CC as it is set (MIDI CONFIG > PORT CONFIG; a parameter with no
CC sends nothing as CC), on the channel stock uses. The mod does nothing
for this; its knob's `delta` turns the value, and core sends it after.

The CC comes from the lockfile, apart from the code, and stays with the
field (its mod and `sym`) from build to build, through a resize or a new
code: a controller mapped to it keeps working. A field that leaves the
build or drops `"cc"` keeps its CC reserved and gets it back; once the
never-used CCs run out, the one freed longest ago goes to a new field, and
when none is left a field gets no CC (the build says so) and is on MIDI by
its NRPN only. The lockfile keeps them in `ccs` and `freed_ccs`, which are
not part of the layout ID: CCs say nothing of where data sits. The linker
writes `{field descriptor, CC}` for each into core's table `core_lock_ccs`.
The NRPN follows the code, so it is a build's own (Lockable parameters,
above): a controller mapped to it needs remapping after a build whose
lockfile gave the parameter another code. Checked in the emulator only.

### Parameter pages (core-a4mk2 0.2, Analog Four MKII)

core-a4mk2 0.2 has core-ar2 0.4's `core_pages` and `core_params` at the A4's
four routines, with the same calls and answers as above, and core-ar2's
`core_audio_load`. With `elekloader/sdk/include/analog-four-mk2/pages.h`
(and `load.h`):

| routine | entry (OS 1.56) |
|---|---|
| page_info(page) | 0x400f6212 |
| page_get_value(view, id, lock) | 0x40023d54 |
| param_apply_delta(view, id, delta, func) | 0x400232e2 |
| param_value_text(obj, id, value, buf) | 0x4009ea68 |

What differs from the Rytm:
- A page's entry has ten knobs, A..J: `struct core_page` is
  `{page, name, ids[10]}`. Stock's pages are 0..47, so a mod's own page id
  is 48 or more.
- `core_view_pages` is the A4's own. Each A4 page is a view of its own (29
  of them, indices 0..28, made by the main screen's constructor), and a
  page key steps through a list of views for each track type. An entry is
  `{type, key, page, shown}`: core makes a view for the page (a mod's own
  from `core_pages`, or a stock one), gives it the next index from 29, and
  appends it to that key's list for that track type, after stock's views
  and in `order`:

  ```c
  const struct core_view_page my_view_page = {CORE_TRACK_SYNTH, CORE_KEY_AMP, 50, 0};
  ```

  The types are `CORE_TRACK_ALL` (MIX, PERF, ARP and NOTE), `SYNTH`, `FX`
  and `CV`; the keys `CORE_KEY_PERF`, `ARP`, `NOTE`, `OSC1`, `OSC2` (not on
  the FX track), `FILTERS`, `AMP`, `ENV`, `LFO` and `MIX`. `shown` works as
  on the Rytm. A build holds 16 such views.
- The current view is saved with the project, one index for each track
  type. Core widens the range stock accepts for it, 0..28, to 0..44, so a
  mod's view comes back after a power cycle or a project load; a project
  saved on a view the build lacks opens on MIXER, stock's fallback for an
  index with no view (stock alone opens it on PERFORMANCE).
- Stock already keeps each track type's page when its view is shown again,
  and shows each view's own title, so there is nothing to fix there.
- A stock page's entry can be answered too (a `core_pages` entry with a
  stock id), to retitle a page a mod's view follows.
- From core-a4mk2 0.3, `core_page_fns` works as core-ar2 0.6's ("A page whose
  knobs follow the sound", above): `struct core_page_fn` is `{page, info}`,
  and `info(page)` returns the `core_pages` entry to answer, or 0 to pass.
  The knobs' draw, a knob's touch and a turn each look the knob up through
  page_info afresh, so the knobs follow at the next redraw. A page's view
  reads the name once, when core makes it at boot, so every entry `info`
  returns should carry the same name.

`examples/pages-check-a4mk2` is the smallest mod on it: AMP PAN's value as two
hex digits through `core_params`, and a CHECK page behind the AMP key. Its
0.1, for core-a4mk2 0.2, was checked in rytm-emu's A4 build and on a unit (23
Oct 2026). From 0.2 (for core-a4mk2 0.3) CHECK comes from `core_page_fns`, and
its knob B, AMP PAN again, is shown while the count of PAN's turn updates
(the bar) is odd and empty while it is even. Checked in rytm-emu's A4 build
and on a unit (24 Oct 2026).

### Knob looks (core-a4mk2 0.6, Analog Four MKII)

The Rytm's knob looks (above) with `analog-four-mk2/pages.h`: an entry in
`core_knob_looks` covers a mod's own knob ids, which on the A4 are above
0x126, and `look` is a stock id, 1..0x126.

### Knob ids by count (Analog Four MKII)

The Rytm's knob ids by count (above) with `analog-four-mk2/pages.h`:
declare `"knobs": n` and use `CORE_KNOB(k)`. The A4's ids: stock's are 1..0x126, core-a4mk2 keeps 0x127..0x1ff (its lock
pseudo ids and room for more), a mod's own start at 0x200. Flashed mods'
runs stay below 0x4000; 0x4000..0x7fff are the +Drive mods' (docs/DRIVE.md,
"Knob ids on the +Drive"), so a reflash never moves them. A mod that picks
its ids itself still may, from 0x200 to 0x3fff: the linker refuses a
`core_params` or `core_knob_looks` entry in 0x127..0x1ff or in the +Drive
range, a `core_knob_looks` entry below 0x200, and two mods sharing an id.

### Screen calls (core-a4mk2 0.6, Analog Four MKII)

The Rytm's screen calls (above) with `analog-four-mk2/screen.h` and
`"core": "0.6"`. What differs: the Rytm's `core_stock_key` is
`core_key_native` here, std1's name for it, and returns 0 once stock had
the event (the A4's Brain::key doesn't pass on whether a view took it), the
progress box is SAVE PROJECT's, and TOTAL RECALL counts as an overlay
(mods/core-a4mk2/README.md, "Screen calls (0.6)").

### Lockable parameters (core-a4mk2 0.5, Analog Four MKII)

core-a4mk2 0.5 has the first part of the lock service, core-ar2's design
("Lockable parameters" and "Mod p-locks", above) with the A4's track
kinds, from part 2 its destinations, from part 3 the value read and from
part 4 MIDI.

A storage field declared `"lock": true` gets a lock code from the lockfile,
numbered within its kind, as stock keeps one parameter table per kind:

| field | kind | tracks |
|---|---|---|
| sound | synth | 1..4 |
| kit | FX | 5 |
| kit, with `"track": "cv"` | CV | 6 |

Each kind has the codes 0x70..0x7f (stock's columns end at 0x6f), so a
build has at most 16 lockable parameters of each. On the A4 `"mod"` covers
the LFOs too, and `"lfo"` is refused; `"cc"` gives the parameter a CC
(part 4, below). The mod
registers each parameter in `core_lock_params` as on the Rytm
(`analog-four-mk2/lock.h`): `id` is its page knob, an id stock does not
have (above 0x126), unique within its kind.

A parameter is p-locked like a stock one: hold a trig and turn its page
knob, or turn the knob while live recording runs. The lock is a row in the
pattern's 128 rows with the field's code, so it is saved, loaded, copied,
pasted and cleared with the pattern and its trigs, and stock's locks always
fit first (127 rows at most). A parameter above 127 takes two rows per
track and keeps its whole value. A pattern's SysEx dump and a received
pattern carry the mod rows with a marker, as on the Rytm.

The mod reads the lock while the trig plays:

```c
#include "analog-four-mk2/lock.h"

int v = core_lock_value(track, STORE(my_depth));      /* min..max, or -1: none */
int w = core_lock_value_voice(voice, core_lock_code(STORE(my_depth)));
int d = core_slide_delta_voice(voice, core_lock_code(STORE(my_depth)));
```

What differs from the Rytm:
- A lock lasts while its trig plays: the next trig on the voice without one
  gives -1 (the parameter jumps back to the sound's value), as stock's
  locks on the A4 do.
- The locks are per voice (0..3 the synth voices, 4 the FX track's, 5 the
  CV track's), set at the trig's event accept in the audio interrupt, before
  it sounds. `core_lock_value(track, field)` is the voice the track's last
  trig went to (on a poly track, the last-played voice).
- `core_slide_delta_voice(voice, code)` is Param Slide's change from the
  trig to the next trig or lock trig, in the field's steps, by stock's
  rules; a set of the field (its knob, MIDI) ends it. The ramp itself is in
  the value read (part 3).
- A project load, a kit change and CREATE NEW clear every voice's locks.

A mod knob shows its parameter's `short_name` as its label and its `name`
as the screen's title while a trig is held (from part 2).

**Destinations (part 2).** A lockable field also declared `"mod": true` is
a destination of every modulation source on its track: the five routes
(velocity, pitch bend, mod wheel, breath, aftertouch), the four Dest knobs
(EnvF, Env2, LFO1, LFO2, A and B), the ten performance macros and CONTROL
IN 1 and 2. Every one of their lists ends with it, as `CATEGORY:Name`
(`MOD` when it has no category), only on tracks of its kind; a Dest knob
shows its `short_name`. The route, Dest or macro keeps the field's lock
code in its own byte, so kit saves, loads and copies carry it. Core notes,
per voice, which sources point at which codes when stock pushes a sound,
for the value read (part 3):

```c
int r, d, n;
const struct core_dst *e = core_dst_voice(voice, &r, &d);  /* r routes, then d Dests */
const struct core_dst *m = core_dst_macros(&n);           /* every macro's targets */
```

A kit or sound of another layout loads with its codes as None. Stock 1.56
shows such a destination as ERR and sends it nowhere.

**The value read (part 3).** The value stock would play for the parameter
now, as it computes a stock coarse parameter of the same range: the sound's
(the kit's) value, the playing lock in its place, smoothed, Param Slide's
ramp, then for a `"mod"` field the routes, the macros and CONTROL IN, and
LFO2, Env2, LFO1 and EnvF, clamped after each as stock clamps. Read it in
the audio interrupt (`ev_render_in`, `ev_render_out`), every block:

```c
static int h[2];
int v[2];
if (!h[0]) {
    h[0] = core_param_handle(STORE(my_depth));
    h[1] = core_param_handle(STORE(my_rate));
}
core_param_values(track, h, 2, 0, v);           /* 8.8 steps of each field */
core_param_values_voice(voice, h, 2, 0, v);     /* one voice of a poly track */
int one = core_param_value(track, STORE(my_depth));
```

A track's read is the voice its last trig went to. `CORE_PARAM_ENGINE`
gives the engine's 0..0x7fff instead. A handle is a build's own number: look
it up at boot or on the first read, and never keep one in a project. In the
emulator the values match stock's own parameter block for block (core-a4mk2's
README, "Checked so far").

**MIDI (part 4).** Every lockable parameter is NRPN MSB 0, LSB its lock
code (112..127), on its track's channel; stock's synth, FX and CV tables use
MSBs 1 to 3 and nothing at MSB 0. A parameter up to 127 takes the data entry
MSB; one above 127 takes the whole 14-bit value, as stock's fine
parameters. A field declared `"cc": true` also gets a CC from the lockfile,
one no stock table maps on a track's channel (a kit field's also free of the
FX and CV tables), kept from build to build; the build's notes say which.
Both set the field as its knob does, and lock it on the playing step while
live recording runs; a mod knob's turn sends its NRPN, or its CC, as
PARAM OUTPUT says, on the channel stock's own knobs use. On a channel shared
with PERF, an NRPN reaches the active track, as stock's do.

`examples/lock-check-a4mk2` is the smallest mod on it: one lockable parameter
of each kind and a fine one, on a LOCK CHECK page per kind, with what it
reads each audio block in `lk_seen` for the emulator, from 1.1 its value
read beside a stock parameter's (`lk_ring`) and the read's cost, and from
1.2 CCs on A and V and the stored values each tick (`lk_midi`).
`examples/sound-check-a4mk2` makes one heard: a test tone whose level (LVL)
and pitch (PIT) are lockable mod parameters, read on each synth voice every
block with `core_param_values_voice` and added to the effects' return (the
DAC words 4 and 5 of the TX block at `ev_render_out`).

### SMPL machines (smpl-machines, Analog Rytm MKII)

A sound's SMPL page (indices 17..24, records 39..46) is one sample layer
every SRC machine shares. smpl-machines (mods/smpl-machines) lets a mod
add machines there: a page of its own for the sounds that run it, and an
engine in place of stock's sample. Ask for ids by count and add a record
for each, with `analog-rytm-mk2/smpl.h`:

```json
"pool_ids": {"smpl_machines": 1},
"requires": ["core", "smpl-machines"],
"contribute": [{"to": "smpl_machines", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_smpl", 0]]}]
```

```c
SMPL_MACHINES;
static void engine(int32_t voice, int32_t track, const int16_t *words, int32_t trig);
const struct smpl_machine my_smpl = {
    SMPL_MACHINE(0), "MY ENGINE", "MYEN", 0xff, SMPL_FREE, 0, 0, engine,
    {{"HRM", "Harmonics", 0, 0, 127 << 8, 64 << 8, 0},
     /* ... knobs B..H; a knob with label 0 is blank */}};
```

- `voices`: bit v lets voice v run it (`CORE_VOICE_*`). A track whose voice
  is left out is not offered it.
- `bind`, `src`: `SMPL_FREE` is chosen in the sound setup menu's SMPL
  MACH row or the list TRK + SMPL opens (DEFAULT there is stock's sample
  layer, choice 0); `SMPL_REQUIRED` always runs for sounds of SRC machine
  `src`, is never offered, and the row doesn't turn.
  `src` is a slot, `CORE_MACHINE(i)` for a mod's own SRC machine.
- `engine`: called in the audio interrupt once a block for each voice that
  runs the machine, with the track's engine words for indices 17..24
  (value << 8, after p-locks, slides and the LFO) and `trig` 1 when the
  voice would have started its sample. Stock's sample stays silent there,
  unless the machine sets `SMPL_STOCK_PLAY`. 0 for none: the page changes
  and the sample layer is silent (or, with `SMPL_STOCK_PLAY`, plays as
  stock's).
- `flags`: `SMPL_OWN_C` gives knob C a value of its own instead of SMP's
  word (index 19), the sample slot; the mod then lists `smpl-knob-c` in
  `requires`, whose one field every such machine shares
  (mods/smpl-machines/README.md, "Knob C"). `SMPL_WAVEFORM` (0.3, core
  0.15) keeps the SAMPLE view's second page, stock's waveform of the
  sample SMP names under the machine's knobs; without it the machine has
  one page. `SMPL_STOCK_PLAY` (smpl-machines 0.5) leaves stock's sample layer
  playing on the machine's voices: the engine runs first in each block and
  steers it, with core's span ("Sample services" above,
  `core_sample_span_set`) for the start and end frame; a span set while
  `trig` is 1 is the one that trig starts from. Stock still reads records
  39..46 as TUN..LEV (STA and END only while no span is set), and the
  machine clears its tracks' spans when they stop running it. To play
  nothing for one trig, the engine calls `smpl_trig_drop(voice)`; to
  start the voice's sample again mid-note (from the span, in its
  direction, no new trig for the envelope), `smpl_sample_restart(voice)`;
  to let the sample play on through a trig, with no fade and no restart
  (the span moved on so that it continues the audio),
  `smpl_trig_join(voice)`. Between trigs, an engine with nothing
  pending calls `smpl_quiet(voice, blocks)` (smpl-machines 0.5) and is not called
  for that voice again for `blocks` blocks (0: until its next trig), or
  sooner at its next trig, a change of the track's machine or sound, or
  `smpl_wake()` from the UI side; `smpl_blocks()` counts the blocks it
  missed. `smpl_block_trigs()` (smpl-machines 0.5) gives the voices that trig
  in the block being handled, for work that can wait a block.
  `smpl_slot_tempo(slot)` (smpl-machines 0.5) gives a project sample slot's tempo
  in 1/120 BPM, 0 unknown, from the lookups mods add to the table
  `smpl_tempo_srcs` (the first non-zero answer; `analog-rytm-mk2/smpl.h`).
  From smpl-machines 0.8 it first gives the tempo kept in `smpl_tempo`, a
  sample-scope field placed only when a mod lists
  `"storage_requests": ["smpl-machines:smpl_tempo"]`;
  `smpl_slot_tempo_set(slot, tempo)` keeps one (-1 when not placed),
  `smpl_tempo_kept()` says whether it is placed, and the table
  `smpl_tempo_watch` is told each slot set (mods/smpl-machines/README.md,
  "Slot tempos").
  `SMPL_STOCK_ORDER` (smpl-machines 0.5) swaps where the page draws knobs C and
  D, as stock's page does: BR on C, SMP on D; `knobs` stays in record
  order. 0 otherwise.
- `knobs`: per knob, as a knob face (above), plus `text(buf, value)` for
  the value's text, 0 for a number. A knob with look 0 whose range differs
  from the record's under it draws as a plain dial (BR's, 42), not as that
  record (TUN's dial stops at its +24). A change to the machine, chosen or by
  the SRC machine, writes each ranged knob's `def`, except into SMP's word,
  which keeps the sample; a change to stock writes stock's SMPL defaults.
- `group` (smpl-machines 0.5; last, so a record may leave it out): the name of
  the group the list shows it in, 0 for none. The list goes DEFAULT, then
  each group's machines (groups by their lowest machine id, machines by
  id), then the machines in no group, a dotted divider between the runs,
  as stock's machine menu has. A group's art is declared once, in
  the table `smpl_groups` (`struct smpl_group`, name and art; the
  contribution's shape is as `smpl_machines`'); of two declarations of one
  name the lower `order` wins, then the lower mod id. An undeclared name
  still groups, with no art (mods/smpl-machines/README.md, "Groups").
- `range` (smpl-machines 0.5; after `group`): `range(knob, sound, &min, &max)`,
  asked whenever the page draws or turns a knob, answers 1 with min < max
  (8.8) for that sound's range in place of the knob's own, 0 to keep it. A
  stored value above it stays (the engine still gets it); a turn snaps it
  into the range.
- `turn` (smpl-machines 0.5; after `range`): `const uint16_t turn[8]`, knob k
  turns as stock id `turn[k]` (its counts a step and speed-up; MUL, 65,
  takes 3 counts a step); 0 or no table: the knob's own record's, also
  when it has another `look`. A knob with no text, look or range of its
  own shows stock's text (TUN +-24, FIN -64..+63); TUN is drawn on FIN's
  bipolar dial so it spans the arc.
- `unsmoothed` (smpl-machines 0.5; after `turn`): bit k gives the engine knob
  k's word without stock's parameter smoothing (a jump settles over about
  170 ms): its target plus what stock adds after the smoother (slide,
  routes, performance, LFO), or stock's word under a scene holding it.
  For knobs that pick a slot or a slice.
- `reads` (smpl-machines 0.5; after `unsmoothed`): bit k, the engine reads knob
  k's word on a trig; the others come as 0, so a trig block fetches only
  what the engine uses. 0: all eight.

The ids come from the build's lockfile ("Id pools" above), so a
saved sound finds its machine in the next build. Choosing a machine
writes each `def` of a knob with `min < max` into the sound
(`core_param_set`).

### Modwerk's Rytm names (sendbus-ar2, voices-ar2, amp-ar2, Analog Rytm MKII)

Modwerk's Rytm mods are built for its Analog Rytm MKII base, core-ar2 0.7
with more of its own, and some take names only that base has. Three
companions give those names on core-ar2, with the base's records and calls
(the headers in `elekloader/sdk/include/analog-rytm-mk2/modwerk/`, Modwerk's
`modwerk/*.h` as they are), so the mods link and run unchanged:

| a mod that | adds to or imports | needs |
|---|---|---|
| is a send effect (chorus, flanger, phaser, wavefolder) | `mw_fx`, `mw_fx_rate`, `mw_fx_onepole`, `mw_fx_tempo`, `mw_fx_clock` | [sendbus-ar2](../mods/sendbus-ar2) |
| is a digital voice machine (analog-bd, rave-stab, mono-synth) | `mw_voices`, `mw_voice_run`, `ev_sound_applied`, `mw_machine_sections` | [voices-ar2](../mods/voices-ar2) |
| rewrites or follows the amp record (improved-amp, mono-synth) | `ev_amp_record` | [amp-ar2](../mods/amp-ar2) |

Modwerk's mods list only `core` in `requires`, so add the companion to the
build yourself: without it the link names the table or the name it lacks.
A new mod in this shape lists the companion in `requires`. Projects saved
by a Modwerk build don't carry their send effect's settings or A-H's locks
over: sendbus-ar2 keeps them in core-ar2's lockable kit fields and lock
rows, in this build's layout (its README, "What differs from Modwerk's
builds").

### Machines (core-ar2 0.5, Analog Rytm MKII)

The Rytm has 53 machine slots. 34..52 hold hidden factory machines: stock
gives them a voice mask of 0, so no track may pick them, and nothing else
of theirs is used. A mod, flashed or +Drive, takes one of slots 34..52 for a
machine of its own through the table `core_machines`, with
`elekloader/sdk/include/analog-rytm-mk2/machines.h`:

```json
"contribute": [
  {"to": "core_machines", "order": 50, "data": "00000000",
   "relocs": [[0, "abs32", "sym:my_machine", 0]]}
],
"resources": {"core": "0.5"}
```

```c
#include "analog-rytm-mk2/machines.h"
static void my_engine(int32_t voice, void *frame, uint16_t *blk, int32_t pitch)
{
    CORE_ENGINE_BD_CLASSIC(voice, frame, blk, pitch);
}
const struct core_machine my_machine = {
    36, my_engine, 0, CORE_VOICE_BD, 0, "BD COPY", "BDCP",
    {{"Level", "LEV", 0, 127, 100, 0}, {"Tune", "TUN", 32, 96, 58, 1}, /* ... */}};
```

At boot (a +Drive mod's entry right after `ev_boot_drive`), core writes the entry's engine, home
track (the machine list files it under that track; -1 for none), voice
mask and names into the machine table, and each knob's name, label, range,
default and centring into the slot's parameter records. A record keeps
its id, its index in the sound (9..16, LEV first) and its CC and NRPN, so
sounds store the knobs and MIDI reaches them as any machine's. A knob
whose name is 0 keeps its record as stock has it. Slots 35..42 have all
eight records; 34 and 43 have five, and a knob with no record is ignored.
Each entry's slot is the resource `machine:<n>`, which elekloader names
for it, so a second mod with the same slot is refused at link.

The TEST machines' slots 44..52 are offered too (core-ar2 0.13: ask
for `"core": "0.13"`). Their records have no MIDI of their own, so at
boot core gives each record a knob uses the hidden machines' CC 16 + k
and NRPN 1:k (k = the sound index less 9). They have fewer records: BD,
RS and CY TEST (44, 46, 51) all eight; SD TEST (45) 9..12, 15 and 16;
BT TEST (47) 9..13; LT and MT TEST (48, 49) 9..12; HH TEST (50) 9..13 and
16; CB TEST (52) 10..12 and 16, with no LEV. Mods that kept spare
parameters in those records (fx-sends, duck, voice-dac) move off them
for this core; one that still uses a slot's records declares `"machine:<n>"` in
its resources, and the linker refuses it next to a machine in that slot.

A filled TEST slot's SRC page shows the knobs in the public machines'
order (core-ar2 0.15), `knobs[1..7]` on A..G and LEV on H (stock's TEST
pages put LEV on A, mods/core-ar2/README.md "TEST slots: knob order and
knob looks (0.15)"). A hidden slot 34..43 keeps its stock machine's
order, LEV on H but the rest on A..G in that machine's own order (40, 41
and 42 shuffle them), unless the entry sets `CORE_MACHINE_ORDER` in
`flags` (core-ar2 0.38), which gives it the public order too. A record's
CC and NRPN follow its sound index (CC 16 + k, NRPN 1:k for index 9 + k)
whichever knob shows it, except in an entry with `CORE_MACHINE_ORDER`
(core-ar2 0.38; hidden or TEST slot), which gets them by knob,
CC 16..23 and NRPN 1:0..7 on A..H (LEV on H: CC 23), in and out, so a
machine whose older build kept LEV on A keeps its MIDI numbers. A TEST record keeps the test machine's look (some draw
as switches, or as ERR above 7); set `CORE_MACHINE_LOOKS` in the entry's
`flags` and point `looks` at eight `{look, ui}`, one per knob, to draw one
as any stock knob (`look`, a stock id; 0 keeps the record's) or with a UI
record of the mod's own (`ui`, as in `core_knob_looks`). The look's value
text comes with its graphic, so pick a stock knob whose both fit (FIN's
text is -64..+63, LEV's graphic a level bar). The knob keeps its own range and the graphic spans it:

```c
static const struct core_machine_look my_looks[8] = {
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {103, 0},           /* knobs[6], on F: a 0..127 dial (BD HARD DEC) */
    {457, 0},           /* knobs[7], on G: a switch */
};
const struct core_machine my_machine = {
    45, my_engine, -1, 0xff, CORE_MACHINE_LOOKS, "MY VOICE", "MYVC",
    {/* knobs */}, my_looks};
```

A machine whose knobs need value texts or labels of its own (an engine's
name on its ENG knob, labels that change with ENG) sets
`CORE_MACHINE_FNS` (core-ar2 0.38) and points `fns` at a
`struct core_machine_fns`, which answers by knob, `k` being `knobs[]`'
index (0 is LEV), so no stock record id is needed:

```c
static int my_text(int32_t k, int32_t value, char *buf)   /* value 8.8 */
{
    if (k != 1)
        return 0;                       /* the look's own text */
    strcpy(buf, names[(value * 4) >> 15]);   /* up to 11 characters */
    return 1;
}
static const struct core_knob_face *my_face(int32_t k, void *sound)
{
    return k >= 2 ? &faces[engine_of(sound)][k - 2] : 0;   /* sound 0: the current track's */
}
static const struct core_machine_fns my_fns = {my_text, my_face};
const struct core_machine my_machine = {
    45, my_engine, -1, 0xff, CORE_MACHINE_LOOKS | CORE_MACHINE_FNS, "MY VOICE", "MYVC",
    {/* knobs */}, my_looks, &my_fns};
```

The text is asked after the mods' `core_params` entries, wherever stock
asks a value's text (the header as the knob turns, the bottom bar), and by
a number look (look 41, SMP's), which draws it in place of the graphic: a
knob that shows a name rather than a dial takes look 41. The face is
asked after the mods' `core_knob_faces` entries, with their rules
(`pages.h`); a face with no `look`, `ui` or range keeps the knob's
`CORE_MACHINE_LOOKS` look. Both are called in the UI task, often: answer
from RAM.

The engine is called once per 32-frame block for each voice running the
machine, from the audio interrupt, as stock's are: `frame` is the analog
control frame and `blk` the track's parameter block (word k is the
sound's index 9 + k). It may call a stock engine (`CORE_ENGINE_*`) with a
block it fills itself, which is how the AE TX machines are built. A value's
text, or how a knob turns, can be changed through `core_params` (Parameter
pages, above).

The engine table holds core's trampoline for the slot,
which latches the voice's trig and velocity and then calls the engine.
In the engine, `core_voice_trigged(voice)` is 1 when the voice's track
trigged this block (sequencer, pad, chromatic, MIDI in, a retrig of a
sounding voice alike) and `core_voice_velocity(voice)` is the track's
velocity, `velocity << 8` (a MIDI note at 64 gives `0x4000`), before
accent. `core_voice_released(voice)` (core 0.15) is 1 when the track's note
ended this block (a pad, key or MIDI note-off, the note's length, the
sequencer) and 2 when stock cut every track at once (the kit and project
loads), else 0. It mirrors stock: the stop and the loads send every track a
note-off, so an end can come for a note that already ended; a mod that
sends MIDI keeps its own note-on flag.

Any stock engine can run this way: `core_track_default_machine(t)`,
`core_machine_engine(m)` and `core_machine_voices(m)` find one, and
`core_machine_defaults(m, blk)` fills a block with its knobs' defaults
(machines.h). Call an engine only on a voice its mask allows, and call
`core_voice_engine_reset(voice)` when the voice changes engine. An entry
in slots 44..52 with `CORE_MACHINE_DESTS` in its `flags` offers its knobs
as LFO, velocity and aftertouch destinations.

`core_track_sound(t)` is the sound a track's last trig played: its kit's
sound, or a pool sound under a sound lock (`core_track_pool_sound`).
`core_param_set(t, index, value, out)` sets a sound parameter from the UI
task as its knob does.

A kit or sound that uses the machine, loaded on a build without the mod,
gets DISABLE on that track, as stock does for any machine its voice may
not run. `examples/machine-ar2` is the smallest machine: BD COPY, BD
CLASSIC under another name.

**Machines by count.** Rather than pick a slot, a mod may declare its
machines in mod.json, each with the knobs it needs counted from LEV,
`"machine_knobs": [8, 4]`, and fill each entry's slot with `CORE_MACHINE(i)`
(machines.h). The linker gives each machine a free slot whose records
cover that many knobs (the fewest that do, then the lowest), past every
slot a mod claims by number, and keeps it in the lockfile from build to
build, since saved sounds name the slot ("Machine slots and page
ids"):

```c
CORE_MACHINES;                      /* extern char __machines[] */
const struct core_machine my_machine = {
    CORE_MACHINE(0), my_engine, 0, CORE_VOICE_BD, 0, "BD COPY", "BDCP", {/* ... */}};
```

`CORE_MACHINE(i)` is written as the slot itself: use it whole, never in a
sum. A claim by number on a slot the lockfile gives a machine in the same
build is refused, not moved.

**A stock hidden machine.** An entry whose engine is 0 keeps the slot's
stock engine, and one whose name or label is 0 keeps the slot's stock name
or label (with an engine of 0 core installs no trampoline, so the trig
getters are not latched for it). With a voice mask, such an entry unhides a
factory machine as an ordinary claim by number that the linker checks:

```c
const struct core_machine bd_test = {44, 0, 0, CORE_VOICE_BD, 0, 0, 0, {{0}}};
```

### The Mod Menu (core-dn1 2.2, Digitone mk1)

Holding a track key (T1-T4) on its own, about half a second, is core's: it
calls the handlers of `ev_hold` first, and when none takes it, it opens the
Mod Menu, a screen of what mods contributed to the table `core_menu`.
Each entry is a pointer to a descriptor:

| offset | field | |
|---|---|---|
| +0 | name | its label in the menu, 14 characters (core-dn1 2.2's list showed about 20) |
| +4 | open | `void open(void *brain, void *event, int track)`: picked. `event` is the key's that picked it, `track` the one held (0-3); with them a mod can open its page (`core_page_open`) or a screen of its own |
| +8 | tag | from core-dn1 2.3, optional: `0x49434F4E` ("ICON") when an icon follows |
| +12 | icon | a pointer to the icon: 16 rows of 16 pixels, an `unsigned short` each, the top row first, bit 15 the left pixel. 0 for core's own |

From core-dn1 2.3 the menu is a grid of tiles like an old PDA's launcher,
two across and two down with a scroll bar beside them. A tile has the
entry's icon over its label and, in its corner, the trig key that picks it;
the selected tile is drawn inverted, and a slot past the last entry shows
only its corners. An entry without an icon (a 2.2 descriptor of eight
bytes, or 0 at +12) gets core's own, a chip. Core 2.2 reads only +0 and
+4, so a descriptor with an icon works with either core; core 2.3 reads
the four bytes after a 2.2 descriptor too, and takes an icon only when
they are the exact tag. digitables' TABLES, in C:

```c
static const unsigned short digitables_icon[16] = {    /* table 1 as bars */
    0x0000, 0x0e00, 0x0e00, 0x0e00, 0x0e00, 0x0ee0, 0x0ee0, 0x0ee0,
    0x0eee, 0x0eee, 0x0eee, 0xeeee, 0xeeee, 0x0000, 0xffff, 0x0000
};

const struct {
    const char *name;
    void (*open)(void *brain, void *ev, int track);
    unsigned long tag;                  /* 0x49434F4E, "ICON": an icon follows */
    const unsigned short *icon;
} digitables_menu = { "TABLES", digitables_menu_open, 0x49434F4EUL, digitables_icon };
```

In the menu the arrows or any knob move the selection (UP and DOWN a row,
LEFT, RIGHT and the knobs a tile), YES or trig key N picks, NO or holding a
track key again closes it, and a page key (TRIG ... LFO) closes it and goes
on to its page; PLAY, STOP, FUNC and the track keys work as ever. A mod takes the hold from `ev_hold` when it has a better use
for it where it is: the macro mod lists TABLES (its TBL page) in the menu,
and opens its table editor when the hold comes with the TBL page on screen.

The hold is the stock key event's flags 0x9 (down, held), about 0.4 s in. A
key pressed meanwhile stops it, but one pressed before does not (MIDI held,
then a track key, selects a MIDI track) and neither does a knob, so core
counts a hold only when the track key went down with no other key down and
no knob turned since. The stock OS does nothing with 0x9 on a track key held
alone; a double press (the sound browser) and FUNC + a track key (mute) are
untouched.

On the Digitone the four UI sites (0x4001900c, 0x40019072, 0x40019d9c and
0x40019de4) go to core-dn1's own `core_dn_tick`, `core_dn_draw`,
`core_dn_key` and `core_dn_enc` (`menu.s`), which see to the menu and go on
to core.s's handlers, so core.s stays the Digitakt's.

**Submenus (core-dn1 3.1).** From an entry's `open()`, `void
core_menu_open(const void *const *list, int sel, void (*pick)(void *brain,
void *event, int track, int index))` shows another list in the same grid:
`list` holds descriptors like `core_menu`'s, ending in 0, and `sel` is the
one selected first. A pick then calls `pick` with the entry's index in place
of the entry's `open()`, after the menu has closed and gone back to its
root, so `pick` may open another list. NO closes a submenu like the menu, and
holding a track key always opens the root. The machines mod's MACHINES
entry opens one (below).

### Synth and filter machines (machines-dn2 0.1, Digitone II)

The experimental `machines-dn2` companion adds external synths in
**FUNC+SYN** on OS 1.12, and filters in its FLTR category, independently of
the synth. A mod contributes a stable ID and names, and its DSP code; the
firmware hooks live in the companion, which shows the stock OS each custom
machine as a fixed stock host type. See
[Digitone II machines](MACHINES-DN2.md) for IDs, host types and missing
mods, and the [track-synth contract](MACHINES-DN2-VOICE.md) or
[filter contract](MACHINES-DN2-FILTER.md) for registration and custom DSP. Any number of
custom synths and filters, from any number of mods, can share a build:
`elekloader.sdk.sharc.machine_artifact` packages each one's compiled code
as a relocatable kernel, and the linker places them all.
The producer's build handles compilation. The external
`digitone-2-mod-hack` example's `mise run build-c` builds SINE, LOWPASS and
DigiHealth together. This interface is implemented only for Digitone II.

### Machines and stock parameters (core-dn1 3.1, Digitone mk1)

On the Digitone mk1 the DSP (a second ColdFire) renders the eight FM voices,
and the main CPU's audio render (vector 191) runs each through its
multimode filter, then mixes them with the tracks' levels, pans and effect
sends. Core-dn1 3.1 adds what a mod needs to play its own sound in a voice's
place and to show its own parameters on a sound's pages.

**`ev_render_voices`.** At 0x4009e078 (0x4009e098 in 1.44) the render calls
a routine (0x40098fa4) just before its loop over the voices. By then eDMA
channel 47 has copied the DSP's eight voices for the block to SRAM at
0x80004110 (`fw_voices`): 32 samples a voice, signed Q1.31, 128 bytes apart.
Core makes that call itself, then calls each handler, `void f(int32_t
*voices)` with `voices` = `fw_voices`. A handler may write any voice's
block: what it writes is the voice's sound from there on, through its filter
(the FLTR page), the mixer and the effects. The DSP applies the AMP page's
envelope before its output, so a block written here has none of its own.
Interrupt level, 1500 blocks a second, inside the render, which uses the
EMAC: a handler that uses it leaves MACSR as it found it. For a voice v,
`fw_voice_track[v]` is its track, `FW_VOICE_PARAM(v, k)` its sound's slot k
(the locked values of the trig it plays), `fw_voice_pitch[v]` its pitch,
and bit v of `fw_gate_on` and `fw_gate_off` says it started or was released
in the last block. `ev_voice_on` passes the note event, whose +0x10 is the
velocity << 8.

**`core_param_override`.** A mod may answer for a stock parameter while it
wants to (on its own tracks, say) by contributing to the table
`core_param_override` a pointer to a descriptor:

| offset | field | |
|---|---|---|
| +0 | ui | `void *ui(int id)`: a UI record (84 bytes, the stock layout) for the id, or 0 for the stock one |
| +4 | name | `const char *name(int id, int field)`: the label for field 0x30 (the knob's short name), or 0; core-dn1 5.2 also asks for 0x28 (LFO destination name) and 0x2c (its group) |

Either may be 0; the first mod that answers wins. The value, its sound slot
and its range stay the stock parameter's. A UI record holds the knob's kind
at +0, how a turn moves the value at +4 to +0x10 (its stepper: ALGO steps
once every few detents, DTUN in fine steps), the value text's formatter at
+0x14 (`void f(int value, char *buf)`, the value 8.8) and three draw
delegates from +0x1c (the graphic, the value, the pop-up).
`core_param_ui_make(ui, id, look, fmt)` builds one: id's turn, the graphic
of the stock parameter look (0 for PTIM, a plain knob; -1 for id 0, the
firmware's 'none') and fmt as its text (0 keeps id's). A whole record copied
from another parameter brings that parameter's turn along: a plain knob's
over ALGO jumps two algorithms a detent. Core consults the table in the UI
record lookups (0x400899c8 and 0x400899e6) and replaces the routine that
makes a knob's label (0x400207b8, by jmp; the same address in 1.44). The
LFO destination list and DEST box also consult the table: 0x28 names the
destination, 0x2c its group. The box and an over-wide list row keep their
stock short name when no 0x28 override answers. Native sound
slots, destination order and modulation stay unchanged. The value pop-up's
long name and a page's group headings keep their stock names, and a page
view's own drawing stays (SYN1's algorithm diagram, SYN2's envelope graphs).

**`core_sound_set`.** `void core_sound_set(int track, int slot, int value)`
sets the sound slot (0-78) of synth track `track` (0-3) to `value` (8.8)
as a stock edit does: in the kit, then in the voices playing the track (the
stock setter's last step, 0x4009c972; 0x4009c992 in 1.44). A write to the
kit alone (`FW_SOUND_SLOT`) is not enough: a voice keeps a pointer to the
sound it loaded last (0x80003f5c + 4 v) and loads it again only for another
sound, so a voice that played the track before keeps the old value until a
stock edit or another sound reloads it. From the UI task.

Core-dn1 3.1 owns two more sites: 0x4009e078 (`core_render_voices`, by jsr)
and 0x400207b8 (`core_param_short`, by jmp).

### Machines on the Digitone (machines, Digitone mk1)

The `machines` mod (`mods/machines-dn1`) makes core-dn1 3.1's pieces into
machines: sounds that play a machine mod's voice in place of FM. A sound's
machine is its slot 0, which no stock parameter uses: the machine's id << 8,
0 for FM. The voice loads it with the rest of the sound at each note.
MACHINES in the Mod Menu opens a submenu of FM and the machines in the
build; picking one sets the held track's sound slot 0 (with
`core_sound_set`) and its SYN knobs to the machine's defaults, or to FM's
for FM. On a machine track the SYN1 and SYN2 knobs are the machine's
(`core_param_override`): its labels and value texts, on plain knobs that
turn as the stock ones do. SYN1's and SYN2's second pages are FM's alone and
show no labels, unless the machine takes them (machines 0.2, `DNM_PAGES2`,
below). Each block (`ev_render_voices`) a voice playing a machine
gets the machine's render in place of the FM voice, then the AMP page's
envelope (ATK, DEC, SUS and REL, the voice's slots 66-69) and the note's
velocity.

A machine mod contributes to the machines mod's table `dn_machines` a
pointer to a `struct dnm_machine` (`digitone-mk1/machines.h`):

| offset | field | |
|---|---|---|
| +0 | id | 1-127: claim it as the resource `dnmachine:<id>` |
| +4 | name | its label in the submenu, 14 characters |
| +8 | icon | 16 rows of 16 pixels for its tile, or 0 |
| +12 | knobs | 16 `struct dnm_knob`: SYN1 A-H, then SYN2 A-H; 32 with `DNM_PAGES2`: then SYN1's second page A-H and SYN2's |
| +16 | render | `void f(int voice, int *block, const struct dnm_voice *v)`: the voice's 32 samples, Q1.31; `block` holds the FM voice's on entry |
| +20 | flags | 1 (`DNM_OWN_ENV`): the machine applies its own envelope; 2 (`DNM_PAGES2`, machines 0.2): it takes the second pages too |
| +24 | defaults | as many values as knobs (8.8; -1 leaves one) set when a track switches to it, or 0 |

A knob is a label (5 characters; 0 leaves the knob unused), a formatter for
its value text (0: the number) and a stock id whose graphic it borrows (0: a
plain knob). Its value is the stock parameter's, in that parameter's range:
SYN1 A ALGO 0-7, B-D the ratios (as indices), E HARM -26..26, F DTUN 0-127,
G FDBK 0-127, H MIX -63..63, and SYN2 A-H 0-127.

**The second pages (machines 0.2).** A Digitone sound has room for 79
parameters, and the only three no stock parameter uses are taken ("Sound
slots are scarce", above). A machine sound's FM parameters, though, mean
nothing while the machine plays: with `DNM_PAGES2` a machine also owns the
SYN pages' second pages, knobs 16-31, eleven more parameters, saved with the
sound and p-lockable like the rest. Their ranges are FM's, because the DSP
still renders FM with them: 16-19 SYN1 2/2 A-D the ratio offsets, 0-127.99
in 1/256 steps (64 the middle); 24 ADEL and 28 BDEL 0-127; 25 ATRG, 26 ARST,
29 BTRG and 30 BRST 0-1; 27 PHRT 0-4. Knobs 20-23 and 31 have no parameter
and stay empty. A switch away from such a machine sets them back to FM's
defaults. An older machines mod (0.1) reads 16 knobs only.

`dnm_knob(voice, k)` reads knob k (0-31) for a voice; `dnm_phase_inc(pitch)` and `dnm_sin(phase)` are a
phase step a sample at 48 kHz and a sine. A voice that peaks at `DNM_PEAK`
(0x08000000) is about as loud as an FM voice at the stock defaults. The
render runs at interrupt level for every voice playing the machine, every
block (667 us), until its envelope ends; `struct dnm_voice`'s `idle` then
counts the frames it was not rendered (machines 0.4). In digikit's emulator
SINE takes about 3,000 instructions a voice a block.

`examples/dn-sine-machine` is a whole machine in C to start from: a sine at
the note that OCT shifts by octaves, FOLD folds, SUB doubles an octave down
and FINE (SYN1's second page, from 1.1) tunes by up to a semitone. It names
no firmware address, so its 1.44 port is empty:

```json
"contribute": [{"to": "dn_machines", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:sine_machine", 0]]}],
"requires": ["core", "machines"],
"resources": {"names": ["dnmachine:2"], "core": "3.1"}
```

The machines mod claims sound slot 0 as the resource `soundslot:0`; what it
does not do yet is in its README.

### Exclusive audio (core-dn1 3.2, Digitone mk1)

A mod can take the whole output: the audio inputs in, and everything the
Digitone plays out, with the synths silent. After the voices' filters and
their mix, the render (vector 191) calls its master stage (0x40096e14),
which mixes the voices and the inputs, runs chorus, delay, reverb and the
master drive, and writes the output and the USB block. In digikit's
emulator that stage takes a third of every block (31.9% of the 166,667
core cycles of a 667 us block at 250 MHz), and the voices' filters another
7.9%.

A mod contributes to the table `core_audio` a pointer to a record (`struct
core_audio_owner` in `digitone-mk1/core3.h`):

| offset | field | |
|---|---|---|
| +0 | on | nonzero: the mod has the output from the next block on; set and cleared from the UI task |
| +4 | render | `void render(int32_t *out, const int32_t *in)`: `in` is the block's input, 32 frames L,R in Q1.31 (the codec's 24 bits, left first on a Keys too); `render` writes all of `out`, 32 frames L,R in Q1.31 |
| +8 | flags | `CORE_AUDIO_MUTE_VOICES` (1): skip the voices' filters as well |

Each block, before the voices' filters, core takes the first record whose
`on` is set, in the table's order. While there is one, the master stage
does not run: core hands the owner the input, and sends what it returns to
the codec and to the USB block's main pair (the four effect buses silent,
the inputs where the master stage puts them). On a Keys it also clears the
Keys' second buffer at 0x80001000. With `CORE_AUDIO_MUTE_VOICES` the
voices' filter loop is skipped too: the second CPU still renders FM, but
nothing hears it and the main CPU does not filter it. The voice mix keeps
running (2.3% of a block): skipping it would leave a note that started
meanwhile silent after the owner lets go, until its next note. With no
record on, every block is stock. `render` runs at interrupt level inside
the render, which uses the EMAC: a mod that uses it leaves MACSR as it
found it. In the emulator, with the factory pattern playing, the stock
render takes 56.6% of a block and the render with THRU (below) owning the
output 17.9%, so an owner has about 64,000 core cycles a block at stock's
load. The emulator's tables assume zero-wait memory, so expect a unit to
run slower.

A build may hold several such mods, and their buffers can be large. The
Digitone profile has an area for them, `bulk` (0x44000000-0x47BE0000,
about 60 MB), which the OS never touches and never clears. A mod claims
its piece as a region, so the linker keeps two mods' buffers apart:

```json
"resources": {"core": "3.2",
              "regions": [{"name": "my buffers", "lo": "0x44000000", "hi": "0x44400000"}]}
```

It clears what it reads before it has written it. `fw_tempo` (3.2) is the
tempo the sequencer runs at, x 120: a mod in time with the Digitone takes
its grid from it and from `fw_timeline`.

`mods/digiswarm-dn1` (DigiSwarm) is a whole one: an effects engine for the
inputs, with eleven engines, a looper and its own page, buffers in the
bulk area, and MIDI CCs through `ev_midi_cc`; `mods/digiprism-dn1`
(DigiPrism) is another, a pedal with four reorderable modules of
effects, and DigiTide, DigiTriad, DigiReel, DigiHoard and DigiHalo
(`mods/digitide-dn1` and on) five more, sharing a pedal shell (`pedal.h`,
`pedal_dsp.inc`, `pedal_ui.inc`: the pages, SETUP, presets, TAP, BYPASS,
the CPU guard and the project data, copied into each). Each pedal's buffers
have a region of their own in the bulk area, so all seven share a build;
together they need core-dn1 4.0's RAM. `examples/dn-thru` is the smallest such mod. THRU in the Mod Menu takes
the output, and the inputs go straight to it at knob A's level; NO gives
it back. It names no firmware address, so its 1.44 port is empty:

```json
"contribute": [{"to": "core_audio", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:thru_owner", 0]]}],
"resources": {"core": "3.2"}
```

Core-dn1 3.2 owns two more sites: 0x4009e07e (`core_voices_gate`, by jmp
over the 14 bytes before the voices' filter loop) and 0x4009e146
(`core_render_master`, by jsr); in 1.44 they are 0x4009e09e and 0x4009e166.

### Insert audio (core-dn1 4.0, Digitone mk1)

An owner may instead take what the master stage made: an effect on
everything the Digitone plays. With `CORE_AUDIO_INSERT` (2) in its flags,
core runs the stock master stage as it is, with its own four arguments, and
then hands `render` what the stage wrote to the output: the voices, the
inputs as the mixer has them, chorus, delay, reverb and the master drive,
32 frames L,R in Q1.31. What `render` returns goes to the codec and to the
USB block's main pair in its place; the rest of the USB block (the effect
buses and the inputs) and a Keys' second buffer stay as the stage wrote
them. The voices always play: `CORE_AUDIO_MUTE_VOICES` is ignored with
`CORE_AUDIO_INSERT`, since the stage mixes what the voices' filters make.
The stock render keeps its own share of the block, so an insert has what
is left. In the emulator, with the factory pattern playing, the stock
render takes about 57% of a block (its master stage 53,240 of the block's
166,667 core cycles), and core's part of an insert, the conversion in and
out, about 600 cycles: an insert has a little under 40% of the block, less
what the UI task needs. TREMOLO's own render (below) takes 926 cycles.

Nothing else changes for the Digitone's own pages, so an insert may stay on
while they are on screen. `examples/dn-tremolo` is the smallest one: TREMOLO
in the Mod Menu turns a 4 Hz tremolo on everything on, and picking it again
turns it off. It takes no key and draws nothing, and like THRU it names no
firmware address, so its 1.44 port is empty:

```c
struct core_audio_owner trem_owner = { 0, trem_render, CORE_AUDIO_INSERT };
```

```json
"contribute": [{"to": "core_audio", "order": 70, "data": "00000000",
                "relocs": [[0, "abs32", "sym:trem_owner", 0]]}],
"resources": {"core": "4.0"}
```

The table's order still decides between owners: each block the first
record whose `on` is set has the output, so an exclusive mod that opens over
an insert that stays on contributes before it, with a lower `order`, and the
insert carries on once the exclusive one lets go. A mod may change its flags
from the UI task, as it may `on`: core reads them each block. A mod that
also runs on an older core-dn1 (3.2 or 3.3), as an exclusive owner there, can
tell whether the core takes inserts: 4.0 exports `core_audio_caps`, a long with
`CORE_AUDIO_INSERT` set, and a mod that lists it under `weak` in mod.json
reads 0 with an older core (the linker's `core_zero`). 4.0 owns no new
site: `core_render_master` (0x4009e146) runs the stage first for an
insert.

The addresses in these sections are OS 1.43's. In 1.44 the same
routines are there, unchanged but moved, and RAM is 0x1000 further on:
`mods/core-dn1/mod.json`'s `ports` has every one of core-dn1's sites for it.

The Digitakt mk1's core 2.1 owns these sites too (`mods/core/mod.json` says what each is;
in 1.54 they are at the same addresses, but 0x400a1706 is 0x400a1862):
0x40011322, 0x400225f0, 0x40022fe6, 0x40028f7e, 0x40029e9c, 0x4002a4e0,
0x4002a76e, 0x4002a9e8, 0x4002aee0, 0x4002ba7e, 0x40039dac, 0x40039dcc,
0x40039e80, 0x40039e86, 0x4003a43e, 0x4003afe4, 0x4003afee, 0x4003b448,
0x4003b452, 0x4003b49e, 0x4003b4ac, 0x4003b6d4, 0x4003b6de, 0x40077272,
0x40078f72, 0x40079124, 0x40079144, 0x400791d6, 0x40079240, 0x4007a2ea,
0x400a1706.

### Program changes (core-dn1 4.0, Digitone mk1)

`ev_midi_pc` gives a mod each program change the unit receives, on any
channel, before the stock applies it: a pedal can recall its presets, a
sequencer mod its scenes. The firmware's program change handler
(0x400ea19c) first tests MIDI CONFIG's "receive program changes", and with
it on takes the change that comes on PROG CH IN's channel (or the auto
channel's, when PROG CH IN is AUTO) and has the UI task change the pattern.
Core takes that test (0x400ea1a8, `tst.l` of the setting; 0x400ea41c in
1.44): each handler sees the change first, with `CORE_MIDI_PC_STOCK` in its
flags when the stock would apply it, and one that returns nonzero takes it,
so the pattern stays. With none taking it, core makes the same test and the
stock goes on. A mod that answers only while its page is open should return
0 when it is closed, so the unit's own program changes keep working.

`examples/dn-progchange` (PROG) is the smallest such mod: it shows each
program change in the screen's corner for two seconds, and takes the ones
on MIDI channel 16. Its handler:

```c
int32_t prog_pc(int32_t channel, int32_t program, int32_t flags)
{
    prog.channel = channel;
    prog.program = program;
    prog.flags = flags;
    prog.count++;
    prog.show = 60;
    if (channel != TAKE_CHANNEL)
        return 0;
    prog.taken++;
    return 1;
}
```

```json
"subscribe": [{"event": "ev_midi_pc", "fn": "prog_pc", "order": 50}, ...],
"resources": {"core": "4.0"}
```

### The note queue (core-dn1 4.1, Digitone mk1)

**`ev_note_queue`.** The sequencer fires a step about one step before it
plays: the fire builds the step's event (its note, or none for a lock trig,
and the step's p-locks) and queues it for the time the step plays,
microtiming and swing in. At that time the render starts the event's voices
with its locks, or puts a lock trig's locks into the track's voices. Every
note source queues its events through one routine (0x400fff04; 0x40100178 in
1.44): the sequencer's fires, a trig's or the keyboard's note, MIDI in, the
arpeggiator. Core takes its entry (by `jmp`, its first two instructions run
after the handlers) and calls each handler first, `void f(void *event,
uint32_t time)`, with the interrupts masked, as the routine then masks them:
`time` is on the timeline (`fw_timeline`'s units), and the event is 0x48
bytes (`core3.h`'s `FW_EVENT_*` macros):

| offset | | |
|---|---|---|
| +0 | kind | 0 a step's fire (its trig: a note or a lock trig), 1 the first step's, made as PLAY starts; 5 and 6 the arpeggiator's and the sequencer's own, not trigs |
| +8 | track | 0-3 the synth tracks |
| +0x28 | a fire's step word | bit 0 a note trig, bit 1 a lock trig |
| +0x38 | its p-lock list, or 0 | +8 the count, then from +0x14 `{u16 slot, s16 value}` 8 bytes apart |

The first step's event as PLAY starts (kind 1) has no p-lock list, and a
lock trig on that step makes no event then: the stock applies that step
another way, so a mod reads its locks from the lock table when the
transport starts. A mod that plays a track's locks itself (an effect's
p-locks, kept in a track's lock table: fxkit, "Effects" below) takes the
step's locks here and applies
them when `fw_timeline` reaches `time`: the step's own time, to within a
block. Interrupt level or
a task: keep it short, only read the event, and call no firmware.

Core-dn1 4.1 owns one more site, 0x400fff04 (`core_note_queue`, by jmp). It
is 4.0 and this, and `tests/test_sdk.py` checks it against the released 4.0.

A note from the trig keys in KEYBOARD mode does not come here: in digikit's
emulator its voice started with no call to the queue's entry (its event at
the voice, `FW_EVENT_MODE` 2). `ev_voice_on` and `ev_voice_ready` see every
voice a note starts, whatever played it.

### Parameter pages and the starting voice (core-dn1 4.2, Digitone mk1)

Every parameter page, stock or a mod's (27-30), is one class in the firmware
with one knob handler (0x400452da) and one value getter (0x40043dd0), at the
same addresses in 1.44. A knob turn goes into the held steps' p-locks when
trig keys are held in GRID REC, and into the track's sound otherwise; each
knob shows its value from the same two places, a held step's lock drawn
inverted. Core-dn1 4.2 lets a mod keep values of its own for a stock
parameter, and put them into the voices that start notes:

- **`ev_param_turn(view, id, delta, knob)`**, at the handler's question
  "are steps held?" (0x400455ba, by jsr). With steps held, the stock edits
  their locks and the handlers are not asked. Otherwise the first handler
  that returns nonzero takes the turn: the stock neither edits the sound nor
  shows its pop-up. `delta` is the step the stock would add (8.8; a coarse
  parameter's whole step is 256, acceleration in), `knob` 0-7 for A-H.
- **`ev_param_value(view, id, &value, &locked)`**, at the getter's entry
  (by jmp). The first handler that returns nonzero answers: `value` is shown,
  inverted when `locked` is 1 (core clears it first). Otherwise the stock
  answers. Not every picture comes from the getter: the SYN pages draw from
  the views' value routine (+0x58, 0x400432dc, the same in 1.44), as SYN2's
  envelope page does its knobs and both envelopes, SYN1 its algorithm, and
  the knob handlers what to draw again; the getter falls back to it too.
  Core asks the handlers at its entry for the track's own sound (`locked` is
  not used there), and at the envelope page's own call of it (0x4004b462;
  0x4004b482 in 1.44), where it sets the page's flag for an inverted knob
  from `locked`. A page asks for each knob every frame it draws, and draws only
  when something on it changed: a mod that changes what it answers sets
  `ctrl + 0x20` in `ev_tick` to have the frame drawn again.
- `core3.h` gives a page's own answers for these handlers:
  `CORE_VIEW_KNOB_ID(view, knob)` (the parameter on a knob) and
  `CORE_VIEW_SOUND_VALUE(view, id)` (the value with no trig held: the
  sound's), and `CORE_PARAM_LOCKABLE(id)` (from `fw_param_uirec`). A
  parameter id is a sound slot when `fw_slot_ids[k] == id` for its record's
  slot k (`fw_params + 60 id + 4`); FX, track and trig parameters have slots
  of their own sets.
- **`ev_voice_ready(voice, track, event)`**, at the note-on loop's last
  instruction for a voice (0x4009eadc; 0x4009eafc in 1.44, by jsr), after
  `ev_voice_on`. The voice holds its sound by now (all of it for another
  sound, or the slots in `fw_voice_locked` again for the same one) and the
  event's p-locks over it. `fw_voice_locks(voice, list, fw_voice_params)`,
  the render's own routine, puts a list in the event's layout (+8 the
  count, from +0x14 `{u16 slot, s16 value}` 8 bytes apart) into the voice
  as it does a step's: each slot's target, the smoother's value (the note
  starts there) and the slot's bit in `fw_voice_locked`, so the voice's next
  note loads it from the sound again. The note is `fw_voice_pitch[voice] >>
  16`; `FW_EVENT_MODE(event)` is 2 for the trig keys in KEYBOARD mode. The
  first step's event as PLAY starts has no list (above): its step's locks
  are in the lock table.

A value written into a voice outside its start (an edit the held note should
hear) goes into `fw_voice_params` from the render, with the slot's bit set
in `fw_voice_locked` for the next note to put it back.

Core-dn1 4.2 owns five more sites, 0x400455ba (`core_param_turn`),
0x40043dd0 (`core_param_value`), 0x400432dc (`core_param_value58`),
0x4004b462 (`core_param_value_syn`) and 0x4009eadc (`core_voice_ready`), and adds
variable project data blocks (above). `tests/test_sdk.py` checks it keeps
all of the released 4.1, 4.0, 3.2 and 2.3.

### Lane parameters, knobs on pages and TRIG's second page (core-dn1 5.1, Digitone mk1)

A Digitone sound has three spare slots ("Parameter slots", above), so a mod
parameter that keeps its values in a sound and takes p-locks there is
scarce. A **lane parameter** keeps them in core instead: a `core_params`
descriptor whose slot (+8) is `CORE_SLOT_LANE` (-1). It has a value per
track in each pattern, as a trig parameter (NOTE, VELOCITY) has, and a
p-lock on any step: with trig keys held in GRID REC its knob edits the held
steps' locks, drawn inverted, and otherwise the track's value.
`CORE_LANE_NOLOCK` in the lane flags (+68) makes it a track value only.
Values are whole numbers: the record's min, max and default >> 8, min 0 or
more. A trig removed takes its lane locks with it.

```c
int32_t core_lane_value(int32_t id, int32_t track, int32_t step);  /* the lock, else the track's */
int32_t core_lane_lock(int32_t id, int32_t track, int32_t step);   /* the step's lock, or -1 */
int32_t core_lane_track(int32_t id, int32_t track);                /* the track's value */
int32_t core_lane_set(int32_t id, int32_t track, int32_t step, int32_t value);  /* UI task; step -1: the track's */
```

They read the pattern the sequencer plays (in `ev_note_built`, the one the
note came from). Core keeps every pattern's lanes in its RAM, by pattern
number, and stores them with the pattern as lock rows: after stock's rows, a
row `0x80 + lane` for each track with locks, and a row `0xC0 + lane` for the
tracks' values (lane = id - 182). The stock OS skips rows whose id is 79 or
more, so a project saved with lanes loads on it, without them. A pattern has
80 rows: stock's go first, and a lane row that no longer fits is left out of
that save. Lane rows count toward stock's limit of 79 too: in a pattern
nearly full of locks, a new stock lock can show "Lock mem full" sooner,
although a save still writes stock's rows first. A pattern, track or page copied and pasted carries no lanes, and
a pattern cleared keeps them.

**Knobs.** A `core_knobs` entry, `struct core_knob {page, knob, id}`, puts a
parameter on a page's empty box (knob 0-7, A-H; claim `knob:<page>:<knob>`).
Page 1-26 is a stock page: 19, the MIDI tracks' TRIG page, has E, G and H
empty. `CORE_PAGE_TRIG2` (30) is core's second TRIG page for the synth
tracks, "Trig Parameters (2/2)", shown once a mod puts a knob on it: TRIG
pressed again steps to it (`core_trig2` is its descriptor, for
`core_page_open`).

**The notes the sequencer builds.** `ev_note_built(track, step, event)` runs
as the sequencer builds a step's note (tracks 0-3 a synth track's, 4-7 a
MIDI track's), before it is queued, and a handler may change the note:
`CORE_EVENT_SOUND(event)` is the sound a synth note plays, the track's or a
pool sound for a sound lock (`fw_pool_sounds` + 0x146 n, n below
`core_pool_count()`). Interrupt level. `core_note_step(event)`, from
`ev_voice_on` or `ev_voice_ready`, gives the step a note came from, or -1
for the keys, MIDI and the arpeggiator. PLAY plays a first step the
sequencer built ahead while stopped: core builds it again when a lane
changes while stopped, and `core_note_step` knows the copy PLAY makes of it.

Core-dn1 5.1 owns ten more sites: four more table moves for the ids, the
lock rows' save (0x400090f2) and load (0x40008ee6), by jmp at their entries,
and the note builders' four calls (0x40094d4e, 0x40094d7e, 0x40095b28,
0x40095b3a; in 1.44 0x20 further on). Mods on it:
[digichoke](https://github.com/irpina/digichoke) (CHK),
[digipcsound](https://github.com/irpina/digipcsound) (PRG) and
[digiloop](https://github.com/irpina/digiloop) (LOOP).

### The mods' RAM (core-dn1 4.0, Digitone mk1; core 4.0, Digitakt mk1)

The linker lays every mod's `.run`, the tables and every `.bss` out in one
area, and core's boot copier puts them there before the OS starts. On the
Digitone it was the Digitakt mk1's, 0x47BE0000-0x47C00000, 128 KB: a few
effects mods of 25-40 KB each filled it. From core-dn1 4.0 the area is
0x43EC0000-0x44000000, 1.25 MB, between the OS's highest buffer and the
`bulk` area. The profile says so (`core_ddr`: from a core's version on, the
area in place of `ddr`), so a build with an older core keeps 128 KB, and
mods need no change: the linker relocates them wherever they go. A mod
that needs more than 128 KB on its own says `"core": "4.0"`. Mods that are
over 128 KB only together need say nothing: the app, the web page and the
kit take 4.0, the newest core, for every selection ([CORES.md](CORES.md),
"How a build picks one").

Why there: the OS's instruction operands in DDR end at a 384 KB ring,
0x43E472C0-0x43EA72C0, whose end it compares at 0x43EA72C8 and
0x43EA72C9 (0x4008d660-0x4008d724 in 1.43). Nothing of the OS's points
above it, in 1.43 or 1.44, and the area starts 64 KB further on. The mods'
code and tables travel in the OS file (their `.bss` does not), so the file
grows with them: the patcher refuses a build the bootloader could not
unpack in place, or one past the flash. With core-dn1 4.0, five effects
pedals, DigiSwarm and DigiPrism in one build take 243 KB of it, and the
file still unpacks in place with 427 KB to spare.

The Digitakt mk1 has less to give: its 64 MB sample pool and the 4 MB
audio input ring above it fill the DDR the OS does not use for itself. Its
core 4.0 (core 3.0's code, with no change but the version) lays the mods
out from 0x47BC0000 to 0x47C00000, 256 KB in place of 128 KB: the whole
gap between the pool's end (0x47BAF640 in 1.53, 0x47BBF640 in 1.54, which
the OS compares against) and the ring at 0x47C00000. No instruction operand
points into it, and in an emulator run nothing writes there. As on the
Digitone, a build takes 4.0, the newest core, for every selection.

### Large buffers on the Model:Cycles: the bulk area

The mods' own area (0x47E00000, 256 KB) holds their code, tables and
`.bss`. A buffer of megabytes, such as a sample pool, goes in `bulk`:
0x42800000-0x47E00000 (86 MB), as on the Digitone mk1. A mod claims a piece
of it as a region, which the linker keeps apart from every other mod's:

    "resources": {"regions": [{"name": "sample pool", "lo": "0x43800000", "hi": "0x46700000"}]}

It starts where the highest buffer the OS names ends (its 4 MB buffer at
0x4A400000, the uncached view of 0x42400000), and no decoded operand of
1.13's code names anything from there up to the mods' area, under any of
the DDR's eight views. The area is cacheable through 0x40000000-0x47FFFFFF
(ACR0) and uncached through the same addresses plus 0x08000000. The OS
never clears it: a mod clears what it reads before it has written it. The
Model:Samples keeps its sample pool there, so its profile has no `bulk`.

### The master output and the master pages (core 4.1, Digitakt mk1)

Mods that work on the whole mix (a master EQ, a master effect suite) used to
patch the same places: the instruction that hands the master pair to the
outputs (0x400721e6 in 1.53 and 1.54) and the master view's draw, keys,
knobs and title in its vtables. Only one of them could be in a build. Core
4.1 owns those places once and offers them to any number of mods:

- **`ev_render_master`**: `void f(int32_t *pair)`, once a block in the
  render (interrupt level), with the block's master pair, 32 frames of
  {L, R} 32-bit samples, before it goes to the main outputs, the headphones
  and the 12-channel bus the USB stream is built from. A handler changes it
  in place, and the scope, spectrum and tuner show the change. Handlers run
  by their `order`, each on what the one before left. The EMAC is the
  stage's: MACSR is 0xA0 (fractional, saturating), and its loop right
  after the event accumulates into ACC0 and ACC1 from 0. A handler may use
  the EMAC: core puts MACSR back and clears ACC0 and ACC1 after the
  handlers. With none, core runs four instructions more than the stock
  (the call, a test, a branch and the return).
- **`core_mpages`**: pages of the master view (FUNC+LFO steps through
  them). Contribute a pointer to a `struct core_mpage` (`core3.h`): the stock
  page it follows (11 COMP, 12 internal mixer, 13 external mixer; any other
  value puts it last), its short name and title, and `draw`, `key`, `enc`
  and `clear` (any may be 0). Core puts the page in the view's list, as kind 0
  (the firmware's "None" page, which has no knobs), and while it is shown
  gives the title bar and the pop-up its names ("Master EQ (2/4)") and
  calls `draw(view, bmp)` after the stock draw (the title bar, and below
  it kind 0's eight empty knob boxes, which the page clears where it
  draws: `fw_fillrect(bmp, 0, 0, 127, 52, 0)` clears them all),
  `key(view, event)` and
  `enc(view, event)` before the stock handlers: nonzero takes the event,
  and `clear(view)` when the page is cleared (FUNC + a held LFO + PLAY,
  as on the stock pages), after the stock clear has shown its pop-up.
  Pages that follow the same stock page keep their `order`. A mod that
  reads keys or knobs itself (`ev_key`, `ev_enc`) asks
  `core_mpage_shown(view)` which page is up; `core_mview` is the master
  view and `core_mview_draws` counts its draws, so a tick that sees the
  count move knows the view is on the screen. `fw_invalidate(view)` has a
  page drawn again after a change.
- **`ev_fxmix`**: `void f(void *menu)` when SETTINGS > GLOBAL FX/MIX is
  built, after its last row: add rows with `core_additem(menu, row)`, as
  `ev_settings` handlers do.

The descriptor lives in `.data` (core writes its last two words, the view
and the page's place in its list). The smallest mod that uses all of it is
[examples/master-mono](../examples/master-mono): a page after the internal
mixer whose knob A sends the outputs stereo, mono or swapped. Digi EQ and
Tone+FX are built on it, and combine.

### Key LEDs and each block's sound parameters (core-dn1 3.3, Digitone mk1)

Two events for mods that perform over the stock pages rather than replace
them.

**`ev_key_leds`.** Each UI frame clears every key LED and then lets the
visible views set theirs (0x400e5d22, 0x400e5f96 in 1.44, called at
0x40018332 in both); the first setter of an LED wins. Core calls the
handlers, `void f(void *mgr)` with the LedManager, before that call, so a
handler's LED stays over the stock view's while the stock page shows the
rest: a mod's state on the trig keys, the track keys or the page keys.

**`ev_render_params`.** Each audio block the render (vector 191) writes the
sound parameter words from the smoother, which glides each toward its
target (`fw_voice_params`), then calls its controller stage (0x4009c058,
0x4009c078 in 1.44; called at 0x4009db80, 0x4009dba0), where the mod wheel,
breath, aftertouch, the LFOs, pitch, pan and gain ride on them; the second
CPU renders them. Core calls the handlers, `void f(int16_t *words)`, before
the controller stage: voice v's slot k is `words[79 * v + k]` (8.8, the
layout of `fw_voice_params` past its 18 bytes), the global FX's (chorus,
delay, reverb, master) are record 8. A change lasts this block: the
smoother writes the words again for the next, so nothing builds up and the
kit and the targets are untouched; to hold a value, write it every block.
The words of a block are rendered and filtered in the next two, so
`ev_render_voices` hears a change two blocks on. Interrupt level, inside
the render: a handler that uses the EMAC keeps MACSR as it found it.
`fw_voice_track[v]` is voice v's track. A mod that writes the targets
instead (`fw_voice_params`) changes what the smoother glides to, and the
glide with it.

With no handler each site costs a test and a jump: the stock call runs as
it was, by a tail jump with the stack as it came.

### Effects (fxkit, Digitone mk1)

An effect on the Digitone mk1 (a pedal on the audio inputs, say) is a whole
mod: its own Mod Menu entry opens its page, and while it is active it owns
the audio (`core_audio`, exclusive, the synths muted). The `fxkit` mod
(`mods/fxkit-dn1`, needs core-dn1 4.1) gives every such effect in the build
what it would otherwise each build itself: a mixer around it, two LFOs on its
knobs, p-locks that follow the pattern, and their pages. One effect is the
active one at a time; opening another's entry hands it the audio.

- **The audio.** fxkit owns the output for the active effect: the inputs
  through the mixer's input stage (IN L, IN R: their levels, on the stock
  mixer's law for its input levels, 16 (v / 127)², so 32 is unity and 127
  +24 dB; L PAN, R PAN: where each sits), the effect's `render`, then MIX
  (the dry against the effect, for an effect that leaves the dry to fxkit),
  WDTH, BAL and VOL (100 unity). A CPU guard (DMA timer 0) bypasses the effect when the render
  has no time left (`fx_overload`). An effect that plays as an insert of its
  own (DigiPrism with SOURCE DIGITONE) turns fxkit's owner off for itself
  (`fx_chain(e, 0)`) and keeps its values.
- **Its values**, each block at the render's entry, the effect's `values(val,
  flags)`: each knob by its slot (8.8), its own value, or the p-lock of the
  step that plays, with the LFOs on them; `FX_V_BYPASS` when BYP or the guard
  bypassed it (an effect with `FX_OWN_BYPASS` gets the call all the same, for
  its tails).
- **The LFOs** are the stock LFO page's eight controls (SPD, MULT, FADE,
  DEST, WAVE, SPH, MODE, DEP), run with the stock LFO's arithmetic: its
  phase step `tempo × (SPD − 64.0) × 2 >> (11 − MULT)` (14400 for the tempo
  from MULT 12, the free rates), a turn of 0x5265c000, the stock waves,
  fades and modes, a trig of the lock track as their TRIG. DEST lists only
  the effect's knobs and the mixer's, by their names.
- **The p-locks are the pattern's.** fxkit keeps them in one synth track's
  lock table (the lock track: T4 unless the effect's SETUP says otherwise,
  `fx_lock_track_set`), as the firmware's lock setter (0x40024236) does: the
  value at `fw_pattern + 0x1e80 + 10319 × track + 160 × step + 2 × slot`, the
  row's count of locks at +0x9e (as 0x40023ed2 counts them), the slot's used
  byte at +0x2800 (0x400241f6), and a lock trig on a step with no trig. So
  the stock saves, loads, copies and pastes them with the pattern, and the
  sequencer fires them: `ev_note_queue` hands fxkit each trig of the lock
  track with its time, and its locks last that step, at the lock track's
  SCALE: a track's own at `+0x3c7` of its 976 bytes in per-track mode (the
  pattern's `+0x160f8 + 0x19` is 1), else the pattern's at `+0x160f8 + 0x1a`,
  0-6 for 2x, 3/2x, 1x, 3/4x, 1/2x, 1/4x, 1/8x (measured on 1.43). fxkit 0.1
  held them to the track's next trig, which on a lock track with trigs only
  where there are locks kept a knob locked for the rest of the loop (the
  first step's, as PLAY starts, fxkit reads from the lock table). The lock
  track should play nothing of its own in a pattern where the effect has
  locks: its notes would take them too, and an arpeggiator on it turns its
  trigs into the arpeggiator's events (the default project's T4 has one).
- **LOCK mode.** `fx_lock_key` gives an effect's page the stock's way of
  locking: the trig keys are the steps of a 16-step page (PAGE the next,
  as many as the pattern has), a trig held and a knob turned
  (`fx_turned`) is that step's lock, FUNC + a trig clears the step's locks
  of the effect's, and while a trig is held `fx_view` shows its locks.
  `fx_lock_strip` draws the page's 16 steps for a title bar (the LEDs are the
  stock's).
- **The pages.** `fx_page_draw`, `fx_page_turn` and `fx_page_push` are the
  MIXER (page 0) and the LFOs (1, 2) as the stock FLTR, AMP and LFO pages are
  laid out: two rows of four controls over their labels; `fx_draw_controls`,
  `fx_knob_turn` and `fx_knob_push` the same for eight slots of the effect's
  own. The LFO pages are the stock LFO page: its own knob graphics (fxkit
  calls the stock's drawers from the parameters' UI records, `fw_uirecs` by
  `fw_slot_ids`), WAVE and SPH as one picture of the wave from its start
  phase, DEST's box and its list (a turn opens it, YES picks with
  "Confirmed!" in the title, NO closes it), SPD and DEP in the stock's fine
  steps, gathering speed with the knob as the stock's do (measured with the
  panel's counts one a message: 0.11 a detent 150 ms apart, 0.25 at 75 ms,
  0.46 at 30 ms, 0.68 at 15 ms), the lists (MULT, WAVE, MODE, DEST's) a step
  every second detent, and the stock's defaults. On the MIXER and LFO pages a turned
  knob's value shows under it for a while, in the stock's text, as on the
  stock pages. While one of them is on screen an effect gives its keys to
  `fx_page_key` first (DEST's list takes YES, NO, UP and DOWN), adds
  `fx_page_state()` to what makes it draw again, and shows an LFO page's
  title as it is ("LFO (1/2)", as the stock's). The effect draws its title
  bar and its left column.
- **Saving.** `fx_pack` and `fx_unpack` put an effect's mixer and LFOs in
  `FX_PACK` (23) bytes of its own project data, last in its block (a block
  saved with fewer loads with the rest zero, which `fx_unpack` reads as the
  format before); pack again when `fx_serial(e)` (a count of the changes to
  its values) moves, not every tick: the UI task's time is the firmware's
  too. fxkit's own block (`FXKT`) holds the lock track and the inputs. The
  locks are the pattern's.
- **The inputs.** `fx_input_mono()` (fxkit 0.2) is one STEREO/MONO setting
  for every effect: an effect's SETUP shows and sets it
  (`fx_input_mono_set`) and its render applies it (input L on both sides).
  fxkit saves it; a project without it keeps what is set.

An effect mod contributes to the table `fx_effects` a pointer to a `struct
fx_effect` (`digitone-mk1/fxkit.h`): its name, its knobs (each a slot, a
kind: `FX_KNOB` 0-127, `FX_BIP` -64..+63 or `FX_OPT` with its options'
texts, a default, a label and a long name), flags (`FX_OWN_MIX`: it mixes
the dry itself; `FX_OWN_BYPASS`: it bypasses itself, with its tails) and
three calls: `init()` once, before fxkit reads its knobs, `values()` and
`render(out, in)`, 32 frames L,R in Q1.31, at interrupt level. Its knobs'
slots: page 1 17-24 (`FX_S_P1`), page 2 27-34 (`FX_S_P2`), settings
50-53, 35-37, 25 and 38-40 (`FX_S_SET(0)`-`FX_S_SET(10)`), 54-64; the
mixer's are 66-76 and the LFOs' 1-16. From the UI task the effect calls
`fx_activate` from its entry's `open` and `fx_deactivate` on NO; `fx_get`
and `fx_set` reach its own values, and `fx_set_later` does from the MIDI
task. `examples/dn-fx-gain` (GAIN) is the smallest: a level, a tone and the
right side's phase, with its page (SYN1 its knobs, AMP the MIXER, LFO the
LFOs, RECORD the LOCK mode, MIDI the stock UI with GAIN playing, NO off). It
names no firmware address, so its 1.44 port is empty:

```c
static const struct fx_param gain_params[] = {
    { FX_S_P1, FX_KNOB, 0, 100, "GAIN", "Gain", 0 },
    { FX_S_P1 + 1, FX_KNOB, 0, 127, "TONE", "Tone", 0 },
    { FX_S_P1 + 2, FX_OPT, 2, 0, "PHAS", "Phase R", gain_phase },
    { 0 }
};
const struct fx_effect gain_effect = {
    FX_ABI, "GAIN", gain_params, 0, 0, gain_values, gain_render,
};
```

```json
"contribute": [{"to": "core_menu", "order": 39, "data": "00000000",
                "relocs": [[0, "abs32", "sym:gain_menu", 0]]},
               {"to": "fx_effects", "order": 50, "data": "00000000",
                "relocs": [[0, "abs32", "sym:gain_effect", 0]]}],
"requires": ["core", "fxkit"],
"resources": {"core": "4.1"}
```

DigiSwarm, DigiPrism and the five pedals (DigiTide, DigiTriad, DigiReel,
DigiHoard, DigiHalo) are effects on fxkit from their 0.2, with the same keys
as GAIN: SYN1, SYN2 and FLTR their three pages, AMP the MIXER, LFO the LFOs,
RECORD the LOCK mode, MIDI the stock UI with the effect playing, NO off; their
SETUP has the LOCK TRACK. The pedals share theirs through the pedal shell
(`pedal_ui.inc`); DigiSwarm's engine, Hold and Reverse lock too, and
DigiPrism's modules and their order. DigiPrism's SOURCE DIGITONE stays an
insert of its own (`fx_chain(e, 0)`), with fxkit's values all the same.

### Step-fire events (seq-events, Digitone mk1, Digitakt mk1 and Octatrack)

Mods that change what the sequencer plays (rhythm and melody generators,
performance effects) need the same instructions of the step fire, and two
mods may not patch one site. The `seq-events` mod (`mods/seq-events-dn1` on
the Digitone mk1, `mods/seq-events-dt1` on the Digitakt mk1,
`mods/seq-events-ot` on the Octatrack) owns the fire's sites, audio and MIDI
tracks, once, and offers each stage of it as tables mods subscribe to. The
names are one set for every device seq-events serves (`seq-events.h`); a mod
includes its device's header, `digitone-mk1/seq.h`, `digitakt-mk1/seq.h` or
`octatrack/seq.h`, which gives the sizes and includes it. Every handler runs
at interrupt level, in the fire (the Octatrack's: the sequencer's tick): keep
it short and call no firmware. `track` counts the audio tracks first
(`SQ_AUDIO`: the Digitone's 0-3, its synth tracks; the Digitakt's and the
Octatrack's 0-7), then the MIDI tracks (`SQ_TRACKS` in all: 4-7; 8-15).

| | Digitone mk1 | Digitakt mk1 | Octatrack |
|---|---|---|---|
| `SQ_AUDIO`, `SQ_TRACKS` | 4, 8 | 8, 16 | 8, 16 |
| `SQ_NOTES` | 8 | 4; an audio track plays `notes[0]` only | 4, the MIDI tracks' NOTE and NOT2-NOT4; no notes on the audio tracks |
| `SQ_SLOTS` | 79 | 53 | 30: the page-1 knobs, in order (AMP VOL is 15); the byte is the value >> 8 |
| `SQ_TRIG`, `SQ_LOCK` | the step word's bits 0 and 1 | bit 0 with the SYN trig on, and without (FUNC + trig's lock trig) | a trigger or one-shot trig; a trigless or lock trig |
| velocity | every track | every track | the MIDI tracks' VEL |
| the key (`sq_track_info`) | the keyboard's ROOT and SCALE | none: `SQ_ROOT_NONE`, `SQ_SCALE_NONE` | none |
| when it runs | at the step | at the step | a step ahead of the sound |
| a limit | | a step word with 0x0004 set never fires, whatever a handler answers | a trig a handler adds does not end a slide |

| event | prototype | |
|---|---|---|
| `ev_fire_step` | `int32_t f(int32_t track, int32_t step, int32_t len)` | the step the fire reads: return it; one outside 0..len-1 is ignored |
| `ev_gen_trig` | `void f(int32_t track, int32_t step, int32_t first, uint32_t *trig)` | does the step fire, `*trig` `SQ_TRIG` (note trig) and `SQ_LOCK` (lock trig), the stored step's to start with |
| `ev_fire_trig` | the same | every track, after every `ev_gen_trig` handler |
| `ev_fire_cond` | `void f(int32_t track, int32_t step, int32_t *pass)` | a trig condition's or probability's outcome: 1, 0, or -1 the probability decides |
| `ev_gen_notes` | `void f(int32_t track, int32_t step, int32_t generated, int8_t notes[SQ_NOTES])` | the notes a fired note trig plays; `notes[0]` the note (-1 none), the rest intervals added to it (a chord; `SQ_NOTES` 8 on the Digitone); the stored notes to start with, or the track's NOTE for a `generated` trig (it fires with no stored note trig) |
| `ev_fire_notes` | `void f(int32_t track, int32_t step, int8_t notes[SQ_NOTES])` | every track, after every `ev_gen_notes` handler |
| `ev_fire_vel` | `void f(int32_t track, int32_t step, int32_t *vel)` | the velocity, 0-127 |
| `ev_fire_locks` | `int32_t f(int32_t track, int32_t step, struct sq_lock *out, int32_t room)` | audio tracks: write up to `room` parameter locks (a sound slot below `SQ_SLOTS`, 79 on the Digitone, and its 8.8 value) and return how many |

A stage with two phases runs every generator (`ev_gen_`: what the step is)
before every effect (`ev_fire_`: what is done to it), whatever their
`order`, which sorts handlers within a phase. Each handler changes in place
what the one before left, the first what the stock step made, and
seq-events checks the value after each (bits masked, the step's range, the
velocity clamped, lock slots). `first` is 1 at the trig test's read of the
step, 0 at the fire's second read: both reads must get the same answer.

Beside the events, seq-events keeps a step clock per track (`sq_clock`: the
last real step the fire loaded, and a parity that flips on each wrap), reads
a track's facts when asked, from the pattern a fire reads (`sq_track_info`:
its length, the master length, NOTE, the keyboard's ROOT and SCALE;
`sq_stored`: its stored note trigs, UI task), and re-arms a stopped
sequencer for tracks a mod changed (`sq_rearm`, UI task). A device that
keeps no key for a track gives `root` `SQ_ROOT_NONE` (0xff) and `scale`
`SQ_SCALE_NONE` (-2; -1 is chromatic): a mod that needs a key checks
`root`. The Digitone never gives them; the Digitakt always does.

`examples/dn-euclid` (Digitone), `examples/euclid` (Digitakt) and
`examples/euclid-ot` (Octatrack) are a whole one: track 1 fires 5 steps of every 16,
the same C with the device's header.
It names no firmware address, so its port (1.44, 1.54) is empty:

```json
"subscribe": [{"event": "ev_gen_trig", "fn": "euclid_trig", "order": 50}],
"requires": ["core", "seq-events"]
```

**On the Octatrack** (`examples/euclid-ot`, the same C) the sequencer does not
read the pattern when a step fires: its tick, an interrupt, builds each
track's next step into a record at the start of the step before it, from the
pattern's masks, a timing halfword and 32 lock bytes. The events run in that
build, so about one step ahead of the sound, and seq-events lets the stock
builder do the rest: it writes what the handlers changed into the pattern for
the one build and puts it back when the builder returns. What that means for a
handler:

- `first` is 1 for a build, and 0 for a repeat of an edit's build (the first
  step is built twice when PLAY is pressed); an edit of a step is built again
  with the events, playing or not.
- `sq_clock` follows the tick's own builds, a step ahead of the sound.
- `ev_fire_cond` gets the stock condition's answer, 1 or 0 (the Octatrack
  folds its probabilities into its conditions: never -1), and is asked only
  of a step that fires.
- A step with nothing stored that a handler makes fire has no stored locks, no
  condition and no micro-timing.
- `ev_gen_notes`, `ev_fire_notes` and `ev_fire_vel` run on the MIDI tracks
  (NOTE, NOT2-NOT4, VEL as lock bytes, or the Part's values where there are
  none); an audio track plays a sample, and its raw PTCH is not a note. A lock
  on its AMP VOL (slot 15) is its accent. `ev_fire_locks` runs on the audio
  tracks only, as everywhere.
- `ev_step_built`, the Octatrack's own, is the record the builder has staged,
  for a mod that edits it where it would otherwise hook the builder (below).
- Not offered: the staging-to-pending copies and the frame interrupt's trig
  record after the builder, the sequencer's MIDI packets, pattern and Part
  changes. [mods/seq-events-ot](../mods/seq-events-ot/README.md) has the sites
  and what was checked. The voice-time dispatch is
  [trig-events](#trig-events-octatrack), below.

**`ev_step_built`** (Octatrack only; `octatrack/seq.h`):

| event | prototype | |
|---|---|---|
| `ev_step_built` | `void f(int32_t track, int32_t bank, int32_t pattern, int32_t step, int32_t n, const struct sq_built *rec)` | after the builder has staged a build's record and the stages have run, with the pattern as stored: `rec` points at the words the tick copies out next |

The tick builds each track's next step with `builder(track, bank, pattern,
step, n)` and copies what the builder staged into the pending slot `n` (0-2; -1
for the first step at PLAY and for an edit of a step). `step` is the step the
build read. The event runs for every build of every track, also with no step stage
subscribed, and a change in place is a change in the record:

| `rec->` | |
|---|---|
| `kind`, `recorder` | always current: 0 nothing staged (for `recorder`, no recorder trig). Set to 0 and the step plays nothing, or starts no recording. `kind` is `0x1d` a trigger trig, `0x19` trigless, `0x3d` one-shot, 1 a lock trig |
| `locks` | the 32 lock bytes (`0xff` none): an audio track's page-1 knobs, a MIDI track's NOTE page first |
| `deltas` | audio tracks: each lock's difference to the next trig's, for a slide; null on a MIDI track |
| `length`, `span`, `time` | the length index, the trig's length and its time offset (micro-timing and swing) |
| `rec_time` | audio tracks: the recorder trig's time offset |

The other words are the last staged build's when `*kind` is 0 (`*rec_time` when
`*recorder` is 0): read them when `*kind` is not 0. The handler runs at interrupt
level, or in the UI task for an edit's build, which the tick's build of the same
track can interrupt; check `*kind` before an edit and keep it short. A handler
cannot give a build a record it did not stage.

```c
/* REC TRIG MUTE: T1-T4's recorder trigs are not staged */
void mute_built(int32_t track, int32_t bank, int32_t pattern, int32_t step, int32_t n,
                const struct sq_built *rec)
{
    if (track < 4 && rec->recorder)
        *rec->recorder = 0;
}
```

with `{"event": "ev_step_built", "fn": "mute_built", "order": 50}` in `subscribe`.
Three of octabam's modules hook the builders to do this: REC TRIG MUTE
(`0x4009d9a4`), the shop's MIDI SCENES v1.0 (`0x4009d1de`), and the builder
half of PLOCKS P2 (`0x4009d704`, `0x4009d8c6`); the mod's README says what
each needs of the event and what it still needs elsewhere.

### Trig events (Octatrack)

A trig that reaches the Octatrack's sound is handed to the track's machine
by the frame interrupt, once for every audio track that has one. The
`trig-events` mod (`mods/trig-events-ot`, a companion of core-ot) owns that
instruction and offers it as `ev_track_trig(track)`, the moment a trig
starts, where [seq-events](#step-fire-events-seq-events-digitone-mk1-digitakt-mk1-and-octatrack)
runs a step ahead, when the sequencer builds it. A mod that mutes a track's
trigs, keys a sidechain from them or counts them subscribes to it.

| event | prototype | |
|---|---|---|
| `ev_track_trig` | `int32_t f(int32_t track)` | `track` 0-7 (T1-T8) is about to have its trig started by its machine. Return nonzero to veto: the machine is not called, nothing after the handler sees the trig, and the interrupt goes on as for a machine that did nothing |

```json
"subscribe": [{"event": "ev_track_trig", "fn": "my_trig", "order": 50}],
"requires": ["core", "trig-events"]
```

```c
#include "octatrack/trig.h"

int32_t my_trig(int32_t track)
{
    return track == 2 && my_muted;      /* T3's trigs never start */
}
```

- It runs for a trigger trig and an audio track's one-shot trig; a trigless
  or lock trig sets no trig bit and never comes. The MIDI tracks do not.
- It is at interrupt level 5 inside the frame interrupt's loop over the
  tracks: a few dozen instructions, no firmware call, nothing that waits.
  Leave the EMAC (MACSR and the accumulators) as you found it, because the
  machine's function that follows counts on the mode the interrupt set.
- Handlers run in `order`, and the first to answer nonzero ends the walk:
  an observer that must see the trigs another handler vetoes takes a smaller
  `order`. A vetoed voice's trig is gone, a voice already sounding rings on
  under its own envelope; the sequencer and everything the interrupt does
  after the call are as for any trig.
- With no handler it costs four instructions at each trig; the site is one
  `jmp` over three instructions, the last pushes of the call's arguments
  (`0x4000d496`), and it overlaps octabam's MUTE MODES hook (`0x4000d498`), so
  the two cannot be built together: MUTE MODES, converted with `--bus`, is a
  handler. [mods/trig-events-ot](../mods/trig-events-ot/README.md) has the
  sites around it and what was checked.

From trig-events 0.2 the mod also tells of STOP's tail kill:

| event | prototype | |
|---|---|---|
| `ev_tail_kill` | `void f(uint8_t *record, unsigned track)` | STOP, STOP, STOP holds `track` (0-7), each frame, before stock tests its FX2 against its three reverbs and zeroes their tails. `record` is the track's 64-byte record its DSP instances read: the halfword at +56 (`OT_REC_FX2_ID`) is the FX2 id stock tests, the byte at +53 (`OT_REC_FX2_SLOT11`) is FX2 SETUP's slot 11, which stock zeroes for its reverbs |

Every handler runs, in `order`; none stops the kill. A handler for an effect
of its own zeroes that effect's bytes in the record the same way, after
checking +56. It is the same interrupt level and the same rules as above. The
event is the one of the same name in Modwerk's Octatrack base; octabam's BBD
detours its site (`0x40004d0c`) and, converted, is a handler.

## 3. Path B: a linkable mod

**3.1 Start from the template.** Copy `examples/hello-marker/` to a folder
of your own. It is a complete mod: a C handler on `ev_draw` that draws a
small square in the top-right corner of every screen. For the Digitakt II,
`examples/hello-marker-dt2/` builds the same source, and
`examples/perform-direct/` is a real mod in one key handler. For the
Digitone II, `examples/hello-marker-dn2/` builds the same source, and
`examples/hooks-check-dn2/` subscribes to its core's six UI events. For the
Analog Rytm MKII, `examples/hello-marker-ar2/` builds the same source for
1.73 and 1.74, and `examples/hooks-check-ar2/` subscribes to every event its
core has.

**3.2 Fill in `mod.json`.**

```json
{
 "id": "my-mod", "version": "1.0",
 "title": "My mod", "category": "Utilities", "author": "you",
 "license": "GPL-2.0-or-later",
 "description": "One or two sentences a user reads in the loader.",
 "device": "digitakt-mk1", "os": "1.53",
 "sources": ["my.c"],
 "subscribe": [{"event": "ev_draw", "fn": "my_draw", "order": 60}],
 "requires": ["core"],
 "resources": {"names": ["settings:MY ROW"]}
}
```

| field | |
|---|---|
| `id` | lowercase, unique; also the prefix of your global symbols |
| `license` | an SPDX identifier. The example uses `GPL-2.0-or-later`, the loader's own licence. Put the same `SPDX-License-Identifier` line at the top of each source |
| `sources` | `.c` and `.s` files, compiled/assembled with the device's flags |
| `subscribe` | `{"event", "fn", "order"}`: `fn` is one of your global functions |
| `sites` | patches to the stock image: `{"addr", "stock", "op", "target" or "new"}` (below); `"len"` and `"stock_sha256"` may stand in for `"stock"`, so the manifest holds no stock bytes |
| `collections`, `contribute` | tables you declare (`{"entry": 4}`, or just the entry size; a core may add `"spare"`, `"max"` and `"render"`, DRIVE.md, "The build descriptor"), and entries you add to others' ([FORMAT.md](FORMAT.md)) |
| `weak` | names you import that may be missing; they then read as zero |
| `dsp`, `subscribe_dsp` | DSP code, on a device whose OS runs some (below, "DSP code") |
| `dsp_load` | DSP code sent at run time on the Octatrack, by dspload-ot 0.2 (its README): `{"source", "entry", "name"}`; a TELOS mod from the card can have it |
| `resources`, `requires`, `conflicts` | rules 9 and 11 |
| `ports` | the same mod for other OS versions of the device: per OS, the keys that differ there (3.10) |

**3.3 Write the code.** Call firmware routines through function pointers at
their addresses, as `hello.c` does. There is no C library. Keep interrupt-level
handlers (`ev_render_*`) short and free of firmware calls that might block.

**3.4 Hook a site nobody owns (only if no event fits).** First ask whether
another mod could want the same site. If one could, build it in the core's
shape, so that it can become a core event:
[CORE-CONTRIBUTING.md](CORE-CONTRIBUTING.md). Then add a `sites` entry.
`stock` is the hex of the whole stock instruction(s) at `addr`; `op` says
what replaces them:

| op | new bytes |
|---|---|
| `jsr` / `jmp` | `jsr`/`jmp` to `target`, nop-padded to the stock length (6 bytes or more) |
| `keep2` | the stock opcode word, then `target`'s address (a `jsr.l`/`lea.l` you redirect) |
| `ptr` | `target`'s address (4 bytes of data, e.g. a vtable entry) |
| `bytes` | `new`, in hex; add `"kind": "code"` if they are instructions; `"relocs"`, as `[offset, "abs32", "sym:NAME", addend]`, put your own symbols' addresses in them |
| `dsp_jsr` | `jsr >target` over one two-word DSP instruction (6 bytes) in a DSP payload |

A site with a `target` may also give `"addend": N`: the address used is the
target's plus N bytes (N words for `dsp_jsr`).

The routine a `jsr` site calls must do the displaced instruction's work
and keep every register the surrounding code relies on.

**Code at a fixed address.** This is only possible where the device lists
free space inside its image (`image_free`: on the Octatrack, the zero runs
octabam measured):

```json
"fixed": [{"source": "page.s", "addr": "0x400d24e0", "symbol": "page"}]
```

This assembles `page.s` for that address.
- It must fit inside one of those runs, and it may only have `.text`.
- It becomes a site over the zeros there, and its labels become absolute
  symbols, so other code and sites can name them. A mod built this way
  loads in any elekloader that loads format 2.
- Use it when other code must find the code at a known address. Otherwise
  put code in `.run`.

**DSP code (the Octatrack).** The Octatrack's main OS uploads code to its
two DSP56300 cores at boot (payload A runs on core 0, B on core 1). A mod
can carry DSP code too. It is placed in P memory that another mod frees:
the profile lists those areas (`dsp_areas`), and the mod that frees one
claims its name, for example `dsp:harvest:SPATIALIZER` (payload A's 261
words at P:0xaa8, the SPATIALIZER effect's code). Without that mod, yours is
refused.

```json
 "dsp": [{"source": "inject.asm", "payload": "A"}],
 "subscribe_dsp": [{"event": "ev_dsp_rx", "fn": "inject", "order": 20}]
```

- The SDK assembles each source with octabam's `dsp_asm` (its
  `vendor/dsp56300` build). Point `ELEKLOADER_DSP_ASM` at it, or put it on
  the `PATH`. The syntax is dsp_asm's: one instruction a line, `;`
  comments, `label:`.
- Your labels become symbols of the mod, at DSP word addresses, so
  `subscribe_dsp`, sites and other mods can name them.
- The SDK assembles each source at two origins. A word that moves with the
  origin holds an address in your code, so it becomes a relocation, and the
  linker writes the address where the code lands. A short or packed address
  (one that is not a whole word) cannot be moved, and the build refuses it.
  Branches (`bra`, `bsr`, `bcc`) are relative and need nothing. dsp_asm
  assembles `jsr` only with a short address, which the linker cannot move:
  call a routine of your own with `bsr`. `jclr` and `do` take whole words.
- `subscribe_dsp` adds `jsr >fn` (plus `addend` words) to a DSP table, in
  `order`. A DSP table is declared as `{"entry": 6, "space": "dsp.A",
  "head": hex, "end": hex}` under `collections`: its words are the head,
  the entries, then the end (FORMAT.md, "DSP code").
- `dsp_jsr` hooks one two-word instruction of a payload: its `stock` is
  those 6 bytes (24-bit little-endian words, as the payload holds them).
  What it calls must do the displaced instruction's work.
- dsp_asm puts each label's address into the text wherever the label's
  name appears, so no label may be part of a longer word (`tone` beside
  `tone_end`). The SDK refuses that.
- Test DSP code under a DSP emulator before any hardware: octabam's
  `ot_emu --dsp` runs both cores. `examples/dsp-tone-ot` ran there: with
  `--dsp-peek "0:X:8100,576"`, input A holds its ramp in every RX block.

**3.5 Build it.**

```bash
python -m elekloader.sdk.build path/to/my-mod --stock Digitakt_OS1.53.syx
```

Expect `BUILT path/to/my-mod/out/my-mod-1.0.elemod` and a line with its
section sizes and imports. `BUILD FAILED: ...` names the problem.

**3.6 Check it, alone and with what it needs.**

```bash
python -m elekloader.lint my-mod-1.0.elemod
python -m elekloader.lint my-mod-1.0.elemod --stock Digitakt_OS1.53.syx --with core-2.1.elemod
```

Expect `OK: ... links as core ... > my-mod ...` and exit status 0.
Add `--with` for every mod users are likely to combine yours with, and
`--json` for machine-readable output.

**3.7 Build a firmware with it.**

```bash
python -m elekloader.patch --stock Digitakt_OS1.53.syx --mod core-2.1.elemod \
    --mod my-mod-1.0.elemod --out test.syx --version 2.0t
```

Expect `verified: ...` and `WROTE test.syx`. The file has passed every check
in [BUILDING.md](BUILDING.md#what-a-build-guarantees), "What a build guarantees".

**3.8 Test before you flash.** A build that verifies is a well-formed
file, not a proof that your code works. Run it in an emulator if one
exists for the device (the example was checked by cold-booting it in
digikit's emulator: every screen differs from stock only in the corner
square, and the audio is identical). On hardware, know the recovery path
first: for the Digitakt mk1, hold FUNC while powering on for the startup
menu, then send the stock `.syx`. For the Analog Rytm MKII, hold FUNC while
powering on for the STARTUP menu, press TRIG 4 (OS UPGRADE), and send the
stock `.syx` over 5-pin DIN MIDI (not USB).

**3.9 Ship the `.elemod`.** Users install it from the loader's window
(Install from file) or pass it to `elekloader.patch`. Bump `version` on
every change.

**3.10 Another OS version.** A mod is built for one release: its `.elemod`
names that stock file's hash, and the loader refuses it with any other
(`core 2.1 is made for Digitakt mk1 1.53; the stock file is Digitakt mk1
1.54`). When Elektron releases an OS, build your mod again for it. Every
address your mod names may have moved: its sites (re-read their stock
bytes), its `defsym`, and the firmware routines your C code calls. The rest
of `mod.json` stays as it is. Give the new OS's values under `ports`, and
the stock file you build with picks them:

```json
 "os": "1.53",
 "cflags": ["-DFILLRECT_AT=0x400c19a6"],
 "defsym": {"DRAWALL": "0x400ca382"},
 "sites": [{"addr": "0x401ab9b0", "stock": "00000400", "op": "bytes", "new": "00000500"}],
 "ports": {
  "1.54": {
   "cflags": ["-DFILLRECT_AT=0x400c1bce"],
   "defsym": {"DRAWALL": "0x400ca5aa"},
   "sites": [{"addr": "0x401abcb0", "stock": "00000400", "op": "bytes", "new": "00000500"}]
  }
 }
```

- A port's keys replace the top level's for its OS, whole: give every site
  and every `defsym`, not only the ones that moved. It may not change `id`,
  `version`, `device` or `os`.
- Built from a 1.54 stock file, the SDK writes `my-mod-1.0-os1.54.elemod`;
  from 1.53, `my-mod-1.0.elemod`, as before. Ship one file per OS, and lint
  each with that OS's core (`core-2.1-os1.54.elemod`).
- C code gets its addresses from `cflags` (`-D`), as
  [examples/hello-marker](../examples/hello-marker) does; assembly from
  `defsym`, as [mods/core](../mods/core) does.
- From Digitakt mk1 1.53 to 1.54, and Digitone mk1 1.43 to 1.44, only the
  main OS changed, and most of it only moved: by a few hundred bytes at
  most, and the RAM past the image by 0x1000. A window of the old code with
  its absolute addresses masked out usually finds a routine again in the
  new image. Check every match by its bytes, then run the build in an
  emulator (3.8).
- From Analog Rytm MKII 1.73 to 1.74, code was added in two places: from
  0x40057xxx the code sits 0x6c further on, from 0x40123exx 0x1cc, and the
  data after the code further still ([DEVICES.md](DEVICES.md), "1.74").
  Find each address again by its bytes all the same.

## 4. Path A: a whole build

If you already build a patched firmware in one piece, `mkmod` turns it into
a format-1 mod without changing your build:

```bash
python -m elekloader.mkmod --stock Digitakt_OS1.53.syx --build my-cfw.syx \
    --manifest my-cfw.patches.json [--elf my-cfw.elf] --meta meta.json --out my-cfw.elemod
```

- The manifest lists your patches: `{"patches": [{"addr": "0x...", "old":
  "hex", "new": "hex"}]}`, each `old` the whole stock instruction(s) or data
  word. Every byte your build changes must be covered.
- No manifest? `--diff` (in place of `--manifest` and `--elf`) works the
  sites out by comparing your build with stock. A run of changed bytes is
  a code site only when it covers whole instructions on both sides;
  anything else is a data site. This is the path for whole builds, for
  example an octabam build for the Octatrack:
  `python -m elekloader.mkmod --stock OCTATRACK_OS1.40C.syx --build built.syx --diff --meta meta.json --out my.elemod`.
- The build may append one blob at the stock main OS's end (0x4025CA40 on
  the Digitakt mk1 1.53, 0x4025DA40 on 1.54); the ELF's `__run_start`, `__bss_end`,
  `__fast_start` and `__fast_len` describe where it runs.
- `meta.json`: `id`, `title`, `category`, `description`, `license`, `names`,
  `regions`, `requires`, and `data_sites` for data patches that happen to
  decode as instructions.

Expect `reproduces the build's main OS`. A format-1 mod cannot be combined
with anything, so plan the move to Path B:

1. List every site your build patches. The shared ones (section 2's table)
   become event handlers; the rest stay sites of your mod.
2. Split your code by feature. What one feature needs from another becomes
   an export and an import, or a weak import if the other is optional.
3. Make each feature a mod folder with a `mod.json`, build and lint them,
   and check that the combined build behaves like your old one (the same
   audio and screens in an emulator is a good bar).

## 4b. Octabam modules (Octatrack)

sambanks/octabam declares each Octatrack module in
`modules/<name>/manifest.py`. `elekloader.sdk.octabam` reads those
manifests from a checkout, and turns each ColdFire-only module into a
linkable mod for the Octatrack's core (`mods/core-ot`):

```bash
git clone --recurse-submodules https://github.com/sambanks/octabam
python -m elekloader.sdk.octabam --octabam octabam --stock OCTATRACK_OS1.40C.syx \
    [--module recorder-hold ...] --out ~/octabam-mods
```

`--out` must be outside the elekloader checkout: the converted mods carry
octabam's sources, and they stay out of this repository. Each converted
module gets:
- a mod folder: `mod.json`, octabam's sources, generated glue, and octabam's
  licence;
- a built `octabam-<name>-<commit>.elemod`.

Every line of output is one of these:
- `CONVERTED`, with what was checked;
- `REFUSED`, with the reason;
- `FAILED`, when a build or a check failed.

It needs the m68k cross binutils.

The converted mods of the shop are from octabam's commit 363861e. octabam's
later manifests declare more than the converter serves yet: settings
(octabam's build, or BRAIN, its settings store on the unit, resolves
them), modules that need BRAIN, DRAM regions, fixed arena bytes, stock
bytes a module keeps (`Keep`), units in octabam's loader and a DSP build
step of a module's own (`dsp_source`). A module that uses any of these is
refused, with the reason. A submodule in a module's folder is another
repository (Zac Kyoti's modules check out all of theirs): its `.asm` files
are not the module's. So is a generated include
written for octabam's later `include(modules, remix)`, and a module that
links another's symbols (`CC_MODEDEF1`, `ARENA_BASE`) or requires one that
does not convert (STORE) fails its link: nothing half-converted is written.

`--sites FILE.json` converts nothing: it writes the stock code every module
of the checkout hooks, whether or not it converts, as the code sites its
conversion has (and the reason it is refused, if it is). That is the
upstream list for the community's to-do list
([Growing the core](CORE-CONTRIBUTING.md#what-is-left-to-do)):

```bash
python -m elekloader.sdk.octabam --octabam octabam --stock OCTATRACK_OS1.40C.syx \
    --sites web/upstream/octabam.json
```

Where code goes:
- **Floating code** goes in the core's RAM reserve. That includes the caves
  octabam floats in zero runs inside the OS image, so such a cave is the
  same code at another address.
- **Pinned code** (`cave_addr` set) stays where octabam pins it, as
  `fixed` code (section 3).

The converter's docstring has the table from each octabam construct to what
it becomes. Before it writes `CONVERTED`, it links each mod with the core
and checks:
- **Caves.** Each cave's bytes equal its source, linked by GNU ld at the
  same address, as octabam's build links it. They also equal the bytes the
  manifest ratifies (`pinned`, or `reference(addr)`).
- **Sites.** Every site holds what octabam would write there, for the final
  addresses: hooks, `emit()` pokes, detours, symbol refs, pokes, tables.
- **The whole mod.** Its RAM and fixed code equal GNU ld's link of the same
  object.
- **Units.** A unit that octabam assembles for another CPU encodes the same
  for the chip. A unit with a `reference` still links to its author's bytes.

**Bridges** (`Override`): a module that stands in for another module's hook
converts as one mod that carries both.
- The other module's detour at that site is left out.
- The includes are generated for the pair.
- The bridge conflicts with the other module alone.

**Remixes** (`--remix NAME`): an octabam remix converts as one mod. Use it
for USB AUDIO IN, which only converts this way:

```bash
python -m elekloader.sdk.octabam --octabam octabam --stock OCTATRACK_OS1.40C.syx \
    --remix usb-io-tracks-main-cue-ab --out ~/octabam-mods
```

- The mod carries the remix's own modules (not the stock effects it
  lists), converted as above, with the includes generated for all of them.
- A module whose DSP code is reached only by its hooks into stock DSP code
  (no FX menu entry, no knobs) converts here: USB AUDIO IN's RX inject.
- Everything else the remix writes in the OS image comes from octabam's own
  build of it. The converter runs `tools/build/build_bus.py` in the checkout
  (it needs the checkout's `dsp_asm` from `make setup`, and `m68k-elf` on the
  PATH; it rewrites the checkout's `out/mainos_bus.bin`), or takes that file
  from `--reference`. Each byte it changes outside this mod's sites and the
  core's becomes a data site. For the 12 `usb-io-*` remixes that is:
  - the RX inject in SPATIALIZER's DSP code on payload A, and its hook at
    `P:0x88`;
  - SPATIALIZER's dispatch on payload A pointed at the null stub;
  - the FX1 and FX2 choosers without SPATIALIZER, and their row tables.
  So these mods take SPATIALIZER off both FX menus, as the remixes do. With
  `--bus`, the DSP bus does that instead (below).
- **The check** links the mod with the core and requires the OS image to
  equal octabam's build in every byte. The only exceptions are the address
  operands of our placed code and the descriptor served from a copy. On top
  of that, each module gets the usual checks above.
- Like a bridge, a remix mod conflicts with each of its modules alone.

**On the hook bus** (`--bus`): the hooks the Octatrack core's bus serves
(core-ot 0.2) subscribe to its events instead of patching their sites.
- **Which hooks.** The converter's `BUS` table names them, each read from
  its module's own source:

  | module | its hook | the bus event |
  |---|---|---|
  | TUNER | frame_isr's tail (0x4000d99a) | `ev_frame` |
  | TUNER | the UI task's loop head (0x40056c72) | `ev_tick` |
  | CC FEEDBACK | the key-repeat task's loop (0x4005595c, 120 Hz) | `ev_tick`, two sweeps a tick, so its rate stays the same |
  | CC MAP | the CC entry of the MIDI dispatch (0x400d64a0) | `ev_midi`: it takes CC 62-73 and passes the rest on |
  | USB AUDIO OUT, every layout and every `usb-io-*` remix | the per-block producer (0x4000d9a0) | `ev_frame` |

  TUNER's TEMPO opener and the USB modules' other hooks are not bus events,
  so they stay sites, as without `--bus`.
- **What changes.** The hook's site is left stock. Generated glue
  (`glue/ob_<name>_bus.s`) subscribes to the event and keeps the C
  convention. It calls the hook's own code:
  - CC FEEDBACK's `cf_sweep` already keeps the C convention, and is called
    as it is;
  - TUNER's and USB's stubs take every register as free and end by jumping
    back to the firmware. Their one jump back is rewritten in the source to
    reach the glue;
  - CC MAP's cave passes a CC on through its `CC_NEXT`. The glue defines
    `CC_NEXT`, instead of the stock handler's address.
- **Versions.** Such a mod is versioned `<commit>-bus` and needs core-ot 0.2
  or newer. With core 0.1 the linker refuses it (*"adds to table ev_frame,
  which no given mod declares"*). Every other module converts exactly as
  without `--bus`.
- **The check also proves the bus hooks.** For each one:
  - its site is stock in the linked image, and its glue is in the event's
    table;
  - a stub entered past its replay of the displaced instruction starts with
    that instruction;
  - a rewritten source assembles to octabam's bytes but for its jumps back
    to the firmware, whose relocations name the glue;
  - CC MAP's cave equals octabam's link (and its ratified bytes) but for
    its `CC_NEXT` operand.

  In a remix, the hook's 6 bytes octabam's build writes are the only other
  bytes allowed to differ, and only while they are stock.
- **The DSP bus too.** USB AUDIO IN's RX inject hooks payload A's P:0x88,
  which the DSP bus serves (`mods/dspbus-ot`, `ev_dsp_rx`), and every
  `usb-io-*` remix gives up SPATIALIZER, as the bus does. So with `--bus`:
  - the remix's mod leaves the hook, the FX menus and SPATIALIZER's words to
    the bus. Its inject source is assembled into the mod (`"dsp"`, with
    octabam's dsp_asm: set `ELEKLOADER_DSP_ASM`), and subscribes to
    `ev_dsp_rx` past its replay of the displaced instruction
    (`"addend": 2`, the instruction's two words);
  - it requires the DSP bus (`"requires": ["core", "dspbus"]`);
  - the check links it with the bus (built from `mods/dspbus-ot`, or
    `--dspbus`). The image must equal octabam's build but for the hook's
    jump and the bus's table, so the inject is where octabam placed it and
    the menus are what its build writes. The inject must begin with the
    instruction its hook displaces.

  A remix that gives up another effect, or a DSP hook elsewhere, is refused
  with `--bus`.

**On the intercepts** (`--intercepts`): a detour at one of the intercepts'
sites (the converter's `INTERCEPTS`: mods/intercepts-ot's 20 events,
"Intercepts on the Octatrack" above) leaves its site stock and adds the
record `{0, the detour's label}` to the event's table instead. The stub
enters the label as the detour's own `jmp` or `jsr` did, so its code runs
unchanged; claims 0 intercepts every call.
- **Which detours.** The same kind and length as the event's site; any other
  detour there is refused with `--intercepts`. Today: SCALE QUANTIZER's 17 (the
  CHROMATIC keyboard, its octave key and drawer, the p-lock and knob
  stores, the settings, the project defaults, load, line and write) and the
  SYNTH MACHINE's two (MIDI note on and off). The quantizer's `qz_octnum`
  overlaps Modwerk's `ev_octave_number` site, which intercepts does not
  have, so it stays a site.
- **Versions.** Such a mod is versioned `<commit>-intercepts`
  (`-bus-intercepts` with both) and requires intercepts:
  `"requires": ["core", "intercepts"]`.
- **The check** links it with the intercepts (built from
  `mods/intercepts-ot`, or `--intercepts-mod`) and proves, for each: the site
  is the event's `jmp` or `jsr` to its stub, nop-padded as the detour was,
  and the event's table holds `{0, the label}`. Every other byte is checked
  as without `--intercepts`.

**As machines** (`--machines`): octabam's source machines (ANALOG BD,
OCTA303, CXOSC, BLACKPYRAMIDS-303) each patch the same places to add their
row to the machine chooser, so no two of them share a build. The machines
companion (`mods/machines-ot`, "Machines on the Octatrack" above) owns
those places for every machine. With `--machines`, a module that patches
them becomes a machine on the companion:

```bash
python -m elekloader.sdk.octabam --octabam octabam --stock OCTATRACK_OS1.40C.syx \
    --module octa303 --machines --out ~/octabam-mods
```

- **Which modules.** One that writes any of the machine row's places (the
  converter's `MACHINE_SEAMS`: ANALOG BD's measured seams, which OCTA303 and
  BLACKPYRAMIDS-303 reuse) and has an entry in `MACHINES`. Today that is
  OCTA303 (octabam b085c4d). A module that writes those places with no
  entry is refused with `--machines`; every other module converts exactly
  as without it.
- **What changes.** Its places of the row are left stock, for the
  companion's sites. In OCTA303's case, 15 detours and 6 pokes:
  - the Part validator;
  - the names, by row and by machine byte;
  - SRC SETUP's names, rows, opening row and two commits;
  - SETUP's edit and draw columns;
  - the chooser's row count, drawer, match, highlight, opening row, commit
    and cursor bound;
  - the UI loop where it published its page as row 5's.

  Instead, the mod adds a record (`struct ot_machine`) to `ot_machines`,
  generated in `glue/ob_<name>_machine.s` from what `MACHINES` reads in the
  module's own source:

  | field | OCTA303 |
  |---|---|
  | `sig`, `sig_lo`, `sig_hi` | "TB", 1, 1: the signature its tracks carry, as before |
  | `label` | `o3_title`, "OCTA-303" |
  | `flags` | `PROTECT` (what its validator wrap did) and `RENDER_FLEX` (its renderer also gets the FLEX tracks no machine owns: a TB303*-named sample plays the 303, as before) |
  | `page` | the page record `o3_mdesc` builds, a clone of the user's FLEX record |
  | `track_page`, `ui_tick` | `o3_mdesc`: the companion's 60 Hz tick builds the page, as its own tick did |
  | `defaults` | `o3_mdefs` |
  | `assign` | glue around `o3_sigwrite`, which signs and unsigns a track as before (the defaults, the battery copy, the live lane) |
  | `render` | `sy_render`, which octabam put in the renderer kind table's FLEX entry (`0x400d6438`); that entry is left stock |
- **Its source.** The one line that names the FLEX renderer it calls
  (`STOCK_RENDER`, `0x40004008`, now the companion's site) names
  `ot_stock_render`, so the renderer does not call itself. The names the
  record needs are appended to the source as `ob_<name>_*` aliases of its
  labels. Nothing else changes, and its code for the places it leaves stock
  stays in it, unreached.
- **The rest.** Its detours at the intercepts' sites go on the intercepts
  (OCTA303's CHROMATIC pitch, `ev_chromatic_pitch`). Its other sites stay
  its own: OCTA303's hook at the PLAYBACK page load (`0x40031ece`, for a
  TB303*-named sample) and its retrig (`0x4000c634`). SYNTH MACHINE has
  sites at both, so the two still do not combine.
- **Versions.** Such a mod is versioned `<commit>-machines` and requires
  `["core", "intercepts", "machines"]` (intercepts only when it has a
  detour there).
- **The check** links it with the core, the intercepts and the companion
  (built from `mods/machines-ot`, or `--machines-mod`) and proves:
  - each byte of its places of the row, and of the kind-table entry, is a
    byte of one of the companion's sites or stock, and none is a site of
    its own;
  - the record holds what `MACHINES` says, field by field, and the name it
    points at is the name;
  - its source assembles to octabam's bytes but for its calls to the
    renderer, which name `ot_stock_render`, and nothing in the linked mod
    calls the renderer's entry.
- **Checked in ot_emu**, with core-ot 0.3.1, the intercepts and the
  companion, alone and with CRUSH beside it:
  - the chooser lists OCTA-303 below PICKUP (and scrolls to it below CRUSH);
  - YES signs track 1 "TB" 1, a FLEX track, in the Part and its battery
    copy, with OCTA303's defaults;
  - the SRC page reads TUNE CUT RES ENV DEC ACC under "OCTA-303", and
    PLAYBACK SETUP reads WAVE GATE FINE SLID DRIV ACCV;
  - a trig plays through `sy_render` on every render call;
  - FLEX again unsigns the track.

What does not convert, and why:
- **DSP code.** Modules with DSP code or an FX menu entry are out of scope,
  but for hook-only DSP code in a remix (above).
- **Code pinned outside the device's free image areas.**
- **Formatter registrations.** They draw a DSP module's knob.
- **Runtimes.** This covers Octakit's runtime, arena reservations, and
  bridges over a runtime's writes (KITS RELOAD, SCENES KITS, SCENES P2 KITS).
- **Writes into the protected bootloader copy**, other than a poke wholly
  inside data the device marks `relocatable` (below). The 16 KB below
  `0x400e21e0` stay stock; octabam also places the bootstrap copy there
  (`~0x400de7dc`).
- **Writes into bytes the device keeps stock** (`keep`), and units pinned
  there. These are the 16 bytes at `0x400d24d0`, which the stock DELAY
  reads (octabam #771). A cave pinned there goes in `.run` instead (below).
- **Modules that serve DSP modules only.** These are MODE DEFAULTS, RIG
  HOSTS and TEMPO BUS (`SERVES_DSP` in the converter, with the reasons).
  Converted alone, they would be inert, or they would point parts at
  engines the image does not have.
- **Modules that need one of the above.**

Some differences from an octabam build, by design:
- **`include` units** get the text octabam would generate for the modules
  the mod carries.
  - If that text would change with another module that converts, the mod
    conflicts with that module.
  - If it would change only with modules that do not convert, the notes say
    so.
- **`defsyms`** keep the manifest's own value, even where octabam would
  link another module's symbol (CC MAP's `CC_MODEDEF1`).
- **Claims** (Part window, SRAM) become one named resource per 16-byte
  block. Overlapping claims share a name, so the linker refuses the pair,
  as octabam's ledger does for MIDI SCENES and SCENES P2.
- **A cave pinned on bytes the device keeps stock** goes in `.run`, as a
  floating cave would. SYNTH MACHINE before octabam's `PLACE` setting
  (363861e) pins its page cave at `0x400d24d0`; octabam's own fix, `PLACE`
  = DRAM, links the same `page.s` into its runtime.
  - Emit's pokes are taken at the pin. One that holds an address in the
    cave becomes a `jmp`/`jsr`/`ptr` site against it: SYNTH's resolver at
    `0x40031ece` jumps to the page in `.run`.
  - The check links the source at its pin, where it must equal the bytes
    the manifest ratifies. It then proves that the copy in `.run` differs
    from that only in pointers into itself, moved by the distance. A word
    that points into the cave at its pin and stays put is an address the
    source pins, and the check refuses it.
  - The bytes at the pin stay stock.
- **A `jmp` detour** whose six bytes end inside an instruction is
  nop-padded to that instruction's end.
- **A poke into relocatable data** (the device profile's `relocatable`) is
  served from a copy. The USB AUDIO OUT modules set the class of the USB
  device descriptor (`0x400e2004`, inside the protected bootloader copy).
  Converted, each carries a copy of the 18-byte descriptor in `.run` with
  that poke applied, and points the descriptor's one reference
  (`0x4001d82e`, the `pea` that GET_DESCRIPTOR sends from) at it.
  - The host reads the same bytes as from octabam's build.
  - The protected range stays stock. The check proves the copy, the
    reference and the untouched original.
- **The assembler.** octabam builds with the bare-metal `m68k-elf` binutils.
  Ubuntu's `m68k-linux-gnu-as` is for a Linux target: it leaves every
  reference to a global label to the linker (a shared library may preempt a
  global), where `m68k-elf-as` resolves it in a shorter PC-relative form.
  - With `m68k-linux-gnu`, such code assembles longer: the same code, but
    not the same bytes. A unit whose author pinned its bytes (USB MIDI)
    fails its check.
  - The converter uses `m68k-elf-` when it is on the PATH (or
    `ELEKLOADER_CROSS`), and says at the start which kind it has.
  - To build it: GNU binutils, `configure --target=m68k-elf`, then
    `make all-gas all-ld all-binutils`.

## 5. When the loader refuses: message → fix

| message contains | means | fix |
|---|---|---|
| `made for a firmware elekloader does not know` | the target or stock file is not a supported release | use the exact stock file; check its hash against `devices/` |
| `is made for <device> 1.53; the stock file is <device> 1.54` / `mod.json is for ... 1.53; the stock file is ... 1.54` | the mod is for another OS version | build it for that OS: a port (3.10) |
| `is inside 0x...-0x..., ...: protected on the <device>` | the site writes bytes the device protects (the Octatrack's bootloader copy) | move it; the device's profile (docs/DEVICES.md) gives the range and the reason |
| `writes into 0x...-0x..., which stays stock on the <device>: ...` | the site, or `fixed` code (SDK), writes bytes that look free but the OS reads: the Octatrack's 16 bytes at `0x400d24d0`, read by the stock DELAY | put the code in `.run`, or `fixed` past the range (`0x400d24e0` on); the message gives the reason |
| `0x...-0x... differs from stock, and no site, DSP section or table of the mods declares it` / `... is not stock in the linked image` | the linker built a main OS in which bytes changed that no mod declared, or that the device keeps stock: a bug in the linker, not in your mod | report it with the mods and the stock file's version; the build refuses rather than write the file |
| `the stock bytes are ..., not ...` (SDK) / `not the ones it expects` | the address is wrong, or the OS version differs | re-read the stock bytes at that address |
| `ends mid-instruction`, `sweeps land on the start`, `does not decode` | the site does not cover whole instructions | move or widen the site to instruction boundaries (disassemble the stock main OS) |
| `... overlap (0x...-0x...)` | another mod patches or claims those bytes | subscribe to an event instead, agree with that mod's author, or propose the site as a core event ([CORE-CONTRIBUTING.md](CORE-CONTRIBUTING.md)) |
| `X requires Y` / `core is not enabled` | a dependency is missing | add Y (with lint: `--with Y.elemod`) |
| `X needs core 3.0 or newer, and this build has core 2.1` | the mod's `resources.core` asks for a newer core | build with that core (the app and the web page take it when you tick the mod); an older loader says `imports fw_..., which no given mod exports` instead |
| `imports cm_ui_v31, which no given mod exports` | the page names `cm_ui_v31` (a knob that draws itself, `CM_DRAW`), and no mod given exports it: machine-pages before 1.1 does not | use machine-pages 1.1 or newer |
| `CM_KNOB: draw= needs flags=CM_DRAW` or `CM_KNOB: with CM_DRAW, +36 is draw` (assembly, `core3.inc`) | a knob's `draw=` without `flags=CM_DRAW`, or its `gfx=` with it | give the knob `flags=CM_DRAW` with `draw=`, or `draw=` in place of `gfx=`; the page's `CM_UI` needs `abi=cm_ui_v31` |
| `imports N, which no given mod exports` | a missing dependency, or a typo | add the mod that exports N, fix the name, or list N under `weak` |
| `adds to table T, which no given mod declares` | the table's owner is missing, or the event name is wrong | add core (or the owner); check the event name |
| `m subscribes to ev_x, which core does not map` | a std1 mod (`"events": "std1"`) names an event this core does not serve under std1 | use an event the core's `std` map has (its README), or drop `"events"` and use the core's own event |
| `m subscribes to std1 events, and core maps none` | this core has no `std` map | build with a core that serves std1, or use the core's own events |
| `T holds at most N entries on <device> <OS>; A and B add M` | the mods together add more to T than the OS uses (the device profile's `table_limits`; for `sdk_alpha_machines`, the SDK machines it lists) | build with fewer of those mods, or fewer machines in them |
| `both export S` | two mods define the same global | prefix your globals with your mod id; make internals `static` |
| `relocation type N` | a reference the linker cannot relocate (e.g. 8-bit) | use 32-bit addressing for your own symbols; build with the SDK's flags |
| `a 16-bit value out of range` | an `abs16` names an address or a number past 65535 | use 32 bits; `abs16` is for ids such as `__knobs + k` |
| `is a ... reference to __knobs+N; one takes abs32 or abs16 with an addend below its "knobs"` (or `__machines`, `"machine_knobs"`; `__pages`, `"pages"`; `__pool_<name>`, `"pool_ids"`) | the mod uses a knob, machine or page past the count it declares, or a PC-relative reference to it | raise the count in mod.json, or fix the index |
| `asks for knob ids ("knobs"), which the <device> does not give mods` | only a device with mod knob ids (the Analog Rytm MKII) has them | drop `"knobs"` |
| `asks for machine slots ("machine_knobs"), which the <device> does not give mods` / `asks for page ids ("pages"), ...` | only the Analog Rytm MKII gives them out | pick fixed slots or ids, or drop the field |
| `asks for a machine with N knobs, and no machine slot with that many is free` | every hidden slot with that many records is taken | ask for fewer knobs, or drop a machine mod |
| `asks for ids from the pool P ("pool_ids"), which no given mod declares` | the mod that declares the pool (a framework mod, such as smpl-machines) is not in the build | add that mod |
| `the mods ask for N ids from the pool P, which has M` / `asks for more ids from the pool P than it has free` | the mods together ask a pool for more ids than it has | build with fewer of those mods |
| `machine slot N is claimed by number, and the lockfile gives it to M's machine I` | a mod claims, by number, a slot the lockfile already gives a by-count machine; saved sounds name that slot | give the claim another slot |
| `section X is not one elekloader places` | code or data in a section the linker does not know | C: default sections; asm: `.section .run, "ax"`, `.fast` or `.bss` |
| `the mods need RAM to ...` / `.fast code needs SRAM to ...` | over budget | shrink tables and buffers; keep `.fast` for the hottest code only |
| `has .fast code, which needs ...` | `.fast` is copied in by FAST AUDIO | require `fast-audio`, or use `.run` |
| `PC-relative, inside ... copied block` | a site in FAST AUDIO's block branches relatively | use an absolute `jmp`/`jsr` |
| `both claim N` | two mods use the same named resource | pick another SysEx id, row name or path |
| `is a whole build: it cannot be combined` | a format-1 mod was mixed with format-2 mods | use one or the other; see section 4 |
| `has DSP code for payload A, which needs a mod that frees DSP memory there` | nothing frees P memory for DSP code | add the mod that claims the name the message gives |
| `the DSP code for payload A needs P words to ...` | the DSP code and tables do not fit in the freed words | shrink your DSP code |
| `holds an address the linker cannot place` (SDK) | a label used as a short or packed operand | use a form that takes the address as a whole word (`>`); branches are relative |
| `is a DSP reference to a ColdFire address` (or the reverse) | a `dsp24` relocation names a ColdFire symbol, or a ColdFire one a DSP label | name the right symbol; DSP labels are word addresses on the DSP |
| `dsp_asm is not installed` | the SDK needs octabam's DSP assembler | build octabam's `vendor/dsp56300` and set `ELEKLOADER_DSP_ASM` |
| `the label N is part of a longer word here` (SDK) | dsp_asm would put N's address inside that word | rename the label |
| `unqualified SHARC data site` | a companion's data site differs from the profile's exact stock hash, length or replacement, uses code or has relocations | rebuild the unmodified [dspbusy-dn2 companion](../mods/dspbusy-dn2/README.md) with a matching loader |
| `SHARC data site requires a SHARC mod` | the idle hook would jump into absent DSP code | add a SHARC mod or omit dspbusy-dn2 |
| `SHARC ABI does not match the device profile` | the artifact names neither the master-output contract nor `dn2-kernel-v1` | build for the matching [SHARC contract](FORMAT.md#digitone-ii-sharc-mod); changing only the ABI string does not relocate code |
| `its T entry N needs a SHARC K kernel with that id` | a synth or filter registration whose mod carries no kernel with its ID | package the kernel with `machine_artifact` and the same ID, as the [track-synth](MACHINES-DN2-VOICE.md) or [filter](MACHINES-DN2-FILTER.md) contract describes |
| `its SHARC K kernel N has no registration with that id in its mod` | a kernel whose mod registers no machine with its ID | register the machine in the mod that carries its kernel, with the same ID |
| `A and B both have a DN2 T kernel with id N` | two kernels of one kind's table share an ID (synths and SDK machines share one) | give each machine its own ID |
| `DN2 machine kernels need one dispatcher (machines-dn2); this build has ...` | the build has a kernel and no machines-dn2, or two dispatchers | build with one machines-dn2 |
| `DN2 machine kernels do not combine with M` | the build has a kernel and a master-output SHARC mod | use machines or one master-output mod |
| `DN2 kernels need N bytes; the machine pool has M` | the kernels, their data and state do not fit the 128 KiB pool | build with fewer machines, or smaller code, data or state |
| `DN2 filter G needs a label of 1..5 printable ASCII characters and a default of 0..127` | a filter descriptor's `g` has an empty, too long or non-printable label, or a default above 127 | give G a label of one to five printable ASCII characters and a default of 0..127, or leave `g` out ([filter contract](MACHINES-DN2-FILTER.md)) |
| `SHARC payload has a gap or overlap in its owner` | the segments and zero ranges do not cover the mod's owner exactly once | add a `zero` range for the bytes you do not use; fix overlapping offsets |
| `SHARC mod code needs its profiled NOP read-ahead guard` | a code segment does not end in 64 bytes of NOPs (`0100` repeated) | pad the end of each code segment |
| `SHARC entry is in the instruction read-ahead guard` / `SHARC entry is not in owned code` | a callback offset is in the guard, outside the code, or odd | link the callbacks inside a code segment, before its guard |
| `active SHARC mod requires a qualified matching core bridge` / `has unqualified active SHARC core bytes or entry` | the core is older than core-dn2 0.2, or its bridge is not the one the profile pins | build with core-dn2 0.2 or newer, its bridge unchanged; set `"resources": {"core": "0.2"}` |
| `active SHARC stack exceeds the profile limit` | the mod declares more than 428 bytes of stack (the bridge's 116 and yours may not pass 544) | use less stack, and declare what you use |
| `a build takes one SHARC mod; this one has ...` | the build has two master-output SHARC mods | use one |
| `a jsr/jmp at 0x... goes to the odd address 0x...` | a site or `.run` code jumps to an odd address in the mods' RAM: the ColdFire stops with an address error there (an emulator may run on) | align the code: `.balign 2` at the start of each `.run` section |
| `this device takes no raw SHARC payload` | a mod with `sharc_raw` is built for a device or OS without a raw profile | build it for the Digitakt II 1.17 |
| `sharc_raw load 0x... is unaligned or outside the owned L2` / `sharc_raw patch 0x... is outside the profile patch range` | a load or patch outside the profile's ranges ([FORMAT.md](FORMAT.md#digitakt-ii-raw-sharc-payload)) | place loads in the owned L2, 4-byte aligned; patch whole stock instructions in the L1 range |
| `two raw SHARC patches overlap at 0x...` | two mods patch the same stock DSP instruction | build with one of them, or give the hook to a table both add rows to |
| `the SHARC symbol S is defined by A and B` / `the SHARC symbol S is defined by no mod in the build` | two DSP objects export S, or a relocation names a symbol nobody exports | prefix DSP globals with the mod id; add the mod that exports S |
| `A adds to the SHARC table T, which no mod declares` / `both give row N of the SHARC table T` | a row for a missing table, or two mods claiming one indexed row | add the mod that declares T (the core); give each machine its own row |
| `the raw SHARC objects and tables need L2 to 0x..., past 0x...` | the DSP objects and tables do not fit the owned L2 | build with fewer DSP mods, or smaller code |

## 6. Definition of done

- [ ] `python -m elekloader.sdk.build <dir> --stock <stock.syx>` prints `BUILT`.
- [ ] `python -m elekloader.lint <mod> --stock <stock.syx> --with <core> [--with <others>]`
      exits 0, with every mod users are likely to combine yours with.
- [ ] `python -m elekloader.patch ... --out test.syx --version XXXX` prints `WROTE`.
- [ ] `mod.json` has `description`, `category`, `license`, `requires`, and every named
      resource you use under `resources.names`.
- [ ] Your sources hold no copied firmware code, and no firmware file is
      committed anywhere.
- [ ] The build ran in an emulator or on a device you can recover.
