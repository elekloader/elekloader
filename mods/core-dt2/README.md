# core (Digitakt II)

The boot copier and the hook bus for Digitakt II OS 1.17. Every set of
linkable (format 2) mods for the Digitakt II needs it. On its own it changes
nothing the unit does.

It builds the shared [../core/core.s](../core/core.s),
[settings.s](../core/settings.s) and [fast.s](../core/fast.s) with the
Digitakt II's addresses (`mod.json`), and its own
[personalize.s](personalize.s). The render hooks (`render.s`) are not
in it: the Digitakt II renders its audio on the DSP.

- **At boot** (the OS entry's call at 0x40000538, which called 0x400019b0,
  as on the mk1), `boot` copies the RAM image the linker built to the
  device's DDR area (0x47F00000), zeroes `.bss`, and goes on to the call it
  replaced. Unlike the mk1's core it does not start the DTIM0 counter
  (`NO_DTIM0`): the OS reads it at ten sites (0xfc07000c) and nothing on the
  unit starts it, so stock reads it as stopped, and this core keeps that.
  A mod that wants a time base cannot use DTIM0 here.
- **The shared sites** become the events `ev_tick`, `ev_draw`, `ev_key`,
  `ev_enc`, `ev_settings` and, the Digitakt II's own, `ev_personalize`, with the same prototypes as on the mk1
  ([docs/ADAPTING.md](../../docs/ADAPTING.md), "The hook bus"):

  | site | was | event |
  |---|---|---|
  | 0x40032ad4 | `jsr 0x4011bc60`: returns the view controller's byte +0x20 | `ev_tick` |
  | 0x40032b3a | `jsr 0x4011bc96`: `drawAll(ctrl, bmp)`, the 128x64 frame | `ev_draw` |
  | 0x40033d94 | `jsr 0x40030bd0`: `Brain::key(brain, event)` | `ev_key` |
  | 0x40033dde | `jsr 0x40030b64`: `Brain::enc(brain, event)` | `ev_enc` |
  | 0x400a5eac | `movea.l (a2),a0; pea 2.w`, the SETTINGS builder 0x400a5b04 going on at 0x400a5eb2 | `ev_settings` |
  | 0x4009e2a2 | `movem.l $18(a7),d2-d6/a2-a6`, the end of the PERSONALIZE builder 0x4009daec, after TRK SELECT | `ev_personalize` |

  `core_additem(menu, row)` adds a SETTINGS row, after SYSTEM, with the
  firmware's routines: `operator new` 0x4011ebd0, `MenuItem`'s constructor
  0x40115a44, `Menu::addItem` 0x4011527a and the `std::function` manager
  0x4019d8a8 (for `PFSs15FileStorageInfoE`, as on the mk1). A row's label
  callback builds a `std::string` with 0x401e7e7a. PERSONALIZE's rows are
  the same generic `MenuItem`, so `core_additem` adds them there too, from
  `ev_personalize`; such a row redraws with `View::invalidate(menu + 0x38)`
  (0x4011b126), and draws a checkbox as the firmware's do: `blit` 0x40114168
  of one of the two Bitmaps (0x1c bytes each, empty then ticked) at
  `*(char **)0x44f34554`.
- **`.fast` code** (`fast.s`): core declares the copy table `core_fast`,
  and its `ev_tick` handler copies every mod's `.fast` section into the SRAM
  tail (0x8000F100-0x80010000) on the first tick, once: the OS zeroes SRAM
  after the boot copier runs.

It also builds `fw.s`, `frame.s`, `leds.s`, `store.s`,
`store.c`, `rows.s` and `rows.c`: the events `ev_frame_params` and
`ev_key_leds`, the mods' project and kit data (`core_projdata`,
`core_kitdata`) and value rows (`core_addvalue`). What mods use is in
[docs/ADAPTING.md](../../docs/ADAPTING.md), "Project data, kit data and
value rows (core-dt2 1.1, Digitakt II)", and
[digitakt-mk2/core.h](../../elekloader/sdk/include/digitakt-mk2/core.h).
Its sites, each a whole instruction the shim runs too:

| site | was | for |
|---|---|---|
| 0x4002e90c | `jsr 0x400d9508`: the frame interrupt's per-track modulators, after it rebuilt the values from the smoother (block 0x80005b50, 71 values a track from +0x22) | `ev_frame_params` |
| 0x400311a2 | `jsr (pc) 0x4003098e; move.l d2,-(sp)`: the LED frame (0x4003117c) clears every LED, then pushes the views' argument | `ev_key_leds` |
| 0x400dbee4 | `move.l #0xbacef00c,d1` in the kit serializer (0x400dbdca), before it writes the record's end mark: a2 the record, a3 the kit | kit save |
| 0x400db8be | the same instruction in the kit loader (0x400db898), after its version check: a2 the kit, a3 the record | kit load |
| 0x400df932 | `move.l #0xbeefbace,(a3)`, the file's mark, in the project save (0x400df66c) | project save |
| 0x400df99c | `move.l #0xbeefbace,d0`, the load's (0x400df95a) check of that mark | project load |
| 0x40136388 | `memcpy`'s first 12 bytes, the loads of its three arguments, by jmp: a copy of a kit's size (0x5574) also calls `core_kit_copied` | kit copies |

Each site and routine was found by the mk1's code, with the addresses
masked: the UI loop's dirty check and frame composition, the key and
encoder events built from the UI queue's message, and the SETTINGS
builder's last row (its rows are the mk1's, less SAMPLES and GLOBAL FX/MIX,
plus PERSONALIZE). 0x4011bc60 is the mk1's 0x400ca574 instruction for
instruction, `Brain::key` reads the same fields (+0x94, +0x98), and each
routine `core_additem` calls matches the mk1's whole.

## What a loader on the unit needs (TELOS)

[system.s](system.s), [fw.s](fw.s) and [tasks.s](tasks.s) serve a mod that
links more mods on the unit, such as [TELOS](https://github.com/elekloader/telos).
Each routine is the Digitakt mk1 core 4.5's with OS 1.17's addresses, found
by the mk1's code. core-dn2 builds the same system.s and fw.s with the
Digitone II's addresses (its README), and this core builds core-dn2's
[sysex.s](../core-dn2/sysex.s), whose router the II shares byte for byte.
`elekloader/sdk/include/digitakt-mk2/core.h` declares it all in C.

| site | was | event |
|---|---|---|
| 0x400cccbe | `move.l d0,0x42940a48`: the init task stores the card bring-up's status | `ev_card_ready(status)` |
| 0x400ccd6c | `moveq #64,d0; and.l 0x4029eef0,d0`: the init task's paths join after the file system's mount (0x4015a72c) | `ev_fs_ready(mounted)` |
| 0x40043a30 | the entry of the project slot write (project, slot, progress) -> ok | `ev_project_slot_write(project, slot, progress)` before, `ev_project_saved(project, slot, ok)` after |
| 0x40046c38 | the entry of the project load (project, slot, progress) -> ok | `ev_project_loaded(slot, err)` after |
| 0x4011d4a2 | `jsr 0x40001986`: the OS installs its crash printer as the exception hook | `ev_crash(frame)`, then the printer |
| 0x40120006 | `lea 0x4021e5d2,a3`: the MIDI task's SysEx router, the message in a1, its length in d1, the source in d2 | `ev_sysex(msg, len, source)`, observe only |

- The project events run in a background worker task. Slot 128 is the
  working copy, saved at boot and after each load; the boot's own load of
  it does not call `ev_project_loaded`.
- `core_restart` jumps to the firmware's restart (0x40005608: interrupts
  off, the console drained, DDR's word 0 cleared, the reset controller's
  soft reset); `core_restart_now` does the same at once, for `ev_crash`.
- `core_tasks` lists the OS's fifteen static tasks, {TCB, stack, size},
  with the saved stack pointer at TCB+72, as each task create (0x400012c8)
  pushes them in a cold boot of 1.17, and the init task (0x400cc9c8), which
  runs `ev_card_ready` and `ev_fs_ready`, as row 1.
- The exports: `fw_fs_open`, `_read`, `_write`, `_close`, `_unlink`,
  `_mkdir`, `_rename` (the +Drive's file system, with the mk1's four-word
  handle; open "w" never truncates), `fw_sysex_send` (0x40121d2a, core-dn2's
  sender byte for byte), `fw_fillrect`, `fw_textf` (its fifth argument is
  flags, 0 for plain text, not the mk1's length), `fw_font5`, `fw_blit`,
  `fw_op_new` and `fw_invalidate`.
- Unlike the mk1's 4.5 there is no `core_stock_info`: the Digitakt II has
  no free RAM for a copy of its 3.2 MB OS, so a loader reads stock bytes
  from RAM as the OS has them.

Checked in the emulator of [ElekLabs/digikit](https://github.com/ElekLabs/digikit)
(`digi-emud`, ColdFire only, OS 1.17 on a +Drive card image): with TELOS,
every event above fired as described, TELOS linked mods from the +Drive
(one with a code site of its own, which ran), its page and APPLY & RESTART
worked, a mod that crashed the UI task was skipped on the next boot, and a
project saved with a mod asked for it when loaded after the mod was
switched off. Not yet run on a unit.

Build it with the SDK (it needs m68k binutils; with Homebrew's
`m68k-elf-binutils`, set `ELEKLOADER_CROSS=m68k-elf-`):

```bash
python -m elekloader.sdk.build mods/core-dt2 --stock Digitakt_II_OS1.17.syx      # out/core-1.2.elemod
python -m elekloader.lint mods/core-dt2/out/core-1.2.elemod --stock Digitakt_II_OS1.17.syx
```

Checked by cold-booting it in digikit's emulator (`emu.checkpoint`, then
`tools/emucheck.py` to 600M instructions): alone, every stage passes and the
screen at 650M is identical to stock 1.17's. With a mod that inverts an 8x8
block from `ev_draw` (hello-marker, with 1.17's `Bitmap::fillRect` at
0x401131ae), the screen differs from stock in exactly those 64 pixels.
A test mod that counts `ev_key` events and `ev_enc` detents, takes none,
and draws the counts as bars: after three trig presses and two encoder
turns (+3, -4), the screen differs from stock's under the same input only
in a 9-pixel bar (press, repeat and release of each key) and a 7-pixel one,
and the OS acted on every input as stock does. A mod with one
`ev_settings` row: the SETTINGS menu lists it after SYSTEM.

On a unit (4 Oct 2026), core with [examples/perform-direct](../../examples/perform-direct)
works: it boots, and the key swap through `ev_key` and (in an earlier
version of that mod) a PERSONALIZE checkbox row through `ev_personalize`
work. The other events have run in the emulator only.

## The firmware's moments (1.3)

Core has the firmware's moments as events, at twenty sites
([events.s](events.s), and core-dn2's [midi.s](../core-dn2/midi.s) for the
CC router): core-dn1 5.0's routines at the Digitakt II's twins of the
Digitone mk1's sites (the II's framework is the mk1's), each found with our
hook map's twin search and read whole in the 1.17 image: the bytes are
`mod.json`'s `stock`, no branch lands inside them, the arguments are the
mk1's. core-dn2 builds the same file. It sits in `.sdata.*`, after 1.2's
code, data and symbols, which keep their places; `.bss` is 1.2's (1812
bytes), `.run` 9504 bytes (4996 of them these). A mod on them says
`"resources": {"core": "1.3"}`; `digitakt-mk2/core.h` has the prototypes,
docs/ADAPTING.md ("Events and std1 (core-dt2 1.3 and core-dn2 0.6, Digitakt
II and Digitone II)") the contexts.

| site | was | event |
|---|---|---|
| 0x400cce4a | `jsr 0x4003324e`: the init task starts the UI task, then spins (0x400cce3c) | `ev_boot_ui()`, then `ev_idle()` |
| 0x400042e0, 0x40004336 | `move.l d0,0x409659d8` (1), `clr.l 0x409659d8`: USB configured or dropped | `ev_usb(configured)` |
| 0x400d7b92 | the sequencer tick interrupt's entry | `ev_seq_tick()` |
| 0x4011f178, 0x4011f1e2 | `movea.l (a2,dN.l*4),a0; jsr (a0)`: the MIDI task's status handler call, DIN and USB | `ev_midi_in(msg, len, source)` |
| 0x4011f92e | `tst.l 0x429368e6` in the program change handler 0x4011f922 | `ev_midi_pc(channel, program, flags)` |
| 0x40042a48 | `move.l 40(sp),d5; cmp.l d3,d0` in the CC router 0x40042a2e | `ev_midi_cc(track, cc, value, flags)` |
| 0x40121adc | the port switch's entry (len, buf, port) | `ev_midi_out(len, buf, port)` |
| 0x4011c08a, 0x4011ca80, 0x4011c36c | the view stack's push, replace and pop | `ev_view(op, container, a, b)` |
| 0x4004df88 | the global mute's setter: bit `track` of the word at +36 | `ev_mute(this, track, muted)` |
| 0x4003be06 | the parameter setter, a virtual (vtable word 0x401f2ee4) | `ev_param_set(page, id, value, track, rec, notify)` |
| 0x400f5270 | `jsr 0x40136388`: slot -1's load copies the empty project over the working one | `ev_project_new(project)` |
| 0x4002e43e | `moveq #1,d0; lsl.l d2,d0; movea.l -152(fp),a0`: the block interrupt sets track d2's start bit | `ev_voice_on(voice, track)` |
| 0x4006ce38 | in the pages' knob handler 0x4006cb14, no trig held | `ev_param_turn(view, id, delta, knob)`, may take |
| 0x40047934, 0x4004a572, 0x4004a324 | the entries of the pattern copy, paste and clear workers | `ev_pattern_clip(op)` |

- The mute: our hook map's table names 0x4004dd98, a level setter
  (0..0x7f00); the mk1's code says 0x4004df88 (its word at +36, the mk1's at
  +28; the solo's setter 0x4004e130 follows, at +40). FUNC + TRIG 2 calls it
  with track 1, muted 1.
- `ev_param_set`: the setter always writes the sound's slot (0x4003bf72);
  `rec` also records it under LIVE REC while playing (0x40042af0), `notify`
  sends it to the sound's listeners instead of straight to the voice. The
  wrapper 0x4003b570 passes its fifth and seventh arguments as those two
  (lead: digikit ports/fw/param.toml). A MIDI CC does not go through it.
- `ev_param_turn`, `ev_pattern_clip`: events.s's comments give the
  registers, the take's exit and the workers' callers.
- `ev_voice_on` is the ColdFire's start of a voice, in the frame the block
  interrupt (vector 191) sends the DSP next; voice = track. A sound type
  the stock does not start (+0x68 = 3, 0x4002e89c) has its bit cleared
  later in the same pass.

Leads: the idle spin (0x400cce4a), the MIDI receive call (0x4011f1e2), the
MIDI send (0x40121adc), the view push (0x4011c08a) and the setter's wrapper
0x4003b570 are also anchors in digikit's `ports/dt2-1.17.toml` (lead:
digikit ports/dt2-1.17.toml). digikit by Em D -
https://github.com/ElekLabs/digikit - was a source of leads; every address
was read and confirmed in the stock image.

## Standard events (1.3)

The `std` map serves 25 of std1's 29 events (20 of the 21 shared ones) ("Standard events (std1)" in
docs/ADAPTING.md), with core-dn1 5.6's thunks and helpers in [std.c](std.c)
and [stdui.s](stdui.s) and the numbers in `digitakt-mk2/keys.h`, `leds.h`,
`params.h`, `ports.h` and `ui.h`:

- native: `ev_boot_done` (`ev_boot_ui`), `ev_idle`, `ev_tick`, `ev_crash`,
  `ev_draw`, `ev_key_leds`, `ev_settings`, `ev_midi_cc`, `ev_midi_pc`,
  `ev_seq_tick`, `ev_voice_start` (`ev_voice_on`), `ev_param_turn`;
- thunks: `ev_key` and `ev_enc` (flags as std1's; encoders A-H as 0-7,
  LEVEL/DATA not reported), `ev_usb` (at the next tick, once per change),
  `ev_view` (a push; a page key's replace as a pop and a push), `ev_mute`
  (the global mute; a take is not honoured), `ev_project` (on
  `ev_project_new`, `ev_project_loaded`, `ev_boot_ui`), `ev_midi_in`,
  `ev_sysex_in` (an observer underneath: a take is not honoured) and
  `ev_midi_out` (ports as `PORT_*`), `ev_param_set` (the setter's calls for
  an id with a slot and track 0-15), `ev_clip` (on `ev_pattern_clip`:
  `CLIP_PATTERN`, pre 1, a take not honoured), and, compared at each tick,
  `ev_mode` (the editor state's GRID, LIVE and STEP REC bytes; `MODE_SONG`
  when the song mode word is 1, a chain being 2) and `ev_pattern` (pre 0:
  the active pattern pointer's index in the 128 patterns); stdui.s lists
  the firmware places they read;
- not mapped: `ev_boot` (an early call would move 1.2's `.boot`),
  `ev_seq_midi` (no MIDI tracks' send site read), `ev_render_in` (the DSP
  renders; no ColdFire moment is it), `ev_voice_end` (a track is its voice;
  the DSP's release ends it). Not reported yet: `ev_pattern`'s requests
  (pre 1), the other clipboards (track, page, trig, parameter pages,
  sound).

Helpers: `core_redraw`, `core_post`, `core_timer`, `core_setting_add` (a
row after SYSTEM), `core_px`, `core_fill`, `core_text` (`fw_font5`, with
`fw_textf`'s alignment, clear and invert flags), `core_blit` and
`core_led_set`. [examples/std-check-mk2](../../examples/std-check-mk2)
subscribes to each event.

In digikit's emulator (ColdFire only), with std-check-mk2, `ev_boot_ui`,
`ev_tick`, `ev_draw` (the test pattern where std1 puts it), `ev_key_leds`,
`ev_settings` (the row, selected), `ev_view`, `ev_key`, `ev_enc`,
`ev_midi_in`, `ev_sysex_in`, `ev_midi_cc`, `ev_midi_pc`, `ev_midi_out` (a
SysEx reply), `ev_mute` and `ev_project` fired as std1 says. Later in 1.3:
`ev_mode` (RECORD on and off; SONG, TRIG 1, YES: `MODE_SONG` 0 to 1),
`ev_pattern` (PTN + TRIG 2: pre 0, pattern 1) and `ev_clip` (FUNC +
RECORD, STOP, PLAY: pre 1, ops 0, 1, 2). Its sequencer and block
interrupts do not run (stock's routines are not reached either), so
`ev_seq_tick` and `ev_voice_on` were not; `ev_usb` needs a USB host. No
knob turn there reached the turn site or the setter (nor the stock's
edit: its step accumulator returns 0), so `ev_param_turn` and
`ev_param_set` were not exercised. Not run on a unit.
