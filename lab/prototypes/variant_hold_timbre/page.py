"""The built page for the hold+Timbre prototype: the Test section's help, and each group's own
help under its heading. Argument: the build's directory."""
import json
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
groups = {
    'Saw': 'The saw carrier, outside the chords zone and the choir’s swarm. <b>saw to pulse</b> crossfades the saw into a pulse; <b>pulse width</b> narrows that pulse from square (hollow, every other harmonic gone) to 5% (thin, reedy). <b>hard sync</b> resets a second saw at up to 8 times the note: a fixed resonance under the voice’s own. <b>sub octave</b> adds a square an octave down.',
    'Swarm': 'The swarm carrier, and the chords zone with the swarm. <b>spread</b> 0 to ±60 cents (now ±12), <b>drift</b> 0 to 30 cents (now 6), <b>drift speed</b> ¼ to 4 times. <b>registers</b> spread the eight saws over octaves (−1 to +2) or a stack of fifths.',
    'Noise': 'The noise carrier, outside the chords zone. <b>density</b> thins it from white (1, as now) to about 20 random clicks a second (0): each click rings the voice’s filter. <b>bursts</b> chop it into a burst once each period of the note: pitched, raspy. <b>colour</b> brown (0) to white (0.5) to blue (1). <b>peak</b>: the resonance at 4 times the note, from none (0) to +24 dB (1); +12 dB (0.5) is the firmware’s.',
    'External carrier': 'The external carrier: pick a source for input 1 above. <b>whitened</b> flattens its tilt as the saw’s is (today it keeps its own colour in the vocoder and formant filter zones). <b>drive</b> saturates it, <b>fold</b> folds it, <b>octave down</b> adds a flip-flop octave under it, <b>saw blend</b> mixes in the internal saw at the pitch.',
    'Every carrier': '<b>breath</b>: noise in a burst once each period, mixed in (airy, breathy singing). <b>glide</b>: the pitch slides to each new note, up to a 0.5 s time constant; try it with the sequencer or following. <b>vibrato depth</b> up to ±1 semitone, <b>rate</b> 3 to 8 Hz, <b>delay</b> 0 to 1 s before it fades in after each new note (so it needs notes held longer than that). <b>jitter</b> (the pitch wobbling period to period), <b>shimmer</b> (the level wobbling) and <b>fry</b> (every other period quieter: a growl an octave down): roughness. <b>sibilance</b>: the hiss on consonants, none (0) to as now (0.5) to doubled (1); LPC zones. <b>dispersion</b> smears each pulse into a chirp, heard most at low notes (turn Level 1 down). <b>tone</b>: the vocoder’s output shelf, dark (0) to flat (1); 0.25 is the firmware’s. <b>smear</b>: the voice’s shape slewed, 20 ms to 2 s (a talking pad); LPC zones.',
    'Syllables': 'Each new syllable is detected from your voice (as in the trial of syllable triggers on the Aux output). <b>syllable pitch</b>, while following: the pitch held through each syllable, so the melody steps. <b>syllable pluck</b>: the output struck at each syllable and decaying, over 2 s (just above 0) to 50 ms (1). <b>talking string</b> replaces any internal carrier with a plucked string at the pitch, plucked at each syllable and each new note; <b>string decay</b> 0.2 to 8 s, <b>string brightness</b> how much of its top end lasts.',
}
intro = ('PROTOTYPE of everything in the hold+Timbre brainstorm that might sound interesting, each on its own control, with no thought yet of how they go on the knobs. '
         'At their defaults the page is the firmware exactly. Where a control would move the level, it is matched to the default within about 1 dB, except the plucks and the string: they match at the pluck, then decay.')
pairs = [
    ("""<p class="help">This prototype’s own controls, for listening: they are not on the module.</p>""",
     f"""<p class="help">This prototype’s own controls, for listening: they are not on the module. {intro}</p>"""),
    ("""        heading.textContent = headings[index];
        box.appendChild(heading);
""", f"""        heading.textContent = headings[index];
        box.appendChild(heading);
        const groupHelp = {json.dumps(groups, ensure_ascii=False)}[headings[index]];
        if (groupHelp) {{
          const p = document.createElement('p');
          p.className = 'help test-help';
          p.innerHTML = groupHelp;
          box.appendChild(p);
        }}
"""),
    ("""  #test-controls .test-heading {""", """  #test-controls .test-help { grid-column: 1 / 4; }
  #test-controls .test-heading {"""),
]
for old, new in pairs:
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)
path.write_bytes(s.encode('utf-8'))
print('page ok')
