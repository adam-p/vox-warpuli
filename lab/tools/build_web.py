"""Builds the browser simulator of the fork's firmware into build/web/.

  uv run tools/build_web.py
  uv run tools/build_web.py --variant DIR --out DIR --title TITLE

1. Compiles web/warps_web.cc (which includes the fork's modulator.cc) with
   the fork's CvScaler, Ui and Settings (and stmlib) to build/web/warps.wasm
   with Emscripten (emcc on PATH, or the scoop install), against the fake
   drivers in web/shim.
2. Copies web/worklet.js, and web/index.html with the fork's commit and the
   site's shared fonts and colours (site/head.html) filled in, and each supporting file's content hash for its URL's query (so that
   no cache serves an old copy after a rebuild).
3. Copies each voice in VOICES, voices/<name>.flac, beside the page: the
   page's built-in voices, the first loaded at the start (see
   voices/README.md).

A variant (a prototype) is a directory of files that replace the fork's,
first on the include path (warps/dsp/modulator.cc and others, and an
optional web_variant.h: see web/warps_web.cc); its page is labelled with the
variant directory's name, and titled TITLE.

build/web/ is the page and its supporting files: publish index.html with
worklet.js, warps.wasm and voices/ beside it. web/render.mjs renders a WAV
through the built worklet in Node.
"""
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EURORACK = ROOT.parent  # The repository: the fork.
WEB = ROOT / 'web'
OUT = ROOT / 'build' / 'web'
# The built-in voices: Adam's speech; one pitch held; pitch all over; Happy
# Birthday sung along with a guide; low-voiced speech; and solo singing from
# the vocadito dataset (see voices/README.md).
VOICES = ['fortuneteller', 'flat', 'dynamic', 'happy_birthday', 'tobe', 'vocadito_set']
SCOOP_EMCC = Path.home() / 'scoop' / 'apps' / 'emscripten' / 'current' / 'upstream' / 'emscripten' / 'emcc.exe'

SOURCES = [
    WEB / 'warps_web.cc',
    EURORACK / 'warps' / 'cv_scaler.cc',
    EURORACK / 'warps' / 'ui.cc',
    EURORACK / 'warps' / 'settings.cc',
    EURORACK / 'warps' / 'dsp' / 'oscillator.cc',
    EURORACK / 'warps' / 'parasites' / 'parasites_resources.cc',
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


def replacement(source, variant):
    """The variant's copy of a compiled fork source, if it has one."""
    if variant and source.is_relative_to(EURORACK):
        candidate = variant / source.relative_to(EURORACK)
        if candidate.exists():
            return candidate
    return source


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
    sources = [replacement(source, args.variant) for source in SOURCES]
    subprocess.run(
        [emcc(), '-O2', '-std=c++14', '-DTEST', '-fno-exceptions', '-fno-rtti',
         *variant, f'-I{WEB / "shim"}', f'-I{EURORACK}', *map(str, sources),
         '-sSTANDALONE_WASM', '--no-entry', '-sINITIAL_MEMORY=2MB', '-sSTACK_SIZE=256KB',
         '-o', str(out / 'warps.wasm')],
        check=True)

    commit = subprocess.run(['git', '-C', str(EURORACK), 'rev-parse', '--short', 'HEAD'],
                            check=True, capture_output=True, text=True).stdout.strip()
    # docs/ is the site's build (tools/build_site.py), this among it.
    dirty = subprocess.run(['git', '-C', str(EURORACK), 'status', '--porcelain', '--untracked-files=no',
                            '--', '.', ':(exclude)docs'],
                           check=True, capture_output=True, text=True).stdout.strip()
    if dirty:
        commit += '+changes'
    if args.variant:
        commit += f' + {args.variant.resolve().name}'
    page = (WEB / 'index.html').read_text(encoding='utf-8').replace('{{FORK_COMMIT}}', commit)
    page = page.replace('{{SITE_HEAD}}', (ROOT / 'site' / 'head.html').read_text(encoding='utf-8').rstrip('\n'))
    shutil.copyfile(WEB / 'worklet.js', out / 'worklet.js')
    (out / 'voices').mkdir(exist_ok=True)
    for name in VOICES:
        shutil.copyfile(ROOT / 'voices' / f'{name}.flac', out / 'voices' / f'{name}.flac')
    files = ['worklet.js', 'warps.wasm', *(f'voices/{name}.flac' for name in VOICES)]
    versions = {f: hashlib.sha1((out / f).read_bytes()).hexdigest()[:10] for f in files}
    page = page.replace('{{VOICES}}', json.dumps(VOICES)).replace('{{VERSIONS}}', json.dumps(versions))
    if args.title:
        page = page.replace('<title>vox-warpuli simulator</title>', f'<title>{args.title}</title>', 1)
    (out / 'index.html').write_bytes(page.encode('utf-8'))
    print(f'built {out} for fork {commit}')


if __name__ == '__main__':
    main()
