# route-hold-check (Analog Rytm MKII, core-ar2 0.31)

A test for core-ar2's routing holds (`core_route_hold`, `routehold.s`,
docs/ADAPTING.md "Routing holds (core-ar2 0.31, Analog Rytm MKII)"), on
screen. `check.c`'s header says what it does.

At the first tick it runs eight checks of the hold's rules and shows how
many passed (`C8` is all). PLAYMODE then steps the hold on track 1 (BD):
none, out of the main mix, out of the send to the effects, both, both with
the bypass set, none again. A bottom bar on the main screen (hidden while a
menu or window is up, so AUDIO ROUTING's rows stay readable) shows the
step, the bypass, the checks passed, the audio blocks since an
Overbridge host last sent audio and (0.2, core-ar2 0.36) the two masks
`core_route_masks` gives, in hex. AUDIO ROUTING's ROUTE TO MAIN and SEND TO
FX are never written.

It is a test, not for a project you keep.

```bash
python -m elekloader.sdk.build examples/route-hold-check-ar2 --stock Analog-Rytm_MKII_OS1.74.syx
```
