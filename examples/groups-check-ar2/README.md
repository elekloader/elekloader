# groups-check (Analog Rytm MKII)

A test for [smpl-machines](../../mods/smpl-machines)' groups (its README,
"Groups"): four silent SMPL machines (no engine) in the list TRK + SMPL
opens. GRP A1 and GRP A2 name the group TEST A, GRP B1 names TEST B, and
GRP NONE names none. TEST A is declared twice: an outline icon at order 40,
which must win, and a solid one at order 60, which must not show. TEST B
has a checkered 13 x 12 icon. The machine ids go A1, B1, A2, NONE, so the
list's order comes from the groups, not the ids.

What the list should show: DEFAULT, a dotted divider, GRP A1 with the
outline icon left of its name, GRP A2 with none, a divider, GRP B1 with
the checkered icon, a divider, then GRP NONE (and any other ungrouped
machines in the build, by id). UP and DOWN never stop on a divider, and
the highlight never inverts an icon.
