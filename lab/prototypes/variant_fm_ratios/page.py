"""The built page for the FM ratios and movement prototype: the eleven ratios in the FM ratio row,
the button's help, and the Test section's help. Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of more FM ratios and the FM carrier's movement. Pick the FM carrier (carrier: FM, above). "
    "FM ratio (above, or hold the button and turn Timbre) now has eleven steps: ×0.71 (inharmonic, low, gong-like), ×2.76 (inharmonic, a classic bell), ×3.5 (the bell on the octave-below's series, as ×1.5 is), ×4 and ×5 (on the note's harmonics, brighter and glassier) join the six. "
    "Depth: how hard the modulator pushes (0.6 is the firmware's). Feedback: the modulator from a sine towards a saw (0.5 is the firmware's). "
    "Movement: how much of the depth the sweep takes away at its bottom (0.4 is the firmware's: from 0.6 down to 0.36 and back). "
    "Movement period: the sweep's length, 1 s at 0 to 16 s at 1 (0.5 is 4 s, the firmware's)."
)
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {help_text}</p>"""),
    ("""  const kFmRatios = ['×0.5', '×1', '×1.41', '×1.5', '×2', '×3'];""",
     """  const kFmRatios = ['×0.5', '×0.71', '×1', '×1.41', '×1.5', '×2', '×2.76', '×3', '×3.5', '×4', '×5'];"""),
    ("""Hold and turn Timbre: the FM carrier's ratio (×0.5 to ×3, six steps);""",
     """Hold and turn Timbre: the FM carrier's ratio (×0.5 to ×5, eleven steps here);"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
