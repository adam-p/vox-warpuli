"""The twelve chords prototype's checks, on render_steps.mjs's outputs in a directory
(argument), at the chords zone's centre (0.582667), saw at Level 1's noon (F#3, about
184.6 Hz), flat's held vowel from 1.8 s: tour_close.f32 (the 12 chords' centres, n / 11,
close, 1.2 s windows) and tour_sub.f32 (each chord twice, the sub-octave test control at 0
then 1, 1.0 s windows). Prints, for each chord, whether each upper note's fundamental stands
10 dB over the median of every chord's upper-note frequencies (the root's second harmonic,
2:1, always does, so it counts as found only for the chords that have it), and the sub-octave's
share of the power below 138 Hz without and with it.

  uv run --with scipy python check.py <directory>
"""
import sys

import numpy as np
from scipy.signal import welch

D = sys.argv[1]
ROOT = 184.6
CLOSE = [[], [1.5], [1.5, 2], [9 / 8, 1.5], [4 / 3, 1.5], [1.25, 1.5], [1.25, 5 / 3], [1.25, 15 / 8],
         [1.25, 7 / 4], [1.2, 1.5], [1.2, 9 / 5], [1.2, 7 / 5]]
NAMES = ['unison', 'fifth', 'fifth and octave', 'sus2', 'sus4', 'major', 'major 6', 'major 7',
         'dominant 7', 'minor', 'minor 7', 'diminished']


def level(f, p, hz):
    k = (f > hz * 0.985) & (f < hz * 1.015)
    return 10 * np.log10(p[k].max() + 1e-14)


x = np.fromfile(f'{D}/tour_close.f32', '<f4').reshape(12, -1)
candidates = sorted({r for c in CLOSE for r in c})
print('close tour: each upper note found at its fundamental (10 dB over the median of the candidates)?')
ok = True
for i, w in enumerate(x):
    f, p = welch(w, 32000, nperseg=32768)
    lv = {r: level(f, p, ROOT * r) for r in candidates}
    median = np.median(list(lv.values()))
    missing = [round(r, 3) for r in CLOSE[i] if lv[r] - median <= 10]
    ok &= not missing
    print(f'  {NAMES[i]:16s} {[round(r, 3) for r in CLOSE[i]]} {"ok" if not missing else f"MISSING {missing}"}')
s = np.fromfile(f'{D}/tour_sub.f32', '<f4').reshape(24, -1)
print('sub tour: power below 138 Hz over the whole, without / with the sub-octave:')
for i in range(12):
    shares = []
    for j in (0, 1):
        f, p = welch(s[2 * i + j], 32000, nperseg=8192)
        shares.append(10 * np.log10(p[f < 138].sum() / p.sum()))
    print(f'  {NAMES[i]:16s} {shares[0]:6.1f} / {shares[1]:6.1f} dB')
print('every chord\'s notes found' if ok else 'SOME NOTES MISSING')
