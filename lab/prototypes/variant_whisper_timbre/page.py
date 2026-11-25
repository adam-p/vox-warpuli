"""The built page for the whisper Timbre prototype: help text and the Timbre strip's sections;
opens in the whisper zone at noon. Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of a new Timbre. Within 0.04 of noon: the plain whisper. Clockwise: the comb filter’s whole range, which used to take the whole knob. "
    "Counterclockwise: three effects, each rising to its slider’s amount at the end of the knob, along the CCW curve (0 rises fastest at first, 0.5 is even, 1 slowest). "
    "Crowd: up to four more whisperers join one after another, each your voice from 170 to 590 ms ago (times crowd spread: half to twice that) on noise of its own. "
    "Fry: the noise comes in bursts at the pitch, sparser and lower towards 1 (down to three octaves under it, some bursts skipped): whisper, then vocal fry, then crackle. "
    "Smear: the voice’s envelope follows your voice slowly, 20 ms at small amounts to 2 s: words drift and blur into each other. "
    "As the firmware otherwise, where Timbre is the comb: "
)
pairs = [
    ("""    whisper: 'Noise replaces""", """    whisper: '""" + help_text + """Noise replaces"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 5.5 * kZoneWidth, 0.5]"""),
    ("""    } else {
      segments = [{name, start: 0, end: 1}];""", """    } else if (name === 'whisper') {
      segments = [{name: 'crowd, fry, smear', start: 0, end: 0.46}, {name: '', start: 0.46, end: 0.54}, {name: 'comb', start: 0.54, end: 1}];
    } else {
      segments = [{name, start: 0, end: 1}];"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
