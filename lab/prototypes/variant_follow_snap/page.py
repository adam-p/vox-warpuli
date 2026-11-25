"""The built page for the follow snapping prototype: the Test section's help, and the pitch
following the voice from the start. Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of snapped pitch following. With the pitch following your voice (double-tap the button, or pitch: your voice), each note is rounded to a semitone before the carrier plays it, so both outputs hear it; listen to the aux output (under the button) to hear the carrier alone. "
    "Snap: your tuning rounds to semitones shifted by how sharp or flat you sing, learned from your steady notes over about 8 s (it starts from A440 and keeps adjusting; shown below the controls); A440 rounds to standard semitones; off is the firmware as it is. "
    "Aux gate: on fades the aux output out once your voice has been unvoiced for two hops (16 ms) and back in when it is voiced again; off leaves the carrier droning between notes. "
    "Hold margin: how far past the halfway point to the next semitone your pitch must go, for 24 ms, before the note changes; 0 is 0, 1 is half a semitone (default 0.2: a tenth of a semitone). Smaller follows quick notes better but flickers more on wobbly ones. "
    "vocadito_set is the singing to try it on."
)
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {help_text}</p>"""),
    ("""    <div id="test-controls"></div>
""", """    <div id="test-controls"></div>
    <p class="help" id="snap-readout">–</p>
"""),
    ("""    d = m.diagnostics;
""", """    d = m.diagnostics;
    if (d.snap_tuning_cents !== undefined) {
      $('snap-readout').textContent = `your tuning: ${signed(d.snap_tuning_cents, 0)}¢ from A440 · note: ${noteName(d.snap_note)} · aux gate: ${Math.round(100 * d.aux_gain)}%`;
    }
"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
