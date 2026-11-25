"""The built page for the formant Timbre prototype 2: the help text says what the test
control does, and the page opens in the formant filter zone at noon. Argument: the build's
directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE: choose the Timbre layout under Test. now: as the firmware. "
    "stepped, smear, drive, plucks: the talking filter at noon; clockwise (the same for all four) F1 snaps to the note\\u2019s harmonics over the first third, F2 over the second (reaching the module\\u2019s 12:30 sound), then over the last third both jump between neighbouring harmonics, modem-like, faster toward the end. "
    "Counterclockwise: stepped: the formants sampled and held, 8 to 200 ms, then on a coarse pitch grid; "
    "smear: the formants slowed, 20 ms to 4 s; "
    "drive: F1 resonant and saturating (a talking acid filter); "
    "plucks: a decaying tone at the harmonics nearest the formants at each syllable, longer and louder toward the end. "
    "sinewave speech, the whole knob: to about 10:00 the filter crossfades to two sine waves at F1 and F2; to 2:00 they are pulled onto the major pentatonic scale of the note; then each new note restarts a decaying envelope. "
    "The Algorithm position in the zone shifts the formants down (good for the sines). "
    "The strip below shows the firmware\\u2019s sections. As the firmware: "
)
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.5]"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
