// Copyright 2026 Adam Pritchard.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
//
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Swarm: VOICE_MODEL_CHOIR's carrier and effects. Its variation is mirrored
// about noon (0.5), where the internal oscillator plays alone; each side ends
// in the digital effect, heaviest at the knob's end.
//
// Within kNoon of noon the internal oscillator plays alone, plain.
// Counter-clockwise of that, the internal oscillator alone:
// - 0.475 to 0: the digital effect rises.
// Clockwise of it, the swarm:
// - 0.525 to 0.7: unison saws join the internal oscillator, up to kUnison;
//   their detune spreads to +-kSpread cents and each drifts at random by up
//   to kDrift cents, towards a new target every 0.1 to 0.4 s;
// - 0.7 to 0.74: kOctave saws an octave up fade in (the subtler layer
//   first), and 0.74 to 0.78 kOctave an octave down, each layer at the power
//   of the whole unison group;
// - 0.78 to 0.82: the phaser fades in over the first fifth, then its feedback
//   rises to kMaxPhaserFeedback;
// - 0.82 to 1: the digital effect rises, and the phaser recedes to half its
//   mix and a third of its feedback.
// The sum is held at one voice's level (the voices are mostly
// uncorrelated). The saws are Oscillator's polyBLEP saws without its FM
// input, placed evenly in the spread at any count (golden-ratio places),
// rendered four at a time in registers, with Oscillator's low-pass once on
// their sum.
//
// The digital effect, over its amount (at most kMaxDigital, at the knob's
// ends): stutter (see Stutter()); from a tenth of the way the carrier's
// sample rate, from kCarrierRateTop down towards three times the carrier's
// frequency (reached at kCarrierRateCurve; held without anti-aliasing); from
// halfway the output's, from kOutputRateTop towards kOutputRateBottom on the
// square of its amount (held, then low-passed at half the rate, since the
// held samples' images above it are a harsh noise). At the full amount the
// choir "just kind of disappears" (Adam, 2026-11-09: the carrier's rate fell
// to twice its frequency and the output's to 2 kHz, the level 3 dB down and
// the spectral centroid halved): kMaxDigital stops short, at about 3.5 times
// the carrier's frequency and 5.8 kHz.
// Both rates are whole multiples of the carrier's frequency (see
// HarmonicRate()). The carrier's sample rate and the phaser act on the
// carrier; the output's sample rate and the stutter on the vocoder's output.

#ifndef WARPS_DSP_SWARM_H_
#define WARPS_DSP_SWARM_H_

#include <algorithm>
#include <cmath>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/utils/random.h"

#include "warps/dsp/lanes.h"
#include "warps/dsp/oscillator.h"

namespace warps {

// Sample and hold at a rate, without anti-aliasing.
class SampleAndHold {
 public:
  void Init() {
    phase_ = 0.0f;
    held_ = 0.0f;
  }

  // increment: the rate over the sample rate; 1 or more is no reduction.
  void Process(float* x, float increment, size_t size) {
    if (increment >= 1.0f) {
      return;
    }
    for (size_t i = 0; i < size; ++i) {
      phase_ += increment;
      if (phase_ >= 1.0f) {
        phase_ -= 1.0f;
        held_ = x[i];
      }
      x[i] = held_;
    }
  }

 private:
  float phase_;
  float held_;
};

class Swarm {
 public:
  Swarm() { }
  ~Swarm() { }

  static const int kUnison = 25;  // With the internal oscillator as the first.
  static const int kOctave = 4;   // In each of the octave-up and -down layers.
  static const int kSaws = kUnison - 1 + 2 * kOctave;
  static_assert(kSaws % 4 == 0, "the swarm renders four saws at a time");
  static const int kStutterSize = 3200;  // The longest slice: 100 ms.
  // Either side of noon, one plain saw: Timbre's neutral position.
  static constexpr float kNoon = 0.025f;

  // The swarm and its effects at a variation.
  struct Shape {
    float count;   // Unison voices sounding, 1 to kUnison, the last fading.
    float spread;  // Cents either side.
    float drift;   // Cents of random drift.
    float up;      // The octave-up layer, 0 to 1: its power against the unison's.
    float down;    // The octave-down layer, likewise.
    float phaser;  // The phaser's mix, 0 (dry) to 1 (dry and wet equal).
    float phaser_feedback;
    float carrier_amount;  // The carrier's sample-rate reduction, 0 to 1.
    float output_amount;   // The output's, likewise.
    float stutter;         // 0 to 1.
  };

  static Shape GetShape(float variation) {
    const float v = variation;
    const bool clockwise = v >= 0.5f;
    Shape s;
    float join = Clamp((v - 0.5f - kNoon) / (0.2f - kNoon));
    s.count = 1.0f + (kUnison - 1) * join;
    s.spread = kSpread * join;
    s.drift = kDrift * join;
    s.up = Clamp((v - 0.7f) / 0.04f);
    s.down = Clamp((v - 0.74f) / 0.04f);
    float digital = kMaxDigital *
        (clockwise ? Clamp((v - 0.82f) / 0.18f)
            : Clamp((0.5f - kNoon - v) / (0.5f - kNoon)));
    float phaser = clockwise ? Clamp((v - 0.78f) / 0.04f) : 0.0f;
    s.phaser = std::min(1.0f, phaser / 0.2f) * (1.0f - 0.5f * digital);
    s.phaser_feedback = kMaxPhaserFeedback * Clamp((phaser - 0.2f) / 0.8f) *
        (1.0f - 2.0f / 3.0f * digital);
    s.stutter = digital;
    s.carrier_amount = Clamp((digital - 0.1f) / 0.9f);
    s.output_amount = Clamp((digital - 0.5f) / 0.5f);
    return s;
  }

  void Init(float sample_rate) {
    sample_rate_ = sample_rate;
    for (int32_t i = 0; i < kSaws; ++i) {
      Saw& saw = saws_[i];
      saw.phase = stmlib::Random::GetFloat();  // Free-running, as supersaws are.
      saw.next_sample = 0.0f;
      // Golden-ratio places: evenly spread whatever the count. Each octave
      // layer is placed the same way.
      int32_t n = i < kUnison - 1 ? i + 1 : (i - (kUnison - 1)) % kOctave + 1;
      float golden = n * 0.618034f;
      saw.place = 2.0f * (golden - static_cast<int32_t>(golden)) - 1.0f;
      saw.drift = saw.drift_target = 0.0f;
      saw.drift_countdown = i * 10;
    }
    // Oscillator's kSawCornerHz.
    lp_coefficient_ = 1.0f - expf(-2.0f * M_PI_F * 5450.0f / sample_rate);
    lp_state_ = 0.0f;
    carrier_hold_.Init();
    output_hold_.Init();
    output_filter_.Init();
    output_reducing_ = false;
    carrier_rate_ = output_rate_ = sample_rate;
    std::fill(&phaser_state_[0], &phaser_state_[kPhaserStages], 0.0f);
    phaser_feedback_state_ = phaser_phase_ = 0.0f;
    phaser_dry_power_ = phaser_mix_power_ = 0.0f;
    phaser_gain_ = 1.0f;
    std::fill(&stutter_buffers_[0][0], &stutter_buffers_[0][0] + 2 * kStutterSize, 0.0f);
    stutter_capture_ = stutter_buffers_[0];
    stutter_loop_ = stutter_buffers_[1];
    stutter_length_ = stutter_loop_length_ = kStutterSize;
    stutter_position_ = 0;
    stutter_was_repeating_ = stutter_repeating_ = stutter_next_repeating_ = false;
    std::fill(&ensemble_buffer_[0], &ensemble_buffer_[kEnsembleSize], 0);
    ensemble_write_ = 0;
    for (int32_t v = 0; v < kEnsembleVoices; ++v) {
      ensemble_phase_[v] = static_cast<float>(v) / kEnsembleVoices;
    }
  }

  // An external carrier's stand-in for the swarm, whose saws only the
  // internal oscillator has: kEnsembleVoices copies of it from a delay line,
  // each delay swept by a slow sine of its own (kEnsembleHz), so that each
  // copy's pitch swings to either side by up to the swarm's spread (to
  // kEnsembleMaxSweep samples), mixed in as the unison's saws join (Shape::
  // count), at constant power.
  void Ensemble(const Shape& s, float* carrier, size_t size) {
    const float wet = Clamp((s.count - 1.0f) / (kUnison - 1));
    const float block = static_cast<float>(size);
    float start[kEnsembleVoices], step[kEnsembleVoices];
    if (wet > 0.0f) {
      const float ratio = stmlib::SemitonesToRatio(s.spread / 100.0f) - 1.0f;
      for (int32_t v = 0; v < kEnsembleVoices; ++v) {
        const float hz = kEnsembleHz[v];
        const float sweep = std::min(kEnsembleMaxSweep,
            ratio / (2.0f * M_PI_F * hz) * sample_rate_);
        const float before = ensemble_phase_[v];
        float after = before + hz * block / sample_rate_;
        if (after >= 1.0f) after -= 1.0f;
        ensemble_phase_[v] = after;
        start[v] = kEnsembleDelay + sweep * sinf(2.0f * M_PI_F * before);
        step[v] = (kEnsembleDelay + sweep * sinf(2.0f * M_PI_F * after) - start[v]) / block;
      }
    }
    const float norm = 1.0f / sqrtf(1.0f + wet * wet * kEnsembleVoices);
    for (size_t i = 0; i < size; ++i) {
      const float x = carrier[i];
      ensemble_buffer_[ensemble_write_] = static_cast<int16_t>(
          std::max(-32767.0f, std::min(32767.0f, x * 32767.0f)));
      if (wet > 0.0f) {
        float sum = 0.0f;
        for (int32_t v = 0; v < kEnsembleVoices; ++v) {
          const float delay = start[v] + step[v] * static_cast<float>(i);
          const int32_t whole = static_cast<int32_t>(delay);
          const float fraction = delay - static_cast<float>(whole);
          const int32_t a = (ensemble_write_ - whole + kEnsembleSize) & (kEnsembleSize - 1);
          const int32_t b = (a - 1 + kEnsembleSize) & (kEnsembleSize - 1);
          sum += ensemble_buffer_[a] + fraction * (ensemble_buffer_[b] - ensemble_buffer_[a]);
        }
        carrier[i] = (x + wet * sum * (1.0f / 32767.0f)) * norm;
      }
      ensemble_write_ = (ensemble_write_ + 1) & (kEnsembleSize - 1);
    }
  }

  // carrier holds the internal carrier at note, at carrier_gain: adds the
  // swarm's saws, holds the sum at one voice's level,
  // then applies the carrier's effects (ProcessCarrier()). sum: a scratch
  // buffer of size samples.
  void RenderCarrier(
      const Shape& s,
      const Oscillator& oscillator,
      float note,
      float carrier_gain,
      bool periodic,
      float* carrier,
      float* sum,
      size_t size) {
    // The unison group's power (the internal oscillator is 1), then the
    // octave layers' saws at gains that give each layer that power.
    float unison_power = 1.0f;
    for (int32_t k = 0; k < kUnison - 1; ++k) {
      float g = Clamp(s.count - 1.0f - k);
      unison_power += g * g;
    }
    const float layer_gain = sqrtf(unison_power / kOctave);
    float total = unison_power;
    float increments[kSaws];
    float gains[kSaws];
    for (int32_t k = 0; k < kSaws; ++k) {
      Saw& saw = saws_[k];
      if (--saw.drift_countdown <= 0) {
        // 0.1 to 0.4 s, in 20-sample blocks at 32 kHz.
        saw.drift_countdown = 160 + stmlib::Random::GetWord() % 480;
        saw.drift_target = stmlib::Random::GetFloat() * 2.0f - 1.0f;
      }
      saw.drift += 0.01f * (saw.drift_target - saw.drift);
      float offset = 0.01f * (s.spread * saw.place + s.drift * saw.drift);
      if (k < kUnison - 1) {
        gains[k] = Clamp(s.count - 1.0f - k);
      } else {
        bool up = k - (kUnison - 1) < kOctave;
        gains[k] = (up ? s.up : s.down) * layer_gain;
        total += gains[k] * gains[k];
        offset += up ? 12.0f : -12.0f;
      }
      increments[k] = oscillator.midi_to_increment(note + offset);
    }
    // Four saws at a time, in registers, summed into one buffer; groups with
    // no saw sounding are skipped (their phases stand still).
    std::fill(&sum[0], &sum[size], 0.0f);
    for (int32_t group = 0; group < kSaws; group += 4) {
      if (gains[group] + gains[group + 1] + gains[group + 2] + gains[group + 3] <= 0.0f) {
        continue;
      }
      float phase[4], next_sample[4];
      for (int32_t j = 0; j < 4; ++j) {
        phase[j] = saws_[group + j].phase;
        next_sample[j] = saws_[group + j].next_sample;
      }
      const float* increment = &increments[group];
      const float* gain = &gains[group];
#if WARPS_LANES
      const lanes::F4 gain_0 = lanes::Dup(gain[0]), gain_1 = lanes::Dup(gain[1]);
      const lanes::F4 gain_2 = lanes::Dup(gain[2]), gain_3 = lanes::Dup(gain[3]);
      for (size_t start = 0; start < size; start += lanes::kMaxSawsSize) {
        const size_t count = std::min(size - start, lanes::kMaxSawsSize);
        alignas(8) float saws[4 * lanes::kMaxSawsSize];
        lanes::RenderSaws(phase, next_sample, increment, saws, count);
        size_t i = 0;
        for (; i + 4 <= count; i += 4) {
          using namespace lanes;
          // Saw by saw, for four samples at once: each sample's sum in the
          // saws' order.
          F4 saw[4];
          LoadAcross(saws + 4 * i, saw);
          F4 out = Load(sum + start + i);
          out = MulAdd(out, saw[0], gain_0);
          out = MulAdd(out, saw[1], gain_1);
          out = MulAdd(out, saw[2], gain_2);
          out = MulAdd(out, saw[3], gain_3);
          Store(sum + start + i, out);
        }
        for (; i < count; ++i) {
          for (int32_t j = 0; j < 4; ++j) sum[start + i] += saws[4 * i + j] * gain[j];
        }
      }
#else
      for (size_t i = 0; i < size; ++i) {
        float out = sum[i];
        for (int32_t j = 0; j < 4; ++j) {
          float this_sample = next_sample[j];
          next_sample[j] = 0.0f;
          phase[j] += increment[j];
          if (phase[j] >= 1.0f) {
            phase[j] -= 1.0f;
            float t = phase[j] / increment[j];
            this_sample -= 0.5f * t * t;
            next_sample[j] += 0.5f * (1.0f - t) * (1.0f - t);
          }
          next_sample[j] += phase[j];
          out += (this_sample * 2.0f - 1.0f) * gain[j];
        }
        sum[i] = out;
      }
#endif
      for (int32_t j = 0; j < 4; ++j) {
        saws_[group + j].phase = phase[j];
        saws_[group + j].next_sample = next_sample[j];
      }
    }
    // Oscillator's low-pass, once on the sum (it is linear).
    const float scale = 1.0f / sqrtf(total);
    float lp = lp_state_;
    for (size_t i = 0; i < size; ++i) {
      lp += lp_coefficient_ * (sum[i] - lp);
      carrier[i] = (carrier[i] + lp * carrier_gain) * scale;
    }
    lp_state_ = lp;

    ProcessCarrier(s, oscillator, note, periodic, carrier, size);
  }

  // The carrier's effects without the swarm (an external carrier's too): its
  // sample-rate reduction (only to a periodic carrier: held noise is only
  // louder, darker noise) and the phaser.
  void ProcessCarrier(
      const Shape& s,
      const Oscillator& oscillator,
      float note,
      bool periodic,
      float* carrier,
      size_t size) {
    ReduceCarrierRate(s, oscillator, note, periodic, carrier, size);
    if (s.phaser > 0.0f) {
      Phaser(carrier, s.phaser, s.phaser_feedback, size);
    } else {
      std::fill(&phaser_state_[0], &phaser_state_[kPhaserStages], 0.0f);
      phaser_feedback_state_ = 0.0f;
    }
  }

  // The carrier's sample-rate reduction alone (the formant filter's dirty end
  // uses it without the swarm).
  void ReduceCarrierRate(
      const Shape& s,
      const Oscillator& oscillator,
      float note,
      bool periodic,
      float* carrier,
      size_t size) {
    carrier_rate_ = sample_rate_;
    if (periodic && s.carrier_amount > 0.0f) {
      // Down towards three times the carrier's frequency, exponentially.
      float carrier_hz = oscillator.midi_to_increment(note) * sample_rate_;
      float top = std::max(3.0f, kCarrierRateTop / carrier_hz);
      carrier_rate_ = HarmonicRate(
          carrier_hz * top * powf(3.0f / top, s.carrier_amount / kCarrierRateCurve),
          carrier_hz);
    }
    carrier_hold_.Process(carrier, carrier_rate_ / sample_rate_, size);
  }

  // The vocoder's output, with the carrier at note: the output's sample-rate
  // reduction, then the stutter.
  void ProcessOutput(
      const Shape& s,
      const Oscillator& oscillator,
      float note,
      float* out,
      size_t size) {
    float carrier_hz = oscillator.midi_to_increment(note) * sample_rate_;
    output_rate_ = sample_rate_;
    if (s.output_amount > 0.0f) {
      // The hold and the filter start from where they last stopped, a click:
      // their first samples fade in from the output as it was.
      const size_t fade = output_reducing_ ? 0 : std::min<size_t>(size, kOutputFade);
      std::copy(out, out + fade, output_dry_);
      output_rate_ = HarmonicRate(
          kOutputRateTop * powf(kOutputRateBottom / kOutputRateTop,
                                s.output_amount * s.output_amount),
          carrier_hz);
      output_hold_.Process(out, output_rate_ / sample_rate_, size);
      output_filter_.set_f_q<stmlib::FREQUENCY_FAST>(0.5f * output_rate_ / sample_rate_, 0.707f);
      for (size_t i = 0; i < size; ++i) {
        out[i] = output_filter_.Process<stmlib::FILTER_MODE_LOW_PASS>(out[i]);
      }
      for (size_t i = 0; i < fade; ++i) {
        const float wet = static_cast<float>(i + 1) / fade;
        out[i] = output_dry_[i] + wet * (out[i] - output_dry_[i]);
      }
    }
    output_reducing_ = s.output_amount > 0.0f;
    Stutter(out, s.stutter, sample_rate_ / carrier_hz, size);
  }

  // The sample rates as held (the sample rate itself when not reduced), and
  // the stutter's slice.
  inline float carrier_rate() const { return carrier_rate_; }
  inline float output_rate() const { return output_rate_; }
  inline int32_t stutter_length() const { return stutter_length_; }
  inline bool stutter_repeating() const { return stutter_repeating_; }

 private:
  // One saw: Oscillator's polyBLEP saw without its FM input.
  struct Saw {
    float phase;
    float next_sample;
    float place;         // -1 to 1 in the spread.
    float drift;         // -1 to 1, towards drift_target.
    float drift_target;
    int32_t drift_countdown;  // Blocks until the next target.
  };

  static const int kPhaserStages = 6;
  static const int kStutterFade = 64;  // 2 ms.
  static const int kOutputFade = 20;   // The audio block.
  static constexpr float kSpread = 60.0f;
  static constexpr float kDrift = 15.0f;
  static constexpr float kMaxPhaserFeedback = 0.75f;
  static constexpr float kMaxDigital = 0.85f;
  static constexpr float kCarrierRateTop = 8000.0f;
  static constexpr float kCarrierRateCurve = 0.88f;
  static constexpr float kOutputRateTop = 16000.0f;
  static constexpr float kOutputRateBottom = 2000.0f;

  static inline float Clamp(float x) {
    return std::max(0.0f, std::min(1.0f, x));
  }

  // A sample-and-hold rate rounded to a whole multiple of the carrier's
  // frequency (at least 2), so that every alias lands on one of its
  // harmonics: free rates fold the harmonics into an inharmonic series,
  // heard as a lower pitch (from about 13 kHz on the output, 500 Hz on the
  // carrier).
  static inline float HarmonicRate(float rate, float carrier_hz) {
    return carrier_hz * std::max(2.0f, floorf(rate / carrier_hz + 0.5f));
  }

  void Phaser(float* x, float amount, float feedback, size_t size) {
    // Six first-order allpass stages at one corner frequency, swept from
    // 200 Hz to 4 kHz (exponentially) by a 0.25 Hz sine, once a block; the
    // last stage's output fed back to the first's input. Mixed with the dry
    // signal at constant power, equal at amount 1, then held at the dry
    // signal's power (both tracked over about 30 ms): the feedback's
    // resonant peaks make the mix's level depend on where the carrier's
    // harmonics fall, which a fixed gain cannot match (one saw held at two
    // or three times its frequency came out up to 3.4 dB louder than the
    // swarm). The vocoder's output still came out louder with the phaser, by
    // about 0.5 dB at no feedback and 1.9 dB at 0.75 (on one saw and on the
    // swarm), which 0.5 + 2.5 * feedback^2 dB undoes.
    phaser_phase_ += 0.25f * size / sample_rate_;
    if (phaser_phase_ >= 1.0f) {
      phaser_phase_ -= 1.0f;
    }
    float sweep = 0.5f - 0.5f * cosf(2.0f * M_PI_F * phaser_phase_);
    float corner = 200.0f * exp2f(4.3219f * sweep);
    float t = tanf(M_PI_F * corner / sample_rate_);
    const float a = (t - 1.0f) / (t + 1.0f);
    const float dry = cosf(0.25f * M_PI_F * amount);
    const float wet = sinf(0.25f * M_PI_F * amount);
    float last = phaser_feedback_state_;
    float dry_power = 0.0f;
    float mix_power = 0.0f;
    for (size_t i = 0; i < size; ++i) {
      float y = x[i] + feedback * last;
      for (int32_t k = 0; k < kPhaserStages; ++k) {
        float out = a * y + phaser_state_[k];
        phaser_state_[k] = y - a * out;
        y = out;
      }
      last = y;
      dry_power += x[i] * x[i];
      x[i] = dry * x[i] + wet * y;
      mix_power += x[i] * x[i];
    }
    phaser_feedback_state_ = last;
    phaser_dry_power_ += 0.05f * (dry_power - phaser_dry_power_);
    phaser_mix_power_ += 0.05f * (mix_power - phaser_mix_power_);
    float gain = sqrtf(phaser_dry_power_ / std::max(phaser_mix_power_, 1.0e-12f));
    gain = std::max(0.1f, std::min(10.0f, gain)) *
        exp2f(-amount * (0.5f + 2.5f * feedback * feedback) / 6.0206f);
    const float step = (gain - phaser_gain_) / size;
    for (size_t i = 0; i < size; ++i) {
      phaser_gain_ += step;
      x[i] *= phaser_gain_;
    }
  }

  void Stutter(float* x, float amount, float period, size_t size) {
    // The output is captured in slices, each a whole number of the carrier's
    // periods long so that repeats stay in tune: from kStutterSize at amount
    // 0 to one period at 1 (exponentially). At each slice's start, with
    // probability amount squared (so repeats stay rare at small amounts), the
    // slice repeats a captured one: the slice just heard if it was live, else
    // (one time in four) the slice captured meanwhile, or the same again.
    // Each repeat fades in and out over kStutterFade samples (at most a
    // quarter of it), crossfading with the live output where a live slice is
    // next to it.
    for (size_t i = 0; i < size; ++i) {
      if (stutter_position_ >= stutter_length_) {
        int32_t captured_length = stutter_length_;
        stutter_was_repeating_ = stutter_repeating_;
        stutter_repeating_ = stutter_next_repeating_;
        if (stutter_repeating_) {
          if (!stutter_was_repeating_ || stmlib::Random::GetFloat() < 0.25f) {
            std::swap(stutter_loop_, stutter_capture_);
            stutter_loop_length_ = captured_length;
          }
          stutter_length_ = stutter_loop_length_;
        } else {
          float target = kStutterSize * powf(period / kStutterSize, amount);
          int32_t periods = static_cast<int32_t>(target / period + 0.5f);
          int32_t most = static_cast<int32_t>(kStutterSize / period);
          periods = std::max<int32_t>(1, periods < most ? periods : most);
          int32_t length = static_cast<int32_t>(periods * period + 0.5f);
          stutter_length_ = length < kStutterSize ? length : kStutterSize;
        }
        stutter_next_repeating_ = stmlib::Random::GetFloat() < amount * amount;
        stutter_position_ = 0;
      }
      const int32_t position = stutter_position_++;
      const float live = x[i];
      stutter_capture_[position] = live;
      if (!stutter_repeating_) {
        continue;
      }
      const int32_t quarter = stutter_length_ / 4;
      const int32_t fade = quarter < kStutterFade ? quarter : kStutterFade;
      float repeat_gain = 1.0f;
      float live_gain = 0.0f;
      if (position < fade) {
        repeat_gain = static_cast<float>(position) / fade;
        live_gain = stutter_was_repeating_ ? 0.0f : 1.0f - repeat_gain;
      } else if (position >= stutter_length_ - fade) {
        repeat_gain = static_cast<float>(stutter_length_ - position) / fade;
        live_gain = stutter_next_repeating_ ? 0.0f : 1.0f - repeat_gain;
      }
      // The fades' linear ramps lose 4 / 3 * fade / length of the repeat's
      // power (1.8 dB at the shortest slices); undone.
      const float level = 1.0f / sqrtf(1.0f - 4.0f / 3.0f * fade / stutter_length_);
      x[i] = repeat_gain * level * stutter_loop_[position] + live_gain * live;
    }
  }

  float sample_rate_;
  Saw saws_[kSaws];
  float lp_coefficient_;
  float lp_state_;

  SampleAndHold carrier_hold_;
  SampleAndHold output_hold_;
  stmlib::Svf output_filter_;
  bool output_reducing_;
  float output_dry_[kOutputFade];
  float carrier_rate_;  // Hz, as held.
  float output_rate_;

  float phaser_state_[kPhaserStages];
  float phaser_feedback_state_;
  float phaser_phase_;
  float phaser_dry_power_;  // Per block, tracked.
  float phaser_mix_power_;
  float phaser_gain_;

  float stutter_buffers_[2][kStutterSize];
  float* stutter_capture_;
  float* stutter_loop_;
  int32_t stutter_length_;  // This slice's, in samples.
  int32_t stutter_loop_length_;
  int32_t stutter_position_;  // In this slice.
  bool stutter_was_repeating_;
  bool stutter_repeating_;
  bool stutter_next_repeating_;

  // The ensemble (Ensemble()): 1024 samples, 32 ms; each voice's delay
  // kEnsembleDelay give or take its sweep.
  static const int32_t kEnsembleVoices = 4;
  static const int32_t kEnsembleSize = 1024;
  static constexpr float kEnsembleDelay = 400.0f;
  static constexpr float kEnsembleMaxSweep = 360.0f;
  static constexpr float kEnsembleHz[kEnsembleVoices] = { 0.31f, 0.47f, 0.63f, 0.83f };
  int16_t ensemble_buffer_[kEnsembleSize];
  int32_t ensemble_write_;
  float ensemble_phase_[kEnsembleVoices];  // Of each sweep, 0 to 1.

  DISALLOW_COPY_AND_ASSIGN(Swarm);
};

}  // namespace warps

#endif  // WARPS_DSP_SWARM_H_
