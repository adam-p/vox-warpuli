"""Loudness spikes in Adam's FM carrier setting: tobe's loop 31.59 to 35.89 s played 5 times
through (as the page loops it), formant filter zone (Algorithm 0.748, Timbre 0.504), Level 1
F#3, Level 2 0.188, FM x1.41, depth 0.319, feedback 0.712, whitening off; and the same with the
saw. A spike: a 5 ms window whose level is 10 dB or more over the median of the 200 ms around it
and above -50 dBFS. Lists each with its place in the loop, and compares the loops.

    uv run --with numpy spikes.py
"""
import subprocess
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
S = HERE.parent
WASM = HERE / 'build/warps.wasm'
TOBE = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/tobe/inputs/modulator_32k.wav')
RATE = 32000
START, END, LOOPS = 31.59, 35.89, 5

with wave.open(str(TOBE)) as w:
    tobe = np.frombuffer(w.readframes(w.getnframes()), '<i2')
loop = tobe[int(START * RATE):int(END * RATE)]
voice = np.tile(loop, LOOPS)
VOICE = HERE / 'spikes_voice.wav'
with wave.open(str(VOICE), 'wb') as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(voice.astype('<i2').tobytes())
LOOP = len(loop)


def render(name, tests):
    path = HERE / f'spikes_{name}.wav'
    algorithm = '0.087' if name == 'fm_vocoder' else '0.748'
    subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(VOICE), str(path), '0.5', '0.188', algorithm, '0.504',
                    'carrier=1', 'tests=' + ','.join(map(str, tests))], check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def spikes(y, hop=160):
    n = len(y) // hop
    e = 10 * np.log10(np.mean(y[:n * hop].reshape(n, hop) ** 2, axis=1) + 1e-12)
    found = []
    for i in range(n):
        around = e[max(0, i - 20):i + 20]
        over = e[i] - np.median(around)
        if over >= 10 and e[i] > -50:
            if found and i - found[-1][0] <= 4:
                if over > found[-1][2]:
                    found[-1] = (i, e[i], over)
                continue
            found.append((i, e[i], over))
    return e, found


import sys
CASES = {'fm': [0, 5, 0.319, 0.712, 0, 0, 0], 'fm_whitened': [0, 5, 0.319, 0.712, 0, 1, 0], 'saw': [1, 5, 0.319, 0.712, 0, 0, 0], 'fm_vocoder': [0, 5, 0.319, 0.712, 0, 0, 0],
         'fm_caught': [0, 5, 0.319, 0.712, 0, 0, 1], 'saw_caught': [1, 5, 0.319, 0.712, 0, 0, 1],
         'fm_consonants': [0, 5, 0.319, 0.712, 0, 0, 0, 1], 'saw_consonants': [1, 5, 0.319, 0.712, 0, 0, 0, 1]}
for name in (sys.argv[1:] or ['fm', 'saw']):
    tests = CASES[name]
    y = render(name, tests)
    e, found = spikes(y)
    print(f'{name}: level {20 * np.log10(np.sqrt(np.mean(y ** 2))):.1f} dBFS, peak {20 * np.log10(np.abs(y).max()):.1f} dBFS; '
          f'{len(found)} spikes')
    for i, level, over in found:
        t = i * 160 / RATE
        print(f'    loop {int(t * RATE // LOOP) + 1}, {START + (t * RATE % LOOP) / RATE:.3f} s in tobe: {level:.1f} dB, {over:+.1f} over the 200 ms around it')
    # The loops against each other: the 5 ms levels, loop by loop, at the same places.
    per = LOOP // 160
    loops = np.array([e[k * per:(k + 1) * per] for k in range(LOOPS) if (k + 1) * per <= len(e)])
    spread = loops.max(axis=0) - loops.min(axis=0)
    loud = loops.mean(axis=0) > -50
    print(f'    loops against each other, where it is louder than -50 dB: the 5 ms levels differ by a median {np.median(spread[loud]):.1f} dB, '
          f'at most {spread[loud].max():.1f} dB (at {START + np.argmax(np.where(loud, spread, 0)) * 160 / RATE:.3f} s in tobe)')
