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
# For publishing as a claude.ai artifact: a doctype, and the artifact's search description.
search = ('A browser simulator of a Eurorack vocoder module\u2019s firmware, with a vowel snap prototype in its formant filter: '
          'built-in voice clips play through it, with the module\u2019s knobs, sliders for the snap amount and glide, and live pitch, '
          'formant and spectrum displays. Dark instrument-panel styling. Also called a talking filter or vocoder simulator.')
assert s.startswith('<title>'), s[:40]
title_end = s.index('</title>') + len('</title>')
s = '<!DOCTYPE html>\n' + s[:title_end] + f'\n<meta name="claude:search" content="{search}">' + s[title_end:]
if wav:
    for flac in sorted((root / 'voices').glob('*.flac')):
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(flac), '-c:a', 'pcm_s16le',
                        str(flac.with_suffix('.wav'))], check=True)
        flac.unlink()
    assert s.count('.flac`') == 1 and s.count('.flac"') == 6, (s.count('.flac`'), s.count('.flac"'))
    s = s.replace('.flac`', '.wav`').replace('.flac"', '.wav"')
path.write_bytes(s.encode('utf-8'))
print('page ok')
