"""Each release from freeze against the render that never froze: the loudest 5 ms
RMS in the 300 ms after the release, in each, and the 10 ms just before it."""
import wave

import numpy as np

S = 'C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad/spike/'
RATE = 32000


def read(name):
    with wave.open(S + name + '.wav') as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def db(x):
    return 10 * np.log10(np.mean(x ** 2) + 1e-12)


def loudest(x, a, b):
    n = int(0.005 * RATE)
    best, where = -200.0, a
    for i in range(a, b - n, n // 2):
        d = db(x[i:i + n])
        if d > best:
            best, where = d, i
    return best, where


for voice in ['flat', 'fortuneteller']:
    for algo in ['0.0825', '0.5', '0.9', '0.985']:
        control = read(f'{voice}_{algo}_control')
        for mode in ['now', 'scan']:
            x = read(f'{voice}_{algo}_{mode}')
            rows = []
            t = 3.0
            while (t + 0.3) * RATE < len(x) and t < 13.5:
                r = int(t * RATE)
                a, ai = loudest(x, r, r + int(0.3 * RATE))
                c, _ = loudest(control, r, r + int(0.3 * RATE))
                rows.append((a - c, (ai - r) / RATE * 1000, a, db(x[r - 320:r])))
                t += 3.0
            excess = ' '.join(f'{e:+5.1f}@{ms:3.0f}ms' for e, ms, _, _ in rows)
            print(f'{voice:13s} algo {algo:6s} {mode:4s} excess over control: {excess} | peak {np.abs(x).max():.2f} ctl {np.abs(control).max():.2f}')
