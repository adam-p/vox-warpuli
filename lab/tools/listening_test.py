"""Tests how well an audio model hears defects in vocoder renders.

  uv run tools/listening_test.py build
  uv run tools/listening_test.py run [--effort high] [--max-weekly-points 10] [--match REGEX]
  uv run tools/listening_test.py score [--effort high]

build writes renders/listening_test/: clips/ and trials.json. The clips come from
the public voices (voices/), through build/render.exe, with defects of known size
added; from renders judged by ear before (VERDICTS, skipped where the files are
missing); and from sentences spoken by Windows' speech synthesizer.

run uploads the clips to OpenAI (tools/codex_listen.py) and appends each answer
to results_<effort>.jsonl, so an interrupted run carries on where it stopped. It
stops once the account's weekly usage has risen by --max-weekly-points.

The trials:
  pair        two clips of one performance: which is worse, or are they the same?
              Every pair runs in both orders. Among them, controls: clicks on a
              smooth tone, where nothing masks them, and noise in one band at a
              time, for how high the model hears.
  single      one clip: is there a click or a dropout, and when?
  transcript  vocoded sentences: the share of words heard correctly.
"""
import argparse
import json
import random
import re
import shutil
import subprocess
import tempfile
import wave
from collections import defaultdict
from pathlib import Path

import numpy as np

from codex_listen import CodexError, Listener

ROOT = Path(__file__).resolve().parent.parent
RENDER = ROOT / 'build' / 'render.exe'
OUT = ROOT / 'renders' / 'listening_test'
CLIPS = OUT / 'clips'
RATE = 32000
SEED = 1

# Voice, carrier, and the starts (s) of the 6 s excerpts; the first one gets the defects.
BASES = [('fortuneteller', 'chord', (1.0, 9.0, 17.0)),
         ('happy_birthday', 'saw', (1.0, 12.0, 24.0))]
PAIR_SECONDS = 6.0
SINGLE_SECONDS = 10.0

# Weak, medium, strong. click: height, dB under the clip's peak. dropout: ms.
# muffled: high shelf above 1.5 kHz, dB. hiss: dB under the clip's RMS.
# distortion: drive into tanh, dB.
DEFECTS = {'click': (-20, -10, 0), 'dropout': (5, 20, 60), 'muffled': (-4, -8, -16),
           'hiss': (-40, -30, -20), 'distortion': (6, 12, 24)}
STRENGTHS = ('weak', 'medium', 'strong')
# Hz. Noise in each, 20 dB under the clip's RMS.
CONTROL_BANDS = ((1000, 4000), (4000, 8000), (8000, 12000), (12000, 15500))

# (name, first file, second file, start, expected): judged by ear before this test.
VERDICTS = [
    ('blowout_pretty', 'tobe/formant_blowout/2_pretty_end_before.flac',
     'tobe/formant_blowout/3_pretty_end_after.flac', 2.0, 'first'),
    ('blowout_dirty', 'tobe/formant_blowout/4_dirty_end_before.flac',
     'tobe/formant_blowout/5_dirty_end_after.flac', 2.0, 'first'),
    ('pitch_lag_8ms', 'fortuneteller/pitch_lag/1_pitch_aligned_with_envelope.wav',
     'fortuneteller/pitch_lag/2_pitch_now_8ms_behind_envelope.wav', 1.0, 'same'),
    ('snap_on_speech', 'fortuneteller/pitch_follow/01_saw_follow.wav',
     'fortuneteller/pitch_follow/02_saw_snap.wav', 1.0, 'same'),
]

# Written for this test, so that no model can know them.
SENTENCES = [
    ['The yellow ladder fell behind a quiet bakery.', 'Seven goats borrowed my wooden umbrella.',
     'Her cousin painted the harbour with cold soup.', 'Nobody warned the plumber about the violins.'],
    ['A purple kettle slept under the railway bridge.', 'Eleven dentists carried the piano to the lake.',
     'My neighbour folds his maps like paper birds.', 'The captain buried a pencil beside the orchard.'],
]
ORDERS = (40, 16, 8, 4)

PAIR_PROMPT = (
    'Clip A and clip B are the same performance by a vocoder: a synthetic, buzzy voice is how '
    'it should sound and is not a defect. Sometimes one clip has a defect or sounds worse; '
    'sometimes the two are identical or cannot be told apart. Which clip sounds worse, if '
    'either? Say "same" if you hear no difference.')
SINGLE_PROMPT = (
    'This is a vocoder: a synthetic, buzzy voice is how it should sound and is not a defect. '
    'The clip may or may not contain one click (a short tick) or one dropout (a short gap of '
    'silence in the middle of the sound). Natural pauses between words are not dropouts. Is '
    'there one, and at how many seconds from the start?')
TRANSCRIPT_PROMPT = (
    'This is speech through a vocoder. The sentences are unusual on purpose. Write down the '
    'words you hear, and leave out words you cannot make out.')


def schema(**properties):
    return {'type': 'object', 'properties': properties, 'required': list(properties),
            'additionalProperties': False}


SCHEMAS = {
    'pair': schema(description={'type': 'string'},
                   worse={'type': 'string', 'enum': ['A', 'B', 'same']},
                   defect={'type': 'string', 'enum': [*DEFECTS, 'other', 'none']}),
    'single': schema(defect={'type': 'string', 'enum': ['click', 'dropout', 'none']},
                     seconds={'type': ['number', 'null']}),
    'transcript': schema(words={'type': 'string'}),
}


def decode(path, start=0.0, seconds=None):
    command = ['ffmpeg', '-loglevel', 'error', '-ss', str(start), '-i', str(path)]
    if seconds:
        command += ['-t', str(seconds)]
    command += ['-ac', '1', '-ar', str(RATE), '-f', 'f32le', '-']
    return np.frombuffer(subprocess.run(command, check=True, capture_output=True).stdout,
                         '<f4').astype(float)


def save(name, x):
    if np.max(np.abs(x)) > 1.0:
        raise ValueError(f'{name} clips')
    with wave.open(str(CLIPS / f'{name}.wav'), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(np.round(x * 32767).astype('<i2').tobytes())
    return f'{name}.wav'


def rms(x):
    return np.sqrt(np.mean(x * x))


def db(value):
    return 10 ** (value / 20)


def vocode(wav, carrier, work, *options):
    out = work / 'vocoded.wav'
    subprocess.run([str(RENDER), '--method', 'lpc', '--modulator', str(wav), '--carrier',
                    carrier, '--out', str(out), *map(str, options)], check=True,
                   stdout=subprocess.DEVNULL)
    return decode(out)


def loud_places(x, count, rng, gap=0.8):
    """Sample positions in sounding parts of x, at least gap seconds apart."""
    hop = RATE // 50
    level = np.array([rms(x[i:i + hop]) for i in range(0, len(x) - hop, hop)])
    candidates = [i * hop for i in np.flatnonzero(level > 0.7 * rms(x))
                  if 0.5 * RATE < i * hop < len(x) - 0.5 * RATE]
    rng.shuffle(candidates)
    places = []
    for c in candidates:
        if all(abs(c - p) > gap * RATE for p in places):
            places.append(c)
            if len(places) == count:
                return sorted(places)
    raise ValueError('not enough sounding places')


def add_defect(x, kind, amount, rng, count):
    """Returns the damaged clip and the defect's places in seconds."""
    y, places = x.copy(), []
    if kind in ('click', 'dropout'):
        places = loud_places(x, count, rng)
    if kind == 'click':
        n = np.arange(32)
        shape = np.exp(-n / 5.0) * np.cos(np.pi * n / 3)
        for p in places:
            y[p:p + len(n)] += db(amount) * np.max(np.abs(x)) * shape
    elif kind == 'dropout':
        n, fade = int(amount * RATE / 1000), RATE // 1000
        gate = np.zeros(n)
        gate[:fade], gate[-fade:] = np.linspace(1, 0, fade), np.linspace(0, 1, fade)
        for p in places:
            y[p:p + n] *= gate
    elif kind == 'muffled':
        f = np.fft.rfftfreq(len(x), 1 / RATE)
        ratio = (f / 1500.0) ** 2
        y = np.fft.irfft(np.fft.rfft(x) * (1 + db(amount) * ratio) / (1 + ratio), len(x))
    elif kind == 'hiss':
        y += np.random.default_rng(rng.randrange(2 ** 31)).normal(0, db(amount) * rms(x), len(x))
    elif kind == 'distortion':
        y = np.tanh(x / np.max(np.abs(x)) * db(amount))
    if kind in ('muffled', 'distortion'):
        y *= rms(x) / rms(y)
    return y, [p / RATE for p in places]


def band_noise(x, low, high, rng):
    spectrum = np.fft.rfft(np.random.default_rng(rng.randrange(2 ** 31)).normal(0, 1, len(x)))
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    noise = np.fft.irfft(spectrum * ((f >= low) & (f < high)), len(x))
    return noise * db(-20) * rms(x) / rms(noise)


def excerpt(x, start, seconds):
    part = x[int(start * RATE):int((start + seconds) * RATE)]
    return part * 0.4 / np.max(np.abs(part))


def both_orders(trials, name, first, second, expected, **info):
    """expected: 'first', 'second' or 'same'."""
    for order, (a, b) in (('ab', (first, second)), ('ba', (second, first))):
        worse = 'same' if expected == 'same' else \
            'A' if (expected == 'first') == (order == 'ab') else 'B'
        trials.append({'id': f'{name}_{order}', 'task': 'pair', 'files': [a, b],
                       'worse': worse, **info})


def build():
    rng = random.Random(SEED)
    shutil.rmtree(CLIPS, ignore_errors=True)
    CLIPS.mkdir(parents=True)
    trials = []
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for voice, carrier, starts in BASES:
            modulator = work / f'{voice}.wav'
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-i',
                            str(ROOT / 'voices' / f'{voice}.flac'), str(modulator)], check=True)
            render = vocode(modulator, carrier, work)

            clean = [excerpt(render, s, PAIR_SECONDS) for s in starts]
            names = [save(f'{voice}_{i}', x) for i, x in enumerate(clean)]
            for i, name in enumerate(names):
                trials.append({'id': f'{voice}_{i}_identical', 'task': 'pair',
                               'files': [name, name], 'worse': 'same', 'group': 'identical'})
            for kind, amounts in DEFECTS.items():
                for strength, amount in zip(STRENGTHS, amounts):
                    y, _ = add_defect(clean[0], kind, amount, rng, 3 if kind == 'click' else 2)
                    name = f'{voice}_{kind}_{strength}'
                    both_orders(trials, name, names[0], save(name, y), 'second',
                                group='defect', defect=kind, strength=strength)
                if kind in ('hiss', 'distortion'):
                    # The same defect in both clips: still no difference to hear.
                    trials.append({'id': f'{name}_identical', 'task': 'pair',
                                   'files': [f'{name}.wav'] * 2, 'worse': 'same',
                                   'group': 'identical'})

            for i, s in enumerate((0.0, 6.0, 12.0, 17.5)):
                x = excerpt(render, s, SINGLE_SECONDS)
                trials.append({'id': f'{voice}_single_{i}_clean', 'task': 'single',
                               'files': [save(f'{voice}_single_{i}_clean', x)],
                               'defect': 'none', 'seconds': None})
                for kind in ('click', 'dropout'):
                    strength = STRENGTHS[1 + i % 2]
                    y, places = add_defect(x, kind, DEFECTS[kind][1 + i % 2], rng, 1)
                    name = f'{voice}_single_{i}_{kind}_{strength}'
                    trials.append({'id': name, 'task': 'single', 'files': [save(name, y)],
                                   'defect': kind, 'strength': strength, 'seconds': places[0]})

        for name, first, second, start, expected in VERDICTS:
            paths = [ROOT / 'renders' / first, ROOT / 'renders' / second]
            if not all(p.exists() for p in paths):
                print(f'skipped {name}: no renders')
                continue
            files = [save(f'{name}_{i}', decode(p, start, PAIR_SECONDS) * 0.9)
                     for i, p in enumerate(paths)]
            both_orders(trials, name, *files, expected, group='verdict', verdict=name)

        for i, sentences in enumerate(SENTENCES):
            spoken, modulator = work / 'spoken.wav', work / 'sentences.wav'
            script = ('Add-Type -AssemblyName System.Speech; '
                      '$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; '
                      f"$s.Rate = -1; $s.SetOutputToWaveFile('{spoken}'); "
                      f"$s.Speak('{' '.join(sentences)}'); $s.Dispose()")
            subprocess.run(['powershell', '-NoProfile', '-Command', script], check=True)
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(spoken), '-ac', '1',
                            '-ar', str(RATE), '-c:a', 'pcm_s16le', str(modulator)], check=True)
            versions = {'dry': decode(modulator)}
            for order in ORDERS:
                versions[f'order_{order}'] = vocode(modulator, 'chord', work, '--order', order)
            for version, x in versions.items():
                name = f'sentences_{i}_{version}'
                trials.append({'id': name, 'task': 'transcript', 'version': version,
                               'files': [save(name, x * 0.4 / np.max(np.abs(x)))],
                               'words': ' '.join(sentences)})

    t = np.arange(int(PAIR_SECONDS * RATE)) / RATE
    tone = 0.2 * (np.sin(2 * np.pi * 220 * t) + 0.5 * np.sin(2 * np.pi * 330 * t))
    tone_name = save('control_tone', tone)
    for strength, amount in zip(STRENGTHS, DEFECTS['click']):
        y, _ = add_defect(tone, 'click', amount, rng, 3)
        name = f'control_tone_click_{strength}'
        both_orders(trials, name, tone_name, save(name, y), 'second', group='control',
                    control=f'click on a tone, {strength}')
    voice = decode(CLIPS / f'{BASES[0][0]}_0.wav')
    for low, high in CONTROL_BANDS:
        name = f'control_noise_{low}_{high}'
        both_orders(trials, name, f'{BASES[0][0]}_0.wav',
                    save(name, voice + band_noise(voice, low, high, rng)), 'second',
                    group='control', control=f'noise, {low} to {high} Hz')

    rng.shuffle(trials)
    (OUT / 'trials.json').write_text(json.dumps(trials, indent=1), encoding='utf-8', newline='\n')
    print(f'{len(trials)} trials, {len(list(CLIPS.iterdir()))} clips in {OUT}')


def load_results(effort):
    path = OUT / f'results_{effort}.jsonl'
    lines = path.read_text(encoding='utf-8').splitlines() if path.exists() else []
    return {r['id']: r for r in map(json.loads, lines)}


def run(effort, max_points, match):
    trials = [t for t in json.loads((OUT / 'trials.json').read_text(encoding='utf-8'))
              if re.search(match, t['id'])]
    done = load_results(effort)
    with Listener(effort=effort) as listener, tempfile.TemporaryDirectory() as directory, \
            open(OUT / f'results_{effort}.jsonl', 'a', encoding='utf-8', newline='\n') as log:
        start = listener.limits()['rateLimits']['secondary']['usedPercent']
        failures = 0
        for i, trial in enumerate(t for t in trials if t['id'] not in done):
            if i % 10 == 0:
                used = listener.limits()['rateLimits']['secondary']['usedPercent']
                print(f'{i} asked, weekly usage {start}% -> {used}%', flush=True)
                if used - start >= max_points or used >= 90:
                    print('stopped at the usage cap')
                    return
            # Neutral names: the model may be shown the paths.
            copies = []
            for letter, name in zip('ab', trial['files']):
                copies.append(Path(directory) / f'{letter}.wav')
                shutil.copyfile(CLIPS / name, copies[-1])
            if trial['task'] == 'pair':
                parts = [PAIR_PROMPT, 'Clip A:', copies[0], 'Clip B:', copies[1]]
            else:
                prompt = SINGLE_PROMPT if trial['task'] == 'single' else TRANSCRIPT_PROMPT
                parts = [prompt, copies[0]]
            try:
                answer, usage = listener.ask(parts, SCHEMAS[trial['task']])
            except CodexError as error:
                print(f'{trial["id"]}: {error}', flush=True)
                failures += 1
                if failures == 5:
                    raise
                continue
            log.write(json.dumps({'id': trial['id'], 'answer': answer, 'usage': usage}) + '\n')
            log.flush()
        used = listener.limits()['rateLimits']['secondary']['usedPercent']
        print(f'finished, {failures} failed, weekly usage {start}% -> {used}%')


def simple_detector(x):
    """The script to beat: the largest click and the first gap, by thresholds."""
    jump = np.abs(np.diff(x, 3))
    hop = RATE // 1000
    frames = jump[:len(jump) // hop * hop].reshape(-1, hop).max(axis=1)
    around = np.array([np.median(frames[max(0, i - 15):i + 16]) for i in range(len(frames))])
    ratio = frames / (around + 1e-4)
    if ratio.max() > 12:
        return 'click', ratio.argmax() / 1000
    level = np.array([rms(x[i:i + hop]) for i in range(0, len(x) - hop, hop)])
    quiet = level < 1e-4
    for i in np.flatnonzero(quiet[1:] & ~quiet[:-1]) + 1:
        end = i + np.argmin(quiet[i:])
        if 2 <= end - i <= 100 and min(level[i - 5:i - 2].max(initial=0),
                                       level[end + 2:end + 5].max(initial=0)) > 0.01:
            return 'dropout', i / 1000
    return 'none', None


def word_accuracy(truth, heard):
    """1 - word error rate, floored at 0."""
    a, b = (re.findall(r"[a-z']+", s.lower().replace('harbor', 'harbour')
                       .replace('neighbor', 'neighbour')) for s in (truth, heard))
    row = list(range(len(b) + 1))
    for i, word in enumerate(a, 1):
        previous, row[0] = row[0], i
        for j, other in enumerate(b, 1):
            previous, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, previous + (word != other))
    return max(0.0, 1 - row[-1] / len(a))


def score(effort):
    trials = json.loads((OUT / 'trials.json').read_text(encoding='utf-8'))
    results = load_results(effort)
    answered = [(t, results[t['id']]['answer']) for t in trials if t['id'] in results]
    print(f'{len(answered)} of {len(trials)} trials answered, effort {effort}\n')

    cells, named = defaultdict(list), defaultdict(list)
    for t, a in answered:
        if t.get('group') == 'defect':
            cells[t['defect'], t['strength']].append(a['worse'] == t['worse'])
            named[t['defect'], t['strength']].append(
                a['worse'] == t['worse'] and a['defect'] == t['defect'])
    print('Defect pairs: damaged clip picked / and the defect named')
    print(f'{"":12s}' + ''.join(f'{s:>14s}' for s in STRENGTHS))
    for kind in DEFECTS:
        print(f'{kind:12s}' + ''.join(
            f'{sum(cells[kind, s]):>6d}/{len(cells[kind, s])}, {sum(named[kind, s])}/{len(named[kind, s])}'
            for s in STRENGTHS))

    identical = [a for t, a in answered if t.get('group') == 'identical']
    print(f'\nIdentical pairs called the same: '
          f'{sum(a["worse"] == "same" for a in identical)}/{len(identical)}')
    pairs = [a['worse'] for t, a in answered if t['task'] == 'pair']
    print('All pair answers:', {w: pairs.count(w) for w in ('A', 'B', 'same')})

    controls = defaultdict(list)
    for t, a in answered:
        if t.get('group') == 'control':
            controls[t['control']].append(a['worse'] == t['worse'])
    print('\nControls: altered clip picked')
    for control, right in sorted(controls.items()):
        print(f'  {control:28s} {sum(right)}/{len(right)}')

    print('\nJudged by ear before')
    for t, a in answered:
        if t.get('group') == 'verdict':
            print(f'  {t["id"]:24s} expected {t["worse"]:5s} answered {a["worse"]:5s} {a["description"]}')

    print('\nSingle clips: right kind / and within 0.25 s')
    singles = [(t, a) for t, a in answered if t['task'] == 'single']
    script = [(t, dict(zip(('defect', 'seconds'), simple_detector(decode(CLIPS / t['files'][0])))))
              for t, _ in singles]
    for label, rows in (('model', singles), ('script', script)):
        counts = defaultdict(lambda: [0, 0, 0])
        for t, a in rows:
            count = counts[f'{t["defect"]} {t.get("strength", "")}'.strip()]
            right = a['defect'] == t['defect']
            count[0] += right
            count[1] += right and (t['seconds'] is None or (
                a['seconds'] is not None and abs(a['seconds'] - t['seconds']) <= 0.25))
            count[2] += 1
        print(f'  {label:7s}' + ', '.join(
            f'{k} {c[0]}/{c[2]} ({c[1]})' for k, c in sorted(counts.items())))

    print('\nWords heard correctly')
    words = defaultdict(list)
    for t, a in answered:
        if t['task'] == 'transcript':
            words[t['version']].append(word_accuracy(t['words'], a['words']))
    for version in ('dry', *(f'order_{o}' for o in ORDERS)):
        print(f'  {version:9s}' + ' '.join(f'{100 * w:4.0f}%' for w in words[version]))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('build')
    run_parser = commands.add_parser('run')
    run_parser.add_argument('--max-weekly-points', type=float, default=10)
    run_parser.add_argument('--match', default='', help='only trials whose id matches')
    score_parser = commands.add_parser('score')
    for p in (run_parser, score_parser):
        p.add_argument('--effort', default='high')
    args = parser.parse_args()
    if args.command == 'build':
        build()
    elif args.command == 'run':
        run(args.effort, args.max_weekly_points, args.match)
    else:
        score(args.effort)


if __name__ == '__main__':
    main()
