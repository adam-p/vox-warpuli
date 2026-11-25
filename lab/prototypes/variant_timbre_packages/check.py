"""Checks for the Timbre packages prototype (build/ in this directory) on fortuneteller:
1. at the controls' defaults, sample-identical to the fork's own web build (vocoder-lab/build/web)
   for each carrier in each zone, at Timbre's neutral place and at both ends;
2. each package at each side's end, the zone's effect replaced and kept: its level against the
   zone at its neutral Timbre (plain RMS), against the zone's own end as now, its peak,
   non-finite or clipped samples, and how much the spectrum moved from the end as now.

    uv run --with numpy check.py
"""
import os
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
HERE = S / 'variant_timbre_packages'
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
NEW = HERE / 'build/warps.wasm'
BASE = LAB / 'build/web/warps.wasm'
VOICE = LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'
ZONES = ['vocoder', 'channel vocoder', 'choir', 'chords', 'formant filter', 'whisper']
CARRIERS = {'external': 0, 'saw': 1, 'swarm': 2, 'noise': 3, 'FM': 4}
NEUTRAL = [0.0, 0.5, 0.5, 0.0, 0.5, 0.5]
PACKAGES = ['rough', 'sub', 'hum']


def alg(k):
    return 0.004 + (k + 0.5) * (1 - 2 * 0.004) / 6


def render(wasm, carrier, zone, timbre, tests=()):
    path = HERE / f'check_tmp_{os.getpid()}.wav'
    args = ['node', str(S / 'render_ext_cv.mjs'), str(wasm), str(VOICE), str(path), '0.5', '0.1875',
            str(alg(zone)), str(timbre), f'carrier={CARRIERS[carrier]}']
    if tests:
        args.append('testat=' + ','.join(f'0:{i}:{v}' for i, v in tests))
    if carrier == 'external':
        args.append('input1=saw:5:110')
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return y


def third_octaves(y):
    spec = np.abs(np.fft.rfft(y * np.hanning(len(y)))) ** 2
    f = np.fft.rfftfreq(len(y), 1 / 32000)
    edges = 100 * 2 ** (np.arange(0, 22) / 3)
    return np.array([10 * np.log10(spec[(f >= a) & (f < b)].sum() + 1e-12) for a, b in zip(edges[:-1], edges[1:])])


def db(x):
    return 10 * np.log10(np.mean(x ** 2) + 1e-20)


if '--skip-identical' not in sys.argv:
    print('1. defaults against the fork (max |difference|, LSB), at neutral / 0 / 1:')
    for carrier in CARRIERS:
        row = []
        for zone in range(6):
            d = []
            for t in sorted({NEUTRAL[zone], 0.0, 1.0}):
                d.append(int(np.max(np.abs(render(NEW, carrier, zone, t) - render(BASE, carrier, zone, t))) * 32768))
            row.append('/'.join(map(str, d)))
        print(f'  {carrier:9}' + ' '.join(f'{z[:8]:>9}={d}' for z, d in zip(ZONES, row)))

print('2. packages at the side\'s end (dB against the zone at neutral Timbre; against its end as now):')
carriers = [c for c in ('saw', 'swarm', 'FM') if not any(a.startswith('--carrier=') for a in sys.argv)
            or f'--carrier={c}' in sys.argv]
for carrier in carriers:
    for zone in range(6):
        if any(x.startswith('--zone=') for x in sys.argv) and f'--zone={zone}' not in sys.argv:
            continue
        neutral = db(render(NEW, carrier, zone, NEUTRAL[zone]))
        for side, timbre in (('ccw', 0.0), ('cw', 1.0)):
            now = render(NEW, carrier, zone, timbre)
            spec_now = third_octaves(now)
            for k, package in enumerate(PACKAGES, start=1):
                for effect, value in (('replaced', 0), ('kept', 1)):
                    y = render(NEW, carrier, zone, timbre, [(0 if side == 'ccw' else 1, k), (2, value)])
                    bad = int(np.sum(~np.isfinite(y)))
                    clipped = int(np.sum(np.abs(y) >= 32767 / 32768))
                    moved = np.mean(np.abs(third_octaves(y) - spec_now))
                    print(f'  {carrier:6} {ZONES[zone]:16} {side:3} {package:5} {effect:8} '
                          f'vs neutral {db(y) - neutral:+6.1f} dB  vs now {db(y) - db(now):+6.1f} dB  '
                          f'spectrum {moved:5.1f} dB  peak {np.max(np.abs(y)):.2f}  clipped {clipped}' +
                          (f'  NON-FINITE {bad}' if bad else ''), flush=True)
