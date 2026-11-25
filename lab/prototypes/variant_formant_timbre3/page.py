"""The built page for the formant Timbre prototype 3: the help text says what the test
controls do, the page opens in the formant filter zone, and the Test section gets the two
stage orders as rows of chips to drag, sent as test controls 11 and 12 (each stage's id a
base-8 digit, the first stage the lowest; see formant_prototype.h) and included in Copy
settings. Argument: the build's directory."""
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
help_text = (
    "PROTOTYPE: Timbre does nothing here; the sliders under Test are the ingredients of a decayed transmission, all at 0 the talking filter, and the chips under them the order of each group of stages (drag to reorder). Find combinations you like and use Copy settings. "
    "The formant stages move F1 and F2 before the sound is made: "
    "smear: slowed, 20 ms to 4 s. "
    "stepped: sampled and held, 30 to 300 ms. "
    "coarse grid: on a grid of 8 to 1 steps an octave. "
    "bit errors: F1 or F2 jumps to a random frequency for a moment, more often to the right. "
    "overtones: F1 snaps to the note\\u2019s harmonics over the first half, F2 over the second (the module\\u2019s 12:30 sound at the end). "
    "harmonic jumps: each formant jumps up a harmonic on random bits, faster to the right (modem-like). "
    "dropout repeats: the dropouts slider\\u2019s repeats (four in five) hold the formants and their levels here. "
    "Then the resonators, with the resonator drive: driven into saturation, clean at first, F1 growing more resonant. "
    "Then the sound stages: "
    "sine mix: crossfaded to sine waves at the formants. "
    "dropout gaps: the dropouts slider\\u2019s gaps (one in five), silence. "
    "plucks: a decaying tone at each syllable or vowel change, at the harmonics nearest the formants, following the pitch; longer and louder to the right. "
    "output drive: a soft clipper on whatever reaches it, at about the same level. "
    "As the firmware otherwise: "
)
css = """  .chips { display: flex; flex-wrap: wrap; gap: 4px; min-width: 0; }
  .chip { font-family: var(--label); font-weight: 600; font-size: 0.85rem; letter-spacing: 0.06em; text-transform: uppercase; color: var(--ink); background: var(--button); border: 1px solid var(--edge); border-radius: 6px; padding: 5px 10px; cursor: grab; -webkit-user-select: none; user-select: none; }
  .chip.dragging { opacity: 0.4; }
  .chip.over { border-color: var(--accent); }
</style>"""
html = """    <div id="test-controls"></div>
    <div class="direct" aria-label="Stage orders">
      <span>formant order</span><div class="chips" data-group="formant"></div>
      <span>sound order</span><div class="chips" data-group="sound"></div>
      <span></span><span class="help">Drag a chip onto another to move it there. The formant stages come first, then the resonators (with the resonator drive), then the sound stages.</span>
    </div>"""
script = """  // The prototype's stage orders (formant_prototype.h): chips to drag, sent
  // as test controls 11 and 12, each stage's id a base-8 digit, the first
  // stage the lowest.
  const kOrders = [
    {group: 'formant', test: 11, names: ['smear', 'stepped', 'coarse grid', 'bit errors', 'overtones', 'harmonic jumps', 'dropout repeats']},
    {group: 'sound', test: 12, names: ['sine mix', 'dropout gaps', 'plucks', 'output drive']},
  ];
  const orders = kOrders.map((o) => {
    const saved = store.get(`order-${o.group}`, null);
    const valid = Array.isArray(saved) && saved.length === o.names.length && [...saved].sort((a, b) => a - b).every((v, i) => v === i);
    return valid ? saved : o.names.map((_, i) => i);
  });
  function sendOrders() {
    kOrders.forEach((o, k) => send({type: 'test', index: o.test, value: orders[k].reduce((sum, id, i) => sum + id * 8 ** i, 0)}));
  }
  function buildOrders() {
    kOrders.forEach((o, k) => {
      const box = document.querySelector(`.chips[data-group="${o.group}"]`);
      box.innerHTML = '';
      orders[k].forEach((id, position) => {
        const chip = document.createElement('span');
        chip.className = 'chip';
        chip.draggable = true;
        chip.textContent = o.names[id];
        chip.addEventListener('dragstart', (e) => { e.dataTransfer.setData('text/plain', `${o.group}:${position}`); chip.classList.add('dragging'); });
        chip.addEventListener('dragend', () => chip.classList.remove('dragging'));
        chip.addEventListener('dragover', (e) => { e.preventDefault(); chip.classList.add('over'); });
        chip.addEventListener('dragleave', () => chip.classList.remove('over'));
        chip.addEventListener('drop', (e) => {
          e.preventDefault();
          const [group, from] = e.dataTransfer.getData('text/plain').split(':');
          if (group !== o.group) { chip.classList.remove('over'); return; }
          const [moved] = orders[k].splice(Number(from), 1);
          orders[k].splice(position, 0, moved);
          store.set(`order-${o.group}`, orders[k]);
          buildOrders();
          sendOrders();
        });
        box.appendChild(chip);
      });
    });
  }
  buildOrders();

  // Button.
"""
pairs = [
    ("""    'formant filter': 'In place of the whole envelope,""",
     """    'formant filter': '""" + help_text + """In place of the whole envelope,"""),
    ("""[0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0]""", """[0.5, 0.1875, kFreezeRelease + 4.5 * kZoneWidth, 0]"""),
    ("</style>", css),
    ("""    <div id="test-controls"></div>""", html),
    ("""  // Button.
""", script),
    ("""    for (const test of testSettings) lines.push(`test ${test.name}: ${test.value}`);""",
     """    for (const test of testSettings) lines.push(`test ${test.name}: ${test.value}`);
    kOrders.forEach((o, k) => lines.push(`order ${o.group}: ${orders[k].map((id) => o.names[id]).join(' > ')}`));"""),
    ("""buildTests(m.tests);""", """buildTests(m.tests); sendOrders();"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
