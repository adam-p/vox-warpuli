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
// The formant filter's voice (VOICE_MODEL_FORMANT_FILTER): two resonators at
// the voice's first two formants, F1 and F2 (which LpcVocoder finds), in place
// of its whole envelope, and the effects that Modulator's Timbre brings in
// (FormantEffect, each 0 for none to 1, but for the subharmonic's shape and
// octave), in this order.
//
// Once per sub-block, on F1 and F2:
// FORMANT_SMEAR: slowed (a one-pole low-pass on their frequencies), 20 ms
//   to 4 s.
// FORMANT_STEPPED: sampled and held, 30 to 300 ms.
// FORMANT_GRID: on a grid of 8 to 1 steps an octave.
// FORMANT_BIT_ERRORS: 0.5 to 20 times a second, F1 or F2 at a random
//   frequency in its range for 30 ms (or one step, if longer).
// FORMANT_OVERTONES: F1 snaps to a harmonic of the note (the second or
//   higher) over the first half, F2 over the second, each one's Q rising 56%
//   of the way (in log) to the Q at which its band is a tenth of the note's
//   frequency wide, and each raised (F1 3 dB, F2 9 dB). A formant keeps its
//   harmonic until it is kHarmonicHysteresis harmonics away.
// FORMANT_HARMONIC_JUMPS: each formant moves up one harmonic of the note on
//   random bits, 6 to 60 baud.
//
// Every sample: the resonators, each two state-variable band-passes in series
// (peak gain 1, falling 12 dB an octave away), whose band states saturate
// while there is resonator drive,
// weighted by the envelope's height at each formant (the gains are the
// pre-emphasized envelope's: de-emphasized after), held at the power of the
// vocoder's own voice (20 ms averages, within +-kLevelerMax, the gain updated
// every kGainUpdateSamples as the drives' are); then:
// FORMANT_RESONATOR_DRIVE: the resonators' input from -18 to +36 dB over its
//   running level (about 100 ms, no more than 20 dB under its recent peak),
//   F2's drive half F1's in dB, and F1's Q up to six times.
// FORMANT_SINES: crossfaded at equal power to sines at F1 and F2 (F2's at
//   0.7 of its weight), de-emphasized as the resonators and held at the
//   vocoder's power.
// FORMANT_PLUCKS: at each onset of a voiced frame (its level 6 dB over the
//   recent valley, or F1 or F2 more than a fifth from the last pluck's; then
//   none for about 100 ms), two decaying sines at the harmonics of the note
//   nearest F1 and F2 (F2's at half the level), which keep their harmonic
//   numbers as the note moves; decay 60 to 720 ms, the level up to 1.5 times
//   the voice's recent peak.
// FORMANT_SUBHARMONIC: a tone an octave below the note (two with
//   FORMANT_SUB_TWO_OCTAVES), a sine or a band-limited square
//   (FORMANT_SUB_SQUARE: an octave pedal's divide-down), at the voice's level
//   (the vocoder's power, 20 ms), up to 3 dB over it, and only while the
//   frame played is voiced: it fades out over about 10 ms for consonants and
//   noise (under an s it had been only about 9 dB quieter than under a
//   vowel).
// FORMANT_OUTPUT_DRIVE: a soft clipper, -12 to +36 dB over the running level
//   of its input, then brought back to that level; past
//   kOutputLowPassOpenDb of drive, a low-pass after it (two poles), closing
//   to kOutputLowPassClosedHz at kOutputLowPassClosedDb: the clipping's hiss
//   in the top octaves (at +36 dB, 4 to 8 kHz rose 16 dB and 8 to 16 kHz
//   24 dB against the vocoder's share of the power, "ear-splittingly loud",
//   Adam, 2026-12-01).
//
// The amounts given to Tune() take effect at the next Hop(), where everything
// that depends on them alone is worked out, so that Tune() and Process() call
// no library transcendentals (the CPU model put those, every sub-block, at
// about a fifth of the CPU).

#ifndef WARPS_DSP_FORMANT_FILTER_H_
#define WARPS_DSP_FORMANT_FILTER_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/units.h"

// Beside this file, not "warps/dsp/...", as lpc_vocoder.h includes this one.
#include "log2.h"

namespace warps {

enum FormantEffect {
  FORMANT_SMEAR,
  FORMANT_STEPPED,
  FORMANT_GRID,
  FORMANT_BIT_ERRORS,
  FORMANT_OVERTONES,
  FORMANT_HARMONIC_JUMPS,
  FORMANT_RESONATOR_DRIVE,
  FORMANT_SINES,
  FORMANT_PLUCKS,
  FORMANT_OUTPUT_DRIVE,
  FORMANT_SUBHARMONIC,
  // Not amounts: 1 for a square, 0 for a sine; 1 for two octaves down, 0
  // for one.
  FORMANT_SUB_SQUARE,
  FORMANT_SUB_TWO_OCTAVES,
  FORMANT_EFFECT_LAST
};

class FormantFilter {
 public:
  // block_size: the samples between calls to Tune().
  void Init(float sample_rate, int block_size) {
    sample_rate_ = sample_rate;
    inverse_sample_rate_ = 1.0f / sample_rate;
    block_seconds_ = block_size / sample_rate;
    std::fill(requested_, requested_ + FORMANT_EFFECT_LAST, 0.0f);
    std::fill(effects_, effects_ + FORMANT_EFFECT_LAST, 0.0f);
    ApplyEffects();
    note_hz_ = 200.0f;
    random_state_ = 1;
    for (int i = 0; i < 2; ++i) {
      const float hz = i == 0 ? 500.0f : 1500.0f;
      for (int j = 0; j < 2; ++j) resonator_[i][j] = Resonator();
      resonator_[i][0].set_f_q(hz * inverse_sample_rate_, 3.0f);
      resonator_[i][1].set(resonator_[i][0]);
      gain_[i] = 0.0f;
      q_[i] = 1.0f;
      played_hz_[i] = hz;
      smeared_hz_[i] = hz;
      held_hz_[i] = hz;
      harmonic_[i] = 0.0f;
      jump_bit_[i] = 0;
      sine_[i].Reset();
      sine_gain_[i] = 0.0f;
      pluck_[i].Reset();
      pluck_formant_hz_[i] = hz;
      pluck_harmonic_[i] = 1.0f;
      pluck_hz_[i] = 0.0f;
      pluck_amplitude_[i] = 0.0f;
    }
    sub_phase_ = sub_increment_ = sub_gain_ = 0.0f;
    sub_voiced_ = false;
    sub_voicing_ = 0.0f;
    hold_countdown_ = 0.0f;
    error_formant_ = 0;
    error_hz_ = error_left_ = 0.0f;
    jump_phase_ = 0.0f;
    drive_power_ = drive_peak_ = 0.0f;
    de_emphasis_state_ = 0.0f;
    formant_power_ = vocoder_power_ = 0.0f;
    leveler_ = 1.0f;
    sine_de_emphasis_state_ = sine_power_ = 0.0f;
    valley_rms_ = 0.0f;
    refractory_ = 0;
    voice_peak_ = 0.0f;
    output_power_ = output_peak_ = clipped_power_ = 0.0f;
    leveler_average_ = 1.0f / (0.02f * sample_rate);
    update_countdown_ = 0;
    state_scale_[0] = state_scale_[1] = 1.0f;
    sine_leveler_ = 0.0f;
    pluck_gain_ = 0.0f;
    makeup_ = 1.0f;
    output_low_pass_on_ = false;
    output_low_pass_coefficient_ = 1.0f;
    output_low_pass_[0] = output_low_pass_[1] = 0.0f;
    UpdateGains();
  }

  // At a hop boundary: the effects' amounts last given to Tune() take
  // effect, and the frame just adopted is checked for a pluck's onset.
  void Hop(float rms, bool voiced, const float* formant_hz) {
    if (!std::equal(requested_, requested_ + FORMANT_EFFECT_LAST, effects_)) ApplyEffects();
    sub_voiced_ = voiced;
    if (refractory_ > 0) --refractory_;
    valley_rms_ = std::min(rms, valley_rms_ * kValleyRise + 1e-6f);
    bool moved = false;
    for (int i = 0; i < 2; ++i) {
      moved = moved || fabsf(Log2(formant_hz[i] / pluck_formant_hz_[i])) > kPluckVowelMove;
    }
    if (effects_[FORMANT_PLUCKS] > 0.0f && voiced && rms > kPluckMinRms &&
        (rms > kPluckRise * valley_rms_ || moved) && refractory_ == 0) {
      refractory_ = kPluckRefractoryHops;
      valley_rms_ = rms;
      for (int i = 0; i < 2; ++i) {
        pluck_formant_hz_[i] = formant_hz[i];
        pluck_harmonic_[i] = std::max(1.0f, roundf(formant_hz[i] / note_hz_));
        pluck_[i].Reset();
        pluck_amplitude_[i] = i == 0 ? 1.0f : 0.5f;
      }
    }
  }

  // Once per sub-block: the formants found (hz, amplitude: the envelope's
  // height at each), the note, and the effects' amounts (taken at the next
  // Hop()).
  void Tune(const float* formant_hz, const float* amplitude, float note_hz,
            const float* effects) {
    std::copy(effects, effects + FORMANT_EFFECT_LAST, requested_);
    note_hz_ = note_hz;
    const float inverse_note_hz = 1.0f / note_hz;
    sub_increment_ = note_hz * (effects_[FORMANT_SUB_TWO_OCTAVES] > 0.5f ? 0.25f : 0.5f) *
        inverse_sample_rate_;
    float f[2] = { formant_hz[0], formant_hz[1] };
    float g[2] = { amplitude[0], amplitude[1] };
    float q[2] = { 3.0f, 4.0f };

    for (int i = 0; i < 2; ++i) {
      smeared_hz_[i] += smear_coefficient_ * (f[i] - smeared_hz_[i]);
      f[i] = smeared_hz_[i];
    }

    if (effects_[FORMANT_STEPPED] > 0.0f) {
      hold_countdown_ -= block_seconds_;
      if (hold_countdown_ <= 0.0f) {
        hold_countdown_ = hold_seconds_;
        std::copy(f, f + 2, held_hz_);
      }
      std::copy(held_hz_, held_hz_ + 2, f);
    } else {
      hold_countdown_ = 0.0f;
    }

    if (effects_[FORMANT_GRID] > 0.0f) {
      for (int i = 0; i < 2; ++i) {
        const float step = roundf(grid_steps_ * Log2(f[i] * (1.0f / kGridBaseHz)));
        f[i] = kGridBaseHz * Pow2(step * inverse_grid_steps_);
      }
    }

    if (error_left_ > 0.0f) {
      error_left_ -= block_seconds_;
      f[error_formant_] = error_hz_;
    } else if (Random() < error_probability_) {
      // F1 from 200 Hz to 1.1 kHz, F2 from 600 Hz to 3.2 kHz.
      error_formant_ = Random() < 0.5f ? 0 : 1;
      error_hz_ = error_formant_ == 0 ? 200.0f * Pow2(2.4594f * Random())
                                      : 600.0f * Pow2(2.4150f * Random());
      error_left_ = effects_[FORMANT_STEPPED] > 0.0f ? std::max(0.03f, hold_seconds_) : 0.03f;
    }

    for (int i = 0; i < 2; ++i) {
      const float snap = overtone_snap_[i];
      if (snap <= 0.0f) continue;
      const float ratio = f[i] * inverse_note_hz;
      if (fabsf(ratio - harmonic_[i]) > kHarmonicHysteresis) harmonic_[i] = roundf(ratio);
      const float harmonic = std::max(2.0f, harmonic_[i]) * note_hz;
      f[i] = snap >= 1.0f ? harmonic : f[i] * Pow2(snap * Log2(harmonic / f[i]));
      const float narrow = std::max(q[i], f[i] / (kOvertoneBandwidth * note_hz));
      q[i] = std::min(kMaxQ, q[i] * Pow2(kOvertoneQExponent * snap * Log2(narrow / q[i])));
      g[i] *= overtone_gain_[i];
    }

    if (jump_increment_ > 0.0f) {
      jump_phase_ += jump_increment_;
      if (jump_phase_ >= 1.0f) {
        jump_phase_ -= floorf(jump_phase_);
        jump_bit_[0] = Random() < 0.5f;
        jump_bit_[1] = Random() < 0.5f;
      }
      for (int i = 0; i < 2; ++i) {
        const float n = std::max(1.0f, roundf(f[i] * inverse_note_hz));
        f[i] *= (n + jump_bit_[i]) / n;
      }
    }

    q[0] *= drive_q_scale_;

    const bool sines = effects_[FORMANT_SINES] > 0.0f;
    for (int i = 0; i < 2; ++i) {
      f[i] = std::min(f[i], 0.45f * sample_rate_);
      played_hz_[i] = f[i];
      q_[i] = q[i];
      resonator_[i][0].set_f_q(f[i] * inverse_sample_rate_, kSeriesQ * q[i]);
      resonator_[i][1].set(resonator_[i][0]);
      gain_[i] = g[i];
      if (sines) {
        sine_[i].set_frequency(f[i] * inverse_sample_rate_);
        sine_[i].Normalize();
        sine_gain_[i] = g[i] * (i == 0 ? 1.0f : 0.7f);
      }
    }

    if (effects_[FORMANT_PLUCKS] > 0.0f) {
      for (int i = 0; i < 2; ++i) {
        const float hz = std::min(pluck_harmonic_[i] * note_hz, 0.45f * sample_rate_);
        if (hz != pluck_hz_[i]) {
          pluck_hz_[i] = hz;
          pluck_[i].set_frequency(hz * inverse_sample_rate_);
        }
        pluck_[i].Normalize();
      }
    }
  }

  // Every sample: e, the excitation; vocoder, the vocoder's own voice, whose
  // power the formant filter's is held at.
  float Process(float e, float vocoder) {
    if (--update_countdown_ <= 0) {
      update_countdown_ = kGainUpdateSamples;
      UpdateGains();
    }
    // The resonators, with the resonator drive.
    drive_power_ += kDriveAverage * (e * e - drive_power_);
    float y = 0.0f;
    if (saturate_) {
      for (int i = 0; i < 2; ++i) {
        const float u = 3.0f * stmlib::SoftClip(e * drive_[i] * (1.0f / 3.0f));
        y += gain_[i] * resonator_[i][1].Process<true>(resonator_[i][0].Process<true>(u)) *
            undrive_[i];
      }
    } else {
      for (int i = 0; i < 2; ++i) {
        y += gain_[i] * resonator_[i][1].Process<false>(resonator_[i][0].Process<false>(e));
      }
    }
    de_emphasis_state_ = y + 0.95f * de_emphasis_state_;
    y = de_emphasis_state_;
    formant_power_ += leveler_average_ * (y * y - formant_power_);
    vocoder_power_ += leveler_average_ * (vocoder * vocoder - vocoder_power_);
    float x = y * leveler_;

    const float sine_mix = effects_[FORMANT_SINES];
    if (sine_mix > 0.0f) {
      float sines = 0.0f;
      for (int i = 0; i < 2; ++i) sines += sine_gain_[i] * sine_[i].Next();
      sine_de_emphasis_state_ = sines + 0.95f * sine_de_emphasis_state_;
      sines = sine_de_emphasis_state_;
      sine_power_ += leveler_average_ * (sines * sines - sine_power_);
      x = sine_dry_ * x + sine_wet_ * sine_leveler_ * sines;
    }

    if (pluck_level_ > 0.0f) {
      float plucks = 0.0f;
      for (int i = 0; i < 2; ++i) {
        plucks += pluck_amplitude_[i] * pluck_[i].Next();
        pluck_amplitude_[i] *= pluck_decay_;
      }
      x += pluck_gain_ * plucks;
    }

    if (sub_gain_ > 0.0f) {
      sub_phase_ += sub_increment_;
      if (sub_phase_ >= 1.0f) sub_phase_ -= 1.0f;
      x += sub_gain_ * (sub_square_ ? SubSquare() : SubSine());
    }

    output_power_ += kDriveAverage * (x * x - output_power_);
    if (effects_[FORMANT_OUTPUT_DRIVE] > 0.0f) {
      const float clipped = stmlib::SoftClip(x * output_drive_) * output_undrive_;
      clipped_power_ += kDriveAverage * (clipped * clipped - clipped_power_);
      x = clipped * makeup_;
    }
    // Off, the low-pass follows the output, so that it starts without a click.
    if (output_low_pass_on_) {
      output_low_pass_[0] += output_low_pass_coefficient_ * (x - output_low_pass_[0]);
      output_low_pass_[1] += output_low_pass_coefficient_ * (output_low_pass_[0] - output_low_pass_[1]);
      x = output_low_pass_[1];
    } else {
      output_low_pass_[0] = output_low_pass_[1] = x;
    }
    return x;
  }

  // For the web page.
  float played_hz(int i) const { return played_hz_[i]; }
  float q(int i) const { return q_[i]; }
  float leveler() const { return leveler_; }
  float effect(int i) const { return effects_[i]; }

 private:
  // A zero-delay-feedback state-variable band-pass, peak gain 1, whose band
  // state saturates (with the resonator drive).
  struct Resonator {
    float s1 = 0.0f, s2 = 0.0f, g = 0.1f, k = 0.3f, h = 1.0f;
    // f: a fraction of the sample rate.
    void set_f_q(float f, float q) {
      g = stmlib::OnePole::tan<stmlib::FREQUENCY_ACCURATE>(f);
      k = 1.0f / q;
      h = 1.0f / (1.0f + g * (k + g));
    }
    // Scales the state: the input's scale changed by ratio.
    void Rescale(float ratio) {
      s1 *= ratio;
      s2 *= ratio;
    }
    // The coefficients of another, the state kept.
    void set(const Resonator& other) {
      g = other.g;
      k = other.k;
      h = other.h;
    }
    template<bool saturate>
    float Process(float x) {
      const float hp = (x - (k + g) * s1 - s2) * h;
      const float v1 = g * hp;
      const float bp = saturate ? stmlib::SoftClip(v1 + s1) : v1 + s1;
      s1 = bp + v1;
      s2 += 2.0f * g * bp;
      return bp * k;
    }
  };

  // A sine by a rotating phasor (as Modulator's ring modulation): its
  // frequency set and its radius restored once per sub-block.
  struct Phasor {
    float x, y, c, s;
    void Reset() {
      x = 1.0f;
      y = 0.0f;
      c = 1.0f;
      s = 0.0f;
    }
    // f: a fraction of the sample rate, up to 0.45. The half angle's sine
    // and cosine by their Taylor series (within about 1e-6 up to 0.45 pi).
    void set_frequency(float f) {
      const float a = float(M_PI) * f;
      const float a2 = a * a;
      const float sine = a * (1.0f + a2 * (-1.0f / 6.0f + a2 * (1.0f / 120.0f +
          a2 * (-1.0f / 5040.0f + a2 * (1.0f / 362880.0f)))));
      const float cosine = 1.0f + a2 * (-0.5f + a2 * (1.0f / 24.0f + a2 * (-1.0f / 720.0f +
          a2 * (1.0f / 40320.0f + a2 * (-1.0f / 3628800.0f)))));
      c = cosine * cosine - sine * sine;
      s = 2.0f * sine * cosine;
    }
    void Normalize() {
      const float r = 1.0f / sqrtf(x * x + y * y);
      x *= r;
      y *= r;
    }
    float Next() {
      const float out = y;
      const float rotated = x * c - y * s;
      y = x * s + y * c;
      x = rotated;
      return out;
    }
  };

  // Each resonator's two band-passes in series have this fraction of its Q,
  // so that the pair's -3 dB band is as wide as one band-pass's at that Q:
  // sqrt(sqrt(2) - 1).
  static constexpr float kSeriesQ = 0.6436f;
  static constexpr float kMaxQ = 200.0f;
  static constexpr float kOvertoneBandwidth = 0.1f;
  static constexpr float kOvertoneQExponent = 0.56f;
  static constexpr float kHarmonicHysteresis = 0.8f;
  static constexpr float kGridBaseHz = 100.0f;
  static constexpr float kLevelerMax = 100.0f;  // 40 dB.
  static constexpr float kDriveAverage = 0.0003f;  // About 100 ms at 32 kHz.
  static constexpr float kDriveFloor = 0.01f;      // 20 dB under the peak.
  // The gains that follow averages are updated every kGainUpdateSamples.
  static const int kGainUpdateSamples = 16;
  static constexpr float kPeakDecay = 0.99984f;       // 0.99999 a sample.
  static constexpr float kValleyRise = 1.06f;      // A hop.
  static constexpr float kPluckMinRms = 0.01f;     // -40 dBFS.
  static constexpr float kPluckRise = 2.0f;        // 6 dB.
  static constexpr float kPluckVowelMove = 7.0f / 12.0f;  // A fifth, in octaves.
  static const int kPluckRefractoryHops = 12;      // About 100 ms.
  static constexpr float kVoicePeakDecay = 0.99968f;  // 0.99998 a sample.
  static constexpr float kSubVoicingRate = 0.05f;      // About 10 ms.
  // The output drive's low-pass: open (off) up to kOutputLowPassOpenDb, above
  // both ends' own amounts of drive (about +5 and +8 dB), then from
  // kOutputLowPassOpenHz down to kOutputLowPassClosedHz at
  // kOutputLowPassClosedDb (the most the knob's blow-out gives), evenly in
  // octaves.
  static constexpr float kOutputLowPassOpenDb = 10.0f;
  static constexpr float kOutputLowPassClosedDb = 24.0f;
  static constexpr float kOutputLowPassOpenHz = 16000.0f;
  static constexpr float kOutputLowPassClosedHz = 4500.0f;

  // Every kGainUpdateSamples: the gains that follow averages.
  void UpdateGains() {
    // The resonator drive, relative to the excitation's running level.
    drive_peak_ = std::max(drive_power_, drive_peak_ * kPeakDecay);
    const float level = sqrtf(std::max(drive_power_, kDriveFloor * drive_peak_)) + 1e-9f;
    const float inverse_level = 1.0f / level;
    for (int i = 0; i < 2; ++i) {
      drive_[i] = drive_gain_[i] * inverse_level;
      undrive_[i] = level * inverse_drive_gain_[i];
      // The resonators' states are in the units of what they process: the
      // excitation times drive_ while saturating, the excitation itself
      // otherwise. Rescaled when that changes, so that they carry on
      // without a click.
      const float scale = saturate_ ? drive_[i] : 1.0f;
      if (scale != state_scale_[i]) {
        const float ratio = scale / state_scale_[i];
        resonator_[i][0].Rescale(ratio);
        resonator_[i][1].Rescale(ratio);
        state_scale_[i] = scale;
      }
    }
    // The leveler, and the sines' own.
    if (vocoder_power_ > 1e-12f && formant_power_ > 1e-14f) {
      leveler_ = std::max(1.0f / kLevelerMax, std::min(kLevelerMax,
          sqrtf(vocoder_power_ / formant_power_)));
    }
    sine_leveler_ = sine_power_ > 1e-14f
        ? std::min(kLevelerMax, sqrtf(vocoder_power_ / sine_power_)) : 0.0f;
    // The plucks, at the voice's recent peak.
    voice_peak_ = std::max(vocoder_power_, voice_peak_ * kVoicePeakDecay);
    pluck_gain_ = pluck_level_ * sqrtf(voice_peak_);
    // The subharmonic at the voice's level: a sine's peak 2 times the
    // voice's RMS at full (3 dB over it), a square at the same RMS; towards
    // silence (about 10 ms) while the frame is unvoiced.
    sub_voicing_ += kSubVoicingRate * ((sub_voiced_ ? 1.0f : 0.0f) - sub_voicing_);
    sub_gain_ = sub_level_ * sub_voicing_ * sqrtf(vocoder_power_);
    // The output drive: unity gain while the clipper is linear; once it
    // clips, its full scale at the running level of its input, and the rest
    // made up from averages of the power in and out (within 12 dB).
    output_peak_ = std::max(output_power_, output_peak_ * kPeakDecay);
    const float reference = sqrtf(std::max(output_power_, kDriveFloor * output_peak_)) + 1e-9f;
    output_drive_ = output_k_ / reference;
    output_undrive_ = reference * inverse_output_k_;
    makeup_ = clipped_power_ > 1e-14f
        ? std::max(0.25f, std::min(4.0f, sqrtf(output_power_ / clipped_power_))) : 1.0f;
  }

  // Everything that depends on the effects' amounts alone.
  void ApplyEffects() {
    const bool output_drive_was_on = effects_[FORMANT_OUTPUT_DRIVE] > 0.0f;
    std::copy(requested_, requested_ + FORMANT_EFFECT_LAST, effects_);
    // The gains follow at the next sample, the resonators' states rescaled
    // with them.
    update_countdown_ = 0;
    const float block = block_seconds_;
    const float smear = effects_[FORMANT_SMEAR];
    smear_coefficient_ = smear > 0.0f ? 1.0f - expf(-block / (0.02f * powf(200.0f, smear))) : 1.0f;
    hold_seconds_ = 0.03f * powf(10.0f, effects_[FORMANT_STEPPED]);
    grid_steps_ = 8.0f * powf(0.125f, effects_[FORMANT_GRID]);
    inverse_grid_steps_ = 1.0f / grid_steps_;
    const float errors = effects_[FORMANT_BIT_ERRORS];
    error_probability_ = errors > 0.0f ? 0.5f * powf(40.0f, errors) * block : 0.0f;
    const float overtones = effects_[FORMANT_OVERTONES];
    const float boost_db[2] = { 3.0f, 9.0f };
    for (int i = 0; i < 2; ++i) {
      overtone_snap_[i] = overtones > 0.0f ? Smooth((overtones - 0.5f * i) / 0.5f) : 0.0f;
      overtone_gain_[i] = powf(10.0f, boost_db[i] * overtone_snap_[i] / 20.0f);
    }
    const float jumps = effects_[FORMANT_HARMONIC_JUMPS];
    jump_increment_ = jumps > 0.0f ? 6.0f * powf(10.0f, jumps) * block : 0.0f;
    const float drive = effects_[FORMANT_RESONATOR_DRIVE];
    saturate_ = drive > 0.0f;
    drive_q_scale_ = powf(6.0f, drive);
    const float drive_db[2] = { -18.0f + 54.0f * drive, -18.0f + 27.0f * drive };
    for (int i = 0; i < 2; ++i) {
      drive_gain_[i] = 0.3f * powf(10.0f, drive_db[i] / 20.0f);
      inverse_drive_gain_[i] = 1.0f / drive_gain_[i];
    }
    // The sines' crossfade at equal power: the two are uncorrelated (a
    // straight crossfade lost 3 dB halfway).
    sine_dry_ = sqrtf(1.0f - effects_[FORMANT_SINES]);
    sine_wet_ = sqrtf(effects_[FORMANT_SINES]);
    const float plucks = effects_[FORMANT_PLUCKS];
    pluck_level_ = 1.5f * plucks;
    pluck_decay_ = plucks > 0.0f ? expf(-1.0f / (0.06f * powf(12.0f, plucks) * sample_rate_)) : 0.0f;
    const float output_drive_db = -12.0f + 48.0f * effects_[FORMANT_OUTPUT_DRIVE];
    output_k_ = 0.3f * powf(10.0f, output_drive_db / 20.0f);
    output_low_pass_on_ = effects_[FORMANT_OUTPUT_DRIVE] > 0.0f &&
        output_drive_db > kOutputLowPassOpenDb;
    if (output_low_pass_on_) {
      const float closing = std::min(1.0f, (output_drive_db - kOutputLowPassOpenDb) /
                                               (kOutputLowPassClosedDb - kOutputLowPassOpenDb));
      const float hz = kOutputLowPassOpenHz *
          powf(kOutputLowPassClosedHz / kOutputLowPassOpenHz, closing);
      output_low_pass_coefficient_ = 1.0f - expf(-2.0f * float(M_PI) * hz * inverse_sample_rate_);
    }
    if (!output_drive_was_on && effects_[FORMANT_OUTPUT_DRIVE] > 0.0f) {
      clipped_power_ = output_power_;  // The makeup starts at unity.
    }
    sub_square_ = effects_[FORMANT_SUB_SQUARE] > 0.5f;
    sub_level_ = 2.0f * effects_[FORMANT_SUBHARMONIC] * (sub_square_ ? 0.7071f : 1.0f);
    inverse_output_k_ = 1.0f / std::min(output_k_, 1.0f);
  }

  // The subharmonic's sine: its phase folded to within a quarter turn of 0,
  // then Taylor's series (within about 2e-4).
  float SubSine() const {
    float x = 2.0f * float(M_PI) * (sub_phase_ < 0.5f ? sub_phase_ : sub_phase_ - 1.0f);
    if (x > 0.5f * float(M_PI)) x = float(M_PI) - x;
    if (x < -0.5f * float(M_PI)) x = -float(M_PI) - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f + x2 * (-1.0f / 5040.0f))));
  }

  // The subharmonic's square, its edges band-limited (polyBLEP).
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
    float half = sub_phase_ + 0.5f;
    if (half >= 1.0f) half -= 1.0f;
    return (sub_phase_ < 0.5f ? 1.0f : -1.0f) + Blep(sub_phase_, sub_increment_) -
        Blep(half, sub_increment_);
  }

  static float Smooth(float x) {
    x = std::max(0.0f, std::min(1.0f, x));
    return x * x * (3.0f - 2.0f * x);
  }

  float Random() {
    random_state_ = random_state_ * 1664525u + 1013904223u;
    return float(random_state_ >> 8) / 16777216.0f;
  }

  float sample_rate_;
  float inverse_sample_rate_;
  float block_seconds_;
  float requested_[FORMANT_EFFECT_LAST];  // From Tune(), for the next Hop().
  float effects_[FORMANT_EFFECT_LAST];
  float note_hz_;
  uint32_t random_state_;

  // ApplyEffects()'s.
  float smear_coefficient_;
  float hold_seconds_;
  float grid_steps_, inverse_grid_steps_;
  float error_probability_;  // A sub-block's.
  float overtone_snap_[2], overtone_gain_[2];
  float jump_increment_;     // A sub-block's.
  bool saturate_;
  float drive_q_scale_;
  float drive_gain_[2], inverse_drive_gain_[2];
  float sine_dry_, sine_wet_;
  float pluck_level_, pluck_decay_;
  bool sub_square_;
  float sub_level_;
  float output_k_, inverse_output_k_;

  Resonator resonator_[2][2];  // F1's and F2's, two in series each.
  float gain_[2];
  float q_[2];
  float played_hz_[2];
  float smeared_hz_[2];
  float held_hz_[2];
  float hold_countdown_;
  int error_formant_;
  float error_hz_, error_left_;
  float harmonic_[2];  // The harmonic each formant snaps to.
  float jump_phase_;
  int jump_bit_[2];
  float drive_power_, drive_peak_;
  float drive_[2], undrive_[2];  // UpdateGains()'s: into and out of the clipping.
  float state_scale_[2];  // The scale the resonators' states are in.
  int update_countdown_;
  float de_emphasis_state_;
  float leveler_average_;  // 20 ms.
  float formant_power_, vocoder_power_;  // The leveler's averages.
  float leveler_;

  Phasor sine_[2];
  float sine_gain_[2];
  float sine_de_emphasis_state_, sine_power_;
  float sine_leveler_;

  float valley_rms_;
  int refractory_;
  Phasor pluck_[2];
  float pluck_formant_hz_[2];
  float pluck_harmonic_[2];
  float pluck_hz_[2];
  float pluck_amplitude_[2];
  float voice_peak_;
  float pluck_gain_;

  float sub_phase_, sub_increment_;
  float sub_gain_;  // UpdateGains()'s.
  bool sub_voiced_;    // Hop()'s frame,
  float sub_voicing_;  // and the sub's gain for it, 0 to 1.

  float output_power_, output_peak_, clipped_power_;
  float output_drive_, output_undrive_, makeup_;
  bool output_low_pass_on_;  // ApplyEffects()'s,
  float output_low_pass_coefficient_;  // and its one-poles' coefficient.
  float output_low_pass_[2];
};

}  // namespace warps

#endif  // WARPS_DSP_FORMANT_FILTER_H_
