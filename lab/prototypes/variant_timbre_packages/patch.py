"""The Timbre packages prototype (version 4 of the hold+Timbre prototype): a variant tree for the
web build on the fork (lpc-vocoder).

Packages of version 3's effects at Timbre's ends, for Adam's choice of size 1 in
vocoder-lab/docs/hold-timbre-ideas.md. The code is in warps/dsp/hold_timbre_prototype.h (written
by make_header.py from version 3's); this script hooks it into copies of the fork's modulator.h,
modulator.cc and chords.h, and writes web_variant.h with the page's controls (TESTS below, in the
order of PrototypeTest from T_PACKAGE_CCW). At the controls' defaults the firmware's own code runs.
"""
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps')
OUT = HERE / 'warps'

# The page's controls, from T_PACKAGE_CCW on: (heading or None, name, default or options).
TESTS = [
    ('Timbre packages', 'counter-clockwise package', 'as now,rough,sub,hum'),
    (None, 'clockwise package', 'as now,rough,sub,hum'),
    (None, 'zone effect', 'replaced,kept'),
    ('Rough', 'rough breath', 0.5),
    (None, 'rough shimmer', 0.6),
    (None, 'rough jitter', 0.8),
    (None, 'rough fry', 0.3),
    ('Sub', 'sub fry', 0.5),
    (None, 'sub octave under', 0.6),
    ('Hum', 'hum smear', 0.4),
    (None, 'hum fry', 0.2),
]


def patched(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old)
        s = s.replace(old, new)
    (OUT / name).parent.mkdir(parents=True, exist_ok=True)
    (OUT / name).write_bytes(s.encode('utf-8'))


# The header's enum and defaults must match TESTS.
header = (OUT / 'dsp/hold_timbre_prototype.h').read_text(encoding='utf-8')
enum = re.search(r'enum PrototypeTest \{(.*?)T_LAST', header, re.S).group(1)
names = re.findall(r'\bT_[A-Z_]+', re.sub(r'//.*', '', enum))
defaults = re.search(r'kTestDefaults\[T_LAST\] = \{(.*?)\};', header, re.S).group(1)
defaults = [float(x.strip().rstrip('f')) for x in defaults.split(',') if x.strip()]
assert len(names) == len(defaults), (len(names), len(defaults))
first = names.index('T_PACKAGE_CCW')
assert len(names) - first == len(TESTS), (len(names) - first, len(TESTS))
for (_, name, default), value in zip(TESTS, defaults[first:]):
    expected = 0.0 if isinstance(default, str) else default
    assert abs(expected - value) < 1e-6, (name, default, value)

patched('dsp/modulator.h', [
    ('#include "warps/dsp/swarm.h"\n', '#include "warps/dsp/swarm.h"\n#include "warps/dsp/hold_timbre_prototype.h"\n'),
    ('  PitchTracker pitch_tracker_;\n', '  PitchTracker pitch_tracker_;\n  HoldTimbrePrototype prototype_;\n'),
])

patched('dsp/modulator.cc', [
    ('  const VoiceModel model = active_model_;\n',
     '  const VoiceModel model = active_model_;\n'
     '  const float timbre = parameters_.variation;\n'
     '  prototype_.SetPackages(timbre);\n'
     '  parameters_.variation = prototype_.ZoneTimbre(timbre, model == VOICE_MODEL_VOCODER,\n'
     '      model == VOICE_MODEL_CHOIR, model == VOICE_MODEL_CHORDS);\n'),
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
    ('  pitch_tracker_.Init(sample_rate);\n', '  pitch_tracker_.Init(sample_rate);\n  prototype_.Init(sample_rate);\n'),
    ('  pitch_tracker_.Process(vocoder_.analysis_modulator_hop());\n',
     '  pitch_tracker_.Process(vocoder_.analysis_modulator_hop());\n'
     '  prototype_.AnalyzeHop(vocoder_.analysis_modulator_hop(), 256);\n'),
    ('''  const float note = parameters_.follow
      ? followed + parameters_.transpose
      : parameters_.note;''',
     '''  const float note = prototype_.Note(parameters_.follow
      ? followed + parameters_.transpose
      : parameters_.note, followed, parameters_.follow, size);'''),
    ('''  // The internal carriers.
  if (shape != CARRIER_SHAPE_EXTERNAL) {''',
     '''  if (shape == CARRIER_SHAPE_EXTERNAL && prototype_.external_active()) {
    prototype_.ProcessExternal(oscillator_.midi_to_increment(note), kInternalCarrierGain, carrier, size);
  }
  if (shape == CARRIER_SHAPE_EXTERNAL && prototype_.external_whitened()) {
    prototype_.WhitenedExternalMakeup(carrier, size);
  }

  // The internal carriers.
  if (shape != CARRIER_SHAPE_EXTERNAL) {'''),
    ('''      float carrier_gain = kInternalCarrierGain * oscillator_.Render(
          shape == CARRIER_SHAPE_NOISE ? OSCILLATOR_SHAPE_NOISE : OSCILLATOR_SHAPE_SAW,
          note,
          carrier,
          size);''',
     '''      float carrier_gain;
      if (shape == CARRIER_SHAPE_SAW && prototype_.saw_active()) {
        prototype_.RenderSaw(oscillator_.midi_to_increment(note), carrier, size);
        carrier_gain = kInternalCarrierGain;
      } else if (shape == CARRIER_SHAPE_NOISE && prototype_.noise_active()) {
        prototype_.RenderNoise(oscillator_.midi_to_increment(note), carrier, size);
        carrier_gain = kInternalCarrierGain;
      } else {
        carrier_gain = kInternalCarrierGain * oscillator_.Render(
            shape == CARRIER_SHAPE_NOISE ? OSCILLATOR_SHAPE_NOISE : OSCILLATOR_SHAPE_SAW,
            note,
            carrier,
            size);
      }'''),
    ('''    if (model == VOICE_MODEL_CHOIR) {
      swarm_.RenderCarrier(''',
     '''    if (prototype_.string_active()) {
      prototype_.RenderString(note, oscillator_.midi_to_increment(note), kInternalCarrierGain,
                              carrier, size);
    }
    if (model != VOICE_MODEL_CHOIR && (shape != CARRIER_SHAPE_NOISE || prototype_.string_active()) &&
        prototype_.shape_active()) {
      prototype_.Shape(oscillator_.midi_to_increment(note), carrier, size);
    }
    if (model == VOICE_MODEL_CHOIR) {
      swarm_.RenderCarrier('''),
    ('  settings.whiten_carrier = whiten;\n',
     '  settings.whiten_carrier = whiten || (shape != CARRIER_SHAPE_EXTERNAL && prototype_.string_active()) ||\n'
     '      (shape == CARRIER_SHAPE_EXTERNAL && prototype_.external_whitened());\n'),
    ('  settings.formant_shift = SemitonesToRatio(24.0f * (parameters_.formant_shift - 0.5f));\n',
     '''  settings.formant_shift = SemitonesToRatio(24.0f * (parameters_.formant_shift - 0.5f));
  settings.sibilance = prototype_.sibilance();
  settings.dispersion = prototype_.dispersion();
  settings.tone = prototype_.tone();
  // In the formant filter, the smear is its own (the LPC vocoder's is
  // made up for the whole envelope, not the formant filter's level).
  if (model == VOICE_MODEL_FORMANT_FILTER) {
    settings.formant_effects[FORMANT_SMEAR] = max(settings.formant_effects[FORMANT_SMEAR], prototype_.smear());
  } else {
    settings.smear = max(settings.smear, prototype_.smear());
  }
'''),
    ('''  // See kModelChangeHold. The fade is an S curve.''',
     '''  prototype_.Pluck(main_output, size);

  // See kModelChangeHold. The fade is an S curve.'''),
])

patched('dsp/chords.h', [
    ('#include "warps/dsp/fm_voice.h"\n', '#include "warps/dsp/fm_voice.h"\n#include "warps/dsp/hold_timbre_prototype.h"\n'),
    ('''          saw.drift_target = kDrift * (2.0f * stmlib::Random::GetFloat() - 1.0f);
          saw.countdown = static_cast<int32_t>(
              (0.1f + 0.3f * stmlib::Random::GetFloat()) * sample_rate_);
        }
        saw.drift += 0.0005f * size * (saw.drift_target - saw.drift);
        float cents = kSpread * saw.place + saw.drift;''',
     '''          saw.drift_target = PrototypeDrift() * (2.0f * stmlib::Random::GetFloat() - 1.0f);
          saw.countdown = static_cast<int32_t>(
              (0.1f + 0.3f * stmlib::Random::GetFloat()) * sample_rate_ / PrototypeDriftSpeed());
        }
        saw.drift += std::min(1.0f, 0.0005f * size * PrototypeDriftSpeed()) * (saw.drift_target - saw.drift);
        float cents = PrototypeSpread() * saw.place + saw.drift + PrototypeRegister(group + j);'''),
    ('''  static int Saws(int slot) {''',
     '''  // The prototype's swarm controls (see hold_timbre_prototype.h).
  static float PrototypeSpread() {
    return Changed(T_SWARM_SPREAD) ? 60.0f * Test(T_SWARM_SPREAD) : kSpread;
  }
  static float PrototypeDrift() {
    return Changed(T_SWARM_DRIFT) ? 30.0f * Test(T_SWARM_DRIFT) : kDrift;
  }
  static float PrototypeDriftSpeed() {
    return Changed(T_SWARM_DRIFT_SPEED) ? powf(4.0f, 2.0f * Test(T_SWARM_DRIFT_SPEED) - 1.0f) : 1.0f;
  }
  // Octaves: the saws spread over -1 to +2 octaves; fifths: over a stack of
  // fifths and octaves.
  static float PrototypeRegister(int saw) {
    static const float kOctaves[8] = { 0.0f, 1200.0f, -1200.0f, 2400.0f, 0.0f, 1200.0f, -1200.0f, 0.0f };
    static const float kFifths[8] = { 0.0f, 700.0f, 1200.0f, 1900.0f, 0.0f, 700.0f, -500.0f, 1200.0f };
    const int registers = static_cast<int>(Test(T_SWARM_REGISTERS) + 0.5f);
    return registers == 1 ? kOctaves[saw % 8] : registers == 2 ? kFifths[saw % 8] : 0.0f;
  }

  static int Saws(int slot) {'''),
])

# The vocoder: sibilance over 1 makes the noise louder (it replaced the carrier fully at 1, and
# over 1 took the square root of a negative number); dispersion with 16 stages up to 0.95 (8 up to
# 0.75: inaudible). Its own includes come along unchanged.
patched('dsp/lpc_vocoder.h', [
    ('      float noise_amount = s.sibilance * Lerp(previous_.noise, current_.noise, t);',
     '      float noise_amount = std::min(1.0f, s.sibilance * Lerp(previous_.noise, current_.noise, t));'),
    ('      noise *= carrier_rms * kExcitationGain;',
     '      noise *= carrier_rms * kExcitationGain * std::max(1.0f, s.sibilance);'),
    ('      e = Disperse(e, 0.75f * s.dispersion);', '      e = Disperse(e, 0.95f * s.dispersion);'),
    ('  static const int kDispersionStages = 8;', '  static const int kDispersionStages = 16;'),
])
patched('dsp/formant_filter.h', [])
patched('dsp/log2.h', [])

spec = []
for heading, name, default in TESTS:
    if heading:
        spec.append('#' + heading)
    spec.append(f'{name}:{default}' if isinstance(default, str) else f'{name}={default:g}')
(HERE / 'web_variant.h').write_bytes((
    "// The Timbre packages prototype's test controls (see patch.py).\n"
    f'#define VARIANT_TESTS "{";".join(spec)}"\n'
    "#define VARIANT_DIAGNOSTICS(X) \\\n"
    "  X(onsets, static_cast<float>(modulator.prototype_.onsets())) \\\n"
    "  X(string_db, 10.0f * log10f(modulator.prototype_.string_power() + 1e-12f)) \\\n"
    "  X(internal_gain, kInternalCarrierGain)\n").encode('utf-8'))
print('patch ok')
