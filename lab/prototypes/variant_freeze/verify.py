"""Checks on freeze prototype v2 through the built page's wasm:
1. the gestures, from the button's diagnostics;
2. levels around taps of freeze on and off, in each zone, against a control;
3. Wander's fade, from the scan position.
Mono renders, in a working directory of the scratchpad."""
import csv
import subprocess
import wave
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_freeze_web' / 'warps.wasm'
VOICE = LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'
OUT = S / 'verify_v2'
OUT.mkdir(exist_ok=True)
RATE = 32000
STEP = 256


def render(name, algo, *options, timbre='0', voice=VOICE):
    wav = OUT / f'{name}.wav'
    subprocess.run(['node', str(S / 'render_ext.mjs'), str(WASM), str(voice), str(wav),
                    '0.3', '0.1875', str(algo), timbre, *options], check=True)
    with wave.open(str(wav)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def rows(name):
    return list(csv.DictReader(open(OUT / f'{name}.csv')))


def at(data, t):
    return min(data, key=lambda r: abs(float(r['t']) - t))


# 1. Gestures. The voice's position starts at 0 once playing.
names = 'freeze_switch,follow,carrier_shape'
render('gestures', 0.0825, 'tests=0,0,0.25', f'csv={(OUT / "gestures.csv").as_posix()}:{names}',
       'buttons=2:0.1,4:0.1,6:0.06,6.15:0.06,8:1.3,11:0.1,12:1.3,15:0.1')
data = rows('gestures')
expected = [
    (1.5, 'start', 0, 0, None),
    (2.5, 'tap', 1, 0, None),
    (4.5, 'tap', 0, 0, None),
    (6.6, 'double-tap from off', 0, 1, None),
    (9.6, 'hold 1.3 s from off', 0, 1, 'stepped'),
    (11.5, 'tap', 1, 1, 'stepped'),
    (13.6, 'hold 1.3 s from on', 1, 1, 'stepped twice'),
    (15.5, 'tap', 0, 1, 'stepped twice'),
]
start_carrier = float(at(data, 1.5)['carrier_shape'])
for t, what, freeze, follow, carrier in expected:
    r = at(data, t)
    got = (float(r['freeze_switch']), float(r['follow']), float(r['carrier_shape']))
    want_carrier = {None: start_carrier, 'stepped': (start_carrier + 1) % 4, 'stepped twice': (start_carrier + 2) % 4}[carrier]
    ok = got == (freeze, follow, want_carrier)
    print(f'{"ok " if ok else "BAD"} {t:5.1f} s {what:22s} freeze {got[0]:.0f} follow {got[1]:.0f} carrier {got[2]:.0f}')
print('during the 1.3 s hold from off, freeze on from', next(float(r['t']) for r in data if float(r['t']) > 8 and float(r['freeze_switch']) > 0.5),
      'to', next(float(r['t']) for r in data if float(r['t']) > 8.2 and float(r['freeze_switch']) < 0.5))

# 2. Levels around taps, every 1.5 s, in each zone's centre.
print('\nlevel in dB, 8 ms steps from 24 ms before each tap to 120 ms after it (taps off at the even ones):')
print(' ' * 24 + ' '.join(f'{8 * k:4d}' for k in range(-3, 15)))
zones = {'vocoder': 0.0825, 'channel': 0.2475, 'choir': 0.4125, 'chords': 0.5775, 'formant': 0.7425, 'whisper': 0.9075}
taps = [3 + 1.5 * i for i in range(8)]
buttons = 'buttons=' + ','.join(f'{t}:0.05' for t in taps)
for zone, algo in zones.items():
    x = render(f'taps_{zone}', algo, 'tests=0,0,0', buttons)
    c = render(f'control_{zone}', algo, 'tests=0,0,0')
    worst = -200.0
    for i, t in enumerate(taps):
        r = int(t * RATE)
        cells = [10 * np.log10(np.mean(x[r + k * STEP:r + (k + 1) * STEP] ** 2) + 1e-12) for k in range(-3, 15)]
        before = np.mean(cells[:3])
        worst = max(worst, max(cells[3:9]) - max(before, max(10 * np.log10(np.mean(c[r + k * STEP:r + (k + 1) * STEP] ** 2) + 1e-12) for k in range(0, 15))))
        if i in (1, 3):
            print(f'{zone:9s} tap {"off" if i % 2 else "on ":3s} {t:4.1f} s ' + ' '.join(f'{v:4.0f}' for v in cells))
    print(f'{zone:9s} largest excess over the louder of before and the never-frozen render: {worst:+.1f} dB; peak {np.abs(x).max():.2f}, control {np.abs(c).max():.2f}')

# 3. Wander: frozen, the position held still, then moved at 10 s for a moment.
names = 'freeze_switch,scan_position,scan_wander_amount'
render('wander', 0.0825, 'tests=0,0,0.25', 'buttons=6:0.05', 'at=12:2:0.11', f'csv={(OUT / "wander.csv").as_posix()}:{names}')
data = rows('wander')
print('\nWander, freeze tapped at 6 s, Algorithm moved at 12 s:')
for t in [6.5, 7.5, 8.5, 9.5, 10.5, 11.9, 12.2, 12.5, 14.0, 15.0, 16.0, 17.0]:
    r = at(data, t)
    print(f'  {t:5.1f} s position {float(r["scan_position"]):.3f} wander amount {float(r["scan_wander_amount"]):.2f}')
