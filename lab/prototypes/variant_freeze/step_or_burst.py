"""For each tap in verify.py's renders: is the rise a burst or a step? The loudest
8 ms in the 56 ms after the tap, against the louder of the level before it and
the steady level 120 to 400 ms after it. Over 0 means an overshoot."""
import wave
from pathlib import Path

import numpy as np

OUT = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad/verify_v2')
RATE = 32000
STEP = 256
taps = [3 + 1.5 * i for i in range(8)]


def db(x):
    return 10 * np.log10(np.mean(x ** 2) + 1e-12)


for zone in ['vocoder', 'channel', 'choir', 'chords', 'formant', 'whisper']:
    with wave.open(str(OUT / f'taps_{zone}.wav')) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    cells = []
    for i, t in enumerate(taps):
        r = int(t * RATE)
        before = db(x[r - 3 * STEP:r])
        loudest = max(db(x[r + k * STEP:r + (k + 1) * STEP]) for k in range(7))
        steady = max(db(x[r + k * STEP:r + (k + 8) * STEP]) for k in range(15, 42, 8))
        cells.append(f'{"on " if i % 2 == 0 else "off"} {loudest - max(before, steady):+5.1f}')
    print(f'{zone:9s}' + '  '.join(cells))
