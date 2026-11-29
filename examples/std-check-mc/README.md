# std-check (Model:Cycles and Model:Samples)

A test for [core-mc](../../mods/core-mc) and [core-ms](../../mods/core-ms)
0.5's standard events: a std1 mod (`"events": "std1"`, docs/ADAPTING.md,
"Standard events (std1)") with one handler on each of the 23 events both
cores map but `ev_idle` (digiemu's cold boot waits for the stock's idle
spin) and `ev_boot` (the Model:Cycles' only). Each handler counts its calls
in `hc_counts[]` and keeps its last arguments in `hc_args[][]`, at the index
in the comments in `std.c`, for the emulator probe to read through the link
map. It takes nothing. Its mod.json names no device, so the same folder
builds for either Model's stock file.

It also uses the helpers: `core_timer` (every 8th tick), `core_post` (once
per 1024 audio blocks from `ev_render_in`), `core_setting_add` (a STD CHECK
row at the end of SETTINGS > Device Config, which disarms and arms it),
`core_redraw`, and while armed (from the boot) `core_fill`, `core_px`,
`core_text` and `core_blit` (a test pattern over the screen's right half)
and `core_led_set` (the first trig key's LED).

```bash
python -m elekloader.sdk.build mods/core-mc --stock Model_Cycles_OS1.13.syx
python -m elekloader.sdk.build examples/std-check-mc --stock Model_Cycles_OS1.13.syx
python -m elekloader.patch --stock Model_Cycles_OS1.13.syx \
    --mod mods/core-mc/out/core-0.5.elemod --mod examples/std-check-mc/out/std-check-0.1.elemod \
    --out mc-std.syx --version SC13
```

The Model:Samples' is the same with `mods/core-ms` and its stock file.
Checked in digiemu only (docs/ADAPTING.md, "Events and std1 (core-mc and
core-ms 0.5, Models)").
