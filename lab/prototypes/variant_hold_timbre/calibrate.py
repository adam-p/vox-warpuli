"""Level makeup for the hold+Timbre prototype's controls that move the level: each at 0, 0.25,
0.5, 0.75 and 1, on fortuneteller in the vocoder zone, against the control at its default; prints
the makeup tables (dB) for hold_timbre_prototype.h. Run with the tables at zero to measure; run
again after filling them in to see what is left.

    uv run --with numpy calibrate.py
"""
import subprocess
import wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
HERE = S / 'variant_hold_timbre'
NEW = HERE / 'build/warps.wasm'
VOICE = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/fortuneteller/inputs/modulator_32k.wav')
CARRIERS = {'external': 0, 'saw': 1, 'swarm': 2, 'noise': 3, 'FM': 4}
VOCODER = 0.004 + 0.5 * (1 - 2 * 0.004) / 6


def level(carrier, tests, n):
    path = HERE / f'cal_{n}.wav'
    args = ['node', str(S / 'render_ext_cv.mjs'), str(NEW), str(VOICE), str(path), '0.5', '0.1875',
            str(VOCODER), '0', f'carrier={CARRIERS[carrier]}']
    if tests:
        args.append('testat=' + ','.join(f'0:{i}:{v}' for i, v in tests))
    if carrier == 'external':
        args.append('input1=saw:5:110')
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return 10 * np.log10(np.mean(y ** 2))


GRID = [0.0, 0.25, 0.5, 0.75, 1.0]
TABLES = [
    ('kPulseWidthMakeup', 'saw', 1, GRID, [(0, 1)]),
    ('kSyncMakeup', 'saw', 2, GRID, []),
    ('kBreathMakeup', 'saw', 17, GRID, []),
    ('kDensityMakeup', 'noise', 8, GRID, []),
    ('kColourMakeup', 'noise', 10, GRID, []),
    ('kPeakMakeup', 'noise', 11, GRID, []),
    ('kExternalWhitenedMakeupDb', 'external', 12, [1], []),
    ('kStringMakeupDb', 'saw', 31, [1], []),
]
jobs = []
for name, carrier, index, values, extra in TABLES:
    jobs.append((name, None, carrier, extra))
    for v in values:
        jobs.append((name, v, carrier, extra + [(index, v)]))
with ThreadPoolExecutor(6) as pool:
    results = list(pool.map(lambda job: level(job[2], job[3], id(job)), jobs))
by_name = {}
for (name, v, _, _), db in zip(jobs, results):
    by_name.setdefault(name, {})[v] = db
for name, levels in by_name.items():
    base = levels[None]
    offsets = [base - levels[v] for v in levels if v is not None]
    print(f'{name}: makeup ' + ', '.join(f'{o:+.1f}' for o in offsets) + ' dB')
