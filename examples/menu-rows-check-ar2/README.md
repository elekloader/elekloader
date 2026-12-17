# menu-rows-check (Analog Rytm MKII)

A check of core-ar2 0.36's menu rows and record events (docs/ADAPTING.md,
"Menu rows" and "Record events"). It adds three rows through
`core_menu_rows`: K0 before the KIT menu's first row, K2 after its second
(LOAD KIT), and T1 after the TRACK menu's first (TRIGS SETUP). Each row's
label reads, for example, `K0 M1 I1.2 S0 G0 F0`: M its maker's calls,
then what `ev_ext` told: I stamp changes and, after the dot, the last
one's reason (2 is a load), S splits, G records given, F records freed,
L when events were lost. K2 shows `ev_kit`'s counts instead: V kits
saved, R reloaded, P pushed. T1 shows `ev_machine_set`'s: B calls before
the SRC machine setter, A after, N the machine last asked for. K3, after
the KIT menu's third row, shows `ev_clip`'s (as `std_clip`): C the posts,
L the last as kind * 10 + op, P the one before.

The KIT menu is FUNC + PLAYMODE, the TRACK menu FUNC + CHRO.

Checked in the emulator (OS 1.74, with smpl-machines and analoghealth):
after boot the three rows stand where they should, each maker called
once, and one stamp change (a load) told.
