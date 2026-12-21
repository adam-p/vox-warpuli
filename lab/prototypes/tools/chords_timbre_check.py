"""Where the chords zone's Timbre changes the sound: band levels (ERB-spaced, 50 Hz
to 10 kHz) of each position's window, the change between neighbouring
positions, and, per chord, the change made by the voicing, by the sub-octave,
and by arriving at the chord. Distances are the RMS over the bands within 30 dB
of the loudest of the two windows' band level differences, in dB.

  uv run --with scipy python chords_timbre_check.py <name.f32>

The input is render_steps.mjs's output at 241 Timbre positions from 0 to 1, 1.5 s each
(48000 samples), in the chords zone, e.g. (from lab/, ALGO the zone's centre, 0.582667):

  node prototypes/tools/render_steps.mjs BUILD renders/flat/inputs/modulator_32k.wav saw.f32 \\
      pots=0.5,0.1875,ALGO,0 carrier=1 start=1.8
"""
import sys

import numpy as np
from scipy.signal import welch

SR = 32000
path = sys.argv[1]
steps = 241
window = 48000
x = np.fromfile(path, '<f4').reshape(steps, window)

# ERB-rate band edges, 50 Hz to 10 kHz.
def erb_rate(f):
    return 21.4 * np.log10(1 + 0.00437 * f)

def erb_inverse(e):
    return (10 ** (e / 21.4) - 1) / 0.00437

edges = erb_inverse(np.linspace(erb_rate(50), erb_rate(10000), 41))
f, p = welch(x, SR, nperseg=8192, axis=1)
bands = np.stack([p[:, (f >= lo) & (f < hi)].sum(1) for lo, hi in zip(edges[:-1], edges[1:])], 1)
levels = 10 * np.log10(bands + 1e-14)
centres = np.sqrt(edges[:-1] * edges[1:])


def distance(a, b):
    la, lb = levels[a], levels[b]
    keep = np.maximum(la, lb) > max(la.max(), lb.max()) - 30
    d = la[keep] - lb[keep]
    return np.sqrt(np.mean(d ** 2)), centres[keep][np.argmax(np.abs(d))], np.abs(d).max()


def loudness(i):
    return 10 * np.log10(np.mean(x[i] ** 2) + 1e-14)


# The root: the strongest peak from 60 to 400 Hz at Timbre 0 (unison, close).
fine_f, fine_p = welch(x[0], SR, nperseg=32768)
sel = (fine_f > 60) & (fine_f < 400)
root = fine_f[sel][np.argmax(fine_p[sel])]
print(f'{path}: root about {root:.1f} Hz; loudness at Timbre 0 {loudness(0):.1f} dBFS')

adjacent = np.array([0.0] + [distance(i - 1, i)[0] for i in range(1, steps)])
print('\nNeighbouring positions (each 1/240 of the knob) that changed by more than 1 dB:')
for i in np.nonzero(adjacent > 1.0)[0]:
    d, fc, mx = distance(i - 1, i)
    print(f'  Timbre {i / 240:.3f} (step {i // 40} + {i % 40:2d}/40): {d:4.1f} dB, most at {fc:5.0f} Hz ({mx:4.1f} dB)')
print(f'  median neighbouring change {np.median(adjacent[1:]):.2f} dB')

names = ['unison', 'fifth', 'fifth and octave', 'major', 'minor', 'sus4']
print('\nPer chord (positions within the step out of 40; close 0-13, open 14-39, sub from 24):')
print(f'  {"chord":18s} {"arrive":>14s} {"close drift":>12s} {"voicing":>14s} {"sub fade":>14s} {"loud close/open/end":>22s}')
for c, name in enumerate(names):
    b = 40 * c
    arrive = distance(b - 1, b + 5) if c else (0, 0, 0)
    drift = distance(b + 3, b + 12)
    voicing = distance(b + 12, b + 22)
    sub = distance(b + 22, min(b + 39, steps - 1))
    loud = f'{loudness(b + 12):5.1f}/{loudness(b + 22):5.1f}/{loudness(min(b + 39, steps - 1)):5.1f}'
    print(f'  {name:18s} {arrive[0]:5.1f} @{arrive[1]:5.0f} {drift[0]:12.2f} {voicing[0]:5.1f} @{voicing[1]:5.0f} '
          f'{sub[0]:5.1f} @{sub[1]:5.0f} {loud:>22s}')
np.save(path.replace('.f32', '_levels.npy'), levels)
np.save(path.replace('.f32', '_adjacent.npy'), adjacent)
