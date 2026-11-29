"""Turns down a voice recording's background noise: a high-pass for the rumble,
then a downward expander for the pauses. Written for the simulator's built-in
voices recorded on the Zoom recorder (tobe, happy_birthday), whose background,
vocoded, came through as murmuring buzz between the words.

  uv run tools/clean_voice.py IN OUT.flac [--highpass HZ]

IN is anything ffmpeg reads, 32 kHz mono (renders/<name>/inputs/
modulator_32k.wav); OUT is 16-bit FLAC. Needs ffmpeg on PATH.

- High-pass: a second-order Butterworth, run forwards and backwards (zero
  phase, so 12 dB an octave twice), at --highpass (default 50 Hz: under a low
  male voice's fundamental, over the rumble's peak at 40 to 60 Hz).
- Expander: the noise floor is the 10th percentile of the 8 ms frames' RMS
  level, and the threshold kThresholdAboveFloor over it. Below the threshold,
  each dB of level becomes kRatio dB, down to kMaxCut, on a 5 ms RMS level
  read 10 ms ahead, with a 2 ms attack and a 60 ms release, so that onsets
  aren't clipped and word tails fade rather than chop. Speech, well above
  the threshold, is untouched.
"""
import argparse
import subprocess

import numpy as np

FS = 32000
kThresholdAboveFloor = 8.0  # dB.
kRatio = 3.0
kMaxCut = 24.0  # dB.
kLevelSeconds = 0.005
kLookAheadSeconds = 0.010
kAttackSeconds = 0.002
kReleaseSeconds = 0.060


def read(path):
    pcm = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-f', 's16le', '-ac', '1', '-ar', str(FS), '-'],
                         capture_output=True, check=True).stdout
    return np.frombuffer(pcm, np.int16).astype(np.float64) / 32768


def write_flac(path, x):
    pcm = (np.clip(x, -1, 32767 / 32768) * 32768).round().astype(np.int16).tobytes()
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 's16le', '-ar', str(FS), '-ac', '1', '-i', '-',
                    '-map_metadata', '-1', '-fflags', '+bitexact', '-flags:a', '+bitexact',
                    '-c:a', 'flac', '-compression_level', '8', path], input=pcm, check=True)


def high_pass(x, hz):
    # Forward and backward through a second-order Butterworth: its magnitude
    # squared, at zero phase, applied in the frequency domain (with 1 s of
    # padding so that the ends don't wrap).
    pad = FS
    n = len(x) + 2 * pad
    spectrum = np.fft.rfft(np.concatenate([np.zeros(pad), x, np.zeros(pad)]))
    f = np.fft.rfftfreq(n, 1 / FS)
    with np.errstate(divide='ignore'):
        gain = np.where(f > 0, 1 / (1 + (hz / np.maximum(f, 1e-9)) ** 4), 0.0)
    return np.fft.irfft(spectrum * gain, n)[pad:pad + len(x)]


def expand(x):
    hop = 256
    frames = np.array([np.sqrt(np.mean(x[i:i + hop] ** 2)) for i in range(0, len(x) - hop, hop)])
    floor = np.percentile(20 * np.log10(frames + 1e-12), 10)
    threshold = floor + kThresholdAboveFloor
    window = int(kLevelSeconds * FS)
    level = np.sqrt(np.convolve(x ** 2, np.ones(window) / window, 'same')) + 1e-12
    ahead = int(kLookAheadSeconds * FS)
    level = np.concatenate([level[ahead:], np.full(ahead, level[-1])])
    cut = np.clip((threshold - 20 * np.log10(level)) * (kRatio - 1), 0, kMaxCut)
    attack = np.exp(-1 / (kAttackSeconds * FS))
    release = np.exp(-1 / (kReleaseSeconds * FS))
    smoothed = np.empty_like(cut)
    s = 0.0
    for i, c in enumerate(cut):
        a = attack if c < s else release  # Less cut opens fast; more cut closes slowly.
        s = a * s + (1 - a) * c
        smoothed[i] = s
    return x * 10 ** (-smoothed / 20), floor, threshold


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('input')
    parser.add_argument('output')
    parser.add_argument('--highpass', type=float, default=50.0)
    args = parser.parse_args()
    x = high_pass(read(args.input), args.highpass)
    y, floor, threshold = expand(x)
    write_flac(args.output, y)
    print(f'{args.output}: noise floor {floor:.1f} dBFS, expander below {threshold:.1f} dBFS')


if __name__ == '__main__':
    main()
