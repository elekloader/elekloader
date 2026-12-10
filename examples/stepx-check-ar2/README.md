# stepx-check (Analog Rytm MKII)

A test for [core-ar2](../../mods/core-ar2)'s per-step fields (`"scope": "step"`,
core 0.28; docs/ADAPTING.md, "Extension storage"). It declares two, `xc_a`
(8 bits, `"scope": "step"`) and `xc_b` (5 bits, the alias `"steps": true`),
and does nothing until asked.

STEPX CHECK in SETTINGS writes track 1 (BD) of the pattern playing: step s
gets `xc_a` = s + 1 and `xc_b` = 31 - s % 16.

The bottom edge of the screen (y counts from the bottom row) shows BD's
steps 1 to 16:

| where (x, y) | what |
|---|---|
| 0..47, 0..15 | `xc_a`: a column 2 pixels wide every 3 pixels, as tall as the value (up to 16) |
| 0..47, 17 | a pixel above a column whose `xc_a` is past 16 |
| 64..111, 0..15 | `xc_b`: as tall as the value less 15 (none below 16) |
| 64..111, 17 | a pixel above a step that has a trig (stock's flag word for the step, bit 0) |
| 120..123, 0..15 | the core lost a per-step value (`core_stepx_dropped`) |

After STEPX CHECK the left columns climb from 1 to 16 and the right ones fall
from 16 to 1. A trig shift, a trig copy and paste, a clear and its undo then
move the columns as stock moves the steps.
