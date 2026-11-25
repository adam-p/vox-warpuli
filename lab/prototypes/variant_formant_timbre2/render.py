"""Formant Timbre prototype 2's listening renders and measurements: Timbre swept over one
pass of each voice, in the formant filter zone's centre, F#3, saw. Mono, in
renders/<voice>/formant_timbre_2/. The clockwise overtones are the same for stepped, smear,
drive and plucks, so rendered once; each counterclockwise idea from noon to fully
counterclockwise. For each, by tenth of the sweep: the level (K-weighted dB), and the share
of power from 1 to 4 kHz."""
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
# name, layout, Timbre from, to
RENDERS = [
    ('0_now', 0, 0.0, 1.0),
    ('1_overtones_cw', 1, 0.5, 1.0),
    ('2_stepped_ccw', 1, 0.5, 0.0),
    ('3_smear_ccw', 2, 0.5, 0.0),
    ('4_drive_ccw', 3, 0.5, 0.0),
    ('5_plucks_ccw', 4, 0.5, 0.0),
    ('6_sinewave_speech', 5, 0.0, 1.0),
]


def k_weighted_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    y = lfilter(b2, a2, lfilter(b1, a1, x))
    return 10 * np.log10(np.mean(y ** 2) + 1e-12) - 0.691


def clicks(x):
    # 10 ms blocks whose largest step is over 8 times the block's RMS step.
    d = np.diff(x)
    n = 320
    blocks = d[:len(d) // n * n].reshape(-1, n)
    rms = np.sqrt(np.mean(blocks ** 2, axis=1)) + 1e-6
    return int(np.sum(np.abs(blocks).max(axis=1) > 8 * rms))


def band_share(x, lo, hi):
    spectrum = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    return spectrum[(f >= lo) & (f < hi)].sum() / (spectrum.sum() + 1e-20)


for voice in ['fortuneteller', 'happy_birthday']:
    out = LAB / 'renders' / voice / 'formant_timbre_2'
    out.mkdir(parents=True, exist_ok=True)
    print(voice, '- by tenth of the sweep: K-weighted dB / % of power 1-4 kHz')
    for name, layout, start, end in RENDERS:
        path = out / f'{name}.wav'
        subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(LAB / f'renders/{voice}/inputs/modulator_32k.wav'),
                        str(path), '0.5', '0.1875', str(FORMANT), str(start), f'tests={layout}', f'sweep=3:{start}:{end}'], check=True)
        with wave.open(str(path)) as w:
            y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
        n = len(y) // 10
        cells = [f'{k_weighted_db(y[i * n:(i + 1) * n]):5.1f}/{100 * band_share(y[i * n:(i + 1) * n], 1000, 4000):4.1f}' for i in range(10)]
        print(f'  {name:18s} ' + ' '.join(cells) + f'  peak {np.abs(y).max():.2f} clicks {clicks(y)}')
    print('  wrote', out)
