"""The subharmonic prototype's checks and listening renders: fortuneteller and happy_birthday
through the formant filter zone's centre, F#3 (the sub at 92.5 Hz, or 46 Hz two octaves
down), saw. Checks at each end with the sub off, at 0.5 and 1, sine and square, one and two
octaves: level (K-weighted dB), share of power below 120 Hz and from 1 to 4 kHz, peak, click
count. Renders (mono, in renders/<voice>/formant_sub/): Timbre swept from noon to each end
with the sub at 0.5, sine and square."""
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_formant_sub_web' / 'warps.wasm'
CHECK = S / 'variant_formant_sub' / 'check'
CHECK.mkdir(exist_ok=True)
FORMANT = 0.004 + 4.5 * (1 - 2 * 0.004) / 6


def k_weighted_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    return 10 * np.log10(np.mean(lfilter(b2, a2, lfilter(b1, a1, x)) ** 2) + 1e-12) - 0.691


def clicks(x):
    d = np.diff(x)
    blocks = d[:len(d) // 320 * 320].reshape(-1, 320)
    rms = np.sqrt(np.mean(blocks ** 2, axis=1)) + 1e-6
    return int(np.sum(np.abs(blocks).max(axis=1) > 8 * rms))


def share(x, lo, hi):
    spectrum = np.abs(np.fft.rfft(x)) ** 2
    f = np.fft.rfftfreq(len(x), 1 / 32000)
    return spectrum[(f >= lo) & (f < hi)].sum() / spectrum.sum()


def render(path, voice, timbre, tests, sweep=None):
    args = ['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(LAB / f'renders/{voice}/inputs/modulator_32k.wav'),
            str(path), '0.5', '0.1875', str(FORMANT), str(timbre), 'tests=' + ','.join(map(str, tests))]
    if sweep:
        args.append(f'sweep=3:{sweep[0]}:{sweep[1]}')
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def report(label, y):
    print(f'  {label:34s} {k_weighted_db(y):6.1f} dB  {100 * share(y, 20, 120):5.1f}% <120 Hz  '
          f'{100 * share(y, 1000, 4000):5.1f}% 1-4 kHz  peak {np.abs(y).max():.2f}  clicks {clicks(y)}')


for voice in ['fortuneteller', 'happy_birthday']:
    print(voice)
    for end, timbre in (('dirty', 0.0), ('pretty', 0.9525)):
        for level, octave, shape in ((0, 0, 0), (0.5, 0, 0), (1, 0, 0), (0.5, 0, 1), (0.5, 1, 0)):
            tests = [level, 0, octave, shape] if end == 'dirty' else [0, level, octave, shape]
            name = f'{end}, sub {level}' + (', square' if shape else '') + (', two octaves' if octave else '')
            report(name, render(CHECK / f'{voice}_{name.replace(", ", "_").replace(" ", "_")}.wav', voice, timbre, tests))
    out = LAB / 'renders' / voice / 'formant_sub'
    out.mkdir(parents=True, exist_ok=True)
    for name, tests, sweep in (('1_dirty_sine', [0.5, 0.5, 0, 0], (0.5, 0)), ('2_dirty_square', [0.5, 0.5, 0, 1], (0.5, 0)),
                               ('3_pretty_sine', [0.5, 0.5, 0, 0], (0.5, 1)), ('4_pretty_square', [0.5, 0.5, 0, 1], (0.5, 1))):
        render(out / f'{name}.wav', voice, sweep[0], tests, sweep)
    print('  wrote', out)
