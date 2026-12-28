"""How close the stored voice's formats come to the recording, through the vocoder: the RMS
difference of 28 ERB-spaced band levels (100 Hz to 10 kHz) in 16 ms frames, over the bands
within 35 dB of the recording's loudest, against the recording's own render (pcm_ZONE.f32).
pcmhalf is the recording started half an analysis hop later: the difference the vocoder
makes to itself.

  uv run --with scipy python compare.py DIRECTORY NAME...
"""
import sys

import numpy as np
from scipy.signal import stft

D = sys.argv[1]
SR = 32000


def erb(f):
    return 21.4 * np.log10(1 + 0.00437 * f)


edges = (10 ** (np.linspace(erb(100), erb(10000), 29) / 21.4) - 1) / 0.00437


def levels(name, delay=0):
    x = np.fromfile(f'{D}/{name}.f32', '<f4')[int(0.6 * SR) + delay:]
    f, _, z = stft(x, SR, nperseg=1024, noverlap=512)
    p = np.abs(z) ** 2
    bands = np.stack([p[(f >= lo) & (f < hi)].sum(0) for lo, hi in zip(edges[:-1], edges[1:])])
    return 10 * np.log10(bands + 1e-13), 10 * np.log10(np.mean(x ** 2) + 1e-13)


print(f'{"zone":6s}{"stored as":12s}{"all":>7s}{"<1k":>7s}{"1-4k":>7s}{"4-7k":>7s}{">7k":>7s}{"level":>8s}{">7k bias":>9s}')
for zone in ('voc', 'chan', 'form'):
    reference, loud = levels(f'pcm_{zone}')
    centres = np.sqrt(edges[:-1] * edges[1:])
    for name, delay in [('pcmhalf', 128)] + [(n, 0) for n in sys.argv[2:]]:
        other, level = levels(f'{name}_{zone}', delay)
        n = min(reference.shape[1], other.shape[1])
        a, b = reference[:, :n], other[:, :n]
        keep = a > a.max() - 35
        row = [np.sqrt(np.mean((a - b)[keep & band[:, None]] ** 2)) for band in
               (centres > 0, centres < 1000, (centres >= 1000) & (centres < 4000),
                (centres >= 4000) & (centres < 7000), centres >= 7000)]
        print(f'{zone:6s}{name:12s}' + ''.join(f'{v:7.1f}' for v in row) + f'{level - loud:+8.1f}'
              f'{np.mean((b - a)[keep & (centres >= 7000)[:, None]]):+9.1f}')
