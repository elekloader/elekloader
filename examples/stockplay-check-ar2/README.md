# stockplay-check (Analog Rytm MKII)

A test for [smpl-machines](../../mods/smpl-machines)' `SMPL_STOCK_PLAY` and
core-ar2's sample span (docs/ADAPTING.md, "Sample services (core-ar2 0.34,
Analog Rytm MKII)"). It adds one SMPL machine, SPAN, which a sound
picks in the sound setup menu's SMPL MACH row. The machine leaves
stock's sample layer playing; on each trig its engine sets the track's span
from its OFS knob (knob E, on STA's record): start OFS x 8192 frames, end
half a second (22050 frames) later; at OFS 127 it drops the trig
(`smpl_trig_drop`) instead. Its other knobs are stock's, and END is
blank, since the span replaces it. A track that stops running the machine
has its span cleared at the next UI tick. `spc_check` in `check.c` counts
trigs, spans set, spans cleared and trigs dropped, for a probe's readback.

What a run should show: a sound on SPAN plays its sample (not
silence), each trig plays half a second from OFS x 8192 frames whatever
STA and END held, OFS at 127 plays nothing, and a change back to DEFAULT plays the sample from STA to
END again.

Not yet run on a unit.

```bash
# needs m68k-linux-gnu binutils and gcc (or set ELEKLOADER_CROSS to another prefix)
python -m elekloader.sdk.build mods/core-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build mods/smpl-machines --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build examples/stockplay-check-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.patch --stock Analog-Rytm_MKII_OS1.74.syx \
    --mod mods/core-ar2/out/core-0.17.elemod --mod mods/smpl-machines/out/smpl-machines-0.3.elemod \
    --mod examples/stockplay-check-ar2/out/stockplay-check-0.1.elemod \
    --out ar-stockplay.syx --version SPC1
```
