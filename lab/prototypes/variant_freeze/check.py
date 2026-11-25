"""Checks on the freeze renders: swarm at Timbre 0 against now, and the size of the
biggest sample-to-sample jump after freeze comes on, against the voice's."""
import wave

import numpy as np

OUT = 'D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/fortuneteller/freeze_prototypes/'
RATE = 32000


def read(name):
    with wave.open(OUT + name + '.wav') as w:
        return np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0


now = read('0_now')
swarm = read('1_swarm')
a, b = int(9.3 * RATE), int(9.95 * RATE)
print('Timbre 0, 9.3 to 9.95 s: now', f'{10 * np.log10(np.mean(now[a:b] ** 2)):.2f} dB,',
      'difference', f'{10 * np.log10(np.mean((now[a:b] - swarm[a:b]) ** 2) + 1e-14):.1f} dB')
for name in ['0_now', '1_swarm', '2_scan_grain', '3_scan_carrier', '4_scan_carrier_wander']:
    x = read(name)
    print(f'{name:24s} largest step: talk {np.abs(np.diff(x[:9 * RATE])).max():.3f}, frozen {np.abs(np.diff(x[int(9.2 * RATE):])).max():.3f}')
