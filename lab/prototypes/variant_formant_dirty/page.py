"""The built page for the formant filter dirty-end prototype: the help text says what the test
controls do, and the page opens in the formant filter zone at the dirty end. Argument: the
build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE: the sliders under Test set the dirty end\\u2019s amounts of stepped, coarse grid, bit errors, overtones, harmonic jumps, resonator drive, sine mix and plucks "
    "(reached at 0.05, about 7:56; they start at the firmware\\u2019s), to take some of the pretty out of dirty. "
    "Sub: as now, the subharmonic follows your voice\\u2019s level, consonants included (under an s it is only about 9 dB quieter than under a vowel); "
    "voiced only fades it out over about 10 ms while the sound is a consonant or noise. As the firmware otherwise: "
)
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.0475]"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
