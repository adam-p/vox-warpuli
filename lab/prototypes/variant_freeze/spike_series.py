"""The level in 8 ms steps around each release, the frozen render above the
control: dB, from 48 ms before the release (t = 0) to 120 ms after it."""
import wave

import numpy as np

S = 'C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad/spike/'
RATE = 32000
STEP = 256


def read(name):
    with wave.open(S + name + '.wav') as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def series(x, r):
    return [10 * np.log10(np.mean(x[r + k * STEP:r + (k + 1) * STEP] ** 2) + 1e-12) for k in range(-6, 15)]


def show(label, values):
    print(f'{label:26s}' + ' '.join(f'{v:4.0f}' for v in values))


print(' ' * 26 + ' '.join(f'{8 * k:4d}' for k in range(-6, 15)) + '  ms')
for voice, algo, mode, times in [
    ('fortuneteller', '0.985', 'scan', [3.0, 6.0, 9.0, 12.0]),
    ('fortuneteller', '0.0825', 'scan', [3.0, 6.0, 12.0]),
    ('fortuneteller', '0.0825', 'now', [3.0, 6.0, 12.0]),
    ('fortuneteller', '0.5', 'scan', [3.0, 6.0, 9.0]),
    ('flat', '0.0825', 'scan', [3.0, 6.0]),
    ('flat', '0.985', 'scan', [3.0, 6.0]),
]:
    x = read(f'{voice}_{algo}_{mode}')
    c = read(f'{voice}_{algo}_control')
    for t in times:
        r = int(t * RATE)
        show(f'{voice[:5]} {algo} {mode} {t:g}s', series(x, r))
        show('   control', series(c, r))
