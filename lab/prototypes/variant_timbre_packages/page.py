"""The built page for the Timbre packages prototype: the Test section's help, and each group's own
help under its heading. Argument: the build's directory."""
import json
import sys
from pathlib import Path

root = Path(sys.argv[1])
path = root / 'index.html'
s = path.read_bytes().decode('utf-8')
groups = {
    'Timbre packages': 'Pick a package for each side of Timbre. It comes in from nothing within 0.04 of noon to its amounts below at that side’s end, in proportion to the turn. <b>zone effect</b> <i>replaced</i>: on a side with a package, the zone’s own Timbre effect is gone (the zone sits at its neutral place: noon, or fully counter-clockwise for the vocoder’s ring modulation); in the choir, clockwise keeps the swarm, octaves and phaser and loses only the digital effect at the end. <i>kept</i>: the package lays over the zone’s own effect. The chords zone always keeps its chord. The packages shape the internal carrier (saw, swarm or FM), and in the choir the whole swarm: they do nothing with the noise or external carrier, and little in the whisper, whose own noise replaces the carrier.',
    'Rough': 'Hoarse, rough, “more evil”: <b>breath</b> (noise in a burst each period), <b>shimmer</b> (the level wobbling period to period), <b>jitter</b> (the pitch wobbling) and <b>fry</b> (every other period quieter: a growl an octave down), the fry only over the second half of the turn.',
    'Sub': 'A lower voice under the voice: <b>fry</b> (every other period quieter) and the <b>octave under</b> (a square at half the note, at the carrier’s level, on any pitched carrier).',
    'Hum': 'Humming, a talking pad: <b>smear</b> (the voice’s shape slewed, 20 ms to 2 s; in the formant filter its own smear of F1 and F2; not in the channel vocoder) with a little <b>fry</b>.',
}
intro = ('PROTOTYPE of fixed packages of effects at Timbre’s ends, from the hold+Timbre listening notes. '
         'With both packages at <i>as now</i> the page is the firmware exactly.')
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
