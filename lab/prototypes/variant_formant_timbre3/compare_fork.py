"""The fork's formant filter Timbre against prototype 3 at Adam's endpoints: fortuneteller
and happy_birthday through the formant filter zone's centre, F#3, saw. The fork at Timbre
0.5 (talking filter), 0 (dirty end), 0.9525 (pretty end) and 1 (pretty end, output drive
full); the prototype with the same effects on its sliders. Level (K-weighted dB), share of
power in 1 to 4 kHz, peak, and click count (as check.py). Renders in a temporary folder."""
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
FORK_WASM = LAB / 'build' / 'web' / 'warps.wasm'
PROTOTYPE_WASM = S / 'variant_formant_timbre_web' / 'warps.wasm'
OUT = S / 'variant_formant_timbre3' / 'compare'
OUT.mkdir(exist_ok=True)
FORMANT = 0.004 + 4.5 * (1 - 2 * 0.004) / 6
# Prototype slider order: smear, stepped, coarse grid, bit errors, overtones, harmonic
# jumps, dropouts, resonator drive, sine mix, plucks, output drive.
DIRTY = [0.145, 0.972, 0.970, 0.944, 0.863, 0.892, 0, 1.0, 0.241, 0.249, 0.570]
PRETTY = [0.373, 0.159, 0.147, 1.0, 1.0, 1.0, 0, 0.169, 1.0, 0.604, 0.350]
PRETTY_FULL_DRIVE = PRETTY[:10] + [1.0]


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


def render(label, wasm, voice, timbre, tests=None):
    path = OUT / f'{voice}_{label}.wav'
    args = ['node', str(S / 'render_ext_cv.mjs'), str(wasm), str(LAB / f'renders/{voice}/inputs/modulator_32k.wav'),
            str(path), '0.5', '0.1875', str(FORMANT), str(timbre)]
    if tests:
        args.append('tests=' + ','.join(map(str, tests)))
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    print(f'  {label:32s} {k_weighted_db(y):6.1f} dB  {100 * share(y):5.1f}% 1-4 kHz  peak {np.abs(y).max():.2f}  clicks {clicks(y)}')


for voice in ['fortuneteller', 'happy_birthday']:
    print(voice)
    render('fork, talking filter (0.5)', FORK_WASM, voice, 0.5)
    render('prototype, all 0', PROTOTYPE_WASM, voice, 0, [0] * 11)
    render('fork, dirty end (0)', FORK_WASM, voice, 0.0)
    render('prototype, dirty', PROTOTYPE_WASM, voice, 0, DIRTY)
    render('fork, pretty end (0.9525)', FORK_WASM, voice, 0.9525)
    render('prototype, pretty', PROTOTYPE_WASM, voice, 0, PRETTY)
    render('fork, pretty, drive full (1)', FORK_WASM, voice, 1.0)
    render('prototype, pretty, drive full', PROTOTYPE_WASM, voice, 0, PRETTY_FULL_DRIVE)
