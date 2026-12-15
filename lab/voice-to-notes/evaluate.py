"""Scores the voice-to-notes prototype against vocadito's notes (40 recordings of solo singing, each
transcribed by two people), beside Basic Pitch and the two people against each other.

    evaluate.py <dir of 32 kHz .f32 files> <voice_to_notes.exe> [--basic-pitch bp.json] [--tune N]

The singers are split in two: settings are tuned on one half (--tune N tries N random settings there) and
reported on both. A note is right if it starts within 50 ms of the person's and is within half a semitone
of it. Needs numpy and mir_eval.
"""
import argparse
import csv
import json
import random
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import mir_eval
import numpy as np

LAB = Path(__file__).resolve().parent.parent
VOCADITO = LAB / 'downloads' / 'vocadito'
RANGES = {
    'pitch_cost': (0.2, 1.5), 'pitch_cost_cap': (0.5, 2.5), 'unvoiced_cost': (0.05, 0.8),
    'rest_cost': (0.2, 1.5), 'start_cost': (1, 10), 'change_cost': (2, 14), 'repeat_cost': (4, 25),
    'dip_weight': (0.2, 3), 'dip_floor': (0, 6), 'dip_cap': (6, 24), 'quiet': (20, 45),
    'min_seconds': (0.04, 0.14),
}


def annotated(track, annotator):
    rows = np.loadtxt(VOCADITO / 'Annotations' / 'Notes' / f'vocadito_{track}_notes{annotator}.csv',
                      delimiter=',', ndmin=2)
    return np.column_stack([rows[:, 0], rows[:, 0] + rows[:, 2]]), rows[:, 1]


def ours(exe, files, settings):
    args = [f'{k}={v}' for k, v in settings.items()]
    lines = subprocess.run([exe, *args, *map(str, files)], check=True, capture_output=True, text=True).stdout
    result, notes = {}, None
    for line in lines.splitlines():
        if line.startswith('file '):
            notes = result.setdefault(Path(line.split()[1]).stem, [])
        else:
            notes.append([float(x) for x in line.split()])
    return {name: (np.array([n[:2] for n in notes]).reshape(-1, 2),
                   440 * 2 ** ((np.array([n[2] for n in notes]) - 69) / 12)) for name, notes in result.items()}


def score(estimates, tracks, reference=('A1', 'A2')):
    """Mean over tracks and annotators: precision, recall, F1; F1 with the note's end too; F1 of starts alone."""
    rows = []
    for t in tracks:
        intervals, pitches = estimates[f'vocadito_{t}']
        for a in reference:
            ref_i, ref_p = annotated(t, a)
            if len(pitches) == 0:
                rows.append([0] * 5)
                continue
            p, r, f, _ = mir_eval.transcription.precision_recall_f1_overlap(ref_i, ref_p, intervals, pitches,
                                                                           offset_ratio=None)
            _, _, with_end, _ = mir_eval.transcription.precision_recall_f1_overlap(ref_i, ref_p, intervals, pitches)
            _, _, start = mir_eval.transcription.onset_precision_recall_f1(ref_i, intervals)
            rows.append([p, r, f, with_end, start])
    return np.mean(rows, axis=0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('f32', type=Path)
    parser.add_argument('exe')
    parser.add_argument('--basic-pitch', type=Path)
    parser.add_argument('--tune', type=int, default=0)
    parser.add_argument('--set', nargs='*', default=[], help='name=value')
    args = parser.parse_args()

    with open(VOCADITO / 'vocadito_metadata.csv') as f:
        singer = {int(row['track_id']): row['singer_id'] for row in csv.DictReader(f)}
    singers = sorted(set(singer.values()))
    random.Random(1).shuffle(singers)
    half = {s: i % 2 for i, s in enumerate(singers)}
    tune_on = [t for t in singer if half[singer[t]] == 0]
    test_on = [t for t in singer if half[singer[t]] == 1]
    files = {t: args.f32 / f'vocadito_{t}.f32' for t in singer}

    settings = dict(s.split('=') for s in args.set)
    if args.tune:
        rng = random.Random(2)
        tune_files = [files[t] for t in tune_on]

        def trial(candidate):
            return score(ours(args.exe, tune_files, candidate), tune_on)[2], candidate

        with ThreadPoolExecutor(12) as pool:
            tried = list(pool.map(trial, [{k: round(rng.uniform(*r), 3) for k, r in RANGES.items()}
                                          for _ in range(args.tune // 2)]))
            # The rest near the best so far.
            for spread in (0.2, 0.1, 0.05):
                tried.sort(key=lambda x: -x[0])
                near = []
                for _ in range(args.tune // 6):
                    base = rng.choice(tried[:10])[1]
                    near.append({k: round(min(hi, max(lo, base[k] + rng.gauss(0, spread * (hi - lo)))), 3)
                                 for k, (lo, hi) in RANGES.items()})
                tried += pool.map(trial, near)
        tried.sort(key=lambda x: -x[0])
        for f, s in tried[:5]:
            print(f'{f:.3f}', ' '.join(f'{k}={v}' for k, v in s.items()))
        settings = tried[0][1]

    rows = {'ours': ours(args.exe, list(files.values()), settings)}
    if args.basic_pitch:
        data = json.loads(args.basic_pitch.read_text())
        for kind in ('default', 'voice'):
            rows[f'Basic Pitch, {kind}'] = {
                k.split('/')[0]: (np.array([n[:2] for n in v]).reshape(-1, 2),
                                  440 * 2 ** ((np.array([n[2] for n in v]) - 69) / 12))
                for k, v in data.items() if k.endswith('/' + kind)}
    people = {f'vocadito_{t}': annotated(t, 'A2') for t in singer}
    print(f'{len(tune_on)} recordings tuned on, {len(test_on)} tested on')
    print(f'{"":24}{"":6} precision recall    F1  F1+end  starts')
    for name, tracks in (('tuned', tune_on), ('test', test_on)):
        for who, estimates in rows.items():
            print(f'{who:24}{name:6}', ' '.join(f'{x:7.3f}' for x in score(estimates, tracks)))
        print(f'{"the two people":24}{name:6}', ' '.join(f'{x:7.3f}' for x in score(people, tracks, ('A1',))))


if __name__ == '__main__':
    main()
