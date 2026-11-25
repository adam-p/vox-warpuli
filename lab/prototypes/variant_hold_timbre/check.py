"""Checks for the hold+Timbre prototype (build/ in this directory) on fortuneteller:
1. at the controls' defaults, sample-identical to the fork's own web build (vocoder-lab/build/web)
   for each carrier in each zone;
2. each control moved: its level against the default (K-weighting skipped: plain RMS over the
   voiced part), its peak, non-finite or clipped samples, and how much the spectrum moved (mean
   absolute difference of third-octave levels, dB), so that a control doing nothing shows.

    uv run --with numpy --with scipy check.py
"""
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
HERE = S / 'variant_hold_timbre'
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
NEW = HERE / 'build/warps.wasm'
BASE = LAB / 'build/web/warps.wasm'
VOICE = LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'
ZONES = ['vocoder', 'channel vocoder', 'choir', 'chords', 'formant filter', 'whisper']
CARRIERS = {'external': 0, 'saw': 1, 'swarm': 2, 'noise': 3, 'FM': 4}
NEUTRAL = [0.0, 0.5, 0.5, 0.0, 0.5, 0.5]


def alg(k):
    return 0.004 + (k + 0.5) * (1 - 2 * 0.004) / 6


def render(wasm, carrier, zone, extra=(), timbre=None):
    path = HERE / 'check_tmp.wav'
    t = NEUTRAL[zone] if timbre is None else timbre
    args = ['node', str(S / 'render_ext_cv.mjs'), str(wasm), str(VOICE), str(path), '0.5', '0.1875',
            str(alg(zone)), str(t), f'carrier={CARRIERS[carrier]}', *extra]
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
    print('1. defaults against the fork (max |difference|, LSB):')
    for carrier in CARRIERS:
        row = []
        for zone in range(6):
            a = render(NEW, carrier, zone)
            b = render(BASE, carrier, zone)
            row.append(int(np.max(np.abs(a - b)) * 32768))
        print(f'  {carrier:9}' + ' '.join(f'{z[:8]:>9}={d}' for z, d in zip(ZONES, row)))

# index, value, carrier, zone, extra
T = {n: i for i, n in enumerate([
    'saw to pulse', 'pulse width', 'hard sync', 'sub octave',
    'swarm spread', 'swarm drift', 'swarm drift speed', 'swarm registers',
    'noise density', 'noise bursts', 'noise colour', 'noise peak',
    'external', 'external drive', 'external fold', 'external octave down', 'external saw blend',
    'breath', 'glide', 'vibrato depth', 'vibrato rate', 'vibrato delay', 'jitter', 'shimmer', 'fry',
    'sibilance', 'dispersion', 'tone', 'smear',
    'syllable pitch', 'syllable pluck', 'carrier', 'string decay', 'string brightness'])}
SEQ = ['seq=0,0.25,0.583,0.417,0.167:4']
SLOW = ['seq=0,0.25,0.583,0.417,0.167:0.5']
CASES = [
    ('saw to pulse', [1.0], 'saw', 0, []),
    ('saw to pulse', [1.0], 'saw', 1, []),
    ('pulse width', [0.5, 1.0], 'saw', 0, ['testat=0:0:1']),
    ('hard sync', [0.3, 1.0], 'saw', 0, []),
    ('hard sync', [1.0], 'saw', 1, []),
    ('sub octave', [1.0], 'saw', 0, []),
    ('swarm spread', [0.0, 1.0], 'swarm', 0, []),
    ('swarm drift', [1.0], 'swarm', 0, ['testat=0:6:1']),
    ('swarm registers', [1, 2], 'swarm', 0, []),
    ('swarm registers', [1], 'swarm', 1, []),
    ('noise density', [0.0, 0.3, 0.6], 'noise', 0, []),
    ('noise bursts', [1.0], 'noise', 0, []),
    ('noise colour', [0.0, 1.0], 'noise', 0, []),
    ('noise peak', [0.0, 1.0], 'noise', 0, []),
    ('external', [1], 'external', 0, []),
    ('external drive', [1.0], 'external', 0, []),
    ('external fold', [1.0], 'external', 0, []),
    ('external octave down', [1.0], 'external', 0, []),
    ('external saw blend', [1.0], 'external', 0, []),
    ('breath', [0.5, 1.0], 'saw', 0, []),
    ('breath', [0.5], 'FM', 0, []),
    ('glide', [0.5, 1.0], 'saw', 0, SEQ),
    ('vibrato depth', [0.5, 1.0], 'saw', 0, SLOW),
    ('jitter', [0.5, 1.0], 'saw', 0, []),
    ('shimmer', [1.0], 'saw', 0, []),
    ('fry', [1.0], 'saw', 0, []),
    ('fry', [1.0], 'swarm', 2, []),
    ('sibilance', [0.0, 1.0], 'saw', 0, []),
    ('dispersion', [0.5, 1.0], 'saw', 0, []),
    ('dispersion', [1.0], 'saw', 4, []),
    ('tone', [0.0, 1.0], 'saw', 0, []),
    ('smear', [0.5, 1.0], 'saw', 0, []),
    ('syllable pitch', [1], 'saw', 0, ['follow=1']),
    ('syllable pluck', [0.3, 0.7, 1.0], 'saw', 0, []),
    ('carrier', [1], 'saw', 0, []),
    ('carrier', [1], 'saw', 1, []),
    ('carrier', [1], 'noise', 3, []),
    ('string decay', [0.0, 1.0], 'saw', 0, ['testat=0:31:1']),
    ('string brightness', [0.0, 1.0], 'saw', 0, ['testat=0:31:1']),
]
print('2. each control (dB against its default; spectrum moved in dB; peak; clipped samples):')
defaults = {}
for name, values, carrier, zone, extra in CASES:
    key = (carrier, zone, tuple(e for e in extra if not e.startswith('testat')))
    base_extra = [e for e in extra if not e.startswith('testat')]
    if key not in defaults:
        y = render(NEW, carrier, zone, base_extra)
        defaults[key] = (db(y), third_octaves(y), 20 * np.log10(np.max(np.abs(y))) - db(y))
    level0, spec0, crest0 = defaults[key]
    for v in values:
        tests = [e[len('testat='):] for e in extra if e.startswith('testat=')] + [f'0:{T[name]}:{v}']
        others = [e for e in extra if not e.startswith('testat=')]
        y = render(NEW, carrier, zone, others + ['testat=' + ','.join(tests)])
        bad = int(np.sum(~np.isfinite(y)))
        clipped = int(np.sum(np.abs(y) >= 32767 / 32768))
        moved = np.mean(np.abs(third_octaves(y) - spec0))
        crest = 20 * np.log10(np.max(np.abs(y)) + 1e-9) - db(y)
        print(f'  {name:20} {v:<5} {carrier:9} {ZONES[zone]:16} level {db(y) - level0:+6.1f} dB  '
              f'spectrum {moved:5.1f} dB  crest {crest:4.1f} dB (default {crest0:4.1f})  peak {np.max(np.abs(y)):.2f}  clipped {clipped}' +
              (f'  NON-FINITE {bad}' if bad else ''))
