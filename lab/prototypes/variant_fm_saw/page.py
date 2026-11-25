"""The built page for the FM carrier prototype: the Test section's help and the FM index shown.
Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of an FM carrier, to find fixed values for it: with the saw carrier and saw carrier on FM, the saw becomes a two-operator FM voice (a sine carrier, phase-modulated by a sine at a fixed ratio of the note), so it stays in tune with itself whatever the note does: a sequence (the sequencer below the keyboard) or the pitch following your voice. Saw switches back to the firmware's saw to compare. "
    "Ratio: the modulator's frequency over the note's; x1, x2, x3 keep every partial on the note's harmonics (x2 and x3 thin some out), x0.5 adds the octave below, x1.5 the fifth below's series, x1.41 is inharmonic (bell-like) but the same at every note. "
    "Depth: how hard the modulator pushes (0 is a plain sine; 0.3 is 2.4 radians). Feedback: the modulator modulating itself, from a sine towards a saw: rougher, buzzier. Movement: the depth swept down by this much and back every 4 s, for some life. "
    "The swarm and the chords zone are unchanged."
)
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {help_text}</p>"""),
    ("""    <div id="test-controls"></div>
""", """    <div id="test-controls"></div>
    <p class="help" id="fm-readout">–</p>
"""),
    ("""    d = m.diagnostics;
""", """    d = m.diagnostics;
    if (d.fm_index !== undefined) {
      $('fm-readout').textContent = `FM index now: ${d.fm_index.toFixed(2)} radians`;
    }
"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
