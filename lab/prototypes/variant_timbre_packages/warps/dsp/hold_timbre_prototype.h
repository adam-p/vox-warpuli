// The Timbre packages prototype (web build only), version 4 of the hold+Timbre
// prototype: packages of the effects from version 3 at Timbre's ends. The
// page's controls (web_tests[], from T_PACKAGE_CCW on, in the order of
// VARIANT_TESTS in web_variant.h) are only the packages'; the effects before
// them read the amounts SetPackages() sets for each block. At the controls'
// defaults the module's own code runs, so the page sounds exactly as the
// firmware.

#ifndef WARPS_DSP_HOLD_TIMBRE_PROTOTYPE_H_
#define WARPS_DSP_HOLD_TIMBRE_PROTOTYPE_H_

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/units.h"
#include "stmlib/utils/random.h"

extern float web_tests[];

namespace warps {

enum PrototypeTest {
  // Saw.
  T_SAW_PULSE, T_PULSE_WIDTH, T_SYNC, T_SUB,
  // Swarm (read in chords.h).
  T_SWARM_SPREAD, T_SWARM_DRIFT, T_SWARM_DRIFT_SPEED, T_SWARM_REGISTERS,
  // Noise.
  T_NOISE_DENSITY, T_NOISE_BURSTS, T_NOISE_COLOUR, T_NOISE_PEAK,
  // External.
  T_EXTERNAL_WHITENED, T_EXTERNAL_DRIVE, T_EXTERNAL_FOLD, T_EXTERNAL_OCTAVE, T_EXTERNAL_SAW,
  // Every carrier.
  T_BREATH, T_GLIDE, T_VIBRATO_DEPTH, T_VIBRATO_RATE, T_VIBRATO_DELAY,
  T_JITTER, T_SHIMMER, T_FRY, T_UNDER,
  T_SIBILANCE, T_DISPERSION, T_TONE, T_SMEAR,
  // Syllables.
  T_SYLLABLE_PITCH, T_PLUCK, T_STRING, T_STRING_DECAY, T_STRING_BRIGHTNESS,
  // The page's controls: the package on each side of Timbre, whether the
  // zone's own Timbre effect stays under it, and each package's amounts at
  // the side's end.
  T_PACKAGE_CCW, T_PACKAGE_CW, T_ZONE_EFFECT,
  T_ROUGH_BREATH, T_ROUGH_SHIMMER, T_ROUGH_JITTER, T_ROUGH_FRY,
  T_SUB_FRY, T_SUB_UNDER,
  T_HUM_SMEAR, T_HUM_FRY,
  T_LAST
};

enum Package { PACKAGE_NONE, PACKAGE_ROUGH, PACKAGE_SUB, PACKAGE_HUM };

// The controls' defaults: the firmware's own sound.
const float kTestDefaults[T_LAST] = {
  0.0f, 0.0f, 0.0f, 0.0f,
  0.2f, 0.2f, 0.5f, 0.0f,
  1.0f, 0.0f, 0.5f, 0.5f,
  0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
  0.0f, 0.0f, 0.0f, 0.5f, 0.3f,
  0.0f, 0.0f, 0.0f, 0.0f,
  0.5f, 0.0f, 0.25f, 0.0f,
  0.0f, 0.0f, 0.0f, 0.7f, 0.9f,
  0.0f, 0.0f, 0.0f,
  0.5f, 0.6f, 0.8f, 0.3f,
  0.5f, 0.6f,
  0.4f, 0.2f,
};

// The effects' amounts for this block, set by HoldTimbrePrototype::SetPackages().
inline float* Effective() {
  static float effective[T_PACKAGE_CCW];
  return effective;
}

inline float Test(PrototypeTest t) {
  return t >= T_PACKAGE_CCW ? web_tests[t - T_PACKAGE_CCW] : Effective()[t];
}

// Level makeup, in dB, at a control's 0, 0.25, 0.5, 0.75 and 1 (measured on
// fortuneteller in the vocoder zone: see calibrate.py), linearly between.
inline float Makeup(const float* db, float x) {
  x = std::max(0.0f, std::min(1.0f, x)) * 4.0f;
  const int i = std::min(3, static_cast<int>(x));
  const float d = db[i] + (x - i) * (db[i + 1] - db[i]);
  return powf(10.0f, d / 20.0f);
}
const float kPulseWidthMakeup[5] = { 0.0f, 0.0f, -1.1f, -1.5f, 4.1f };  // At saw to pulse 1.
const float kSyncMakeup[5] = { 0.0f, 0.4f, 5.0f, 7.7f, 10.6f };
const float kBreathMakeup[5] = { 0.0f, 0.3f, 2.5f, 5.4f, 10.0f };
const float kDensityMakeup[5] = { 3.8f, 0.1f, 0.0f, 0.1f, 0.0f };
const float kColourMakeup[5] = { -9.1f, -4.4f, 0.0f, 6.3f, 19.4f };
const float kPeakMakeup[5] = { 2.6f, 1.9f, 0.0f, -3.8f, -8.7f };
const float kExternalWhitenedMakeupDb = 10.4f;
// The string is matched to the saw at the pluck, not on average: it decays.
const float kStringMakeupDb = 3.0f;
inline bool Changed(PrototypeTest t) { return fabsf(Test(t) - kTestDefaults[t]) > 1e-4f; }

const float kSawRms = 0.57735f;

// A uniform random number from -1 to 1.
inline float Bipolar() { return 2.0f * stmlib::Random::GetFloat() - 1.0f; }

// The saw's shapes: a saw morphing to a pulse of any width, hard-synced to a
// slave at up to 8 times the note, with a square an octave down added. All
// edges band-limited with two-sample polyBLEPs (one sample of latency).
class PrototypeSaw {
 public:
  void Init(float sample_rate) {
    lp_coefficient_ = 1.0f - expf(-2.0f * M_PI_F * 5450.0f / sample_rate);
    p_ = q_ = s_ = 0.0f;
    this_sample_ = lp_ = 0.0f;
    increment_ = 0.0f;
  }

  void Render(float increment, float* out, size_t size) {
    const float m = Test(T_SAW_PULSE);
    const float w = 0.5f - 0.45f * Test(T_PULSE_WIDTH);
    const float delta = 1.0f - w;
    const float k = kSawRms / (2.0f * sqrtf(w * (1.0f - w)));
    a_ = (1.0f - m) + m * k;
    b_ = -m * k;
    w_ = w;
    delta_ = delta;
    const float sub = kSawRms * Test(T_SUB);
    const float sub_makeup = 1.0f / sqrtf(1.0f + Test(T_SUB) * Test(T_SUB));
    const float ratio = 1.0f + 7.0f * Test(T_SYNC);
    makeup_ = Makeup(kSyncMakeup, Test(T_SYNC)) *
        powf(Makeup(kPulseWidthMakeup, Test(T_PULSE_WIDTH)), m);
    if (increment_ == 0.0f) increment_ = increment;
    const float step = (increment - increment_) / size;
    for (size_t i = 0; i < size; ++i) {
      increment_ += step;
      const float inc = increment_;
      const float dq = std::min(ratio * inc, 0.45f);
      next_ = 0.0f;
      // The master's wrap resets the slave.
      const float master_t = p_ + inc >= 1.0f ? (1.0f - p_) / inc : 2.0f;
      p_ += inc;
      if (p_ >= 1.0f) p_ -= 1.0f;
      if (master_t <= 1.0f) {
        AdvanceSlave(dq, 0.0f, master_t);
        // Each component jumps to its value at q = 0.
        const float c2 = Frac(q_ + delta_);
        AddStep(-2.0f * a_ * q_, master_t);
        AddStep(b_ * (2.0f * delta_ - 2.0f * c2), master_t);
        q_ = 0.0f;
        AdvanceSlave(dq, master_t, 1.0f);
      } else {
        AdvanceSlave(dq, 0.0f, 1.0f);
      }
      // The sub: a square at half the note.
      float sub_value = 0.0f;
      if (sub > 0.0f) {
        const float ds = 0.5f * inc;
        float t = 0.0f;
        while (true) {
          const float t1 = (1.0f - s_) / ds;
          const float t2 = s_ < 0.5f ? (0.5f - s_) / ds : (1.5f - s_) / ds;
          const float tn = std::min(t1, t2);
          if (t + tn > 1.0f) { s_ += ds * (1.0f - t); break; }
          t += tn;
          if (t1 <= t2) { s_ = 0.0f; AddStep(-2.0f * sub, t); }
          else { s_ = 0.5f; AddStep(2.0f * sub, t); }
        }
        sub_value = sub * ((2.0f * s_ - 1.0f) - (2.0f * Frac(s_ + 0.5f) - 1.0f));
      }
      next_ += a_ * (2.0f * q_ - 1.0f) + b_ * (2.0f * Frac(q_ + delta_) - 1.0f) + sub_value;
      const float y = this_sample_;
      this_sample_ = next_;
      lp_ += lp_coefficient_ * (y - lp_);
      out[i] = lp_ * makeup_ * sub_makeup;
    }
  }

 private:
  static float Frac(float x) { return x - floorf(x); }

  // A step of height j at time t (0 the previous sample, 1 this one).
  void AddStep(float j, float t) {
    this_sample_ += j * 0.5f * (1.0f - t) * (1.0f - t);
    next_ -= j * 0.5f * t * t;
  }

  // The slave from time ta to tb of this sample, at dq a sample: its saw
  // wraps (q past 1) and the pulse's second saw's (q past w).
  void AdvanceSlave(float dq, float ta, float tb) {
    while (true) {
      const float t1 = (1.0f - q_) / dq;
      const float t2 = q_ < w_ ? (w_ - q_) / dq : (1.0f + w_ - q_) / dq;
      const float tn = std::min(t1, t2);
      if (ta + tn > tb) { q_ += dq * (tb - ta); return; }
      ta += tn;
      if (t1 <= t2) { q_ = 0.0f; AddStep(-2.0f * a_, ta); }
      else { q_ = w_; AddStep(-2.0f * b_, ta); }
    }
  }

  float lp_coefficient_;
  float p_, q_, s_;
  float this_sample_, next_, lp_;
  float increment_;
  float a_, b_, w_, delta_;
  float makeup_ = 1.0f;
};

class HoldTimbrePrototype {
 public:
  void Init(float sample_rate) {
    sample_rate_ = sample_rate;
    for (int t = 0; t < T_PACKAGE_CCW; ++t) Effective()[t] = kTestDefaults[t];
    for (int t = T_PACKAGE_CCW; t < T_LAST; ++t) web_tests[t - T_PACKAGE_CCW] = kTestDefaults[t];
    package_ = PACKAGE_NONE;
    under_sign_ = 1.0f;
    under_next_ = 0.0f;
    saw_.Init(sample_rate);
    peak_.Init();
    colour_state_ = colour_previous_ = 0.0f;
    period_phase_ = 0.0f;
    period_count_ = 0;
    period_gain_ = target_gain_ = 1.0f;
    jitter_ = 0.0f;
    carrier_power_ = 0.0f;
    glided_ = -1000.0f;
    vibrato_time_ = vibrato_phase_ = 0.0f;
    vibrato_reference_ = -1000.0f;
    // Onsets.
    const float w = tanf(M_PI_F * 150.0f / sample_rate);
    const float n = 1.0f / (1.0f + w / 0.7071f + w * w);
    hp_b0_ = n;
    hp_a1_ = 2.0f * (w * w - 1.0f) * n;
    hp_a2_ = (1.0f - w / 0.7071f + w * w) * n;
    hp_z1_ = hp_z2_ = 0.0f;
    lp_coefficient_ = 1.0f - expf(-2.0f * M_PI_F * 1000.0f / sample_rate);
    lp_state_ = 0.0f;
    std::fill(hop_power_, hop_power_ + 3, 0.0f);
    hop_index_ = 0;
    valley_rms_ = 0.0f;
    refractory_ = 0;
    onsets_ = 0;
    string_onsets_ = pluck_onsets_ = pitch_onsets_ = 0;
    latch_countdown_ = -1;
    held_note_ = -1000.0f;
    pluck_ = pluck_target_ = 0.0f;
    std::fill(string_, string_ + kStringSize, 0.0f);
    string_write_ = 0;
    string_burst_ = 0;
    string_last_note_ = -1000.0f;
    external_rms_ = shaped_rms_ = 0.0f;
    octave_flip_ = 1.0f;
    octave_armed_ = true;
    octave_envelope_ = 0.0f;
    external_saw_.Init(sample_rate);
  }

  // From Modulator::Analyze(), with each 256-sample hop of the voice: syllable
  // onsets as the trial on fork branch aux-triggers found them (the level from
  // 150 Hz to 1 kHz, 6 dB over a slowly rising valley, over -50 dBFS, at most
  // one each 100 ms).
  void AnalyzeHop(const float* hop, size_t size) {
    float power = 0.0f;
    for (size_t i = 0; i < size; ++i) {
      lp_state_ += lp_coefficient_ * (hop[i] - lp_state_);
      const float x = lp_state_;
      const float y = hp_b0_ * x + hp_z1_;
      hp_z1_ = -2.0f * hp_b0_ * x - hp_a1_ * y + hp_z2_;
      hp_z2_ = hp_b0_ * x - hp_a2_ * y;
      power += y * y;
    }
    hop_power_[hop_index_] = power / size;
    hop_index_ = (hop_index_ + 1) % 3;
    const float rms = sqrtf((hop_power_[0] + hop_power_[1] + hop_power_[2]) / 3.0f);
    if (refractory_ > 0) --refractory_;
    valley_rms_ = refractory_ > 0 ? std::max(rms, valley_rms_)
        : std::min(rms, valley_rms_ * 1.06f + 1e-6f);
    if (rms > 0.00316f && rms > 2.0f * valley_rms_ && refractory_ == 0) {
      refractory_ = 12;
      valley_rms_ = rms;
      ++onsets_;
    }
  }

  // The note played: syllable-held following, glide, vibrato and jitter.
  float Note(float note, float followed, bool follow, size_t size) {
    // Syllable-held pitch: following, the note sung 2 hops into each
    // syllable, held until the next.
    if (follow && Test(T_SYLLABLE_PITCH) > 0.5f) {
      if (pitch_onsets_ != onsets_) {
        pitch_onsets_ = onsets_;
        latch_countdown_ = 512;
      }
      if (latch_countdown_ >= 0) {
        latch_countdown_ -= static_cast<int32_t>(size);
        if (latch_countdown_ < 0 || held_note_ < -500.0f) held_note_ = followed;
      }
      note += held_note_ - followed;
    } else {
      pitch_onsets_ = onsets_;
      held_note_ = -1000.0f;
    }
    target_note_ = note;
    // Glide: a time constant up to 0.5 s.
    const float glide = Test(T_GLIDE);
    if (glided_ < -500.0f || glide <= 0.0f) {
      glided_ = note;
    } else {
      const float tau = 0.5f * glide * glide * sample_rate_;
      glided_ += (1.0f - expf(-float(size) / tau)) * (note - glided_);
    }
    note = glided_;
    // Vibrato: fading in over 0.4 s after a delay, restarting at each new
    // note (half a semitone or more from the last).
    const float depth = Test(T_VIBRATO_DEPTH);
    if (depth > 0.0f) {
      if (fabsf(target_note_ - vibrato_reference_) >= 0.5f) {
        vibrato_reference_ = target_note_;
        vibrato_time_ = 0.0f;
      }
      vibrato_time_ += size / sample_rate_;
      const float delay = Test(T_VIBRATO_DELAY);
      const float fade = std::max(0.0f, std::min(1.0f, (vibrato_time_ - delay) / 0.4f));
      vibrato_phase_ += (3.0f + 5.0f * Test(T_VIBRATO_RATE)) * size / sample_rate_;
      if (vibrato_phase_ >= 1.0f) vibrato_phase_ -= 1.0f;
      note += depth * fade * fade * (3.0f - 2.0f * fade) * sinf(2.0f * M_PI_F * vibrato_phase_);
    } else {
      vibrato_reference_ = target_note_;
    }
    // Jitter: a new random offset each period of the note (see Shape()).
    note += jitter_;
    return note;
  }

  bool saw_active() const {
    return Changed(T_SAW_PULSE) || Changed(T_SYNC) || Changed(T_SUB);
  }
  void RenderSaw(float increment, float* out, size_t size) {
    saw_.Render(increment, out, size);
  }

  bool noise_active() const {
    return Changed(T_NOISE_DENSITY) || Changed(T_NOISE_BURSTS) ||
        Changed(T_NOISE_COLOUR) || Changed(T_NOISE_PEAK);
  }
  // The noise carrier: dust thinning out to white, colour, bursts once a
  // period, then the firmware's resonant peak at 4 times the note (+12 dB at
  // the peak control's default), at Oscillator's noise gain.
  void RenderNoise(float increment, float* out, size_t size) {
    const float density = Test(T_NOISE_DENSITY);
    const float rate = 20.0f * powf(sample_rate_ / 20.0f, density);
    const float p = std::min(1.0f, rate / sample_rate_);
    const float amplitude = std::min(16.0f, sqrtf(1.0f / (3.0f * p)));
    const float colour = Test(T_NOISE_COLOUR);
    const float lp = colour < 0.5f ? 0.98f * (0.5f - colour) / 0.5f : 0.0f;
    const float hp = colour > 0.5f ? 0.95f * (colour - 0.5f) / 0.5f : 0.0f;
    const float colour_gain = sqrtf((1.0f + lp) / (1.0f - lp)) / sqrtf(1.0f + hp * hp);
    const float duty = 1.0f - 0.9f * Test(T_NOISE_BURSTS);
    const float burst_gain = 1.0f / sqrtf(duty);
    for (size_t i = 0; i < size; ++i) {
      float x;
      if (p >= 1.0f) {
        x = Bipolar();
      } else {
        x = stmlib::Random::GetFloat() < p ? (Bipolar() > 0.0f ? amplitude : -amplitude) : 0.0f;
      }
      colour_state_ = (1.0f - lp) * x + lp * colour_state_;
      const float y = colour_state_ - hp * colour_previous_;
      colour_previous_ = colour_state_;
      x = y * colour_gain;
      burst_phase_ += increment;
      if (burst_phase_ >= 1.0f) burst_phase_ -= 1.0f;
      out[i] = burst_phase_ < duty ? x * burst_gain : 0.0f;
    }
    const float boost = powf(10.0f, 24.0f * Test(T_NOISE_PEAK) / 20.0f) - 1.0f;
    peak_.set_f_q<stmlib::FREQUENCY_ACCURATE>(std::min(0.45f, 4.0f * increment), 8.0f);
    const float makeup = 0.92f * Makeup(kDensityMakeup, density) *
        Makeup(kColourMakeup, colour) * Makeup(kPeakMakeup, Test(T_NOISE_PEAK));
    for (size_t i = 0; i < size; ++i) {
      out[i] = makeup * (out[i] + boost * peak_.Process<stmlib::FILTER_MODE_BAND_PASS_NORMALIZED>(out[i]));
    }
  }

  bool external_active() const {
    return Changed(T_EXTERNAL_DRIVE) || Changed(T_EXTERNAL_FOLD) ||
        Changed(T_EXTERNAL_OCTAVE) || Changed(T_EXTERNAL_SAW);
  }
  bool external_whitened() const { return Test(T_EXTERNAL_WHITENED) > 0.5f; }
  void WhitenedExternalMakeup(float* carrier, size_t size) const {
    const float g = powf(10.0f, kExternalWhitenedMakeupDb / 20.0f);
    for (size_t i = 0; i < size; ++i) carrier[i] *= g;
  }
  // The external carrier: driven (tanh), folded (a sine of it), with an
  // octave down (a flip-flop on its rising zero crossings, at its level),
  // and the internal saw at the note blended in at constant power. The level
  // kept: each shaping is followed by a gain that brings its RMS back to the
  // input's (followed over about 50 ms).
  void ProcessExternal(float increment, float internal_gain, float* carrier, size_t size) {
    const float drive = 1.0f + 19.0f * Test(T_EXTERNAL_DRIVE) * Test(T_EXTERNAL_DRIVE);
    const float fold = 4.0f * Test(T_EXTERNAL_FOLD);
    const float octave = Test(T_EXTERNAL_OCTAVE);
    const float blend = Test(T_EXTERNAL_SAW);
    const float follow = 1.0f - expf(-1.0f / (0.05f * sample_rate_));
    for (size_t i = 0; i < size; ++i) {
      const float x = carrier[i];
      external_rms_ += follow * (x * x - external_rms_);
      const float rms = sqrtf(external_rms_) + 1e-6f;
      float y = x;
      if (drive > 1.0f || fold > 0.0f) {
        const float u = x / rms * 0.5f;  // About 0.7 peak for a sine.
        y = tanhf(drive * u);
        if (fold > 0.0f) y = sinf(M_PI_F * 0.5f * (1.0f + fold) * y);
      }
      if (octave > 0.0f) {
        if (octave_armed_ && x > 0.1f * rms) {
          octave_flip_ = -octave_flip_;
          octave_armed_ = false;
        } else if (x < -0.1f * rms) {
          octave_armed_ = true;
        }
        octave_envelope_ += 0.01f * (fabsf(x) - octave_envelope_);
        y = y * (1.0f - octave) + octave * octave_flip_ * octave_envelope_ / rms * 0.8f;
      }
      shaped_[i] = y;
    }
    for (size_t i = 0; i < size; ++i) {
      shaped_rms_ += follow * (shaped_[i] * shaped_[i] - shaped_rms_);
      carrier[i] = shaped_[i] * sqrtf(external_rms_ / (shaped_rms_ + 1e-12f));
    }
    if (blend > 0.0f) {
      // A plain saw: PrototypeSaw at its defaults.
      float saw[kMaxBlock];
      external_saw_.Render(increment, saw, size);
      const float a = sqrtf(1.0f - blend);
      const float b = sqrtf(blend) * internal_gain;
      for (size_t i = 0; i < size; ++i) carrier[i] = a * carrier[i] + b * saw[i];
    }
  }

  bool string_active() const { return Test(T_STRING) > 0.5f; }
  // The talking string: a Karplus-Strong string at the note, plucked at each
  // syllable onset and each new note (half a semitone or more), at about the
  // saw's level when plucked.
  void RenderString(float note, float increment, float gain, float* out, size_t size) {
    const float period = std::min(float(kStringSize - 4), 1.0f / increment);
    const float t60 = 0.2f * powf(40.0f, Test(T_STRING_DECAY));
    const float feedback = powf(10.0f, -3.0f * period / (t60 * sample_rate_));
    const float brightness = Test(T_STRING_BRIGHTNESS);
    const float average = 0.5f * (1.0f - brightness);
    const float string_makeup = powf(10.0f, kStringMakeupDb / 20.0f);
    if (string_onsets_ != onsets_ || fabsf(note - string_last_note_) >= 0.5f) {
      string_onsets_ = onsets_;
      string_last_note_ = note;
      string_burst_ = static_cast<int32_t>(period);
    }
    for (size_t i = 0; i < size; ++i) {
      float read = string_write_ - period;
      if (read < 0.0f) read += kStringSize;
      const int32_t r0 = static_cast<int32_t>(read);
      const float frac = read - r0;
      const float a = string_[r0];
      const float b = string_[(r0 + 1) % kStringSize];
      const float c = string_[(r0 + kStringSize - 1) % kStringSize];
      const float delayed = a + frac * (b - a);
      // The loop's low-pass: averaging with the sample before.
      float y = feedback * ((1.0f - average) * delayed + average * c);
      if (string_burst_ > 0) {
        y += 1.5f * Bipolar();
        --string_burst_;
      }
      string_[string_write_] = y;
      string_write_ = (string_write_ + 1) % kStringSize;
      out[i] = gain * kSawRms * 0.8f * string_makeup * y;
    }
    float power = 0.0f;
    for (size_t i = 0; i < size; ++i) power += out[i] * out[i];
    string_power_ = power / size;
  }
  float string_power() const { return string_power_; }

  // On a pitched internal carrier, whatever its shape, before the choir's
  // saws join it: breath (noise in a burst once each period of the note, at
  // the carrier's power, mixed in at constant power), shimmer (a new random
  // level each period), fry (every other period quieter: a subharmonic) and
  // the period-synchronous random draw for jitter (see Note()).
  void Shape(float increment, float* carrier, size_t size) {
    const float breath = Test(T_BREATH);
    const float shimmer = Test(T_SHIMMER);
    const float fry = Test(T_FRY);
    const float jitter = Test(T_JITTER);
    const float breath_makeup = Makeup(kBreathMakeup, breath);
    const float quiet = 1.0f - 0.85f * fry;
    const float fry_makeup = 1.0f / sqrtf(0.5f * (1.0f + quiet * quiet));
    const float follow = 1.0f - expf(-1.0f / (0.02f * sample_rate_));
    const float under = Test(T_UNDER);
    const float under_makeup = 1.0f / sqrtf(1.0f + under * under);
    for (size_t i = 0; i < size; ++i) {
      // The octave under, a square at half the note, its edges band-limited
      // (polyBLEP, one sample late).
      float under_sample = under_next_;
      under_next_ = 0.0f;
      period_phase_ += increment;
      if (period_phase_ >= 1.0f) {
        period_phase_ -= 1.0f;
        ++period_count_;
        const float t = period_phase_ / increment;
        const float sign = (period_count_ & 1) ? -1.0f : 1.0f;
        const float step = sign - under_sign_;
        under_sample += step * 0.5f * t * t;
        under_next_ -= step * 0.5f * (1.0f - t) * (1.0f - t);
        under_sign_ = sign;
        float g = 1.0f + 0.6f * shimmer * Bipolar();
        if (period_count_ & 1) g *= 1.0f - 0.85f * fry;
        g *= fry_makeup;
        target_gain_ = g;
        jitter_ = 0.6f * jitter * jitter * Bipolar();
      }
      period_gain_ += 0.2f * (target_gain_ - period_gain_);
      float x = carrier[i];
      carrier_power_ += follow * (x * x - carrier_power_);
      under_next_ += under_sign_;
      if (shimmer > 0.0f || fry > 0.0f) x *= period_gain_;
      if (under > 0.0f) x = under_makeup * (x + under * sqrtf(carrier_power_) * under_sample);
      if (breath > 0.0f) {
        const float s = sinf(M_PI_F * period_phase_);
        const float envelope = s * s * s * s / 0.5229f;
        const float noise = Bipolar() * 1.7320508f * sqrtf(carrier_power_) * envelope;
        x = breath_makeup * (sqrtf(1.0f - breath) * x + sqrtf(breath) * noise);
      }
      carrier[i] = x;
    }
    if (jitter <= 0.0f) jitter_ = 0.0f;
  }
  bool shape_active() const {
    return Changed(T_BREATH) || Changed(T_SHIMMER) || Changed(T_FRY) || Changed(T_JITTER) ||
        Changed(T_UNDER);
  }

  // The packages, once a block before anything reads the effects: the
  // package on Timbre's side, from nothing within kPackageNoon of noon to its
  // amounts at the side's end, in proportion to the turn (the rough
  // package's fry only over the second half of it).
  void SetPackages(float timbre) {
    float* e = Effective();
    for (int t = 0; t < T_PACKAGE_CCW; ++t) e[t] = kTestDefaults[t];
    package_ = static_cast<int>(Test(timbre >= 0.5f ? T_PACKAGE_CW : T_PACKAGE_CCW) + 0.5f);
    const float d = std::max(0.0f, std::min(1.0f,
        (fabsf(timbre - 0.5f) - kPackageNoon) / (0.5f - kPackageNoon)));
    const float late = std::max(0.0f, 2.0f * d - 1.0f);
    switch (package_) {
      case PACKAGE_ROUGH:
        e[T_BREATH] = d * Test(T_ROUGH_BREATH);
        e[T_SHIMMER] = d * Test(T_ROUGH_SHIMMER);
        e[T_JITTER] = d * Test(T_ROUGH_JITTER);
        e[T_FRY] = late * Test(T_ROUGH_FRY);
        break;
      case PACKAGE_SUB:
        e[T_FRY] = d * Test(T_SUB_FRY);
        e[T_UNDER] = d * Test(T_SUB_UNDER);
        break;
      case PACKAGE_HUM:
        e[T_SMEAR] = d * Test(T_HUM_SMEAR);
        e[T_FRY] = d * Test(T_HUM_FRY);
        break;
      default:
        break;
    }
  }

  // The Timbre the zone itself gets: unchanged, unless the side has a
  // package and the zone's own effect is replaced (the default). Then the zone's neutral
  // place (the vocoder's is fully counter-clockwise), but in the choir
  // clockwise only up to where the digital effect begins, keeping the swarm,
  // the octaves and the phaser. The chords zone's Timbre picks the chord, so
  // it stays.
  float ZoneTimbre(float timbre, bool vocoder, bool choir, bool chords) const {
    if (package_ == PACKAGE_NONE || Test(T_ZONE_EFFECT) >= 0.5f || chords) return timbre;
    if (vocoder) return 0.0f;
    if (choir && timbre >= 0.5f) return std::min(timbre, kChoirDigitalStart);
    return 0.5f;
  }

  // The vocoder's settings no control reached.
  float sibilance() const { return 2.0f * Test(T_SIBILANCE); }
  float dispersion() const { return Test(T_DISPERSION); }
  float tone() const { return Test(T_TONE); }
  float smear() const { return Test(T_SMEAR); }

  // The syllable pluck: the main output struck at each onset (3 ms attack)
  // and decaying with a time constant from 2 s down to 50 ms.
  void Pluck(float* out, size_t size) {
    const float amount = Test(T_PLUCK);
    if (amount <= 0.0f) {
      pluck_onsets_ = onsets_;
      return;
    }
    if (pluck_onsets_ != onsets_) {
      pluck_onsets_ = onsets_;
      pluck_target_ = 1.0f;  // Attacking.
    }
    const float tau = 2.0f * powf(0.025f, amount) * sample_rate_;
    const float decay = expf(-1.0f / tau);
    const float attack = 1.0f - expf(-1.0f / (0.003f * sample_rate_));
    for (size_t i = 0; i < size; ++i) {
      if (pluck_target_ > 0.0f) {
        pluck_ += attack * (1.0f - pluck_);
        if (pluck_ >= 0.98f) pluck_target_ = 0.0f;
      } else {
        pluck_ *= decay;
      }
      out[i] *= pluck_;
    }
  }

  int onsets() const { return onsets_; }

 private:
  static const size_t kStringSize = 4096;
  static const size_t kMaxBlock = 64;

  float sample_rate_;
  PrototypeSaw saw_;
  stmlib::Svf peak_;
  float colour_state_, colour_previous_;
  float burst_phase_ = 0.0f;

  float period_phase_;
  uint32_t period_count_;
  float period_gain_, target_gain_;
  float jitter_;
  float carrier_power_;
  int package_;
  float under_sign_, under_next_;
  static constexpr float kPackageNoon = 0.04f;
  static constexpr float kChoirDigitalStart = 0.82f;  // Swarm::GetShape().

  float target_note_;
  float glided_;
  float vibrato_time_, vibrato_phase_, vibrato_reference_;

  float hp_b0_, hp_a1_, hp_a2_, hp_z1_, hp_z2_;
  float lp_coefficient_, lp_state_;
  float hop_power_[3];
  int hop_index_;
  float valley_rms_;
  int refractory_;
  int onsets_;
  int string_onsets_, pluck_onsets_, pitch_onsets_;
  int32_t latch_countdown_;
  float held_note_;
  float pluck_, pluck_target_;

  float string_[kStringSize];
  int32_t string_write_;
  int32_t string_burst_;
  float string_last_note_;
  float string_power_ = 0.0f;

  float external_rms_, shaped_rms_;
  float shaped_[kMaxBlock];
  float octave_flip_;
  bool octave_armed_;
  float octave_envelope_;
  PrototypeSaw external_saw_;
};

}  // namespace warps

#endif  // WARPS_DSP_HOLD_TIMBRE_PROTOTYPE_H_
