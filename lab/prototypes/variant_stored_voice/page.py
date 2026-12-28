"""The built page for the stored voice prototype: a section of one-tap settings to try, with
the stored sentence's syllables (the one playing lit; tap one to pick it with Level 2); a
sequencer source for input 1, a trigger at each of the page's sequencer steps; Level 2 shown
as the syllable it picks; Pause silences the page, since the stored voice does not stop with
the page's voice; then a whole document for a claude.ai artifact (see
prototypes/tools/artifact_page.py), with only the voices named in KEPT. Arguments: the
build's directory, and --wav to convert the built-in voices to WAV, as the artifact server
does not serve .flac files."""
import hashlib
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'tools'))
from artifact_page import as_artifact  # noqa: E402

KEPT = ['fortuneteller', 'tobe']
root = Path(sys.argv[1])
wav = '--wav' in sys.argv[2:]


def replaced(s, pairs):
    for old, new in pairs:
        assert s.count(old) == 1, (s.count(old), old[:70])
        s = s.replace(old, new)
    return s


worklet = root / 'worklet.js'
old_hash = hashlib.sha1(worklet.read_bytes()).hexdigest()[:10]
worklet.write_bytes(replaced(worklet.read_bytes().decode('utf-8'), [
    ("""      case 'listen': this.listen = message.value; break;
""", """      case 'listen': this.listen = message.value; break;
      case 'sequencer_step': this.sequencerTrigger = 0.01 * kSampleRate; break;
"""),
    ("""    this.input1Position = 0;
    this.drums""", """    this.input1Position = 0;
    this.sequencerTrigger = 0;  // Samples left of the 10 ms trigger.
    this.drums"""),
    ("""    } else if (source === 'saw') {
      x = saw(this.input1Phase""", """    } else if (source === 'sequencer') {
      x = this.sequencerTrigger > 0 ? 1 : 0;
      this.sequencerTrigger -= 1;
    } else if (source === 'saw') {
      x = saw(this.input1Phase"""),
]).encode('utf-8'))
new_hash = hashlib.sha1(worklet.read_bytes()).hexdigest()[:10]

syllables = json.loads((HERE / 'syllables.json').read_text())
words = json.dumps([[s['text'], s['word']] for s in syllables])

section = """  <section aria-label="Try">
    <h2>Try <span class="model">nothing patched into input 2</span></h2>
    <div class="options" id="try-options"></div>
    <p id="stored-text" aria-label="The stored sentence"></p>
    <p class="help" id="try-help"></p>
  </section>

  <section aria-label="Controls">
"""
style = """<style>
  #stored-text { line-height: 1.9; margin: 12px 0 4px; }
  #stored-text span { cursor: pointer; padding: 3px 1px; border-radius: 3px; }
  #stored-text span.now { background: var(--carrier); color: #000; }
  #stored-text.idle { opacity: 0.45; }
</style>
"""
script = """  // The prototype's one-tap settings, and the stored sentence.
  const kSyllables = """ + words + """;
  const testButton = (text) => [...$('test-controls').querySelectorAll('button')].find((b) => b.textContent === text);
  const input1Button = (text) => input1Buttons.find(({value}) => value === text).b;
  const stopSequencer = () => { if (seqPlaying) $('seq-play').click(); };
  function storedVoice(source, level2) {
    if (d && !d.carrier_shape) send({type: 'carrier', value: 1});  // Input 1 is the carrier otherwise.
    stopSequencer();
    input1Button('off').click();
    send({type: 'freeze', value: 0});
    setPot(1, level2);
    testButton('nothing patched').click();
    // Off and on, from the sentence's start. Input 1 after it: until the voice
    // plays, a trigger works the freeze switch.
    testButton('silence').click();
    setTimeout(() => {
      testButton('stored voice').click();
      input1Button(source).click();
      if (source === 'sequencer') $('seq-play').click();
    }, 80);
  }
  function filledFreeze(cv) {
    stopSequencer();
    input1Button('off').click();
    send({type: 'freeze', value: 0});
    testButton('nothing patched').click();
    testButton(cv).click();
    // Off and on, as a power-up, in case a voice has emptied it.
    testButton('silence').click();
    setTimeout(() => {
      testButton('filled freeze').click();
      send({type: 'freeze', value: 1});
    }, 80);
  }
  const kTries = [
    ['The sentence by itself', () => storedVoice('off', 0),
     'What a new owner would hear first. Turn Algorithm and Timbre: every zone works on it as on a voice in input 2.'],
    ['Syllables on the sequencer', () => storedVoice('sequencer', 0),
     'Each step of the page\\u2019s sequencer triggers the next syllable, stretched to the step, and sets its note. The tempo, the steps and New notes are under the keyboard.'],
    ['Syllables on drums', () => storedVoice('drums', 0),
     'The same from the drum loop in input 1: a syllable for each hit.'],
    ['Level 2 picks the syllable', () => storedVoice('off', 0.0306),
     'No triggers: turn Level 2 (or tap a syllable above) and the module speaks it and holds its vowel. Its CV would do the same, and with triggers, each trigger repeats the one picked. Fully counter-clockwise, the sentence runs.'],
    ['Filled freeze, by hand', () => filledFreeze('as set'),
     'The freeze switch, on, holding \\u201cTo be, or not to be\\u201d from power-up. Drag \\u201cin zone\\u201d under Algorithm to move through it. A voice in input 2 would empty it.'],
    ['Filled freeze, ramp LFO', () => filledFreeze('ramp LFO'),
     'The same with a ramp patched into the Algorithm CV. Its speed is under Test.'],
  ];
  kTries.forEach(([text, run, help]) => {
    const b = document.createElement('button');
    b.textContent = text;
    b.addEventListener('click', () => {
      run();
      $('try-help').textContent = help;
      $('try-options').querySelectorAll('button').forEach((other) => other.setAttribute('aria-pressed', String(other === b)));
    });
    $('try-options').appendChild(b);
  });
  $('try-options').firstChild.setAttribute('aria-pressed', 'true');
  $('try-help').textContent = kTries[0][2];
  const syllableSpans = kSyllables.map(([text, word], i) => {
    if (word && i) $('stored-text').append(' ');
    const span = document.createElement('span');
    span.textContent = text;
    span.addEventListener('click', () => setPot(1, (i + 0.5) / kSyllables.length));
    $('stored-text').append(span);
    return span;
  });
  function showStored() {
    syllableSpans.forEach((span, i) => span.classList.toggle('now', i === d.stored_syllable));
    $('stored-text').classList.toggle('idle', d.stored_state < 0);
  }

  // Canvases.
"""
path = root / 'index.html'
s = replaced(path.read_bytes().decode('utf-8'), [
    ("""  <section aria-label="Controls">
""", section),
    ("""  // Canvases.
""", script),
    ("""'knobs', [0.5, 0.1875, kFreezeRelease + kZoneWidth / 2, 0])""",
     """'knobs', [0.35, 0, kFreezeRelease + kZoneWidth / 2, 0])"""),
    ("""'gate', 'trigger'];""", """'gate', 'trigger', 'sequencer'];"""),
    ("""    seqCurrent = seqStep;
""", """    seqCurrent = seqStep;
    send({type: 'sequencer_step'});
"""),
    ("""    knobs[1].value.textContent = `""", """    showStored();
    knobs[1].value.textContent = d.stored_state >= 0
        ? (pots[1] < 0.005 ? 'in order' : `\\u201c${kSyllables[Math.min(kSyllables.length - 1, Math.floor(pots[1] * kSyllables.length))][0]}\\u201d`) : `"""),
    ("""  const outputGain = () => muted ? 0 :""", """  const outputGain = () => muted || !playing ? 0 :"""),
    ("""    send({type: 'play', playing: p});
""", """    send({type: 'play', playing: p});
    if (gain) gain.gain.value = outputGain();
"""),
    ("""      setPlaying(true);
      showAudioState();
""", """      setPlaying(true);
      kTries[0][1]();
      showAudioState();
"""),
    (f'"worklet.js": "{old_hash}"', f'"worklet.js": "{new_hash}"'),
])
search = ('A browser simulator of a Eurorack vocoder module\u2019s firmware, with a prototype of a voice stored in its flash for when '
          'nothing is patched in: a spoken sentence, its syllables played by a sequencer or drums, and a freeze already filled at '
          'power-up. Dark instrument-panel styling. Also called a talking vocoder or speech synth simulator.')
s = as_artifact(root, s, search, wav)
assert s.count('</head>') == 1
s = s.replace('</head>', style + '</head>')
s, n = re.subn(r'const kVoices = \[[^\]]*\];', f'const kVoices = {json.dumps(KEPT)};', s)
assert n == 1
for voice in (root / 'voices').iterdir():
    if voice.stem not in KEPT:
        voice.unlink()
path.write_bytes(s.encode('utf-8'))
print('page ok')
