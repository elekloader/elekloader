# std-check (Digitakt mk1)

A test for [core](../../mods/core) 5.1's standard events, the Digitakt's
twin of [std-check-ar2](../std-check-ar2): a std1 mod (`"events": "std1"`,
docs/ADAPTING.md, "Standard events (std1)") with one handler on each of the
28 events core maps but `ev_idle` (digiemu's cold boot waits for the stock's
idle spin, as [hooks-check-dt1](../hooks-check-dt1)'s note says). Each
handler counts its calls in `hc_counts[]` and keeps its last arguments in
`hc_args[][]`, in the order of the comments in `std.c`, for the emulator
probe to read through the link map. It takes nothing.

It also uses the helpers: `core_timer` (every 8th tick), `core_post` (once
per 1024 audio blocks from `ev_render_in`), `core_setting_add` (a STD CHECK
row in SETTINGS, which arms and disarms it), `core_redraw`, and while armed
`core_fill`, `core_px`, `core_text` and `core_blit` (a test pattern over the
screen's right half) and `core_led_set` (LED 0).

The probe's counter names, for `HCNAMES`:

```
boot_done,tick,crash,usb,key,enc,draw,key_leds,settings,view,mode,midi_in,sysex_in,midi_cc,midi_pc,midi_out,seq_tick,pattern,mute,project,clip,render_in,voice_start,timed,posted,select,drawn,param_turn,param_set,seq_midi,voice_end
```

```bash
python -m elekloader.sdk.build mods/core --stock Digitakt_OS1.53.syx
python -m elekloader.sdk.build examples/std-check-dt1 --stock Digitakt_OS1.53.syx
python -m elekloader.patch --stock Digitakt_OS1.53.syx \
    --mod mods/core/out/core-5.1.elemod --mod examples/std-check-dt1/out/std-check-0.1.elemod \
    --out dt-std.syx --version SD53
```

Checked in digikit's emulator only (the core's README, "Standard events
(5.1)").
