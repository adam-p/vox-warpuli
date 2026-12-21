"""The built page for the vowel snap prototype: the formant filter's help text says what the
test controls do, and the page opens in the formant filter zone's centre with Timbre at noon
(the talking filter, no effects). Arguments: the build's directory, and --wav to convert the
built-in voices to WAV (lossless, as the FLAC holds them) for a claude.ai artifact, which
does not serve .flac files."""
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1])
wav = '--wav' in sys.argv[2:]
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE: vowel snap. The F1 and F2 found in your voice are pulled toward the nearest of ten vowels "
    "(Peterson & Barney\\u2019s 1952 adult-male averages: heed, hid, head, had, hod, hawed, hood, who\\u2019d, hud, heard) "
    "before the formant shift moves them, for clearer, cartoonish diction. Under Test: snap amount, 0 for the formants as measured "
    "to 1 for the vowel\\u2019s; snap glide, from an instant jump between vowels (0) to 80 ms (1). "
    "The diagnostics show the vowel chosen (snap_vowel, 0 to 9 in that order) and the formants as measured. As the firmware otherwise: "
)
pairs = [
    ("""'formant filter': 'In place of the whole envelope,""",
     """'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""'knobs', [0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0])""",
     """'knobs', [0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.5])"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
# A whole document, as a claude.ai artifact now wants: the page is written as a fragment that
# relies on the artifact host's base styles ([hidden] above all: the start overlay's own
# display beats the browser's), which the host adds only to a fragment. So it is wrapped as
# tools/build_site.py wraps the site's pages, with those styles, without the site's bar, and
# with the artifact's search description after the title.
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from build_site import BASE_STYLE, HEAD_ELEMENT  # noqa: E402

search = ('A browser simulator of a Eurorack vocoder module\u2019s firmware, with a vowel snap prototype in its formant filter: '
          'built-in voice clips play through it, with the module\u2019s knobs, sliders for the snap amount and glide, and live pitch, '
          'formant and spectrum displays. Dark instrument-panel styling. Also called a talking filter or vocoder simulator.')
head = []
while m := HEAD_ELEMENT.match(s):
    head.append(m.group(1))
    s = s[m.end():]
assert head[0].startswith('<title>'), head[0][:40]
s = ('<!DOCTYPE html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n' + head[0] + '\n'
     f'<meta name="claude:search" content="{search}">\n'
     '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n'
     '<link rel="icon" href="data:,">\n'
     f'<style>{BASE_STYLE}</style>\n' + '\n'.join(head[1:]) + '\n</head>\n<body>\n'
     + s.strip('\n') + '\n</body>\n</html>\n')
if wav:
    for flac in sorted((root / 'voices').glob('*.flac')):
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(flac), '-c:a', 'pcm_s16le',
                        str(flac.with_suffix('.wav'))], check=True)
        flac.unlink()
    assert s.count('.flac`') == 1 and s.count('.flac"') == 6, (s.count('.flac`'), s.count('.flac"'))
    s = s.replace('.flac`', '.wav`').replace('.flac"', '.wav"')
path.write_bytes(s.encode('utf-8'))
print('page ok')
