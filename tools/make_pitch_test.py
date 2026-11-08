"""Writes test tones at exact pitches (A4 = 440 Hz), for judging pitch follow against
something that is certainly in tune, to renders/pitch_test/:

  pitch_test_vowel_48k.wav  a steady sung "ah" with no vibrato
  pitch_test_sine_48k.wav   the same notes as sine waves
  inputs/modulator_32k.wav  the vowel at the firmware's rate
  pitch_test_notes.csv      each note's name, MIDI number, Hz, start and end

Mono, 16-bit. Two parts: every semitone from C2 to C5 going up, 1 s each with a
0.25 s gap; then Happy Birthday in E flat (B flat 2 to B flat 3), the key of
recordings/happy_birthday, to compare with it directly.

  uv run tools/make_pitch_test.py
"""
import csv
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'renders' / 'pitch_test'
NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']
FORMANTS = [(700.0, 110.0), (1100.0, 120.0), (2500.0, 170.0)]  # "ah": Hz, bandwidth.
EDGE = 0.01  # The notes' fades, in seconds.
PEAK = 0.5   # -6 dBFS.

# MIDI number and beats, at 0.5 s a beat.
HAPPY_BIRTHDAY = [
    (58, 0.75), (58, 0.25), (60, 1), (58, 1), (63, 1), (62, 2),
    (58, 0.75), (58, 0.25), (60, 1), (58, 1), (65, 1), (63, 2),
    (58, 0.75), (58, 0.25), (70, 1), (67, 1), (63, 1), (62, 1), (60, 2),
    (68, 0.75), (68, 0.25), (67, 1), (63, 1), (65, 1), (63, 2),
]


def note_hz(note):
    return 440.0 * 2.0 ** ((note - 69) / 12.0)


def note_name(note):
    return f'{NAMES[note % 12]}{note // 12 - 1}'


def schedule():
    """(note, start, end) in seconds."""
    notes = []
    t = 0.5
    for note in range(36, 73):
        notes.append((note, t, t + 1.0))
        t += 1.25
    t += 1.0
    for note, beats in HAPPY_BIRTHDAY:
        length = 0.5 * beats
        notes.append((note, t, t + length - 0.04))
        t += length
    return notes, t + 0.5


def vowel_gain(hz):
    """The vowel's level at hz: three resonances, on a voice's falling slope."""
    gain = 1.0 / hz
    response = sum(1.0 / (1.0 + ((hz - f) / b) ** 2) for f, b in FORMANTS)
    return gain * (0.05 + response)


def render(rate, vowel):
    notes, length = schedule()
    out = np.zeros(int(length * rate))
    for note, start, end in notes:
        first = int(round(start * rate))
        count = int(round((end - start) * rate))
        t = np.arange(count) / rate
        hz = note_hz(note)
        if vowel:
            top = int(min(7000.0, 0.45 * rate) / hz)
            y = sum(vowel_gain(h * hz) * np.sin(2.0 * np.pi * h * hz * t) for h in range(1, top + 1))
        else:
            y = np.sin(2.0 * np.pi * hz * t)
        y = y / np.abs(y).max()
        edge = min(int(EDGE * rate), count // 2)
        fade = 0.5 - 0.5 * np.cos(np.pi * np.arange(edge) / edge)
        y[:edge] *= fade
        y[-edge:] *= fade[::-1]
        out[first:first + count] += y
    return out * PEAK


def write(path, samples, rate):
    path.parent.mkdir(parents=True, exist_ok=True)
    data = np.clip(np.round(samples * 32768.0), -32768, 32767).astype('<i2')
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(data.tobytes())


def main():
    write(OUT / 'pitch_test_vowel_48k.wav', render(48000, True), 48000)
    write(OUT / 'pitch_test_sine_48k.wav', render(48000, False), 48000)
    write(OUT / 'inputs' / 'modulator_32k.wav', render(32000, True), 32000)
    write(OUT / 'inputs' / 'sine_32k.wav', render(32000, False), 32000)
    notes, length = schedule()
    with open(OUT / 'pitch_test_notes.csv', 'w', newline='') as f:
        table = csv.writer(f, lineterminator='\n')
        table.writerow(['name', 'midi', 'hz', 'start', 'end'])
        for note, start, end in notes:
            table.writerow([note_name(note), note, f'{note_hz(note):.3f}', f'{start:.3f}', f'{end:.3f}'])
    print(f'{OUT}: {length:.1f} s, {len(notes)} notes')


if __name__ == '__main__':
    main()
