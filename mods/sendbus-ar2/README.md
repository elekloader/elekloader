# sendbus-ar2

A send bus for the Analog Rytm MKII (core-ar2 0.13 or later, OS 1.74), with
the names of Modwerk's Analog Rytm MKII base, so that Modwerk's send
effects (chorus, flanger, phaser, wavefolder) link on core-ar2 and run
unchanged. It is the base's send bus (`sendbus.c`, `sendbus.s`, `clock.c`,
`fx-tables.h`, from repeat98/modwerk 0c070e1, by repeat98, stigmagit and
npp1993), with its p-locks moved onto core-ar2's lockable parameters.

Each sound track gets a send, on a SEND page behind AMP. Every audio block
the eight voices, as the codec brings them back, are summed by their
tracks' sends; the effect the kit names turns that into a stereo return,
which LEV scales and adds to the PRE FX return, so it reaches the analog
mixer with the delay and the reverb. A SEND FX page behind the FX track's
DELAY key shows the effect: FUNC + A chooses it, FUNC + E sets LEV, A-H its
eight controls, SRC held + YES sets A-H at random and + NO brings back the
values before. With every send at 0, the default, nothing is added; with
no effect in the build the page keys step over both pages.

| | |
|---|---|
| needs | core-ar2 0.13 or later: lockable kit fields (0.9), `core_param_values` (0.10), knob and page ids by count (0.13) |
| sites | 1: the FX returns' routine's last `move.l #32,%macsr`, 0x4010ee66 (6 bytes), where the effect runs and its return is added to the PRE words |
| exports | `mw_fx_rate`, `mw_fx_onepole`, `mw_fx_tempo`, `mw_fx_clock` (`analog-rytm-mk2/modwerk/fx.h`) |
| declares | `mw_fx`, the send effects' records (`struct mw_fx`) |
| storage | `mw_send_send` (sound, 7 bits); `mw_send_fx` (kit, 6 bits: the effect's id); `mw_send_ka`..`mw_send_kh` (kit, 7 bits each, lockable, `"smooth": false`); `mw_send_lev` (project, 7 bits, `"init": 71`) |
| ids | 9 knob ids (`"knobs"`: A-H, and the SEND page's knob), 2 page ids (`"pages"`), 8 lock codes |
| RAM | 16 KB code and data, 33 KB `.bss`, 32 KB of it the effects' work area |

## A send effect

A send effect contributes one record to `mw_fx`:

```json
"contribute": [{"to": "mw_fx", "order": 10, "data": "00000000",
                "relocs": [[0, "abs32", "sym:my_fx", 0]]}]
```

The record, its controls and the calls are `struct mw_fx` in
[analog-rytm-mk2/modwerk/fx.h](../../elekloader/sdk/include/analog-rytm-mk2/modwerk/fx.h),
Modwerk's `modwerk/fx.h` as it is. The page lists every record of this ABI
with an id of 1..63 (each once) and a work area of at most `MW_FX_WORK`
words; one effect runs at a time.

## A-H's locks

A-H are core-ar2's lockable kit fields, so they are the FX track's
parameters ([core-ar2](../core-ar2/README.md), "The FX track (0.9)"; docs/ADAPTING.md,
"The FX track's parameters"):

- **Turned with no step held**, a knob goes through stock's page to this
  mod's `core_params` entry, which sets the field; core then marks the
  project modified, records the value on the playing step while live
  recording runs, and sends it out when PARAM OUTPUT is on.
- **With a step held** in grid recording, the page steps aside for stock's
  own: its knobs A-H show the step's locks, inverted where there is one,
  and a turn locks the control on the held steps, a press locks its value,
  FUNC + a press clears the lock (core's ledger, kept as the pattern's lock
  rows).
- **Scenes and performances** lock them as they lock a stock knob, a
  scene's or a performance's pad held; **NRPN** MSB 4 (LSB the field's code
  - 42) and the lockfile's **CCs** set them.
- **What plays** is `core_param_values` of the eight on track 12 once a
  full audio block: the p-lock of the FX trig that played last, the active
  scene's lock, the performances' offsets, else the kit's value, held to
  the control's top (a note division's 11, a switch's 1).

## What differs from Modwerk's builds

- **The kit's data.** Modwerk's base keeps the effect's id and A-H, each XOR
  its default, in three fields, and the locks in words 38-41 and 0 of
  stock's lock table on the FX track. Here the id and a plain value per
  control are core-ar2 kit fields of this build's layout, and the locks are
  core's rows. A kit or a pattern saved by a Modwerk build loads with no
  effect chosen and no A-H locks, and the other way round: the layouts are
  each build's own. A kit with no effect chosen plays the first effect at
  its defaults, as on Modwerk; opening its FX page writes them in.
- **LEV** is a project field whose default, 71, is its `init`, not a value
  XOR 71.
- **The work area** is 32 KB of this mod's own `.bss`. Modwerk's base lent
  the mods' RAM past every mod's `.bss`; on core-ar2 that RAM is the
  +Drive mods' area.
- **The pages' ids** are this mod's own (knob and page ids by count), not
  the TEST machine records 430 and 431, so the base's two data sites
  (0x401c5324, 0x401c5358) are not taken.
- **The lock sites** of Modwerk's base (0x4000940c, 0x40009216, 0x40008f98)
  are not taken; the last two are core-ar2's row load and rebuild. Nor is
  its FX edit guard (0x400a56ee, 0x400a575a): no stock setter writes words
  38-41 here.
- **A lock's range** is 0..127 for every control: a control whose top is
  lower is held to it where it plays and shows, so a lock turned past it
  plays the top.
- **Scenes and performances** reach A-H here; on Modwerk's base they
  don't.

## Checked

Built and linked with core-ar2 0.22 and stock 1.74: on its own, with
voices-ar2 and amp-ar2, with each of chorus, flanger, phaser and
wavefolder, and with all eight Modwerk mods these companions serve
(`tests/test_rytm_mk2.py`, `test_modwerk_companions`). Not run in an
emulator or on a unit.
