"""Input 1 with an internal carrier, prototype: a variant tree for the web build on the fork
(lpc-vocoder).

Test 0, input 1:
- as now: the fork (the saw's linear FM, clamped at zero; the noise ducked and replaced; the
  swarm and the chords zone untouched);
- comb: input 1 excites a feedback comb at the carrier's note (the comb's period; an octave up
  while longer than the delay line), its decay (test 3) a T60 from 0.05 to 2 s, its brightness
  (test 4) a one-pole low-pass in the loop; the comb's output normalized for white noise
  (times sqrt(1 - feedback^2)), brought to the saw's level by its power over about 0.5 s (at most +20 dB), and then, by test 2, replacing the carrier, added to it, or
  ducking it (crossfaded by input 1's level, as the noise is ducked now). The carrier is whitened
  in this mode whatever its shape. The internal noise is not ducked in this mode.
- FM: through-zero linear FM of every saw (the oscillator's, and the swarm's and the chords
  zone's saws): increment x (1 + depth x input 1), depth (test 1) 8 x the slider (0.125: the
  fork's depth). The noise is untouched in this mode.

Test controls: 0 input 1, 1 FM depth (default 0.5: 4 x the fork's), 2 comb with, 3 comb decay
(default 0.5: 0.32 s), 4 comb brightness (default 0.6).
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


patched('oscillator.h', [
    ('''  float RenderSaw(float, float*, float*, size_t);
''', '''  float RenderSaw(float, float*, float*, size_t);
 public:
  // The prototype: the saw's FM goes through zero (the phase runs backwards).
  bool through_zero_ = false;
 private:
'''),
])

patched('oscillator.cc', [
    ('''    float modulated_increment = phase_increment.Next() * (1.0f + *modulation++);
    
    if (modulated_increment <= 0.0f) {
      modulated_increment = 1.0e-7;
    }
    phase += modulated_increment;
    
    if (phase >= 1.0f) {
      phase -= 1.0f;
      float t = phase / modulated_increment;
      this_sample -= ThisBlepSample(t);
      next_sample -= NextBlepSample(t);
    }
''', '''    float modulated_increment = phase_increment.Next() * (1.0f + *modulation++);

    if (through_zero_) {
      modulated_increment = std::max(-0.45f, std::min(0.45f, modulated_increment));
    } else if (modulated_increment <= 0.0f) {
      modulated_increment = 1.0e-7;
    }
    phase += modulated_increment;

    if (phase >= 1.0f) {
      phase -= 1.0f;
      float t = phase / modulated_increment;
      this_sample -= ThisBlepSample(t);
      next_sample -= NextBlepSample(t);
    } else if (phase < 0.0f) {
      // Backwards through the wrap: the step up, the blep's sign flipped.
      phase += 1.0f;
      float t = (phase - 1.0f) / modulated_increment;
      this_sample += ThisBlepSample(t);
      next_sample += NextBlepSample(t);
    }
'''),
])

patched('chords.h', [
    ('''  // For the page: the chord, whether open, and the sub-octave's level.
''', '''  // The prototype: every saw's increment times (1 + fm[i]), through zero;
  // nullptr: none.
  const float* fm_ = nullptr;
  void set_fm(const float* fm) { fm_ = fm; }

  // One saw step with the prototype's FM: the phase may run backwards.
  static inline float FmSawStep(float increment, float fm, float* phase, float* next_sample) {
    float this_sample = *next_sample;
    *next_sample = 0.0f;
    const float inc = std::max(-0.45f, std::min(0.45f, increment * (1.0f + fm)));
    *phase += inc;
    if (*phase >= 1.0f) {
      *phase -= 1.0f;
      float t = *phase / inc;
      this_sample -= 0.5f * t * t;
      *next_sample += 0.5f * (1.0f - t) * (1.0f - t);
    } else if (*phase < 0.0f) {
      *phase += 1.0f;
      float t = (*phase - 1.0f) / inc;
      this_sample += 0.5f * t * t;
      *next_sample -= 0.5f * (1.0f - t) * (1.0f - t);
    }
    *next_sample += *phase;
    return this_sample * 2.0f - 1.0f;
  }

  // For the page: the chord, whether open, and the sub-octave's level.
'''),
    ('''      float level = start;
      for (size_t i = 0; i < size; ++i) {
        level += level_step;
        float sum = 0.0f;
        for (int j = 0; j < 4; ++j) {
''', '''      float level = start;
      for (size_t i = 0; fm_ && i < size; ++i) {
        level += level_step;
        float sum = 0.0f;
        for (int j = 0; j < 4; ++j) {
          sum += FmSawStep(increment[j], fm_[i], &phase[j], &next_sample[j]);
        }
        out[i] += sum * level;
      }
      for (size_t i = 0; !fm_ && i < size; ++i) {
        level += level_step;
        float sum = 0.0f;
        for (int j = 0; j < 4; ++j) {
'''),
    ('''    float level = start;
    for (size_t i = 0; i < size; ++i) {
      level += level_step;
      float this_sample = next_sample;
''', '''    float level = start;
    for (size_t i = 0; fm_ && i < size; ++i) {
      level += level_step;
      out[i] += FmSawStep(increment, fm_[i], &phase, &next_sample) * level;
    }
    for (size_t i = 0; !fm_ && i < size; ++i) {
      level += level_step;
      float this_sample = next_sample;
'''),
])

patched('modulator.h', [
    ('''  void RingModulate(float note, float* out, size_t size);
''', '''  void RingModulate(float note, float* out, size_t size);
  // The prototype's comb on input 1 (see patch.py).
  void RenderInputComb(const ShortFrame* input, float note, float* carrier, size_t size);
  static const int kInputCombSize = 2048;
  float input_comb_[kInputCombSize];
  int input_comb_write_;
  float input_comb_lp_;
  float input_comb_level_;  // Input 1's power, followed (as Oscillator::Duck).
  float input_comb_power_;  // The comb's, followed over about 0.5 s.
  float input_1_rms_;       // For the page.
'''),
])

patched('modulator.cc', [
    ('''  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
''', '''  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
  fill(&input_comb_[0], &input_comb_[kInputCombSize], 0.0f);
  input_comb_write_ = 0;
  input_comb_lp_ = input_comb_level_ = input_comb_power_ = input_1_rms_ = 0.0f;
'''),
    ('''  // The internal carriers.
  if (shape != CARRIER_SHAPE_EXTERNAL) {
''', '''  // The prototype's input 1 (see patch.py): 0 as now, 1 comb, 2 FM.
  const int input_1_mode = static_cast<int>(web_tests[0] + 0.5f);
  const float fm_depth = 8.0f * web_tests[1];
  {
    float power = 0.0f;
    for (size_t i = 0; i < size; ++i) {
      const float x = static_cast<float>(input[i].l) / 32768.0f;
      power += x * x;
    }
    input_1_rms_ += 0.05f * (sqrtf(power / size) - input_1_rms_);
  }
  oscillator_.through_zero_ = input_1_mode == 2;
  chords_->set_fm(input_1_mode == 2 ? internal_modulation_ : nullptr);
  if (input_1_mode == 2) {
    for (size_t i = 0; i < size; ++i) {
      internal_modulation_[i] = fm_depth * static_cast<float>(input[i].l) / 32768.0f;
    }
  }

  // The internal carriers.
  if (shape != CARRIER_SHAPE_EXTERNAL) {
'''),
    ('''      // Scale phase-modulation input.
      for (size_t i = 0; i < size; ++i) {
        internal_modulation_[i] = static_cast<float>(input[i].l) / 32768.0f;
      }
''', '''      // Scale phase-modulation input (the prototype: as now; none with the
      // comb, nor for the noise with FM; FM's own, above).
      for (size_t i = 0; input_1_mode != 2 && i < size; ++i) {
        internal_modulation_[i] = input_1_mode == 1 ? 0.0f : static_cast<float>(input[i].l) / 32768.0f;
      }
      if (input_1_mode == 2 && shape == CARRIER_SHAPE_NOISE) {
        fill(&internal_modulation_[0], &internal_modulation_[size], 0.0f);
      }
'''),
    ('''    if (model == VOICE_MODEL_CHOIR) {
      swarm_.RenderCarrier(
''', '''    if (input_1_mode == 1) {
      RenderInputComb(input, note, carrier, size);
    }
    if (model == VOICE_MODEL_CHOIR) {
      swarm_.RenderCarrier(
'''),
    ('''  settings.whiten_carrier = shape != CARRIER_SHAPE_NOISE ||
''', '''  settings.whiten_carrier = shape != CARRIER_SHAPE_NOISE || input_1_mode == 1 ||
'''),
    ('''void Modulator::RenderWhisper(float note, bool tone, float* carrier, size_t size) {
''', '''// The prototype's comb on input 1 (see patch.py).
void Modulator::RenderInputComb(const ShortFrame* input, float note, float* carrier, size_t size) {
  float period = 1.0f / oscillator_.midi_to_increment(note);
  while (period > kInputCombSize - 2) {
    period *= 0.5f;
  }
  const float t60 = 0.05f * powf(40.0f, web_tests[3]);
  const float feedback = powf(10.0f, -3.0f * period / (t60 * sample_rate_));
  const float damping = 0.1f + 0.9f * web_tests[4];
  const float normalization = sqrtf(1.0f - feedback * feedback);
  const int with = static_cast<int>(web_tests[2] + 0.5f);  // Replacing, added, ducking.
  const int whole = static_cast<int>(period);
  const float fraction = period - whole;
  float lp = input_comb_lp_;
  float level = input_comb_level_;
  float comb_power = input_comb_power_;
  int write = input_comb_write_;
  for (size_t i = 0; i < size; ++i) {
    const float x = static_cast<float>(input[i].l) / 32768.0f;
    const int a = (write - whole + kInputCombSize) % kInputCombSize;
    const int b = (a - 1 + kInputCombSize) % kInputCombSize;
    const float delayed = input_comb_[a] + fraction * (input_comb_[b] - input_comb_[a]);
    lp += damping * (delayed - lp);
    const float y = x + feedback * lp;
    input_comb_[write] = y;
    write = (write + 1) % kInputCombSize;
    // Brought to the saw's level (RMS 0.57) by its power over about 0.5 s,
    // at most +20 dB, so that drums keep their rhythm.
    const float raw = y * normalization;
    comb_power += (raw * raw - comb_power) * (2.0f / sample_rate_);
    const float comb = raw * min(10.0f, 0.57f / sqrtf(comb_power + 1e-9f)) * kInternalCarrierGain;
    if (with == 0) {
      carrier[i] = comb;
    } else if (with == 1) {
      carrier[i] += comb;
    } else {
      const float error = x * x - level;
      level += (error > 0.0f ? 0.01f : 0.0001f) * error;
      const float internal = max(0.0f, 1.0f - 32.0f * level);
      carrier[i] = comb + internal * (carrier[i] - comb);
    }
  }
  input_comb_lp_ = lp;
  input_comb_level_ = level;
  input_comb_power_ = comb_power;
  input_comb_write_ = write;
}

void Modulator::RenderWhisper(float note, bool tone, float* carrier, size_t size) {
'''),
])

(HERE / 'web_variant.h').write_text(
    '// The input 1 prototype\'s test controls (see patch.py).\n'
    '#define VARIANT_TESTS "input 1:as now,comb,FM;FM depth=0.5;comb with:replacing the carrier,added to the carrier,ducking the carrier;comb decay=0.5;comb brightness=0.6"\n'
    '#define VARIANT_DIAGNOSTICS(X) \\\n'
    '  X(input_1_rms_db, 20.0f * log10f(std::max(modulator.input_1_rms_, 1e-6f)))\n',
    encoding='utf-8', newline='\n')
print('patch ok')
