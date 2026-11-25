"""The built page for the formant Timbre prototype: the help text says what the test
control does, and the page opens in the formant filter zone. Argument: the build's
directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': 'PROTOTYPE: choose the Timbre layout under Test. now: as the firmware (talking filter to 0.1, the overtone rising to full by 0.9). squeeze: the whole knob from the talking filter to the sound at about 12:30 on the module (Timbre 0.55), and no further. mirror: the talking filter at noon; clockwise F2\\u2019s overtones up to that same point; counterclockwise the same on F1, the lower formant. The strip below shows the firmware\\u2019s sections. As the firmware: In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0.5]"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
