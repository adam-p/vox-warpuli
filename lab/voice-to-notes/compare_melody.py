"""Counts what is left to fix by hand: a melody's notes on the grid against the right ones.

    compare_melody.py <voice_to_notes.exe> <sung.f32> <guide.f32> <step seconds> [name=value ...]

The guide is the melody played by an instrument (its notes are read by the same program, which gets an
instrument right; check its printed count). The sung notes are aligned with it, whatever their time offset.
Printed twice: the notes as found, and moved to the nearest note of the guide's scale.
"""
import subprocess
import sys


def grid(exe, path, *settings):
    lines = subprocess.run([exe, *settings, path], check=True, capture_output=True, text=True).stdout.splitlines()
    return lines[0].split(' ', 2)[2], [tuple(int(x) for x in line.split()) for line in lines[1:]]


def align(right, found):
    """The cheapest pairing: a pair's cost grows with the semitones and steps between them."""
    gap = 1.0
    cost = [[(i + j) * gap for j in range(len(found) + 1)] for i in range(len(right) + 1)]
    move = [[0] * (len(found) + 1) for _ in range(len(right) + 1)]
    for i in range(1, len(right) + 1):
        for j in range(1, len(found) + 1):
            apart = 0.4 * min(abs(right[i - 1][2] - found[j - 1][2]), 3) + 0.5 * abs(right[i - 1][0] - found[j - 1][0])
            cost[i][j], move[i][j] = min((cost[i - 1][j - 1] + apart, 0), (cost[i - 1][j] + gap, 1),
                                         (cost[i][j - 1] + gap, 2))
    pairs, i, j = [], len(right), len(found)
    while i and j:
        m = move[i][j]
        if m == 0:
            i, j = i - 1, j - 1
            pairs.append((right[i], found[j]))
        elif m == 1:
            i -= 1
        else:
            j -= 1
    return cost[-1][-1], pairs[::-1]


def main():
    exe, sung, guide, step, *settings = sys.argv[1:]
    _, right = grid(exe, guide, f'step={step}')
    about, found = grid(exe, sung, f'step={step}', *settings)
    scale = {n[2] % 12 for n in right}
    snapped = [(s, l, min(range(n - 2, n + 3), key=lambda m: (m % 12 not in scale, abs(m - n))), v)
               for s, l, n, v in found]
    print(f'{len(right)} notes in the melody; {about}')
    for name, notes in (('as found', found), ('in the scale', snapped)):
        _, pairs = min(align(right, [(s + shift, *rest) for s, *rest in notes]) for shift in range(-16, 17))
        same = [a[2] == b[2] for a, b in pairs]
        on_time = [a[0] == b[0] for a, b in pairs]
        print(f'{name:13} right {sum(a and b for a, b in zip(same, on_time))}, wrong pitch only '
              f'{sum(b and not a for a, b in zip(same, on_time))} (a semitone off: '
              f'{sum(t and abs(a[2] - b[2]) == 1 for (a, b), t in zip(pairs, on_time))}), wrong step only '
              f'{sum(a and not b for a, b in zip(same, on_time))}, both wrong '
              f'{sum(not a and not b for a, b in zip(same, on_time))}, missing {len(right) - len(pairs)}, '
              f'extra {len(notes) - len(pairs)}')


if __name__ == '__main__':
    main()
