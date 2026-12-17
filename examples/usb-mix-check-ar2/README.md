# usb-mix-check (Analog Rytm MKII, core-ar2 0.35)

A test for core-ar2's held USB return level (`core_usb_mix_gain`, `usbmix.s`,
docs/ADAPTING.md "USB return level (core-ar2 0.35, Analog Rytm MKII)"), on
screen. `check.c`'s header says what it does.

At the first tick it runs eleven checks of the hold's rules and shows how many
passed (`C11` is all). PLAYMODE then steps the hold: none (stock's level),
+4.28 dB, x2, none again. A bottom bar on the main screen (hidden while a menu
or window is up) shows the factor in force (65536 is unity), whether the mod
holds it and the checks passed. With audio from a host on MAIN L/R, each
PLAYMODE press changes its level in the Rytm's main outputs; no setting is
written.

It is a test, not for a project you keep.

```bash
python -m elekloader.sdk.build examples/usb-mix-check-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
```
