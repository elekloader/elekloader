# std-check (Digitone mk1)

A test for [core-dn1](../../mods/core-dn1) 5.6's standard events: a std1 mod
(`"events": "std1"`, docs/ADAPTING.md, "Standard events (std1)") with one
handler on each of the 27 events core maps (core-dn1's README, "Standard
events (5.6)"). Each handler counts its calls in `hc_counts` and keeps its
last arguments in `hc_args`, as [hooks-check-dn1](../hooks-check-dn1) does,
for an emulator probe to read through the link map; the indices are the enum
at the top of `std.c`.

It takes nothing: every may-take handler returns 0. What it adds, to check
the helpers:
- a STD TEST row in SETTINGS (`core_setting_add`), whose selects it counts;
- the FUNC key's LED lit green from `ev_key_leds` (`core_led_set`);
- a 3 x 3 square at the top right that blinks every 8 ticks (`core_fill`,
  with `core_redraw` asking for the frames) and "STD1" in the small font
  ending at column 100 of the top row (`core_text`, its width kept);
- `core_post` once every 128 sequencer ticks (from `ev_seq_tick`, an
  interrupt) and `core_timer` every 8th UI tick, both counted.

Build it beside the core, for 1.43 or 1.44 (its 1.44 port is empty):

```bash
python -m elekloader.sdk.build examples/std-check-dn1 --stock Digitone_and_Digitone_Keys_OS1.44.syx
```
