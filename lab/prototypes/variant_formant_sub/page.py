"""The built page for the formant filter subharmonic prototype: the help text says what the
test controls do, the subharmonic joins the effects shown, and the page opens in the
formant filter zone, Timbre a quarter of the way to the dirty end. Argument: the build's
directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE: a subharmonic joins the effects: a tone an octave (or two) below the note, Level 1\\u2019s or your voice\\u2019s, "
    "following your voice\\u2019s level so that it speaks with each syllable, after the plucks and before the output drive (which fuzzes it on the dirty side). "
    "It grows with Timbre on both sides like the other effects, to the level set under Test at each end (at 1, 3 dB over your voice); "
    "sub octave: one or two below; sub shape: a sine, or a square (an octave pedal\\u2019s divide-down). As the firmware otherwise: "
)
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.25]"""),
    ("""['formant_output_drive', 'output drive']];""", """['formant_output_drive', 'output drive'], ['formant_subharmonic', 'subharmonic']];"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
