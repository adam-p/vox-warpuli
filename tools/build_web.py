"""Builds the browser simulator of the fork's firmware into build/web/.

  uv run tools/build_web.py
  uv run tools/build_web.py --variant DIR --out DIR --title TITLE

1. Compiles web/warps_web.cc (which includes the fork's modulator.cc) with
   the fork's CvScaler, Ui and Settings (and stmlib) to build/web/warps.wasm
   with Emscripten (emcc on PATH, or the scoop install), against the fake
   drivers in web/shim.
2. Copies web/worklet.js, and web/index.html with the fork's commit filled
   in.
3. Copies renders/fortuneteller/inputs/modulator_32k.wav as voice.wav, the
   page's built-in voice (tools/render_set.py writes it).

A variant (a prototype) is a directory of files that replace the fork's,
first on the include path (warps/dsp/modulator.cc and others, and an
optional web_variant.h: see web/warps_web.cc); its page is labelled with the
variant directory's name, and titled TITLE.

build/web/ is the page and its supporting files: publish index.html with
worklet.js, warps.wasm and voice.wav beside it. web/render.mjs renders a WAV
through the built worklet in Node.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EURORACK = ROOT.parent / 'eurorack'  # The fork.
WEB = ROOT / 'web'
OUT = ROOT / 'build' / 'web'
VOICE = ROOT / 'renders' / 'fortuneteller' / 'inputs' / 'modulator_32k.wav'
SCOOP_EMCC = Path.home() / 'scoop' / 'apps' / 'emscripten' / 'current' / 'upstream' / 'emscripten' / 'emcc.exe'

SOURCES = [
    WEB / 'warps_web.cc',
    EURORACK / 'warps' / 'cv_scaler.cc',
    EURORACK / 'warps' / 'ui.cc',
    EURORACK / 'warps' / 'settings.cc',
    EURORACK / 'warps' / 'dsp' / 'oscillator.cc',
    EURORACK / 'stmlib' / 'dsp' / 'units.cc',
    EURORACK / 'stmlib' / 'utils' / 'random.cc',
    EURORACK / 'stmlib' / 'system' / 'system_clock.cc',
]


def emcc():
    found = shutil.which('emcc')
    if found:
        return found
    if SCOOP_EMCC.exists():
        return str(SCOOP_EMCC)
    sys.exit('emcc not found: install Emscripten (scoop install emscripten; emsdk install latest)')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--variant', type=Path, help="a prototype's variant directory")
    parser.add_argument('--out', type=Path, default=OUT)
    parser.add_argument('--title', help="the page's title (for a variant)")
    args = parser.parse_args()
    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    # -I order: the variant, then the fake drivers in web/shim, before the
    # fork's real files.
    variant = [f'-I{args.variant}'] if args.variant else []
    subprocess.run(
        [emcc(), '-O2', '-std=c++14', '-DTEST', '-fno-exceptions', '-fno-rtti',
         *variant, f'-I{WEB / "shim"}', f'-I{EURORACK}', *map(str, SOURCES),
         '-sSTANDALONE_WASM', '--no-entry', '-sINITIAL_MEMORY=2MB', '-sSTACK_SIZE=256KB',
         '-o', str(out / 'warps.wasm')],
        check=True)

    commit = subprocess.run(['git', '-C', str(EURORACK), 'rev-parse', '--short', 'HEAD'],
                            check=True, capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(['git', '-C', str(EURORACK), 'status', '--porcelain', '--untracked-files=no'],
                           check=True, capture_output=True, text=True).stdout.strip()
    if dirty:
        commit += '+changes'
    if args.variant:
        commit += f' + {args.variant.resolve().name}'
    page = (WEB / 'index.html').read_text(encoding='utf-8').replace('{{FORK_COMMIT}}', commit)
    if args.title:
        page = page.replace('<title>Warps LPC Simulator</title>', f'<title>{args.title}</title>', 1)
    (out / 'index.html').write_bytes(page.encode('utf-8'))
    shutil.copyfile(WEB / 'worklet.js', out / 'worklet.js')
    shutil.copyfile(VOICE, out / 'voice.wav')
    print(f'built {out} for fork {commit}')


if __name__ == '__main__':
    main()
