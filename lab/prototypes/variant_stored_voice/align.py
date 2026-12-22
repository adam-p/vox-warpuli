"""The stored voice prototype's syllables: where each syllable of the recording's first
sentence starts, its loudest voiced moment (the vowel that can be held), and where it ends.
Forced alignment of the letters (torchaudio's wav2vec2, a CTC model: each letter's time is
its strongest frame's), then each syllable's start moved to the quietest moment just before
its first letter. Writes syllables.json (times in seconds of the recording), read by
voice_data.py.

  uv run --no-project --python 3.12 --with torch --with torchaudio --with scipy --with numpy \\
      python align.py RECORDING
"""
import json
import subprocess
import sys
from pathlib import Path

import numpy as np
import torch
import torchaudio
from scipy.signal import butter, sosfiltfilt

HERE = Path(__file__).resolve().parent
SR = 16000
SECONDS = 16.9  # The first sentence, and some of the pause after it.
TEXT = ('to be or not to be that is the ques-tion whe-ther tis no-bler in the mind to suf-fer '
        'the slings and ar-rows of out-ra-geous for-tune or to take arms a-gainst a sea of '
        'trou-bles and by op-po-sing end them')

raw = subprocess.run(['ffmpeg', '-loglevel', 'error', '-i', sys.argv[1], '-t', str(SECONDS), '-af',
                      'pan=mono|c0=c0,highpass=f=50,highpass=f=50', '-ar', str(SR), '-f', 'f32le', '-'],
                     check=True, capture_output=True).stdout
x = np.frombuffer(raw, '<f4').copy()

bundle = torchaudio.pipelines.WAV2VEC2_ASR_BASE_960H
model = bundle.get_model().eval()
with torch.inference_mode():
    emission, _ = model(torch.tensor(x / np.abs(x).max())[None])
emission = torch.log_softmax(emission, -1)
labels = {c: i for i, c in enumerate(bundle.get_labels())}
words = TEXT.split()
tokens, owner = [], []  # Each letter's label, and its syllable (-1 the word break).
texts, first_in_word = [], []
for w, word in enumerate(words):
    if w:
        tokens.append(labels['|'])
        owner.append(-1)
    for s, syllable in enumerate(word.split('-')):
        for c in syllable.upper():
            tokens.append(labels[c])
            owner.append(len(texts))
        texts.append(syllable)
        first_in_word.append(s == 0)
path, _ = torchaudio.functional.forced_align(emission, torch.tensor([tokens]), blank=0)
path = path[0].tolist()
step = len(x) / SR / len(path)
times, previous, t = [[] for _ in texts], 0, -1
for i, k in enumerate(path):
    if k and k != previous:
        t += 1
        if owner[t] >= 0:
            times[owner[t]].append((i + 0.5) * step)
    previous = k
assert t == len(tokens) - 1

hop = SR // 200  # 5 ms.


def level_db(y, window):
    p = np.convolve(y ** 2, np.ones(window) / window, 'same')[::hop]
    return 10 * np.log10(p + 1e-12)


level = level_db(x, SR // 80)
voiced = level_db(sosfiltfilt(butter(2, [100, 900], 'band', fs=SR, output='sos'), x), SR // 50)
floor = level.max() - 42
starts = []
for i, letters in enumerate(times):
    lo = max(letters[0] - 0.12, times[i - 1][-1] if i else 0.0)
    a, b = int(lo / 0.005), max(int(lo / 0.005) + 1, int((letters[0] + 0.015) / 0.005))
    starts.append((a + int(np.argmin(level[a:b]))) * 0.005)
# None shorter than 90 ms: it takes the difference from the one before.
for i in range(len(starts) - 1):
    if starts[i + 1] - starts[i] < 0.09:
        starts[i] = max(starts[i + 1] - 0.09, starts[i - 1] + 0.09)
out = []
for i, start in enumerate(starts):
    end = starts[i + 1] if i + 1 < len(starts) else len(x) / SR
    a, b = int(start / 0.005), int(end / 0.005)
    vowel = a + int(np.argmax(voiced[a:b]))
    # A pause after it: it ends where the level last falls under the floor.
    quiet = [j for j in range(vowel, b) if level[j:j + 24].max(initial=-200) < floor]
    if quiet:
        end = min(end, quiet[0] * 0.005 + 0.03)
    out.append({'text': texts[i], 'word': bool(first_in_word[i]), 'start': round(start, 3),
                'vowel': round(vowel * 0.005, 3), 'end': round(end, 3)})
(HERE / 'syllables.json').write_bytes((json.dumps(out, indent=1) + '\n').encode())
for s in out:
    print(f"{s['text']:8s} {s['start']:7.3f} {s['vowel']:7.3f} {s['end']:7.3f}  {1000 * (s['end'] - s['start']):4.0f} ms")
