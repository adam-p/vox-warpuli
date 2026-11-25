"""The freeze renders' levels: RMS in 2 s windows after freeze comes on, peak,
and the first and last diagnostics after freeze."""
import csv
import glob
import os
import wave

import numpy as np

OUT = 'D:/Code-Misc/eurorack-firmware/vocoder-lab/renders/fortuneteller/freeze_prototypes'
for path in sorted(glob.glob(OUT + '/*.wav')):
    name = os.path.basename(path)[:-4]
    with wave.open(path) as w:
        rate = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
    cells = []
    for start in range(10, int(len(x) / rate) - 1, 3):
        y = x[start * rate:(start + 3) * rate]
        cells.append(f'{10 * np.log10(np.mean(y ** 2) + 1e-12):6.1f}')
    talk = x[3 * rate:9 * rate]
    print(f'{name:24s} talk {10 * np.log10(np.mean(talk ** 2) + 1e-12):6.1f} peak {np.abs(x).max():.2f} | ' + ' '.join(cells))
    rows = list(csv.DictReader(open(os.path.join(OUT, name + '.diag.csv'))))
    frozen = [r for r in rows if float(r['freeze']) > 0.5]
    if frozen:
        for r in (frozen[0], frozen[len(frozen) // 2], frozen[-1]):
            print('   ', {k: round(float(v), 3) for k, v in r.items()})
