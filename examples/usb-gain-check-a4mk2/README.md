# usb-gain-check (Analog Four MKII, core-a4mk2 0.16)

A test for core-a4mk2's held USB input gain (`core_usb_in_gain`,
docs/ADAPTING.md, "USB input gain (core-a4mk2 0.16,
Analog Four MKII)"), on screen. `check.c`'s header says what it does.

It holds the USB input at AUDIO ROUTING's USB TO MAIN [dB] top step (+18)
for as long as it runs: it is a test, not for a project you keep.

```bash
python -m elekloader.sdk.build examples/usb-gain-check-a4mk2 --stock Analog-Four_MKII_OS1.56.syx
```
