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
// LPC cross-synthesis vocoder.
//
// Every kHop samples, the modulator's spectral envelope is estimated with
// linear prediction (autocorrelation + Levinson-Durbin) and stored as
// reflection coefficients in an LpcFrame. The carrier is whitened with its own
// low-order LPC filter, so that any carrier becomes a flat excitation at the
// carrier's own level, then shaped by the modulator's all-pole filter.
// Unvoiced modulator frames (s, t, sh...) blend in noise at the carrier's
// level. Analyzing the modulator resampled scales its envelope in frequency
// (formant shift).
//
// The work is split as the firmware runs it. Process() runs in the audio
// interrupt: it synthesizes every sample and collects the inputs in hops.
// Analyze() runs in the main loop: when a hop is complete, it analyzes both
// signals. A frame analyzed from hop N is adopted at the start of hop N + 2
// and reached by its end, so Analyze() has one hop to finish, and the spectral
// envelope reaches the output two hops after the analysis window ends.

#ifndef WARPS_DSP_LPC_VOCODER_H_
#define WARPS_DSP_LPC_VOCODER_H_

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "stmlib/dsp/dsp.h"

namespace warps {

const int kMaxOrder = 48;
const int kHop = 256;
const int kWindow = 768;
constexpr float kMinFrequencyScale = 0.5f;
constexpr float kMaxFrequencyScale = 2.0f;

struct LpcFrame {
  float k[kMaxOrder + 1];  // Reflection coefficients, k[1..order].
  float gain;              // RMS of the prediction error.
  float rms;               // RMS of the input.
  float emphasized_rms;    // RMS of the pre-emphasized input.
  float noise;             // 0 = voiced, 1 = unvoiced.
};

// Levinson-Durbin recursion: r[0..order] -> k[1..order]. Returns the
// prediction error power.
inline float Levinson(const float* r, int order, float* k) {
  float a[kMaxOrder + 1] = { 0 }, previous[kMaxOrder + 1];
  float error = r[0];
  for (int i = 1; i <= order; ++i) {
    float acc = r[i];
    for (int j = 1; j < i; ++j) acc += a[j] * r[i - j];
    float ki = error > 1e-12f ? -acc / error : 0.0f;
    ki = std::max(-0.999f, std::min(0.999f, ki));
    k[i] = ki;
    std::copy(a, a + i, previous);
    a[i] = ki;
    for (int j = 1; j < i; ++j) a[j] = previous[j] + ki * previous[i - j];
    error *= 1.0f - ki * ki;
  }
  return std::max(error, 0.0f);
}

class LpcAnalyzer {
 public:
  // lag_window_hz: width of the Gaussian lag window, which smooths the
  // estimated spectrum so the fit follows formants rather than harmonics.
  // estimate_voicing: compute LpcFrame::noise (otherwise left at 0).
  void Init(float sample_rate, int order, float lag_window_hz, bool estimate_voicing) {
    order_ = order;
    estimate_voicing_ = estimate_voicing;
    std::fill(raw_, raw_ + kHistory, 0.0f);
    window_power_ = 0.0f;
    for (int i = 0; i < kWindow; ++i) {
      window_[i] = 0.5f - 0.5f * cosf(2.0f * float(M_PI) * (i + 0.5f) / kWindow);
      window_power_ += window_[i] * window_[i];
    }
    for (int i = 0; i <= kMaxOrder; ++i) {
      float x = 2.0f * float(M_PI) * lag_window_hz * i / sample_rate;
      lag_window_[i] = expf(-0.5f * x * x);
    }
  }

  // Consumes kHop new samples and analyzes kWindow samples ending on the
  // newest one, read every frequency_scale input samples: the input played
  // faster or slower, so the estimated envelope is scaled in frequency by
  // frequency_scale (kMinFrequencyScale..kMaxFrequencyScale).
  void Analyze(const float* in, float frequency_scale, LpcFrame* frame) {
    std::copy(raw_ + kHop, raw_ + kHistory, raw_);
    std::copy(in, in + kHop, raw_ + kHistory - kHop);
    frequency_scale = std::max(kMinFrequencyScale, std::min(kMaxFrequencyScale, frequency_scale));

    // Linear interpolation, one sample more than the window for the
    // pre-emphasis. At a scale of 1, the samples are read unchanged.
    float resampled[kWindow + 1];
    for (int i = 0; i <= kWindow; ++i) {
      float position = (kHistory - 1) - (kWindow - i) * frequency_scale;
      int integral = std::min(static_cast<int>(position), kHistory - 2);
      float fractional = position - integral;
      resampled[i] = raw_[integral] + (raw_[integral + 1] - raw_[integral]) * fractional;
    }
    float windowed[kWindow];
    float power = 0.0f;
    for (int i = 0; i < kWindow; ++i) {
      windowed[i] = (resampled[i + 1] - 0.95f * resampled[i]) * window_[i];
      float x = resampled[i + 1] * window_[i];
      power += x * x;
    }
    float r[kMaxOrder + 1] = { 0.0f };
    for (int lag = 0; lag <= order_; ++lag) {
      float acc = 0.0f;
      for (int i = lag; i < kWindow; ++i) acc += windowed[i] * windowed[i - lag];
      r[lag] = acc * lag_window_[lag];
    }
    frame->emphasized_rms = sqrtf(r[0] / window_power_);
    r[0] *= 1.0001f;  // White noise correction.
    std::fill(frame->k, frame->k + kMaxOrder + 1, 0.0f);
    float error = Levinson(r, order_, frame->k);
    frame->gain = sqrtf(error / window_power_);
    frame->rms = sqrtf(power / window_power_);
    frame->noise = 0.0f;
    if (!estimate_voicing_) return;

    // Voicing from the zero-crossing rate of the last kWindow input samples,
    // as recorded: vowels cross zero rarely, fricatives (s, sh, f) cross it
    // constantly.
    const float* recent = raw_ + kHistory - kWindow;
    int crossings = 0;
    for (int i = 1; i < kWindow; ++i) {
      crossings += (recent[i] >= 0.0f) != (recent[i - 1] >= 0.0f);
    }
    float zero_crossing_rate = float(crossings) / kWindow;
    frame->noise = std::max(0.0f, std::min(1.0f, (zero_crossing_rate - 0.15f) / 0.15f));
  }

 private:
  // Input history: a window read at kMaxFrequencyScale, and the sample
  // before it.
  static const int kHistory = static_cast<int>(kWindow * kMaxFrequencyScale) + 2;

  int order_;
  bool estimate_voicing_;
  float raw_[kHistory];
  float window_[kWindow];
  float window_power_;
  float lag_window_[kMaxOrder + 1];
};

class LpcVocoder {
 public:
  struct Settings {
    bool freeze = false;          // Hold the modulator's last voiced frame.
    float carrier_whitening = 1.0f;  // 1: the carrier whitened into a flat
                                     // excitation; 0: not whitened, keeping
                                     // its own spectral shape (as a talk box
                                     // does); between, a blend.
    float formant_shift = 1.0f;   // Scale of the modulator's envelope in
                                  // frequency, kMinFrequencyScale to
                                  // kMaxFrequencyScale.
    float sibilance = 1.0f;       // Noise blended in unvoiced frames.
    float breath = 0.0f;          // Noise always blended in.
    float tone_hz = 1000.0f;      // Corner of the output first-order shelf.
    float tone = 0.25f;           // Shelf gain above tone_hz: 1 = flat,
                                  // 0 = low-pass. 0.25 matches the Warps
                                  // filter bank's spectral balance.
    float dispersion = 0.0f;      // All-pass smearing of the excitation, 0..1.
  };

  void Init(float sample_rate, int modulator_order, int carrier_order,
            float lag_window_hz = 80.0f) {
    sample_rate_ = sample_rate;
    modulator_order_ = modulator_order;
    carrier_order_ = carrier_order;
    modulator_analyzer_.Init(sample_rate, modulator_order, lag_window_hz, true);
    carrier_analyzer_.Init(sample_rate, carrier_order, lag_window_hz, false);
    current_ = previous_ = frozen_ = carrier_current_ = carrier_previous_ = LpcFrame();
    analyzed_ = carrier_analyzed_ = LpcFrame();
    std::fill(carrier_k_, carrier_k_ + kMaxOrder + 1, 0.0f);
    std::fill(modulator_k_, modulator_k_ + kMaxOrder + 1, 0.0f);
    std::fill(whiten_state_, whiten_state_ + kMaxOrder + 1, 0.0f);
    std::fill(synth_state_, synth_state_ + kMaxOrder + 1, 0.0f);
    std::fill(dispersion_x_, dispersion_x_ + kDispersionStages, 0.0f);
    std::fill(dispersion_y_, dispersion_y_ + kDispersionStages, 0.0f);
    whitening_gain_ = previous_whitening_gain_ = 1.0f;
    emphasis_gain_ = previous_emphasis_gain_ = 1.0f;
    carrier_power_ = error_power_ = emphasized_power_ = 0.0f;
    carrier_pre_emphasis_state_ = 0.0f;
    de_emphasis_state_ = 0.0f;
    tone_state_ = 0.0f;
    noise_state_ = 12345;
    position_ = 0;
    collecting_ = 0;
    analysis_slot_ = 0;
    analysis_formant_shift_ = 1.0f;
    peak_rms_ = 0.0f;
    analysis_pending_.store(false);
  }

  // Audio interrupt side: processes size <= kHop samples. When a hop is
  // complete, sets analysis_pending().
  void Process(const float* modulator, const float* carrier, float* out, size_t size,
               const Settings& s) {
    const float tone_coefficient = 1.0f - expf(-2.0f * float(M_PI) * s.tone_hz / sample_rate_);
    for (size_t n = 0; n < size; ++n) {
      hop_modulator_[collecting_][position_] = modulator[n];
      hop_carrier_[collecting_][position_] = carrier[n];
      float carrier_pre_emphasized = carrier[n] - 0.95f * carrier_pre_emphasis_state_;
      carrier_pre_emphasis_state_ = carrier[n];

      // Reflection coefficients step once per sub-block, reaching the current
      // frame on the last one; levels below are interpolated per sample.
      if (position_ % kCoefficientSubBlock == 0) {
        float t_k = float(position_ + kCoefficientSubBlock) / kHop;
        for (int i = 1; i <= carrier_order_; ++i) {
          carrier_k_[i] = Lerp(carrier_previous_.k[i], carrier_current_.k[i], t_k);
        }
        for (int i = 1; i <= modulator_order_; ++i) {
          modulator_k_[i] = Lerp(previous_.k[i], current_.k[i], t_k);
        }
      }
      float t = (position_ + 1.0f) / kHop;
      float whitening_gain = Lerp(previous_whitening_gain_, whitening_gain_, t);
      float emphasis_gain = Lerp(previous_emphasis_gain_, emphasis_gain_, t);
      float carrier_rms = Lerp(carrier_previous_.rms, carrier_current_.rms, t);
      float modulator_gain = Lerp(previous_.gain, current_.gain, t);
      float noise_amount = std::max(
          s.breath, s.sibilance * Lerp(previous_.noise, current_.noise, t));

      // 1. Whiten the carrier into a flat excitation at the carrier's own
      // level, which follows the carrier sample by sample. Without
      // whitening, the pre-emphasized carrier at its own level.
      float whitened = Whiten(carrier_pre_emphasized, carrier_k_) * whitening_gain;
      float unwhitened = carrier_pre_emphasized * emphasis_gain;
      float e = (unwhitened + (whitened - unwhitened) * s.carrier_whitening) * kExcitationGain;

      // 2. Blend in noise (uniform) at the carrier's level, for unvoiced
      // frames and breath.
      noise_state_ = noise_state_ * 1664525u + 1013904223u;
      float noise = (float(noise_state_ >> 8) / 16777216.0f - 0.5f) * 3.4641f;
      noise *= carrier_rms * kExcitationGain;
      e += (noise - e) * noise_amount;
      e = Disperse(e, 0.75f * s.dispersion);

      // 3. Shape with the modulator's envelope, then undo pre-emphasis.
      float y = Synthesize(e * modulator_gain, modulator_k_);
      de_emphasis_state_ = y + 0.95f * de_emphasis_state_;

      // 4. Tone: first-order high shelf. Whitening removed the carrier's own
      // high-frequency roll-off; this restores as much of it as wanted.
      tone_state_ += tone_coefficient * (de_emphasis_state_ - tone_state_);
      float shelved = tone_state_ + s.tone * (de_emphasis_state_ - tone_state_);
      out[n] = stmlib::SoftClip(shelved * 1.5f) / 1.5f;

      if (++position_ == kHop) {
        position_ = 0;
        StartHop(s);
      }
    }
  }

  // True from the end of a hop until Analyze() has run on it.
  bool analysis_pending() const { return analysis_pending_.load(std::memory_order_acquire); }

  // Main loop side, while analysis_pending(): the modulator's last complete
  // hop, the one Analyze() is about to analyze. Process() does not write it
  // before the next hop boundary.
  const float* analysis_modulator_hop() const { return hop_modulator_[analysis_slot_]; }

  // Main loop side: analyzes the last complete hop. Must finish before
  // Process() completes the next hop; if it is late, the frames in use are
  // held for a hop, and an analysis still running when a second hop completes
  // reads a hop buffer that is being overwritten.
  void Analyze() {
    const int slot = analysis_slot_;
    modulator_analyzer_.Analyze(hop_modulator_[slot], analysis_formant_shift_, &analyzed_);
    carrier_analyzer_.Analyze(hop_carrier_[slot], 1.0f, &carrier_analyzed_);
    analysis_pending_.store(false, std::memory_order_release);
  }

 private:
  static const int kDispersionStages = 8;
  static const int kCoefficientSubBlock = 16;  // 0.5 ms at 32 kHz.
  // Makeup gain on the excitation: brings a carrier at RMS 0.15 (a chord of
  // eight saws) to the output level of a unit-RMS excitation. To be set on
  // hardware against a typical carrier through the Level 1 amplifier.
  static constexpr float kExcitationGain = 6.0f;
  static constexpr float kFreezeMinRms = 0.01f;  // -40 dBFS.
  static constexpr float kFreezeLevel = 0.5f;    // -6 dB.
  static constexpr float kPeakDecay = 0.99f;     // -11 dB per second.
  static constexpr float kWhiteningAverage = 0.08f;  // About 100 ms.
  static_assert(kHop % kCoefficientSubBlock == 0, "kHop must be a multiple of the sub-block");

  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

  // At a hop boundary: adopts the frames analyzed from the hop before last,
  // and hands the hop just completed to Analyze().
  void StartHop(const Settings& s) {
    previous_ = current_;
    carrier_previous_ = carrier_current_;
    previous_whitening_gain_ = whitening_gain_;
    previous_emphasis_gain_ = emphasis_gain_;
    if (!analysis_pending_.load(std::memory_order_acquire)) {
      // Freeze holds the last voiced frame before it that was within
      // kFreezeLevel of the recent peak level, not the current one, which may
      // be silence, a consonant or the fading end of a note. The peak decays
      // by kPeakDecay per hop.
      bool voiced = analyzed_.noise < 0.5f;
      peak_rms_ = std::max(voiced ? analyzed_.rms : 0.0f, peak_rms_ * kPeakDecay);
      if (!s.freeze && voiced && analyzed_.rms > kFreezeMinRms &&
          analyzed_.rms >= kFreezeLevel * peak_rms_) {
        frozen_ = analyzed_;
      }
      current_ = s.freeze ? frozen_ : analyzed_;
      carrier_current_ = carrier_analyzed_;
      // Undoes the whitening's loss of level, which depends on the carrier's
      // spectrum but not on its level: the ratio of the carrier's power to
      // its prediction error's, each averaged over hops with
      // kWhiteningAverage. A single hop's ratio would do for a steady
      // carrier, but below about 33 Hz some hops hold no edge of a saw or
      // pulse, so their error is near zero and their ratio is huge. Without
      // whitening, emphasis_gain_ does the same for the pre-emphasized
      // carrier. Held while the carrier is silent.
      const LpcFrame& c = carrier_current_;
      carrier_power_ += kWhiteningAverage * (c.rms * c.rms - carrier_power_);
      error_power_ += kWhiteningAverage * (c.gain * c.gain - error_power_);
      emphasized_power_ += kWhiteningAverage *
          (c.emphasized_rms * c.emphasized_rms - emphasized_power_);
      if (error_power_ > 1e-10f) {
        whitening_gain_ = sqrtf(carrier_power_ / error_power_);
      }
      if (emphasized_power_ > 1e-10f) {
        emphasis_gain_ = sqrtf(carrier_power_ / emphasized_power_);
      }
    }
    analysis_formant_shift_ = s.formant_shift;
    analysis_slot_ = collecting_;
    collecting_ ^= 1;
    analysis_pending_.store(true, std::memory_order_release);
  }

  // Cascade of first-order all-passes: same magnitude spectrum, but each click
  // in the excitation is smeared over a few milliseconds (as in the pulse
  // dispersion filter of the MELP speech codec).
  float Disperse(float x, float a) {
    if (a == 0.0f) return x;
    for (int i = 0; i < kDispersionStages; ++i) {
      float y = -a * x + dispersion_x_[i] + a * dispersion_y_[i];
      dispersion_x_[i] = x;
      dispersion_y_[i] = y;
      x = y;
    }
    return x;
  }

  // Lattice FIR: e = A(z) x.
  float Whiten(float x, const float* k) {
    float f = x, b = x;
    for (int i = 1; i <= carrier_order_; ++i) {
      float delayed = whiten_state_[i - 1];
      whiten_state_[i - 1] = b;
      float f_next = f + k[i] * delayed;
      b = delayed + k[i] * f;
      f = f_next;
    }
    return f;
  }

  // Lattice IIR: y = e / A(z). Stable as long as |k| < 1.
  float Synthesize(float e, const float* k) {
    float f = e;
    for (int i = modulator_order_; i >= 1; --i) {
      f -= k[i] * synth_state_[i - 1];
      synth_state_[i] = synth_state_[i - 1] + k[i] * f;
    }
    synth_state_[0] = f;
    return f;
  }

  float sample_rate_;
  int modulator_order_;
  int carrier_order_;
  LpcAnalyzer modulator_analyzer_;
  LpcAnalyzer carrier_analyzer_;

  // Written by Analyze(), read by StartHop() while no analysis is pending.
  LpcFrame analyzed_, carrier_analyzed_;
  float hop_modulator_[2][kHop];
  float hop_carrier_[2][kHop];
  int collecting_;     // Hop buffer that Process() fills.
  int analysis_slot_;  // Hop buffer that Analyze() reads.
  float analysis_formant_shift_;  // Settings::formant_shift for Analyze().
  std::atomic<bool> analysis_pending_;

  LpcFrame current_, previous_;
  LpcFrame frozen_;  // The frame that freeze holds.
  float peak_rms_;   // Recent peak RMS of the voiced modulator frames.
  LpcFrame carrier_current_, carrier_previous_;
  float carrier_k_[kMaxOrder + 1];
  float modulator_k_[kMaxOrder + 1];
  float whiten_state_[kMaxOrder + 1];
  float synth_state_[kMaxOrder + 1];
  float dispersion_x_[kDispersionStages];
  float dispersion_y_[kDispersionStages];
  float whitening_gain_, previous_whitening_gain_;
  float emphasis_gain_, previous_emphasis_gain_;
  // Averages for whitening_gain_ and emphasis_gain_.
  float carrier_power_, error_power_, emphasized_power_;
  float carrier_pre_emphasis_state_;
  float de_emphasis_state_;
  float tone_state_;
  uint32_t noise_state_;
  int position_;  // Sample within the current hop.
};

}  // namespace warps

#endif  // WARPS_DSP_LPC_VOCODER_H_
