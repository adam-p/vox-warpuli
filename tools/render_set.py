"""Renders one recording through the standard set of vocoder variants.

  uv run tools/render_set.py <recording> [--name NAME] [--excerpt SECONDS]

Writes renders/<name>/: the converted inputs, one WAV per variant, a 48 kHz
tour of excerpts with 1 s gaps, and a table of measurements.
"""
import argparse
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import eval_vocoder  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
RENDER = ROOT / 'build' / ('render.exe' if sys.platform == 'win32' else 'render')
SAMPLE_RATES = {'filterbank': 96000, 'lpc': 32000}

# (name, method, render options). LPC defaults: tone 0.25 at 1 kHz, order 40.
VARIANTS = [
    ('01_filterbank_chord', 'filterbank', ['--carrier', 'chord']),
    ('02_filterbank_saw', 'filterbank', ['--carrier', 'saw']),
    ('03_lpc_chord_raw', 'lpc', ['--carrier', 'chord', '--tone', '1']),
    ('04_lpc_chord_tone', 'lpc', ['--carrier', 'chord']),
    ('05_lpc_chord_tone_dispersion', 'lpc', ['--carrier', 'chord', '--dispersion', '1']),
    ('06_lpc_saw_tone', 'lpc', ['--carrier', 'saw']),
    ('07_lpc_chord_tone_replay_half', 'lpc', ['--carrier', 'chord', '--replay-speed', '0.5']),
]


def run(command):
    subprocess.run([str(c) for c in command], check=True)


def ffmpeg(*args):
    run(['ffmpeg', '-loglevel', 'error', '-y', *args])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('recording', type=Path)
    parser.add_argument('--name', help='defaults to the recording file name')
    parser.add_argument('--excerpt', type=float, default=12.0,
                        help='seconds of each variant in the tour')
    args = parser.parse_args()
    name = args.name or args.recording.stem
    out_dir = ROOT / 'renders' / name
    inputs = out_dir / 'inputs'
    inputs.mkdir(parents=True, exist_ok=True)

    modulators = {}
    for method, rate in SAMPLE_RATES.items():
        modulators[method] = inputs / f'modulator_{rate // 1000}k.wav'
        ffmpeg('-i', args.recording, '-ac', '1', '-ar', rate, '-c:a', 'pcm_s16le',
               modulators[method])
    dry = out_dir / '00_dry.wav'
    ffmpeg('-i', modulators['lpc'], '-c:a', 'copy', dry)

    renders = [dry]
    for variant, method, options in VARIANTS:
        path = out_dir / f'{variant}.wav'
        run([RENDER, '--method', method, '--modulator', modulators[method],
             '--out', path, *options])
        renders.append(path)

    tour = out_dir / f'{name}_tour_48k.wav'
    inputs_args, chains = [], []
    for i, path in enumerate(renders):
        inputs_args += ['-i', path]
        chains.append(f'[{i}]atrim=0:{args.excerpt},aresample=48000,apad=pad_dur=1[a{i}]')
    labels = ''.join(f'[a{i}]' for i in range(len(renders)))
    ffmpeg(*inputs_args, '-filter_complex',
           ';'.join(chains) + f';{labels}concat=n={len(renders)}:v=0:a=1',
           '-c:a', 'pcm_s16le', tour)

    lines = [f'{"variant":42s} {"envelope r":>10s} {"silent":>8s}']
    for path in renders:
        r = eval_vocoder.score_against(str(dry), str(path))
        silent = 100 * eval_vocoder.silent_fraction(str(path))
        lines.append(f'{path.stem:42s} {r:10.3f} {silent:7.1f}%')
    table = '\n'.join(lines)
    (out_dir / 'measurements.txt').write_text(table + '\n', encoding='utf-8')
    print(table)
    print(f'\ntour: {tour}')


if __name__ == '__main__':
    main()
