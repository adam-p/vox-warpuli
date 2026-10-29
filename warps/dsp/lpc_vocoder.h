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
// (formant shift). Freeze keeps the samples of a recent voiced analysis window
// and analyzes them again every hop, without formant shift, in place of the
// modulator.
//
// LPC-10 resynthesis (Settings::lpc10_order), after the speech chips of the
// Speak & Spell (TI TMS5100/5220): the modulator is also analyzed at 8 kHz
// with up to kLpc10MaxOrder coefficients and no lag window, so that high
// orders follow the voice's harmonics as well as its formants. The excitation
// is low-passed, decimated to 8 kHz and shaped with the first lpc10_order
// coefficients. Settings::lpc10_fidelity runs from the chips' sound
// (coefficients quantized to their bit depths, frames of kLpc10FrameHops hops,
// 24 ms, and each output sample held, with no reconstruction filter) to
// unquantized coefficients, frames of one hop and a reconstructed output. A
// leveler holds the output at the power that the frames predict: with sharp
// harmonic peaks, the level otherwise depends on whether the carrier's
// harmonics land on the voice's.
//
// The natural voice (Settings::natural_voice, with LPC-10): the modulator's
// own residual (the modulator whitened by its frames), re-pitched to
// natural_voice_period by PitchShifter and shaped again by the same frames,
// is crossfaded in: the voice itself at the Level 1 pitch, kNaturalLatency
// after the frames' usual delay. The LPC-10 voice is delayed to match.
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

const int kMaxOrder = 64;
const int kHop = 256;
const int kWindow = 768;
constexpr float kMinFrequencyScale = 0.5f;
const int kLpc10Decimation = 4;  // 8 kHz at 32 kHz.
const int kLpc10Hop = kHop / kLpc10Decimation;
const int kLpc10Window = kWindow / kLpc10Decimation;
const int kLpc10MaxOrder = 64;
const int kLpc10FrameHops = 3;
constexpr float kMaxFrequencyScale = 2.0f;

// Fourth-order Butterworth low-pass (two biquads, bilinear transform), the
// anti-aliasing filter before decimation.
class ButterworthLowPass {
 public:
  void Init(float cutoff_hz, float sample_rate) {
    const float q[2] = { 0.5412f, 1.3066f };
    float w = tanf(float(M_PI) * cutoff_hz / sample_rate);
    for (int i = 0; i < 2; ++i) {
      float norm = 1.0f / (1.0f + w / q[i] + w * w);
      Biquad& b = stage_[i];
      b.b0 = w * w * norm;
      b.b1 = 2.0f * b.b0;
      b.b2 = b.b0;
      b.a1 = 2.0f * (w * w - 1.0f) * norm;
      b.a2 = (1.0f - w / q[i] + w * w) * norm;
      b.z1 = b.z2 = 0.0f;
    }
  }

  float Process(float x) {
    for (int i = 0; i < 2; ++i) x = stage_[i].Process(x);
    return x;
  }

 private:
  struct Biquad {
    float b0, b1, b2, a1, a2, z1, z2;
    // Transposed direct form II.
    float Process(float x) {
      float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }
  };

  Biquad stage_[2];
};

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

// Analyzes hops of `hop` samples, each with the `window` samples ending on
// its last one.
template <int hop, int window>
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
    for (int i = 0; i < window; ++i) {
      window_[i] = 0.5f - 0.5f * cosf(2.0f * float(M_PI) * (i + 0.5f) / window);
      window_power_ += window_[i] * window_[i];
    }
    for (int i = 0; i <= kMaxOrder; ++i) {
      float x = 2.0f * float(M_PI) * lag_window_hz * i / sample_rate;
      lag_window_[i] = expf(-0.5f * x * x);
    }
  }

  // The samples that an analysis without formant shift reads: the window and
  // the sample before it.
  static const int kUnscaledLength = window + 1;

  // Consumes `hop` new samples without analyzing them.
  void Push(const float* in) {
    std::copy(raw_ + hop, raw_ + kHistory, raw_);
    std::copy(in, in + hop, raw_ + kHistory - hop);
  }

  // Consumes `hop` new samples and analyzes the `window` samples ending on
  // the newest one, read every frequency_scale input samples: the input played
  // faster or slower, so the estimated envelope is scaled in frequency by
  // frequency_scale (kMinFrequencyScale..kMaxFrequencyScale).
  void Analyze(const float* in, float frequency_scale, LpcFrame* frame) {
    Push(in);
    frequency_scale = std::max(kMinFrequencyScale, std::min(kMaxFrequencyScale, frequency_scale));
    Analyze(raw_, kHistory, frequency_scale, frame);
  }

  // Analyzes kUnscaledLength samples, kept from unscaled(), without formant
  // shift.
  void AnalyzeUnscaled(const float* samples, LpcFrame* frame) {
    Analyze(samples, kUnscaledLength, 1.0f, frame);
  }

  // The kUnscaledLength samples ending on the newest one.
  const float* unscaled() const { return raw_ + kHistory - kUnscaledLength; }

 private:
  // Input history: a window read at kMaxFrequencyScale, and the sample
  // before it.
  static const int kHistory = static_cast<int>(window * kMaxFrequencyScale) + 2;

  // Analyzes the window ending on the last of `length` samples of `history`,
  // read every frequency_scale samples.
  void Analyze(const float* history, int length, float frequency_scale, LpcFrame* frame) {
    // Linear interpolation, one sample more than the window for the
    // pre-emphasis. At a scale of 1, the samples are read unchanged.
    float resampled[window + 1];
    for (int i = 0; i <= window; ++i) {
      float position = (length - 1) - (window - i) * frequency_scale;
      int integral = std::min(static_cast<int>(position), length - 2);
      float fractional = position - integral;
      resampled[i] = history[integral] + (history[integral + 1] - history[integral]) * fractional;
    }
    float windowed[window];
    float power = 0.0f;
    for (int i = 0; i < window; ++i) {
      windowed[i] = (resampled[i + 1] - 0.95f * resampled[i]) * window_[i];
      float x = resampled[i + 1] * window_[i];
      power += x * x;
    }
    float r[kMaxOrder + 1] = { 0.0f };
    for (int lag = 0; lag <= order_; ++lag) {
      float acc = 0.0f;
      for (int i = lag; i < window; ++i) acc += windowed[i] * windowed[i - lag];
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

    // Voicing from the zero-crossing rate of the last window input samples,
    // as recorded: vowels cross zero rarely, fricatives (s, sh, f) cross it
    // constantly.
    const float* recent = history + length - window;
    int crossings = 0;
    for (int i = 1; i < window; ++i) {
      crossings += (recent[i] >= 0.0f) != (recent[i - 1] >= 0.0f);
    }
    float zero_crossing_rate = float(crossings) / window;
    frame->noise = std::max(0.0f, std::min(1.0f, (zero_crossing_rate - 0.15f) / 0.15f));
  }

  int order_;
  bool estimate_voicing_;
  float raw_[kHistory];
  float window_[window];
  float window_power_;
  float lag_window_[kMaxOrder + 1];
};

// Pitch-synchronous overlap-add (PSOLA) pitch shifter, for a voice's LPC
// residual: a pulse train at the voice's pitch period.
//
// Analysis marks are one input period apart: each new one goes where the
// guide signal's last period best matches the period before the previous
// mark, within a quarter of the input period. The guide is the voice
// low-passed, whose waveform repeats once a period more reliably than the
// residual's peaks. Output marks are one output period apart, and each takes
// a two-period Hann grain of the residual centred on the latest analysis mark
// at or before it. Unvoiced, both periods are kUnvoicedPeriod, and the grains
// add back up to the input.
class PitchShifter {
 public:
  // The longest period, 59 Hz at 32 kHz (the pitch tracker stops at 60 Hz).
  static const int kMaxPeriod = 544;
  // An output sample is complete once every grain that covers it is placed,
  // and a grain is placed once the input up to its end has arrived.
  static const int kLatency = 2 * kMaxPeriod + 32;

  void Init() {
    std::fill(residual_, residual_ + kRing, 0.0f);
    std::fill(guide_, guide_ + kRing, 0.0f);
    std::fill(out_, out_ + kRing, 0.0f);
    for (int i = 0; i <= kHannSize; ++i) {
      hann_[i] = 0.5f - 0.5f * cosf(2.0f * float(M_PI) * i / kHannSize);
    }
    position_ = 0;
    last_mark_ = 0;
    mark_count_ = 0;
    next_output_mark_ = 0.0f;
  }

  // Consumes a residual sample and a guide sample, and returns the output
  // kLatency samples late. input_period: the voice's pitch period in samples
  // (0: unvoiced). output_period: the wanted one.
  float Process(float residual, float guide, float input_period, float output_period) {
    int n = position_;
    residual_[n & kMask] = residual;
    guide_[n & kMask] = guide;
    position_ = ++n;
    const bool voiced = input_period > 0.0f;
    float t0 = voiced ? std::min(input_period, float(kMaxPeriod)) : kUnvoicedPeriod;
    float t1 = voiced ? std::max(kMinPeriod, std::min(output_period, float(kMaxPeriod))) : t0;
    int input_samples = static_cast<int>(t0 + 0.5f);
    int search = voiced ? input_samples / 4 : 0;

    while (last_mark_ + input_samples + search < n) {
      int period = voiced ? MatchPeriod(input_samples, search) : input_samples;
      last_mark_ += period;
      marks_[mark_count_ % kMarks] = last_mark_;
      mark_periods_[mark_count_ % kMarks] = period;
      ++mark_count_;
    }

    while (mark_count_ > 0 && next_output_mark_ + kMaxPeriod <= n) {
      int t = static_cast<int>(next_output_mark_);
      int k = mark_count_ - 1;
      while (k > 0 && k > mark_count_ - kMarks && marks_[k % kMarks] > t) --k;
      int mark = marks_[k % kMarks];
      int period = mark_periods_[k % kMarks];
      float step = float(kHannSize) / (2 * period);
      for (int i = -period; i < period; ++i) {
        float phase = (i + period + 0.5f) * step;
        int integral = static_cast<int>(phase);
        float w = hann_[integral] + (hann_[integral + 1] - hann_[integral]) * (phase - integral);
        out_[(t + i) & kMask] += residual_[(mark + i) & kMask] * w;
      }
      next_output_mark_ += voiced ? t1 : float(period);
    }

    int o = (n - kLatency) & kMask;
    float y = out_[o];
    out_[o] = 0.0f;
    return y;
  }

 private:
  static const int kRing = 2048;
  static const int kMask = kRing - 1;
  static const int kMarks = 64;
  static const int kHannSize = 256;
  static constexpr float kUnvoicedPeriod = 160.0f;  // 5 ms.
  static constexpr float kMinPeriod = 20.0f;        // 1.6 kHz.
  // A grain's input reaches back from the newest sample by up to a period
  // (placement waits for it), the spacing of analysis marks (a period and a
  // quarter) and half a grain.
  static_assert(kMaxPeriod + kMaxPeriod * 5 / 4 + kMaxPeriod < kRing,
                "a grain's input must still be in the ring");
  static_assert(kLatency < kRing, "the output must still be in the ring");

  // The period after the last mark, from expected - search to
  // expected + search, at which the guide's last `expected` samples best
  // match (normalized correlation) the `expected` samples before the last
  // mark: in steps of 2, then refined by 1, on every 8th sample (the guide
  // is low-passed at about 1 kHz).
  int MatchPeriod(int expected, int search) const {
    int best = expected;
    float best_score = -1e30f;
    for (int period = expected - search; period <= expected + search; period += 2) {
      float score = Match(period, expected);
      if (score > best_score) {
        best_score = score;
        best = period;
      }
    }
    for (int period = best - 1; period <= best + 1; period += 2) {
      float score = Match(period, expected);
      if (score > best_score) {
        best_score = score;
        best = period;
      }
    }
    return best;
  }

  float Match(int period, int length) const {
    float correlation = 0.0f, energy = 1e-12f;
    for (int i = 0; i < length; i += 8) {
      float a = guide_[(last_mark_ - length + i) & kMask];
      float b = guide_[(last_mark_ + period - length + i) & kMask];
      correlation += a * b;
      energy += b * b;
    }
    return correlation / sqrtf(energy);
  }

  float residual_[kRing];
  float guide_[kRing];
  float out_[kRing];  // Grains, overlap-added.
  float hann_[kHannSize + 1];
  int position_;      // Samples consumed.
  int last_mark_;
  int marks_[kMarks];
  int mark_periods_[kMarks];
  int mark_count_;
  float next_output_mark_;
};

class LpcVocoder {
 public:
  struct Settings {
    bool freeze = false;          // Hold the modulator's last voiced window.
    bool whiten_carrier = true;   // False for a carrier made white, whose
                                  // own spectral shape is to be kept.
    float formant_shift = 1.0f;   // Scale of the modulator's envelope in
                                  // frequency, kMinFrequencyScale to
                                  // kMaxFrequencyScale.
    float sibilance = 1.0f;       // Noise blended in unvoiced frames.
    float tone_hz = 1000.0f;      // Corner of the output first-order shelf.
    float tone = 0.25f;           // Shelf gain above tone_hz: 1 = flat,
                                  // 0 = low-pass. 0.25 matches the Warps
                                  // filter bank's spectral balance.
    float dispersion = 0.0f;      // All-pass smearing of the excitation, 0..1.
    int lpc10_order = 0;          // 1 to kLpc10MaxOrder: LPC-10 resynthesis
                                  // with this many coefficients; 0: off.
    float lpc10_fidelity = 0.0f;  // LPC-10, 0: the chips' coefficients,
                                  // frames and held output; 1: unquantized,
                                  // 8 ms frames, reconstructed.
    float natural_voice = 0.0f;   // LPC-10 crossfaded (constant power) to the
                                  // natural voice, 0..1.
    float natural_voice_period = 160.0f;  // In samples.
  };

  void Init(float sample_rate, int modulator_order, int carrier_order,
            float lag_window_hz = 80.0f) {
    sample_rate_ = sample_rate;
    modulator_order_ = modulator_order;
    carrier_order_ = carrier_order;
    modulator_analyzer_.Init(sample_rate, modulator_order, lag_window_hz, true);
    carrier_analyzer_.Init(sample_rate, carrier_order, lag_window_hz, false);
    lpc10_analyzer_.Init(sample_rate / kLpc10Decimation, kLpc10MaxOrder, 0.0f, false);
    lpc10_input_low_pass_.Init(kLpc10LowPassHz, sample_rate);
    lpc10_excitation_low_pass_.Init(kLpc10LowPassHz, sample_rate);
    lpc10_reconstruction_.Init(kLpc10ReconstructionHz, sample_rate);
    lpc10_expected_power_ = lpc10_output_power_ = 0.0f;
    lpc10_power_gain_ = 1.0f;
    lpc10_level_ = lpc10_previous_level_ = 1.0f;
    lpc10_output_gain_ = kLpc10OutputGain;
    std::fill(lpc10_delay_, lpc10_delay_ + kNaturalLatency, 0.0f);
    lpc10_delay_index_ = 0;
    pitch_shifter_.Init();
    std::fill(natural_alignment_, natural_alignment_ + kNaturalAlignment, 0.0f);
    natural_alignment_index_ = 0;
    std::fill(natural_k_, natural_k_ + kMaxOrder + 1, 0.0f);
    std::fill(natural_whiten_state_, natural_whiten_state_ + kMaxOrder + 1, 0.0f);
    std::fill(natural_synth_state_, natural_synth_state_ + kMaxOrder + 1, 0.0f);
    natural_pre_emphasis_state_ = natural_de_emphasis_state_ = 0.0f;
    natural_guide_[0] = natural_guide_[1] = 0.0f;
    natural_input_period_ = analysis_period_ = 0.0f;
    for (int i = 0; i < kFrameHistory; ++i) frame_history_[i] = LpcFrame();
    hop_count_ = 0;
    lpc10_analyzed_ = lpc10_current_ = lpc10_previous_ = LpcFrame();
    std::fill(lpc10_k_, lpc10_k_ + kLpc10MaxOrder + 1, 0.0f);
    std::fill(lpc10_state_, lpc10_state_ + kLpc10MaxOrder + 1, 0.0f);
    lpc10_gain_ = lpc10_previous_gain_ = 0.0f;
    lpc10_de_emphasis_state_ = lpc10_held_ = 0.0f;
    lpc10_frame_hop_ = 0;
    lpc10_phase_ = 0;
    current_ = previous_ = carrier_current_ = carrier_previous_ = LpcFrame();
    std::fill(frozen_window_, frozen_window_ + kFrozenLength, 0.0f);
    analyzed_ = carrier_analyzed_ = LpcFrame();
    std::fill(carrier_k_, carrier_k_ + kMaxOrder + 1, 0.0f);
    std::fill(modulator_k_, modulator_k_ + kMaxOrder + 1, 0.0f);
    std::fill(whiten_state_, whiten_state_ + kMaxOrder + 1, 0.0f);
    std::fill(synth_state_, synth_state_ + kMaxOrder + 1, 0.0f);
    std::fill(dispersion_x_, dispersion_x_ + kDispersionStages, 0.0f);
    std::fill(dispersion_y_, dispersion_y_ + kDispersionStages, 0.0f);
    whitening_gain_ = previous_whitening_gain_ = 1.0f;
    carrier_power_ = error_power_ = 0.0f;
    carrier_pre_emphasis_state_ = 0.0f;
    de_emphasis_state_ = 0.0f;
    tone_state_ = 0.0f;
    noise_state_ = 12345;
    position_ = 0;
    collecting_ = 0;
    analysis_slot_ = 0;
    analysis_formant_shift_ = 1.0f;
    analysis_freeze_ = false;
    analysis_lpc10_ = false;
    analysis_lpc10_fidelity_ = 0.0f;
    peak_rms_ = 0.0f;
    analysis_pending_.store(false);
  }

  // Audio interrupt side: processes size <= kHop samples. When a hop is
  // complete, sets analysis_pending().
  void Process(const float* modulator, const float* carrier, float* out, size_t size,
               const Settings& s) {
    const float tone_coefficient = 1.0f - expf(-2.0f * float(M_PI) * s.tone_hz / sample_rate_);
    const float crossfade = 0.5f * float(M_PI) * s.natural_voice;
    const float lpc10_mix = cosf(crossfade);
    const float natural_mix = sinf(crossfade);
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
        float t_lpc10 = std::min(1.0f,
            float(lpc10_frame_hop_ * kHop + position_ + kCoefficientSubBlock) /
            (Lpc10FrameHops(s.lpc10_fidelity) * kHop));
        float error_ratio = 1.0f;
        for (int i = 1; i <= s.lpc10_order; ++i) {
          lpc10_k_[i] = Lerp(lpc10_previous_.k[i], lpc10_current_.k[i], t_lpc10);
          error_ratio *= 1.0f - lpc10_k_[i] * lpc10_k_[i];
        }
        lpc10_power_gain_ = 1.0f / std::max(error_ratio, 1e-6f);
        if (s.lpc10_order && s.natural_voice > 0.0f) {
          // The frames kNaturalLatency samples ago, as modulator_k_ was then.
          int delayed = (hop_count_ % kFrameHistory + kFrameHistory) * kHop + position_ +
              kCoefficientSubBlock - kNaturalLatency;
          const LpcFrame& to = frame_history_[(delayed / kHop) % kFrameHistory];
          const LpcFrame& from = frame_history_[(delayed / kHop + kFrameHistory - 1) % kFrameHistory];
          float t_natural = float(delayed % kHop) / kHop;
          for (int i = 1; i <= kNaturalOrder; ++i) {
            natural_k_[i] = Lerp(from.k[i], to.k[i], t_natural);
          }
        }
      }
      float t = (position_ + 1.0f) / kHop;
      float whitening_gain = Lerp(previous_whitening_gain_, whitening_gain_, t);
      float carrier_rms = Lerp(carrier_previous_.rms, carrier_current_.rms, t);
      float modulator_gain = Lerp(previous_.gain, current_.gain, t);
      float noise_amount = s.sibilance * Lerp(previous_.noise, current_.noise, t);

      // 1. Whiten the carrier into a flat excitation at the carrier's own
      // level, which follows the carrier sample by sample. Without
      // whitening, the pre-emphasized carrier at its own level.
      float e = (s.whiten_carrier ? Whiten(carrier_pre_emphasized, carrier_k_)
                                  : carrier_pre_emphasized) *
          whitening_gain * kExcitationGain;

      // 2. Blend in noise (uniform) at the carrier's level, for unvoiced
      // frames, at constant power: the two are uncorrelated.
      noise_state_ = noise_state_ * 1664525u + 1013904223u;
      float noise = (float(noise_state_ >> 8) / 16777216.0f - 0.5f) * 3.4641f;
      noise *= carrier_rms * kExcitationGain;
      e = e * sqrtf(1.0f - noise_amount) + noise * sqrtf(noise_amount);
      e = Disperse(e, 0.75f * s.dispersion);

      // 3. Shape with the modulator's envelope, then undo pre-emphasis. For
      // LPC-10, at 8 kHz: every kLpc10Decimation samples, the low-passed
      // excitation with the LPC-10 frame, held until the next (and
      // low-passed, with fidelity), delayed to meet the natural voice and
      // crossfaded to it.
      float voice;
      float lpc10_excitation = lpc10_excitation_low_pass_.Process(e);
      if (s.lpc10_order) {
        float lpc10_voice = 0.0f, natural_voice = 0.0f;
        if (s.natural_voice < 1.0f) {
          lpc10_voice = Lpc10Voice(lpc10_excitation, t, s);
        }
        if (s.natural_voice > 0.0f) {
          natural_voice = NaturalVoice(modulator[n], s.natural_voice_period);
        }
        voice = lpc10_mix * lpc10_voice + natural_mix * natural_voice;
      } else {
        float y = Synthesize(e * modulator_gain, modulator_k_);
        de_emphasis_state_ = y + 0.95f * de_emphasis_state_;
        voice = de_emphasis_state_;
      }
      lpc10_phase_ = (lpc10_phase_ + 1) % kLpc10Decimation;

      // 4. Tone: first-order high shelf. Whitening removed the carrier's own
      // high-frequency roll-off; this restores as much of it as wanted.
      tone_state_ += tone_coefficient * (voice - tone_state_);
      float shelved = tone_state_ + s.tone * (voice - tone_state_);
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
  // modulator_pitch_hz: the pitch of the same hop (0: unvoiced), for the
  // natural voice.
  void Analyze(float modulator_pitch_hz) {
    const int slot = analysis_slot_;
    analysis_period_ = modulator_pitch_hz > 0.0f ? sample_rate_ / modulator_pitch_hz : 0.0f;
    if (analysis_freeze_) {
      modulator_analyzer_.Push(hop_modulator_[slot]);
      modulator_analyzer_.AnalyzeUnscaled(frozen_window_, &analyzed_);
    } else {
      modulator_analyzer_.Analyze(hop_modulator_[slot], analysis_formant_shift_, &analyzed_);
      // Freeze holds the last voiced window that was within kFreezeLevel of
      // the recent peak level, not the current one, which may be silence, a
      // consonant or the fading end of a note. The peak decays by kPeakDecay
      // per hop.
      bool voiced = analyzed_.noise < 0.5f;
      peak_rms_ = std::max(voiced ? analyzed_.rms : 0.0f, peak_rms_ * kPeakDecay);
      if (voiced && analyzed_.rms > kFreezeMinRms && analyzed_.rms >= kFreezeLevel * peak_rms_) {
        const float* unscaled = modulator_analyzer_.unscaled();
        std::copy(unscaled, unscaled + kFrozenLength, frozen_window_);
      }
    }
    carrier_analyzer_.Analyze(hop_carrier_[slot], 1.0f, &carrier_analyzed_);
    float decimated[kLpc10Hop];
    for (int i = 0; i < kHop; ++i) {
      float x = lpc10_input_low_pass_.Process(hop_modulator_[slot][i]);
      if (i % kLpc10Decimation == kLpc10Decimation - 1) decimated[i / kLpc10Decimation] = x;
    }
    if (analysis_lpc10_) {
      lpc10_analyzer_.Analyze(decimated, analysis_formant_shift_, &lpc10_analyzed_);
      QuantizeLpc10(&lpc10_analyzed_, analysis_lpc10_fidelity_);
    } else {
      lpc10_analyzer_.Push(decimated);
    }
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
  static constexpr float kLpc10LowPassHz = 3400.0f;
  // The excitation low-passed to kLpc10LowPassHz keeps about 3.4 / 16 of its
  // power: brought back to that of a flat excitation at 8 kHz.
  static constexpr float kLpc10ExcitationGain = 2.17f;
  // To the vocoder's level, as measured on a voice at high orders; low
  // orders come out louder, by up to kLpc10LowOrderDb at a fidelity of 0
  // (order 3 in VOICE_MODEL_LPC10), which is taken off up to a fidelity of
  // kLpc10LowOrderFidelity.
  static constexpr float kLpc10OutputGain = 1.03f;
  static constexpr float kLpc10LowOrderDb = 3.7f;
  static constexpr float kLpc10LowOrderFidelity = 0.45f;
  static constexpr float kLpc10GainStepDb = 2.0f;  // Energy quantization.
  static constexpr float kLpc10ReconstructionHz = 3800.0f;
  // The leveler's correction, at most this either way.
  static constexpr float kLpc10MaxLevel = 4.0f;
  static constexpr float kNaturalGain = 1.03f;  // To the LPC-10 voice's level.
  // The natural voice's whitening and synthesis: the first kNaturalOrder of
  // the modulator's coefficients, as many as keep its CPU affordable. A lower
  // order leaves more of the formants in the residual, to be re-pitched.
  static const int kNaturalOrder = 24;
  // The natural voice's delay after the frames' usual one.
  static const int kNaturalLatency = PitchShifter::kLatency;
  // The modulator's delay to meet its frame: from an analysis window's centre
  // to where Process() is halfway between that frame and the next.
  static const int kNaturalAlignment = kWindow / 2 + 2 * kHop;
  // Frames back to kNaturalLatency before the oldest sub-block of a hop.
  static const int kFrameHistory = 8;
  static_assert(kNaturalLatency + kHop < (kFrameHistory - 1) * kHop,
                "the natural voice's frames must still be in the history");
  static_assert(kHop % kCoefficientSubBlock == 0, "kHop must be a multiple of the sub-block");

  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

  // At a hop boundary: adopts the frames analyzed from the hop before last,
  // and hands the hop just completed to Analyze().
  void StartHop(const Settings& s) {
    previous_ = current_;
    carrier_previous_ = carrier_current_;
    previous_whitening_gain_ = whitening_gain_;
    bool analyzed = !analysis_pending_.load(std::memory_order_acquire);
    if (++lpc10_frame_hop_ >= Lpc10FrameHops(s.lpc10_fidelity)) {
      lpc10_frame_hop_ = 0;
      lpc10_previous_ = lpc10_current_;
      // The frame analyzed from the hop before last, or, if the analysis is
      // late, the current one again.
      if (analyzed) lpc10_current_ = lpc10_analyzed_;
    }
    if (s.lpc10_order) {
      lpc10_previous_gain_ = Lpc10Gain(lpc10_previous_, s.lpc10_order);
      lpc10_gain_ = Lpc10Gain(lpc10_current_, s.lpc10_order);
      float trim = std::max(0.0f, 1.0f - s.lpc10_fidelity / kLpc10LowOrderFidelity);
      lpc10_output_gain_ = kLpc10OutputGain * powf(10.0f, -kLpc10LowOrderDb * trim / 20.0f);
    }
    // The leveler: the hop's output power against the frames' prediction
    // (the excitation's power times the filter's power gain for white
    // excitation) sets the next hop's correction.
    lpc10_previous_level_ = lpc10_level_;
    if (lpc10_expected_power_ > 1e-10f && lpc10_output_power_ > 1e-10f) {
      lpc10_level_ = std::max(1.0f / kLpc10MaxLevel, std::min(kLpc10MaxLevel,
          sqrtf(lpc10_expected_power_ / lpc10_output_power_)));
    }
    lpc10_expected_power_ = lpc10_output_power_ = 0.0f;
    if (analyzed) {
      current_ = analyzed_;
      carrier_current_ = carrier_analyzed_;
      natural_input_period_ = analysis_period_;
      // Undoes the whitening's loss of level, which depends on the carrier's
      // spectrum but not on its level: the ratio of the carrier's power to
      // its prediction error's, each averaged over hops with
      // kWhiteningAverage. A single hop's ratio would do for a steady
      // carrier, but below about 33 Hz some hops hold no edge of a saw or
      // pulse, so their error is near zero and their ratio is huge. Without
      // whitening, the pre-emphasized carrier stands for the error. Held
      // while the carrier is silent.
      const LpcFrame& c = carrier_current_;
      float error = s.whiten_carrier ? c.gain : c.emphasized_rms;
      carrier_power_ += kWhiteningAverage * (c.rms * c.rms - carrier_power_);
      error_power_ += kWhiteningAverage * (error * error - error_power_);
      if (error_power_ > 1e-10f) {
        whitening_gain_ = sqrtf(carrier_power_ / error_power_);
      }
    }
    ++hop_count_;
    frame_history_[hop_count_ % kFrameHistory] = current_;
    analysis_formant_shift_ = s.formant_shift;
    analysis_freeze_ = s.freeze;
    analysis_lpc10_ = s.lpc10_order && s.natural_voice < 1.0f;
    analysis_lpc10_fidelity_ = s.lpc10_fidelity;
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

  // A frame's prediction error at `order` coefficients, from its error at
  // all of them, quantized in kLpc10GainStepDb steps.
  static float Lpc10Gain(const LpcFrame& frame, int order) {
    float error_ratio = 1.0f;
    for (int i = order + 1; i <= kLpc10MaxOrder; ++i) {
      error_ratio *= 1.0f - frame.k[i] * frame.k[i];
    }
    float gain = frame.gain / sqrtf(std::max(error_ratio, 1e-6f));
    float steps = roundf(20.0f * log10f(std::max(gain, 1e-6f)) / kLpc10GainStepDb);
    return powf(10.0f, steps * kLpc10GainStepDb / 20.0f);
  }

  // LPC-10 frames of kLpc10FrameHops hops below a fidelity of 0.5, then 2,
  // then 1 from 0.8.
  static int Lpc10FrameHops(float fidelity) {
    return fidelity < 0.5f ? kLpc10FrameHops : fidelity < 0.8f ? 2 : 1;
  }

  // The LPC-10 voice, kNaturalLatency late. t: the position in the hop.
  float Lpc10Voice(float excitation, float t, const Settings& s) {
    if (lpc10_phase_ == 0) {
      float t_lpc10 = std::min(1.0f, float(lpc10_frame_hop_ * kHop + position_ + 1) /
          (Lpc10FrameHops(s.lpc10_fidelity) * kHop));
      float gain = Lerp(lpc10_previous_gain_, lpc10_gain_, t_lpc10);
      float x = excitation * gain * kLpc10ExcitationGain;
      float y = SynthesisLattice(x, lpc10_k_, s.lpc10_order, lpc10_state_);
      lpc10_expected_power_ += x * x * lpc10_power_gain_;
      lpc10_output_power_ += y * y;
      lpc10_de_emphasis_state_ = y + 0.95f * lpc10_de_emphasis_state_;
      lpc10_held_ = lpc10_de_emphasis_state_ * lpc10_output_gain_ *
          Lerp(lpc10_previous_level_, lpc10_level_, t);
    }
    // Held, crossfading to reconstructed from a fidelity of 0.4 to 0.9.
    float reconstructed = lpc10_reconstruction_.Process(lpc10_held_);
    float smooth = std::max(0.0f, std::min(1.0f, (s.lpc10_fidelity - 0.4f) / 0.5f));
    float voice = lpc10_held_ + smooth * (reconstructed - lpc10_held_);
    float delayed = lpc10_delay_[lpc10_delay_index_];
    lpc10_delay_[lpc10_delay_index_] = voice;
    lpc10_delay_index_ = (lpc10_delay_index_ + 1) % kNaturalLatency;
    return delayed;
  }

  // The natural voice: the modulator, pre-emphasized and delayed to meet its
  // frame, whitened by it, re-pitched, shaped by the frame of kNaturalLatency
  // ago, and de-emphasized.
  float NaturalVoice(float modulator, float period) {
    float pre_emphasized = modulator - 0.95f * natural_pre_emphasis_state_;
    natural_pre_emphasis_state_ = modulator;
    float aligned = natural_alignment_[natural_alignment_index_];
    natural_alignment_[natural_alignment_index_] = pre_emphasized;
    natural_alignment_index_ = (natural_alignment_index_ + 1) % kNaturalAlignment;
    float residual = AnalysisLattice(aligned, modulator_k_, kNaturalOrder, natural_whiten_state_);
    // The guide: two one-pole low-passes at about 1 kHz.
    natural_guide_[0] += kNaturalGuide * (aligned - natural_guide_[0]);
    natural_guide_[1] += kNaturalGuide * (natural_guide_[0] - natural_guide_[1]);
    float x = pitch_shifter_.Process(residual, natural_guide_[1], natural_input_period_, period);
    float y = SynthesisLattice(x, natural_k_, kNaturalOrder, natural_synth_state_);
    natural_de_emphasis_state_ = y + 0.95f * natural_de_emphasis_state_;
    return natural_de_emphasis_state_ * kNaturalGain;
  }

  // The TMS5220's bit depths for its ten reflection coefficients (5, 5, 4,
  // 4, 4, 4, 4, 3, 3, 3), and 3 beyond, each quantized uniformly in arcsine
  // (the chips' tables are denser near +-1), with a level at zero, so that a
  // coefficient the voice does not need adds nothing, and as many either side
  // as the bits allow short of |k| = 1 (one code is unused). Above a fidelity
  // of 0.3, up to 8 bits more; unquantized at 1.
  static void QuantizeLpc10(LpcFrame* frame, float fidelity) {
    float extra_bits = 8.0f * std::max(0.0f, (fidelity - 0.3f) / 0.7f);
    if (extra_bits >= 8.0f) return;
    float scale = exp2f(extra_bits);
    for (int i = 1; i <= kLpc10MaxOrder; ++i) {
      float levels = (i <= 2 ? 32 : i <= 7 ? 16 : 8) * scale;
      float step = float(M_PI) / levels;
      int largest = static_cast<int>(levels / 2 - 0.5f);
      int level = static_cast<int>(roundf(asinf(frame->k[i]) / step));
      level = std::max(-largest, std::min(largest, level));
      frame->k[i] = sinf(level * step);
    }
  }

  // Lattice FIR: e = A(z) x.
  static float AnalysisLattice(float x, const float* k, int order, float* state) {
    float f = x, b = x;
    for (int i = 1; i <= order; ++i) {
      float delayed = state[i - 1];
      state[i - 1] = b;
      float f_next = f + k[i] * delayed;
      b = delayed + k[i] * f;
      f = f_next;
    }
    return f;
  }

  // Lattice IIR: y = e / A(z). Stable as long as |k| < 1.
  static float SynthesisLattice(float e, const float* k, int order, float* state) {
    float f = e;
    for (int i = order; i >= 1; --i) {
      f -= k[i] * state[i - 1];
      state[i] = state[i - 1] + k[i] * f;
    }
    state[0] = f;
    return f;
  }

  float Whiten(float x, const float* k) {
    return AnalysisLattice(x, k, carrier_order_, whiten_state_);
  }

  float Synthesize(float e, const float* k) {
    return SynthesisLattice(e, k, modulator_order_, synth_state_);
  }

  float sample_rate_;
  int modulator_order_;
  int carrier_order_;
  LpcAnalyzer<kHop, kWindow> modulator_analyzer_;
  LpcAnalyzer<kHop, kWindow> carrier_analyzer_;
  LpcAnalyzer<kLpc10Hop, kLpc10Window> lpc10_analyzer_;
  ButterworthLowPass lpc10_input_low_pass_;  // Analyze() side.

  // Written by Analyze(), read by StartHop() while no analysis is pending.
  LpcFrame analyzed_, carrier_analyzed_, lpc10_analyzed_;
  float hop_modulator_[2][kHop];
  float hop_carrier_[2][kHop];
  int collecting_;     // Hop buffer that Process() fills.
  int analysis_slot_;  // Hop buffer that Analyze() reads.
  float analysis_formant_shift_;  // Settings::formant_shift for Analyze().
  bool analysis_freeze_;          // Settings::freeze for Analyze().
  bool analysis_lpc10_;           // Whether the LPC-10 voice plays.
  float analysis_lpc10_fidelity_;  // Settings::lpc10_fidelity for Analyze().
  float analysis_period_;          // Of the hop Analyze() last analyzed.
  std::atomic<bool> analysis_pending_;

  // Analyze() side: the window that freeze holds, and the recent peak RMS of
  // the voiced modulator frames.
  static const int kFrozenLength = LpcAnalyzer<kHop, kWindow>::kUnscaledLength;
  float frozen_window_[kFrozenLength];
  float peak_rms_;

  LpcFrame current_, previous_;
  LpcFrame frame_history_[kFrameHistory];  // current_ at each hop.
  int hop_count_;
  LpcFrame carrier_current_, carrier_previous_;
  float carrier_k_[kMaxOrder + 1];
  float modulator_k_[kMaxOrder + 1];
  float whiten_state_[kMaxOrder + 1];
  float synth_state_[kMaxOrder + 1];
  float dispersion_x_[kDispersionStages];
  float dispersion_y_[kDispersionStages];
  float whitening_gain_, previous_whitening_gain_;
  float carrier_power_, error_power_;  // Averages for whitening_gain_.
  float carrier_pre_emphasis_state_;
  float de_emphasis_state_;
  float tone_state_;
  uint32_t noise_state_;
  int position_;  // Sample within the current hop.

  LpcFrame lpc10_current_, lpc10_previous_;
  ButterworthLowPass lpc10_excitation_low_pass_;
  float lpc10_k_[kLpc10MaxOrder + 1];
  float lpc10_state_[kLpc10MaxOrder + 1];
  float lpc10_gain_, lpc10_previous_gain_;
  float lpc10_de_emphasis_state_;
  float lpc10_held_;     // The 8 kHz output, held for kLpc10Decimation samples.
  int lpc10_frame_hop_;  // Hop within the current LPC-10 frame.
  int lpc10_phase_;      // Sample within the current 8 kHz period.
  ButterworthLowPass lpc10_reconstruction_;
  float lpc10_expected_power_, lpc10_output_power_;  // The leveler's, this hop.
  float lpc10_power_gain_;  // Of the current LPC-10 coefficients.
  float lpc10_level_, lpc10_previous_level_;
  float lpc10_output_gain_;
  float lpc10_delay_[kNaturalLatency];
  int lpc10_delay_index_;

  static constexpr float kNaturalGuide = 0.18f;  // About 1 kHz at 32 kHz.
  PitchShifter pitch_shifter_;
  float natural_alignment_[kNaturalAlignment];
  int natural_alignment_index_;
  float natural_k_[kMaxOrder + 1];
  float natural_whiten_state_[kMaxOrder + 1];
  float natural_synth_state_[kMaxOrder + 1];
  float natural_pre_emphasis_state_;
  float natural_de_emphasis_state_;
  float natural_guide_[2];
  float natural_input_period_;  // The modulator's pitch period (0: unvoiced).
};

}  // namespace warps

#endif  // WARPS_DSP_LPC_VOCODER_H_
