# machine-pages

The SRC and LFO pages of the SRC machines mods add to the Digitakt mk1,
drawn from what each machine describes (core 3.0), for OS 1.53 and 1.54.
Without it every machine mod hooks the same firmware functions itself (the
page's layout, its knob labels, values, graphics and ranges, the LFO
page's names, the render point after playback), so no two of them can be
in one build. With it, those places have one owner, and each machine only
describes its page: SOPHIE, NEIGHBOR and DIGISLICER, built for it, combine.

On its own, and for machines that describe no page (every core 2.1
machine mod), it changes nothing the unit does, but the machine menu's look
and its filter tab (below).

1.2's files are on the [machine-pages-v1.2](https://github.com/elekloader/elekloader/releases/tag/machine-pages-v1.2) pre-release, and it is in
the mod shop: tick it there and the page takes the newest core for it.

| | |
|---|---|
| needs | core 3.0 (`resources.core`; the 1.54 port from 1.8, core 4.2), and refuses beside digichain, which owns the same places |
| sites | 109, listed in `mod.json`. 1.1's 20: 7 on the SRC page, 4 range lookups, 5 on the LFO page, 2 SAMP compares, the machine menu's icon row and the render point 0x40077fba. 1.2's extra values add 77: 50 one-byte bounds (the parameter-id compares, 164 to 171), and 27 hooks: the SRC page's page flip, title and copy/clear/paste, the id-slot maps, the descriptor table and its 7 readers, defaults, Randomize, locks and the sound file's save/load/upgrade and LFO destinations. 1.2.1 adds 2: the stores of the firmware's in-place parameter sync. 1.3 adds 2: MIDI's range lookups, the CC's (0x40010d50) and the NRPN's (0x40010154). 1.4 adds 1: the CC lookup's table for an audio track (0x400791fe). 1.5 adds none: it reads the view at the knob-graphic site it already has. 1.6 adds 7, for the machine menu's filter tab |
| exports | `cm_ui_v3`, from 1.1 `cm_ui_v31`, from 1.2 `cm_ui_v32`, from 1.4 `cm_ui_v33`: the markers a machine's page names; from 1.2 `cm_src_value`; from 1.5 `cm_src_shown`; from 1.12 `mp_rescan_hook`, for a +Drive loader (below) |
| claims | from 1.2, `soundslot:46` to `soundslot:52`, the extra values' slots |
| declares | `ev_render_voices`, the render event; on OS 1.54 `sdk_alpha_machines`, the shared SDK's machines (docs/SDK.md) |
| RAM | 10.9 KB code, 4.5 KB for up to 32 machines' pages (1.1: 2.4 KB and 2 KB) |

## What a machine describes

A machine adds its descriptor to core's `core_machines` (core 2.1). From
core 3.0 the descriptor goes on with a tagged tail: `"UI30"` at +24 and
its page at +28. The page copies a stock machine's SRC page (`page_from`)
and changes each of the eight knobs, A-H, as it needs: its label and long
name, its names on the LFO page, a blank knob, the stock parameter whose
knob it looks like, its range and default, and its value's text. In C,
with `elekloader/sdk/include/digitakt-mk1/core3.h`:

```c
static int32_t gain_text(char *buf, int32_t v, int32_t ctx, int32_t machine);  /* writes buf, returns 1 */
static int32_t gain_gfx(int32_t v) { return v + v; }

static const struct cm_ui my_page = {
    .abi = cm_ui_v3, .page_from = 3,                         /* SLICE's page */
    .knob = {
        [1] = { .flags = CM_HIDDEN },                        /* B blank */
        [4] = { .name = "SLOT", .lname = "Source Slot",
                .flags = CM_RANGE, .min = 0, .max = 8 << 8 }, /* E */
        [5] = { .name = "GAIN", .lname = "Gain", .look = 0x86,  /* F, drawn as BR's knob */
                .fmt = gain_text, .gfx = gain_gfx },
    },
};
const struct cm_machine my_machine = { 30, "MINE", "MINE", 0, 3, 3, CM_UI_TAG, &my_page };
```

and in `mod.json`:

```json
"machines": [{"id": 30, "descriptor": "my_machine"}],
"requires": ["core", "machine-pages"],
"resources": {"core": "3.0"}
```

`digitakt-mk1/core3.inc` has the same in assembly (`CM_MACHINE`, `CM_UI`,
`CM_KNOB`), as digineighbor 0.7 and digislicer 2.3 use it. The fields are
in [docs/ADAPTING.md](../../docs/ADAPTING.md), "Machine pages".

Because the page names `cm_ui_v3`, a machine with a page links only beside
this mod: against core 2.1, or without it, the loader says which is
missing instead of building a stock-looking page.

**A knob that draws itself (1.1).** A knob with `CM_DRAW` in its flags has
`draw` in gfx's place, `int draw(void *bmp, int x, int y, int value, int
flag)`: machine-pages calls it at the knob-graphic site with the page's
Bitmap, and the stock graphic is not drawn when it returns nonzero. Such a
page names `cm_ui_v31` instead of `cm_ui_v3`, so it links only beside
machine-pages 1.1 and newer (1.0 would read `draw` as a `gfx`). DT-FM's
ALGO diagram and OP number are drawn this way. 1.1 still reads every
`cm_ui_v3` page as 1.0 did. A knob with flag 16 on a `cm_ui_v3` page (one
that forgot `cm_ui_v31`) gets the stock graphic: its +36 is never called,
as a `gfx` or as a `draw`.

**A graphic that reads another knob (1.5).** Inside a knob's `gfx` or
`draw`, `cm_src_shown(k)` is value k (0-7 the knobs, 8-14 the extras) of
the sound the page shows, 8.8, as the page shows it: a held step's lock, a
sound lock, or the sound's own. It's for a graphic that depends on a
sibling knob, such as a waveform that depends on a family knob. The page
view's knob draw (0x40030c0c) calls the graphic with the view in a4, and
machine-pages keeps it for the call. `cm_src_shown` asks the view
(0x4003171c, the page views' own value method). Outside a graphic call,
for a k the page has no value for, or when no page view draws the knob, it
gives `CM_NO_VALUE`. A machine that calls it imports it, so it links only
beside 1.5 and newer. `examples/linked-knobs` is the example: SHAPE draws
a ramp or a pulse by FORM.

**A second page of seven more values (1.2).** A page naming `cm_ui_v32`
is a `struct cm_ui32`: `extra[7]` knobs after the eight, and one or two
`pages`, each a title and eight entries naming a value (0-7 the page's
knobs, 8-14 the extras), `CM_SRC_BLANK`, or, with `CM_SRC_STOCK(k)` in the
page's `stock`, a stock sound parameter by its id (the filter's, the amp's
or the LFOs', 30-69): the firmware's own knob, shown on this page too, so a
second page can still have eight. SRC flips the track's page;
held SRC with a transport key still copies, clears and pastes the page
shown. The extras are the sound's slots 46-52 (ids 164-170), the seven
the firmware leaves unregistered: they lock, the LFOs reach them from
the stock DEST list, Randomize takes them, and `cm_src_value(track, k)`
reads value k (0-14) after locks and LFOs. A sound of such a machine is
saved as version 4 of the 160-byte record, which only machine-pages reads.
When a parameter changes, the firmware also writes it into the stored
record in place; from 1.2.1 that write lands in a version-4 record's bit
stream instead of over it.
Slot 0 is not used: it is kept for a machine's id, and version 4 carries
it as it is. Only a machine whose params machine is 3 (SLICE's bank) can
have extras. The page a view shows is its own track's: the layout's
entry (1.1's site) knows the SRC view's knob getter by its return address,
so the getter's own instruction (0x4003ab02) stays free for digistring
0.8.0, which hooks it and links beside 1.2 as beside 1.1. Simon
Johansson's PARAM machine
(`tests/fixtures/digitakt-src-parameters`) is the example: silent, two
pages, P1-P15, and the amp's VOL as page 2's knob H.

**MIDI CCs for the extra values (1.4).** A page naming `cm_ui_v33` is a
`cm_ui32` whose extra values may each name a CC (`cc`, +18 of the knob):
that CC, on the track's channel, sets the value on the machine's tracks,
clamped to its range as knobs A-H are (1.3). Knobs A-H keep CC 16-23 and
give none. A page is refused if it gives a CC twice, or one that MIDI or
a stock parameter of a track already uses. The CCs left are 8, 9, 11, 12,
24-31, 35-37, 39-59, 64-69, 89-92 and 111. machine-pages answers at the
CC lookup's table for an audio track (0x400791fe). Core's machine bank
sends an added machine's CCs there, outside knobs A-H, so FX, the MIDI
tracks and every other machine get the stock answer. The PARAM fixture's
extras take CC 24-30. Without a `cm_ui_v33` page nothing changes. NRPNs
and a value's CC out are not given.

## The machine menu's filter tab (1.6)

FUNC+SRC works as on the Digitakt II. The panel beside the list shows
`< SRC >` and two page dots; RIGHT shows the filter list, `< FLTR >` with a
filter curve, and LEFT goes back. FUNC+SRC on the FLTR page opens on the
filter list, and YES or NO then go back to FLTR; a page key goes to its own
page, as stock. The list has one row for now, MULTI-MODE, the stock filter, and
nothing about it is stored: YES closes the menu and writes nothing, unless
a machine was stepped to first, which it commits as on the machine list.
NO cancels as stock does. `tests/probe_digitakt_filter_menu.py` drives it.

## Whose machine a site answers for

- **The SRC page** (layout, labels, values, graphics, UI records, the
  pop-up, knob D): the machine whose layout the page asked for last. The
  page asks for it with its own track's machine before it draws or turns
  a knob, and the layout is copied once per machine. SRC on the page: a
  two-page machine (1.2) steps to its other page; from 1.3 a one-page
  machine whose knob D is `CM_NOT_SAMPLE` (it plays no sample) keeps its
  page, where the stock went on to the waveform view, empty for it; a
  sample machine still shows its waveform.
- **Ranges** (the setter's clamp, a turn's scaling, a list's stepper and
  the validator): the machine of the sound the parameter belongs to. From
  1.3 also MIDI's (an incoming CC or NRPN on a track's channel): the
  track's machine, so a page's knob takes its whole range from MIDI too.
  Up to 1.2 MIDI kept the stock range of the id: knob B, on PLAY's id,
  took only 0-3 from CC 17.
- **The LFO page** (the DEST list, its narrow rows, the DEST box's two
  lines and the destination's label): the active track's machine.

A parameter id is a knob of a page by the stock machine the page copies
(its ids are `0x6c + 8 page_from` onwards, A-H), or else by the machine's
params machine (the ids MIDI, the LFOs and Randomize name it by).

## The render event

`ev_render_voices(int32_t *blocks)` runs at 0x40077fba, after playback has
written every track's block (32 Q31 samples, `fw_track_blocks`) and before
the overdrive. A machine that makes its own sound subscribes with order
10-49; one that takes or changes sound already made, 50-89. SOPHIE renders
at 20 and NEIGHBOR copies at 60, so a NEIGHBOR track can take a SOPHIE
track's sound, as digichain arranged it.

## SDK machines (OS 1.54)

The [shared SDK's](../../docs/SDK.md) machines on the Digitakt. Only the
1.54 port builds them: it adds `sdk_alpha.c`, `sdk_alpha.s` and the shared
`../sdk-alpha/machine.c`, and sets `SDK_ALPHA_DT1` (a cflag and a defsym)
for the few places in `pages.c` and `pages.s` that call them. OS 1.53 has
no SDK machines.

- **The machine.** `sdk_alpha_build` adds each machine to
  `sdk_alpha_machines`, and writes a `struct cm_machine` for it into
  core's `core_machines`: params machine 3 (SLICE's), its own id as the
  render id (an empty voice), and no page tail.
- **The page.** `sdk_alpha.c` builds a `cm_ui32` page from the
  declaration, once a machine: SLICE's page, every knob a plain 0-127
  encoder with its default, knobs 0-7 on A-H's parameters and 8-14 on the
  extra values (slots 46-52), so they save, lock and take LFOs as any
  `cm_ui32` page's do.
- **The sound.** `sdk_alpha_render` runs in the render point (above),
  after playback and before the overdrive, filter and AMP: one voice a
  track, its block replaced. Its knob values are `cm_src_value`'s, after
  locks and LFOs; its start, note and velocity are the firmware's
  (`fw_voice_start`, `fw_voice_note`, `fw_voice_vel`). A track's voice
  state is kept across notes, and cleared when the track's rendered
  machine changes. From 1.7 a track whose AMP envelope level is 0 and that
  no trig starts is not rendered: its block is zeroed and its frames go to
  the next render's `idle`.
- **Mono machines.** From 1.8, on core 4.2's `ev_live_note`, the 1.54 port
  takes every live key on a track whose machine's `.play` is `ELEK_MONO` or
  `ELEK_MONO_LEGATO`, keeps the keys held
  (`elekloader/sdk/include/elekloader/sdk_alpha_keys.h`) and has the stock
  play only the note `.prio` chooses, through `fw_note_on` and
  `fw_note_off`: an off for the note before, then the new one, so the stock
  holds one key at a time. A press or release of the key that plays goes
  on to the stock with its own arguments. Legato plays no note: the render
  gets the stock's note moved by the keys' difference, so TUNE and the
  pitch LFO still apply, and `start` stays clear. The sequencer's trigs do
  not pass there.
- **MIDI CCs** (1.9, core 4.3): it subscribes to `ev_midi_cc` and keeps
  each audio track's CCs for `v->cc` (`sdk_alpha_midi_cc` in the shared
  `machine.c`), and never takes one, so the stock applies it as before.
- **CCs for knobs 9-15** (1.10): the page is a `cm_ui_v33` one, and each
  knob the machine declares from id 8 takes CC 24 + (id - 8), so a machine
  with 15 knobs answers CC 16-30 in knob id order. The CC sets the stored
  value as knobs A-H's do, and also reaches `v->cc`.

## Beside the shop's mods

It links beside every Digitakt mod of the shop that adds no machine (Digi
EQ, Digi Matrix, Digi utilities, digihealth, digistring), on OS 1.53 and
1.54. The machine mods built for core 2.1 (SOPHIE 1.1.13, DT-FM 1.1.0,
NEIGHBOR 0.6, DIGISLICER 2.2, digichain 1.6 and the Digi Mono and Digi Poly
builds that need it) hook the same places themselves, so the loader refuses
them beside it; they still link with core 3.0 without it, as they did with
2.1. Their builds for machine-pages (NEIGHBOR 0.7, DIGISLICER 2.3, and
SOPHIE's, Digi Mono's and Digi Poly's, which are their authors' to publish)
all link together: with digihealth, 100,012 of the 131,072 bytes of RAM.
DT-FM 1.2.0, built for 1.1 and in the shop in place of 1.1.0, links beside it
with each shop mod that does, on OS 1.53 and 1.54.

| mod | sites with core 2.1 | built for machine-pages |
|---|---|---|
| SOPHIE | 17 | 0 |
| NEIGHBOR | 9 | 1 (its pre-mix tap) |
| DIGISLICER | 23 | 19 (playback, PLAY's reads, the editor, the keyboard) |
| Digi Mono | 12, and digichain's 18 | 0 |
| Digi Poly | 10, and digichain's 18 | 10 (voice routing, level, previews) |
| machine-pages | | 20, owned once |

## Machines from TELOS (1.12)

machine-pages reads `core_machines` once, early in the boot: the parameter
constructor's hook (`mp_params_init`) runs before the card is mounted. TELOS
on the Digitakt mk1 links the store's mods after the mount (`ev_fs_ready`), so
up to 1.11 a machine mod from the store was in the machine menu but got
SLICE's page and no extra values, which read 0: NO INPUT made no sound.

1.12 exports `mp_rescan_hook`, a pointer to `mp_rescan`, which reads the table
again (the extra values' machines and the pages). TELOS calls it after its
link. It is a pointer, not a function, because a loader imports it weak: on
a build without machine-pages 1.12 the import reads as `core_zero`'s zeros
and the loader calls nothing, where a weak function would resolve to
`core_zero`'s address and be called.

## Checked

1.12 (`mp_rescan_hook`), on OS 1.53 and 1.54, in digiemu with core 4.5 and
TELOS from the store: NO INPUT 0.6 (ntrrptr/noinput-dt), sent to the store
and linked at boot, shows its own pages (SRC FDBK TIME TONE DRIV SEED IN, and
EXT EXTM ALL) where 1.11 showed SLICE's; its extra values turn, and a project
saved with it loads back with the machine and the values. TELOS with 1.11
links and boots as before, and calls nothing.


1.6 (the filter tab), on OS 1.53 and 1.54: `tests/probe_digitakt_filter_menu.py`
boots core 4.1 and 1.6 in digiemu, drives the panel and reads the track's
sound from RAM:
- RIGHT and LEFT swap the lists and back, and UP and DOWN leave the filter
  list as it is.
- FUNC+SRC from FLTR gives the same screen as RIGHT; from AMP or SRC, the
  machine list.
- YES and NO go back to the FLTR page, and a page key goes to its own page.
- YES on the filter list leaves the sound's bytes as they were; after a
  machine stepped to on the machine list, it commits that machine.
- The screens are the same on both releases.

On a unit: the owner's Digitakt ran it on OS 1.54, a build of core 4.1 and 1.6, and it worked.

1.5 (`cm_src_shown`), on OS 1.53 and 1.54. `tests/probe_digitakt_shown.py`
boots core 4.1, 1.5 and `examples/linked-knobs` in digiemu and drives the
panel:
- SHAPE's draw reads FORM at 0 and 1, and its own value through
  `cm_src_shown` equals the value it's drawn with, at 0, a middle and
  0x7f00.
- With trig 1 held in grid recording and FORM turned, it reads the lock
  while the sound keeps 0, and after the release it reads 0.
- A second track on LINK with FORM 1 is read on its own page.
- Under GLOBAL's menu, SHAPE isn't drawn.

`probe_digitakt_src.py --storage`: `cm_src_shown` gives `CM_NO_VALUE`
outside a graphic. `tests/test_sdk.py`: the example links beside 1.5 and
is refused beside 1.4.

OB-1, with its view walk, `ui.s` and `ev_draw` overlay taken out and its
shape knobs reading their family with `cm_src_shown`, gives the same 16
screens as before, pixel for pixel: both families, the shape's ends and
middle, both oscillators, both pages and a held-step lock. The one
exception is a value readout's timeout on one 1.54 screen. `emu.fwcheck`,
core 4.1 with 1.5 against core 4.1 with 1.4 on 1.54: the nine screens and
7.9 s of audio identical. Each of the shop's Digitakt mods links or is
refused beside 1.5 as beside 1.4.

1.4 (CCs for the extra values), on OS 1.53 and 1.54:
`tests/probe_digitakt_src.py --storage` calls the firmware's CC lookup
(0x4007919e) on every source, every CC and seven machines. PARAM's CC
24-30 give ids 164-170 on its tracks 0-7, and a second machine's CC 9
gives its second extra. Every other answer is the stock's: knobs A-H (16-23)
through core's bank, the audio tracks' table, the MIDI tracks and FX
whatever the machine, and 0 past 127. Pages giving a CC twice, CC 120,
94 (Mute), 74 (the filter's), a CC on knob A, or one on a `cm_ui_v32`
page are refused. `tests/test_sdk.py`: a `cm_ui_v33` page links beside
1.4 and is refused beside 1.3. OB-1 and ModelDigi, with their own lookup
and range sites taken out and `.cc` on their pages, link together. OB-1's
`tests/test_digitakt_midi.py` (MIDI in through the emulated DIN UART, the
unit booted) passes on both releases: all fifteen values at 0-127, the
ranges, the stock, MIDI-track and FX fallback, and the channels kept apart.
ModelDigi's `tests/test_digitakt_controls.py` passes on 1.54 in a build
with both. Each of the shop's Digitakt mods links or is refused beside 1.4
as beside 1.3.
`emu.fwcheck`, core 4.1 with 1.4 against core 4.1 with 1.3 on 1.54: the
nine screens and 7.9 s of audio identical.

1.3 (MIDI's ranges), in digiemu on OS 1.54, a build of core 4.1, 1.3,
Digi Mono and Digi Macro (MACRO's page: knob B 0-127): CC 17 at 40 and at
127 on MACRO's track set knob B to 40 and 127 (1.2: 3, PLAY's stock
maximum); NRPN 1:1 at 100 set it to 100; CC 18 set knob C as before; CC
17 at 40 on a ONESHOT track still set PLAY to 3, its stock range.

1.3, in `tests/probe_digitakt_src.py --storage` on OS 1.53 and 1.54: SRC
on a one-page machine whose knob D is `CM_NOT_SAMPLE` keeps its page (and
brings it back from the waveform view), while a sample machine still steps
to its waveform and back; and 1.2.1's parameter sync keeps a version-4
record packed (it reads the owner's sound as `uint32_t`: the firmware
returns it in d0).

On a unit: the owner's Digitakt on OS 1.54 ran a build of core 3.0 and
machine-pages with NEIGHBOR 0.7, DIGISLICER 2.3, SOPHIE, Digi Mono, Digi
Poly and digihealth, and everything worked.

In digikit's emulator (`emu.fwcheck`: cold boots through the real
bootloader, a script of key presses, the screens and the audio compared),
each port against the core 2.1 build it replaces, built from the same
sources with the same compiler:

- **machine-pages alone** (core 3.0), against stock 1.53: the nine screens
  and the audio identical.
- **NEIGHBOR 0.7** against 0.6, through the machine menu, its page, SLOT,
  GAIN (under the knob, in the pop-up, at its maximum) and TUNE turned,
  and the LFO page: every screen identical, but the LFO page's DEST list,
  which now names NEIGHBOR's knobs (Source Slot, Gain; Unused for PLAY and
  SAMP) where 0.6 showed SLICE's names. The audio identical.
- **DIGISLICER 2.3** against 2.2, with NEIGHBOR in both: its menu, page,
  GRID turned to AUTO and PLAY to PIPO (the ranges it describes), the
  editor, the keyboard's trig slice mode, the pattern playing: every
  screen identical but the menu, where DIGISLICER now has its icon (core
  2.1 drew only the first added machine's). The audio identical, apart
  from the silent end.
- **SOPHIE** against its 1.1.13, on 1.53 and 1.54: the menu, its page,
  MODEL (its four-position knob), FOLD, SWEEP, METAL, FEEDBACK and COLOR
  turned, a trig, the pattern playing, the LFO page and its DEST list: all
  20 screens identical. The audio, aligned (the build takes the key presses
  0.4 ms later, so the pattern starts 128 samples later), is identical
  sample for sample but around PLAY and STOP, the two moments a key press
  times: the hits the sequencer times in between are bit-exact.
- **Digi Mono** built for machine-pages (its author's to publish) against
  0.13b with digichain 1.6: MONO PULSE's menu and page, knob D (an engine
  knob, not the sample list), PW in %, a trig, the pattern playing, the
  LFO page and its DEST list: all 13 screens identical. Its oscillators
  run free from the machine switch, which the build takes a fraction of a
  millisecond later, so the samples differ in phase; the sound does not:
  within each note the two recordings' spectra are the same to 0.1 %
  (correlation 1.0000), with the same pitch.
- **Each machine inside a build of all three** (NEIGHBOR, DIGISLICER,
  SOPHIE, with digihealth) against the same machine alone: every page and
  LFO screen identical; only the machine menu, which lists more machines,
  differs.
- **NEIGHBOR, DIGISLICER and SOPHIE together**, with digihealth, against
  stock 1.53 and 1.54: the nine screens identical, and the audio too, apart
  from the recording's silent end being 1-2 ms longer (core 2.1 alone does
  the same). With Digi Mono and Digi Poly too (all six machine mods, 100 KB
  of RAM), the same, on 1.53 and 1.54.
- **examples/sine-machine** on 1.53 and on 1.54 (the same code, its 1.54
  port empty): every
  settled screen identical, and the audio, aligned, identical but around
  PLAY and STOP.
