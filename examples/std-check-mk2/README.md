# std-check (Digitakt II and Digitone II)

A test for [core-dt2](../../mods/core-dt2) 1.3's and [core-dn2](../../mods/core-dn2)
0.6's standard events: a std1 mod (`"events": "std1"`, docs/ADAPTING.md,
"Standard events (std1)") with one handler on each of the 19 events both
cores map but `ev_idle` (the init task's idle spin is left stock), and
`ev_voice_end` on the Digitone II only. Each handler counts its calls in
`hc_counts[]` and keeps its last arguments in `hc_args[][]`, at the index in
the comments in `std.c`, for the emulator probe to read through the link
map. It takes nothing. Its mod.json names no device: OS 1.17 (the Digitakt
II) builds its top level, 1.12 (the Digitone II) its port, with that
device's headers.

It also uses the helpers: `core_timer` (every 8th tick), `core_post` (once
per 64 sequencer ticks from `ev_seq_tick`), `core_setting_add` (a STD CHECK
row at the end of SETTINGS, which disarms and arms it), `core_redraw`, and
while armed (from the boot) `core_fill`, `core_px`, `core_text` and
`core_blit` (a test pattern over the screen's right half) and `core_led_set`
(the first trig key's LED).

```bash
python -m elekloader.sdk.build mods/core-dt2 --stock Digitakt_II_OS1.17.syx
python -m elekloader.sdk.build examples/std-check-mk2 --stock Digitakt_II_OS1.17.syx
python -m elekloader.patch --stock Digitakt_II_OS1.17.syx \
    --mod mods/core-dt2/out/core-1.3.elemod --mod examples/std-check-mk2/out/std-check-0.1.elemod \
    --out dt2-std.syx --version SC17
```

The Digitone II's is the same with `mods/core-dn2` (core 0.6) and its stock
file. Checked in digikit's emulator only (docs/ADAPTING.md, "Events and std1
(core-dt2 1.3 and core-dn2 0.6, Digitakt II and Digitone II)").
