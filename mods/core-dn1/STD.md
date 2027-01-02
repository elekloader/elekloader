# core-dn1: the standard events

## Standard events (5.6)

std1 (docs/ADAPTING.md, "Standard events (std1)"; `elekloader/sdk/include/std1.h`):
[std.c](std.c)'s first comment lists the thunks, [stdui.s](stdui.s) the
firmware locations they use. The Digitone's numbers are in
`elekloader/sdk/include/digitone-mk1/` `keys.h` (key ids, encoders,
`CORE_TICK_HZ` 30), `leds.h` (LED ids, palette colours, `core_led_set`),
`params.h` (tracks, parameter ids), `ports.h` and `ui.h` (modes, mute scopes,
view ops, `PATTERN_CHANGED`). Test mod:
[std-check-dn1](../../examples/std-check-dn1).

| std1 event | served by | what it reports |
|---|---|---|
| `ev_boot` | thunk, `std_boot` | core.s's .boot (`BOOT_INIT`): after the mods' RAM image is copied and their .bss cleared, before the OS |
| `ev_boot_done` | native `ev_boot_ui` | the init task, once: the project loaded, the engine and the MIDI task built, the UI task about to start |
| `ev_idle` | native `ev_idle` | the same prototype |
| `ev_tick` | native `ev_tick` | its first part (`ctrl` is not passed on); `core_redraw`, `core_post` and `core_timer` run from core's own first and last handlers |
| `ev_crash` | native `ev_crash` | the same prototype: the exception frame, interrupts masked |
| `ev_usb` | thunk, `std_usb` | native `ev_usb` may come at interrupt level: the level is kept and reported at the next `ev_tick`, in the UI task, once per change |
| `ev_key` | thunk, `std_key` | native `ev_key` (order 0): the KeyEvent's id (`KEYID_*`); flags FUNC, DOUBLE and REPEAT as the firmware's, PRESS while down, RELEASE on any release (stock marks only a tap's) |
| `ev_draw` | native `ev_draw` | its first part (the frame's Bitmap); `core_px`, `core_fill`, `core_text`, `core_blit` turn its rows (y 0 the bottom) to std1's (0 the top) |
| `ev_key_leds` | native `ev_key_leds` | the same prototype (the LedManager); `core_led_set` sets an LED through its setter |
| `ev_enc` | thunk, `std_enc` | native `ev_enc` (order 0): encoders A-H as 0-7, the turn in the panel's counts (4 a detent); the LEVEL/DATA knob is not reported (its id is not confirmed) |
| `ev_settings` | native `ev_settings` | the same prototype; `core_setting_add` builds the row as `core_additem` does (rows.s's pool) |
| `ev_view` | thunk, `std_view` | native `ev_view`: a push (`VIEW_PUSH`, the view), a page key's replace as `VIEW_POP` of the old page and `VIEW_PUSH` of the new; the sweep core calls "pop" carries no view and is not reported; a take is not honoured |
| `ev_mode` | thunk, `std_mode` | the editor state's GRID, LIVE and STEP REC bytes (+0x168..+0x16a), compared at each tick |
| `ev_param_turn` | native `ev_param_turn` | the same prototype (knob 0-7) |
| `ev_param_set` | thunk, `std_param_set` | native `ev_param_set`, the stock setter's commits to a synth track's sound (track, id, the 8.8 value), as it is about to write it; a commit to the held steps' locks is not reported |
| `ev_midi_in` | thunk, `std_midi_in` | native `ev_midi_in`: the source as `PORT_DIN` (8, 0x10) or `PORT_USB` (2, 4) |
| `ev_sysex_in` | thunk, `std_sysex_in` | native `ev_sysex` (every SysEx but F0 7E), the port as for `ev_midi_in` |
| `ev_midi_cc` | native `ev_midi_cc` | the same prototype (track 0-8 by MIDI CONFIG's channels) |
| `ev_midi_pc` | native `ev_midi_pc` | the same prototype |
| `ev_midi_out` | thunk, `std_midi_out` | native `ev_midi_out`, the port switch's sends: `PORT_USB`, `PORT_DIN`, both, or `PORT_ANY` for MIDI CONFIG's own choice. The switch takes the length first and the bytes second (core3.h's `ev_midi_out_fn` names them the other way round); the thunk passes them in std1's order |
| `ev_seq_midi` | native `ev_seq_midi` | the same prototype (buffer 0 or 1) |
| `ev_seq_tick` | native `ev_seq_tick` | the same prototype |
| `ev_pattern` | thunk, `std_pattern` | pre 0 only: the playing pattern (`fw_pattern`'s index in `fw_patterns`) changed, compared at each tick; the requests (pre 1) are not reported yet |
| `ev_mute` | thunk, `std_mute` | native `ev_mute`: track 0-7, scope its where (global, pattern, song row); native `ev_mute` is an observer, so a take is not honoured |
| `ev_project` | not mapped | core's project hooks call only `core_projdata`'s `loaded`; serving it needs a hook of its own at the loads and the new project (a core block there would put a list in every save) |
| `ev_clip` | not mapped | no native event: the clipboard workers (hunt-dn1.md) need sites of their own |
| `ev_render_in` | native `ev_render_in` | the same prototype |
| `ev_voice_start` | native `ev_voice_on` | its first part (voice, track), where the note-on loop stores the voice's pitch word |
| `ev_voice_end` | native `ev_voice_free` | the same prototype |

## How it is built

A mod with `"events": "std1"` links on the Digitone mk1
too. The `std` map in mod.json sends 27 of std1's 29 events to core's tables:
fifteen native ones, and twelve `std_` tables that core's own handlers of its
events (subscribed in mod.json), .boot (`BOOT_INIT`) and its first `ev_tick`
handler call with the arguments converted. No new site; the native events and
their behaviour do not change, and with no std mod the handlers return at
once. The helpers std1.h names (`core_redraw`, `core_post`, `core_timer`,
`core_setting_add`, `core_px`, `core_fill`, `core_text`, `core_blit`) and
`core_led_set`, with the Digitone's numbers in
`elekloader/sdk/include/digitone-mk1/` `keys.h`, `leds.h`, `params.h`,
`ports.h` and `ui.h`. Three defsyms more: `BOOT_INIT`, `LED_SET` (the
LedManager's setter, 0x40016e62 in both versions) and `EDIT_STATE` (the
editor state's global, 0x419efdd8, 1.44 0x419f0dd8).
