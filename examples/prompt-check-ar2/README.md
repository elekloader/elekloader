# prompt-check (Analog Rytm MKII)

A test for [core-ar2](../../mods/core-ar2)'s text prompt
(docs/ADAPTING.md, "Text prompt (core-ar2 0.34, Analog Rytm MKII)"), used the way
TempoSlice's editor uses it: the mod draws a full-screen overlay at `ev_draw`
and takes every key at `ev_key` (NO aside), and YES (on its release) opens
stock's FILE NAME screen with the text `SOURCE NAME`. While the prompt is up
the overlay neither draws nor takes keys; afterwards it shows the counts and
the last text. What it records, in its exported `pc_check` and on screen, is
in the comment at the top of `pc.c`.

An emulator run: after boot, YES opens the prompt, UP changes the first
character, YES closes it (YES 1, the changed text); YES and NO open and
cancel one (NO 1); a third YES opens one, which shows that the cancelled
prompt's view was let go.
