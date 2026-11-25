"""The built page for the input 1 prototype: the Test section's help, input 1's level shown, and
drums in input 1 at first. Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of what input 1 does while an internal carrier (saw, swarm, noise) plays. Pick what is patched into input 1 above (input 1, under Level 1 CV): drums, a sine, a saw, at a level and pitch. "
    "Input 1: as now is the firmware (the saw's mild FM, the noise replaced by input 1, the swarm untouched). "
    "Comb: input 1 strikes a tuned comb filter at the carrier's note (Level 1, or your voice's pitch when following), so drums or any sound become a pitched carrier; the carrier is whitened whatever its shape. Comb with: replacing the carrier (only input 1 sounds, through the comb), added to the carrier, or ducking the carrier (the comb takes over as input 1 gets louder, as the noise is replaced now). Comb decay: how long it rings, 0.05 s to 2 s (0.5: 0.32 s). Comb brightness: how much of the ringing's top end survives each pass. "
    "FM: every saw (the saw, the swarm's and the chords zone's) frequency-modulated by input 1, through zero (the saw can run backwards); FM depth is 8 times the slider times the firmware's depth (0.125 is today's depth, 0.5 four times it). The noise is left alone in FM."
)
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {help_text}</p>"""),
    ("""    <div id="test-controls"></div>
""", """    <div id="test-controls"></div>
    <p class="help" id="input-1-readout">–</p>
"""),
    ("""    d = m.diagnostics;
""", """    d = m.diagnostics;
    if (d.input_1_rms_db !== undefined) {
      $('input-1-readout').textContent = `input 1: ${d.input_1_rms_db.toFixed(1)} dBFS RMS`;
    }
"""),
    ("""store.get('input1Source', 'off')""", """store.get('input1Source', 'drums')"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
