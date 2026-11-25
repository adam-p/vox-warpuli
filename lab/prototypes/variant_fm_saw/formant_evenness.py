"""How evenly the formant filter zone follows the voice, per carrier: the formant zone's 20 ms
levels minus the vocoder zone's (same carrier, same voice, Timbre 0.504), where the vocoder zone
is over -50 dBFS; the median (the zone's overall level against the vocoder's) and the spread
(10th to 90th percentile: how much it drops out and jumps). Voice: fortuneteller, and tobe's
loop five times. Level 1 F#3, Level 2 0.188.

    uv run --with numpy formant_evenness.py
"""
import subprocess
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
S = HERE.parent
WASM = HERE / 'build/warps.wasm'
VOICES = {'fortuneteller': Path('D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/fortuneteller/inputs/modulator_32k.wav'),
          'tobe loop': HERE / 'spikes_voice.wav'}
CASES = [
    ('saw', [1]),
    ('FM x1.41 depth 0.32 feedback 0.71 (Adam\'s)', [0, 5, 0.319, 0.712, 0, 0]),
    ('the same, whitened', [0, 5, 0.319, 0.712, 0, 1]),
    ('FM x1 depth 0.3', [0, 0, 0.3, 0, 0, 0]),
    ('FM x1 depth 0.6', [0, 0, 0.6, 0, 0, 0]),
    ('FM x2 depth 0.6 feedback 0.5', [0, 1, 0.6, 0.5, 0, 0]),
    ('FM x1.41 depth 0.6 feedback 0.7', [0, 5, 0.6, 0.7, 0, 0]),
]


def render(voice, algorithm, tests):
    path = HERE / 'evenness_tmp.wav'
    subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(voice), str(path), '0.5', '0.188', algorithm, '0.504',
                    'carrier=1', 'tests=' + ','.join(map(str, tests))], check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return y


def levels(y, hop=640):
    n = len(y) // hop
    return 10 * np.log10(np.mean(y[:n * hop].reshape(n, hop) ** 2, axis=1) + 1e-12)


for voice_name, voice in VOICES.items():
    print(voice_name)
    for name, tests in CASES:
        formant = levels(render(voice, '0.748', tests))
        vocoder = levels(render(voice, '0.087', tests))
        sel = vocoder > -50
        d = formant[sel] - vocoder[sel]
        print(f'  {name}: formant zone against vocoder zone: median {np.median(d):+.1f} dB, '
              f'10th to 90th percentile {np.percentile(d, 10):+.1f} to {np.percentile(d, 90):+.1f} dB '
              f'(spread {np.percentile(d, 90) - np.percentile(d, 10):.1f} dB)')
