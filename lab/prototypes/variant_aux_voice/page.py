"""The built page for the aux output prototype: the Test section's help.
Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE of a new aux output: your voice, high-passed, so that mixed under the main output it brings back the real consonants. "
    "The page plays the main output with the aux output mixed in, as you would on a mixer. "
    "Aux level: 0 is off, then −12 dB to +24 dB (0.667 is +12 dB). "
    "Listen: both, the aux output alone, or the main output alone. "
    "Cutoff: only what is above it passes; 2.5 kHz keeps more of t, k and p, 6 kHz only the hiss of s and sh. "
    "Gate: gated passes the voice only while it is unvoiced (by its zero-crossing rate, as the vocoder’s own sibilance), plain passes it always (then the vowels’ upper harmonics too: a thin, breathy voice). "
    "Delay: 32 ms lines the aux output up with the main output, which trails your voice by 30 to 36 ms. "
    "The aux output is the same in every zone, and follows Level 2, as the voice into the module does."
)
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {help_text}</p>"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
