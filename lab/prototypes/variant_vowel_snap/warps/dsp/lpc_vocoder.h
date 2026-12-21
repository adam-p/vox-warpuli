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
// modulator. The voice itself holds the frozen vowel: when freezing starts,
// two pitch periods of the window's prediction error (one glottal pulse at
// their centre) become a grain, which is overlap-added every
// Settings::freeze_period samples as the excitation, at the carrier's level;
// without Settings::freeze_grain, the carrier stays the excitation.
//
// Scan (Settings::freeze with Settings::freeze_scan): every hop's frame louder
// than kFreezeMinRms joins a ring of kScanFrames, so that pauses do not. Frozen,
// the ring stops being written and the frames are played from it, with the
// carrier as the excitation, at Settings::freeze_position, 0 the oldest and 1
// the newest, moved by Settings::freeze_offset_seconds of voice (Modulator's
// wander), reflection coefficients and levels interpolated. Each frame also
// keeps the note followed when it was analyzed (Analyze()'s note), played back
// at the same place (scan_note()), so that following the voice, the frozen
// melody moves with the frozen words. Either kind of
// freeze stays live until it has
// something to hold: a voiced window, or kScanMinFrames frames. A frame's
// formants are those found while it was analyzed: only the formant filter finds
// them, and other frames hold the last found.
//
// The formant filter (Settings::formant_filter): in place of the whole
// envelope, two resonators at the voice's first two formants. Every hop,
// Analyze() finds F1 and F2 from the roots of an order-kFormantOrder model
// at 8 kHz (the modulator low-passed and decimated, analyzed without formant
// shift and without a lag window): the lowest two narrow resonances
// (bandwidth under kMaxFormantBandwidthHz), F1 from 200 Hz to 1.1 kHz, F2
// above it to 3.2 kHz; then moved by the formant shift; held through unvoiced
// and quiet frames. Process() makes the voice from the excitation with a
// FormantFilter (formant_filter.h) at those frequencies, weighted by the
// vocoder's envelope's height at each, with Settings::formant_effects;
// unvoiced frames (consonants) take the same path, the excitation being noise
// there.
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
#include <complex>
#include <cstddef>
#include <cstdint>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/filter.h"

// Beside this file, not "warps/dsp/...": the lab's tools include this header
// alone into builds where "warps/..." is stock Warps.
#include "formant_filter.h"
#include "lanes.h"

extern float web_tests[];

namespace warps {

const int kMaxOrder = 64;
const int kHop = 256;
const int kWindow = 768;
constexpr float kMinFrequencyScale = 0.5f;
const int kFormantDecimation = 4;  // 8 kHz at 32 kHz, for the formant filter.
const int kFormantHop = kHop / kFormantDecimation;
const int kFormantWindow = kWindow / kFormantDecimation;
constexpr float kMaxFrequencyScale = 2.0f;
// The main output's gain, +10 dB, into a soft clip that reaches full scale. A
// voice at the level the vocoder is tuned for (about -32 dBFS RMS) came out
// with the louder half of the speech at about -30 dBFS and peaks at about
// -14 dBFS: too quiet beside other modules ("When I take Plaits output and
// adjust my headphones to a comfortable level and then switch to listening to
// Warps, it's too quiet", Adam, 2026-11-23). The channel vocoder's output
// takes it too, before its limiter.
constexpr float kOutputGain = 3.1623f;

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
  float noise;             // 0 = voiced, 1 = unvoiced.
  float formant_hz[2];        // The formant filter's F1 and F2.
  float formant_amplitude[2]; // The envelope's height at each, 1 / |A|.
  // The formant filter's level reference's gain (LpcVocoder's
  // FormantLevelCorrection()), worked out in the formant filter zone only.
  float formant_level = 1.0f;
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
#if WARPS_LANES
    // kLanesPadding zeros ahead of the window: see CorrelateLanes().
    alignas(8) float padded[kLanesPadding + window + 1];
    std::fill(padded, padded + kLanesPadding, 0.0f);
    float* const resampled = padded + kLanesPadding;
#else
    float resampled[window + 1];
#endif
    int first_interpolated = 0;
    if (frequency_scale == 1.0f) {
      // No shift: every position but the last is a whole sample, where the
      // interpolation below gives that sample exactly. Copied, as the
      // conversion to an integer a sample costs on the Deluge's Cortex-A9.
      std::copy(history + length - 1 - window, history + length - 1, resampled);
      first_interpolated = window;
    }
    for (int i = first_interpolated; i <= window; ++i) {
      float position = (length - 1) - (window - i) * frequency_scale;
      int integral = std::min(static_cast<int>(position), length - 2);
      float fractional = position - integral;
      resampled[i] = history[integral] + (history[integral + 1] - history[integral]) * fractional;
    }
    // Pre-emphasized and windowed in place (each sample reads only itself and
    // the next): the stack holds one window, not two.
    float* windowed = resampled;
#if WARPS_LANES
    const float power = WindowLanes(resampled);
#else
    float power = 0.0f;
    for (int i = 0; i < window; ++i) {
      const float next = resampled[i + 1];
      float x = next * window_[i];
      power += x * x;
      windowed[i] = (next - 0.95f * resampled[i]) * window_[i];
    }
#endif
    float r[kMaxOrder + 1] = { 0.0f };
    int lag = 0;
#if WARPS_LANES
    for (; order_ + 1 - lag > 12; lag += 16) CorrelateLanes<4>(windowed, lag, r);
    switch ((order_ + 1 - lag + 3) / 4) {
      case 3: CorrelateLanes<3>(windowed, lag, r); break;
      case 2: CorrelateLanes<2>(windowed, lag, r); break;
      case 1: CorrelateLanes<1>(windowed, lag, r); break;
      default: break;
    }
#else
    // Four lags at a time, and the last four to seven together.
    for (; order_ + 1 - lag >= 8; lag += 4) CorrelateFourLags(windowed, lag, r);
    switch (order_ + 1 - lag) {
      case 7: CorrelateLastLags<7>(windowed, lag, r); break;
      case 6: CorrelateLastLags<6>(windowed, lag, r); break;
      case 5: CorrelateLastLags<5>(windowed, lag, r); break;
      case 4: CorrelateFourLags(windowed, lag, r); break;
      case 3: CorrelateLastLags<3>(windowed, lag, r); break;
      case 2: CorrelateLastLags<2>(windowed, lag, r); break;
      case 1: CorrelateLastLags<1>(windowed, lag, r); break;
      default: break;
    }
#endif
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
    int i = 1;
#if WARPS_LANES
    for (; i + 4 <= window; i += 4) {
      crossings += lanes::CountDifferent(
          lanes::Positive(lanes::Neg(lanes::Load(recent + i))),
          lanes::Positive(lanes::Neg(lanes::Load(recent + i - 1))));
    }
#endif
    for (; i < window; ++i) {
      crossings += (recent[i] >= 0.0f) != (recent[i - 1] >= 0.0f);
    }
    float zero_crossing_rate = float(crossings) / window;
    frame->noise = std::max(0.0f, std::min(1.0f, (zero_crossing_rate - 0.15f) / 0.15f));
  }

#if WARPS_LANES
  static const int kLanesPadding = 16;
  static_assert(window % 4 == 0, "the lanes take the window four samples at a time");

  // Pre-emphasizes and windows x in place; returns the power of the window
  // without pre-emphasis. The squares are made four at a time, then added one
  // by one, in order.
  float WindowLanes(float* x) const {
    using namespace lanes;
    float power = 0.0f;
    const F4 emphasis = Dup(0.95f);
    alignas(8) float squares[32];
    static_assert(window % 32 == 0, "the window must be whole runs of squares");
    for (int run = 0; run < window; run += 32) {
      for (int i = 0; i < 32; i += 4) {
        const F4 w = Load(window_ + run + i);
        const F4 next = Load(x + run + i + 1);
        const F4 windowed = Mul(next, w);
        Store(squares + i, Mul(windowed, windowed));
        Store(x + run + i, Mul(Sub(next, Mul(emphasis, Load(x + run + i))), w));
      }
      for (int i = 0; i < 32; ++i) power += squares[i];
    }
    return power;
  }

  // The autocorrelation at lags lag to lag + 4 * groups - 1 (lag a multiple of
  // 4; those up to order_ go into r, lag-windowed). A group's sums are a
  // vector, lag + 3 in lane 0 down to lag in lane 3, so that a sample's four
  // partners are four consecutive samples: at every fourth sample, aligned
  // vectors; between, the same vectors shifted. (Unaligned loads for them
  // measured slower than the scalar code.) The partners before the window are
  // the zeros ahead of it, which change no sum. Each lag's sum takes its
  // products in the scalar code's order.
  template <int groups>
  void CorrelateLanes(const float* w, int lag, float* r) const {
    using namespace lanes;
    F4 sums[groups];
    // partners[g]: the samples from i - lag - 4 * g on.
    F4 partners[groups + 1];
#pragma GCC unroll 8
    for (int g = 0; g < groups; ++g) sums[g] = Dup(0.0f);
#pragma GCC unroll 8
    for (int g = 1; g <= groups; ++g) partners[g] = Load(w - 4 * g);
    for (int i = lag; i < window; i += 4) {
      const F4 x = Load(w + i);
      partners[0] = Load(w + i - lag);
#pragma GCC unroll 8
      for (int g = 0; g < groups; ++g) sums[g] = MulAddLane<0>(sums[g], Shift<1>(partners[g + 1], partners[g]), x);
#pragma GCC unroll 8
      for (int g = 0; g < groups; ++g) sums[g] = MulAddLane<1>(sums[g], Shift<2>(partners[g + 1], partners[g]), x);
#pragma GCC unroll 8
      for (int g = 0; g < groups; ++g) sums[g] = MulAddLane<2>(sums[g], Shift<3>(partners[g + 1], partners[g]), x);
#pragma GCC unroll 8
      for (int g = 0; g < groups; ++g) sums[g] = MulAddLane<3>(sums[g], partners[g], x);
#pragma GCC unroll 8
      for (int g = groups; g > 0; --g) partners[g] = partners[g - 1];
    }
    float sum[4 * groups];
#pragma GCC unroll 8
    for (int g = 0; g < groups; ++g) Store(sum + 4 * g, sums[g]);
    for (int l = lag; l <= order_ && l < lag + 4 * groups; ++l) {
      r[l] = sum[(l - lag) ^ 3] * lag_window_[l];  // The lanes run backwards.
    }
  }
#endif

  // The autocorrelation at lags lag to lag + 3, into r, lag-windowed. The four
  // sums do not wait on each other, each sample is loaded once for the four,
  // and the lagged samples are kept in registers as they slide along, four
  // samples at a time, so that each of those is loaded once too. (One lag at
  // a time, each multiply-add waited on the last: about 8 cycles each on the
  // M4, half of a hop's analysis.)
  void CorrelateFourLags(const float* w, int lag, float* r) const {
    float a0 = w[lag] * w[0];
    float a1 = w[lag + 1] * w[0];
    float a2 = w[lag + 2] * w[0];
    float a3 = 0.0f;
    a0 += w[lag + 1] * w[1];
    a0 += w[lag + 2] * w[2];
    a1 += w[lag + 2] * w[1];
    float d1 = w[2], d2 = w[1], d3 = w[0];  // w[i - lag - 1 to 3], for the next i.
    int i = lag + 3;
    for (; i + 4 <= window; i += 4) {
      const float e0 = w[i - lag], e1 = w[i + 1 - lag], e2 = w[i + 2 - lag], e3 = w[i + 3 - lag];
      const float x0 = w[i], x1 = w[i + 1], x2 = w[i + 2], x3 = w[i + 3];
      a0 += x0 * e0; a1 += x0 * d1; a2 += x0 * d2; a3 += x0 * d3;
      a0 += x1 * e1; a1 += x1 * e0; a2 += x1 * d1; a3 += x1 * d2;
      a0 += x2 * e2; a1 += x2 * e1; a2 += x2 * e0; a3 += x2 * d1;
      a0 += x3 * e3; a1 += x3 * e2; a2 += x3 * e1; a3 += x3 * e0;
      d1 = e3;
      d2 = e2;
      d3 = e1;
    }
    for (; i < window; ++i) {
      const float x = w[i], e = w[i - lag];
      a0 += x * e; a1 += x * d1; a2 += x * d2; a3 += x * d3;
      d3 = d2;
      d2 = d1;
      d1 = e;
    }
    r[lag] = a0 * lag_window_[lag];
    r[lag + 1] = a1 * lag_window_[lag + 1];
    r[lag + 2] = a2 * lag_window_[lag + 2];
    r[lag + 3] = a3 * lag_window_[lag + 3];
  }

  // The autocorrelation at lags lag to lag + lags - 1, into r, lag-windowed:
  // the last lags, too few to be worth CorrelateFourLags() again.
  template <int lags>
  void CorrelateLastLags(const float* w, int lag, float* r) const {
    float a[lags] = { };
    for (int i = lag; i < lag + lags - 1; ++i) {
      for (int n = 0; n <= i - lag; ++n) a[n] += w[i] * w[i - lag - n];
    }
    for (int i = lag + lags - 1; i < window; ++i) {
      const float x = w[i];
      for (int n = 0; n < lags; ++n) a[n] += x * w[i - lag - n];
    }
    for (int n = 0; n < lags; ++n) r[lag + n] = a[n] * lag_window_[lag + n];
  }

  int order_;
  bool estimate_voicing_;
  float raw_[kHistory];
  float window_[window];
  float window_power_;
  float lag_window_[kMaxOrder + 1];
};

class LpcVocoder {
 public:
  struct Settings {
    bool freeze = false;          // Hold the modulator's voice.
    bool freeze_scan = false;     // Frozen: scan the ring of frames, rather
                                  // than repeat the last voiced window's grain.
    float freeze_position = 0.0f; // Scan: 0 the oldest frame, 1 the newest.
    float freeze_offset_seconds = 0.0f;  // Scan: seconds of voice added.
    bool carrier_changing = false;  // The carrier is changing kind: the
                                  // whitening gain takes each frame as it comes.
    float excitation_trim = 1.0f;  // On the carrier's excitation, not on
                                  // the noise for unvoiced frames.
    float freeze_period = 160.0f; // Freeze: the held voice's period, in
                                  // samples.
    bool freeze_grain = true;     // Frozen without the scan: the grain as
                                  // the excitation; false, the carrier.
    bool whiten_carrier = true;   // False for a carrier made white, whose
                                  // own spectral shape is to be kept. A
                                  // change crossfades over
                                  // kWhitenFadeSeconds.
    float formant_shift = 1.0f;   // Scale of the modulator's envelope in
                                  // frequency, kMinFrequencyScale to
                                  // kMaxFrequencyScale.
    float sibilance = 1.0f;       // Noise blended in unvoiced frames.
    float tone_hz = 1000.0f;      // Corner of the output first-order shelf.
    float tone = 0.25f;           // Shelf gain above tone_hz: 1 = flat,
                                  // 0 = low-pass. 0.25 matches the Warps
                                  // filter bank's spectral balance.
    float dispersion = 0.0f;      // All-pass smearing of the excitation, 0..1.
    bool synthesize = true;       // False: the hops are collected (for the
                                  // pitch tracker), but neither analyzed
                                  // nor made into a voice (the output is
                                  // silent).
    bool formant_filter = false;  // Two resonators in place of the envelope.
    // The formant filter's effects (FormantEffect), each 0 to 1.
    float formant_effects[FORMANT_EFFECT_LAST] = {};
    float formant_period = 160.0f;  // The note's period, in samples, whose
                                    // harmonics the formant filter's
                                    // overtones and plucks take.
    // The whisper's: other whisperers, the voice's frames from up to 280 ms
    // ago on noise of their own, joining one after another (0 to 1); the
    // envelope following the voice slowly, 20 ms to 2 s (0 to 1).
    float crowd = 0.0f;
    float smear = 0.0f;
  };

  void Init(float sample_rate, int modulator_order, int carrier_order,
            float lag_window_hz = 80.0f) {
    sample_rate_ = sample_rate;
    modulator_order_ = modulator_order;
    carrier_order_ = carrier_order;
    modulator_analyzer_.Init(sample_rate, modulator_order, lag_window_hz, true);
    carrier_analyzer_.Init(sample_rate, carrier_order, lag_window_hz, false);
    formant_analyzer_.Init(sample_rate / kFormantDecimation, kFormantOrder, 0.0f, false);
    formant_input_low_pass_.Init(kFormantLowPassHz, sample_rate);
    formant_model_ = LpcFrame();
    current_ = previous_ = carrier_current_ = carrier_previous_ = LpcFrame();
    std::fill(frozen_window_, frozen_window_ + kFrozenLength, 0.0f);
    frozen_period_ = 0.0f;
    std::fill(grain_, grain_ + kMaxGrainLength, 0.0f);
    grain_length_ = 0;
    grain_energy_ = 0.0f;
    grain_built_ = false;
    grain_playing_ = false;
    scan_write_ = scan_count_ = 0;
    scan_position_ = 0.0f;
    scanning_ = false;
    scan_note_ = 0.0f;
    analysis_freeze_scan_ = false;
    analysis_freeze_position_ = 0.0f;
    analysis_freeze_offset_seconds_ = 0.0f;
    std::fill(grain_output_, grain_output_ + kGrainOutputSize, 0.0f);
    grain_output_position_ = 0;
    grain_countdown_ = 0.0f;
    analyzed_ = carrier_analyzed_ = LpcFrame();
    std::fill(carrier_k_, carrier_k_ + kMaxOrder + 1, 0.0f);
    std::fill(modulator_k_, modulator_k_ + kMaxOrder + 1, 0.0f);
    std::fill(whiten_state_, whiten_state_ + kMaxOrder + 1, 0.0f);
    std::fill(synth_state_, synth_state_ + kMaxOrder + 1, 0.0f);
    std::fill(dispersion_x_, dispersion_x_ + kDispersionStages, 0.0f);
    std::fill(dispersion_y_, dispersion_y_ + kDispersionStages, 0.0f);
    whitening_gain_ = previous_whitening_gain_ = 1.0f;
    whiten_mix_ = -1.0f;  // Set by the first Process().
    carrier_power_ = error_power_ = 0.0f;
    carrier_pre_emphasis_state_ = 0.0f;
    de_emphasis_state_ = 0.0f;
    tone_state_ = 0.0f;
    noise_state_ = 12345;
    crowd_write_ = crowd_count_ = 0;
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& voice = crowd_[v];
      std::fill(voice.k, voice.k + kCrowdOrder + 1, 0.0f);
      std::fill(voice.state, voice.state + kCrowdOrder + 1, 0.0f);
      std::fill(voice.whiten_state, voice.whiten_state + kCrowdWhitenOrder + 1, 0.0f);
      voice.previous_gain = voice.gain = voice.pre_emphasis = voice.de_emphasis = 0.0f;
      voice.noise = 54321u * (v + 1);
      voice.active = false;
    }
    std::fill(smeared_k_, smeared_k_ + kMaxOrder + 1, 0.0f);
    smeared_power_ = 0.0f;
    smear_makeup_ = 1.0f;
    smearing_ = false;
    formant_level_gain_ = 1.0f;
    position_ = 0;
    collecting_ = 0;
    analysis_slot_ = 0;
    analysis_step_ = 0;
    analysis_pitch_hz_ = 0.0f;
    analysis_note_ = 0.0f;
    analysis_holding_ = false;
    analysis_formant_shift_ = 1.0f;
    analysis_freeze_ = false;
    analysis_synthesize_ = true;
    peak_rms_ = 0.0f;
    analysis_formants_ = false;
    formant_hz_[0] = 500.0f;
    formant_hz_[1] = 1500.0f;
    snap_vowel_ = -1;
    measured_hz_[0] = 500.0f;
    measured_hz_[1] = 1500.0f;
    formant_amplitude_[0] = formant_amplitude_[1] = 1.0f;
    for (LpcFrame* f : { &analyzed_, &current_, &previous_ }) {
      std::copy(formant_hz_, formant_hz_ + 2, f->formant_hz);
      std::copy(formant_amplitude_, formant_amplitude_ + 2, f->formant_amplitude);
    }
    ResetFormantRoots();
    formant_filter_.Init(sample_rate, kCoefficientSubBlock);
    analysis_pending_.store(false);
  }

  // Audio interrupt side: processes size <= kHop samples. When a hop is
  // complete, sets analysis_pending().
  void Process(const float* modulator, const float* carrier, float* out, size_t size,
               const Settings& s) {
    const float tone_coefficient = 1.0f - expf(-2.0f * float(M_PI) * s.tone_hz / sample_rate_);
    const float whiten_step = 1.0f / (kWhitenFadeSeconds * sample_rate_);
    if (whiten_mix_ < 0.0f) whiten_mix_ = s.whiten_carrier ? 1.0f : 0.0f;
    // The smear: the frames followed with a time constant of 20 ms to 2 s.
    float smear_sample = 1.0f;
    float smear_sub_block = 1.0f;
    if (s.smear > 0.0f) {
      const float smear_samples = 0.02f * Pow2(6.643856f * s.smear) * sample_rate_;
      smear_sample = 1.0f - expf(-1.0f / smear_samples);
      smear_sub_block = 1.0f - expf(-float(kCoefficientSubBlock) / smear_samples);
    }
    // A coefficient sub-block (or what the block holds of it) at a time.
    while (size > 0) {
      const int sub_block = std::min<int>(size, kCoefficientSubBlock - position_ % kCoefficientSubBlock);
      std::copy(modulator, modulator + sub_block, &hop_modulator_[collecting_][position_]);
      std::copy(carrier, carrier + sub_block, &hop_carrier_[collecting_][position_]);
      if (s.synthesize) {
        if (position_ % kCoefficientSubBlock == 0) StepCoefficients(smear_sub_block, s);
        ProcessSubBlock(carrier, out, sub_block, tone_coefficient, whiten_step, smear_sample, s);
      } else {
        carrier_pre_emphasis_state_ = carrier[sub_block - 1];
        std::fill(out, out + sub_block, 0.0f);
      }
      modulator += sub_block;
      carrier += sub_block;
      out += sub_block;
      size -= sub_block;
      position_ += sub_block;
      if (position_ == kHop) {
        position_ = 0;
        StartHop(s);
      }
    }
  }

  // True from the end of a hop until Analyze() has run on it.
  bool analysis_pending() const { return analysis_pending_.load(std::memory_order_acquire); }

  // Whether the scan is playing frames from the ring, and the note kept with
  // them at the place played (see Analyze()'s note).
  bool scanning() const { return scanning_; }
  float scan_note() const { return scan_note_; }

  // Main loop side, while analysis_pending(): the modulator's last complete
  // hop, the one Analyze() is about to analyze. Process() does not write it
  // before the next hop boundary.
  const float* analysis_modulator_hop() const { return hop_modulator_[analysis_slot_]; }

  // Main loop side: analyzes the last complete hop, every step of it (see
  // AnalyzeStep()). pitch_hz: the modulator's pitch over that hop, 0 if
  // unvoiced; note: the note followed (the last voiced pitch), kept with the
  // hop's frame in the scan's ring. Must finish before Process() completes
  // the next hop; if it is late, the frames in use are held for a hop, and an
  // analysis still running when a second hop completes reads a hop buffer
  // that is being overwritten.
  void Analyze(float pitch_hz, float note) {
    while (AnalyzeStep(pitch_hz, note)) { }
  }

  // Whether AnalyzeStep() has started on the pending hop.
  bool analysis_started() const { return analysis_step_ > 0; }

  // Main loop side: the next step of Analyze(), for a host that spreads the
  // analysis over the hop rather than taking it all at once (the Deluge, whose
  // audio render that took it would run long). Returns whether steps are
  // left. pitch_hz and note: as Analyze()'s, read by the first step only.
  // The first step writes all that Process() reads before the next hop
  // boundary (the scan's place and note); StartHop() takes the rest once the
  // last step has run. So the output is the same however the steps after the
  // first are spread, as long as the last one runs before the next hop
  // boundary.
  bool AnalyzeStep(float pitch_hz, float note) {
    const int slot = analysis_slot_;
    switch (analysis_step_++) {
      case 0:
        analysis_pitch_hz_ = pitch_hz;
        analysis_note_ = note;
        if (!analysis_synthesize_) {
          // No voice: the analyzers keep only their history.
          modulator_analyzer_.Push(hop_modulator_[slot]);
          carrier_analyzer_.Push(hop_carrier_[slot]);
          FinishAnalysis();
          return false;
        }
        analysis_holding_ = analysis_freeze_ &&
            (analysis_freeze_scan_ ? scan_count_ >= kScanMinFrames : frozen_period_ > 0.0f);
        scanning_ = analysis_holding_ && analysis_freeze_scan_;
        if (scanning_) ScanFrames();
        return true;

      case 1:
        // The voice.
        if (analysis_holding_) {
          modulator_analyzer_.Push(hop_modulator_[slot]);
          if (!analysis_freeze_scan_) {
            modulator_analyzer_.AnalyzeUnscaled(frozen_window_, &analyzed_);
            if (!grain_built_) grain_built_ = BuildGrain();
          }
        } else {
          grain_built_ = false;
          modulator_analyzer_.Analyze(hop_modulator_[slot], analysis_formant_shift_, &analyzed_);
          // Freeze holds the last voiced window that was within kFreezeLevel
          // of the recent peak level, not the current one, which may be
          // silence, a consonant or the fading end of a note, and that
          // window's pitch. The peak decays by kPeakDecay per hop.
          bool voiced = analyzed_.noise < 0.5f && analysis_pitch_hz_ > 0.0f;
          peak_rms_ = std::max(voiced ? analyzed_.rms : 0.0f, peak_rms_ * kPeakDecay);
          if (voiced && analyzed_.rms > kFreezeMinRms && analyzed_.rms >= kFreezeLevel * peak_rms_) {
            const float* unscaled = modulator_analyzer_.unscaled();
            std::copy(unscaled, unscaled + kFrozenLength, frozen_window_);
            frozen_period_ = sample_rate_ / analysis_pitch_hz_;
          }
        }
        return true;

      case 2:
        carrier_analyzer_.Analyze(hop_carrier_[slot], 1.0f, &carrier_analyzed_);
        return true;

      default: {
        // The formant filter's, and the scan's ring.
        float decimated[kFormantHop];
        for (int i = 0; i < kHop; ++i) {
          float x = formant_input_low_pass_.Process(hop_modulator_[slot][i]);
          if (i % kFormantDecimation == kFormantDecimation - 1) decimated[i / kFormantDecimation] = x;
        }
        if (analysis_formants_ && !analysis_holding_) {
          // Unshifted, for the formants' ranges; FindFormants() shifts them.
          formant_analyzer_.Analyze(decimated, 1.0f, &formant_model_);
          FindFormants(formant_model_, &analyzed_);
        } else {
          formant_analyzer_.Push(decimated);
        }
        if (!analysis_holding_ && analyzed_.rms > kFreezeMinRms) KeepScanFrame(analysis_note_);
        // Held or scanned frames too: the scan's ring does not keep it.
        analyzed_.formant_level = analysis_formants_ ? FormantLevelCorrection(analyzed_.k) : 1.0f;
        FinishAnalysis();
        return false;
      }
    }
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
  static constexpr float kWhitenFadeSeconds = 0.02f;
  // The formant filter's analysis: the anti-aliasing low-pass before
  // decimating to 8 kHz.
  static constexpr float kFormantLowPassHz = 3400.0f;
  static_assert(kHop % kCoefficientSubBlock == 0, "kHop must be a multiple of the sub-block");
  // The formant filter. Formants are the roots of a model of this order at
  // 8 kHz (five resonances), narrower than kMaxFormantBandwidthHz.
  static const int kFormantOrder = 10;
  static constexpr float kMaxFormantBandwidthHz = 500.0f;
  static const int kFormantIterations = 30;
  static constexpr float kFormantMinRms = 0.003f;  // -50 dBFS.

  void FinishAnalysis() {
    analysis_step_ = 0;
    analysis_pending_.store(false, std::memory_order_release);
  }

  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

  // Reflection coefficients step once per sub-block, reaching the current
  // frame on the last one; levels are interpolated per sample.
  void StepCoefficients(float smear_sub_block, const Settings& s) {
    float t_k = float(position_ + kCoefficientSubBlock) / kHop;
    for (int i = 1; i <= carrier_order_; ++i) {
      carrier_k_[i] = Lerp(carrier_previous_.k[i], carrier_current_.k[i], t_k);
    }
    for (int i = 1; i <= modulator_order_; ++i) {
      modulator_k_[i] = Lerp(previous_.k[i], current_.k[i], t_k);
    }
    if (s.formant_filter) {
      TuneFormants(t_k, s);
      formant_level_gain_ = kFormantLevelTrim *
          Lerp(previous_.formant_level, current_.formant_level, t_k);
    }
    if (s.smear > 0.0f) {
      if (!smearing_) std::copy(modulator_k_, modulator_k_ + modulator_order_ + 1, smeared_k_);
      SmearCoefficients(smear_sub_block);
    }
    smearing_ = s.smear > 0.0f;
    if (s.crowd > 0.0f) CrowdCoefficients(t_k);
  }

  // The voice for `size` samples of a coefficient sub-block. What changes by
  // the sample is in locals: a member would be loaded and stored again around
  // every write to out.
  void ProcessSubBlock(const float* carrier, float* out, int size, float tone_coefficient,
                       float whiten_step, float smear_sample, const Settings& s) {
    const bool whiten = s.whiten_carrier;
    const bool smear = s.smear > 0.0f;
    const bool formant_filter = s.formant_filter;
    const float crowd = s.crowd;
    const float excitation_trim = s.excitation_trim;
    const float freeze_period = s.freeze_period;
    const float dispersion = 0.75f * s.dispersion;
    const float sibilance = s.sibilance;
    const float tone = s.tone;
    const float* const synthesis_k = smear ? smeared_k_ : modulator_k_;
    const int level_order = std::min(modulator_order_, kFormantLevelOrder);
    const bool grain_playing = grain_playing_ && s.freeze && !s.freeze_scan && s.freeze_grain;
    grain_playing_ = grain_playing;

    // What is interpolated over the hop: each at its start, and its change.
    const float whitening_gain_start = previous_whitening_gain_;
    const float whitening_gain_change = whitening_gain_ - previous_whitening_gain_;
    const float carrier_rms_start = carrier_previous_.rms;
    const float carrier_rms_change = carrier_current_.rms - carrier_previous_.rms;
    const float gain_start = previous_.gain;
    const float gain_change = current_.gain - previous_.gain;
    const float noise_start = previous_.noise;
    const float noise_change = current_.noise - previous_.noise;
    // Vowels, mostly: none to blend in.
    const bool noisy = sibilance != 0.0f && (noise_start != 0.0f || noise_change != 0.0f);

    float carrier_pre_emphasis_state = carrier_pre_emphasis_state_;
    float whiten_mix = whiten_mix_;
    float smeared_power = smeared_power_;
    float de_emphasis_state = de_emphasis_state_;
    float tone_state = tone_state_;
    uint32_t noise_state = noise_state_;
    float position = position_;

    for (int n = 0; n < size; ++n) {
      const float x = carrier[n];
      const float carrier_pre_emphasized = x - 0.95f * carrier_pre_emphasis_state;
      carrier_pre_emphasis_state = x;
      position += 1.0f;
      const float t = position * (1.0f / kHop);
      const float whitening_gain = whitening_gain_start + whitening_gain_change * t;
      const float carrier_rms = carrier_rms_start + carrier_rms_change * t;
      float modulator_gain = gain_start + gain_change * t;
      if (smear) {
        // In power, so that pauses do not take away from the level.
        smeared_power += smear_sample * (modulator_gain * modulator_gain - smeared_power);
        modulator_gain = sqrtf(smeared_power) * smear_makeup_;
      } else {
        smeared_power = modulator_gain * modulator_gain;
      }

      // 1. Whiten the carrier into a flat excitation at the carrier's own
      // level, which follows the carrier sample by sample. Without
      // whitening, the carrier itself, already flat but for the spectral
      // shape it keeps (pre-emphasizing it would tilt it, and take away 17
      // dB from white noise after the de-emphasis). Between the two, while
      // whiten_carrier changes, a crossfade: switched at once, the change
      // clicked. Frozen with the grain (Settings::freeze_grain), the voice's grain
      // at the carrier's level instead.
      whiten_mix = whiten ? std::min(1.0f, whiten_mix + whiten_step)
                          : std::max(0.0f, whiten_mix - whiten_step);
      float excitation = x;
      if (whiten_mix > 0.0f) {
        const float whitened = Whiten(carrier_pre_emphasized, carrier_k_) * whitening_gain;
        excitation += whiten_mix * (whitened - excitation);
      }
      float e = grain_playing
          ? GrainExcitation(freeze_period) * carrier_rms * kExcitationGain * excitation_trim
          : excitation * kExcitationGain * excitation_trim;

      // 2. Blend in noise (uniform) at the carrier's level, for unvoiced
      // frames, at constant power: the two are uncorrelated.
      noise_state = noise_state * 1664525u + 1013904223u;
      if (noisy) {
        const float noise_amount = sibilance * (noise_start + noise_change * t);
        float noise = (float(noise_state >> 8) / 16777216.0f - 0.5f) * 3.4641f;
        noise *= carrier_rms * kExcitationGain;
        e = e * sqrtf(1.0f - noise_amount) + noise * sqrtf(noise_amount);
      }
      e = Disperse(e, dispersion);

      // 3. Shape with the modulator's envelope, then undo pre-emphasis; or,
      // for the formant filter, with two resonators, the envelope's voice
      // only for its level (the leveler's), so at kFormantLevelOrder.
      const float y = formant_filter
          ? SynthesisLattice(e * modulator_gain * formant_level_gain_, modulator_k_, level_order, synth_state_)
          : Synthesize(e * modulator_gain, synthesis_k);
      de_emphasis_state = y + 0.95f * de_emphasis_state;
      float voice = de_emphasis_state;
      if (crowd > 0.0f) {
        voice = CrowdVoices(voice, t, carrier_rms,
                            (whiten ? whitening_gain : 1.0f) * kExcitationGain * excitation_trim,
                            whiten, crowd);
      }
      if (formant_filter) voice = formant_filter_.Process(e * modulator_gain, voice);

      // 4. Tone: first-order high shelf. Whitening removed the carrier's own
      // high-frequency roll-off; this restores as much of it as wanted.
      tone_state += tone_coefficient * (voice - tone_state);
      const float shelved = tone_state + tone * (voice - tone_state);
      out[n] = stmlib::SoftClip(shelved * kOutputGain);
    }

    carrier_pre_emphasis_state_ = carrier_pre_emphasis_state;
    whiten_mix_ = whiten_mix;
    smeared_power_ = smeared_power;
    de_emphasis_state_ = de_emphasis_state;
    tone_state_ = tone_state;
    noise_state_ = noise_state;
  }

  // At a hop boundary: adopts the frames analyzed from the hop before last,
  // and hands the hop just completed to Analyze().
  void StartHop(const Settings& s) {
    previous_ = current_;
    carrier_previous_ = carrier_current_;
    previous_whitening_gain_ = whitening_gain_;
    bool analyzed = !analysis_pending_.load(std::memory_order_acquire);
    if (analyzed) {
      current_ = analyzed_;
      carrier_current_ = carrier_analyzed_;
      // Undoes the whitening's loss of level, which depends on the carrier's
      // spectrum but not on its level: the ratio of the carrier's power to
      // its prediction error's, each averaged over hops with
      // kWhiteningAverage. A single hop's ratio would do for a steady
      // carrier, but below about 33 Hz some hops hold no edge of a saw or
      // pulse, so their error is near zero and their ratio is huge. Tracked
      // whether or not the carrier is whitened, so that it is right as soon
      // as whitening starts (taking the average up from a gain of 1 burst by
      // about 10 dB). Without whitening, the carrier stands for the error.
      // Held while the carrier is silent.
      const LpcFrame& c = carrier_current_;
      const float average = s.carrier_changing ? 1.0f : kWhiteningAverage;
      carrier_power_ += average * (c.rms * c.rms - carrier_power_);
      error_power_ += average * (c.gain * c.gain - error_power_);
      if (error_power_ > 1e-10f) {
        whitening_gain_ = sqrtf(carrier_power_ / error_power_);
      }
      // Frozen: the grain that the analysis built starts playing.
      if (s.freeze && !s.freeze_scan && s.freeze_grain && grain_built_ && !grain_playing_) {
        std::fill(grain_output_, grain_output_ + kGrainOutputSize, 0.0f);
        grain_countdown_ = 0.0f;
        grain_playing_ = true;
      }
    }
    if (s.formant_filter) {
      formant_filter_.Hop(current_.rms, current_.noise < 0.5f, current_.formant_hz);
    }
    PushCrowdFrame();
    analysis_formant_shift_ = s.formant_shift;
    analysis_freeze_ = s.freeze;
    analysis_freeze_scan_ = s.freeze_scan;
    analysis_freeze_position_ = s.freeze_position;
    analysis_freeze_offset_seconds_ = s.freeze_offset_seconds;
    analysis_synthesize_ = s.synthesize;
    analysis_formants_ = s.formant_filter;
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
  static float AnalysisLattice(float x, const float* k, int order, float* state) {
    float f = x, b = x;
    int i = 1;
#if WARPS_LANES
    // Four stages at a time (see SynthesisLattice()): b, which the next stage
    // stores, goes to the state a stage on.
    for (; i + 3 <= order; i += 4) {
      state[i - 1] = lanes::AnalysisStages(&f, b, k + i, state + i - 1, &b);
    }
#endif
    for (; i <= order; ++i) {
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
    int i = order;
#if WARPS_LANES
    const int eights = order / 8;
    if (eights > 0) {
      f = lanes::SynthesisStages(f, k + order, state + order, eights);
      i -= 8 * eights;
    }
#endif
    for (; i >= 1; --i) {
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

  // Analyze() side, when freezing starts: the grain, from the frozen window's
  // prediction error with the frame just analyzed from it (pre-emphasized, as
  // the analysis is): two of the window's pitch periods, Hann-windowed,
  // centred on the largest pulse that has a period either side. False if no
  // voiced window has been held yet.
  bool BuildGrain() {
    if (frozen_period_ <= 0.0f) return false;
    float error[kFrozenLength - 1];
    float state[kMaxOrder + 1] = { 0.0f };
    for (int i = 1; i < kFrozenLength; ++i) {
      float x = frozen_window_[i] - 0.95f * frozen_window_[i - 1];
      error[i - 1] = AnalysisLattice(x, analyzed_.k, modulator_order_, state);
    }
    // Past the lattice's start-up, as many periods as fit.
    const int start = modulator_order_;
    const int end = kFrozenLength - 1;
    int period = std::min(static_cast<int>(frozen_period_ + 0.5f), (end - start) / 2);
    int centre = start + period;
    for (int i = centre; i < end - period; ++i) {
      if (fabsf(error[i]) > fabsf(error[centre])) centre = i;
    }
    grain_length_ = 2 * period;
    grain_energy_ = 1e-12f;
    for (int i = 0; i < grain_length_; ++i) {
      float w = 0.5f - 0.5f * cosf(float(M_PI) * (i + 0.5f) / period);
      grain_[i] = error[centre - period + i] * w;
      grain_energy_ += grain_[i] * grain_[i];
    }
    return true;
  }

  // Frozen: the grain, overlap-added every `period` samples (each grain
  // starting on the first sample at or after its mark), at a power of 1.
  float GrainExcitation(float period) {
    period = std::max(kMinGrainStep, std::min(period, kMaxGrainStep));
    if (grain_countdown_ <= 0.0f) {
      const float scale = sqrtf(period / grain_energy_);
      for (int i = 0; i < grain_length_; ++i) {
        grain_output_[(grain_output_position_ + i) & (kGrainOutputSize - 1)] += grain_[i] * scale;
      }
      grain_countdown_ += period;
    }
    grain_countdown_ -= 1.0f;
    float x = grain_output_[grain_output_position_];
    grain_output_[grain_output_position_] = 0.0f;
    grain_output_position_ = (grain_output_position_ + 1) & (kGrainOutputSize - 1);
    return x;
  }

  // Analyze() side, not holding: the frame just analyzed joins the ring.
  void KeepScanFrame(float note) {
    ScanFrame& f = scan_frames_[scan_write_];
    f.note = note;
    const int order = std::min(modulator_order_, kScanOrder);
    for (int i = 0; i < order; ++i) {
      f.k[i] = static_cast<int16_t>(analyzed_.k[i + 1] * 32767.0f);
    }
    f.gain = analyzed_.gain;
    f.rms = analyzed_.rms;
    f.noise = analyzed_.noise;
    std::copy(analyzed_.formant_hz, analyzed_.formant_hz + 2, f.formant_hz);
    std::copy(analyzed_.formant_amplitude, analyzed_.formant_amplitude + 2, f.formant_amplitude);
    scan_write_ = (scan_write_ + 1) % kScanFrames;
    scan_count_ = std::min(scan_count_ + 1, kScanFrames);
  }

  // Analyze() side, holding: the frame at the position in the ring.
  void ScanFrames() {
    const float last = static_cast<float>(scan_count_ - 1);
    float place = analysis_freeze_position_ * last +
        analysis_freeze_offset_seconds_ * sample_rate_ / kHop;
    place = std::max(0.0f, std::min(place, last));
    scan_position_ = place / last;
    const int index = static_cast<int>(place);
    const float t = place - index;
    const int oldest = (scan_write_ - scan_count_ + kScanFrames) % kScanFrames;
    const ScanFrame& a = scan_frames_[(oldest + index) % kScanFrames];
    const ScanFrame& b = scan_frames_[(oldest + std::min(index + 1, scan_count_ - 1)) % kScanFrames];
    std::fill(analyzed_.k, analyzed_.k + kMaxOrder + 1, 0.0f);
    const int order = std::min(modulator_order_, kScanOrder);
    for (int i = 0; i < order; ++i) {
      analyzed_.k[i + 1] = Lerp(a.k[i], b.k[i], t) / 32767.0f;
    }
    analyzed_.gain = Lerp(a.gain, b.gain, t);
    analyzed_.rms = Lerp(a.rms, b.rms, t);
    analyzed_.noise = Lerp(a.noise, b.noise, t);
    scan_note_ = Lerp(a.note, b.note, t);
    for (int i = 0; i < 2; ++i) {
      analyzed_.formant_hz[i] = Lerp(a.formant_hz[i], b.formant_hz[i], t);
      analyzed_.formant_amplitude[i] = Lerp(a.formant_amplitude[i], b.formant_amplitude[i], t);
    }
  }

  // The roots' starting points: a circle of radius 0.9, turned off the axis.
  void ResetFormantRoots() {
    for (int i = 0; i < kFormantOrder; ++i) {
      formant_roots_[i] = std::polar(0.9f, 2.0f * float(M_PI) * i / kFormantOrder + 0.4f);
    }
  }

  // Analyze() side, for the formant filter: F1 and F2 from the roots of
  // A(z) of the first kFormantOrder coefficients of `model` (8 kHz), by the
  // Durand-Kerner iteration from the last hop's roots; the lowest narrow
  // resonance from 200 Hz to 1.1 kHz, and the next at least 20% above it, to
  // 3.2 kHz; then moved by the formant shift. Their amplitudes: the height of
  // `frame`'s envelope there. Held through unvoiced and quiet frames, and when
  // either is missing.
  void FindFormants(const LpcFrame& model, LpcFrame* frame) {
    if (frame->noise < 0.5f && frame->rms > kFormantMinRms) {
      float a[kFormantOrder + 1];
      StepUp(model.k, kFormantOrder, a);
      // In plain floats: std::complex<float>'s operators call libgcc's
      // __mulsc3 and __divsc3 (infinity and NaN handling; __divsc3 in
      // software doubles), which made this a fifth of a loud hop's analysis.
      float zr[kFormantOrder], zi[kFormantOrder];
      for (int i = 0; i < kFormantOrder; ++i) {
        zr[i] = formant_roots_[i].real();
        zi[i] = formant_roots_[i].imag();
      }
      for (int iteration = 0; iteration < kFormantIterations; ++iteration) {
        float largest = 0.0f;  // Squared.
        for (int i = 0; i < kFormantOrder; ++i) {
          // p = A(z[i]), by Horner's rule.
          float pr = 1.0f, pi = 0.0f;
          for (int j = 1; j <= kFormantOrder; ++j) {
            const float r = pr * zr[i] - pi * zi[i] + a[j];
            pi = pr * zi[i] + pi * zr[i];
            pr = r;
          }
          // d = the product of z[i] - z[j], j other than i.
          float dr = 1.0f, di = 0.0f;
          for (int j = 0; j < kFormantOrder; ++j) {
            if (j == i) continue;
            const float xr = zr[i] - zr[j], xi = zi[i] - zi[j];
            const float r = dr * xr - di * xi;
            di = dr * xi + di * xr;
            dr = r;
          }
          // step = p / d (a zero d makes it infinite: the roots are reset).
          const float norm = dr * dr + di * di;
          const float sr = (pr * dr + pi * di) / norm;
          const float si = (pi * dr - pr * di) / norm;
          zr[i] -= sr;
          zi[i] -= si;
          largest = std::max(largest, sr * sr + si * si);
        }
        if (largest < 1e-10f) break;
      }
      for (int i = 0; i < kFormantOrder; ++i) formant_roots_[i] = std::complex<float>(zr[i], zi[i]);
      // Narrow resonances, in rising frequency.
      const float rate = sample_rate_ / kFormantDecimation;
      float hz[kFormantOrder];
      int count = 0;
      bool finite = true;
      for (int i = 0; i < kFormantOrder; ++i) {
        finite = finite && std::isfinite(zr[i]) && std::isfinite(zi[i]);
        float radius = sqrtf(zr[i] * zr[i] + zi[i] * zi[i]);
        if (zi[i] <= 0.0f || radius <= 0.0f || radius >= 1.0f) continue;
        float bandwidth = -logf(radius) * rate / float(M_PI);
        if (bandwidth > kMaxFormantBandwidthHz) continue;
        float f = atan2f(zi[i], zr[i]) * rate / (2.0f * float(M_PI));
        int n = count++;
        while (n > 0 && hz[n - 1] > f) {
          hz[n] = hz[n - 1];
          --n;
        }
        hz[n] = f;
      }
      if (!finite) ResetFormantRoots();
      float f1 = 0.0f, f2 = 0.0f;
      for (int i = 0; i < count; ++i) {
        if (f1 == 0.0f) {
          if (hz[i] >= 200.0f && hz[i] <= 1100.0f) f1 = hz[i];
        } else if (hz[i] >= 1.2f * f1 && hz[i] <= 3200.0f) {
          f2 = hz[i];
          break;
        }
      }
      if (finite && f1 > 0.0f && f2 > 0.0f) {
        measured_hz_[0] = f1;
        measured_hz_[1] = f2;
        SnapVowel(&f1, &f2);
        formant_hz_[0] = f1 * analysis_formant_shift_;
        formant_hz_[1] = f2 * analysis_formant_shift_;
        float envelope[kMaxOrder + 1];
        StepUp(frame->k, modulator_order_, envelope);
        for (int i = 0; i < 2; ++i) {
          formant_amplitude_[i] = 1.0f / std::max(1e-6f,
              Magnitude(envelope, modulator_order_,
                        2.0f * float(M_PI) * measured_hz_[i] * analysis_formant_shift_ / sample_rate_));
        }
      }
    }
    std::copy(formant_hz_, formant_hz_ + 2, frame->formant_hz);
    std::copy(formant_amplitude_, formant_amplitude_ + 2, frame->formant_amplitude);
  }

  // The prototype's vowel snap (see patch.py): Peterson & Barney's (1952)
  // adult-male averages of F1 and F2, in Hz.
  static constexpr int kSnapVowels = 10;
  static constexpr float kSnapHysteresis = 0.08f;  // Octaves.
  static constexpr float kSnapF2Weight = 0.5f;
  static constexpr float kSnapMaxGlideSeconds = 0.08f;

  static const float* SnapVowelHz(int vowel) {
    static const float vowels[kSnapVowels][2] = {
      { 270.0f, 2290.0f },  // i, heed
      { 390.0f, 1990.0f },  // I, hid
      { 530.0f, 1840.0f },  // E, head
      { 660.0f, 1720.0f },  // ae, had
      { 730.0f, 1090.0f },  // a, hod
      { 570.0f, 840.0f },   // open o, hawed
      { 440.0f, 1020.0f },  // U, hood
      { 300.0f, 870.0f },   // u, who'd
      { 640.0f, 1190.0f },  // wedge, hud
      { 490.0f, 1350.0f },  // er, heard
    };
    return vowels[vowel];
  }

  float SnapDistance(float log_f1, float log_f2, int vowel) const {
    const float* v = SnapVowelHz(vowel);
    const float d1 = log_f1 - log2f(v[0]);
    const float d2 = log_f2 - log2f(v[1]);
    return sqrtf(d1 * d1 + kSnapF2Weight * d2 * d2);
  }

  void SnapVowel(float* f1, float* f2) {
    const float amount = web_tests[0];
    const float log_f[2] = { log2f(*f1), log2f(*f2) };
    int nearest = 0;
    float nearest_distance = 1e9f;
    for (int v = 0; v < kSnapVowels; ++v) {
      const float d = SnapDistance(log_f[0], log_f[1], v);
      if (d < nearest_distance) {
        nearest_distance = d;
        nearest = v;
      }
    }
    const bool start = snap_vowel_ < 0;
    if (start || nearest_distance <
        SnapDistance(log_f[0], log_f[1], snap_vowel_) - kSnapHysteresis) {
      snap_vowel_ = nearest;
    }
    const float glide = web_tests[1] * kSnapMaxGlideSeconds;
    const float coefficient = glide <= 0.0f
        ? 1.0f : 1.0f - expf(-kHop / (sample_rate_ * glide));
    for (int i = 0; i < 2; ++i) {
      const float target = log2f(SnapVowelHz(snap_vowel_)[i]);
      if (start) snap_log_hz_[i] = target;
      snap_log_hz_[i] += coefficient * (target - snap_log_hz_[i]);
    }
    if (amount > 0.0f) {
      *f1 = exp2f(log_f[0] + amount * (snap_log_hz_[0] - log_f[0]));
      *f2 = exp2f(log_f[1] + amount * (snap_log_hz_[1] - log_f[1]));
    }
  }

  // The step-up recursion: k[1..order] -> a[0..order], A(z) = 1 + a1 z^-1 + ...
  static void StepUp(const float* k, int order, float* a) {
    float previous[kMaxOrder + 1];
    a[0] = 1.0f;
    for (int i = 1; i <= order; ++i) {
      std::copy(a, a + i, previous);
      a[i] = k[i];
      for (int j = 1; j < i; ++j) a[j] = previous[j] + k[i] * previous[i - j];
    }
  }

  // The power of a synthesis filter 1 / A(z) (unit white noise in) followed by
  // the de-emphasis, 1 / (1 - 0.95 z^-1): the two as one all-pole filter of
  // one order more, whose reflection coefficients the step-down recursion
  // finds; its power is 1 / prod(1 - k^2).
  // Both recursions update their coefficients in place, a pair (j, i - j) at
  // a time: a copy of the array at each stage took most of their time.
  static float DeEmphasizedPower(const float* k, int order) {
    float b[kMaxOrder + 2];
    b[0] = 1.0f;
    for (int i = 1; i <= order; ++i) {  // StepUp(), in place.
      const float ki = k[i];
      for (int j = 1, m = i - 1; j <= m; ++j, --m) {
        const float bj = b[j], bm = b[m];
        b[j] = bj + ki * bm;
        if (j != m) b[m] = bm + ki * bj;
      }
      b[i] = ki;
    }
    b[order + 1] = 0.0f;
    for (int j = order + 1; j >= 1; --j) b[j] -= 0.95f * b[j - 1];
    float product = 1.0f;
    for (int i = order + 1; i >= 1; --i) {  // The step-down recursion.
      const float ki = std::max(-0.999f, std::min(0.999f, b[i]));
      const float scale = 1.0f / (1.0f - ki * ki);
      product *= 1.0f - ki * ki;
      for (int j = 1, m = i - 1; j <= m; ++j, --m) {
        const float bj = b[j], bm = b[m];
        b[j] = (bj - ki * bm) * scale;
        if (j != m) b[m] = (bm - ki * bj) * scale;
      }
    }
    return 1.0f / std::max(product, 1e-9f);
  }

  // The formant filter's level reference is the voice at kFormantLevelOrder
  // rather than the whole order, for the CPU; this gain brings its power to
  // the whole order's, de-emphasized as both are, for a white excitation.
  // (The prediction errors' ratio alone, prod(1 - k^2) over the stages left
  // out, is right before the de-emphasis but not after: the lows it lifts
  // hold different shares of the two envelopes' power, so the reference was
  // off by a different amount each frame. On wales with the swarm, 5.8% of
  // 50 ms windows stood over 10 dB above their neighbours, against the
  // vocoder's 3.3%; with the whole order, 3.6%. "There's still too much
  // loudness variability in the formant algo", Adam, 2026-12-14.)
  float FormantLevelCorrection(const float* k) const {
    const int level_order = std::min(modulator_order_, kFormantLevelOrder);
    return sqrtf(DeEmphasizedPower(k, modulator_order_) / DeEmphasizedPower(k, level_order));
  }

  // |A(e^jw)|.
  static float Magnitude(const float* a, int order, float w) {
    float re = 0.0f, im = 0.0f;
    for (int j = 0; j <= order; ++j) {
      re += a[j] * cosf(w * j);
      im -= a[j] * sinf(w * j);
    }
    return sqrtf(re * re + im * im);
  }

  // Once per sub-block: the formant filter at the formants interpolated t of
  // the way through the hop.
  void TuneFormants(float t, const Settings& s) {
    float hz[2], amplitude[2];
    for (int i = 0; i < 2; ++i) {
      hz[i] = Lerp(previous_.formant_hz[i], current_.formant_hz[i], t);
      amplitude[i] = Lerp(previous_.formant_amplitude[i], current_.formant_amplitude[i], t);
    }
    formant_filter_.Tune(hz, amplitude, sample_rate_ / std::max(s.formant_period, 2.0f),
                         s.formant_effects);
  }

  float sample_rate_;
  int modulator_order_;
  int carrier_order_;
  LpcAnalyzer<kHop, kWindow> modulator_analyzer_;
  LpcAnalyzer<kHop, kWindow> carrier_analyzer_;
  LpcAnalyzer<kFormantHop, kFormantWindow> formant_analyzer_;  // 8 kHz.
  ButterworthLowPass formant_input_low_pass_;  // Analyze() side.

  // Written by Analyze(), read by StartHop() while no analysis is pending.
  LpcFrame analyzed_, carrier_analyzed_;
  LpcFrame formant_model_;  // Analyze() side: the formant analyzer's.
  float hop_modulator_[2][kHop];
  float hop_carrier_[2][kHop];
  int collecting_;     // Hop buffer that Process() fills.
  int analysis_slot_;  // Hop buffer that Analyze() reads.
  float analysis_formant_shift_;  // Settings::formant_shift for Analyze().
  bool analysis_freeze_;          // Settings::freeze for Analyze().
  bool analysis_synthesize_;      // Settings::synthesize for Analyze().
  std::atomic<bool> analysis_pending_;
  // AnalyzeStep()'s: the next step, and what the first one keeps for the rest.
  int analysis_step_;
  float analysis_pitch_hz_;
  float analysis_note_;
  bool analysis_holding_;

  // Analyze() side: the window that freeze holds, its pitch period in
  // samples, and the recent peak RMS of the voiced modulator frames.
  static const int kFrozenLength = LpcAnalyzer<kHop, kWindow>::kUnscaledLength;
  float frozen_window_[kFrozenLength];
  float frozen_period_;
  float peak_rms_;

  // Freeze's grain: written by Analyze() when freezing starts (grain_built_),
  // played by Process() from the next hop boundary (grain_playing_) through
  // a ring of overlap-added grains. Grains repeat every kMinGrainStep to
  // kMaxGrainStep samples: 1 kHz to 31 Hz.
  static const int kMaxGrainLength = kFrozenLength - 1;
  static const int kGrainOutputSize = 2048;
  static constexpr float kMinGrainStep = 32.0f;
  static constexpr float kMaxGrainStep = float(kGrainOutputSize - kMaxGrainLength);
  float grain_[kMaxGrainLength];
  int grain_length_;
  float grain_energy_;
  bool grain_built_;
  bool grain_playing_;
  float grain_output_[kGrainOutputSize];
  int grain_output_position_;
  float grain_countdown_;  // Samples until the next grain starts.

  // Scan's ring of frames, written and read by Analyze().
  static const int kScanFrames = 250;  // 2 s of 8 ms hops.
  static const int kScanOrder = 40;    // Reflection coefficients kept.
  static const int kScanMinFrames = 25;  // 200 ms.
  struct ScanFrame {
    int16_t k[kScanOrder];  // k[1..], at full scale 1.
    float gain, rms, noise;
    float note;  // Analyze()'s.
    float formant_hz[2];
    float formant_amplitude[2];
  };
  ScanFrame scan_frames_[kScanFrames];

  // The whisper's crowd (Settings::crowd): a ring of the frames played, and
  // voices that play them again later, each on noise of its own.
  static const int kCrowdVoices = 3;
  static const int kCrowdFrames = 37;      // The longest delay and two.
  static const int kCrowdWhitenOrder = 8;  // At least the carrier's order.
  // The crowd's envelopes: the first kCrowdOrder of the voice's reflection
  // coefficients, a model of that order of the same voice (Levinson's
  // recursion builds each order on the last), with its own gain. A quarter
  // of the voice's order, for the CPU: at 40, with the swarm, the audio
  // interrupt took 65% at the crowd's end; at 20, 52%, still solid yellow
  // (Analyze over 6 ms) on the module.
  static const int kCrowdOrder = 10;
  // The formant filter's level reference (the vocoder's voice, for the
  // leveler), likewise: a lot of yellow and some red on the module with the
  // whole order. At 10 (2026-11-10 to 2026-12-17), even with
  // FormantLevelCorrection() its level strayed from the whole order's frame
  // by frame, where the smoother envelope met the carrier's harmonics
  // differently: on 5 minutes of wales with the swarm, 5.4% of 50 ms windows
  // stood over 10 dB above their neighbours (6.3% before the correction); at
  // 20, 3.5%; at 40, 3.4%; the vocoder, 4.0%. Modelled, 20 against 10 costs
  // about 1 point of the audio interrupt.
  static const int kFormantLevelOrder = 20;
  // The formant filter's level against the vocoder's (K-weighted): 1.3 dB
  // under on fortuneteller and 0.2 dB under on happy_birthday at the trim
  // before (0.861, from the reference at order 10 without the correction),
  // so 0.75 dB up from it.
  static constexpr float kFormantLevelTrim = 0.939f;
  float formant_level_gain_;
  struct CrowdFrame {
    int16_t k[kCrowdOrder];  // k[1..], at full scale 1.
    float gain;
  };
  struct CrowdVoice {
    float k[kCrowdOrder + 1];
    float state[kCrowdOrder + 1];
    float whiten_state[kCrowdWhitenOrder + 1];
    float previous_gain, gain;
    float pre_emphasis, de_emphasis;
    uint32_t noise;
    bool active;
  };

  void PushCrowdFrame() {
    CrowdFrame& frame = crowd_frames_[crowd_write_];
    const int order = std::min(modulator_order_, kCrowdOrder);
    for (int i = 0; i < order; ++i) {
      frame.k[i] = static_cast<int16_t>(current_.k[i + 1] * 32767.0f);
    }
    // The lower order's prediction error is larger by the stages left out.
    float left_out = 1.0f;
    for (int i = order + 1; i <= modulator_order_; ++i) {
      left_out *= 1.0f - current_.k[i] * current_.k[i];
    }
    frame.gain = current_.gain / sqrtf(std::max(left_out, 1e-6f));
    crowd_write_ = (crowd_write_ + 1) % kCrowdFrames;
    crowd_count_ = std::min(crowd_count_ + 1, kCrowdFrames);
  }

  void CrowdCoefficients(float t_k) {
    // Hops: 110, 190 and 280 ms ("Reduce the crowd spread to 0.2": 0.66 of
    // the prototype's 170, 290 and 425 ms).
    static const int kDelays[kCrowdVoices] = { 14, 24, 35 };
    const int order = std::min(modulator_order_, kCrowdOrder);
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& voice = crowd_[v];
      voice.active = crowd_count_ >= kDelays[v] + 2;
      if (!voice.active) continue;
      const CrowdFrame& a = crowd_frames_[(crowd_write_ - 2 - kDelays[v] + 2 * kCrowdFrames) % kCrowdFrames];
      const CrowdFrame& b = crowd_frames_[(crowd_write_ - 1 - kDelays[v] + 2 * kCrowdFrames) % kCrowdFrames];
      for (int i = 1; i <= order; ++i) {
        voice.k[i] = Lerp(a.k[i - 1], b.k[i - 1], t_k) * (1.0f / 32767.0f);
      }
      voice.previous_gain = a.gain;
      voice.gain = b.gain;
    }
  }

  // The voice and the crowd's, the voices joining one after another over the
  // amount, at the voice's power (each on noise of its own: uncorrelated).
  // Each voice's noise, at the carrier's level, goes the carrier's way
  // (pre-emphasis, whitening, its gain), so that its excitation has the
  // voice's tilt: white noise came out 7 dB louder.
  float CrowdVoices(float voice, float t, float carrier_rms, float excitation_gain, bool whiten,
                    float amount) {
    const int order = std::min(modulator_order_, kCrowdOrder);
    const int whiten_order = std::min(carrier_order_, kCrowdWhitenOrder);
    float sum = voice;
    float power = 1.0f;
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& c = crowd_[v];
      const float g = std::max(0.0f, std::min(1.0f, amount * 4.0f - v));
      if (g <= 0.0f || !c.active) continue;
      c.noise = c.noise * 1664525u + 1013904223u;
      const float x = (float(c.noise >> 8) / 16777216.0f - 0.5f) * 3.4641f * carrier_rms;
      const float pre_emphasized = x - 0.95f * c.pre_emphasis;
      c.pre_emphasis = x;
      const float excitation = excitation_gain *
          (whiten ? AnalysisLattice(pre_emphasized, carrier_k_, whiten_order, c.whiten_state) : x);
      const float y = SynthesisLattice(excitation * Lerp(c.previous_gain, c.gain, t), c.k, order, c.state);
      c.de_emphasis = y + 0.95f * c.de_emphasis;
      sum += g * c.de_emphasis;
      power += g * g;
    }
    return sum / sqrtf(power);
  }

  // The smear's coefficients follow the frames'. A slowed envelope is flatter,
  // so quieter for the same gain: made up by the ratio of the two filters'
  // power gains for white noise, 1 / prod(1 - k^2), so that frames that do
  // not change (the freeze switch) are not made louder.
  void SmearCoefficients(float coefficient) {
    float smeared = 1.0f;
    float target = 1.0f;
    for (int i = 1; i <= modulator_order_; ++i) {
      smeared_k_[i] += coefficient * (modulator_k_[i] - smeared_k_[i]);
      smeared *= 1.0f - smeared_k_[i] * smeared_k_[i];
      target *= 1.0f - modulator_k_[i] * modulator_k_[i];
    }
    smear_makeup_ = std::min(kMostSmearMakeup, sqrtf(smeared / std::max(target, 1e-12f)));
  }

  static constexpr float kMostSmearMakeup = 4.0f;  // 12 dB.

  CrowdFrame crowd_frames_[kCrowdFrames];
  int crowd_write_;
  int crowd_count_;
  CrowdVoice crowd_[kCrowdVoices];
  float smeared_k_[kMaxOrder + 1];
  float smeared_power_;
  float smear_makeup_;
  bool smearing_;
  int scan_write_;
  int scan_count_;
  float scan_position_;       // In the ring, as played.
  bool scanning_;             // Written by Analyze(), read by Modulator.
  float scan_note_;           // Likewise.
  bool analysis_freeze_scan_;      // Settings::freeze_scan for Analyze().
  float analysis_freeze_position_;  // Settings::freeze_position for Analyze().
  float analysis_freeze_offset_seconds_;  // Settings' for Analyze().

  LpcFrame current_, previous_;
  LpcFrame carrier_current_, carrier_previous_;
  float carrier_k_[kMaxOrder + 1];
  float modulator_k_[kMaxOrder + 1];
  float whiten_state_[kMaxOrder + 1];
  float synth_state_[kMaxOrder + 1];
  float dispersion_x_[kDispersionStages];
  float dispersion_y_[kDispersionStages];
  float whitening_gain_, previous_whitening_gain_;
  float whiten_mix_;  // 0 the carrier as it is, 1 whitened (see whiten_carrier);
                      // negative until the first Process().
  float carrier_power_, error_power_;  // Averages for whitening_gain_.
  float carrier_pre_emphasis_state_;
  float de_emphasis_state_;
  float tone_state_;
  uint32_t noise_state_;
  int position_;  // Sample within the current hop.

  // The formant filter. Analyze() side: whether to find formants, the last
  // ones found, and the roots they came from.
  bool analysis_formants_;
  float formant_hz_[2];
  float formant_amplitude_[2];
  std::complex<float> formant_roots_[kFormantOrder];
  int snap_vowel_;         // The nearest vowel, or -1 before the first.
  float snap_log_hz_[2];   // The snapped F1 and F2, gliding, in octaves.
  float measured_hz_[2];   // The last F1 and F2 measured, unshifted.
  FormantFilter formant_filter_;
};

}  // namespace warps

#endif  // WARPS_DSP_LPC_VOCODER_H_
