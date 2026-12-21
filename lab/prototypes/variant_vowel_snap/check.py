"""The vowel snap's checks, on render_steps.mjs's outputs in a directory (argument): the
firmware's build and the variant's, on fortuneteller and tobe's first 26 s, at the formant
filter zone's centre (0.748), Timbre at noon, saw at Level 1's noon: base and tobe_base
(firmware), snap0 (amount 0), snap1 (amount 1, with csv of snap_vowel, measured_f1_hz,
measured_f2_hz, formant_f1_hz, formant_f2_hz), tobe_amount_sweep (amount 0 to 1, csv).
Prints snap 0 against the firmware, loudness, clicks, vowel changes, and how far F1 and F2
move.

  uv run --with scipy python check.py <directory>
"""
import csv, sys
import numpy as np
from scipy.signal import lfilter
D = sys.argv[1]
def load(n): return np.fromfile(f'{D}/{n}.f32', '<f4')
def kdb(x):
    b1, a1 = [1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]
    b2, a2 = [1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]
    return 10*np.log10(np.mean(lfilter(b2, a2, lfilter(b1, a1, x))**2)+1e-12) - 0.691
def clicks(x):
    d = np.diff(x); b = d[:len(d)//320*320].reshape(-1, 320)
    rms = np.sqrt(np.mean(b**2, 1)) + 1e-6
    return int(np.sum(np.abs(b).max(1) > 8*rms))
base, s0, s1 = load('base'), load('snap0'), load('snap1')
print(f'snap amount 0 vs firmware: max |difference| {np.abs(base - s0).max():.2e}')
print(f'loudness: firmware {kdb(base):.1f}, snap 1 {kdb(s1):.1f} LUFS-ish; clicks firmware {clicks(base)}, snap 1 {clicks(s1)}; peak {np.abs(base).max():.2f} / {np.abs(s1).max():.2f}')
tb, ts = load('tobe_base'), load('tobe_amount_sweep')
print(f'tobe: loudness firmware {kdb(tb):.1f}, amount sweep {kdb(ts):.1f}; clicks {clicks(tb)} / {clicks(ts)}')
names = ['heed','hid','head','had','hod','hawed','hood',"who'd",'hud','heard']
for name in ['snap1', 'tobe_amount_sweep']:
    rows = list(csv.DictReader(open(f'{D}/{name}.csv')))
    v = [int(float(r['snap_vowel'])) for r in rows]
    t = [float(r['t']) for r in rows]
    changes = sum(1 for a, b in zip(v, v[1:]) if a != b and a >= 0)
    counts = {names[k]: v.count(k) for k in range(10) if v.count(k)}
    dur = t[-1] - t[0]
    print(f'{name}: {changes} vowel changes in {dur:.0f} s ({changes/dur:.1f}/s); time per vowel (state rows): {counts}')
    m1 = np.array([float(r['measured_f1_hz']) for r in rows]); p1 = np.array([float(r['formant_f1_hz']) for r in rows])
    m2 = np.array([float(r['measured_f2_hz']) for r in rows]); p2 = np.array([float(r['formant_f2_hz']) for r in rows])
    if name == 'snap1':
        mv = np.abs(np.log2(p1/m1)); mv2 = np.abs(np.log2(p2/m2))
        print(f'   F1 moved median {12*np.median(mv):.1f} st (90th pct {12*np.percentile(mv,90):.1f}); F2 median {12*np.median(mv2):.1f} st (90th {12*np.percentile(mv2,90):.1f})')
