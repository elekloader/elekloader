# std-check (Octatrack)

A test for [core-ot](../../mods/core-ot) 0.43's standard events: a std1
mod (`"events": "std1"`, docs/ADAPTING.md, "Standard events (std1)") with
one handler on each of the 23 events core-ot maps. Each handler counts its
calls in `hc_counts[]` and keeps its last arguments in `hc_args[][]`, at the
index in the comments in `std.c`, for an emulator probe to read through the
link map. It takes nothing.

It also uses the helpers: `core_timer` (every 8th tick), `core_post` (once
per 4096 frames from `ev_render_in`), `core_redraw`, `core_fill`, `core_px`,
`core_text` and `core_blit` (a test pattern in the screen's top right
corner) and `core_led_set` (LED 0). A probe that writes
nonzero to `sc_trap` makes the next tick run `trap #15`, an exception the
OS has no handler for, for `ev_crash`; stock then halts, as on any such
exception.

```bash
python -m elekloader.sdk.build mods/core-ot --stock OCTATRACK_OS1.40C.syx
python -m elekloader.sdk.build examples/std-check-ot --stock OCTATRACK_OS1.40C.syx
python -m elekloader.patch --stock OCTATRACK_OS1.40C.syx \
    --mod mods/core-ot/out/core-0.43.elemod --mod examples/std-check-ot/out/std-check-0.1.elemod \
    --out ot-std.syx --version SC43
```

Checked in octabam's emulator only (docs/ADAPTING.md, "std1 on the
Octatrack (core-ot 0.43)").
