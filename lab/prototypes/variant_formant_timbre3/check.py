"""Prototype 3's checks: fortuneteller through the formant filter zone, F#3, saw, with every
slider at 0, each slider alone at 0.5 and 1, and plucks with output drive in both orders; the level (K-weighted dB), the share of
power in 1 to 4 kHz, the peak and the click count (10 ms blocks whose largest step is over
8 times the block's RMS step). Renders go to a temporary folder in the scratchpad."""
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_formant_timbre_web' / 'warps.wasm'
OUT = S / 'variant_formant_timbre3' / 'check'
OUT.mkdir(exist_ok=True)
FORMANT = 0.004 + 4.5 * (1 - 2 * 0.004) / 6
NAMES = ['smear', 'stepped', 'coarse grid', 'bit errors', 'overtones', 'harmonic jumps', 'dropouts',
         'resonator drive', 'sine mix', 'plucks', 'output drive']
# The sound stages' order, encoded as the page sends it (formant_prototype.h): the
# default (sine mix, dropout gaps, plucks, output drive), and output drive before plucks.
SOUND_DEFAULT = 0 + 1 * 8 + 2 * 64 + 3 * 512
SOUND_DRIVE_FIRST = 0 + 1 * 8 + 3 * 64 + 2 * 512


def k_weighted_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    return 10 * np.log10(np.mean(lfilter(b2, a2, lfilter(b1, a1, x)) ** 2) + 1e-12) - 0.691


def clicks(x):
    d = np.diff(x)
    blocks = d[:len(d) // 320 * 320].reshape(-1, 320)
    rms = np.sqrt(np.mean(blocks ** 2, axis=1)) + 1e-6
    return int(np.sum(np.abs(blocks).max(axis=1) > 8 * rms))


def share(x):
    spectrum = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / 32000)
    return spectrum[(f >= 1000) & (f < 4000)].sum() / spectrum.sum()


# Optional arguments: one slider's name and its values, comma-separated.
only = sys.argv[1] if len(sys.argv) > 2 else None
chosen = [float(v) for v in sys.argv[2].split(',')] if only else [0.5, 1.0]
cases = [('all 0', [0] * 11)]
for i, name in enumerate(NAMES):
    if only and name != only:
        continue
    for v in chosen:
        values = [0] * 11
        values[i] = v
        cases.append((f'{name} {v}', values))
if not only:
    both = [0] * 11
    both[NAMES.index('plucks')] = 1
    both[NAMES.index('output drive')] = 1
    cases.append(('plucks+drive, plucks first', both + [0, SOUND_DEFAULT]))
    cases.append(('plucks+drive, drive first', both + [0, SOUND_DRIVE_FIRST]))
for label, values in cases:
    path = OUT / (label.replace(' ', '_') + '.wav')
    subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'),
                    str(path), '0.5', '0.1875', str(FORMANT), '0', 'tests=' + ','.join(map(str, values))], check=True,
                   stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    print(f'{label:20s} {k_weighted_db(y):6.1f} dB  {100 * share(y):5.1f}% 1-4 kHz  peak {np.abs(y).max():.2f}  clicks {clicks(y)}')
