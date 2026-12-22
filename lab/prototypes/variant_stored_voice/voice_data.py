"""The stored voice prototype's data: the recording's first sentence, three ways, into
warps/dsp/stored_voice_data.h (kept out of git: it is the recording).

- LPC frames at 16 kHz: every --hop ms, a gain, a pitch, a voicing, and --order reflection
  coefficients, a byte each. Pre-emphasized 0.9, a 30 ms Hann window, the coefficients as
  asin(k), which spends the byte's steps near +-1.
- 4-bit audio (IMA ADPCM) at 16 kHz, with the decoder's state at each syllable's start.
- The recording itself, 16-bit at 32 kHz, for comparison (not to be stored on a module).

All at the same level: kStoredVoiceLevel brings the loud 20 ms frames (the 95th percentile)
to those of the simulator's fortuneteller voice with Level 2 at -15 dB, what the vocoder is
tuned for. The syllables (syllables.json, from align.py) are in frames of the hop.

  uv run --with scipy --with librosa python voice_data.py RECORDING [--hop MS] [--order N] [--out FILE]
"""
import argparse
import json
import subprocess
from pathlib import Path

import librosa
import numpy as np

HERE = Path(__file__).resolve().parent
LAB = HERE.parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('recording')
parser.add_argument('--hop', type=int, default=20)
parser.add_argument('--order', type=int, default=20)
parser.add_argument('--out', type=Path, default=HERE / 'warps' / 'dsp' / 'stored_voice_data.h')
args = parser.parse_args()
SR = 16000
hop = SR * args.hop // 1000

syllables = json.loads((HERE / 'syllables.json').read_text())
begin = syllables[0]['start'] - 0.02
length = syllables[-1]['end'] + 0.06 - begin


def read(path, rate, *filters):
    raw = subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', str(path), '-af', ','.join(filters) or 'anull',
                          '-ar', str(rate), '-f', 'f32le', '-'], check=True, capture_output=True).stdout
    return np.frombuffer(raw, '<f4').astype(float)


def voice(rate):
    # Adam spoke into the left microphone.
    x = read(args.recording, rate, 'pan=mono|c0=c0', 'highpass=f=50', 'highpass=f=50',
             f'atrim=start={begin}:duration={length}', 'asetpts=PTS-STARTPTS')
    fade = int(0.005 * rate)
    x[:fade] *= np.linspace(0, 1, fade)
    x[-fade:] *= np.linspace(1, 0, fade)
    return x


def loud(x, rate):
    n = rate // 50
    return np.percentile(np.sqrt(np.mean(x[:len(x) // n * n].reshape(-1, n) ** 2, 1)), 95)


x32 = voice(32000)
scale = 10 ** (-1 / 20) / np.abs(x32).max()
x32 *= scale
x = voice(SR) * scale
fortune = read(LAB / 'voices' / 'fortuneteller.flac', 32000)
level = loud(fortune, 32000) * 10 ** (-15 / 20) / loud(x32, 32000)

# Pitch, and how periodic each frame is at it.
frames = len(x) // hop + 1
f0, voiced, _ = librosa.pyin(x, fmin=60, fmax=300, sr=SR, frame_length=1024, hop_length=hop)
f0, voiced = f0[:frames], voiced[:frames]
known = np.nonzero(voiced)[0]
pitch = np.exp(np.interp(np.arange(frames), known, np.log(f0[known])))
window = np.hanning(482)[1:-1]
padded = np.pad(x, 1024)
emphasized = padded.copy()
emphasized[1:] -= 0.9 * padded[:-1]
data = np.zeros((frames, 3 + args.order), np.uint8)
for i in range(frames):
    centre = 1024 + i * hop
    w = emphasized[centre - 240:centre + 240] * window
    r = np.correlate(w, w, 'full')[479:480 + args.order]
    r[0] = r[0] * 1.0001 + 1e-9
    r *= np.exp(-0.5 * (2 * np.pi * 30 * np.arange(args.order + 1) / SR) ** 2)
    a, error, k = np.array([1.0]), r[0], np.zeros(args.order)
    for m in range(1, args.order + 1):
        k[m - 1] = -np.dot(a, r[m:0:-1]) / error
        a = np.append(a, 0) + k[m - 1] * np.append(a, 0)[::-1]
        error *= 1 - k[m - 1] ** 2
    gain = np.sqrt(error / np.sum(window ** 2))
    voicing = 0.0
    if voiced[i]:
        lag = int(round(SR / pitch[i]))
        s = padded[centre - 200:centre + 200 + lag]
        p, q = s[:-lag], s[lag:]
        rho = np.dot(p, q) / np.sqrt(np.dot(p, p) * np.dot(q, q) + 1e-12)
        voicing = np.clip((rho - 0.3) / 0.6, 0, 1)
    data[i, 0] = np.clip(round(255 + 20 * np.log10(gain + 1e-9) / 0.375), 0, 255)
    data[i, 1] = np.clip(round(96 * np.log2(pitch[i] / 50)), 0, 255)
    data[i, 2] = round(255 * voicing)
    data[i, 3:] = np.round(np.arcsin(np.clip(k, -1, 1)) * 2 / np.pi * 127).astype(np.int8).view(np.uint8)

table = []
for s in syllables:
    start, vowel, end = (int(round((s[key] - begin) * SR / hop)) for key in ('start', 'vowel', 'end'))
    table.append((start, min(max(vowel, start), end - 1), max(end, start + 1)))

# IMA ADPCM.
STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
         97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
         724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
         4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
         18500, 20350, 22385, 24623, 27086, 29794, 32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8]
pcm16 = np.clip(np.round(x * 32767), -32768, 32767).astype(int)
starts = {row[0] * hop for row in table}
states, nibbles, decoded = {}, [], []
predicted, index = 0, 0
for n, sample in enumerate(pcm16.tolist()):
    if n in starts:
        states[n] = (predicted, index)
    step = STEPS[index]
    diff = sample - predicted
    code = 8 if diff < 0 else 0
    diff = abs(diff)
    delta = step >> 3
    for bit, part in ((4, step), (2, step >> 1), (1, step >> 2)):
        if diff >= part:
            code |= bit
            diff -= part
            delta += part
    predicted = max(-32768, min(32767, predicted + (-delta if code & 8 else delta)))
    index = max(0, min(88, index + INDEX[code & 7]))
    nibbles.append(code)
    decoded.append(predicted)
nibbles += [0] * (len(nibbles) % 2)
packed = [a | b << 4 for a, b in zip(nibbles[::2], nibbles[1::2])]
noise = np.array(decoded) - pcm16


def rows(values, per_line=24):
    values = [str(v) for v in values]
    return ',\n'.join('  ' + ', '.join(values[i:i + per_line]) for i in range(0, len(values), per_line))


header = f"""// Made by lab/prototypes/variant_stored_voice/voice_data.py; see there.

#ifndef WARPS_DSP_STORED_VOICE_DATA_H_
#define WARPS_DSP_STORED_VOICE_DATA_H_

#include <cstdint>

namespace warps {{

const int kStoredVoiceOrder = {args.order};
const int kStoredVoiceHop = {hop};  // At 16 kHz.
const int kStoredVoiceFrames = {frames};
const int kStoredVoiceSyllables = {len(table)};
const int kStoredVoiceSamples = {len(x)};  // At 16 kHz.
const int kStoredVoiceSamples32 = {len(x32)};
const float kStoredVoiceLevel = {level:.6f}f;

struct StoredSyllable {{
  uint16_t start, vowel, end;  // Frames.
  int16_t adpcm_predicted;
  uint8_t adpcm_index;
}};
const StoredSyllable kStoredSyllables[kStoredVoiceSyllables] = {{
""" + '\n'.join(f"  {{ {s}, {v}, {e}, {states[s * hop][0]}, {states[s * hop][1]} }},  // {t['text']}"
                for (s, v, e), t in zip(table, syllables)) + f"""
}};
const uint8_t kStoredFrames[kStoredVoiceFrames][3 + kStoredVoiceOrder] = {{
""" + ',\n'.join('  { ' + ', '.join(map(str, row)) + ' }' for row in data.tolist()) + f"""
}};
const uint8_t kStoredAdpcm[] = {{
{rows(packed)}
}};
const int16_t kStoredPcm[kStoredVoiceSamples32] = {{
{rows(np.clip(np.round(x32 * 32767), -32768, 32767).astype(int).tolist())}
}};

}}  // namespace warps

#endif  // WARPS_DSP_STORED_VOICE_DATA_H_
"""
args.out.parent.mkdir(parents=True, exist_ok=True)
args.out.write_bytes(header.encode())
seconds = len(x) / SR
print(f'{seconds:.2f} s; {frames} frames, {data.size} bytes ({data.size / seconds / 1000:.2f} KB/s); '
      f'ADPCM {len(packed)} bytes ({len(packed) / seconds / 1000:.2f} KB/s), '
      f'SNR {10 * np.log10(np.mean(pcm16.astype(float) ** 2) / np.mean(noise.astype(float) ** 2)):.1f} dB; '
      f'level {20 * np.log10(level):.1f} dB; pitch {np.percentile(f0[known], [5, 50, 95]).round()}; '
      f'voiced {np.mean(voiced) * 100:.0f}%')
