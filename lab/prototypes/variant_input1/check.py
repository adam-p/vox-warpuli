"""Checks for the input 1 prototype: "as now" against the fork's simulator (identical), and per
carrier and input 1 source, each mode's level (K-weighted, dBFS) and how far its long-term
third-octave spectrum is from "as now" (mean absolute dB, levels matched); also the largest
sample step (clicks) and any non-finite output. Vocoder zone, fortuneteller, Level 1 at A2.

    uv run --with numpy --with scipy check.py
"""
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

S = Path(__file__).resolve().parent.parent
HERE = Path(__file__).resolve().parent
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
FORK_WASM = LAB / 'build/web/warps.wasm'
WASM = HERE / 'build/warps.wasm'
VOICE = LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'
ALG = 0.004 + 0.5 * (1 - 2 * 0.004) / 6
LEVEL_1 = (45 - 24) / 60  # A2 on the Level 1 knob.
EDGES = 100 * 2 ** (np.arange(0, 19) / 3)


def render(wasm, carrier, source, tests=None, timbre=0.0):
    path = HERE / 'check_tmp.wav'
    args = ['node', str(S / 'render_ext_cv.mjs'), str(wasm), str(VOICE), str(path), str(LEVEL_1), '0.1875',
            str(ALG), str(timbre), f'carrier={carrier}', f'input1={source}:5:82.41']
    if tests:
        args.append('tests=' + ','.join(map(str, tests)))
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return y


def k_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    return 10 * np.log10(np.mean(lfilter(b2, a2, lfilter(b1, a1, x)) ** 2) + 1e-12) - 0.691


def bands(x, n=2048):
    frames = len(x) // n
    p = np.mean(np.abs(np.fft.rfft(x[:frames * n].reshape(frames, n) * np.hanning(n), axis=1)) ** 2, axis=0)
    f = np.fft.rfftfreq(n, 1 / 32000)
    b = np.array([p[(f >= lo) & (f < hi)].sum() for lo, hi in zip(EDGES[:-1], EDGES[1:])])
    db = 10 * np.log10(b + 1e-20)
    return db - db.mean()


for carrier, name in ((1, 'saw'), (2, 'swarm'), (3, 'noise')):
    fork = render(FORK_WASM, carrier, 'sine')
    now = render(WASM, carrier, 'sine', [0])
    print(f'{name}, sine into input 1: "as now" against the fork: '
          + ('identical' if np.array_equal(fork, now) else f'DIFFERS by up to {np.abs(fork - now).max():.5f}'))
    for source in ('sine', 'drums'):
        base = render(WASM, carrier, source, [0])
        for label, tests in (('as now', [0]), ('comb, replacing', [1, 0.5, 0]), ('comb, added', [1, 0.5, 1]),
                             ('comb, ducking', [1, 0.5, 2]), ('FM x1', [2, 0.125]), ('FM x4', [2, 0.5]), ('FM x8', [2, 1.0])):
            y = render(WASM, carrier, source, tests)
            bad = '' if np.all(np.isfinite(y)) else ' NON-FINITE'
            d = np.mean(np.abs(bands(y) - bands(base)))
            print(f'  {name}, {source}, {label}: {k_db(y):6.1f} dBFS; spectrum from "as now" {d:4.1f} dB; '
                  f'largest step {np.abs(np.diff(y)).max():.3f}{bad}')
