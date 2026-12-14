# core-ar2

The boot copier, the hook bus, mod storage, parameter pages and added machines for the Analog Rytm MKII. From
0.3 it is for OS 1.74 only; 0.2 is the last core with 1.73 (below). It builds the Digitakt mk1's `core.s`, `settings.s` and
`render.s` with the Rytm's addresses, which `mod.json` gives (`defsym`,
`sites`), and its own sources, each in its section below with the version
that added it. On its own it changes nothing
the unit does, apart from the OS upgrade's restart (below), which it makes safe.

The Rytm runs on the Digitakt mk1's platform (a ColdFire MCF5441x), and its OS
entry, bootstrap loader and UI loop are the Digitakt's, so each site below is
the counterpart of one the Digitakt mk1 core hooks, found by matching the two
images and checked by the code around it
(`elekloader/devices/analog_rytm_mk2.py` has the platform evidence).

| event | Rytm 1.73 (to 0.2) | Rytm 1.74 | Digitakt 1.54 | note |
|---|---|---|---|---|
| boot | 0x400008c0 | 0x400008c0 | 0x40000538 | the OS entry's third call, VBR := 0x40000000 |
| `ev_tick` | 0x400a2bee | 0x400a2c5a | 0x4000a770 | about 20 Hz (the Digitakt's 30) |
| `ev_draw` | 0x400a2c56 | 0x400a2cc2 | 0x4000a7d6 | drawAll(ctrl, bmp), 128 x 64 |
| `ev_key` | 0x400a47cc | 0x400a4838 | 0x4000b770 | |
| `ev_enc` | 0x400a4816 | 0x400a4882 | 0x4000b7ba | |
| `ev_settings` | 0x400db87e | 0x400db8ea | 0x40058800 | the SETTINGS menu's builder, 0x400db174 (1.73); rejoins 6 bytes on |
| `ev_render_in` | 0x4011fb02 | 0x4011fb6e | 0x40077428 | the audio interrupt (vector 191), 32 frames a block |
| `ev_render_out` | 0x40121656 | 0x401216c2 | 0x400784c8 | its only exit; the frame is 0xb4 (the Digitakt's 0xa8) |

1.74's main OS is 1.73's with code added for Outbox 8's main-output
routing, so its sites and routines are 1.73's moved (+0x6c, `FN_MGR`
+0x1cc), each found again by its own bytes. A core built for one release
is refused with the other's stock file.

**OS versions.** Core 0.3 and newer are for 1.74 only (`os`, no `ports`),
refused with a 1.73 stock file; 0.1 and 0.2 build for both (1.74 their
port), and 0.2 is the last for 1.73. A build takes the newest core for its
stock OS ([CORES.md](../../docs/CORES.md#how-a-build-picks-one)): a 1.73
build takes 0.2, and a mod that needs 0.3 or newer is for 1.74 only. Core
0.2 is built from commit 92a99c9 (`git worktree add ../core-ar2-0.2
92a99c9`, then build its `mods/core-ar2` with the 1.73 stock file).

The routines `core_additem` calls are the Digitakt's, the same code with the
addresses in it masked: `OP_NEW` 0x40082a40, `ITEM_CTOR` 0x40072fbc,
`MENU_ADD` 0x400727f2 and `FN_MGR` 0x4019411a on 1.74 (the manager for the
same function-pointer type, by its typeinfo's name).

What differs from the Digitakt mk1 at these sites:

- **The tick.** The UI routine passes the view controller from a pointer at
  +0x20 of its object and skips the frame when it is null; the Digitakt passes
  the controller embedded at +0x40. `core_tick` sees the same argument either
  way, and its target (the dirty flag at +0x20) is the Digitakt's byte for byte.
- **The render.** The Rytm's drum voices are analog. Its audio interrupt is
  the digital path: the sample voices, the delay and the reverb. In order:
  `ev_render_in`; the analog voice controls; the PRE and POST effect returns
  mixed from the previous block's delay output (0x80007c44) and reverb buffer
  (0x80007b44); the voices received from the ADC; then 0x4010e650 builds the
  sends and runs the delay (0x4010d9b8) and the reverb (0x4010d3c8); then
  `ev_render_out`. Two other handlers (0x4013cc08, 0x4013e9b8) can take vector
  191, as on the Digitakt, whose core hooks only the main one too.
- **No machines.** The Digitakt's SRC machine slots (`machines.s`) and its
  firmware exports (`fw.s`) are not ported.

## Mod storage (0.2, 0.3, 0.7)

Mods declare fields in their mod.json (`storage`) and read and write them
with `core_store_get` and `core_store_set`, which mask interrupts while they
do (one byte can hold several mods' fields); elekloader places the fields
from the build's lockfile. docs/ADAPTING.md ("Mod storage (core-ar2 0.2,
Analog Rytm MKII)") is the mod writer's guide; `store.c`'s opening comment
has the byte layout.

Every byte used is one the stock OS never reads or writes, or (from 0.3)
one it only ever holds at 0 and reads, where it matters, through a site
core hooks; no stock function gives up space:

| scope | live, while in use | saved in |
|---|---|---|
| sound | live sound +0x6d..+0x6f; from 0.3 also the 4 velocity routes' amount low bytes, +0x71, +0x74, +0x77, +0x7a (56 bits in all; 24 with 0.2) | stored sound +0x70..+0x72 and (0.3) +0x78..+0x7b, with the layout ID (+0x73) and the sound generation (+0x77) |
| kit | live kit +0x796..+0x79d (FX words 38-41) | stored kit +0x7c6+0x50..+0x57, with the layout ID (+0x58) and the kit generation (+0x5c) |
| global | `core_store_globals` (5 bytes a slot) | stored global slot +0x4b..+0x4f |
| pattern track | live track +785 (64 bytes) | the tagged store |
| pattern | live pattern +85696 (64 bytes) | the tagged store |
| project | the tagged store | the tagged store |

The tagged store is byte +2 of each of the 256 entries of the 17 songs in a
project image (4,352 bytes). The stock OS leaves those bytes out of a
project file, so core hooks the file save and load and the save to a
buffer in RAM, and carries the store across.

**The velocity routes (0.3).** A live sound's four velocity routes (+0x70,
3 bytes each) hold an amount word, then a destination. The amount is the
word's high byte: stock writes the low byte only as 0 (the route load's
byte << 8, the defaults, the menu's whole steps) and saves only the high
byte, so the four low bytes carry the sound scope's bits 24..55. Where stock
reads them in a way that matters (the push to the engine, the VELOCITY MOD
menu's getAmount) they read as 0 again; the menu's setAmount and setRoute
(paste, undo) keep them, and so does its reset (FUNC+PLAY). Both menus'
setRoute store only the amount's high byte, so a route pasted from velocity
into aftertouch keeps the aftertouch low byte at 0, as stock has it. The
aftertouch routes' low bytes are not used: stock holds them at 0 and core
leaves them so, which needs no other aftertouch site. Kept in `route.s`.

**Per-part saves (0.3).** After a front-panel edit and on a pattern change,
stock saves each edited track, a pattern's settings and its parameter locks
into the stored project one part at a time, not through the pattern
serializer, so each of those saves also writes the pattern's track and
pattern fields into the store. No stock routine loads one of those parts by
itself: a pattern comes back whole, through the pattern load.

**Write-through (0.7).** Stock writes each parameter edit of the current
kit both into the live kit and into the stored project's copy of it (the
working kit, stored +0x19c9c5, the copy of the kit whose index is at
+0x19d3f7), which is what a power cycle brings back. `core_store_set` writes the item's bytes
straight into its stored copy, with the item's layout ID and generation
where it carries its own:

| item (live project 0x407c89cb +) | stored copy (stored project +) |
|---|---|
| the edited current kit (+0xa8cf18 + 2531 k), and its 12 sounds (+42 + 152 t) | the working kit (+0x19c9c5), its sounds at +46 + 162 t |
| a saved kit (+0xadc098 + 2531 k), and its sounds | kit k of the 128 (+0x19d3fb + 2610 k) |
| a pool sound (+0xb4b27c + 152 i) | pool sound i (+0x1f4397 + 162 i) |
| a global slot | the stored slot (+0x1f9dee + 80 g, +0x4b) |
| a track or the pattern of the working pattern (+24) or of pattern n (+85784 + 85760 n) | their slots in the tagged store (index 0, or n + 1) |

An edited kit that is not the current one, and items outside the live
project, reach the stored project by stock's saves, as their stock data
does: a power cycle brings an edited kit back from its saved copy in
stock too.

**SAVE PROJECT AS (0.7).** SAVE PROJECT AS writes only the project's name
into the stored project (the first of its two project saves, 0x400ae310,
flags 0x40) and then the whole live project into the file's buffer
(0x400b0870). After a save of the live project into another image, core
copies its own bytes from that image into the stored project, by the parts
the save wrote (flags 2 the global slots, 4 the kits and the working kit
when the image's index is the stored project's, 8 the tagged store, 0x20
the pool), so a power cycle straight after the save keeps the mods'
fields. The same save routine also has a SysEx dump of the working project
(0x40034d86, in the dump request handler 0x4008680c), but OS 1.74 never
reaches it: the SysEx router above that handler (0x40085e44, code the Rytm
shares with the Analog Four) has no caller, and the ID table sends its
message ID, 0x20, to a routine that does nothing (checked 25 Oct 2026: in
an emulator the request was dropped over USB and DIN and 0x40034d86 never
ran; on a unit it got no reply over USB or DIN while a kit request was
answered on both). Core hooks the site anyway, so the save routine behaves the same
wherever it runs. A Total Recall take runs no
serializer: it sends the stored project as it is (Overbridge command 0x20,
type 0x1b), so it carries whatever mod fields the stored project holds, and
saves nothing on the unit (checked on a unit, 25 Oct 2026: with
write-through off, a take and a power cycle lost the same fields as no save
at all; the take's image held exactly the stored project's bytes).

The 32 sites, by `jmp` unless marked, each with its displaced instructions
in `store.s` or `route.s` (0.3 hooks them on 1.74; the 1.73 column is
0.2's, which has the first 22):

| site | 1.74 | 1.73 (0.2) | why |
|---|---|---|---|
| pattern save / load | 0x4000937c / 0x40009146 | 0x4000937c / 0x40009146 | pattern tracks, patterns, and the project region with the working pattern |
| sound save / load | 0x4000843a / 0x400081f6 | 0x4000843a / 0x400081f6 | the sound's 3 bytes, ID and generation |
| kit save / load | 0x400088d6 / 0x4000863e | 0x400088d6 / 0x4000863e | the kit's 8 bytes, ID and generation |
| global save / load | 0x40007a5c / 0x4000763c | 0x40007a5c / 0x4000763c | the slot's 5 bytes |
| pattern init, track init | 0x40011ab8, 0x400118e8 | 0x40011ab8, 0x400118e8 | clear the fields (stock leaves the spare bytes as they were) |
| sound init | 0x400122b6 | 0x400122b6 | the same |
| project init | 0x40011d38 | 0x40011d38 | CREATE NEW and the project reset: a fresh store |
| project load | 0x4000cd2e | 0x4000cd2e | after any load: drop scopes another layout wrote, write this build's header |
| SysEx dump of the working project (`keep2`) | 0x40034d86 | 0x40034d86 | which image is being saved; 1.74 never reaches it (above) |
| file save (`keep2`) | 0x400b0870 | 0x400b0804 | the same, for a project file |
| file load (`keep2`) | 0x40035000 | 0x40035000 | which image is being loaded |
| SysEx song copy, write, swap (`keep2`) | 0x4018b8b8, 0x4018c266, 0x4018c488 | 0x4018b6ec, 0x4018c09a, 0x4018c2bc | copy whole stored songs but leave the target's store bytes |
| SysEx pattern copy, write, swap (`keep2`) | 0x4018bc5c, 0x4018c902, 0x4018cb34 | 0x4018ba90, 0x4018c736, 0x4018c968 | clear the target pattern slot's fields, which can't follow the pattern |
| track save (`keep2`, 0.3) | 0x400bf818 | — | an edited track saved by itself (0x40008dc8): the pattern's track and pattern fields too |
| pattern settings save (`keep2`, 0.3) | 0x400aacc4 | — | the same, for the settings (0x40008b06) |
| locks save, one parameter / all (`keep2`, 0.3) | 0x400ac2ce / 0x400ac2ec | — | the same, for the parameter locks (0x4000940c, 0x40009216) |
| velocity push to the engine (0.3) | 0x4011f6a8 | — | the engine gets the amount with its low byte 0 |
| VELOCITY MOD getAmount (0.3) | 0x400c5326 | — | the menu reads the amount with its low byte 0 |
| VELOCITY MOD setAmount (0.3) | 0x400c52b2 | — | an edit keeps the low byte (interrupts masked from its read to the write) |
| setRoute, velocity / aftertouch (0.3) | 0x400c51b4 / 0x4003391e | — | a pasted or undone route stores only the amount's high byte |
| VELOCITY MOD reset (`keep2`, 0.3) | 0x400c542c | — | the defaults (0x4001224e) keep the low bytes (interrupts masked meanwhile) |

After CREATE NEW and after every project load (the project init and
project load sites), core calls the mods' `ev_project` handlers with what
happened and which scopes came in as zeros.

From 0.8 a project load asks first after an edit of only mod fields, as it
does after a stock edit (ANY CHANGES WILL BE LOST from the project manager,
SAVE ... BEFORE LOADING from LOAD PROJECT). Stock marks the project modified
(0x400aed98(project, 1), kept at 0x405c8e4e) from the UI task on the
project's change signal, which an edit of mod fields alone never sends.
`core_project_edited()` asks for the mark from any context, and
`core_edit_tick` (`ev_tick`) makes it with the project model at 0x419f28a8.
Core calls it after a turn a mod's page knob takes, a lockable parameter's
CC or NRPN, and RANDOMIZE PAGE and RELOAD PAGE on a mod's knob; a mod
calls it after its own keys, encoders or settings change a field.

What it does not do:

- **Global SysEx dumps** have no room for a layout ID, so a global slot
  received as SysEx drops its mod data, even from the same build; its
  stock settings load as usual.
- **Freed bits** (a field a build dropped) are not cleared on save; no other
  field is placed there until the scope's generation is bumped, which turns
  the old data to zeros anyway, and the field takes them back, with its
  values, if its mod returns.
- **Pattern tracks** are limited to 16 bits each: three bytes a track would
  not fit in the store.
- **Sounds**: 56 bits, set by the stored sound's spare bytes, 49 for mods
  once an `"lfo"` parameter is there (`core_lfo_dst`, below). The four
  aftertouch routes' low bytes are free in a live sound too, but there is
  no stored byte left to keep them in.
- **voice-dac** (rytm2_mods) hooks the same velocity-route sites itself
  and so does not combine with 0.3; moved onto mod storage, its route bytes
  are sound fields.
- **Projects saved before OS 1.70** are not supported.
- **Patterns copied by the SysEx project commands** between stored patterns
  (in one project or two), swapped, or written into one from a received
  record don't take their pattern-track and pattern fields with them: those
  are kept by pattern slot in the tagged store. Core clears the target
  slot's fields instead, so the pattern loads with its mods' defaults, as a
  pattern received as a SysEx dump does. A target project saved with another
  mod layout keeps its store as it is.

## The project save (0.10)

From 0.10 core calls the mods' `ev_project_save` handlers,
`void f(unsigned pre, unsigned how)`, before (`pre` 1) and after (`pre` 0)
every whole save of the live project to a +Drive slot. On 1.74 all of them
end in one routine, 0x400b07a4 (project model, slot, progress), the one that
holds the file save site above: it makes the slot the active one, serializes
the live project into the slot's image, writes the image to the +Drive
(0x40034e98) and clears the modified mark. Core takes its first
instructions (`jmp`, `st_proj_save` in `store.c`, the displaced ones in
`store.s`). Two jobs call it:

- **Project Save** (0x40052f06, queued by 0x40052908, which shows SAVING
  and sets the name): every save the front panel starts goes through
  0x4005417e, which checks write protection and asks OVERWRITE first: SAVE
  PROJECT, SAVE PROJECT AS, the project manager's saves and SAVE ... BEFORE
  LOADING.
- **Project Load** (0x40052fb0): LOAD of an empty slot, which runs CREATE
  NEW (0x400b3bd6, so `ev_project` with `how` 0 first) and then writes the
  new project into the slot.

`how` holds the kind in bits 0..7: `CORE_SAVE_SAME` (1) when the slot is
the active one, `CORE_SAVE_OTHER` (2) when it isn't (SAVE PROJECT AS to
another slot, or a project that has no slot yet), `CORE_SAVE_NEW` (3) for
the empty slot's LOAD (told by the call's return address, 0x400530e6). The
slot is in bits 8..15, 0..127 (the number the screen shows, less one; 255 when stock has none), and the call after has
`CORE_SAVE_FAILED` (bit 16) set when the save failed. A field set with
`core_store_set` in the call before is in the saved copy: the serializer
reads the live homes, and a whole save copies the stored project's header
and project data into the image (`st_pat_save`). So a SAVE PROJECT AS
copy can be given its own project-scope value while the slot it came from
keeps the old one on the +Drive.

Both calls come from the save's job, not a UI tick, with the save screen
up. A handler keeps them short, starts no load or save, and leaves MIDI or
USB work to its next `ev_tick`. It doesn't call `core_project_edited`
there: the save clears the modified mark after the call before.

Not covered (no event): a project received over SysEx or a Transfer file
load written into a slot, CLEAR and INIT NEW on the project manager (they
change a slot without the live project), and the stored project's own
writes outside a save (the "Write project MRAM" job, 0x400a1058, and the
boot's and reset's copies at 0x400fb31a and 0x400fb36c, all from the live
project into the stored one at 0x405c8f20). The "Project::updateMirror"
job (0x400ae2da) serializes the live project into a mirror buffer and is
no save either.

## Parameter pages (0.4, 0.6)

`pages.s` takes the first instructions of the four routines every parameter
page goes through and hands each call to the mods' entries in `core_pages`
and `core_params` before stock (docs/ADAPTING.md, "Parameter pages (core-ar2
0.4, Analog Rytm MKII)"; the SDK header is `analog-rytm-mk2/pages.h`). Each
stub runs the instructions its jump displaced and resumes after them, so
deeper hooks in these routines (filter-hz's text, ctrl-all's turn) are
untouched:

| routine | site (1.74) | displaced | resumes |
|---|---|---|---|
| page_info | 0x400ff5e0 | `moveq #11,%d1; movel %sp@(4),%d0` | 0x400ff5e6 |
| page_get_value | 0x40038462 | `lea %sp@(-12),%sp; moveml %d2-%d3/%a2,%sp@` | 0x4003846a |
| param_apply_delta | 0x400378a6 | the same | 0x400378ae |
| param_value_text | 0x400a864c | `lea %sp@(-20),%sp; moveml %d2-%d4/%a2-%a3,%sp@` | 0x400a8654 |

A turn a mod takes is followed by core's call to the view's redraw
(0x40078580), so the mod's own value shows at once.

From 0.6 page_info asks `core_page_fns` first: `{page, info}`, where
`info(page)` returns the `core_pages` entry to answer, or 0 to pass on to
`core_pages` and stock. A page whose knobs change with the selected sound
uses it (voice-dac 1.4's DAC FILTER leaves RES empty for LP1 and HP1, and
FRQ and RES with TYP OFF). Additive: a build with no entries in it behaves
as 0.5.

The page keys' lists: each view's constructor passes its list to a setter
(0x401a1e46) with `moveq #n,%d1; movel %d1,%sp@-; movel #list,%d0`, ten
times in one routine. Core takes those three instructions per view and
passes a list of its own instead (`view_list`): stock's pages, then the
`core_view_pages` entries for that view, in order. The view keeps a copy
as a vector at +0x7c, the selected index at +0x8c.

The page key's step (`core_cycle`, at 0x4003ab86 over the index's
`remsl`, its store and the invalidate) skips a page whose entry's `shown`
answers 0, then pushes the new page's title to the header as stock's
page_view_activate does. The view is told by its copy of the list: the
first of core's ten lists with the same pages. The FX track's page code
asked a view shown again to go back to its first page (0x400cbd3e, a
`beqs` around that call); core makes it a `bras`, so FX views keep their
page as the voice track's do. An entry naming a stock page with a `shown`
gives it that `shown`; the SAMPLE view's draw (vtable 0x401e3420 +0x10)
first leaves a page gone away (view.c).

| view | site (1.74) | stock pages |
|---|---|---|
| SRC | 0x400caf04 | 0 |
| SAMPLE | 0x400caf7e | 4, 5 |
| FILTER | 0x400cafee | 6 |
| AMP | 0x400cb040 | 7 |
| LFO | 0x400cb096 | 3 |
| DELAY | 0x400cb0e8 | 8 |
| REVERB | 0x400cb144 | 9 |
| DIST | 0x400cb196 | 10 |
| COMP | 0x400cb1ee | 11 |
| FX LFO | 0x400cb25a | 3 |

**Breaking change.** Mods built for 0.3 that jumped from these entries
themselves (rytm2_mods v1.2's lfo-rnd, voice-dac, euclid-accents,
velocity-humanise), or that patch a page key's list (also comp-preview
1.0), overlap core's sites and are refused at link; their 0.4 versions
contribute entries instead. Mods that hook the page key's step or the COMP
view's set-page slot themselves (lfo-rnd 1.2's and voice-dac 1.3's first
builds, comp-preview 1.1's) overlap them too. `core_view_pages` entries have three fields, so a mod built with the
two-field entry of the first 0.4 test builds must be rebuilt.

## The audio load (0.4)

`load.s` subscribes core to its own `ev_render_in` (order 0) and
`ev_render_out` (order 100) and reads DMA timer 0's counter at each:
`core_audio_load` is the last block's time as a share of the block, in
256ths (`analog-rytm-mk2/load.h`). Mods with work that does not change the
sound skip it while the load is high (comp-preview's estimate, above 95%).
On a unit (cpu-probe, 21 Oct 2026, a pattern playing): stock with core alone
averaged 78-80% of the time in the interrupt and peaked at 82-84%; all
eleven rytm2_mods mods and duck added 1 to 2 points; fx-sends' chorus about
5; comp-preview's estimate 4 to 5; with voice-dac's DAC SUM on as well, the
peak reached 95%, with no audible artefacts. The 100% that cpu-probe's CPU
reading touches in that case is the whole processor, the interface's tasks
included: they get less idle time, not less than they need (the knobs keep
responding). The guard is a ceiling for heavier builds: at these loads it
rarely engages (92%, a 94% peak).

## Machines (0.5)

`machines.c` lets a mod add a machine in one of the hidden slots 34..52
(docs/ADAPTING.md, "Machines (core-ar2 0.5, Analog Rytm MKII)"; SDK header
`analog-rytm-mk2/machines.h`). The OS keeps its machines in three
arrays indexed by the machine's number (names at 0x401bf254, home track and
voice mask at 0x401bf42c, the engine at 0x402906dc, 1.74's data) and in
the parameter records each machine owns. Stock hides 34..52
with a voice mask of 0. From `.boot` (core.s's `BOOT_INIT`), before the OS
reads any of it, `core_boot_init` writes each `core_machines` entry's engine,
home track, voices and names into the arrays, and its knobs' names, ranges
and defaults into the slot's records; a +Drive entry after `ev_boot_drive`,
then the project loads again. The OS lists, stores and maps it as its own. elekloader names an entry's slot as the resource
`machine:<n>` (`slot_claims`), so two mods taking one slot are refused.

Slots 44..52 (the TEST machines) are offered too ("Machine slots 44..52
and the trig getters (0.13)" below). A kit saved with an added machine
loads on a build without the mod with that track's machine set to DISABLE,
as stock does for a machine its voice may not run (checked on a unit, below).

`examples/machine-ar2` is the smallest machine: BD COPY in slot 36, which
runs BD CLASSIC with BD CLASSIC's knobs.

## Machine slots 44..52 and the trig getters (0.13)

**The slots.** `SLOT_LAST` is 52, so a mod may take any of 34..52; the
profile's `slot_claims` already covered 0..53. The TEST machines' records
(408..460) have no MIDI: +0x18 and +0x1c are -1. For each record a mod
knob uses in 44..52, `core_boot_init` copies +0x18 (CC 16 + k in the high
half, LSB 0xffff) and +0x1c (NRPN 1:k, `1 << 7 | k`) from slot 35's record
at the same sound index, which carries what 34..42 carry. Stock builds its
CC map (`0x413dd3b4 + 32 m`, one record id per CC 16..23) from the records
after core's writes. +0x20 is 0 on every hidden record, 34..43 included,
so it is not written. The TEST machines have fewer records (machines.h),
and they also
have +0x24 = 0, where 34..42 and every public machine record have 0x600,
the list kinds that make a record an LFO, velocity and aftertouch
destination; core copies it from slot 35's record only for an entry
flagged `CORE_MACHINE_DESTS` (machines.c).

**The trig getters.** `ENGINES[s]` is core's trampoline for slot s (one
per slot, 19), which latches, for the voice v it is called with, the
owner track t = `0x40291138[v]` (bytes), whether the trig state
`0x8000e508 + 4t` is 1 (trig; 2 is release), and the velocity word
`0x800067c4 + 2t`, then calls the mod's engine. The audio interrupt's trig
intake runs before the per-voice engine calls,
so the latch holds this block's trig. `core_voice_trigged(v)` and
`core_voice_velocity(v)` read the latch: plain reads, for the engine's own
voice.

A knob on a record that is 14-bit in stock (BD TEST's TUNE2) shows
whole values but its engine word keeps a fraction: read the high byte for
the display value.

## TEST slots: knob order and knob looks (0.15)

The SRC page table `0x40288028 + 0x24 m` (name, ids on A..H) places
records on knobs: LEV on H, but on A for TEST machines, whose order core
makes public when a mod fills one (`place_knobs`). Their UI records
(0x401a7622) are the tests'; `CORE_MACHINE_LOOKS` replaces them (looks.c).

## Stock engines, trig sounds, core_param_set (0.15)

machines.c (stock engines and knob defaults) and sound.c, sound.s (the
sound a trig plays, `core_param_set`) carry the 1.74 addresses; machines.h
the calls.

## The OS upgrade's restart (0.7)

When the unit has written a new OS (from Transfer, or any host's OS upgrade),
stock 1.74 shows SUCCESS! REBOOTING, waits 3 s, masks every interrupt
(`move #0x2700,sr` at 0x4009f4ec) and calls 0x40001bce, which waits for its
serial output to drain: while bytes are pending behind the panel link's DMA
(0x413da6bc), then while the UART queue holds bytes (0x413da6cc), then for
the UART to be empty. Only the DMA's and the UART's interrupts move those
counts on. If the panel task queued bytes while a panel DMA was still running,
just before the mask, they are never sent and the unit stays on SUCCESS!
REBOOTING until it is switched off. The new OS is already written, so it
boots then. Nothing the host does or stops doing changes this: it happens
with no traffic at all after the upgrade's last message.

`finish.s` takes that site: `core_finish_drain` masks interrupts only once
nothing is pending, unmasking again to let the interrupts send what was
queued, then calls 0x40001bce as stock does, with interrupts masked. It runs
only when a build on this core is the OS being replaced, so it protects the
upgrade away from a custom build (to stock, or to another build), not one
away from stock. The addresses come from `mod.json` (`FINISH_PANEL`,
`FINISH_UART`, `FINISH_DRAIN`); core-a4mk2 0.4 uses the same file with the
A4's.

In analog-emu (25 Oct 2026) builds without it hung 5 of 15 upgrades, with
it 0 of 15; with the panel link paced as the unit's, none of 30 hung. On a unit (25 Oct 2026), the flashes away
from builds on this core (to other builds and to stock, five flashes)
restarted in 15 s, and on an Analog Four MKII a flash from core 0.4
back to stock 1.56 restarted in 21 s: no proof the hang is gone, only
that the routine does no harm.

## Restarts (0.18)

`core_restart`, `core_restart_now` and `core_project_keep`: `restart.s`'s
comments, `analog-rytm-mk2/system.h`.

## The USB-MIDI sender's wrap (0.19)

`usbring.c`'s comments.

## Lockable parameters (0.8)

The first part of the lock service (docs/ADAPTING.md, "Lockable parameters
(core-ar2 0.8, Analog Rytm MKII)"). A sound field declared `"lock": true`
gets a lock code (42..127) from the lockfile; the linker writes `{field,
code}` into `core_lock_codes`, with 0x100 set in the code of a field also
declared `"lfo": true`, and the mod adds `{field, id, min, max, short name,
name, category}` to `core_lock_params`. A parameter without `"lfo"` is lockable only:
none of the LFO sites below take it (an NRPN 1:35 that sets its code shows
ERR and modulates nothing). Core gives each LFO parameter a
**pseudo id**, 469 + code - 42, above stock's 469 records: the LFO
destination list holds parameter ids and turns them back into a sound slot
and names, and the code is the slot, so the LFO's DST byte holds it.

| site | 1.74 | what |
|---|---|---|
| LFO apply | 0x4009eac0 (`jmp`, 10 B) | stock skips a slot above 41; core keeps the track's code and the offset stock would add (`core_lfo_offset`), and clears the code for a stock slot |
| id to slot | 0x40006ea8 (`jmp`) | a pseudo id's slot is its code; the sound setter then rejects it (slot above 41), as for any stock id it can't set |
| slot to id | sound vtable +76, 0x401dce70 (`ptr`) | a slot with a code gives its pseudo id, so the DST value and the menu's cursor find it |
| sound edit's write | 0x400bd412 (`jmp`, store.c, `st_sound_through`, 0.9) | stock writes each sound edit into the stored copy at once, the DST byte through 0x40007602, which `core_code_id` passes for 42..127 (for the scene and performance entries), so a code reached the stored byte (0.8: after a power-off it loaded as 0xfb, on core and on stock). After stock's write, a code in the stored byte becomes 41 (None) and goes into `core_lfo_dst` of the live sound the stored one is kept from; a stock destination clears it |
| sound save, load | 0x4000843a, 0x400081f6 (store.c, `st_sound_save`, `st_sound_load`) | stock saves the LFO's destination (live sound +28, a slot) as the stored sound's +100 through a table of its 42 parameters (0x401c5c7c) and loads it through the inverse (0x401c5d24), which have no entry for a code: a code would come back as a stock parameter (42 as FIN). Core keeps the code, less 41, in its sound field `core_lfo_dst` (7 bits, placed by the linker for an `"lfo"` field, or at boot for a +Drive one) and writes 41 into the stored byte, stock's own None (META:None, slot 0): stock, or a build that does not know the code, loads that LFO with no destination, and stock's saves keep it so. Neither table has a bound: a slot above 41 that stock saves comes back as one of its parameters (64, as 42 loads, as ACC, 39), so on load a slot of 42..127 that `core_lfo_dst` did not give (a sound from stock or another layout) is set to None |
| list end | 0x400aa31e (`jmp`) | the destination list builder (0x400aa280) appends the pseudo ids for a sound's set (one whose +76 is core's), in the LFO's list (kind 0x600) only: the velocity and aftertouch lists (0x200) index the audio side's parameter table by code, where a code above 41 is another track's parameter. Each follows its category's last entry (owner name: 0x40007296(0x40006eca(id))) |
| menu label | 0x4004a7e8 (`jmp`) | the category (at most 4 characters; `MOD` when there is none), a colon and the name, through stock's `%.16s:%.32s` |
| DST value | 0x400ffab2 (`jmp`) | the short name |
| randomize | 0x400aa32a (`jmp`) | one parameter's randomize (vtable +28 of every set, and RANDOMIZE PAGE's per knob): a parameter's page knob gets a random value in its range, in the set's sound (its object +24, vtable +40) |
| reload | 0x400af32c (`jmp`) | RELOAD PAGE's copy: after stock's, each parameter's knob takes its value from the track's sound in the current kit's saved copy (live kits +0x4f180) |
| knob label | 0x40037c1a, 0x40037d42, 0x400d37fa (`jsr`) | the calls of 0x400a9000 (a record's label, +0x30) in the page's two knob draws and the knob's pop-up: a parameter's page knob shows its short name |
| knob name | 0x4003a1c6, 0x4003a8d6 (`jsr`) | the calls of 0x400a9022 (a record's name, +0x28) in the header's pop-up as a knob turns: a parameter's page knob shows its name there, not the borrowed record's ERROR |
| value text | param_value_text, 0x400a864c (pages.s) | after every `core_params` text entry passed: a parameter's page knob, whose value stock would check against the borrowed record and write as ERR (as it does with a trig held), shows its value (with a trig held its lock's) as a number |

The step, the validity check, page turns and RANDOMIZE on DST follow from
the list, with no sites of their own. Flags need none: pseudo ids read
record 0, as stock's ids above 468 do, and the list builder's mask check is
skipped for them. Randomize, reload and the label leave a knob to stock whenever stock's
sound setter would take its id (a stock slot, and a common parameter or the
sound's machine's).

A call to a stock routine that returns a pointer is typed as returning a
number: stock returns it in `%d0`, and gcc reads a returned pointer from
`%a0`.

## Mod p-locks (0.8)

The second part of the lock service (docs/ADAPTING.md, "Mod p-locks
(core-ar2 0.8, Analog Rytm MKII)"): a lockable parameter is p-locked like a
stock one, with a trig held and its page knob turned, or by live
recording (its knob turned, or its NRPN or CC received, while live
recording runs), and the mod reads the playing trig's value with
`core_lock_value(track, field)`.

A pattern keeps its p-locks in a pool of 72 rows of 66 bytes, `[code]
[track][64 step bytes]`; stock's codes are 0..41, a mod parameter's row
carries its lock code (42..127). Stock only stores the rows: it edits and
plays a live lock store, an 88-byte record per step (42 lock words and a
count, no room for more), and rebuilds the rows from it, dropping codes it
doesn't know. So core keeps the mod locks itself, in a ledger on the heap:
`{step record's address, code, value}`, sorted by address. Stock moves step
records with memcpy and clears them with a few routines, so the ledger
follows them by address, wherever they go: a whole pattern, a track, a
page or a trig, to and from the clipboards and the undo buffers, and a
trig shift's swap. After a change to a live pattern's mod locks, core
writes them into the stored pattern as rows, as stock's rebuild would.

| site | 1.74 | what |
|---|---|---|
| memcpy | 0x40098bc0 (`jmp`) | a copy of 88 bytes or more: the mod locks of the step records copied go with them, and those it overwrote go (pattern switch, SAVE and RELOAD PATTERN and TRACK, copy, paste and undo of a pattern, track or page, trig shift) |
| memset, operator new | 0x40098c08, 0x40082a40, 0x40082a46 (`jmp`) | the mod locks in the block go (none are left in memory given out afresh) |
| track clear | 0x4001197c (`jmp`) | the track's 64 step records' mod locks go |
| step clear | 0x400ac86e (`jmp`) | after stock, the step's mod locks go (trig lock clear, page clear, a paste's target) |
| trig copy, Euclid convert | 0x400c4d62, 0x400c3eb0 (`jmp`) | after stock lists a step's locks as `{value, code, fine}` for a paste, core lists its mod locks |
| lock set | 0x400c058c (`jmp`) | a listed lock with a code above 41, as a paste sets it, is a mod lock |
| row load | 0x40008f98 (`jmp`) | after stock, the rows with codes 42..127 and a track below 13 become the lock store's mod locks |
| rebuild | 0x40009216 (`jmp`) | after stock's rows, the lock store's mod locks as rows, in code then track order, while fewer than 71 rows are used, so stock's locks always fit first |
| trig locks | 0x4009a954 (`jmp`) | after stock reads a trig's locks, core notes that trig's mod locks for its track (`core_lock_value`), clearing only the codes the track's last trig set; they stay through STOP and a pattern or kit change until the track's next trig, as stock's do, and a project load or CREATE NEW (`st_proj_load`, `st_proj_init`) clears every track's, as stock does at CREATE NEW |
| lock get, set, clear, turn | sound set vtable +60..+72, 0x401dce60..0x401dce6c (`ptr`) | a mod parameter's knob (its page id) with a trig held: the lock goes into the ledger; any other id goes to stock's routine |
| dump out | 0x4000eff2 (`jsr`) | stock's pattern save into a SysEx dump's buffer, then a marker row for its mod rows (code 127, track 0xfe, the layout ID), or, with no free row, no mod rows |
| dump in | 0x4000d79c (`jmp`) | a received pattern, once stock has checked it: its mod rows stay only with a marker holding this build's own layout ID; the marker goes |

Pattern init (`st_pat_init`, Mod storage) also clears the pattern's mod
locks, and a project load whose image's layout ID this build doesn't read
(`st_proj_load`) drops every pattern's: codes are a build's, from its
lockfile. A set or turn takes whole steps, starting a turn from the sound's
value; values are clamped to the parameter's `min..max` and to 16383. A
parameter above 127 (`core_lock_shift`) takes two rows per track, as stock's
fine locks do: bits 13..7 in a row with its code and track, bits 6..0 in a
row with its code and the track + 0x40; core places both or neither, and
loads a first row without its second as the value's bits 13..7. A new row
is refused, as stock refuses one, when 71 rows (two, for a parameter above
127) would be in use. The
ledger holds 16,384 locks at most (all patterns, clipboards and undo
buffers together); a copy that would pass that drops the locks it copies.

Checked in the emulator (dtboot, OS 1.74, `examples/lock-check-ar2` 1.1,
25 Oct 2026), with locks on steps 1 and 6 of track 1 in A01: a hold and a
knob turn makes the row; the trig plays its value; trig copy and paste
(step 1 to 9) carries the lock, and the trig's lock clear removes it; page
clear removes both and its undo brings them back; so do track clear and
its undo, and a track copy, clear and paste; trig shift right twice moves
them to steps 3 and 8, left once to 16 and 5 (wrapping); pattern clear and
its undo; a pattern copy into A03 gives A03's stored pattern the row; after
a power cycle with no save the pattern plays the lock (again on 26 Oct, after
a fix: 0.8's layout check in `st_proj_load` read the ID's bytes wrongly and
dropped every mod lock at each project load and boot). A SysEx dump of A01
carries the mod row and the marker; sent back into A03 it keeps the row
(and not the marker), and with the marker's ID changed or with no marker
A03 gets no mod row. In the audio interrupt (26 Oct, timed with DMA timer
0 in a debug build, A01 playing with its two locks): noting a trig's mod
locks takes at most 70 timer ticks of the 88,010 between audio blocks,
0.08% a trig (503, 0.6%, before it cleared only the codes the last trig
set), so 12 tracks trigging in one block add under 1%. A project saved
as 003 (SAVE PROJECT AS) and loaded back, after another project and after a
project stock 1.74 created (CREATE NEW, so with no layout ID, which booted
on 0.8 with no mod data), brings back the fine rows of C, the sound's mod
fields and a performance depth of C (26 Oct). Euclid's convert (PL1 4,
TRO +1, EUC turned off with FUNC held) treats C's two rows as it treats a
stock filter lock on the same steps: step 1's move to step 2, and step 5's
go, as the stock lock on steps 5 and 9 goes (26 Oct). Not on a unit.

## Mod scene and performance locks (0.8)

The third part of the lock service (docs/ADAPTING.md, "Mod scene and
performance locks (core-ar2 0.8, Analog Rytm MKII)"). A kit keeps its scene
locks and its performance locks in two lists of 48 entries, `{value (8.8),
track, code, scene or performance}` (the kit +2190 and +1950), edited
through an object per list (vtables 0x401df974 and 0x401ddfe8: +20 set, +24
get, +28 has, +32 relative). A mod parameter's lock is an entry with its
lock code, so it shares the 48 with stock's, and copy, paste, clear and the
kit's copies take it as they take stock's. Mods read it with
`core_scene_value(track, field)` and `core_perf_offset(track, field)`.

| site | 1.74 | what |
|---|---|---|
| knob turn, push | 0x400385f8, 0x400387ba (`jmp`) | a parameter view's turn and push: with a scene's or a performance's pad held, a mod parameter's knob (its page id, where stock doesn't take the id for the track's sound) sets its entry: a scene's from the sound's value, a performance's depth from 0, whole (coarse) steps, clamped to `min..max` (a depth to ±127 steps); stock refuses the id there |
| knob value | page_get_value, 0x40038462 (pages.s) | before the mods' `get`: with a scene's or a performance's pad held, a mod parameter's knob shows its entry there (a scene's lock, a performance's depth; with no entry, a scene's knob the sound's value and a performance's 0), as stock's knobs do; the mod's `get` would show the sound's value |
| performance build, scene build | 0x4011f744, 0x4011f844 (`jsr`) | the audio side's lists index a parameter table by track × 42 + 26 + code, so an entry with a code above 41 would write another track's parameter: core gives it track 0xff, and stock takes it as an empty entry (the dummy index 25) |
| code to file, file to code | 0x40007602, 0x400075c8 (`jmp`) | a kit file stores each entry's code as a parameter number (0..41 both ways, a permutation); a drum track's 42..127 stays itself, so a saved kit keeps its mod entries |
| kit dump | 0x4000f2a2 (`jsr`) | stock's kit save into a SysEx dump's buffer, then an empty entry (`00 ff 00 00`) in place of each mod entry |

A kit loaded from an image whose layout ID this build doesn't read
(`st_kit_load`, Mod storage; a received kit dump goes through it too)
loses its mod entries, emptied as stock empties one. `core_scene_value` reads the kit the
audio side plays (SRAM 0x800067b8) and its active scene (+2430);
`core_perf_offset` adds each matching performance's depth times its pad's
pressure (SRAM 0x8000f774 + 2 × the performance, 0..0x7f00), a fraction of
0x8000, as stock's frame adds a performance's to a stock parameter, and is 0
while stock skips the performances (SRAM 0x8000ed74).

Checked in the emulator (dtboot, OS 1.74, `examples/lock-check-ar2` 1.2,
25 Oct 2026), on knob A of the LOCK CHECK page, track 1: scene mode, BD
pad, SCNE held into scene edit, the pad held and the knob turned 20 steps
gives a scene entry (code 42, value 20), and the third bar shows 20 with
the scene active; the entry is still there after a power cycle with no
save; the SRAM scene table holds the dummy index for it where stock would
write index 68 (track 2's first parameter). A kit saved (YES + PLAY MODE)
and dumped (kit request, ID 0x62) carries an empty entry in its place. In
performance edit on the SD pad the knob sets a depth (18) on performance
2; the performance table holds the dummy index for it; with the pad's
pressure at full (CC 36 on the PERF channel, as the emulator's pads send no
pressure) the bar shows 17. The LFO destination list ends with the two
lock-check parameters (ids 469, 470), read from memory after the list
build. Not checked: the velocity and aftertouch lists without them (the
emulator didn't open their parameter choice; the list kind, 0x200, is read
from the code), a scene entry through a project's save and load (a
performance entry of C comes back, above). A kit dump
(26 Oct, lock-check 1.3, C at 900 on track 1, the kit saved) carries the
sounds' mod fields as saved (`001c20` and the layout ID); sent back with
kit 6 as its target it gives stored kit 6 the same fields, and its scene
and performance entries come in empty, as they go out. Not on a unit.

The knob's value with a pad held (26 Oct, lock-check 1.3, panel keys): on
LOCK CHECK's knob A, PERF + SD held and the knob turned shows the depth it
sets (10), and SCNE + BD the scene's lock (11). With no pad held the knob
shows the sound's value, and with a trig held its lock (7). The Rytm takes
a pad pressed within about 0.15 s of PERF or SCNE as a plain press, so
the turn then edits the sound's value instead. LOCK CHECK's bars cover the
bottom rows, where stock draws the SCENE and PERF bar.

## Mod parameters on MIDI (0.8)

The fourth part of the lock service (docs/ADAPTING.md, "Mod parameters on
MIDI (core-ar2 0.8, Analog Rytm MKII)", in `midi.c` and `midi.s`). Stock's
NRPNs for a track's sound use MSBs 0..3; a mod parameter is NRPN MSB 4, LSB
its lock code - 42, its value in the data entry MSB. On a track's channel
stock maps no parameter to 33 CCs (its CC tables, 0x413dc2d8 and the
machines' 0x413dd3b4, read from memory after boot, hold 0 for them) and
leaves them out of the performances' 12 (0x401de1f4, which every track's
channel answers): 8, 9, 48..63, 65..69, 84, 85, 110..116, 119. The
lockfile gives them to fields declared `"cc": true`, in that order, and
keeps each with its field whatever its code; the linker hands core the
table `core_lock_ccs`, `{field descriptor, CC}`.

| site | 1.74 | what |
|---|---|---|
| NRPN in | 0x400b2b26 (`jmp`) | a track's NRPN in (obj, nrpn, value, track, flag), the track's channel's and the auto channel's: an NRPN of MSB 4 on a drum track is core's, which sets the parameter in the track's sound of the current kit, clamped to `min..max` (an LSB with no parameter is dropped); any other goes on to stock |
| CC in | 0x400b0544 (`jmp`) | a track's CC in (obj, cc, value, track, flag): a CC in `core_lock_ccs` whose field has a parameter is core's, set as above; any other goes on to stock |
| live record | `core_lock_record` (rows.c), from the NRPN and CC in above and `core_param_delta` | while live recording runs (0x40036370), the value a mod parameter's knob or MIDI gives the sound is locked on the step the track plays, as stock's live record (0x400af762) finds it, with a lock trig added to a step without a trig |
| knob out | `core_param_delta` (pages.s) | after a mod's `delta` takes a turn of a lockable parameter's knob, core sends it as stock's parameter out (0x400a9754) sends a stock one: only while PARAM OUTPUT is on (MIDI CONFIG +160, 0x400b56c0), as an NRPN (+112 = 0, 0x40085962) or a CC (+112 = 1, 0x4008591a; none for a field without a CC), on the channel stock's 0x400a9844 gives |

Checked in the emulator (dtboot, OS 1.74, `examples/lock-check-ar2` 1.2,
26 Oct 2026), on the LOCK CHECK page: NRPN 4:0 value 100 on channel 1 turns
knob A to 100, and value 16 on the auto channel (14) to 16; NRPN 4:5 (no
parameter) changes nothing; a stock NRPN (LFO SPEED, 1:32) still sets its
knob; CC 8 value 100 on channel 1 turns knob A to 100. With PARAM OUTPUT on
(written into the MIDI CONFIG, since this card's globals have it off and
set to CC), three steps of knob A send `BD 63 04 BD 62 00 BD 06 65 BD 26 00`
and the next two values as NRPN, as a stock LFO knob's turn sends `BD 63 01
BD 62 20 BD 06 71 BD 26 00`, and `BD 08 65 BD 08 66 BD 08 67` as CC. With
the CCs from the lockfile (lock-check 1.3: A CC 8, C CC 9), CC 9 value 100
sets C to 800 (its coarse step) and knob B sends `BD 09 64` as CC. On 26
Oct (lock-check 1.3): NRPN 4:1 with 15, 100 or 127 sets B to 15, and NRPN
4:2 with 16383 sets C to 1000; with a trig held, or a scene's or a
performance's pad held, knob A sends nothing, as a stock knob sends
nothing there. In live recording, 150 turns of knob A over a bar lock all
16 steps, as a stock knob's do (stock's SRC TUN, the same turns), and CC 8
and CC 9 lock A and C (two rows) on the steps playing as they arrive, as
CC 16 locks stock's TUN; the same turns and CCs while playing without
recording, or in grid recording, lock nothing. On a unit (26 Oct 2026)
knob turns and CC 8 while live recording locked steps 3, 7, 11 and 15, and
the same while only playing locked none.

Values above 127 (0.8) follow stock's fine parameters: a p-lock (two rows,
above) and an NRPN (both data bytes) hold the whole value, up to 16383; a
scene lock, a performance depth and a CC hold its coarse step,
`value >> core_lock_shift`, the shift that brings `max` into 0..127, since a
kit's file keeps only an entry's high byte. Checked in the emulator
(`examples/lock-check-ar2` 1.3, LOCK CHECK C, 0..1000, on knob B, 26 Oct
2026): NRPN 4:2 with 7, 4 sets C to 900, and a turn sends 904 back as
`... 06 07 26 08`; a trig held and knob B turned locks 901 as two rows
(`2c 00 07`, `2c 40 05`), and the trig plays 901 (`core_lock_value`); a
power cycle with no save keeps both rows and the lock plays; a scene lock
from 900 turned 20 steps stops at the coarse 125 (`7d` in the entry, 1000).
A SysEx dump of the pattern carries both rows, and sent into A03 it gives
A03's stored pattern both; a trig copy of step 1 onto step 5 copies both
rows; in performance edit knob B gives C a depth of 19 coarse steps (entry
`13 00 00 2c 01`). Not checked: the value C plays with that performance's
pad pressed (no bar shows C).

## The smoothed value (0.9)

`smooth.c`, with no sites of its own (docs/ADAPTING.md, "The smoothed
value (core-ar2 0.9, Analog Rytm MKII)"). `core_param_value(track, field)`
follows stock's order in the audio interrupt: the target (the sound in the
kit at 0x800067b8, then `core_lock_value`, then `core_scene_value`) through
stock's one-pole, s = 0x03d7 t + 0x7c29 s over 0x8000 a block (0x40120d26),
then `core_perf_offset` (0x40120fde) and `core_lfo_offset` (0x4012101a,
scaled by `(max - min) / 127`, or as it is with `core_param_value_ex`'s
`CORE_PARAM_LFO_RAW`), clamped to `min..max`, in 8.8.

It is lazy: per track and smoothed parameter, core keeps the value (16.16)
and the block it was stepped to, and a call steps it k blocks at once,
s = t + (s - t) 0.97^k, from a table of 0.97^k in Q15 (k ≥ 256 in steps of
255). The block count, `core_block`, is load.s's: core's `ev_render_in`
adds one before any mod's handler. The state is 13 tracks × 32 parameters
× 8 bytes (3.3 KB of .bss); a field declared `"smooth": false` (0x200 in
`core_lock_codes`) takes no slot and jumps. `core_perf_offset` returns 0
without walking the kit's 48 entries while no performance's pressure is
above 0.

From 0.10 a read looks up only the field's code, through an open hash made
once (lock.c), and keeps everything else it needs of the code in a table
made on the first read: the range, the smoother's slot, the LFO and route
flags, and where the field's bits are in a sound or kit (read without
`core_store_get`'s interrupt mask: the audio interrupt isn't interrupted by
a field's writer, which masks interrupts itself). Like stock, which works
its parameters out once a block, it reads the audio side's state once a
block, on the block's first read: the kit the audio side plays, whether a
performance's pad is pressed (the pressures a word at a time), and per
track whether any of its 8 routes points at a mod parameter. The scene's
list, the performances and the routes are then asked by the code
(`core_scene_value_in`, `core_perf_offset_in`, `core_mod_offset_code`)
only when they can add something. `core_param_handle(field)` gives the
code as a handle, `core_param_value_h(track, handle, flags)` reads by
it, and `core_param_values(track, handles, n, flags, out)` reads several
parameters of one track with the track's checks, the block's state and
the sound found once. `core_store_get` reads a field a byte at a time (a bit at a time
before). The values are 0.9's: lock-check 1.10's ring gives the same A, B,
C, A's and C's sound values, p-lock, scene lock, LFO and performance
offsets under both, after NRPNs set A, B and C and with the LFO's
destination on A (emulator, 5 Nov 2026). The three reads a block cost
1,828 DMA timer ticks on average under 0.9's code and about 480 under
0.10's (609 and about 160 a read; a call that returns at once costs 39),
and 366 as one `core_param_values` call (122 a read). Most of what
was saved is the routes' walk: lock-check's A and C are `"mod": true`, and
each of their reads walked the track's 8 routes. On a unit (T126, 5 Nov
2026, lock-check 1.11): the same values, the batch read never differed
from the single reads, and a read cost 733 ticks one at a time and 324 in
a call of three (the unit's timer counts differently from the emulator's,
so compare only within one machine). On the unit a block is 1/1,500 s
(the block count against the dumps' times, T127) and DMA timer 0 counts
about 88,000 ticks in one (above), so a read costs about 0.86% of a block
one at a time and 0.37% in a call of three; a mod that reads 14 a block
spends about 12% one at a time. Read several parameters of a track with
`core_param_values`.
## Velocity and aftertouch destinations (0.9)

`routes.c` and `routes.s`, three sites (docs/ADAPTING.md, "Lockable
parameters", Velocity and aftertouch destination; the trace is the
knowledge base's core-ar2 0.9 note). A lockable field declared `"mod":
true` has 0x400 in its code in `core_lock_codes`.

- **The lists.** VELOCITY MOD and AFTERTOUCH are built by the destination
  list builder (0x400aa280) with kind 0x200, the LFO's with 0x600.
  `core_dst_list_end` (lock.s) appends the LFO destinations when 0x400 is
  set and, from 0.9, the `"mod"` ones when only 0x200 is; their pseudo ids,
  names and slot (the code) are lock.c's, as for the LFO. The views draw a
  route's knob from the id's record (0x4004b7f2: record 0, ERR, for an id
  above 468); `core_route_label` (0x4004b81a) gives a pseudo id's knob its
  category (MOD when it has none) and short name instead.
- **Save and load.** A route's destination byte goes through 0x40007602 on
  save and 0x400075c8 on load with track 0, which 0.8's `core_code_id` and
  `core_id_code` already pass for 42..127: the code stays itself with no
  further site. After a sound's load (store.c), `core_routes_load` makes a
  route to a code above 41 that is not a `"mod"` parameter of this build,
  or any in a sound of another layout, code 0 with amount 0, keeping a
  velocity route's amount low byte (route.s, mod storage).
- **The apply.** The engine push (0x4011f60a) writes each drum track's 8
  entries {s16 amount, s16 index} at 0x8000ea3c + 0x20 t, index =
  t × 42 + 26 + code. `core_vel_index` (0x4011f6b2) and `core_at_index`
  (0x4011f6d8) take each route's code there: up to 41 stock's add; above,
  the entry gets index 25 and amount 0 (stock's empty entry, as its scene
  and performance builds give it) and core keeps {amount, code} in
  `core_routes`, laid out as the entries. The audio interrupt adds
  g × amount to each entry's word (0x4011de2a, EMAC fractional: 2 g a, high
  half); g is, for velocity, the track's engine word 39 when bit 3 of
  0x8000e53c + 4t is set, plus 0x800067c4[t], saturated (0x40120f10), and
  for aftertouch 0x800067de[t]. `core_mod_offset` sums g × amount >> 15 over
  the track's routes to the field's code, in 8.8 steps of a 0..127 knob;
  `core_param_value` adds it after the smoother, scaled as the LFO's.

Checked in the emulator only (analog-emu from the PC copy, OS 1.74, 1 Nov
2026), with [lock-check 1.8](../../examples/lock-check-ar2) (A and C
`"mod"`, B and D not): both lists end with Lock Check A and C; a knob turned
to C and YES writes code 44 in the route's byte and the knob reads LCHK /
LCC; the push gives the route index 25, amount 0, and `core_routes` holds
{amount, 44}. With a velocity route at +64 and an aftertouch route at +16
to C, a note at velocity 127 and channel pressure 64 give
`core_param_value(C)` 144125, g × amount >> 15 for each summed (18304) and
scaled by 1000 / 127, exactly; with a route at +127 to A, velocities 100
and 64 give 25400 and 16256. The codes come back after a power-off save and
a cold boot; stock 1.74 cold-booting the same card shows them as code 0
(the unused route's META), with the amount kept. Not checked: a sound
loaded with a code the build lacks (the scrub), kit save and reload,
SysEx and Overbridge transfers, a unit, listening. The amount is knobs E
to H in MODULATION SETUP VEL (A to D pick the destination, YES commits).
In the emulator (lock-check 1.9): knob E sets the amount (60 at
velocity 127 gives C 120000, as predicted); a sound loaded with a code the
build lacks (a core-only build on that card) has that route back as code 0,
amount 0; SAVE KIT and RELOAD (KIT menu) keep a route to C; a kit dump over
USB carries it and sent back restores it. Not checked: a single sound's
dump, Overbridge, a unit, listening.

## The FX track (0.9)

A lockable kit field is the FX track's (track 12) parameter (docs/ADAPTING.md,
"The FX track's parameters (core-ar2 0.9, Analog Rytm MKII)"). The FX block
is live kit +0x74a, 42 words: stock's 38 parameter slots (0..37) and four
spare words, 38..41 (kit +0x796..+0x79d), which are core's kit fields
(`KIT_HOME`). The FX LFO's DST byte is the high byte of word 4 (kit
+0x752), None slot 0. The FX set's (FxParameterSet, vtable 0x401dcea0)
object at +20 gives the FX block through its vtable +40, and its setter
(0x400a9f28) takes any id whose slot is 0..41 with no machine check, so
`core_lock_set_param` keeps a kit parameter's knob from a borrowed id stock
takes.

| site | 1.74 | what |
|---|---|---|
| FX lock get, set, clear | FX vtable +60, +64, +68: 0x401dcedc, 0x401dcee0, 0x401dcee4 (`ptr`) | rows.c, as the sound set's: a kit parameter's p-lock on the FX track |
| FX knob turn | FX vtable +72, 0x401dcee8 (`ptr`) | the sound set's `core_lock_turn_vt`, shared, as stock shares 0x400a8560 |
| FX slot to id | FX vtable +76, 0x401dceec (`ptr`) | `core_fx_slot_id`: a kit LFO parameter's code gives its pseudo id; `core_dst_list_end` appends the kit LFO parameters for a set whose +76 is this one |
| FX words' save | 0x400a545c (`jsr` of 0x40007f58) | the save of the live FX words into a stored kit: None in the DST byte while it runs, the code in `core_fx_lfo_dst` |
| FX edit's write | 0x400a5692 (`jmp`, `st_fx_through`) | stock writes each FX edit into the stored kit at once, the DST byte through 0x40007602 (which passes a code, as for a sound); after it a code in the live byte becomes the stored 37 (None, slot 0) and goes into `core_fx_lfo_dst`, a stock destination clears it |

Stock saves the FX LFO's DST through a 38-entry table (0x401c5b4c) and loads
it through the inverse (0x401c5be4), neither bounded, so a code would load
as a stock slot (46 as 40). `st_kit_save` and `st_kit_load` treat the byte
as `st_sound_save` and `st_sound_load` treat a sound's: None in the stored
kit, the code in `core_fx_lfo_dst` (7 bits, placed in a build with a kit
`"lfo"` field, or at boot for a +Drive one), and on load a byte of 42..127 that field did not give is
None. Scenes and performances (scenes.c, scenes.s: `pass` takes track 12),
NRPN and CC (midi.c, on the FX track's channel), the smoothed value
(smooth.c) and `core_reload` take track 12 with the kit as its item. A
kit field never gets CC 84 or 85, the two of the track pool stock uses on
the FX channel (`fx_ccs_taken`; the FX CC table 0x413dcb14).

Checked in the emulator only (analog-emu, OS 1.74, 1 Nov 2026, lock-check
1.9's kit field K on a LOCK CHECK FX page): the FX LFO's DST list ends with
LCHK:Lock Check K and picking it puts 46 in the DST byte, with the LFO's
offset in `core_lfo_offset(12, K)`; knob A, NRPN 4:4 and CC 48 on channel
13 set K (nothing on channel 1; NRPN 4:0 on channel 13 sets nothing); a
p-lock with a trig held, a scene entry and a performance entry give K's
lock, scene value and offset, and `core_param_value(12, K)` adds them as
predicted; stock's FX words are unchanged. K, its p-lock and the DST come
back after a power-off and a cold boot, and stock 1.74 on the same card
loads the FX LFO with DST None; SAVE KIT and RELOAD keep K's DST; a kit
dump over USB carries it and restores it. Not on a unit or by ear.

## Field defaults (0.10)

A storage field declared with `"init": N` reads N where its bits are zero
(docs/ADAPTING.md, "Mod storage (core-ar2 0.2, Analog Rytm MKII)"). The
linker gives each such field a slot in the table `core_field_inits` (1..63)
and puts the slot in the descriptor's bits 16..21; the offset keeps bits
0..15, as no scope has 2^16 bits. `core_store_get` returns the bits XOR the
slot's init and `core_store_set` stores the value XOR it, so a field
without an init costs one test more and nothing else changes. Every read
and write core makes of a field goes through those two (lock.c's RANDOMIZE
and RELOAD PAGE, midi.c, rows.c, scenes.c, smooth.c, store.c's LFO
destination fields), so all of them work on the value; the saves, loads,
SysEx and Total Recall copy the bits. No new sites.

## Mod-kept locks (0.11)

A knob whose id is in a `core_param_locks` entry (docs/ADAPTING.md, "Locks
a mod keeps itself (core-ar2 0.11, Analog Rytm MKII)") from 555 up is the
mod's: core keeps none of its locks. No new sites; `rows.c` routes these
ids in the four lock calls it already owns, and `lock.c` and `pages.s` in
the label, name, text and turn routines core already owns:

| where | what |
|---|---|
| lock get, set, clear, turn (rows.c, sound and FX set vtable +60..+72) | an id core's own parameters don't take, in an entry's range: the entry's function, with the current track (12 on the FX track) and the step; a step past the track's length is none (-1, 0); a turn that answers marks the project modified |
| knob label and name (lock.c, 0x400a9000 and 0x400a9022's callers) | the entry's `label(id)` and `name(id)`, for any set, before stock's |
| value text (pages.s, after the `core_params` text entries) | the value as a number, as for core's own parameters |
| turn (pages.s, after a `core_params` entry took it) | with live recording on, the entry's turn with the playing step and `CORE_LOCK_RECORDING` (0x100), found as for core's own locks (`record_step`, a lock trig added to a step without one) |

`core_held_step(&track)` is the step and track of the last lock call, for 4
ms of DMA timer 0 (a page draws each knob's lock with get just before its
text). The profile's `param_ids` gives the linker the ranges it checks.

## Step tags (0.11)

`steps.c` and `steps.s`: a mod's 16-bit handle on each step of each
pattern, which follows the step wherever stock moves it (docs/ADAPTING.md,
"Step tags (core-ar2 0.11, Analog Rytm MKII)";
`elekloader/sdk/include/analog-rytm-mk2/steps.h`). A mod asks for tags
with a record in `core_step_owners` (at most 8); its owner number is the
record's place there. Tags are RAM only, so they need no lockfile entry.

- **The live patterns' tags** are dense: for each owner, 2 bytes for each
  step of the 129 live pattern objects (13 x 64 a pattern, 1,664 bytes),
  the handle + 1, 214,656 bytes an owner, from 0x47938000 (below core's
  area, which RAM canaries found untouched), zeroed at the first `ev_tick`. A tag is
  found from the step record's address. Not on stock's heap: OS 1.74's
  buddy heap (0x40285b90) boots in the emulator with a bad head entry on its
  512 KB free list (0x40099374 writes into a free block's header), which a
  256 KB block taken there leaves the next large request to split over
  live data (a hung UI); a unit's heap is unchecked.
- **Tags outside the live patterns** (the clipboards, the undo buffers, a
  trig shift's temporaries) are entries in the lock ledger with the code
  128 + owner, which rebuild never writes as rows; the ledger has an
  array per live pattern object and one for the rest.
- **The moves** are the lock ledger's (Mod p-locks): memcpy, memset,
  operator new, the track and step clears and row load (which clears its
  pattern's tags: RELOAD) carry or clear the tags of the step records they
  copy or clear, and trig copy and paste carry them through the lock list.
  A copy between live objects moves slices of the tables, skipping objects
  with no tags at either end.
- **Live object 0** is the playing copy (steps.c): its tags follow, no
  event names it, and `core_step_tags` reports them as pattern -1.
- **`ev_steps`** goes out at `ev_tick` from a queue of 64: MOVED and
  DROPPED with a run of steps (a change that adjoins or overlaps a queued
  one of its kind and owner joins it, unless an event queued after that one
  touches the same steps), RELOAD, LENGTH, and RESYNC when the queue
  overflowed.

Six sites (`jmp`, the setter first, then `core_steps_length` with the
setter's object, which finds the pattern from the object's data, and the
value):

| setter | address | LENGTH's `n` |
|---|---|---|
| a track's length | 0x400c0ba2 | 0 (track: the object's +64) |
| a track's speed | 0x400c0c8c | 1 |
| the pattern's (master) length | 0x400ab8d0 | 2 |
| the pattern's speed | 0x400aba02 | 3 |
| the scale mode | 0x400aba7e | 4 |
| the change length | 0x400ab096 | 5 |

Nothing runs in an interrupt: the trig's locks site (`core_rows_trig`, the
audio interrupt) skips the tag codes.

## Per-step fields

`stepx.c`, `stepxio.c` (their headers have the details): a step-scope
field's 64 entries follow their steps through rows.c's sites as mod
p-locks do; steps outside the live patterns keep theirs in a 16 KB side
store, and a pattern object's go with its handle. Core walks
`core_ext_fields` to its zero entry, so the Drive Loader's fields count;
`core_step_moved` counts the moves. ADAPTING.md, "Extension storage", has
`"scope": "step"`.

rows.s sends a copy or clear of 88 bytes or more, or an allocation, to
rows.c only when it meets the live patterns or the side store's key span
(`core_stepx_slo`, `core_stepx_shi`); sending all of them costs about 10
points of idle CPU on a unit and slows CREATE NEW several times (not seen
in the emulator).

## Moments (0.11)

`moments.c` and `moments.s`, and `core_handle_fields` in `store.c`: stock
moments and words the Sidecar companion read or claimed itself, so every
stock address stays in core (docs/ADAPTING.md, "Moments (core-ar2 0.11,
Analog Rytm MKII)"; `elekloader/sdk/include/analog-rytm-mk2/moments.h`).

| what | where (OS 1.74) | context |
|---|---|---|
| `ev_sysex_in(data, len, iface)`, nonzero takes the message | the SysEx router 0x40083dd8 (`jmp`, after it 0x40083de0), before the universal check | MIDI task |
| `core_midi_try_send(len, msg)` | stock's USB sender 0x400029e0 under its mutex 0x42f67a28 (try-lock 0x4000119c, give 0x400011ee); from an interrupt the sender at level 5 while the mutex's owner word (0x42f67a28) is 0 | any task or interrupt |
| `core_current_kit`, `_track`, `_pattern` and their items | the model's +0x1a4 (the working kits' +0x44), 0x400b693e, `core_step_pattern_now` | UI task |
| `core_usb_midi_up()` | the USB MIDI port state 0x413db254 (1 configured) and USB on 0xfc0b01c4 | any task or interrupt |
| `core_kit_item(k)`, `core_pattern_item(p)` | live kit 0x412558e3 + 2,531 k, live pattern 0x407dd8e3 + 85,760 p (0..127) | any |
| `core_project_name()` | the live project's +8, 0x407c89d3 | any |
| `ev_kit(kit, how)`: SELECTED | the kit select 0x400a65f6 (after it 0x400a65fe) | UI task, sent at `ev_tick` |
| `ev_kit(kit, how)`: PUSHED | the whole-kit push 0x4011f90a (after it 0x4011f912) | UI, MIDI or job task, sent at `ev_tick` |
| `ev_project_slot(slot, how)`: CLEARED, INIT | the slot clear 0x40034bd2 (after it 0x40034bd8; the manager's CLEAR and INIT NEW; slot -1, from Transfer, is CREATE NEW on the live project) | job or MIDI task, sent at `ev_tick` |
| `ev_project_slot(slot, how)`: PASTED | the slot paste 0x400351d2 (after it 0x400351da) | job task, sent at `ev_tick` |
| `core_handle_fields(fn)` | the table `core_handles` | UI task |

- **The router** runs for every message from F0 that is not F0 7E, before
  the Elektron header check; analoghealth's tap (0x40083e04) is after
  core's site and sees only what no mod took. Core's own pattern dump in
  (0x4000d79c) is behind the router too.
- **The sender** busy-waits while its 4 KB buffer (0x4b80c000, next byte
  0x413db25c) holds more than 0xffb bytes not yet sent (0x413db258, which
  the USB controller's completion 0x40002454 brings down), and for a
  message over 0x2f bytes near the buffer's end; and each transfer takes a
  request from a free list (head 0x413db390, linked at +0x34), waiting for
  one to complete when none is free (0x40003a64). `core_midi_try_send`
  asks first, with the try-lock taken: it sends only when 4 bytes a
  message byte fit, no stock SysEx is open (0x413db244 = 0xF0), the port
  is configured (0x413db254 = 1), USB is on (0xfc0b01c4) and the requests
  it needs (two when the message wraps the buffer) are free and the first
  is not busy; otherwise it answers 0. The try-lock and the give are a
  task's (the owner is the current task, the give can switch tasks), so
  from an interrupt (the status register's level not 0) core uses neither:
  it sends at once, at level 5 for the sender's call, when
  no task holds the mutex (its owner word 0), no other interrupt is
  sending and the same checks pass. Otherwise the message goes into core's
  ring (1,024 bytes, at most 128 a message), which the next sequencer tick
  (before `ev_seq_tick`) or `ev_tick` sends first; a call from a task
  while the ring holds messages queues behind them. Messages leave in the
  order of the calls, except that one from an interrupt cutting into
  another interrupt's send may go first. `core_midi_irq` (magic `MIRQ`)
  counts the interrupt path's sends at once, queued, drained and refused,
  and its longest time at level 5 in DMA timer 0 ticks. Only whole
  messages: a status byte first, a SysEx closed in the same call.
- **The project model** (0x419f28a8) is read, never made: 0x4017fa0a
  makes it when it is 0, and the kit select site runs during boot, before
  stock makes it; a call there makes it too early and the boot hangs
  (seen in the emulator).
- **A kit select** doesn't push the kit to the engine (each track takes it
  at its next trig with the new kit), so the two events are apart. A
  change of kit while stopped (0x405c8c90 not 1) clears the tracks'
  playing-trig mod locks (`core_rows_now_reset`), the 0.9 follow-up's
  finding 1; while playing each track's next trig writes its own, so locks
  a new pattern's first trigs set before the UI's select stay. Pushes are
  kept as one bit per kit and selects as the last one, so several in one
  tick are one event each.
- **The slot paths** outside `ev_project_save`: the project manager's
  CLEAR (job "Projects Clear", 0x40051a8a, then the name 0x40034e98) and
  its INIT NEW of an empty slot both call 0x40034bd2 with the slot, which
  writes a new project there: CLEARED either way. CLEAR of the active slot
  clears its card copy only; the live project goes on. Transfer's clear
  (the RPC handler 0x4008680c) calls it too; with slot -1 it runs CREATE
  NEW on the live project (0x400b3bd6), INIT, which the manager never
  passes (LOAD PROJECT's CREATE NEW reaches 0x400b3bd6 another way, with
  no slot event: `ev_project` and `ev_kit` tell it). Paste is the job
  "Project Paste" (0x4005180e); COPY 0x4003502c gives it its source (0.24). There is no SysEx project dump;
  Transfer's other slot commands read a project or write items into one
  (kits, patterns, sounds: item 11's copy events), not a whole slot.
- **Handles** walk the live project: the 128 kits as edited and as last
  saved (each with its 12 sounds), the 128 pool sounds, the 4 global
  slots, the 128 patterns and their 13 tracks, and the project; the
  working pattern (a copy) is left out. A handle field is any field marked
  `"handle": true` (no lock, no init; 0 is none); the mark is not in the
  lockfile.

## The sequencer (0.11)

`seq.c` and `seq.s`: the sequencer clock's steps, ticks and play state as
events, and its words as getters (docs/ADAPTING.md, "The sequencer
(core-ar2 0.11, Analog Rytm MKII)";
`elekloader/sdk/include/analog-rytm-mk2/seq.h`).

| what | where (OS 1.74) | context |
|---|---|---|
| a track's next step made, and whether it trigs | in the clock's loop over the 13 tracks, after trig_fire (0x4009aa28) filled the trig record (0x42ac1704) and it was copied to the trig queue: 0x4009b68a, `tst.l 0x42ac1704` (`jsr`; core sets the same flags for the `beq` after it); the track is in `%d2` | the clock's interrupt |
| `ev_transport(state)`, `ev_seq_step(steps, trigs)`, `ev_seq_tick()` | the clock's exit 0x4009c00a, after it restored its SR, `movem.l (%sp),%d0-%d7/%a0-%a6; lea 76(%sp),%sp` (`jmp`; core's part ends with the same and the `rte`) | the clock's interrupt |
| the first step after PLAY | the trig queue's slots in use (0x800067a4 + track), the playing pattern's lock store (0x407dd8e3 + 0x14f00 · pattern, + 0x2e91) | the clock's interrupt (or the trig-locks site, first) |
| `core_transport()` | 0x405c8c90 (1 playing, 0 stopped) | any |
| `core_pattern_now()`, `core_pattern_next()` | 0x405c8d04 (byte); the pattern queue's next entry 0x412f5a03 (-1 none) into the entries at 0x412f3e91, 20 bytes each, the pattern a word at +0 | any |
| `core_tempo()` | 0x40287ffc, BPM x 120 | any |
| `core_track_speed(t)`, `core_track_step(t)` | 0x405c8d25 + t, 0x405c8cea + t (bytes) | any |
| `core_track_length(t)` | the playing pattern's object (0x407dd8e3 + 0x14f00 · pattern): its scale mode byte +0x14eb9 (1 per track) chooses the track record's (+0x395 · t) length byte +0x2c5, else the pattern's word +0x14eb3, as trig_fire reads them | any |
| `core_step_trig(p, t, step)` | pattern p's object, the track record's trig word at +2 · step: 0x0001 a trig, 0x0380 its synth, sample and envelope triggers (none: a trigless lock trig); in euclidean mode (+0x2ca = 1) the map at +0x2d1 + step (-1 none) | any |

- **The clock** (0x4009b0b4) is an exception handler, one call a tick: 96
  a quarter note, also while stopped. When a track reaches a step
  boundary (each at its own speed) the loop calls trig_fire for its next
  step, one step ahead of the sound; trig_fire clears the record's first
  word for a trigless step, a failed condition (FILL, PRE, ratios) or a
  failed probability. Microtiming moves only the queued trig's due time
  and retrigs ride in the record, so neither adds a call. trig_fire's own
  entry isn't hooked: the UI task calls it too (0x4009c02a and its
  callers), and those calls aren't sequencer steps.
- **The masks** gather at the fired site during the tick and go out once
  at the exit, after `ev_transport`, in one `ev_seq_step` call; tracks
  not at a boundary that tick are 0 in both.
- **The first step after PLAY** isn't made by the clock (stock made its
  trig before PLAY), so core's trig-locks site didn't see it on the first
  loop. On the PLAY tick core seeds it: every track whose trig queue holds
  a trig (stock's, its condition evaluated) takes step 1's mod locks, and
  `ev_seq_step(0x1fff | CORE_SEQ_FIRST, trigs)` goes out before that
  tick's ordinary call. The PLAY tick's batch also makes step 2, and the
  trig-locks site sets step 2's locks at once, so the seed runs at the
  first of that site (`core_rows_trig`), the fired site and the exit on
  that tick: while the queue holds only step 1's trigs, and before step
  2's locks.
- **The pattern queue**: a pattern selected while playing, or a chain's
  next, is an entry the clock switches to at the pattern's end; with none
  queued `core_pattern_next` answers the pattern playing.
- **Trig words**: a note trig is 0x0381 and a trigless lock trig 0x3841
  (seen in the emulator), so 0x0004 is not the trigless mark; trig_fire
  makes no trig for a word with 0x0004 set or 0x0001 clear. A trigless
  lock trig makes a trig record, so `ev_seq_step`'s trigs include it.
- **Blocks**: `core_block` (load.h, 0.9) is the audio block count; there
  is no call by that name, since the variable has it.

## Dial scale (0.11)

`scale.c`, with `core_held_get` and `core_held_text` in `scenes.c`: a
lockable parameter narrower than the dial, whose knob the mod's
`core_params` get answers on 0..127, shown on that scale everywhere else
too (docs/ADAPTING.md, "Dial scale and held pads (core-ar2 0.11, Analog
Rytm MKII)"; `core_param_scales` in `elekloader/sdk/include/analog-rytm-mk2/lock.h`).
Opt-in, by the knob's id.

| where a value meets the page | what core does with an entry |
|---|---|
| a held trig's lock: get (vtable +60), set (+64), turn (+72) | get and turn answer `show(lock)`; set stores `unshow(value)`; turn: below |
| a held scene's lock (`core_held_get`, `core_scene_turn`) | `show(lock)`; turn: below |
| a held performance's depth (`core_held_get`) | the depth in dial steps, `show(min + d) - show(min)`; and core writes the text as the signed depth first (`core_held_text`, param_value_text's first word) unless the entry has `CORE_SCALE_DEPTHS` |
| the NRPN and CC in (midi.c `set`) | `unshow(value)`: 127 is the top of the dial |
| PARAM OUTPUT (midi.c `core_midi_knob`) | sends `show(value)`, so the value comes back the same |
| core's number text (`core_lock_text`) | prints `unshow(value)`, the field's value, except a depth |

- **Field values stay field values** wherever no page reads them: the
  ledger, stock's copy and paste of locks (the copy list), the scene push,
  RANDOMIZE and RELOAD PAGE,
  live recording, `core_lock_value`, `core_scene_value`,
  `core_perf_offset` and `core_param_value`.
- **Turns (0.23)**: with its own `show` and `unshow`, a held trig's or
  scene's turn goes through the dial (`core_scale_turn`), and
  `core_scale_unshow` clamps the dial to `[show(min), show(max)]` first.
- **`core_held_kind(view)`**: 0, `CORE_HELD_SCENE` or `CORE_HELD_PERF`,
  for a mod that draws its knob.

## Room for +Drive mods (0.12)

In a build with the Drive Loader (`mods/drive-loader-ar2`, which loads mods
from the +Drive at boot) each table gets spare entries the loader fills at
boot. A linker without +Drive support reads only each table's `entry`, so
without the loader the tables are 0.11's. Core's events (every `ev_*`
table but 0.14's `ev_boot_drive`, which has none) declare 256, as many as the loader links, so each +Drive mod can add
a handler to any event. The other tables declare what each can hold:

| table | spare | its limit |
|---|---|---|
| `core_pages`, `core_page_fns`, `core_view_pages` | 149 | the page key's room: 10 views of `VIEW_MAX` 16 pages (pages.s), 11 of them stock's; a view drops pages past its 16 |
| `core_params`, `core_param_locks`, `core_param_scales` | 256 | none of their own (id ranges, from 555 for a mod's ids), so as many as the loader links |
| `core_machines` | 19, `"max": 19` | slots 34..52; the loader's entries written after `ev_boot_drive` |
| `core_step_owners` | 8, `"max": 8` | `OWNERS` 8 (steps.c), flashed and +Drive owners together: the spare ones are what the flashed build leaves |
| `core_lock_params` | the linker's 16 | a +Drive mod has no storage, so no lock codes (42..127, all from the flashed lockfile) |

A spare entry costs 4 bytes of RAM, about 20 KB in all, taken from the +Drive area.

## Screen calls (0.13)

`screen.c`, declared in `elekloader/sdk/include/analog-rytm-mk2/screen.h`
(docs/ADAPTING.md, "Screen calls (core-ar2 0.13, Analog Rytm MKII)"). Core
calls stock's own routines; nothing of their code or glyphs is copied.

| call | stock's |
|---|---|
| `core_bitmap_init` | the 28-byte bitmap over a caller's buffers (0x4006fa2e, owned 0) |
| `core_text_draw`, `core_text_width`, `core_font_height`, `core_font_descent` | the 17 font objects at 0x417e381c + 8 i, their data (0x40071be8), the text routine 0x4007154c with a fixed `"%s"`, the width 0x40071bf2 over a `std::string` |
| `core_stock_key` | Brain::key 0x400a0336, with the brain `core_screen_key` keeps from `ev_key` (order -1000000, before every mod) |
| `core_stock_overlay` | the view controller ev_tick passes: its list (+28 the first node, +20 the end, a node's +8 its view); classes by their RTTI names, SamplerLedView 0x4023502c the main screen's last view |
| `core_level_readout`, `core_level_field_save`, `core_level_field_put` | `core_screen_enc` (`ev_enc`, order 1000000, so only a turn no mod took) starts 47 ticks on encoder 8; the field is rows 0..8, columns 0..69 of the frame |
| `core_progress_open`, `_set`, `_close` | COPYING SOUNDS' (0x400634cc): a ProgressWindow of 0x88 bytes (ctor 0x40076c4a), its shared_ptr's count (0x40185926), pushed onto the controller (0x40079462, the controller COPYING SOUNDS reaches as `*(host + 100)`); filled by 0x40076bb0, closed by its vtable +0x2c, and freed when core's count and the controller's are released |

- Stock returns pointers in `%d0`, so screen.c declares those routines as
  returning `uintptr_t`.
- Stock's popups, confirm boxes and progress boxes are views on the same
  list as the screen's, pushed after them: a window is a view whose class
  name ends in Window.

## Wait popups (0.32)

Stock 1.74 covers some background jobs with a popup that stays until the
job's done step closes it: DELETING... and CLEARING... in MANAGE PROJECTS,
WAIT in the sound manager (write protection, tags). The popup's own key
handler (0x400769c0) closes it when NO is let go (the event with flag 0x10,
FUNC not held) whatever the job is doing and gives every other key event to
the view below. The done steps of DELETING... and
CLEARING... (0x40053c8e, 0x40053bde) then call MANAGE PROJECTS through a
plain pointer, so NO, NO during a slow delete leaves them calling a closed
view: an address error once its memory is reused.

`core_wait_key` (`ev_key`, order -999999: after `core_screen_key`, before
every mod) takes every key press, repeats too, while such a popup is on the
view list and a job is pending, and then every later event of that key up
to its release, also when the release comes after the popup has gone (the
list under it would take it as a key of its own). A release whose press
stock had before the popup came passes, so stock sees that key whole; NO's
does not, because it is the event that closes the popup. `core_stock_key`
answers 1 for the same events and hands nothing on. Encoder turns pass.
There is no time limit: the hold ends when the done step has closed the
popup. No stock code is patched.

| test | stock's |
|---|---|
| a wait popup is up | the brain's view manager (+0x20) and its list (end node +0x14, a node's +8 its view; windows a view opens are pushed on the same list, 0x40078684 to 0x40079462): a view whose vtable is PopupWindow's own, 0x401d70c8, and whose +0x6c is 0. That long is the time the popup shows for; its tick (0x40076948) only counts a time above 0 down, and every information popup read passes 1, 2 or 3. Subclasses (CHOOSE PTN) have their own vtables |
| a job is pending | the worker (pointer at 0x419f2898, 0 until first used): its queue's read position (+0x2c) differs from the write position (+0x3c) while a job is queued or running. The worker loop (0x400330c4) posts the done step to the UI task (0x40032fde, message 7) before it moves the read position; the post sets +0x18 of one of 256 records of 0x1c bytes at 0x413de018, and the UI task clears it after it ran the step (0x400a4a76). Either one counts |

- A periodic job is queued now and then, so "a job is pending" alone is true
  for moments; the popup has to be there too.
- A job that never ends leaves the popup up with no key taken. Stock would
  let NO close the popup there; storage is not usable in that state either way.
- Not covered: anything that closes the view under the popup without a key.

## Knob looks (0.13)

`looks.c`, `looks.s`: a mod's own knob id (555 up, `core_params` and
`core_param_locks`) has no stock records, so stock drew every such knob as
record 0's dial on record 0's range (0..0). An entry in
`core_knob_looks` (`elekloader/sdk/include/analog-rytm-mk2/pages.h`,
docs/ADAPTING.md "Knob looks (core-ar2 0.13, Analog Rytm MKII)") gives its
ids the look of any stock knob, a range of their own, or a UI record of the
mod's own. An id without an entry draws as record 0.

Stock finds a knob's look in two places, both one routine, and core answers
both from their first instruction, and takes the graphic's call for a range:

| lookup | what it answers | core, for an entry's id |
|---|---|---|
| 0x400ff5c2, `uirec(id)` (12 callers) | the UI record, 84 bytes an id in RAM from 0x419a4888, built at boot: flags at +0 (the parts the knob draws), the turn's steps at +4..+0x10, and four delegates of 16 bytes from +0x14 (the value text, the graphic at +0x24, one at +0x34, the value pop-up at +0x44) | the entry's `ui(id)` when it answers, else look's stock record |
| 0x40006ff0, `range(id)` (32 callers: the pop-ups, the header) | 12 bytes from the parameter record's +8 (52 bytes an id from 0x401bfbc8): min, max and the record's default, 8.8 | look's, with the entry's min and max when min < max |
| 0x400a85e8, a knob's graphic (set, id, value, bitmap, x, y) | calls the UI record's +0x24 delegate with the value | with min < max, the value moved from min..max onto look's range |

Both are behind a bound of 469 ids in stock (record 0 above it). Nothing
else is taken from look: the label and the name stay `core_param_locks'`,
the value and its text `core_params'`, and the parameter record's other
fields (its sound slot, the +0x24 flags that put it in the LFO and
modulation lists and open a list on a turn, MIDI) are read for the knob's
own id as before, so a knob that looks like a stock one does nothing that
stock one does. Stock's graphics draw on the scale of the parameter they
were made for (the dial's 0..127, 0x400ff86c..0x400ffa14), so for min <
max core moves the value onto look's range at 0x400a85e8 (the knob sets'
vtable +88); the value and its text are unchanged.

A stock 1.74 boot builds 87 different UI records over 469 ids, with 46
different graphics; `examples/look-check-ar2` draws one of each. A mod that kept its knobs on hidden
machines' records keeps their look by setting `look` to the record it used:
COMP MIX's 94 (the same UI record as 191 and 82 other ids) for duck's and
fx-sends' knobs, CB TEST's 457, a switch, for voice-dac's POL.
## Skips, mute, submenus

[SKIPS.md](SKIPS.md).

## +Drive storage at boot (0.14)

A Drive Loader that places +Drive fields in the flashed build's bytes at
boot ([docs/DRIVE.md](../../docs/DRIVE.md)) sets the layout core reads with:

- **The layout.** `core_store_ids` holds the layout ID, its ancestors,
  then 0; the loader may fill its spare entries with the live ID and its
  ancestors. `core_store_gens` (sound, kit, global, track, pattern,
  project) holds each scope's generation, and `core_lfo_dsts` (sound, kit)
  the descriptors of `core_lfo_dst` and `core_fx_lfo_dst` (0: none), each
  the build's from `.boot` (`core_store_boot_init`); the loader may set
  them, an LFO field for a +Drive `"lfo"` field. The track and pattern
  split stays the build's. A parked field needs nothing: core copies a
  scope's bytes whole.
- **`ev_boot_drive`**: f(), once, from core's site `0x401009e0` in `main()`
  (after stock's `jsr 0x4009da0e`, `store.s`): the +Drive is mounted, the
  working project loaded, and audio and the UI not started. The Drive
  Loader links there; the table has no spare entries for +Drive mods.
- **The boot's project load waits.** `main()` loads the working project at
  `0x40100966`, before the hook. Until `ev_boot_drive` returns, a load of
  the stored project (`st_proj_load`) only loads: the store, globals and
  mod p-locks stay, and no `ev_project` fires. After
  `ev_boot_drive`, if the layout ID, an ancestor or a generation changed,
  core loads the working project again through `0x4000e846` (main()'s own
  load), which reads every item with the live layout and finishes in
  `st_proj_load` (keeping what main()'s requested reset wrote, flags
  0x40272874 & 0xa); else it finishes the first load. Either way
  `ev_project(1, dropped)` comes once, after the +Drive mods are linked.
  CREATE NEW at boot (`st_proj_init`) leaves nothing to finish.
- **Limits.** A project stock upgrades at boot is saved before the hook,
  so its +Drive fields load at defaults. A SysEx pattern dump's mod
  p-locks load only under the live ID itself (rows.c).

## Knob faces (0.15)

`core_knob_faces` (docs/ADAPTING.md, "Knob faces (core-ar2 0.15, Analog
Rytm MKII)") gives stock ids 1..468, and a mod's own ids from 555, another
label, name, look, range and default for the sounds a mod says, on the hooks above: the label and name
lookups 0x400a9000 and 0x400a9022 (`lock.c`, with the page's sound), and
`uirec`, `range` (which the setter 0x400a906c clamps to) and the graphic
(`looks.c`, sound 0: the current track's). No code site of its own.

## Knob flags (0.17)

`flags.c`, `flags.s` (their top comments); docs/ADAPTING.md.

## Note ends, track mutes and DIN MIDI out (0.15)

No new sites; the traces are in `machines.c` and `voiceio.c`.

| what | where (OS 1.74) | context |
|---|---|---|
| `core_voice_released(v)` | trig state 0x8000e508 + 4t in the trig latch: 2 (release) gives 1, 3 (cut) gives 2 | the engine |
| `core_track_mutes()`, `core_set_track_mutes(mask)` | settings model (0x400ae492) data +0x20; 0x400b6d94, 0x400b6dd8 | UI task |
| `core_midi_din_try_send(len, msg)`, `core_midi_din_up()` | DIN sender 0x40001dea, its room test under a mask; OUT PORT FUNC 0x400b5424 | any |

## Standard events (0.17)

std1: `std.c`, `ui.c`, `stdmidi.c`, `stdvoice.c` (their top comments);
[std-check](../../examples/std-check-ar2), [ui-check](../../examples/ui-check-ar2).

## Checked so far

On a unit (OS 1.73 and 1.74): the boot site and its DDR area, both render
sites, the boot copier and every event, with
[hello-marker-ar2](../../examples/hello-marker-ar2) and
[hooks-check-ar2](../../examples/hooks-check-ar2).

Statically: every site's stock bytes, and that each covers whole
instructions.

- **Mod storage (0.2)**, in an emulator (OS 1.74, 1.73) and on a unit (19 Oct
  2026), with [store-check-ar2](../../examples/store-check-ar2):
  every field of every item kept through save, another project's load and
  back, a power cycle, .arprj export and import, and a Total Recall sync; an ancestor layout read all of it, a bumped kit generation read
  zeros for kits only, a fresh layout read zeros everywhere, CREATE NEW and
  a SysEx global cleared what they should, and `ev_project` came once at
  boot and once per load.

- **Mod storage (0.3)**, in an emulator (OS 1.74, 20 Oct 2026): track and
  pattern fields survive stock's track, locks and settings saves and a power
  cycle; 24- and 32-bit sound fields survive SAVE PROJECT AS and a power
  cycle; velocity amounts' low bytes stay in the sound and out of the
  engine, with the VELOCITY MOD menu drawn as stock's, through copy, clear,
  paste, SAVE KIT and RELOAD.

- **Parameter pages (0.4)**, in an emulator (OS 1.74, 21 Oct 2026): with
  rytm2_mods' 0.4 versions, every page screen of the same key and knob
  sequences was pixel-identical to the v1.2 release build on core 0.3
  (LFO RND, FUNC + VEL, euclid OP, DAC FILTER with filter-hz's Hz text);
  comp-preview 1.1's COMP and preview screens matched 1.0's; with duck
  added, COMP cycled COMP, preview, DUCK.

- **Parameter pages (0.4) on a unit** (21 Oct 2026), sent with Transfer
  over USB: with all eleven rytm2_mods mods (Q4A4), LFO RND, DAC FILTER
  (shown only with DAC SUM on), euclid OP, FUNC + VEL, the COMP preview
  and the keys no mod uses all behaved as on core 0.3, and the VELOCITY
  MOD menu kept the mods' values. With duck and cpu-probe added (Q4D4),
  COMP cycled COMP, preview, DUCK, DUCK ducked from its source and stayed
  shown on leaving the FX track. fx-sends' CHORUS SEND page (Q4F4, without
  lfo-rnd) opened behind AMP and its chorus played on its track only.

- **Page key's step and audio load (0.4) on a unit** (21 Oct 2026): the
  same three builds plus core, voice-dac and duck alone. FILTER stayed on
  FILTER with DAC SUM off and stepped FILTER, DAC FILTER, FILTER with it on;
  LFO stepped LFO, LFO RND, LFO; the header named each page after the step,
  also in the builds without lfo-rnd; COMP, the preview and DUCK were each
  kept on coming back to the FX track, with and without comp-preview.
  `core_audio_load`: readings with cpu-probe matched the builds before it.
  In the busiest case (DAC SUM, fx-sends' chorus and the preview) CPU still
  read 100% at times, with the audio interrupt at 92% and peaking at 94%;
  the preview's trace stopped now and then and came back by itself, knobs
  and values kept responding meanwhile, and nothing was audible.

- **Machines (0.5)**, in an emulator (OS 1.74, 22 Oct 2026): with the
  example, the tables held its engine, mask and names after boot and slot
  36's Tune record its range 32..96 and default 58; the machine list on
  the BD track showed BD COPY, and choosing it set the track's machine to
  36 and the voice's engine to the example's; its SRC page matched BD
  CLASSIC's.

- **Machines (0.5) on a unit** (22 Oct 2026), with the example and all
  eleven rytm2_mods v1.3 mods (M5A4): BD COPY was in the BD track's machine
  list, played as BD CLASSIC with its knobs, and came back after SAVE KIT, a
  power cycle and RELOAD. On the same build without the example (M5N4) that
  kit loaded with BD on DISABLE and the rest as saved.

- **Write-through and SAVE PROJECT AS (0.7)**, in an emulator and on a
  unit (OS 1.74): every marker of store-check survives a power cycle with
  no save, and a SAVE PROJECT AS copy one with a save; a build without the
  write-through call loses the pattern-track, pattern, kit-sound,
  pool-sound, kit and global markers. Three STORE CHECKs under audio gave
  no dropout.

- **Lockable parameters (0.8)**, in an emulator and on a unit (OS 1.74),
  with [lock-check](../../examples/lock-check-ar2): the LFO's DST list ends
  with the mod's `"lfo"` parameters and keeps their code through a save and
  a load (stock 1.74 loads it as None); RANDOMIZE and RELOAD PAGE, page copy,
  clear, paste and undo, trig p-locks, scene locks and performance depths,
  NRPN and CC, live recording, kit dumps, and TRO and FREEZE TRACK moving a
  step's locks; 75 s of play with the LFO on a mod code had no dropouts.

- **The smoothed value (0.9)**, in an emulator only (analog-emu, OS 1.74,
  1 Nov 2026), with [lock-check 1.7](../../examples/lock-check-ar2)'s
  per-block record of A, B and C on track 1: a step of the sound's value
  (NRPN), a p-lock played in and out, a scene lock activated over a playing
  p-lock and released, and a performance's pressure (CC 36) each follow
  stock's one-pole block by block to within 1/256 of a step (90% in 76
  blocks, 50 ms); the LFO and the performance add to it exactly, with no
  lag; B (`"smooth": false`) jumps in the block its NRPN lands. Three reads
  a block cost 1,290 DMA timer ticks on average (2,005 at most), about 430
  a read. Not yet on a unit or by ear.
  The load prompt after a mod-only edit, in an emulator (27 Oct, OS 1.74,
  lock-check 1.6): on the LOCK CHECK page a turn of A (0 to 30), CC 8 and
  NRPN 4:0 each mark the project modified and LOAD PROJECT then asks SAVE
  'PRESETS' BEFORE LOADING; the same turn on L8C3's core loads with no
  question. With no edit the load still goes straight through. Unit run T52
  (27 Oct, L8C4: 6b29f44, lock-check 1.6): after a save, LOAD FROM on the
  same slot loads with no question; after only a turn of A, CC 8 or NRPN
  4:0, LOAD FROM asks ANY CHANGES WILL BE LOST. PROCEED WITH LOADING?, as it
  does after a stock knob's turn.

- **The project save (0.10)**, in an emulator only (analog-emu, OS 1.74,
  4 Nov 2026), with [save-check 1.0](../../examples/save-check-ar2): INIT
  NEW of slot 125 calls no handler. After LOAD FROM 125, SAVE PROJECT calls
  both with `CORE_SAVE_SAME`, slot 124 (the screen's 125), and `sv_saves` 1.
  SAVE PROJECT AS to 126 calls both with `CORE_SAVE_OTHER`, slot 125, and
  `sv_saves` 2. LOAD FROM 125 then shows 1, and 126 shows 2: the field set
  before the save is in the copy, and the slot it came from keeps its own.
  After a knob's turn, SAVE ... BEFORE LOADING? YES calls both with
  `CORE_SAVE_SAME` for 126, which then loads with 3. The project manager's
  SAVE TO 127 calls both with `CORE_SAVE_OTHER`, slot 126, and makes 127
  the active project. No call failed. On a unit (T122, 5 Nov 2026, the
  Rytm reached through the Sidecar mirror): SAVE PROJECT to 121, SAVE PROJECT
  AS 122 and the two loads gave the emulator's kinds, slots and values. Not
  checked: an empty slot's LOAD (`CORE_SAVE_NEW`; the LOAD PROJECT list shows
  only used slots) and a failed save.

- **Page functions (0.6)**, in an emulator (OS 1.74, 23 Oct 2026): core 0.6
  with all eleven rytm2_mods (voice-dac 1.4) shows DAC FILTER without RES
  for LP1 and HP1 and without FRQ and RES for TYP OFF, the empty knobs take
  no turn, and the page follows a track switch. With rytm2_mods v1.3 (no
  `core_page_fns` entry) core 0.6 gives a 59-screen walk pixel-identical to
  core 0.4's. Not yet on a unit.

- **Field defaults (0.10)**, in an emulator (analog-emu, OS 1.74, 4
  Nov 2026), with [lock-check 1.10](../../examples/lock-check-ar2)'s N
  (`"init": 100`, 7 bits, slot 1) read from `lc_init`: on a new card's
  first project N reads 100 and `core_param_value` 100 << 8 (25600) with no
  lock or scene; knob C on the LOCK CHECK page turns it to 101; with a trig
  held the first turn makes a lock at 100 and the second takes it to 101,
  which plays (lock 101, value 101 << 8) while the sound keeps 100; N
  turned to 0 survives a power-off and a cold boot as 0, not 100. RANDOMIZE
  PAGE and an LFO on N were not tried. On a unit (T127, 5 Nov 2026,
  lock-check 1.11): in a new project (CREATE NEW) N reads 100 in the sound
  and 100 << 8 from `core_param_value`; NRPN 4:5 sets it to 101 and it
  reads 101 (101 << 8).

Checked in the emulator (dtboot, OS 1.74, core 0.11 with
`examples/sidecar-check-ar2` 0.1, build SC11, 5 Nov 2026), mod-kept locks
(0.11): the SIDECAR CHECK page's knobs show SCA..SCD and, as a knob turns
with a trig held, the header shows its name (SC KNOB C), not ERR / ERROR.
In grid record, T1 held and knob C turned: set (track 0, step 0, the
unlocked value) then turn, and the knob shows the lock with the held step
in its text (`L1 6`, from `core_held_step`); after the release the text has
no step. T1 and T9 held and knob A turned: one call each, steps 0 and 8.
T1 held and knob B pushed: set (no lock yet); T1 held, FUNC and knob C
pushed: clear. On the FX track (FX, its LFO view's added page) T3 held and
knob C turned: set then turn with track 12, step 2. Live recording (RECORD
held + PLAY) with knob B turned: turn with the playing step and
`CORE_LOCK_RECORDING` (0x104, 0x10a: steps 5 and 11), and a lock trig added
on step 11, which had no trig. An empty step held in grid record keeps a
trig after release whether a mod's knob or a stock one (AMP) is turned, or
none: that is stock's press, and no lock trig is added. Part 1 adds no
work in an interrupt. Core's .run grows 1,092 bytes over 0.10 (33,356),
.bss 8; core + sidecar-check take 60,712 of the 128 KB area.

Checked in the emulator (dtboot, OS 1.74, core 0.11 with
`examples/sidecar-check-ar2` 0.2, build ST11, 5 Nov 2026), step tags
(0.11), with the bad free-list entry above poked out of stock's heap
(`0x42ac137c` = -1) after boot, as stock 1.74 alone hangs on a pattern
clear there without it. Steps 1 and 6 of track 1 in A01 tagged 0x101 and
0x106 (after their trigs: placing a trig clears the step): a trig copy of
step 1 onto step 9 gives step 9 0x101 (MOVED step 8), and the trig's lock
clear (FUNC + PLAY with it held) drops it (DROPPED); track clear drops
both (DROPPED 0 n 6; a walk finds the two in the undo buffer) and its undo
brings them back (MOVED 0 and 5); a track copy pasted onto SD tags its
steps 1 and 6 (MOVED track 1); trig shift right twice moves them to steps
3 and 8 and left once to 2 and 7, four or five events a shift; a pattern
copy pasted into A03 gives A03 both (MOVED pattern 2), its clear drops them
and the undo brings them back; with A01 cleared, RELOAD PATTERN brings
them back from live object 0 (MOVED pattern 0); a track's length (16 to
13 and back) and the master length (INF to 1024) give LENGTH (track 0 with
`n` 0; track -1 with `n` 2); a pattern dump of A01 (request 0x64) sent
back into A03 gives RELOAD pattern 2; switching A01 to A03 and back while
playing keeps A01's tags, with no event. With
[lock-check 1.11](../../examples/lock-check-ar2)'s A locked on the same
steps, the locks take every one of those moves with the tags (the ledger
read by region), and after the trig shift the trigs play their lock. In
a build timing core's memcpy part with interrupts masked (not committed),
with every step of A01..A20 tagged: a pattern switch while playing costs
47,000 to 49,000 DMA timer 0 ticks (0.36 ms) of the UI task, against 292
with no tags; one memcpy of an edit at most 10,458 (a track clear's undo,
65 copies, 128,000 in all); the trig's locks site at most 24 ticks of the
88,010 between audio blocks. Core's .run grows 8,584 bytes over thread
1's 33,356 (41,940), .bss 21,944; core + sidecar-check 0.2 take 76,016 of
the 128 KB area, and with lock-check 1.11 too, 102,840. Not yet on a
unit.

Part 3, the moments (core 0.11 + sidecar-check 0.3, build SC17), in
analog-emu (dtboot, OS 1.74), with the same poke after boot; the USB
checks with its USB host and stock's own sender and request pool
(`--usb-host --usb-midi-real`). The first build hung at boot (the kit
select site called 0x4017fa0a; see "The project model" above). An F0 7D
message is taken (stock never sees it) and a pattern dump request (0x64)
passes and comes back whole (14,988 bytes). Bursts of 40 note-ons from
the UI task, timed from before to after a pattern dump: each arrives
whole and in order, before or after the dump or split around it (38,
then the dump, then 2), never inside it. The first try lost notes while
the dump held every transfer request (the sender waited inside a
"send now"); the request check above fixed it. One timing (the burst on
the tick the dump starts) still loses the burst, and stock's own sender
(0x400857ca, used the same way in a test build) loses it at the same
tick: stock's, or the emulator's. From the audio interrupt 200 note-ons go
through core's ring in order (225 refusals while the ring was full, each
tried again); a send there takes at most 80 DMA timer 0 ticks of the
88,010 between audio blocks. `ev_kit`: a pattern change to another kit
and KIT menu LOAD KIT give SELECTED; RELOAD KIT, a SysEx kit dump in
(request 0x62, sent back) and project load and CREATE NEW (SELECTED,
then PUSHED) give PUSHED. A stale playing-trig lock poked into
`core_lock_now` stays with nothing done and is cleared by a stopped LOAD
KIT of kit 2 (finding 1). SAVE PROJECT AS from PRESETS to slot 004 as
QRESETS: `core_project_name` gives QRESETS at pre 1 and pre 0 (how
0x302). Handles: the project's set to 5 and pattern A01's to 6, the walk
finds two values, sum 11, one of each field. Slot 121: INIT NEW (empty
slot), CLEAR and a paste of itself (copy, paste, YES) give CLEARED,
CLEARED, PASTED for slot 120; LOAD FROM loads it (`ev_kit`, no slot
event); CLEAR of it while active gives CLEARED and leaves the live
project. Finding 2 (the
FX LFO keeps its destination after a stopped kit change) is stock's, so
core keeps it: on stock 1.74 alone, kit 2's FX LFO on a stock destination
(SPD, set in the stored kit, then RELOAD KIT) puts 5 in the FX track's
live slot (the byte the LFO block reads, 0x4009eabc); a stopped change
from A02 to A01 (kit 1, None) leaves 5 there, still 5 ten seconds later;
PLAY on A01 clears it, and so does the same change while playing. Core's .run is
44,808 bytes, .bss 22,588; core + sidecar-check 0.3 take 81,244 of the
128 KB area. Not yet on a unit.

Part 4, the sequencer (core 0.11 + sidecar-check 0.4 + lock-check 1.11,
build SC22), in analog-emu (dtboot, OS 1.74), with the same poke after
boot. A01 cleared, track 1 trigs on steps 1, 5, 9 and 13, 127 BPM: every
16th (24 ticks) one `ev_seq_step` with all 13 tracks, track 1's trig bit
set on the calls made while steps 4, 8, 12 and 16 start (one step ahead),
4 trigs a loop; `core_tempo` 15,240. PLAY: `ev_transport(1)`, then on the
same tick the seed (steps 0x1fff | `CORE_SEQ_FIRST`, trigs 0x1) and step
2's call; with lock-check's LCA p-locked to 4 on step 1 and 0 on step 5,
`core_lock_now` holds step 1's lock (5) at step 2 and step 5's (1) at
step 7, where 0.10 left step 1 without its
lock on the first loop. Step 9 on the FILL condition: 3 trigs a loop, 4
while FILL is held. Step 5 at +2/384 microtiming: the same calls at the
same ticks. Track 1 to 1/2x mid-pattern (SCALE menu, per-track mode):
`core_track_speed(0)` 2 then 4, track 1 alone every 48 ticks from its next
step, the others every 24, each its own call. A02 selected while A01 plays:
`core_pattern_next` 1 while `core_pattern_now` stays 0 until the switch,
then both 1. STOP: `ev_transport(0)`, no more step calls; BD and SD pads
while stopped make none; PLAY again seeds again (A02, trigs 0x117).
Retrigs weren't set in the emulator (the RTRG popup's switch didn't change
with knob A, its push or YES); the trace's count shows they add no
trig_fire call. Cost, DMA timer 0 ticks in a measuring build
(`-DCORE_SEQ_MEASURE`, core's parts and the subscribers, of the 88,010 a
1/1500 s block): a tick with a step, one subscriber 289 to 292 (0.33%),
three 555 to 558 (0.63%); the PLAY tick (seed, two calls, `ev_transport`)
516 and 1,047 (1.19%, once a PLAY, with the two extra subscribers'
work); a tick without a step 23 playing, 28 stopped. Core's .run is 45,788
bytes (+980), .bss 22,608; core + sidecar-check 0.4 take 84,044 of the
128 KB area. Tempo on a unit is left for the run. Not yet on a unit.

Part 6, payloads and the bigger area (core 0.11 + sidecar-check 0.6 +
lock-check 1.11, build SC61), in analog-emu (dtboot, OS 1.74, upstream
2ac0f1f), on a card with three noise samples: the mods run from 0x47B10000
(the 0.11 area, 0x47B10000-0x47FFF000) and sidecar-check's 1 MB payload
sits at 0x47B28FE8. At the first ev_tick `core_payload` with its id
(0x3a4826f9) returned that address and 1,048,576 bytes, the same as the
mod's own symbol, one entry in `core_payloads`, and the readback of all
262,144 words found 0 wrong. After the three samples were loaded into the
project (GLOBAL > SAMPLES > LOAD TO PROJ, the first at 0x43937290), the
current track set to play the first (SMP 1) and the pattern played, a
second readback found 0 wrong. Core's .run is 56,116 bytes; the build's RAM ends at
0x47C2EC78 with 3,998,600 bytes of the area spare; the main OS packs to
2.29 MB, unpacks in place with 223,737 bytes of gap, and the flash has
161,888 bytes spare. Not yet on a unit.

Part 7, the interrupt send and the step getters (core 0.11 + sidecar-check
0.7 + lock-check 1.11, build SC73), in analog-emu with its USB host and
stock's own sender (`--usb-host --usb-midi-real`): a 77-byte SysEx (a
whole 13-track 2C) from every `ev_seq_step` while playing went out at once,
80 of 80 in order in the host's capture, and 96 from `ev_seq_tick` while
stopped the same. With a slow host (one read each 400 microframes) and 400
note-ons from the UI task at the same time, 10 waited in the ring and
went out at later ticks, 67 were refused (the ring full) and the capture
held every sent SysEx in order between the notes, none broken. The
emulator saw no wait from interrupt level (stock's sem_pend), and the
longest time at level 5 was 1,189 DMA timer 0 ticks for one message, of
the 88,010 between audio blocks (1.4%). A trig on steps 1, 5, 9 and 13 of
track 1 and a trigless trig (FUNC + trig in grid record) on step 3:
`core_step_trig` gave note trigs at 1, 5, 9, 13 and a lock trig at 3;
`core_track_length` gave each track's length in per-track scale mode,
track 10's 18 matching where its step wraps. The first two sends after a
snapshot load are lost while the emulator's host enumerates again, as
stock's own are. Not checked: a track in euclidean mode, the pattern
scale mode's length, a task inside the sender at the moment of an
interrupt send (the counts show none queued for that). Core's .run is
56,928 bytes. Not yet on a unit.

Part 8, the dial scale and the lock takes (core 0.11 + sidecar-check 0.7 +
lock-check 1.12, build SC81), in analog-emu: lock-check's B, a 4-bit field
on knob D of LOCK CHECK whose get answers round(v * 127 / 15), with a
`core_param_scales` entry for core's linear map. Turned with no pad held
to 7, the needle sat mid-dial and the text read 7. In grid record, T1 held
and the knob turned: the ledger held 9 (code 43, step 1) and the knob
showed 9 with its needle where the dial puts 76. A scene's pad held in
SCENE mode: the lock stepped from 7 to 11 and showed 11 at 93. NRPN MSB 4,
LSB 1 with 127 set B to 15 (needle full, text 15), and 64 set it to 8.
Not seen in the emulator: a performance's depth (holding a pad in PERF
mode turned neither a mod knob's nor stock's ATK into a depth there),
PARAM OUTPUT and a custom show/unshow; they are for the unit run. Core's
.run is 58,468 bytes. Not yet on a unit.

## Building

Core 0.8 builds with `Analog-Rytm_MKII_OS1.74.syx` only: the SDK writes
`core-0.8.elemod` (1.74 is its `os`) and, for hello-marker-ar2 (whose `os`
is 1.73, with a 1.74 port), `hello-marker-1.0-os1.74.elemod`. For 1.73,
build core 0.2 from commit 92a99c9 (OS versions, above).

```bash
# needs m68k-linux-gnu binutils and gcc (or set ELEKLOADER_CROSS to another prefix)
python -m elekloader.sdk.build mods/core-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build examples/hello-marker-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.lint examples/hello-marker-ar2/out/hello-marker-1.0-os1.74.elemod \
    --stock Analog-Rytm_MKII_OS1.74.syx --with mods/core-ar2/out/core-0.8.elemod
python -m elekloader.patch --stock Analog-Rytm_MKII_OS1.74.syx \
    --mod mods/core-ar2/out/core-0.8.elemod --mod examples/hello-marker-ar2/out/hello-marker-1.0-os1.74.elemod \
    --out rytm-hello.syx --version HM74
```
