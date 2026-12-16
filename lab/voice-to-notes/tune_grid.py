"""Tunes the grid settings on recordings whose melody is known, leaving one out at a time.

    tune_grid.py <voice_to_notes.exe> <trials> <sung.f32>:<melody.txt>:<step seconds> ...

For each recording, the settings that do best on the others are scored on it. Then the settings that do best
on all of them. The score is the notes exactly right, less half of each one missing or extra.
"""
import random
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from compare_melody import align

RANGES = {'syllable_weight': (0.5, 3), 'syllable_floor': (5, 14), 'syllable_cap': (4, 16),
          'grid_start_cost': (1, 12), 'grid_change_cost': (1, 12), 'key_cost': (1, 12), 'slide_rate': (8, 40),
          'early': (0.02, 0.08), 'reach': (0.03, 0.08)}


def count(exe, item, settings):
    sung, melody, step = item
    right = [tuple(int(x) for x in line.split()) for line in open(melody) if line.strip()]
    lines = subprocess.run([exe, *(f'{k}={v}' for k, v in settings.items()), f'step={step}', sung], check=True,
                           capture_output=True, text=True).stdout.splitlines()[1:]
    found = [tuple(int(x) for x in line.split()) for line in lines]
    best = None
    for shift in range(-3, 4):
        for key in (0, 1, -1):
            c, pairs = align(right, [(s + shift, l, n + key, v) for s, l, n, v in found])
            if best is None or c < best[0]:
                best = c, sum(a[0] == b[0] and a[2] == b[2] for a, b in pairs), len(right) - len(pairs), len(found) - len(pairs)
    return *best[1:], len(right)


def main():
    exe, trials, *items = sys.argv[1:]
    items = [i.split(':') for i in items]
    rng = random.Random(1)

    def scored(settings):
        counts = [count(exe, i, settings) for i in items]
        return [(r - 0.5 * (m + x)) / n for r, m, x, n in counts], counts, settings

    with ThreadPoolExecutor(12) as pool:
        tried = list(pool.map(scored, [{k: round(rng.uniform(*v), 3) for k, v in RANGES.items()}
                                       for _ in range(int(trials))]))
    for i, item in enumerate(items):
        best = max(tried, key=lambda t: sum(t[0]) - t[0][i])
        print(f'left out {item[0].split("/")[-1]:24} right {best[1][i][0]} of {best[1][i][3]}, missing {best[1][i][1]}, extra {best[1][i][2]}')
    for t in sorted(tried, key=lambda t: -sum(t[0]))[:6]:
        print(f'{sum(t[0]) / len(items):.3f}', [c[:3] for c in t[1]], ' '.join(f'{k}={v}' for k, v in t[2].items()))


if __name__ == '__main__':
    main()
