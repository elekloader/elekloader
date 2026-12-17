# core

The boot copier and the hook bus for Digitakt mk1 OS 1.53 and 1.54. Every
set of linkable (format 2) mods needs exactly one core. On its own it
changes nothing the unit does.

`core.s`, `settings.s`, `render.s`, `machines.s`, `fw.s`, `master.s`, `notes.s`, `midi.s`, `audio.s`,
`menu.s`, `std.c` and `stdfw.s` have no addresses:
`mod.json` gives them (`defsym`), with the sites, for 1.53, and again for
1.54 under `ports`. The stock file you build with picks them.
[../core-dn1](../core-dn1) builds the same `core.s`, `settings.s`,
`render.s` and (from 5.3) `notes.s` for the Digitone mk1, and [../core-dt2](../core-dt2) `core.s`,
`settings.s` and `fast.s` (with its own `personalize.s`) for the
Digitakt II. The addresses in this README and in the sources' comments
are 1.53's.

- **At boot** (the OS entry's call at 0x40000538), `boot` copies the RAM
  image the linker built to its area (0x47BC0000 from 4.0, 0x47BE0000
  before), zeroes `.bss`, starts the DTIM0
  counter if nothing has, and goes on to the call it replaced.
- **The shared sites** become events that mods subscribe to, in `order`:
  `ev_tick`, `ev_draw`, `ev_key`, `ev_enc`, `ev_settings`, `ev_render_in`
  and `ev_render_out`. `core_additem(menu, row)` adds a SETTINGS row. The
  table of events, their C prototypes and the sites core owns is in
  [docs/ADAPTING.md](../../docs/ADAPTING.md), "The hook bus".
- **SRC machine slots** (2.1, `machines.s`, Digitakt mk1 only): mods add
  SRC machines past the stock four through the table `core_machines`, and
  core makes the firmware list, name, set, load and render them, and treat
  them as the stock machine they stand for where the firmware tests for
  one. Several mods can add machines at once (NEIGHBOR is 4, DIGISLICER
  5). [docs/ADAPTING.md](../../docs/ADAPTING.md), "SRC machines".
- **3.0: core 2.1 and more** (Digitakt mk1). The same 39 sites with the
  same bytes, the same events and tables, every 2.1 symbol in its place
  (2.1's code is the start of 3.0's), and no new site. It adds:
  - the firmware locations machine mods use, as named exports (`fw.s`:
    `fw_track_blocks`, `fw_kit`, ...), so a mod that names them builds for
    another OS unchanged;
  - `core_machine_ui(id)`: the page a machine describes in its
    descriptor's tail, which [../machine-pages](../machine-pages) draws.

  A mod built for 2.1 links with 3.0 as it does with 2.1.
  [docs/ADAPTING.md](../../docs/ADAPTING.md), "Core 3.0".
- **4.0: core 3.0 with twice the RAM** (Digitakt mk1). The same code,
  sites, events, tables and exports; the linker lays the mods' code, tables
  and variables out from 0x47BC0000 to 0x47C00000, 256 KB in place of
  128 KB (the profile's `core_ddr`; nothing in core's code changes for it).
  A builder takes the newest core, 4.0, for every selection.
  [docs/ADAPTING.md](../../docs/ADAPTING.md), "The mods' RAM".
- **4.1: core 4.0 and the master output** (Digitakt mk1, `master.s`, last
  in `sources`, so 4.0's code and symbols keep their places). Seven sites
  more, which mods that work on the whole mix hooked for themselves:
  - `ev_render_master` (0x400721e6): the block's master pair, before it
    goes to the outputs and the USB stream; core puts the stage's MACSR
    back and clears ACC0 and ACC1 after the handlers, so they may use the
    EMAC;
  - `core_mpages`: pages of the master view (FUNC+LFO), through its draw,
    keys, knobs, title and page clear (five pointers in its vtables), with
    `core_mpage_shown`, `core_mview` and `core_mview_draws`;
  - `ev_fxmix` (0x40044acc): rows in SETTINGS > GLOBAL FX/MIX;
  - and `fw_invalidate(view)`.

  With no subscriber the unit is stock. Digi EQ and Tone+FX, which took
  the same places, combine on it; [examples/master-mono](../../examples/master-mono)
  is the smallest mod that uses it. Their files made before 4.1 (Digi EQ
  1.0c, Tone+FX 3.2a3 and 4.0c) still patch those places themselves, so a
  build with one takes core 4.0
  ([docs/CORES.md](../../docs/CORES.md), "How a build picks one").
  [docs/ADAPTING.md](../../docs/ADAPTING.md),
  "The master output and the master pages".
- **4.2: the played notes** (Digitakt mk1, `notes.s`, last in `sources`).
  Two sites more, the entries of the stock note-on and note-off routines
  (NOTE_ON 0x400d53dc, NOTE_OFF 0x400d575e; 1.54: 0x400d5604, 0x400d5986),
  whose note submits digipoly, digislicer and ob1 hook for themselves:
  - `ev_live_note`: a note played live on a track, before its voice, which
    a handler may take;
  - `fw_note_on` and `fw_note_off`: those routines past the event.

  With no subscriber the unit is stock. machine-pages 1.8 carries out the
  SDK's mono machines on it. Each device gives the routines' addresses and
  their frames' sizes (`NOTE_ON_LINK`, `NOTE_OFF_LINK`).
- **4.3: `ev_midi_cc`** ([midi.s](midi.s), last in `sources`): each MIDI
  CC the unit receives, `f(track, cc, value, flags)`, before the stock
  applies it, as core-dn1's; a handler that returns nonzero takes it. The
  site is the CC router's flags load and FX check, 0x400158ec (the router
  is 0x400158d2, the same in 1.53 and 1.54). OB-1's CC hook, at the CC
  lookup's entry (0x4007919e), links beside it.
- **4.4: the AMP envelope** ([fw.s](fw.s); no site, no code): `fw_amp_env`
  is, despite its name, the FILTER envelope (0x40073304 fills it from the
  filter page's attack, decay, sustain, release and delay), so its level
  follows the filter page, not the sound. 4.4 exports it again by its right
  name, `fw_filter_env`, and the AMP envelope as `fw_amp_level`: the amp
  stage 0x400716c0's array, 0x4199dd64 (1.54: 0x4199ed64), phase +0 (2
  attack, 1 hold, 0 decay) and value +4, 8 bytes a track.
- **4.5: what TELOS needs** ([system.s](system.s)): the +Drive up
  (`ev_card_ready`) and its file system mounted (`ev_fs_ready`), the card's
  and the file system's routines (`fw_card_*`, `fw_fs_*`), project slot
  writes, saves and loads (`ev_project_slot_write`, `ev_project_saved`,
  `ev_project_loaded`), `ev_crash`, `ev_sysex`, `fw_sysex_send`,
  `core_restart`, the OS's tasks (`core_tasks`) and the OS image as it was
  before it ran (`core_stock_info`). Taken from the 5.0 prototype, so 5.0
  keeps them as they are.
- **5.0: core 4.5, exclusive audio, the Mod Menu and the firmware's moments
  as events** (Digitakt mk1, a prototype; `audio.s`, `menu.s` and `events.s`,
  after `system.s` in `sources`, so 4.5's code and symbols keep their
  places). Exclusive audio and the Mod Menu, their state in `.run`:
  - `core_audio` (`audio.s`): a mod that wants the whole audio contributes
    an owner record, as on the Digitone. While one is on, the Digitakt's
    engine stops (0x40077e94, the instruction that starts it: the render
    skips to just past the mixer's call, so the master stage and
    `ev_render_master` do not run either), and the owner's `render` turns
    the inputs into the output; the sequencer, MIDI, USB and the sampler
    run on. Core lends the owner the delay's 4 MB line meanwhile (the
    profile's `lend` area), clearing it before and after;
  - `core_menu` (`menu.s`): core-dn1's Mod Menu, its grid of tiles, shown
    by `core_menu_show(track)` (machine-pages 1.7's command rows, fxkit's
    PEDALS); its key, knob, tick and draw handlers are core's own
    subscriptions;
  - `fw_tempo`, `fw_timeline` and `fw_transport` as exports.

  With no owner on and the menu closed, the unit is stock.
  [docs/ADAPTING.md](../../docs/ADAPTING.md), "Exclusive audio and the Mod
  Menu (core 5.0, Digitakt mk1)"; `examples/dt-thru` is the smallest owner.

  The firmware's moments as events (`events.s`). Each stock moment is hooked
  once and passed to every mod that subscribes; with no subscriber the stock code runs as it was. 60 sites more than 4.5, each
  with its 1.54 port, and 38 events more (with 4.2's `ev_live_note`, 4.3's `ev_midi_cc` and
  4.5's card, crash, project and SysEx events, whose places 5.0 does not
  take again):
  - the system: `ev_boot_ui`, `ev_idle`, `ev_usb` (4.5 has `ev_card_ready`,
    `ev_crash`, `core_restart` and `core_restart_now`);
  - storage: `ev_project_saving`, `ev_project_new`, `ev_project_erase` (a slot cleared or deleted),
    `ev_pattern_op` (kit, pattern and sequence save and reload),
    `ev_sample_assign`, `ev_sound_read`/`ev_sound_write` and
    `ev_kit_read`/`ev_kit_write` (beside the bytes dt-fm and machine-pages
    patch in the same routines);
  - the sequencer: `ev_transport` (may take), `ev_seq_tick`,
    `ev_pattern_request`, `ev_pattern_switch`, `ev_tempo`, `ev_song_mode`,
    `ev_beat`;
  - MIDI: `ev_midi_in`, `ev_midi_pc`, `ev_midi_out` (each may take; 4.5 has
    `ev_sysex` and `fw_sysex_send`);
  - voices: `ev_voice_on`, `ev_render_params`, `ev_sound_live`;
  - the UI: `ev_ui_msg`, `ev_view` and `fw_view()`, `ev_mute`,
    `ev_key_leds`, `fw_leds()` and `fw_led_set`;
  - edits: `ev_trig_set`, `ev_plock_store`, `ev_track_length`,
    `ev_param_set`, `ev_clip_op` (copy, paste, clear; a track's sound),
    `ev_track_reload`;
  - the sampler: `ev_sampler` and `fw_sampler_state`.

  No site takes a byte a shop mod patches, and none sits in the block
  digihealth's fast audio runs from SRAM. `core3.h` gives each event's
  arguments, task and rate; the hook map behind it, with every place
  looked at and why it is in or out, is in the research notes
  (`notes/dt1-hooks/MAP.md`). [examples/hooks-check-dt1](../../examples/hooks-check-dt1)
  counts each event's calls.
- **5.1: the standard events (std1)** (Digitakt mk1, `std.c`, `stdfw.s`,
  `stdev.s` and `stdev.c`, last in `sources` and `stdev`'s in `.sdata`, so
  5.0's code and symbols keep their places; 7 sites). A mod that writes
  `"events": "std1"` gets std1's prototypes (`std1.h`): 28 of the 29, 13 to
  5.0's tables, 3 to 5.1's own (`ev_param_turn`, `ev_seq_midi`,
  `ev_voice_free`: the Digitone mk1's prototypes, for native mods too,
  `core3.h`), 12 through thunks that call a std table with the arguments
  converted. With std1's helpers, `core_led_set` and the Digitakt's numbers
  (`digitakt-mk1/keys.h`, `leds.h`, `params.h`, `ports.h`, `ui.h`). Native
  and std mods go in one build. Below, "Standard events (5.1)".

## Standard events (5.1)

Each of std1's 29 events, and how core 5.1 serves it. "native": the std
event's subscriptions go into that table (the same prototype, or its
first part: the extra arguments a native handler gets are harmless).
"thunk": into a `std_` table of core's, which a handler of core's on the
event or site named calls (`std.c`, `stdev.c`). A std mod that subscribes to an event
marked "not mapped" is refused when it is linked.

| std event | how | from | what differs from std1, and why |
|---|---|---|---|
| `ev_boot` | not mapped | - | nothing runs between the image copy and the OS but `.boot` and 4.5's stock-copy site; `.boot` stays the plain copier Taktone's converter recognises, and neither may change |
| `ev_boot_done` | native | `ev_boot_ui` | the init task, before it spawns the UI task |
| `ev_idle` | native | `ev_idle` | |
| `ev_tick` | native | `ev_tick` | 30 a second (`CORE_TICK_HZ`); the handler's extra argument is the view controller |
| `ev_crash` | native | `ev_crash` | |
| `ev_usb` | thunk | `ev_usb` | 5.0's may come at interrupt level: the level is reported at the next tick, in the UI task, when it changed (and once at the first) |
| `ev_key` | thunk | `ev_key` | the KeyEvent's key and flags as std1's (`KEYID_*` in keys.h); core's handler is at order 2, after the Mod Menu's |
| `ev_enc` | thunk | `ev_enc` | encoders 1-9 as 0-8 (A-H, then LEVEL); the delta is the driver's counts: a unit's detent size is not known (the emulator sends `ENC_COUNTS`), and the pages divide counts by each parameter's own step (0x400c0486) |
| `ev_draw` | native | `ev_draw` | the helpers below draw in fw_font5 only: `TEXT_MEDIUM` and `TEXT_LARGE` come out small |
| `ev_key_leds` | native | `ev_key_leds` | mgr is the main stack's container; `core_led_set` (leds.h) |
| `ev_settings` | native | `ev_settings` | `core_setting_add` (`stdfw.s`) |
| `ev_view` | native | `ev_view` | before the change; cannot take a push: the return value is not used |
| `ev_mode` | thunk | `ev_song_mode` | `MODE_SONG` only (ui.h), when it changes |
| `ev_param_turn` | native | `ev_param_turn` (5.1) | no trig held (0x40032cc4) and TRK held (0x40032c3e); id `params.h`'s, delta 8.8 (accelerated, x16 pushed; FUNC is another id); not a held trig's turn (a p-lock) |
| `ev_param_set` | thunk | 5.1's edit site | the not-held turn's edit, after it (0x40032cec): the page's track and shown value (8.8); not the TRK-held edit, p-locks, CCs or sound loads |
| `ev_midi_in` | thunk | `ev_midi_in` | the MIDI task's source as `PORT_DIN` or `PORT_USB` |
| `ev_sysex_in` | thunk | `ev_sysex` | the same |
| `ev_midi_cc` | native | `ev_midi_cc` | flags `CORE_MIDI_CC_AUTO` |
| `ev_midi_pc` | native | `ev_midi_pc` | flags 0 |
| `ev_midi_out` | thunk | `ev_midi_out` | the port where the stock sends it (MIDI CONFIG's OUTPUT TO for its default and the real-time bytes); a send the stock would not make is not reported |
| `ev_seq_midi` | native | `ev_seq_midi` (5.1) | the MIDI tracks' engine's appends (0x400e0dda buffer 0, 0x400e0b84 buffer 1), past the first instruction midi-loopback hooks; its task, not an interrupt; `ev_midi_out` does not see these |
| `ev_seq_tick` | native | `ev_seq_tick` | |
| `ev_pattern` | thunk | `ev_pattern_switch` | pre 0 only (`PATTERN_CHANGED`), at the next tick in the UI task; the requests (pre 1) are not reported |
| `ev_mute` | thunk | `ev_mute` | scope 5.0's `where` (ui.h); before the change, which it cannot take: the return value is not used |
| `ev_project` | thunk | `ev_project_new`, `ev_project_loaded`, `ev_boot_ui` | `CORE_PROJECT_NEW` or `_LOADED` (a load that went through, and the boot's project once); dropped 0 |
| `ev_clip` | thunk | `ev_clip_op` | pre 1 only, which cannot take; the pattern ops and a track's sound (ui.h); not the pastes the boot runs |
| `ev_render_in` | native | `ev_render_in` | |
| `ev_voice_start` | native | `ev_voice_on` | voice and track the same (one voice a track); the extra argument is the trig's record |
| `ev_voice_end` | native | `ev_voice_free` (5.1) | once a note: note-off, gate, STOP, kit change (0x40077d88, 0x40077f20) or a new start on the voice |

The helpers: `core_redraw`, `core_post` and `core_timer` run from core's
first and last `ev_tick` handlers (posted calls, then the timers due, then
the deferred `ev_usb` and `ev_pattern` reports; a redraw sets the view
controller's dirty byte after every mod's handler); `core_setting_add`
builds a firmware MenuItem whose label and select carry the mod's
`struct core_setting` (`stdfw.s`, with `STR_CTOR`, the firmware's
std::string constructor, a new defsym); the draw helpers take rows from the
top and clip to the 128 x 64 frame, through `fw_fillrect` and `fw_textf`.
`ev_midi_out`'s port comes from the stock's own resolver, 0x3c before
`MIDI_SEND`, and `MIDI_UP` (a new defsym), as the sender reads them.
[examples/std-check-dt1](../../examples/std-check-dt1) is a std mod with a
handler on each mapped event but `ev_idle`.

Build it with the SDK (it needs m68k binutils):

```bash
python -m elekloader.sdk.build mods/core --stock Digitakt_OS1.53.syx      # out/core-5.1.elemod
python -m elekloader.sdk.build mods/core --stock Digitakt_OS1.54.syx      # out/core-5.1-os1.54.elemod
python -m elekloader.lint mods/core/out/core-5.1-os1.54.elemod --stock Digitakt_OS1.54.syx
```

Core 3.0's files are on the
[core-v3.0](https://github.com/elekloader/elekloader/releases/tag/core-v3.0)
pre-release and in the mod shop; 2.1's are in release v0.4.0;
4.0's are on the [core-v4.0](https://github.com/elekloader/elekloader/releases/tag/core-v4.0)
pre-release; 4.1's are in the latest release; 4.2, 4.3, 4.4 and 4.5 are on main, not
released yet; 5.0 and 5.1 are built from their branches.

The 1.54 port is the same core: the same code, sites and sections, built
with 1.54's addresses. Of its 39 sites, 38 are where 1.53 has them, and
0x400a1706 is 0x400a1862. Of the routines and data it names, DRAWALL,
OP_NEW, ITEM_CTOR, MENU_ADD, FN_MGR, ITEM_ID and BLIT moved by 0x228, and the
machine menu's default names by 0x380. Each was found again by its own code
with the addresses in it masked, and checked against the code that calls
it.

Checked by cold-booting it in digikit's emulator: alone, every screen and
the audio are identical to stock; with other mods, as those mods' own
checks describe. 2.1 alone: the check's nine screens are identical to
stock's, and the audio too, apart from the recording's silent end being
1 ms longer (2.0a does the same). The machine slots were checked with
digislicer 2.0 and digineighbor 0.6, as their READMEs describe.

2.1 on 1.54, alone, the same check against stock 1.54: every stage passes,
the nine screens are identical, and the audio too, apart from the silent
end being 1 ms off, as on 1.53. With [hello-marker](../../examples/hello-marker)
added, every screen differs from stock only at its corner square. The
machine slots have not been checked on 1.54 with a mod that adds a machine:
digislicer and digineighbor are not built for 1.54 yet.

3.0, on 1.53 and on 1.54: `tests/test_sdk.py` checks it against the
released 2.1 (the same sites, tables and symbols, 2.1's code at the start
of 3.0's), and `tests/test_catalog_link.py` links every Digitakt mod of the
shop alone and in pairs against both: 144 selections, each linking or
refused as it is with 2.1, with the same messages. In digikit's emulator,
3.0 alone against stock: the nine screens identical, the audio too apart
from the silent end; NEIGHBOR 0.6 on 3.0 against 0.6 on 2.1, through its
menu, page and LFO page: every screen and the audio identical. On a unit
(OS 1.54), with machine-pages and every machine mod built for it, as
[../machine-pages](../machine-pages) describes: everything worked.

Exclusive audio and the Mod Menu (draft #253's 4.4, before main took 4.4 for
the envelopes; 5.0 now), on 1.53 and on 1.54: `tests/test_sdk.py` checked it
against the released 2.1 and 4.0 and against a 4.1 built from main
(`ELEKLOADER_CORE_41`): every older site with its bytes, table,
contribution and symbol where it was, the older `.run` at the start of
4.4's and 4.1's `.bss`, then one site, two tables and the Mod Menu's
four handlers. The shop's Digitakt mods, alone and in pairs (105
selections on 1.53, 91 on 1.54), link or are refused with 4.4 exactly as
with 4.1. The TypeScript build is byte-identical to Python's in 17
builds and refusals (the two pedal builds, THRU, the lent line refused
beside 2.1 and 4.1). In digikit's emulator: fwcheck of 4.4 alone against
stock passes every stage, its nine screens are the stock's and it
differs where released core 4.0 does (a boot frame, and on 1.53 one 100
ms audio window); so do the two pedal builds; with fxkit and the pedals,
each pedal from PEDALS gets the audio and the cleared line, plays the
inputs and gives both back on NO, and the stock render (61% of a block)
comes back after it (`mods/fxkit-dt1`, "Checked"). Not on a unit.

5.0, on 1.53 and on 1.54, on top of 4.5: `tests/test_sdk.py` checks it
against a 4.5 (`ELEKLOADER_CORE_45`): every 4.5 site with its bytes, table,
contribution and symbol where it was, 4.5's `.run` at the start of 5.0's and
its `.bss`, then 60 sites and 40 tables; and that examples/hooks-check-dt1
takes every event but `ev_idle` and links. The emulator checks below ran on
draft #253, before the move onto 4.5, and are not run again yet. The shop's
Digitakt mods clashed with that 5.0 exactly as with 4.3 (Digi EQ and
Tone+FX on 4.1's master site). In digikit's emulator, with hooks-check on
both OS, each event fired with the arguments its comment gives, but these,
checked against the firmware only: `ev_idle` (digiemu's cold boot waits for
the stock idle spin, so hooks-check leaves it out), `ev_usb` (no USB host),
`ev_crash`, `core_restart`, `ev_sample_assign` (no sample files on the
emulator's +Drive), the external clock's stop, the USB MIDI input, the
real-time MIDI bytes out, `fw_sysex_send`, the second trig routine, the
song row's mutes, `fw_led_set` and the sampler's save (no recorded take).

5.1, on 1.53 and on 1.54, on top of 5.0: `tests/test_sdk.py` checks it
against a 5.0 built from the commit before it (`ELEKLOADER_CORE_50`): every
5.0 site with its bytes, then 5.1's seven, its tables, contributions, exports,
symbols and `.bss`, 5.0's `.run` at the start of 5.1's; and that
examples/std-check-dt1 links with it and is refused beside a core with no
`std` map. `tests/test_units.py` checks the map against std1.h and the
table above. In digikit's emulator, core 5.1 with std-check on both OS:
fwcheck passes every stage, the nine screens are the stock's (the stock
baseline's own boot read at 0x0 aside); std-check's probe saw `ev_boot_done`,
`ev_tick`, `ev_usb` (level 0, once), `ev_key`, `ev_enc` (LEVEL as 8, a
4-detent turn as 16), `ev_draw`, `ev_key_leds`, `ev_settings` (its row
drawn, selected, and the helpers' pattern drawn where it should be),
`ev_view`, `ev_mode` (song mode on, then off), `ev_midi_in`, `ev_sysex_in`
and `ev_midi_out` (all `PORT_DIN`), `ev_midi_pc`, `ev_seq_tick`,
`ev_pattern` (pattern 1 after PTN + 2), `ev_mute`, `ev_project` (the boot's
`CORE_PROJECT_LOADED`), `ev_clip` (FUNC + RECORD and FUNC + STOP on the pattern),
`ev_render_in`, `ev_voice_start`, `ev_param_turn` (FLTR's ATK, id 0x22,
step 0xa00; id 0x27 under FUNC; and with TRK held), `ev_param_set` (those
edits' values, a MIDI track's CHAN as track 8), `ev_seq_midi` (a MIDI
track's notes, both buffers; `ev_midi_out` saw none), `ev_voice_end` (as
many as starts after each STOP and a live note-off), `core_timer` and
`core_post`. Not seen: the kit change's voice stop, `ev_crash` (none happened), `ev_midi_cc` (the scenario's CC reached no
track, as with 5.0's hooks-check), `ev_idle` (no handler, as above), USB
MIDI and a configured USB host. Not on a unit.
