# SPDX-License-Identifier: GPL-2.0-or-later
"""core-ar2's dial scale (mods/core-ar2/scale.c), built for the computer with tests/core_ar2_scale_host.c:
the held trig's and held scene's turn through the scale for an entry with its own show and unshow (0.23,
issue 449), a scene's turn through its shift on a field wider than 7 bits, the dial clamp before such an unshow, and the linear map left as it was.

    python tests/test_core_ar2_scale.py

Needs a C compiler (cc)."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'mods', 'core-ar2', 'scale.c')

# Z: 7 zones, lo 0 18 36 54 73 91 109, show = zone index, unshow = zone lo (issue 449's knob).
# F: 0..15, show 8 dial steps a value (finer than a field step). M: show only. B: core's linear map.
# X: no entry. W: 0..255 (a scene's shift 1), one dial step a value below 64, one per three above.
# (query, expected, why)
CASES = [
    ('custom Z', 1, 'own show and unshow'),
    ('custom F', 1, 'own show and unshow'),
    ('custom M', 0, 'show only: not the scale path ("both or neither")'),
    ('custom B', 0, "core's linear map keeps the field step"),
    ('custom X', 0, 'no entry'),
    ('turn Z 41 64 1', 54, 'a part detent up from inside a zone: the next zone, not back to its own lo'),
    ('turn Z 36 64 1', 54, 'a detent up from a zone lo'),
    ('turn Z 41 0 1', 41, 'delta 0 leaves the value'),
    ('turn Z 41 -64 1', 18, 'a turn down from inside a zone: the previous zone lo, as Sidecar 0.5.x'),
    ('turn Z 36 -256 1', 18, 'a detent down from a zone lo'),
    ('turn Z 0 768 1', 54, 'a fast turn: three whole dial steps, three zones'),
    ('turn Z 41 -768 1', 0, 'a fast turn down past the bottom: min'),
    ('turn Z 127 256 1', 127, 'the top stays the top (the dial clamps, the field step clamps)'),
    ('turn Z 0 -256 1', 0, 'the bottom stays the bottom'),
    ('turn Z 109 64 1', 110, 'top zone, turning up: no zone to go to, so one field step'),
    ('turn F 5 64 1', 6, 'a show finer than a field step: one field step'),
    ('turn F 5 -64 1', 4, 'and down'),
    ('turn F 5 2048 1', 6, 'eight dial steps make one field step'),
    ('turn F 5 2304 1', 6, 'nine round to the same value'),
    ('turn F 5 64 4', 9, "a scene's coarse unit"),
    ('turn F 14 64 4', 15, 'the unit clamps to max'),
    ('scene W 10 256 1', 11, 'a scene turn up through the shift: a one-value move would vanish in >> 1 (PR 458)'),
    ('scene W 10 -256 1', 9, 'and down'),
    ('scene W 50 256 1', 51, 'above 64 a dial step is three values: kept, one scene unit'),
    ('scene W 127 256 1', 127, 'the top stays the top'),
    ('scene W 0 -256 1', 0, 'the bottom stays the bottom'),
    ('turn W 20 256 2', 22, 'the same move without the shift: at least one unit'),
    ('turn W 100 256 2', 103, 'a move of more than one unit is kept'),
    ('unshow Z 32512', 109, 'CC 127 (127 << 8) on a 7-entry table: clamped to show(max), not read past its end'),
    ('unshow Z -512', 0, 'below show(min): clamped'),
    ('unshow Z 512', 36, 'inside: as the table says'),
    ('unshow M 40960', 19, 'show only: the linear unshow, not clamped (as before)'),
    ('unshow B 32512', 15, "the linear map as before"),
    ('show B 15', 127 << 8, "the linear map's top"),
    ('unshow X 25600', 100, 'no entry: the dial is the field'),
]


def build(work):
    exe = os.path.join(work, 'core_ar2_scale_host')
    subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-o', exe, os.path.join(HERE, 'core_ar2_scale_host.c'), SRC],
                   check=True)
    return exe


def main():
    with tempfile.TemporaryDirectory() as work:
        exe = build(work)
        bad = 0
        for q, want, why in CASES:
            r = subprocess.run([exe], input=q + '\n', capture_output=True, text=True)
            got = r.stdout.strip() if r.returncode == 0 else 'exit %d' % r.returncode
            if got != str(want):
                bad += 1
                print('FAIL %-22s got %s, want %s: %s' % (q, got, want, why))
        print('%d of %d cases passed' % (len(CASES) - bad, len(CASES)))
        return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
