"""Checks of the aux output prototype through its build: levels (K-weighted) of the main output
alone and the aux alone at 0 dB, for each cutoff and gated or plain; the main output's lag behind
the plain aux (envelope cross-correlation, aux undelayed); the gate's share of the aux energy in
voiced and unvoiced hops (by the tracker); clicks (largest sample-to-sample step of aux alone)."""
import subprocess
import wave
from pathlib import Path

import numpy as np
from scipy.signal import butter, lfilter, sosfilt

S = Path('C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad')
LAB = Path('D:/Code-Misc/eurorack-firmware/vocoder-lab')
WASM = S / 'variant_aux_voice/build/warps.wasm'
ALGO = 0.004 + 0.5 * (1 - 2 * 0.004) / 6
VOICES = {'fortuneteller': 0.1875, 'happy_birthday': 0.1875, 'tobe': 0.375}


def render(voice, level_2, tests):
    path = S / 'variant_aux_voice/tmp.wav'
    subprocess.run(['node', str(S / 'render_ext_cv.mjs'), str(WASM), str(LAB / f'renders/{voice}/inputs/modulator_32k.wav'),
                    str(path), '0.5', str(level_2), str(ALGO), '0', 'tests=' + ','.join(map(str, tests))],
                   check=True, stdout=subprocess.DEVNULL)
    with wave.open(str(path)) as w:
        y = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    path.unlink()
    return y


def k_db(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    return 10 * np.log10(np.mean(lfilter(b2, a2, lfilter(b1, a1, x)) ** 2) + 1e-12) - 0.691


def envelope(x, hop=64):
    sos = butter(2, 30, fs=32000 / hop, output='sos')
    e = np.sqrt(np.mean(x[:len(x) // hop * hop].reshape(-1, hop) ** 2, axis=1))
    return np.log(sosfilt(sos, e) + 1e-6)


for voice, level_2 in VOICES.items():
    main = render(voice, level_2, [0.667, 2, 0, 0, 0])
    print(f'{voice}: main alone {k_db(main):.1f} dB')
    for cutoff, cname in enumerate(['4 kHz', '2.5 kHz', '6 kHz']):
        for gate, gname in enumerate(['gated', 'plain']):
            aux = render(voice, level_2, [0.667, 1, cutoff, gate, 0])
            print(f'  aux alone {cname:7s} {gname:5s}: {k_db(aux):6.1f} dB (against main {k_db(aux) - k_db(main):+.1f}), '
                  f'largest step {np.max(abs(np.diff(aux))):.3f}')
    plain = render(voice, level_2, [0.667, 1, 0, 1, 1])  # Undelayed.
    a, m = envelope(plain), envelope(main)
    a, m = a - a.mean(), m - m.mean()
    lags = np.arange(-40, 41)
    c = [np.sum(a[max(0, -l):len(a) - max(0, l)] * m[max(0, l):len(m) - max(0, -l)]) for l in lags]
    print(f'  main output lags the voice by {lags[int(np.argmax(c))] * 64 / 32:.0f} ms (envelopes, 2 ms steps)')
