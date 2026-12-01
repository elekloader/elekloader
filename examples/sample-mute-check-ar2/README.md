# sample-mute-check (Analog Rytm MKII)

A test for [core-ar2](../../mods/core-ar2) 0.23's `ev_sample_intake` and
`core_sample_mute` ([SKIPS.md](../../mods/core-ar2/SKIPS.md), "The
sample-layer mute (0.23)"). On every voice slot's sample start, from any
source, it opens a mute window: alternately one that starts in the trig's
block (A) and one that ends in the next trig's block (B). What it records in
`smc` is in the comment at the top of `mute.c`; a pass is `bad_muted` 0 and
`b_missed` 0 on every slot, with `loud_blocks`, `a_windows` and `b_windows`
above 0 on the slots the pattern plays, and `mutes_now - mutes_at_start`
the sum of `muted_blocks` less `muted_now`. It mutes sample layers while
the unit plays.

```bash
python -m elekloader.sdk.build mods/core-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.sdk.build examples/sample-mute-check-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
python -m elekloader.patch --stock Analog-Rytm_MKII_OS1.74.syx \
    --mod mods/core-ar2/out/core-0.23.elemod --mod examples/sample-mute-check-ar2/out/sample-mute-check-0.1.elemod \
    --out ar-mute.syx --version SM74
```
