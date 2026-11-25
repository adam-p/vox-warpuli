"""Onset bursts in the FM carrier prototype: flat (one held sung pitch) in the vocoder zone, the
Level 1 CV stepping F#3, C#4, A3, A3 at 2.5 steps a second (Adam's sequence); per step, the
loudest 2 ms in the first 80 ms over the median of the step's second half, by note (median and
largest over the render). Also each render's overall level and how far its harmonics (A3's, over
the steps on A3) are from the saw's, to see what a whitening floor costs the FM's character.

    uv run --with numpy bursts.py
"""
import subprocess
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
S = HERE.parent
WASM = HERE / 'build/warps.wasm'
VOICE = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/flat/inputs/modulator_32k.wav')
STEP = 12800
NOTES = ['F#3', 'C#4', 'A3', 'A3 again']
CASES = [
    ('saw', [1]),
    ('FM x1 depth 0.3, whitened', [0, 0, 0.3, 0, 0, 1]),
    ('FM x1 depth 0.3, off', [0, 0, 0.3, 0, 0, 0]),
    ('FM x1 depth 0.6, off', [0, 0, 0.6, 0, 0, 0]),
    ('FM x2 depth 0.3, off', [0, 1, 0.3, 0, 0, 0]),
    ('FM x3 depth 0.3, off', [0, 2, 0.3, 0, 0, 0]),
    ('FM x0.5 depth 0.3, off', [0, 3, 0.3, 0, 0, 0]),
    ('FM x1.5 depth 0.3, off', [0, 4, 0.3, 0, 0, 0]),
    ('FM x1.41 depth 0.3, off', [0, 5, 0.3, 0, 0, 0]),
    ('FM x1 depth 0.3 feedback 0.5, off', [0, 0, 0.3, 0.5, 0, 0]),
]


def render(tests):
    path = HERE / 'bursts_tmp.wav'
    subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(VOICE), str(path), '0.5', '0.1875', '0.087', '0',
                    'carrier=1', 'seq=0,0.58333,0.25,0.25:2.5', 'tests=' + ','.join(map(str, tests))],
                   check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return y


def harmonics(y, f0=220.0, n=4096):
    rows = []
    for k in range(1, len(y) // STEP - 1):
        if k % 4 != 2:
            continue
        seg = y[k * STEP + STEP // 2:k * STEP + STEP // 2 + n]
        if len(seg) == n:
            rows.append(np.abs(np.fft.rfft(seg * np.hanning(n))) ** 2)
    p = np.mean(rows, axis=0)
    f = np.fft.rfftfreq(n, 1 / 32000)
    h = np.array([p[np.abs(f - k * f0) < 10].max() for k in range(1, 21)])
    db = 10 * np.log10(h + 1e-20)
    return db - db.mean()


saw_harmonics = None
for name, tests in CASES:
    y = render(tests)
    hop = 64
    e = 20 * np.log10(np.sqrt(np.mean(y[:len(y) // hop * hop].reshape(-1, hop) ** 2, axis=1)) + 1e-9)
    per = STEP // hop
    over = {n: [] for n in NOTES}
    for k in range(1, len(e) // per - 1):
        seg = e[k * per:(k + 1) * per]
        body = np.median(seg[per // 2:])
        if body < -60:
            continue
        over[NOTES[k % 4]].append(seg[:40].max() - body)
    h = harmonics(y)
    p = np.abs(np.fft.rfft(y)) ** 2
    f = np.fft.rfftfreq(len(y), 1 / 32000)
    centroid = (f * p).sum() / p.sum()
    if saw_harmonics is None:
        saw_harmonics = h
    print(f'{name}: ' + ', '.join(f'{n} {np.median(v):+.1f} (max {np.max(v):+.1f})' for n, v in over.items())
          + f'; level {20 * np.log10(np.sqrt(np.mean(y ** 2))):.1f} dBFS; centroid {centroid:.0f} Hz; harmonics from the saw\'s {np.mean(np.abs(h - saw_harmonics)):.1f} dB')
