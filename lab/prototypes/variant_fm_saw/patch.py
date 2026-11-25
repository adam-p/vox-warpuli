"""FM carrier prototype: a variant tree for the web build on the fork (lpc-vocoder).

With test 0 on FM, the saw carrier (the oscillator's saw: the saw carrier in every zone but
chords, the choir's own saw, the whisper's tone) is replaced by a two-operator FM voice, its
modulator at a fixed ratio of the note so that it stays harmonic as the note moves (a sequence,
or the pitch following the voice): a sine carrier phase-modulated by a sine modulator at
ratio x the note (test 1), index 8 x depth radians (test 2), the modulator fed back on itself by
up to 1.5 radians (test 3: towards a saw, as a DX7 operator's feedback), and the index swept down
by up to the movement (test 4) and back every 4 s (cosine). Level: x 0.816, a sine's RMS brought
to the saw's. The swarm and the chords zone's saws are unchanged. Input 1 does nothing to it.

Test controls: 0 saw carrier (FM, saw), 1 ratio (x1, x2, x3, x0.5, x1.5, x1.41), 2 depth
(default 0.3: 2.4 radians), 3 feedback (default 0), 4 movement (default 0), 5 whitening of the FM
carrier: off (pre-emphasis only, as the noise carrier; 9 dB down to about the saw's level), as the
saw (adaptive, order 4), or as the saw with a -20 dB white noise floor in its analysis. Adaptive whitening of so predictable a carrier reaches
about 54 dB of gain, and lags a note jump by a hop or two: jumps up burst by about 12 dB.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)


def patched(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old)
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


# lpc_vocoder.h includes these from beside itself: copied unchanged.
for name in ('formant_filter.h', 'log2.h'):
    (OUT / name).write_bytes((FORK / name).read_bytes())

patched('lpc_vocoder.h', [
    ('''  void Init(float sample_rate, int order, float lag_window_hz, bool estimate_voicing) {
''', '''  // The prototype: r[0]'s white noise correction, 1.0001 (-40 dB) unless set.
  float noise_correction_ = 1.0001f;

  void Init(float sample_rate, int order, float lag_window_hz, bool estimate_voicing) {
'''),
])

patched('modulator.h', [
    ('''  void RingModulate(float note, float* out, size_t size);
''', '''  void RingModulate(float note, float* out, size_t size);
  // The prototype's FM carrier (see patch.py).
  void RenderFm(float note, float* out, size_t size);
  float fm_carrier_phase_;
  float fm_modulator_phase_;
  float fm_previous_;        // The modulator's last output, for its feedback.
  float fm_movement_phase_;
  float fm_index_;           // For the page.
'''),
])

patched('modulator.cc', [
    ('''  settings.whiten_carrier = shape != CARRIER_SHAPE_NOISE ||
''', '''  // The prototype (test 5): the FM carrier not whitened, as the noise.
  const bool fm_unwhitened = shape == CARRIER_SHAPE_SAW && web_tests[0] < 0.5f && web_tests[5] < 0.5f;
  settings.whiten_carrier = (shape != CARRIER_SHAPE_NOISE && !fm_unwhitened) ||
'''),
    ('''  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
''', '''  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
  fm_carrier_phase_ = fm_modulator_phase_ = fm_previous_ = fm_movement_phase_ = fm_index_ = 0.0f;
'''),
    ('''      // Scale phase-modulation input.
      for (size_t i = 0; i < size; ++i) {
        internal_modulation_[i] = static_cast<float>(input[i].l) / 32768.0f;
      }
      float carrier_gain = kInternalCarrierGain * oscillator_.Render(
          shape == CARRIER_SHAPE_NOISE ? OSCILLATOR_SHAPE_NOISE : OSCILLATOR_SHAPE_SAW,
          note,
          internal_modulation_,
          carrier,
          size);
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= carrier_gain;
      }
''', '''      // The prototype (test 5): the FM carrier whitened as the saw is, with a
      // -20 dB white noise floor in its analysis, or not whitened (below).
      static const float kFloors[] = { 1.0001f, 1.0001f, 1.01f };
      vocoder_.carrier_analyzer_.noise_correction_ =
          shape == CARRIER_SHAPE_SAW && web_tests[0] < 0.5f
              ? kFloors[max(0, min(2, static_cast<int>(web_tests[5] + 0.5f)))] : 1.0001f;
      if (shape == CARRIER_SHAPE_SAW && web_tests[0] < 0.5f) {
        // The prototype's FM carrier, in place of the saw.
        RenderFm(note, carrier, size);
        // Unwhitened (test 5 off), 9 dB down to about the saw's level.
        const float fm_gain = kInternalCarrierGain * (web_tests[5] < 0.5f ? 0.355f : 1.0f);
        for (size_t i = 0; i < size; ++i) {
          carrier[i] *= fm_gain;
        }
      } else {
      // Scale phase-modulation input.
      for (size_t i = 0; i < size; ++i) {
        internal_modulation_[i] = static_cast<float>(input[i].l) / 32768.0f;
      }
      float carrier_gain = kInternalCarrierGain * oscillator_.Render(
          shape == CARRIER_SHAPE_NOISE ? OSCILLATOR_SHAPE_NOISE : OSCILLATOR_SHAPE_SAW,
          note,
          internal_modulation_,
          carrier,
          size);
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= carrier_gain;
      }
      }
'''),
    ('''void Modulator::RenderWhisper(float note, bool tone, float* carrier, size_t size) {
''', '''// The prototype's FM carrier (see patch.py).
void Modulator::RenderFm(float note, float* out, size_t size) {
  static const float kRatios[] = { 1.0f, 2.0f, 3.0f, 0.5f, 1.5f, 1.41421356f };
  const int ratio_index = max(0, min(5, static_cast<int>(web_tests[1] + 0.5f)));
  const float increment = oscillator_.midi_to_increment(note);
  const float modulator_increment = min(0.49f, increment * kRatios[ratio_index]);
  const float feedback = 1.5f * web_tests[3];
  fm_movement_phase_ += size * 0.25f / sample_rate_;
  if (fm_movement_phase_ >= 1.0f) {
    fm_movement_phase_ -= 1.0f;
  }
  const float sweep = 0.5f * (1.0f - cosf(2.0f * M_PI_F * fm_movement_phase_));
  fm_index_ = 8.0f * web_tests[2] * (1.0f - web_tests[4] * sweep);
  float carrier_phase = fm_carrier_phase_;
  float modulator_phase = fm_modulator_phase_;
  float previous = fm_previous_;
  for (size_t i = 0; i < size; ++i) {
    carrier_phase += increment;
    if (carrier_phase >= 1.0f) carrier_phase -= 1.0f;
    modulator_phase += modulator_increment;
    if (modulator_phase >= 1.0f) modulator_phase -= 1.0f;
    const float m = sinf(2.0f * M_PI_F * modulator_phase + feedback * previous);
    previous = m;
    out[i] = 0.816f * sinf(2.0f * M_PI_F * carrier_phase + fm_index_ * m);
  }
  fm_carrier_phase_ = carrier_phase;
  fm_modulator_phase_ = modulator_phase;
  fm_previous_ = previous;
}

void Modulator::RenderWhisper(float note, bool tone, float* carrier, size_t size) {
'''),
])

(HERE / 'web_variant.h').write_text(
    '// The FM carrier prototype\'s test controls (see patch.py).\n'
    '#define VARIANT_TESTS "saw carrier:FM,saw;ratio:x1,x2,x3,x0.5,x1.5,x1.41;depth=0.3;feedback=0;movement=0;whitening:off,as the saw,floor -20 dB"\n'
    '#define VARIANT_DIAGNOSTICS(X) \\\n'
    '  X(fm_index, modulator.fm_index_)\n',
    encoding='utf-8', newline='\n')
print('patch ok')
