"""Plays the notes found in a recording, to judge them by ear (mono WAVs at 32 kHz).

    render.py <voice_to_notes.exe> <sung.f32> <step seconds> <out dir> [--scale 3,5,7,8,10,0,2]

Writes <name>_notes.wav (the notes on the grid) and <name>_both.wav (the voice with the notes). --scale
moves each note to the nearest of these pitch classes (0 = C; the example is E-flat major). Needs numpy.
"""
import argparse
import subprocess
import wave
from pathlib import Path

import numpy as np

RATE = 32000

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('exe')
parser.add_argument('sung', type=Path)
parser.add_argument('step', type=float)
parser.add_argument('out', type=Path)
parser.add_argument('--scale', type=lambda s: {int(x) for x in s.split(',')}, default=set(range(12)))
args = parser.parse_args()

lines = subprocess.run([args.exe, f'step={args.step}', str(args.sung)], check=True, capture_output=True,
                       text=True).stdout.splitlines()
late = float(lines[0].split()[-1])
tuning = float(lines[0].split()[-3])  # In the singer's, so that the two can be heard together.
voice = np.fromfile(args.sung, np.float32)
notes = np.zeros(len(voice) + 2 * RATE, np.float32)
for line in lines[1:]:
    start, length, note, velocity = (int(x) for x in line.split())
    note = min(range(note - 6, note + 7), key=lambda m: (m % 12 not in args.scale, abs(m - note)))
    t = np.arange(int((length * args.step + 0.05) * RATE)) / RATE
    frequency = 440 * 2 ** ((note - 69 + tuning) / 12)
    # A mellow electric piano: a few harmonics, the higher ones dying sooner.
    tone = sum(np.sin(2 * np.pi * frequency * k * t) * np.exp(-t * (1.0 + 1.5 * k)) / k for k in (1, 2, 3, 4, 5))
    tone *= np.minimum(1, t / 0.004) * np.minimum(1, (t[-1] - t) / 0.05) * (velocity / 127) ** 2
    at = max(0, int((start * args.step + late) * RATE))
    n = min(len(tone), len(notes) - at)
    notes[at:at + n] += tone[:n]
notes *= 0.5 / max(1e-9, np.abs(notes).max())
voice = voice * (0.5 / max(1e-9, np.abs(voice).max()))
both = notes.copy()
both[:len(voice)] += voice
args.out.mkdir(parents=True, exist_ok=True)
for kind, signal in (('notes', notes), ('both', both)):
    with wave.open(str(args.out / f'{args.sung.stem}_{kind}.wav'), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((np.clip(signal * 0.95, -1, 1) * 32767).astype('<i2').tobytes())
print(lines[0], len(lines) - 1, 'notes')
