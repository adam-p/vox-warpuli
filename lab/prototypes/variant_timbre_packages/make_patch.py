"""Version 4's patch.py, from version 3's (copied here): the page's controls are the packages',
and the hooks for them."""
from pathlib import Path

HERE = Path(__file__).resolve().parent
p = HERE / 'patch.py'
s = p.read_bytes().decode('utf-8')
start = s.index('# (heading or None, name, default or options)')
end = s.index(']\n', start) + 2
s = s[:start] + """# The page's controls, from T_PACKAGE_CCW on: (heading or None, name, default or options).
TESTS = [
    ('Timbre packages', 'counter-clockwise package', 'as now,rough,sub,hum'),
    (None, 'clockwise package', 'as now,rough,sub,hum'),
    (None, 'zone effect', 'kept,replaced'),
    ('Rough', 'rough breath', 0.5),
    (None, 'rough shimmer', 0.6),
    (None, 'rough jitter', 0.8),
    (None, 'rough fry', 0.3),
    ('Sub', 'sub fry', 0.5),
    (None, 'sub octave under', 0.6),
    ('Hum', 'hum smear', 0.4),
    (None, 'hum fry', 0.2),
]
""" + s[end:]

reps = [
    ('''"""The hold+Timbre prototype: a variant tree for the web build on the fork (lpc-vocoder).

Every idea in vocoder-lab/docs/hold-timbre-ideas.md that might sound interesting, each on a test
control of the page, with no thought yet of how they go on the knobs. The code is in
warps/dsp/hold_timbre_prototype.h (written by hand, in this directory); this script hooks it into
copies of the fork's modulator.h, modulator.cc and chords.h, and writes web_variant.h with the
controls (TESTS below, in the order of PrototypeTest). At the controls' defaults the firmware's
own code runs.
"""''',
     '''"""The Timbre packages prototype (version 4 of the hold+Timbre prototype): a variant tree for the
web build on the fork (lpc-vocoder).

Packages of version 3's effects at Timbre's ends, for Adam's choice of size 1 in
vocoder-lab/docs/hold-timbre-ideas.md. The code is in warps/dsp/hold_timbre_prototype.h (written
by make_header.py from version 3's); this script hooks it into copies of the fork's modulator.h,
modulator.cc and chords.h, and writes web_variant.h with the page's controls (TESTS below, in the
order of PrototypeTest from T_PACKAGE_CCW). At the controls' defaults the firmware's own code runs.
"""'''),
    ('''assert len(names) == len(TESTS) == len(defaults), (len(names), len(TESTS), len(defaults))
for (_, name, default), value in zip(TESTS, defaults):''',
     '''assert len(names) == len(defaults), (len(names), len(defaults))
first = names.index('T_PACKAGE_CCW')
assert len(names) - first == len(TESTS), (len(names) - first, len(TESTS))
for (_, name, default), value in zip(TESTS, defaults[first:]):'''),
    # The packages set once a block, and the zone's own Timbre under them; restored at the end.
    ("""patched('dsp/modulator.cc', [
""", """patched('dsp/modulator.cc', [
    ('  const VoiceModel model = active_model_;\\n',
     '  const VoiceModel model = active_model_;\\n'
     '  const float timbre = parameters_.variation;\\n'
     '  prototype_.SetPackages(timbre);\\n'
     '  parameters_.variation = prototype_.ZoneTimbre(timbre, model == VOICE_MODEL_VOCODER,\\n'
     '      model == VOICE_MODEL_CHOIR, model == VOICE_MODEL_CHORDS);\\n'),
    ('''    if (++aux_delay_index_ == kAuxDelay) {
      aux_delay_index_ = 0;
    }
  }
}''', '''    if (++aux_delay_index_ == kAuxDelay) {
      aux_delay_index_ = 0;
    }
  }
  parameters_.variation = timbre;
}'''),
    # In the choir, the shaping goes on the whole swarm, after it.
    ('''    } else if (swarm_shape.carrier_amount > 0.0f) {
      swarm_.ReduceCarrierRate(
          swarm_shape, oscillator_, note, shape != CARRIER_SHAPE_NOISE, carrier, size);
    }
''', '''    } else if (swarm_shape.carrier_amount > 0.0f) {
      swarm_.ReduceCarrierRate(
          swarm_shape, oscillator_, note, shape != CARRIER_SHAPE_NOISE, carrier, size);
    }
    if (model == VOICE_MODEL_CHOIR && shape != CARRIER_SHAPE_NOISE && prototype_.shape_active()) {
      prototype_.Shape(oscillator_.midi_to_increment(note), carrier, size);
    }
'''),
"""),
    ("""    if ((shape != CARRIER_SHAPE_NOISE || prototype_.string_active()) && prototype_.shape_active()) {
      prototype_.Shape(oscillator_.midi_to_increment(note), carrier, size);
    }
    if (model == VOICE_MODEL_CHOIR) {""",
     """    if (model != VOICE_MODEL_CHOIR && (shape != CARRIER_SHAPE_NOISE || prototype_.string_active()) &&
        prototype_.shape_active()) {
      prototype_.Shape(oscillator_.midi_to_increment(note), carrier, size);
    }
    if (model == VOICE_MODEL_CHOIR) {"""),
    ('''    "// The hold+Timbre prototype's test controls (see patch.py).\\n"''',
     '''    "// The Timbre packages prototype's test controls (see patch.py).\\n"'''),
]
for old, new in reps:
    assert s.count(old) == 1, old[:80]
    s = s.replace(old, new)
p.write_bytes(s.encode('utf-8'))
print('patch.py ok')
