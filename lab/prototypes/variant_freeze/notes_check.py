"""Measurements for Adam's prototype notes:
1. the pitch tracker on the exact tones: error in cents, per note;
2. the WAV's own pitch, by FFT, to show the tones are exact;
3. the swarm carrier against the saw in the choir zone, across Timbre;
4. how much sound freezing holds in the channel zone against the vocoder zone."""
import csv
import subprocess
import wave
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_freeze_web' / 'warps.wasm'
OUT = S / 'notes_check'
OUT.mkdir(exist_ok=True)
RATE = 32000
FORTUNE = LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'


def read(path):
    with wave.open(str(path)) as w:
        return w.getframerate(), np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def render(name, voice, level1, level2, algo, timbre, *options):
    wav = OUT / f'{name}.wav'
    subprocess.run(['node', str(S / 'render_ext.mjs'), str(WASM), str(voice), str(wav),
                    str(level1), str(level2), str(algo), str(timbre), *options], check=True)
    return read(wav)[1]


notes = list(csv.DictReader(open(LAB / 'renders/pitch_test/pitch_test_notes.csv')))

# 2. The WAV's own pitch.
rate, x = read(LAB / 'renders/pitch_test/pitch_test_sine_48k.wav')
worst = 0.0
for n in notes:
    a = int((float(n['start']) + 0.02) * rate)
    b = int((float(n['end']) - 0.02) * rate)
    y = x[a:b] * np.hanning(b - a)
    f = np.fft.rfft(y, 1 << 21)
    m = np.abs(f)
    k = int(np.argmax(m))
    peak = k + 0.5 * (m[k - 1] - m[k + 1]) / (m[k - 1] - 2 * m[k] + m[k + 1])
    worst = max(worst, abs(1200 * np.log2(peak * rate / (1 << 21) / float(n['hz']))))
print(f'WAV: worst pitch error of any sine note, by FFT: {worst:.3f} cents; peak {np.abs(x).max():.2f}, RMS {20 * np.log10(np.sqrt(np.mean(x ** 2))):.1f} dBFS')

# 1. The tracker.
for voice, label in [(LAB / 'renders/pitch_test/inputs/modulator_32k.wav', 'vowel'), (LAB / 'renders/pitch_test/inputs/sine_32k.wav', 'sine')]:
    columns = 'tracker_frequency,tracker_voiced'
    csv_path = (OUT / f'tracker_{label}.csv').as_posix()
    render(f'tracker_{label}', voice, 0.3, 0.1875, 0.0825, 0, 'tests=0,0,0', f'csv={csv_path}:{columns}')
    rows = [(float(r['t']), float(r['tracker_frequency']), float(r['tracker_voiced'])) for r in csv.DictReader(open(csv_path))]
    errors, bad = [], []
    for n in notes:
        start, end, hz = float(n['start']), float(n['end']), float(n['hz'])
        settle = start + min(0.15, 0.4 * (end - start))
        got = [(f, v) for t, f, v in rows if settle <= t <= end - 0.02]
        voiced = [f for f, v in got if v > 0.5 and f > 0]
        share = len(voiced) / max(1, len(got))
        if not voiced:
            bad.append(f'{n["name"]} unvoiced')
            continue
        cents = 1200 * np.log2(np.array(voiced) / hz)
        errors.extend(cents.tolist())
        if share < 0.9 or np.abs(cents).max() > 25:
            bad.append(f'{n["name"]} voiced {share:.0%} worst {cents[np.argmax(np.abs(cents))]:+.0f}c')
    e = np.array(errors)
    print(f'tracker on {label}: median {np.median(e):+.1f} c, RMS {np.sqrt(np.mean(e ** 2)):.1f} c, worst {e[np.argmax(np.abs(e))]:+.0f} c, within 5 c {np.mean(np.abs(e) < 5):.1%}; notes with trouble: {bad if bad else "none"}')

# 3. Swarm against saw in the choir: the share of power between the note's harmonics.
print('\nchoir zone, F#3, power between the note\'s harmonics, % (saw / swarm carrier), and RMS dB:')
hz = 440.0 * 2 ** ((54 - 69) / 12)
for timbre in [0.3, 0.47, 0.5, 0.55, 0.6, 0.7, 0.8, 0.95]:
    cells = []
    for presses, label in [(0, 'saw'), (1, 'swarm')]:
        # The prototype's button: hold 1.2 s steps the carrier.
        y = render(f'choir_{label}_{timbre}', LAB / 'renders/flat/inputs/modulator_32k.wav', 0.3, 0.1875, 0.4125, timbre,
                   'tests=0,0,0', *(['buttons=0.2:1.2'] if presses else []))
        seg = y[3 * RATE:13 * RATE]
        f = np.abs(np.fft.rfft(seg * np.hanning(len(seg)))) ** 2
        freqs = np.arange(len(f)) * RATE / len(seg)
        h = freqs / hz
        on = np.abs(h - np.round(h)) * hz < 6.0
        cells.append((100 * f[(~on) & (freqs > 60)].sum() / f[freqs > 60].sum(), 10 * np.log10(np.mean(seg ** 2))))
    print(f'  Timbre {timbre:4.2f}: {cells[0][0]:5.1f} / {cells[1][0]:5.1f}   {cells[0][1]:6.1f} / {cells[1][1]:6.1f} dB')

# 4. What freezing holds.
print('\nheld level, dB RMS, freeze tapped at each time and held 1.2 s (position at the zone\'s centre); Wander 0:')
taps = [3.0, 5.0, 7.0, 9.0, 11.0, 13.0, 15.0, 17.0]
buttons = 'buttons=' + ','.join(f'{t}:0.05,{t + 1.2}:0.05' for t in taps)
for zone, algo, timbre in [('vocoder', 0.0825, 0), ('channel', 0.2475, 0), ('channel', 0.2475, 0.5), ('channel', 0.2475, 0.9)]:
    y = render(f'hold_{zone}_{timbre}', FORTUNE, 0.3, 0.1875, algo, timbre, 'tests=0,0,0', buttons)
    z = render(f'live_{zone}_{timbre}', FORTUNE, 0.3, 0.1875, algo, timbre, 'tests=0,0,0')
    held = [10 * np.log10(np.mean(y[int((t + 0.2) * RATE):int((t + 1.1) * RATE)] ** 2) + 1e-12) for t in taps]
    live = 10 * np.log10(np.mean(z[3 * RATE:18 * RATE] ** 2))
    print(f'  {zone:8s} Timbre {timbre:3}: ' + ' '.join(f'{v:5.0f}' for v in held) + f'   live {live:.0f}')
