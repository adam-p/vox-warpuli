"""Checks for the FM carrier prototype: "saw" against the fork's simulator (identical); for FM
settings, the level (K-weighted) and how different the output's harmonics are from the saw's:
the mean absolute dB difference of the first 24 harmonics' levels (each relative to their
mean), over the vowels, vocoder zone, fortuneteller, Level 1 at A2. Also the largest step and
non-finite samples.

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
VOICE = LAB / 'renders/flat/inputs/modulator_32k.wav'
ALG = 0.004 + 0.5 * (1 - 2 * 0.004) / 6
LEVEL_1 = (45 - 24) / 60  # A2.
F0 = 110.0


def render(wasm, tests=None):
    path = HERE / 'check_tmp.wav'
    args = ['node', str(S / 'render_ext_cv.mjs'), str(wasm), str(VOICE), str(path), str(LEVEL_1), '0.1875',
            str(ALG), '0', 'carrier=1']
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


def harmonics(x, n=8192):
    frames = len(x) // n
    seg = x[:frames * n].reshape(frames, n)
    loud = np.mean(seg ** 2, axis=1) > 0.1 * np.mean(seg ** 2, axis=1).max()
    p = np.mean(np.abs(np.fft.rfft(seg[loud] * np.hanning(n), axis=1)) ** 2, axis=0)
    f = np.fft.rfftfreq(n, 1 / 32000)
    h = np.array([p[np.abs(f - k * F0) < 8].max() for k in range(1, 25)])
    db = 10 * np.log10(h + 1e-20)
    return db - db.mean()


fork = render(FORK_WASM)
saw = render(WASM, [1])
print('saw against the fork: ' + ('identical' if np.array_equal(fork, saw) else f'DIFFERS by up to {np.abs(fork - saw).max():.5f}'))
base = harmonics(saw)
print(f'saw: {k_db(saw):.1f} dBFS')
for ratio in range(6):
    for depth, feedback in ((0.3, 0), (0.6, 0), (0.3, 0.6)):
        y = render(WASM, [0, ratio, depth, feedback, 0])
        bad = '' if np.all(np.isfinite(y)) else ' NON-FINITE'
        d = np.mean(np.abs(harmonics(y) - base))
        name = ['x1', 'x2', 'x3', 'x0.5', 'x1.5', 'x1.41'][ratio]
        print(f'FM {name}, depth {depth}, feedback {feedback}: {k_db(y):6.1f} dBFS; harmonics from the saw\'s {d:4.1f} dB; '
              f'largest step {np.abs(np.diff(y)).max():.3f}{bad}')
