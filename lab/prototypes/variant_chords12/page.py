"""The built page for the twelve chords prototype: the chords zone's help text, chord list and
Timbre strip follow the prototype's twelve chords, and the page opens in the chords zone's
centre on major; then a whole document for a claude.ai artifact (see
prototypes/tools/artifact_page.py). Arguments: the build's directory, and --wav to convert
the built-in voices to WAV, as the artifact server does not serve .flac files."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from artifact_page import as_artifact  # noqa: E402

root = Path(sys.argv[1])
wav = '--wav' in sys.argv[2:]
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')

# Chords::GetChord's in the prototype: the name, the upper notes close, then open.
chords = [
    ('unison', '[]', '[]', 'unison'),
    ('fifth', '[1.5]', '[3]', '5th'),
    ('fifth and octave', '[1.5, 2]', '[2, 3]', '5th+8ve'),
    ('sus2', '[9 / 8, 1.5]', '[1.5, 9 / 4]', 'sus2'),
    ('sus4', '[4 / 3, 1.5]', '[1.5, 8 / 3]', 'sus4'),
    ('major', '[1.25, 1.5]', '[1.5, 2.5]', 'maj'),
    ('major 6', '[1.25, 5 / 3]', '[5 / 3, 2.5]', 'maj6'),
    ('major 7', '[1.25, 15 / 8]', '[15 / 8, 2.5]', 'maj7'),
    ('dominant 7', '[1.25, 7 / 4]', '[7 / 4, 2.5]', 'dom7'),
    ('minor', '[1.2, 1.5]', '[1.5, 2.4]', 'min'),
    ('minor 7', '[1.2, 9 / 5]', '[9 / 5, 2.4]', 'min7'),
    ('diminished', '[1.2, 7 / 5]', '[7 / 5, 2.4]', 'dim'),
]
table = ', '.join(f"['{name}', {close}, {open_}]" for name, close, open_, _ in chords)
labels = ', '.join(f"'{label}'" for *_, label in chords)
last = len(chords) - 1
help_text = (
    'PROTOTYPE: Timbre picks one of twelve chords, one a step, the first and last at the knob\\u2019s ends '
    '(with the knob fully counter-clockwise, chord n at about n \\u00d7 0.45 V of Timbre CV, if the jack reads \\u00b15 V): '
    'unison, fifth, fifth and octave, sus2, sus4, major, major 6, major 7, dominant 7, minor, minor 7, diminished '
    '(the sixth and the sevenths without their fifth). Under Test: the voicing for every chord (close, or open: the upper '
    'notes over two octaves), and the sub-octave\\u2019s level (1 is the firmware\\u2019s at the end of a step).'
)
pairs = [
    ("""  const kChords = [['unison', [], []], ['fifth', [1.5], [3]], ['fifth and octave', [1.5, 2], [2, 3]],
                   ['major', [1.25, 1.5], [1.5, 2.5]], ['minor', [1.2, 1.5], [1.5, 2.4]],
                   ['sus4', [4 / 3, 1.5], [1.5, 8 / 3]]];""",
     f"""  const kChords = [{table}];"""),
    ("Timbre picks the chord in six steps: unison, fifth, fifth and octave, major, minor, sus4. Within each step, the voicing: "
     "close in its first third, then open (the upper notes over two octaves), and from 60% an octave below the root fades in, "
     "full at the step\u2019s end.",
     help_text),
    ("""      segments = ['unison', 'fifth', '5th + 8ve', 'major', 'minor', 'sus4'].map((label, i) => ({name: label, start: i / 6, end: (i + 1) / 6}));""",
     f"""      segments = [{labels}].map((label, i) => ({{name: label, start: Math.max(0, (i - 0.5) / {last}), end: Math.min(1, (i + 0.5) / {last})}}));"""),
    ("""'knobs', [0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0])""",
     f"""'knobs', [0.5, 0.1875, kFreezeRelease + 3.5 * kZoneWidth, 5 / {last}])"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
search = ('A browser simulator of a Eurorack vocoder module\u2019s firmware, with a prototype of twelve chords in its chords zone: '
          'built-in voice clips play through it, with the module\u2019s knobs, a voicing switch and a sub-octave slider, and live '
          'pitch, chord and spectrum displays. Dark instrument-panel styling. Also called a vocoder chord simulator.')
path.write_bytes(as_artifact(root, s, search, wav).encode('utf-8'))
print('page ok')
