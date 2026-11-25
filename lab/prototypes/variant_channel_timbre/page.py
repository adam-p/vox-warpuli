"""The built page for the channel vocoder Timbre prototype: help text, the Timbre strip's
sections and the release readout for the new layout; opens in the channel vocoder zone at noon.
Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of a new Timbre. Within 0.04 of noon: the plain channel vocoder at the noon release. Clockwise: the release lengthens to the freeze at the end, while contrast and partial freeze rise. "
    "Counterclockwise: the release stays short, while the stutter, compression, stepped levels and level quantize rise. Each effect rises to its slider’s amount at the end of the knob: slowly at first (with the square of the turn) for the clockwise effects and the stutter; the other counterclockwise effects follow the CCW curve slider (0 rises fastest at first, 0.5 is even, 1 is as slow as the rest). "
    "Contrast: only the loudest bands stay open, so speech thins into a few singing tones. Partial freeze: random bands hold their level for 0.3 to 2 s. "
    "Stutter: recent band levels repeat in slices (200 ms at small amounts to 20 ms), while the carrier keeps playing; stutter reversed is the chance a repeat runs backwards. Compression: the band levels flatten, so the carrier pours through. "
    "Stepped levels: all the bands held for up to 160 ms at a time. Level quantize: each band’s level rounded to steps of up to 18 dB. Shuffle (on either side): each band takes another band’s level, mirrored or scattered. "
    "As the firmware otherwise, where Timbre is the release: "
)
pairs = [
    ("""    'channel vocoder': 'Stock Warps""", """    'channel vocoder': '""" + help_text + """Stock Warps"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 1.5 * kZoneWidth, 0.5]"""),
    ("""      segments = [{name: 'release', start: 0, end: 0.929}, {name: 'freeze', start: 0.929, end: 1}];
      ticks = [{value: 0.02, label: 'fast'}, {value: 0.5, label: '½'}];
""", """      segments = [{name: 'dirty', start: 0, end: 0.46}, {name: '', start: 0.46, end: 0.54}, {name: 'singing, release', start: 0.54, end: 0.96}, {name: 'freeze', start: 0.96, end: 1}];
"""),
    ("""else if (name === 'channel vocoder') current = (d.variation * (2 - d.variation) > 0.995) === (i === 1);""",
     """else if (name === 'channel vocoder') current = i === (d.variation < 0.46 ? 0 : d.variation < 0.54 ? 1 : d.variation < 0.96 ? 2 : 3);"""),
    ("""      const r = d.variation * (2 - d.variation);
      const seconds""", """      const cw = Math.max(0, (d.variation - 0.54) / 0.46);
      const noon = Number(testSettings.length ? testSettings[0].value : 0.25);
      const r = noon + (1 - noon) * cw * (2 - cw);
      const seconds"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
