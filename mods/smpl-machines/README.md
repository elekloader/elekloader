# smpl-machines

SMPL machines for the Analog Rytm MKII (core-ar2 0.34 or later, OS 1.74): a second
machine layer on the SMPL page, the way machine-pages is the Digitakt mk1's
page companion. Stock's SMPL page (the sound's indices 17..24, records
39..46: TUN, FIN, SMP, BR, STA, END, LOP, LEV) is one sample layer that
every SRC machine shares. A SMPL machine takes that page over for the
sounds that run it, and can replace the sample layer's sound with its own
engine, or steer stock's sample playback with it (`SMPL_STOCK_PLAY`). Mods
such as PLAITS, DAISYSP and DSP SAMPLE add their machines here and list
smpl-machines as a dependency, so they combine in one build.

On its own, and for a sound that runs no SMPL machine, it changes nothing
but one extra row, SMPL MACH, in the sound setup menu, and the machine
list TRK + SMPL opens.

| | |
|---|---|
| needs | core-ar2 0.37 or later (0.7; 0.6 needs 0.34), and from 0.8 an elekloader that knows `"on_request"` fields: `ev_machine_set`, knob faces (`core_knob_faces`), `core_param_set`, `ev_sample_intake`, the sound setup rows (`core_sound_rows`) and the sample services |
| sites | 1: the entry of the audio side's routine that puts a sound on a track, 0x4011f60a (the kit's sound, or a sound lock's pool sound) |
| events | `ev_sample_intake` (order 50), where it calls each machine's engine and holds back the trigs of voices a machine runs; `ev_tick` and `ev_key` (order 40); `ev_machine_set` (order 50) |
| contributes | the SMPL MACH row to `core_sound_rows` (core adds it after the MACHINE row, at the sound setup menu's build) |
| exports | `smpl_track_machine`, `smpl_trig_drop`, `smpl_sample_restart`, `smpl_trig_join`; `smpl_slot_tempo`, and from 0.8 `smpl_slot_tempo_set` and `smpl_tempo_kept` (below); `smpl_face`, `smpl_text`, `smpl_c_get` and `smpl_c_delta` for smpl-knob-c |
| imports | `smpl_knob_c`, weakly: smpl-knob-c's record (below) |
| declares | `smpl_machines`, the machines, and `smpl_groups`, the groups they are listed in (`elekloader/sdk/include/analog-rytm-mk2/smpl.h`); the id pool `smpl_machines`, ids 0..29; `smpl_machines` caps at 30 entries, flashed and +Drive; `smpl_tempo_srcs`, slot tempo lookups; `smpl_tempo_watch` (0.8), told after each tempo set |
| storage | `smpl_choice`, 5 bits a sound: 0 DEFAULT (stock's sample layer), 1 + id a machine; `smpl_tempo` (0.8), 16 bits a project sample slot, placed on request (below) |
| RAM | 2.6 KB code, 7.8 KB data |

## What a machine is

A mod asks for machine ids by count (`"pool_ids": {"smpl_machines": n}`;
docs/ADAPTING.md, "Id pools") and adds a `struct smpl_machine` for each to
`smpl_machines`: its title, a four-letter label, the voices that may run
it, how it binds to an SRC machine, its engine, and its eight knobs (label,
name, look, range, default, value text). docs/ADAPTING.md, "SMPL machines
(smpl-machines, Analog Rytm MKII)", has the record and an example.

Which machine a sound runs:

1. **Required**: one whose `bind` is `SMPL_REQUIRED` for the sound's SRC
   machine. The menu row then shows it and doesn't turn. A required machine
   is never offered in the row or the list: only its SRC machine runs it.
2. **Chosen**: the sound's `smpl_choice`, picked in the sound setup menu's
   SMPL MACH row, under MACHINE, or in the list SMPL opens while TRK is
   held (0.6; from any other page the SMPL page shows first, then the
   list): DEFAULT (stock's sample layer), then the machines the track's
   voice may run, by group ("Groups", below). The list is stock's SRC
   machine list with these rows: UP and DOWN choose as you
   go, YES keeps the choice and NO puts the first one back, with the
   knobs' values as they were; a page key closes it as NO does and keeps
   the page, as on stock's list (0.6). With a required machine, or no machines,
   TRK + SMPL is stock's (FUNC + SMPL and a double tap of SMPL are
   stock's own, so the list keeps TRK + SMPL).

A machine whose `voices` leave out the track's voice is not offered, and a
sound that names it plays stock's.

## Groups

The list and the row's turns go in one order: DEFAULT first, then each
group's machines together, the groups in order of their lowest machine id
and the machines in a group by id, then the machines that name no group,
by id. As in stock's machine menu, a dotted divider row stands between
the runs (none before the first), and there are no heading rows.

A machine names its group by text (`group`, the last field of
`struct smpl_machine`; 0 for none), so mods share a group without
depending on each other. A group's look is declared once, in the table
`smpl_groups` (`struct smpl_group`: its name and art):

```json
{"to": "smpl_groups", "order": 50, "data": "00000000",
 "relocs": [[0, "abs32", "sym:my_group", 0]]}
```

A group's art is drawn as stock's machine menu draws its groups' icons
(BD, SD, SY, ...): once, beside the first row of the group's run (and on
the top row when the list is scrolled into a run), left of the names,
centred on the row, outside the highlight. `struct smpl_art` is the
icon: up to 13 wide and 12 high (stock's are 13 by 7, 9, 11 or 12), one
32-bit word a column, left to right, bit 31 the column's bottom pixel. It
is opaque. Stock's paint calls a row's drawing only when the stock group
of its row id changes, so the list's rows take stock machine ids (and
spare ones) whose groups differ row to row, mapped back to the choices;
nothing else reads them.

When two mods declare the same name, the declaration with the lower
`contribute` `order` wins, then the lower mod id (the linker sorts the
table so, and smpl-machines takes the first of each name). A name that
nobody declares still groups its machines, with no art.

A change of the machine a sound runs, by a choice or by a change of its SRC
machine, writes the new machine's defaults, as a knob turn writes them
(`core_param_set`): a machine's into its knobs that have their own range
(`min < max`), stock's from its own SMPL page records. SMP's word (index
19) is never written, so the sound keeps its sample.

## Knob C

A machine's page shows its knobs in record order, so its knob C is SMP's
word, the sample slot stock plays. A machine that leaves knob C blank, or
uses it for the sample, needs nothing more. One that needs knob C for
something else sets `SMPL_OWN_C` in its `flags`, and its mod lists
`smpl-knob-c` in `requires`: that companion (mods/smpl-knob-c) holds one
lockable 7-bit sound field and one knob id, which every such machine
shares, as a sound runs one machine at a time. Knob C then shows that knob
id, with the machine's face; its value is the field, with p-locks, scenes,
performances, the LFO, routes and a MIDI CC from core, and the engine gets
it in `words[2]` (`core_param_value`). A build without smpl-knob-c takes
none of these bits, and knob C stays SMP's word.

A machine that sets `SMPL_STOCK_ORDER` has its page show knob C's and
knob D's records swapped, as stock's SMPL page does: BR on knob C, SMP (or
`SMPL_OWN_C`'s value) on knob D. Its `knobs[]` stays in record order; only
where the page draws them changes.

A machine whose knob's range depends on the sound (the slices of the sample
it plays, say) sets `range` in its record: the page asks it for the sound
each time it draws or turns a knob, so the turn stops at that sound's top
and the knob's graphic spans it. A stored value above it is kept; the next
turn snaps it into the range.

A knob turns as its own record does, whatever it looks like; a machine
that wants another feel names a stock id per knob in `turn` (MUL's, 65,
takes 3 counts a step). The page gives such a knob a copy of its look's
UI record with that id's turn profile. A knob left as stock's (no text,
look or range of its own) shows stock's text and stock's dial (TUN's
stops short of both ends, with a dotted needle at 0, as on stock's page).
A turn of a knob whose stored value lies outside its machine's range for
the sound snaps it to the nearer end.

## Slot tempos

A machine that places things in beats asks `smpl_slot_tempo(slot)` for a
project sample slot's tempo (stock's 1/120 BPM, 14400 = 120.0; 0 none).
From 0.8 smpl-machines can keep one tempo a slot itself, in `smpl_tempo`, a
sample-scope field (core-ar2 0.30: the core resets a slot's value when the
slot gets another sample or is cleared). The field is marked
`"on_request": true`, so it is placed only in a build with a Drive Loader, or
in a build or +Drive set where some mod asks for it in its own mod.json:

    "storage_requests": ["smpl-machines:smpl_tempo"]

Otherwise nothing is placed (254 bytes a project, plus the core's
`core_sample_ids` when nothing else has a sample-scope field, are saved),
`smpl_tempo_kept()` is 0 and `smpl_slot_tempo_set` returns -1. Placed:

- `smpl_slot_tempo(slot)` gives the kept tempo; for a slot with none, the
  first non-zero answer of the lookups in `smpl_tempo_srcs`, as before.
- `smpl_slot_tempo_set(slot, tempo)` keeps 3600..36000 (30.0..300.0 BPM),
  or clears with 0, for slot 1..127: 0 done, -1 not kept (out of range, or
  the project's mod data guarded). It does not mark the project edited: the
  caller does, for a user's edit. UI task only.
- after each set, every entry of `smpl_tempo_watch` (`void f(int32_t
  slot)`) is called in the UI task, so a mod that caches something worked
  out from the tempo works it out again.

Details and the mod.json entries: `analog-rytm-mk2/smpl.h`.

## How it works

- **The page.** The knobs stay stock's records 39..46, so the values are
  still the sound's words: they store, p-lock, slide and take the LFO and
  MIDI as stock's do. Core's knob faces (core-ar2 README, "Knob faces")
  give them the machine's label, name, look, range and default; core's
  `core_params` entries on the stock ids give their text; and a page
  function on stock pages 4 and 5 gives the title. A knob with no look
  whose range differs from the record's under it gets BR's plain dial
  (42): the record's look draws on its own range (TUN's +-24 stops short). From 0.3 page 5, stock's
  waveform, is shown only for stock's layer and machines with
  `SMPL_WAVEFORM` (a `core_view_pages` entry with a shown on the stock
  page, core-ar2 0.15).
- **The sound.** Each block core's `ev_sample_intake`
  (`analog-rytm-mk2/voice.h`) hands the handlers the sample layer's trig
  mask and stop mask before the voices' machines run. For each voice whose
  owner track runs a machine, smpl-machines calls the engine with the
  track's engine words for indices 17..24 and the trig bit, then clears
  the voice's trig bit and sets its stop bit, so stock's sample stays
  silent there. Core passes the changed masks to both of the sample
  layer's calls.
  A machine with `SMPL_STOCK_PLAY` keeps both bits as stock set them: stock's
  sample layer plays on its voices, and the engine, which runs before it in
  the same block, steers it, with core's span (`core_sample_span_set`) for
  the start and end frame; to play nothing for a trig it calls
  `smpl_trig_drop(voice)`, which clears and stops that voice as above for
  that block; to let the sample play on through a trig (no fade, no
  restart: a span that continues the audio) it calls
  `smpl_trig_join(voice)`, which clears only the trig bit.
- **Which sound plays.** Stock's audio side puts a sound on a track with
  one routine, 0x4011f60a: the kit's sound, or a sound lock's pool sound
  for its step. smpl-machines notes the sound there, and the render runs
  the machine that sound names, so a sound-locked step plays its pool
  sound's SMPL machine (the choice is a sound field, so it travels with the
  sound). Each UI tick (`ev_tick`, order 40) it also works out the current
  kit's machines, which the page and a track with no sound noted yet use.
- **SRC machine changes.** Stock's SRC machine setter (0x400bd1ba: sound,
  machine, track, flag) is every route to a new SRC machine: its stepper
  and list, MIDI CC 15 and NRPN, a page's paste and clear, Overbridge.
  Before it (`ev_machine_set`, pre 1; to 0.6 its own site there)
  smpl-machines notes the SMPL machine the sound runs, and after it (pre 0)
  writes the new SMPL machine's defaults if the change changed it. It reads
  the machine after the call, since stock can return without writing.
