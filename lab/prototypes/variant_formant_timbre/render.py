"""The formant Timbre prototype's listening renders and measurements: Timbre swept 0 to 1
over one pass of each voice, in the formant filter zone's centre, F#3, saw, for each
layout. Mono, in renders/<voice>/formant_timbre/. For each, by tenth of Timbre: the
level (K-weighted dB), and the share of power from 1 to 4 kHz, where the whistle sits."""
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_formant_timbre_web' / 'warps.wasm'
RATE = 32000
ZONE = (1 - 2 * 0.004) / 6
FORMANT = 0.004 + 4.5 * ZONE


def k_weighted_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    y = lfilter(b2, a2, lfilter(b1, a1, x))
    return 10 * np.log10(np.mean(y ** 2) + 1e-12) - 0.691


def band_share(x, lo, hi):
    spectrum = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    return spectrum[(f >= lo) & (f < hi)].sum() / (spectrum.sum() + 1e-20)


for voice in ['fortuneteller', 'happy_birthday']:
    out = LAB / 'renders' / voice / 'formant_timbre'
    out.mkdir(parents=True, exist_ok=True)
    print(voice, '- by tenth of Timbre: K-weighted dB / % of power 1-4 kHz')
    for index, layout in enumerate(['now', 'squeeze', 'mirror']):
        path = out / f'{index}_{layout}.wav'
        subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(LAB / f'renders/{voice}/inputs/modulator_32k.wav'),
                        str(path), '0.5', '0.1875', str(FORMANT), '0', f'tests={index}', 'sweep=3:0:1'], check=True)
        with wave.open(str(path)) as w:
            y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
        n = len(y) // 10
        cells = [f'{k_weighted_db(y[i * n:(i + 1) * n]):5.1f}/{100 * band_share(y[i * n:(i + 1) * n], 1000, 4000):4.1f}' for i in range(10)]
        print(f'  {layout:8s} ' + ' '.join(cells) + f'  peak {np.abs(y).max():.2f}')
    print('  wrote', out)
