# core (Digitone II)

The boot copier and the hook bus for Digitone II OS 1.12. Every set of
linkable (format 2) mods for the Digitone II needs it. On its own it changes
nothing the unit does.

It builds the shared [../core/core.s](../core/core.s) and
[settings.s](../core/settings.s) with the Digitone II's addresses
(`mod.json`), and the Digitakt II's
[../core-dt2/personalize.s](../core-dt2/personalize.s) unchanged: the
PERSONALIZE builder ends the same way. There is no `fast.s` (SRAM is not
qualified, so there is no `.fast` area) and no `render.s` (the audio renders
on the DSP).

Core **0.2** adds the bridge for SHARC mods and keeps 0.1's control-side
sites, tables and exports. A SHARC mod sets `resources.core: "0.2"`; mods
made for 0.1 can keep asking for 0.1. The [machines-dn2](../machines-dn2)
companion adds selectable synths and filters on top of it
([MACHINES-DN2.md](../../docs/MACHINES-DN2.md)).

Core **0.3** adds the DSP peek (`peek.c` on the ColdFire, `peek.s` on the
DSP; [SHARC-DN2.md](../../docs/SHARC-DN2.md#the-dsp-peek)): one more site,
the frame sender's call of the SPI driver, and nothing else changes on the
control side. A mod that calls the peek sets `resources.core: "0.3"`.
The optional [dspbusy-dn2 companion](../dspbusy-dn2/README.md) enables the
busy measure in builds with a SHARC mod; without it the record stays zero
and the peek still works.

Core **0.4** adds `ev_midi_cc` ([midi.s](midi.s)): each MIDI CC the unit
receives, `f(track, cc, value, flags)`, before the stock applies it, as
core-dn1's; a handler that returns nonzero takes it. The site is the CC
router's flags load and CC 95 check, 0x4003f106 (the router is
0x4003f0ec). It also adds `core_dsp_post(word)`: up to five numbered
25-bit words a frame for DSP code, in the frame's tail after the peek's
request ([SHARC-DN2.md](../../docs/SHARC-DN2.md#the-dsp-peek)).
machines-dn2 posts each CC to its dispatcher with it. A mod that uses
either sets `resources.core: "0.4"`.

`bridge.sharc.json` is the bridge, already compiled and linked from
`sharc-bridge.s`, with the slot and pitch reader the
[sine example](../../examples/sharc-sine/README.md) relies on. The linker
adds it, and replaces the six-byte stock instruction that runs it, only for
a SHARC mod with callbacks that passes the
[checks](../../docs/FORMAT.md#digitone-ii-sharc-mod). The device profile pins
the bridge's bytes; a mod's code and callback offsets may change. With core
alone, or with an inert SHARC mod, the DSP's audio stays stock. Building
this core needs only the ColdFire tools, no SHARC compiler.

- **At boot** (the OS entry's call at 0x40000538, which called 0x400019b0,
  the Digitakt II's: it sets the VBR to 0x40000000 and returns), `boot`
  copies the RAM image the linker built to the device's DDR area
  (0x47F00000), zeroes `.bss`, and goes on to the call it replaced, before
  the OS copies its data to SRAM and clears its `.bss`. It does not start
  DTIM0 (`NO_DTIM0`): as on the Digitakt II, the OS reads its counter at ten
  sites (0xfc07000c) and never writes its mode register, so stock reads it
  as stopped, and this core keeps that.
- **The sites** become the Digitakt II's events, with the same prototypes
  ([docs/ADAPTING.md](../../docs/ADAPTING.md), "The hook bus"):

  | site | was | event |
  |---|---|---|
  | 0x4002e464 | `jsr 0x4011d5d4`: returns the view controller's byte +0x20 | `ev_tick` |
  | 0x4002e4ca | `jsr 0x4011d60a`: `drawAll(ctrl, bmp)`, the 128x64 frame | `ev_draw` |
  | 0x4002f20c | `jsr 0x4002c5c8`: `Brain::key(brain, event)` | `ev_key` |
  | 0x4002f256 | `jsr 0x4002c55c`: `Brain::enc(brain, event)` | `ev_enc` |
  | 0x4009ff88 | `movea.l (a2),a0; pea 2.w`, the SETTINGS builder 0x4009fbe0 going on at 0x4009ff8e | `ev_settings` |
  | 0x400987a2 | `movem.l $18(a7),d2-d6/a2-a6`, the end of the PERSONALIZE builder 0x40097eac, after NOTE EDIT MENU | `ev_personalize` |

  `core_additem(menu, row)` adds a row with the firmware's routines:
  `operator new` 0x40120544, `MenuItem`'s constructor 0x401173b8,
  `Menu::addItem` 0x40116bee and the `std::function` manager 0x4018de3e
  (for `PFSs15FileStorageInfoE`, as on the Digitakt II). A row's label
  callback builds a `std::string` with 0x401ceab8, as the firmware's own
  labels do (0x4002b294). In SETTINGS the row comes after SYSTEM; in
  PERSONALIZE after NOTE EDIT MENU.

Each address was found by the Digitakt II 1.17's code, with the addresses
masked, then checked in the Digitone II's own, with what the shared
sources assume about it:
- the UI loop around the tick, draw, key and encoder sites is the
  Digitakt II's instruction for instruction. The tick routine is
  `move.l 4(sp),a0; move.b $20(a0),d0; rts`, what `core_tick` does after
  its handlers. The draw site pushes the frame's Bitmap and then the view
  controller; the key and encoder sites push the event and then the brain.
  Each routine is its site's only caller. `Brain::key` hands the event to
  the listeners at brain +0x94..+0x98, as on the Digitakt II.
- the SETTINGS builder keeps the menu in a2 and its site is the two
  instructions `core_settings` replays.
- the PERSONALIZE builder makes its last row exactly as `core_additem`
  does: `new(0x54)`, the constructor with (item, label, select, draw,
  change, -1, 8), each callback a 16-byte `std::function` (manager at +8,
  invoker at +12), then `Menu::addItem(menu, item)` with the menu in a4;
  it ends with the `movem`, `lea $80(a7),a7` and `rts` that `personalize.s`
  replays. Its frame is the Digitakt II's (0x80 bytes).
- `KeyEvent` (built by 0x40116278 from the UI queue's message): +12 the key
  code and +16 the action, as on the other devices (docs/ADAPTING.md);
  read back in the emulator: a tap of TRIG 1 gives code 25, a release 0x10.

`tests/test_digitone2.py` checks each of these against the stock file.

Build it with the SDK (it needs m68k binutils; with Homebrew's
`m68k-elf-binutils`, set `ELEKLOADER_CROSS=m68k-elf-`):

```bash
python -m elekloader.sdk.build mods/core-dn2 --stock Digitone_II_OS1.12.syx      # out/core-0.5.elemod
python -m elekloader.lint mods/core-dn2/out/core-0.5.elemod --stock Digitone_II_OS1.12.syx
```

## Input bridge and SysEx observers

DigiHealth's DN2 port uses these shared facilities; it owns no stock code
sites. The six UI events and their existing implementations remain intact.

- `input.c` merges physical and synthetic key masks and refuses physical
  overlap or a full UI queue. `core_keys_set` and `core_keys_clear` run only
  on the UI task. The stock driver at `0x4011fc8c` retains its 68-byte frame;
  the bridge replays its complete eight-byte prologue and continues at
  `0x4011fc94`. Its state bytes are at `0x445a2e30`.
- The queue object is `0x4059e214`: the UI receives it at `0x4002f178`, and
  initialization passes it to `0x4011fa7c`. `0x4029f0d0` is the panel's
  pointer cell, not the queue object. Queue checks reserve room below the
  stock key/encoder record-pool limits.
- `core_encoder_turn(1..9, -30..30)` (nonzero detents) calls the stock panel
  decoder `0x4011ff0c`. The stock periodic callback queues the accumulated
  encoder event through the same core/stock UI path as physical input.
- `core_millis()` uses the existing panel callback, registered at
  `0x401200c4` with mask 1. PIT2's stock setup has prescaler 6 and modulus
  17187: approximately 120 Hz at the derived 132 MHz bus clock. The bridge
  adds 25 ms per three callbacks (8/9 ms resolution), separately from the
  stock counter that wraps at 4096. It starts no timer. On the physical
  DS03 build, three one-second comparisons with the host clock differed
  by at most 0.3%. A stalled scheduler can delay input cleanup.
- `ev_sysex`: `void f(const unsigned char *message, unsigned length,
  unsigned source)`, on the MIDI task before stock routing. It preserves
  the router ABI at `0x4012197a` and always continues stock routing. Handlers
  validate their own header, exact lengths and source; 2/4 are USB and 8/16
  DIN. `fw_sysex_send` exports the stock sender `0x401236d2`.

The C declarations are in `elekloader/sdk/include/digitone-mk2/core.h`.
No arbitrary memory-write or function-call command is added.

## What a loader on the unit needs (TELOS)

For a mod that links more mods on the unit, such as
[TELOS](https://github.com/elekloader/telos), core builds core-dt2's
[system.s](../core-dt2/system.s) and [fw.s](../core-dt2/fw.s) with OS
1.12's addresses, and its own [tasks.s](tasks.s). Each routine is the
Digitakt II's twin, the code the same with the addresses masked; their code
goes after core's C code, so 0.4's code keeps its place.

| site | was | event |
|---|---|---|
| 0x400cf0f2 | `move.l d0,0x4243989c`: the init task stores the card bring-up's status | `ev_card_ready(status)` |
| 0x40040190 | the entry of the project slot write (project, slot, progress) -> ok | `ev_project_slot_write(project, slot, progress)` before, `ev_project_saved(project, slot, ok)` after |
| 0x40042e6e | the entry of the project load (project, slot, progress) -> ok | `ev_project_loaded(slot, err)` after |
| 0x4011ee16 | `jsr 0x40001986`: the OS installs its crash printer as the exception hook | `ev_crash(frame)`, then the printer |

- There is no file system and no `ev_fs_ready`: `fw_card_read` and
  `fw_card_write` (0x4012c87a, 0x4012ca60: sector, bytes, buffer) reach
  the card's sectors from `ev_card_ready` on. Stock writes no sector from
  0x458000 up (ElekLabs digikit's finding 59), and ElekLabs digikit keeps
  its own store from 0x800000.
- The project events run in a background worker task; slot 128 is the
  working copy, saved at boot and after each load. `core_restart` is the
  firmware's restart (0x40005608, as on the Digitakt II); `core_restart_now`
  does it at once, for `ev_crash`.
- `core_tasks` lists the OS's fourteen static tasks, saved SP at TCB+72;
  the init task (0x400cedfc), which runs `ev_card_ready`, is row 1.
- The exports `fw_fillrect` (0x40114b22), `fw_textf` (0x4011573c, flags as
  its fifth argument), `fw_font5` (0x44508ef8), `fw_blit` (0x40115adc),
  `fw_op_new` and `fw_invalidate` (0x4011ca9a). No `core_stock_info`.

Checked in the emulator of [ElekLabs/digikit](https://github.com/ElekLabs/digikit)
(`digi-emud`, ColdFire only, OS 1.12 on a card image) with TELOS: mods
written to the store over USB SysEx linked at the next boot (one with a
code site, which ran), the page and APPLY & RESTART worked, a mod that
crashed the UI task was skipped on the next boot, and a project saved with
a mod asked for it when loaded after the mod was switched off. Not yet run
on a unit.

## The firmware's moments and std1 (0.6)

Core builds core-dt2's [events.s](../core-dt2/events.s),
[leds.s](../core-dt2/leds.s), [std.c](../core-dt2/std.c) and
[stdui.s](../core-dt2/stdui.s) with OS 1.12's addresses (`std.c` with
`-DCORE_DN2`, for `digitone-mk2/*.h`): twenty-one more sites, each the
Digitone II's twin of the Digitone mk1's (core-dn1 5.0's) site, read whole
in the 1.12 image (bytes, no branch inside, the mk1's arguments). It all
sits in `.sdata.*`, so 0.5's code, data, `.bss` and symbols keep their
places. core-dt2's README, "The firmware's moments (1.3)", describes each
routine; the Digitone II's sites:

| site | was | event |
|---|---|---|
| 0x400cf24e | `jsr 0x4002e8d0`: the init task starts the UI task, then spins | `ev_boot_ui()`, `ev_idle()` |
| 0x400042e0, 0x40004336 | the USB stack marks the device configured (`move.l d0,0x4058f220`) or dropped | `ev_usb(configured)` |
| 0x400d99de | the sequencer tick interrupt's entry (`lea -144(sp)`) | `ev_seq_tick()` |
| 0x40120aec, 0x40120b56 | the MIDI task's status handler call, DIN and USB | `ev_midi_in(msg, len, source)`, may take |
| 0x401212a2 | `tst.l 0x42432b2d` in the program change handler 0x40121296 | `ev_midi_pc(channel, program, flags)`, may take |
| 0x40123484 | the entry of the port switch | `ev_midi_out(len, buf, port)`, may take |
| 0x4011d9fe, 0x4011e3f4, 0x4011dce0 | the view stack's push, replace and pop | `ev_view(op, container, a, b)` |
| 0x40049746 | the global mute's setter (the routine after it, 0x400498ee, is the solo's) | `ev_mute(this, track, muted)` |
| 0x40037b74 | the parameter setter, a virtual (vtable word 0x401dbc88) | `ev_param_set(page, id, value, track, rec, notify)` |
| 0x400f6c4c | `jsr 0x40134770`: the load of slot -1 copies the empty project over the working one | `ev_project_new(project)` |
| 0x4002c87a | `jsr (pc) 0x4002c3c6; move.l d2,-(sp)`: the LED frame clears the LEDs | `ev_key_leds(mgr)`, as core-dt2's |
| 0x40026a3c | `move.l d3,(a3,d0.l*4); move.l -104(fp),d0`: the note-on loop stores voice d2's track | `ev_voice_on(voice, track)`, interrupt |
| 0x4002b06e | the entry of the voice free (`lea -16(sp)`, `moveq` 15 into d1) | `ev_voice_free(voice)`, interrupt |
| 0x40067794 | `move.l d3,-(sp); move.l a2,-(sp); movea.l 236(a0),a0` in the pages' knob handler 0x40067470 (take: its tail 0x400676ba) | `ev_param_turn(view, id, delta, knob)`, may take (later in 0.6) |
| 0x40043b92, 0x400466ee, 0x400464a0 | the entries of the pattern copy, paste and clear workers | `ev_pattern_clip(op)` (later in 0.6) |

`ev_midi_cc` is 0.4's. The setter is the Digitakt II's (last slot 100, no
paired ids). The `std` map is core-dt2 1.3's (its README, "Standard events
(1.3)"), and `ev_voice_end` too, on `ev_voice_free`: 26 of std1's 29 events
(20 of the 21 shared); core-dt2's stdui.s lists the places its
thunks read, with the Digitone II's. Where the Digitone II differs: keys 50..54 are VOICE,
ARP, PLUS, STACK and MINUS (the Digitakt II's 50 is SAMPLING), LEDs 50..53
ARP, PLUS, STACK and MINUS, and its voices are allocated (sixteen, any
track) where the Digitakt II's track is its voice. The LED frame's site is
from our LED map (the mk1's twin); the MIDI receive call (0x40120b56), the
send (0x40123484) and the view push (0x4011d9fe) are also anchors in
digikit's `ports/dn2-1.12.toml` (lead: digikit ports/dn2-1.12.toml).
digikit by Em D - https://github.com/ElekLabs/digikit - was a source of
leads; every address was read and confirmed in the stock image.

Its `.run` is 7848 bytes (4960 of them these), its `.bss` 4488.

In digikit's emulator (ColdFire only), with
[examples/std-check-mk2](../../examples/std-check-mk2), `ev_boot_ui`,
`ev_tick`, `ev_draw` (the test pattern where std1 puts it), `ev_key_leds`,
`ev_settings`, `ev_view`, `ev_key`, `ev_enc`, `ev_midi_in`, `ev_midi_cc`,
`ev_midi_pc`, `ev_midi_out`, `ev_mute` and `ev_project` fired as std1 says;
later in 0.6, `ev_mode`, `ev_pattern` and `ev_clip` as on the Digitakt
II; `ev_param_turn` and `ev_param_set` were not exercised (no knob edit
there).
The sequencer's and the block interrupts do not run there, so
`ev_seq_tick`, `ev_voice_on` and `ev_voice_free` were not reached, and
`ev_usb` needs a USB host. Not run on a unit.

## Validation and limits

Core 0.5 is experimental. `tests/test_digitone2.py` checks the stock sites,
stack/queue contracts, clock setup and exact patch boundaries.
`tests/test_dn2_input.py` checks ownership and input/queue bounds without
firmware. Digikit's ColdFire emulator checks stock-identical core-only
screens, the marker, all six UI events, reopened menu callbacks, subscriber
order and key consumption. It does not emulate DSP audio.

On a physical unit, the DS03 showcase (core + DigiHealth + hooks-check)
passed the six UI events, encoder delivery, reopened menu callbacks,
subscriber ordering and consumed/pass-through TEMPO. The DH03 build
(core + DigiHealth) passed clean-screen, normal TEMPO, encoder, bounded
hold-expiry and SYSTEM INFO checks. Both installed builds matched their
exact immutable runtime bytes through read-only diagnostics. These are
functional checks; longer project/audio qualification remains pending.
The [device guide](../../docs/DEVICES.md#the-digitone-ii-112) records the
candidate identities, measured 2 MiB USB update cap and separate emulator
and physical evidence.

DigiHealth is available on the [DN2 fork branch](https://github.com/simonjohansson/digihealth/tree/codex/dn2-remote-control).
The hooks-check showcase draws five bars over the top of every screen;
these deliberately erase parts of the stock interface. They are diagnostic
drawing, not a display-tearing symptom. Omit hooks-check for normal use.
