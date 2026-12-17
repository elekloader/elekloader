# amp-ar2

The amp envelope's record as an event on the Analog Rytm MKII (OS 1.74),
with the name of Modwerk's Analog Rytm MKII base, so that Modwerk's
improved-amp and mono-synth link on core-ar2 and run unchanged. It is the
base's `amp.s` (from repeat98/modwerk 0c070e1, by npp1993 and repeat98), as
it is, on its own so that improved-amp needs no voice engine.

Each audio block stock's amp_env_commands (0x40109940) works out every
voice's amp record, a rate word and a level word, and stores it for the
amp. This mod takes those four stores and calls each entry of
`ev_amp_record` once a voice, lowest order first, then makes stock's
stores. An entry is an assembly routine with the register convention in
[analog-rytm-mk2/modwerk/amp.h](../../elekloader/sdk/include/analog-rytm-mk2/modwerk/amp.h)
(Modwerk's `modwerk/amp.h` as it is): d0 the rate word and d2 the level
word, in and out; d3 the voice; a2 its state; a3 the frame at its record;
a4 its track's sound slice. A mod adds one with
`{"to": "ev_amp_record", "order": 20, "data": "00000000", "relocs": [[0, "abs32", "sym:my_amp", 0]]}`:
orders 10-39 rewrite the record, 60-89 follow it.

| | |
|---|---|
| needs | any core-ar2 for OS 1.74 |
| sites | 1: the four stores of the voice's record, 0x40109c24 (`jmp`, 18 bytes) |
| declares | `ev_amp_record` |
| RAM | 48 bytes |

With no entry a voice costs one table read and one test more than stock.

Built and linked with core-ar2 0.22 and stock 1.74, on its own, with
improved-amp alone, with mono-synth and voices-ar2, and with all eight
Modwerk mods the three companions serve (`tests/test_rytm_mk2.py`,
`test_modwerk_companions`). Not run in an emulator or on a unit.
