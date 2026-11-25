"""Formant filter subharmonic prototype, a variant tree for the web build on the fork's
formant filter: a sub-oscillator an octave (or two) below the note, following the voice's
level (20 ms), mixed after the plucks and before the output drive, growing with Timbre on
both sides as the other effects do. Test controls (web_tests[]): 0 the sub's level at the
dirty end, 1 at the pretty end (from 0.9 of the clockwise half on), 2 the octave (one or
two below), 3 the shape (sine, or a square: the octave pedal's divide-down, band-limited).
At a level of 1 the sub is 3 dB over the voice's own level.

Copies lpc_vocoder.h unchanged: it includes "formant_filter.h" from its own directory.
"""
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)


def patch(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


shutil.copyfile(FORK / 'lpc_vocoder.h', OUT / 'lpc_vocoder.h')

patch('formant_filter.h', [
    ("""  FORMANT_OUTPUT_DRIVE,
""", """  FORMANT_OUTPUT_DRIVE,
  FORMANT_SUBHARMONIC,       // The prototype's: the sub's level,
  FORMANT_SUB_TWO_OCTAVES,   // 1 for two octaves below,
  FORMANT_SUB_SQUARE,        // 1 for the square.
"""),
    ("""      pluck_amplitude_[i] = 0.0f;
""", """      pluck_amplitude_[i] = 0.0f;
    }
    {
      sub_phase_ = sub_increment_ = 0.0f;
      sub_gain_ = 0.0f;
"""),
    ("""  void Tune(const float* formant_hz, const float* amplitude, float note_hz,
            const float* effects) {
    std::copy(effects, effects + FORMANT_EFFECT_LAST, requested_);
    note_hz_ = note_hz;
""", """  void Tune(const float* formant_hz, const float* amplitude, float note_hz,
            const float* effects) {
    std::copy(effects, effects + FORMANT_EFFECT_LAST, requested_);
    note_hz_ = note_hz;
    sub_increment_ = note_hz * (effects_[FORMANT_SUB_TWO_OCTAVES] > 0.5f ? 0.25f : 0.5f) *
        inverse_sample_rate_;
"""),
    ("""    if (effects_[FORMANT_OUTPUT_DRIVE] > 0.0f) {
      output_power_""", """    if (effects_[FORMANT_SUBHARMONIC] > 0.0f) {
      sub_phase_ += sub_increment_;
      if (sub_phase_ >= 1.0f) sub_phase_ -= 1.0f;
      x += sub_gain_ * (effects_[FORMANT_SUB_SQUARE] > 0.5f ? SubSquare() : SubSine());
    }

    if (effects_[FORMANT_OUTPUT_DRIVE] > 0.0f) {
      output_power_"""),
    ("""    pluck_gain_ = pluck_level_ * sqrtf(voice_peak_);
""", """    pluck_gain_ = pluck_level_ * sqrtf(voice_peak_);
    // The sub, at the voice's level (20 ms): a sine's peak sqrt(2) times
    // the voice's RMS times its level, 3 dB over the voice at full; the
    // square at the same RMS.
    sub_gain_ = 2.0f * effects_[FORMANT_SUBHARMONIC] * sqrtf(vocoder_power_) *
        (effects_[FORMANT_SUB_SQUARE] > 0.5f ? 0.7071f : 1.0f);
"""),
    ("""  float pluck_gain_;
""", """  float pluck_gain_;
  float sub_phase_, sub_increment_, sub_gain_;

  // The sub's sine: its phase folded to a quarter turn either side of 0,
  // then Taylor's series (within about 2e-4).
  float SubSine() const {
    float x = 2.0f * float(M_PI) * (sub_phase_ < 0.5f ? sub_phase_ : sub_phase_ - 1.0f);
    if (x > 0.5f * float(M_PI)) x = float(M_PI) - x;
    if (x < -0.5f * float(M_PI)) x = -float(M_PI) - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f + x2 * (-1.0f / 5040.0f))));
  }
  // The sub's square, its edges band-limited (polyBLEP).
  static float Blep(float t, float dt) {
    if (t < dt) {
      t /= dt;
      return t + t - t * t - 1.0f;
    } else if (t > 1.0f - dt) {
      t = (t - 1.0f) / dt;
      return t * t + t + t + 1.0f;
    }
    return 0.0f;
  }
  float SubSquare() const {
    const float dt = sub_increment_;
    float half = sub_phase_ + 0.5f;
    if (half >= 1.0f) half -= 1.0f;
    return (sub_phase_ < 0.5f ? 1.0f : -1.0f) + Blep(sub_phase_, dt) - Blep(half, dt);
  }
"""),
])

patch('modulator.cc', [
    ("""    FormantEffects(parameters_.variation, settings.formant_effects);
""", """    FormantEffects(parameters_.variation, settings.formant_effects);
    // The prototype's subharmonic (variant_formant_sub/patch.py).
    {
      const float half = 0.5f - kFormantNoon;
      const float ccw = min(max((half - parameters_.variation) / half, 0.0f), 1.0f);
      const float cw = min(max((parameters_.variation - 0.5f - kFormantNoon) / half / kFormantPrettyEnd, 0.0f), 1.0f);
      settings.formant_effects[FORMANT_SUBHARMONIC] =
          ccw > 0.0f ? ccw * web_tests[0] : cw * web_tests[1];
      settings.formant_effects[FORMANT_SUB_TWO_OCTAVES] = web_tests[2];
      settings.formant_effects[FORMANT_SUB_SQUARE] = web_tests[3];
    }
"""),
])

(HERE / 'web_variant.h').write_text("""// The formant filter subharmonic prototype's test controls and diagnostics (see patch.py).
#define VARIANT_TESTS "sub at dirty end=0.5;sub at pretty end=0.5;sub octave:one below,two below;sub shape:sine,square"
#define VARIANT_DIAGNOSTICS(X) \\
  X(formant_subharmonic, v.formant_filter_.effect(FORMANT_SUBHARMONIC))
""", encoding='utf-8', newline='\n')
print('patched')
