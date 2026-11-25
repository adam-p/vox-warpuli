"""Tests whether whisper's noise causes the burst on release from freeze: a build
of the variant with RenderWhisper skipped, the same back-and-forths, and the
level around each release beside the variant's own."""
import shutil
import subprocess
import wave
from pathlib import Path

import numpy as np

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
TREE = S / 'variant_freeze_nowhisper'
WEB = S / 'variant_freeze_nowhisper_web'
OUT = S / 'spike_nowhisper'
OUT.mkdir(exist_ok=True)
if TREE.exists():
    shutil.rmtree(TREE)
shutil.copytree(S / 'variant_freeze', TREE, ignore=shutil.ignore_patterns('*.py', '*.sh'))
path = TREE / 'warps' / 'dsp' / 'modulator.cc'
s = path.read_text(encoding='utf-8')
old = '  if (model == VOICE_MODEL_WHISPER) {\n    RenderWhisper('
assert s.count(old) == 1
path.write_text(s.replace(old, '  if (false) {\n    RenderWhisper('), encoding='utf-8', newline='\n')
subprocess.run(['uv', 'run', 'tools/build_web.py', '--variant', str(TREE), '--out', str(WEB)], cwd=LAB, check=True,
               capture_output=True, text=True)

RATE = 32000
STEP = 256


def read(p):
    with wave.open(str(p)) as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


def series(x, r):
    return ' '.join(f'{10 * np.log10(np.mean(x[r + k * STEP:r + (k + 1) * STEP] ** 2) + 1e-12):4.0f}' for k in range(-2, 15))


print(' ' * 28 + ' '.join(f'{8 * k:4d}' for k in range(-2, 15)) + '  ms after release')
for algo in ['0.985', '0.5', '0.0825']:
    at = []
    t = 1.5
    while t < 13:
        at.append(f'{t}:2:1')
        at.append(f'{t + 1.5}:2:{algo}')
        t += 3.0
    out = OUT / f'{algo}.wav'
    subprocess.run(['node', str(S / 'render_ext.mjs'), str(WEB / 'warps.wasm'),
                    str(LAB / 'renders/fortuneteller/inputs/modulator_32k.wav'), str(out),
                    '0.3', '0.1875', algo, '0', 'tests=2,1,0', 'at=' + ','.join(at)], check=True)
    a = read(S / 'spike' / f'fortuneteller_{algo}_scan.wav')
    b = read(out)
    for t in [3.0, 6.0, 9.0, 12.0]:
        r = int(t * RATE)
        print(f'algo {algo:6s} {t:4.0f} s  whisper  ' + series(a, r))
        print(f'{"":14s}no whisper  ' + series(b, r))
