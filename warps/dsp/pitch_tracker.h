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
// Pitch tracker: YIN (de Cheveigne and Kawahara, "YIN, a fundamental
// frequency estimator for speech and music", JASA 2002) on the input
// low-passed and decimated by kDecimation, once per hop of kHop input samples.

#ifndef WARPS_DSP_PITCH_TRACKER_H_
#define WARPS_DSP_PITCH_TRACKER_H_

#include <algorithm>
#include <cmath>

#include "warps/dsp/lpc_vocoder.h"

namespace warps {

class PitchTracker {
 public:
  // sample_rate: of the input; the tracker runs at sample_rate / kDecimation.
  void Init(float sample_rate) {
    rate_ = sample_rate / kDecimation;
    min_lag_ = std::max(2, static_cast<int>(rate_ / kMaxFrequency));
    max_lag_ = std::min(kMaxLag, static_cast<int>(rate_ / kMinFrequency) + 1);
    low_pass_.Init(kLowPassHz, sample_rate);
    std::fill(history_, history_ + kHistory, 0.0f);
    std::fill(&block_correlation_[0][0], &block_correlation_[0][0] + kHopsPerWindow * (kMaxLag + 1), 0.0f);
    newest_block_ = 0;
    phase_ = 0;
    frequency_ = 0.0f;
    pending_frequency_ = 0.0f;
    aperiodicity_ = 1.0f;
    power_ = 0.0f;
    {
      const float w = tanf(3.14159265f * kBandLowHz / rate_);
      const float norm = 1.0f / (1.0f + w / 0.7071f + w * w);
      band_b0_ = norm;
      band_a1_ = 2.0f * (w * w - 1.0f) * norm;
      band_a2_ = (1.0f - w / 0.7071f + w * w) * norm;
      band_z1_ = band_z2_ = 0.0f;
      std::fill(hop_band_power_, hop_band_power_ + kHopsPerWindow, 0.0f);
      band_power_ = 0.0f;
    }
    voiced_ = false;
    steady_hops_ = octave_hold_hops_ = 0;
  }

  // Consumes kHop input samples and estimates the pitch of the latest
  // kYinWindow + max lag decimated samples.
  void Process(const float* in) {
    std::copy(history_ + kDecimatedHop, history_ + kHistory, history_);
    float* out = history_ + kHistory - kDecimatedHop;
    float hop_band_power = 0.0f;
    for (int i = 0; i < kHop; ++i) {
      float x = low_pass_.Process(in[i]);
      if (phase_ == 0) {
        *out++ = x;
        // High-pass (transposed direct form II; b1 = -2 b0, b2 = b0).
        float y = band_b0_ * x + band_z1_;
        band_z1_ = -2.0f * band_b0_ * x - band_a1_ * y + band_z2_;
        band_z2_ = band_b0_ * x - band_a2_ * y;
        hop_band_power += y * y;
      }
      phase_ = (phase_ + 1) % kDecimation;
    }
    hop_band_power_[newest_block_] = hop_band_power / kDecimatedHop;
    band_power_ = 0.0f;
    for (int b = 0; b < kHopsPerWindow; ++b) band_power_ += hop_band_power_[b];
    band_power_ /= kHopsPerWindow;

    // x[0..kYinWindow + max_lag_): the latest decimated samples.
    const float* x = history_ + kHistory - (kYinWindow + max_lag_);
    float power = 0.0f;
    for (int j = 0; j < kYinWindow; ++j) power += x[max_lag_ + j] * x[max_lag_ + j];
    power /= kYinWindow;
    power_ = power;

    // Correlations sum x[j] * x[j + lag] over the window. The window is
    // kHopsPerWindow blocks of one decimated hop each; a block's correlations
    // do not change as the window slides, so only the newest block's are
    // computed, and the window's are the sum of its blocks'.
    const float* block = x + kYinWindow - kDecimatedHop;
    float* newest = block_correlation_[newest_block_];
    {
      int lag = 1;
      for (; lag + 3 <= max_lag_; lag += 4) CorrelateBlock<4>(block, lag, newest);
      switch (max_lag_ - lag + 1) {
        case 3: CorrelateBlock<3>(block, lag, newest); break;
        case 2: CorrelateBlock<2>(block, lag, newest); break;
        case 1: CorrelateBlock<1>(block, lag, newest); break;
        default: break;
      }
    }
    newest_block_ = (newest_block_ + 1) % kHopsPerWindow;

    // Difference function and its cumulative mean normalized form. The
    // difference sum (x[j] - x[j + lag])^2 is the energy of both windows
    // minus twice their correlation; the energy of the lagged window slides
    // by one sample per lag.
    float d[kMaxLag + 1];
    d[0] = 1.0f;
    float energy = 0.0f;
    for (int j = 0; j < kYinWindow; ++j) energy += x[j] * x[j];
    float lagged_energy = energy;
    float running_sum = 0.0f;
    for (int lag = 1; lag <= max_lag_; ++lag) {
      lagged_energy += x[lag - 1 + kYinWindow] * x[lag - 1 + kYinWindow] - x[lag - 1] * x[lag - 1];
      float correlation = 0.0f;
      for (int b = 0; b < kHopsPerWindow; ++b) correlation += block_correlation_[b][lag];
      float difference = std::max(energy + lagged_energy - 2.0f * correlation, 0.0f);
      running_sum += difference;
      d[lag] = running_sum > 0.0f ? difference * lag / running_sum : 1.0f;
    }

    // First dip below the threshold, followed to its minimum; otherwise the
    // global minimum (an unvoiced hop).
    int best = -1;
    for (int lag = min_lag_; lag < max_lag_; ++lag) {
      if (d[lag] < kThreshold) {
        while (lag + 1 < max_lag_ && d[lag + 1] < d[lag]) ++lag;
        best = lag;
        break;
      }
    }
    if (best < 0) {
      best = min_lag_;
      for (int lag = min_lag_ + 1; lag < max_lag_; ++lag) {
        if (d[lag] < d[best]) best = lag;
      }
    }
    // Period check: a shallow dip at a half or a third of the period can pass
    // the threshold first. At the true period, the dips at multiples of the
    // lag are about as deep; at a fraction of it, the dip at the true period
    // is much deeper. Deep dips are not checked: there, small differences
    // between multiples of the period would pass the ratio test.
    if (d[best] > kPeriodCheckFloor) {
      int candidate = best;
      for (int multiple = 2; multiple <= 3; ++multiple) {
        int lag = multiple * best;
        if (lag + 1 >= max_lag_) break;
        if (d[lag - 1] < d[lag]) --lag;
        if (d[lag + 1] < d[lag]) ++lag;
        if (d[lag] < kPeriodCheckRatio * d[best] && d[lag] < d[candidate]) candidate = lag;
      }
      best = candidate;
    }
    // Octave hysteresis: once a voiced run's pitch has been steady for
    // kMinSteadyHops, a period about half or double the last one's is taken
    // an octave back, at the last one's octave, when the dip there also
    // passes kThreshold. A voice whose odd harmonics fade repeats almost
    // exactly every half period, and the first dip below the threshold flips
    // between the two. As the dip at double the period passes the threshold
    // too, a real leap up an octave would be held there; it is taken after
    // kMaxOctaveHoldHops. (Steady first, so that a hop an octave out at a
    // run's start is not held.)
    int octave = -1;
    if (voiced_ && steady_hops_ >= kMinSteadyHops && octave_hold_hops_ < kMaxOctaveHoldHops) {
      float ratio = best * frequency_ / rate_;  // To the last period.
      if (2.0f * ratio * kMaxStepRatio > 1.0f && 2.0f * ratio < kMaxStepRatio) {
        octave = 2 * best;
      } else if (0.5f * ratio * kMaxStepRatio > 1.0f && 0.5f * ratio < kMaxStepRatio) {
        octave = (best + 1) / 2;
      }
    }
    if (octave >= min_lag_ && octave + 1 < max_lag_) {
      while (octave > min_lag_ && d[octave - 1] < d[octave]) --octave;
      while (octave + 2 < max_lag_ && d[octave + 1] < d[octave]) ++octave;
    }
    if (octave >= min_lag_ && octave + 1 < max_lag_ && d[octave] < kThreshold) {
      best = octave;
      ++octave_hold_hops_;
    } else {
      octave_hold_hops_ = 0;
    }
    aperiodicity_ = d[best];

    // Parabolic interpolation of the dip.
    float lag = static_cast<float>(best);
    if (best > min_lag_ && best + 1 < max_lag_) {
      float a = d[best - 1], b = d[best], c = d[best + 1];
      float denominator = a - 2.0f * b + c;
      if (denominator > 0.0f) lag += 0.5f * (a - c) / denominator;
    }
    float frequency = rate_ / lag;

    // Hysteresis: a voiced run also continues up to the looser
    // kReleaseThreshold, as long as the pitch stays within kMaxStepRatio of
    // the last hop's.
    bool periodic = aperiodicity_ < kThreshold;
    bool step = Near(frequency, frequency_);
    bool continues = voiced_ && aperiodicity_ < kReleaseThreshold && step;
    steady_hops_ = voiced_ && step ? steady_hops_ + 1 : 0;
    // Octave confirmation: a voiced hop about an octave from the last one is
    // taken only when the next hop agrees; until then the last frequency is
    // kept, and the next hop is judged against it. As a voice fades, the dip
    // at half the period can pass the threshold for a hop just before the
    // run ends (whether it does turns on the hop's alignment), and that
    // octave was then held through the silence after it.
    const bool octave_jump = voiced_ && !step &&
        (Near(frequency, 2.0f * frequency_) || Near(frequency, 0.5f * frequency_));
    const bool confirmed = octave_jump && Near(frequency, pending_frequency_);
    voiced_ = power > kMinPower && (periodic || continues);
    if (voiced_ && octave_jump && !confirmed) {
      pending_frequency_ = frequency;  // The last frequency is kept.
    } else if (voiced_) {
      frequency_ = frequency;  // Otherwise the last one is held.
      pending_frequency_ = 0.0f;
    } else {
      steady_hops_ = 0;
      pending_frequency_ = 0.0f;
    }
  }

  // Frequency in Hz of the last voiced hop; 0 before the first one.
  float frequency() const { return frequency_; }
  // True if the last hop was periodic and loud enough.
  bool voiced() const { return voiced_; }
  // Normalized difference at the chosen lag: 0 = periodic, 1 = noise.
  float aperiodicity() const { return aperiodicity_; }
  // Mean square of the latest window, low-passed (kLowPassHz).
  float power() const { return power_; }
  // The same, high-passed at kBandLowHz: the voice's, without rumble.
  float band_power() const { return band_power_; }

 private:
  static const int kDecimation = 4;
  static const int kYinWindow = 256;  // 32 ms at 8 kHz.
  static const int kMaxLag = 160;     // 50 Hz at 8 kHz.
  static const int kHistory = kYinWindow + kMaxLag;
  static const int kDecimatedHop = kHop / kDecimation;
  static const int kHopsPerWindow = kYinWindow / kDecimatedHop;
  static_assert(kHop % kDecimation == 0, "kHop must be a multiple of the decimation");
  static_assert(kYinWindow % kDecimatedHop == 0, "the window must be whole hops");
  static_assert(kDecimatedHop % 4 == 0, "the correlation loop takes four samples at a time");
  static_assert(kHop / kDecimation <= kHistory, "a hop must fit in the history");
  static constexpr float kMinFrequency = 60.0f;
  static constexpr float kMaxFrequency = 1000.0f;
  static constexpr float kLowPassHz = 1000.0f;
  static constexpr float kThreshold = 0.12f;
  static constexpr float kReleaseThreshold = 0.25f;
  static constexpr float kMaxStepRatio = 1.2599f;  // 4 semitones.
  static constexpr float kPeriodCheckRatio = 0.5f;
  static constexpr float kPeriodCheckFloor = 0.05f;
  static const int kMinSteadyHops = 6;       // 48 ms.
  static const int kMaxOctaveHoldHops = 16;  // 128 ms.
  static constexpr float kMinPower = 1e-5f;  // -50 dBFS.

  // The newest block's correlations at lags lag to lag + lags - 1. Each lag
  // has four accumulators, so that the multiply-adds do not wait on each
  // other; the lags share their loads of the block.
  template <int lags>
  static void CorrelateBlock(const float* block, int lag, float* newest) {
    float a[lags][4] = { };
    for (int j = 0; j < kDecimatedHop; j += 4) {
      const float b0 = block[j], b1 = block[j + 1], b2 = block[j + 2], b3 = block[j + 3];
      const float* lagged = block + j + lag;
      for (int n = 0; n < lags; ++n) {
        a[n][0] += b0 * lagged[n];
        a[n][1] += b1 * lagged[n + 1];
        a[n][2] += b2 * lagged[n + 2];
        a[n][3] += b3 * lagged[n + 3];
      }
    }
    for (int n = 0; n < lags; ++n) {
      newest[lag + n] = (a[n][0] + a[n][1]) + (a[n][2] + a[n][3]);
    }
  }

  float rate_;
  int min_lag_;
  int max_lag_;
  ButterworthLowPass low_pass_;
  float history_[kHistory];
  float block_correlation_[kHopsPerWindow][kMaxLag + 1];  // Lags 1 to max_lag_.
  int newest_block_;  // Next to overwrite: the oldest.
  int phase_;
  // Within kMaxStepRatio of each other.
  static bool Near(float a, float b) { return a < b * kMaxStepRatio && a * kMaxStepRatio > b; }

  float frequency_;
  float pending_frequency_;  // An octave jump awaiting the next hop; 0 if none.
  float aperiodicity_;
  float power_;
  static constexpr float kBandLowHz = 150.0f;
  float band_b0_, band_a1_, band_a2_, band_z1_, band_z2_;
  float hop_band_power_[kHopsPerWindow];
  float band_power_;
  bool voiced_;
  int steady_hops_;       // Voiced hops in a row within kMaxStepRatio.
  int octave_hold_hops_;  // Hops in a row the octave hysteresis has held.
};

}  // namespace warps

#endif  // WARPS_DSP_PITCH_TRACKER_H_
