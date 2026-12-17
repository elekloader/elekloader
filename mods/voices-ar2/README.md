# voices-ar2

Digital voices for the Analog Rytm MKII (core-ar2 0.13 or later, OS 1.74),
with the names of Modwerk's Analog Rytm MKII base, so that Modwerk's voice
machines (analog-bd, mono-synth, rave-stab) link on core-ar2 and run
unchanged. It is the base's `voice.c`, `voice.s` and `sections.c` (from
repeat98/modwerk 0c070e1, by repeat98 and npp1993), as they are but for
their include paths.

A machine in a hidden slot (core-ar2's `core_machines`) that makes its
sound in software declares a `struct mw_voice` in `mw_voices` and calls
`mw_voice_run` from its engine; this mod does the rest on every physical
voice: the trig (stock's silence of the voice's analog circuit, the
velocity, the note's pitch ratio), the eight live knob words, the stream
that the mixer sends through the voice's own filter, amp and overdrive, the
end of a hit, up to eight types stepped by a tap of one encoder (kept in
the sound), the SYNTH page's dials and numbers, and a CPU meter per slot.
The record, the play state and the DSP helpers are
[analog-rytm-mk2/modwerk/voice.h](../../elekloader/sdk/include/analog-rytm-mk2/modwerk/voice.h)
and [dsp.h](../../elekloader/sdk/include/analog-rytm-mk2/modwerk/dsp.h),
Modwerk's `modwerk/voice.h` and `modwerk/dsp.h` as they are.

| | |
|---|---|
| needs | core-ar2 0.13 or later (machines in the hidden slots, `core_params`) |
| sites | 4: the call that applies a sound to a track, its `lea 0x8000ea0c,%a0` at 0x4011f654 (`jsr`, 6 bytes: `ev_sound_applied`); the machine list's section lookup, 0x400df664 (`jmp`, 6 bytes), and its two comparators, 0x400bdc5e and 0x400bde1c (`jmp`, 8 bytes each) |
| exports | `mw_voice_run`, `mw_voice_meter` |
| declares | `mw_voices` (`struct mw_voice`), `ev_sound_applied` (`void f(void *sound, int track)`), `mw_machine_sections` (4-byte records `{slot, section, 0, 0}`) |
| storage | `mw_voice_type` (sound, 3 bits) |
| RAM | 4.4 KB code and data, 1.5 KB `.bss` |

**The machine list's sections.** Stock files each machine under a section
from a 34-byte table, so a machine in a hidden slot sorts above the BD
machines, and its two comparators throw for an SY machine they don't know.
A machine mod names its slot's section in `mw_machine_sections`
(`{"to": "mw_machine_sections", "order": 50, "data": "290b0000", "relocs": []}`
is slot 41 under SY); SY machines sort after stock's three
(`tests/test_voices_ar2_host.py` runs `sections.c` on the computer).

What differs from Modwerk's builds: nothing in a project. The type field
is a core-ar2 sound field of this build's layout, so a sound saved by a
Modwerk build loads with type 0.

Built and linked with core-ar2 0.22 and stock 1.74: on its own, with
sendbus-ar2 and amp-ar2, with each of analog-bd, rave-stab and mono-synth
(with amp-ar2), and with all eight Modwerk mods these companions serve
(`tests/test_rytm_mk2.py`, `test_modwerk_companions`). Not run in an
emulator or on a unit.
