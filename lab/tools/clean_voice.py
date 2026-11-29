"""Turns down a voice recording's background noise: a high-pass for the rumble,
then a downward expander for the pauses. Written for the simulator's built-in
voices recorded on the Zoom recorder (tobe, happy_birthday), whose background,
vocoded, came through as murmuring buzz between the words.

  uv run tools/clean_voice.py IN OUT [--highpass HZ]

IN is anything ffmpeg reads (the simulator's voices: renders/<name>/inputs/
modulator_32k.wav). OUT keeps IN's sample rate and channels, 16-bit, as FLAC
or as WAV (only the fmt and data chunks, as a Disting plays) by its
extension. Needs ffmpeg and ffprobe on PATH.

- High-pass: a second-order Butterworth, run forwards and backwards (zero
  phase, so 12 dB an octave twice), at --highpass (default 50 Hz: under a low
  male voice's fundamental, over the rumble's peak at 40 to 60 Hz), on each
  channel.
- Expander: on the channels' mean, the noise floor is the 10th percentile of
  the 8 ms frames' RMS level, and the threshold kThresholdAboveFloor over it.
  Below the threshold, each dB of level becomes kRatio dB, down to kMaxCut,
  on a 5 ms RMS level read 10 ms ahead, with a 2 ms attack and a 60 ms
  release, so that onsets aren't clipped and word tails fade rather than
  chop. The same gain goes to every channel. Speech, well above the
  threshold, is untouched.
"""
import argparse
import json
import subprocess

import numpy as np

kThresholdAboveFloor = 8.0  # dB.
kRatio = 3.0
kMaxCut = 24.0  # dB.
kFrameSeconds = 0.008
kLevelSeconds = 0.005
kLookAheadSeconds = 0.010
kAttackSeconds = 0.002
kReleaseSeconds = 0.060


def read(path):
    """The samples, frames by channels, and the sample rate."""
    probe = json.loads(subprocess.run(
        ['ffprobe', '-v', 'error', '-select_streams', 'a:0', '-show_entries', 'stream=sample_rate,channels',
         '-of', 'json', path], capture_output=True, check=True).stdout)['streams'][0]
    rate, channels = int(probe['sample_rate']), int(probe['channels'])
    pcm = subprocess.run(['ffmpeg', '-v', 'error', '-i', path, '-f', 's16le', '-'],
                         capture_output=True, check=True).stdout
    x = np.frombuffer(pcm, np.int16).astype(np.float64) / 32768
    return x.reshape(-1, channels), rate


def write(path, x, rate):
    channels = x.shape[1]
    pcm = (np.clip(x, -1, 32767 / 32768) * 32768).round().astype(np.int16).tobytes()
    codec = ['-c:a', 'flac', '-compression_level', '8'] if path.lower().endswith('.flac') else ['-c:a', 'pcm_s16le']
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 's16le', '-ar', str(rate), '-ac', str(channels), '-i', '-',
                    '-map_metadata', '-1', '-fflags', '+bitexact', '-flags:a', '+bitexact', *codec, path],
                   input=pcm, check=True)


def high_pass(x, hz, rate):
    # Forward and backward through a second-order Butterworth: its magnitude
    # squared, at zero phase, applied in the frequency domain (with 1 s of
    # padding so that the ends don't wrap).
    pad = rate
    n = len(x) + 2 * pad
    f = np.fft.rfftfreq(n, 1 / rate)
    gain = np.where(f > 0, 1 / (1 + (hz / np.maximum(f, 1e-9)) ** 4), 0.0)
    out = np.empty_like(x)
    for c in range(x.shape[1]):
        spectrum = np.fft.rfft(np.concatenate([np.zeros(pad), x[:, c], np.zeros(pad)]))
        out[:, c] = np.fft.irfft(spectrum * gain, n)[pad:pad + len(x)]
    return out


def expander_gain(mono, rate):
    hop = round(kFrameSeconds * rate)
    frames = np.array([np.sqrt(np.mean(mono[i:i + hop] ** 2)) for i in range(0, len(mono) - hop, hop)])
    floor = np.percentile(20 * np.log10(frames + 1e-12), 10)
    threshold = floor + kThresholdAboveFloor
    window = round(kLevelSeconds * rate)
    level = np.sqrt(np.convolve(mono ** 2, np.ones(window) / window, 'same')) + 1e-12
    ahead = round(kLookAheadSeconds * rate)
    level = np.concatenate([level[ahead:], np.full(ahead, level[-1])])
    cut = np.clip((threshold - 20 * np.log10(level)) * (kRatio - 1), 0, kMaxCut)
    attack = np.exp(-1 / (kAttackSeconds * rate))
    release = np.exp(-1 / (kReleaseSeconds * rate))
    smoothed = np.empty_like(cut)
    s = 0.0
    for i, c in enumerate(cut):
        a = attack if c < s else release  # Less cut opens fast; more cut closes slowly.
        s = a * s + (1 - a) * c
        smoothed[i] = s
    return 10 ** (-smoothed / 20), floor, threshold


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('input')
    parser.add_argument('output')
    parser.add_argument('--highpass', type=float, default=50.0)
    args = parser.parse_args()
    x, rate = read(args.input)
    x = high_pass(x, args.highpass, rate)
    gain, floor, threshold = expander_gain(x.mean(axis=1), rate)
    write(args.output, x * gain[:, None], rate)
    print(f'{args.output}: {rate} Hz, {x.shape[1]} channel(s); noise floor {floor:.1f} dBFS, '
          f'expander below {threshold:.1f} dBFS')


if __name__ == '__main__':
    main()
