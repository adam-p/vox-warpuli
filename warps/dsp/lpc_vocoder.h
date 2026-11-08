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
// Settings::freeze_period samples as the excitation, at the carrier's level.
//
// Scan (Settings::freeze with Settings::freeze_scan): every hop's frame louder
// than kFreezeMinRms joins a ring of kScanFrames, so that pauses do not. Frozen,
// the ring stops being written and the frames are played from it, with the
// carrier as the excitation, at Settings::freeze_position, 0 the oldest and 1
// the newest, reflection coefficients and levels interpolated. The position
// wanders by +-kScanWanderFrames at kScanWanderHz, fading out when
// Settings::freeze_position moves by more than kScanMoved or
// Settings::freeze_wander is off, and back in kScanIdleHops after either last
// happened. Either kind of freeze stays live until it has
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
// and quiet frames. Process() shapes the excitation with two resonators at
// those frequencies, each two state-variable band-passes in series (peak gain
// 1, falling 12 dB an octave away from the band), weighted by the vocoder's
// envelope's height at each; unvoiced frames (consonants) take the same path,
// the excitation being noise there. The result is de-emphasized and held at
// the vocoder's own output power (20 ms averages, within
// +-kFormantLevelerMax). Over Settings::formant_overtone, from a talking
// filter (0) to overtone singing (1): F1's Q rises from 3 to 8, F2's from 4
// to the Q at which its band is a tenth of the note's frequency wide, and by
// 0.6 F2 snaps to a harmonic of the note (second or higher) and is raised by
// up to kOvertoneBoostDb; the harmonic is the nearest once F2 has moved more
// than kHarmonicHysteresis harmonics from the last.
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

namespace warps {

const int kMaxOrder = 64;
const int kHop = 256;
const int kWindow = 768;
constexpr float kMinFrequencyScale = 0.5f;
const int kFormantDecimation = 4;  // 8 kHz at 32 kHz, for the formant filter.
const int kFormantHop = kHop / kFormantDecimation;
const int kFormantWindow = kWindow / kFormantDecimation;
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
  float noise;             // 0 = voiced, 1 = unvoiced.
  float formant_hz[2];        // The formant filter's F1 and F2.
  float formant_amplitude[2]; // The envelope's height at each, 1 / |A|.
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

class LpcVocoder {
 public:
  struct Settings {
    bool freeze = false;          // Hold the modulator's voice.
    bool freeze_scan = false;     // Frozen: scan the ring of frames, rather
                                  // than repeat the last voiced window's grain.
    float freeze_position = 0.0f; // Scan: 0 the oldest frame, 1 the newest.
    bool freeze_wander = true;    // Scan: the position may wander.
    bool carrier_changing = false;  // The carrier is changing kind: the
                                  // whitening gain takes each frame as it comes.
    float excitation_trim = 1.0f;  // On the carrier's excitation, not on
                                  // the noise for unvoiced frames.
    float freeze_period = 160.0f; // Freeze: the held voice's period, in
                                  // samples.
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
    bool synthesize = true;       // False: the hops are collected (for the
                                  // pitch tracker), but neither analyzed
                                  // nor made into a voice (the output is
                                  // silent).
    bool formant_filter = false;  // Two resonators in place of the envelope.
    float formant_overtone = 0.0f;  // 0: talking filter; 1: overtone singing.
    float formant_period = 160.0f;  // The note's period, in samples, whose
                                    // harmonics F2 snaps to.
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
    scan_write_ = scan_count_ = scan_idle_hops_ = 0;
    scan_wander_phase_ = scan_wander_amount_ = 0.0f;
    scan_reference_ = scan_position_ = 0.0f;
    analysis_freeze_scan_ = false;
    analysis_freeze_position_ = 0.0f;
    analysis_freeze_wander_ = true;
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
    analysis_synthesize_ = true;
    peak_rms_ = 0.0f;
    analysis_formants_ = false;
    formant_hz_[0] = 500.0f;
    formant_hz_[1] = 1500.0f;
    formant_amplitude_[0] = formant_amplitude_[1] = 1.0f;
    for (LpcFrame* f : { &analyzed_, &current_, &previous_ }) {
      std::copy(formant_hz_, formant_hz_ + 2, f->formant_hz);
      std::copy(formant_amplitude_, formant_amplitude_ + 2, f->formant_amplitude);
    }
    ResetFormantRoots();
    for (int i = 0; i < 2; ++i) {
      formant_resonator_[i][0].Init();
      formant_resonator_[i][1].Init();
      formant_gain_[i] = 0.0f;
      formant_q_[i] = 1.0f;
    }
    formant_overtone_ = 0.0f;
    formant_harmonic_ = 0.0f;
    formant_played_hz_ = 0.0f;
    formant_note_hz_ = 0.0f;
    formant_de_emphasis_state_ = 0.0f;
    formant_power_ = vocoder_power_ = 0.0f;
    formant_leveler_ = 1.0f;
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
      if (!s.synthesize) {
        out[n] = 0.0f;
        if (++position_ == kHop) {
          position_ = 0;
          StartHop(s);
        }
        continue;
      }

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
        if (s.formant_filter) TuneFormants(t_k, s);
      }
      float t = (position_ + 1.0f) / kHop;
      float whitening_gain = Lerp(previous_whitening_gain_, whitening_gain_, t);
      float carrier_rms = Lerp(carrier_previous_.rms, carrier_current_.rms, t);
      float modulator_gain = Lerp(previous_.gain, current_.gain, t);
      float noise_amount = s.sibilance * Lerp(previous_.noise, current_.noise, t);

      // 1. Whiten the carrier into a flat excitation at the carrier's own
      // level, which follows the carrier sample by sample. Without
      // whitening, the carrier itself, already flat but for the spectral
      // shape it keeps (pre-emphasizing it would tilt it, and take away 17
      // dB from white noise after the de-emphasis). Frozen, the voice's grain
      // at the carrier's level instead.
      float whitened = s.whiten_carrier ? Whiten(carrier_pre_emphasized, carrier_k_)
                                        : carrier[n];
      grain_playing_ = grain_playing_ && s.freeze && !s.freeze_scan;
      float e = grain_playing_
          ? GrainExcitation(s.freeze_period) * carrier_rms * kExcitationGain * s.excitation_trim
          : whitened * whitening_gain * kExcitationGain * s.excitation_trim;

      // 2. Blend in noise (uniform) at the carrier's level, for unvoiced
      // frames, at constant power: the two are uncorrelated.
      noise_state_ = noise_state_ * 1664525u + 1013904223u;
      float noise = (float(noise_state_ >> 8) / 16777216.0f - 0.5f) * 3.4641f;
      noise *= carrier_rms * kExcitationGain;
      e = e * sqrtf(1.0f - noise_amount) + noise * sqrtf(noise_amount);
      e = Disperse(e, 0.75f * s.dispersion);

      // 3. Shape with the modulator's envelope, then undo pre-emphasis; or,
      // for the formant filter, with two resonators.
      float y = Synthesize(e * modulator_gain, modulator_k_);
      de_emphasis_state_ = y + 0.95f * de_emphasis_state_;
      float voice = de_emphasis_state_;
      if (s.formant_filter) voice = FormantVoice(e * modulator_gain, voice);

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

  // Main loop side: analyzes the last complete hop. pitch_hz: the
  // modulator's pitch over that hop, 0 if unvoiced. Must finish before
  // Process() completes the next hop; if it is late, the frames in use are
  // held for a hop, and an analysis still running when a second hop completes
  // reads a hop buffer that is being overwritten.
  void Analyze(float pitch_hz) {
    const int slot = analysis_slot_;
    if (!analysis_synthesize_) {
      // No voice: the analyzers keep only their history.
      modulator_analyzer_.Push(hop_modulator_[slot]);
      carrier_analyzer_.Push(hop_carrier_[slot]);
      analysis_pending_.store(false, std::memory_order_release);
      return;
    }
    const bool holding = analysis_freeze_ &&
        (analysis_freeze_scan_ ? scan_count_ >= kScanMinFrames : frozen_period_ > 0.0f);
    if (holding) {
      modulator_analyzer_.Push(hop_modulator_[slot]);
      if (analysis_freeze_scan_) {
        ScanFrames();
      } else {
        modulator_analyzer_.AnalyzeUnscaled(frozen_window_, &analyzed_);
        if (!grain_built_) grain_built_ = BuildGrain();
      }
    } else {
      grain_built_ = false;
      modulator_analyzer_.Analyze(hop_modulator_[slot], analysis_formant_shift_, &analyzed_);
      // Freeze holds the last voiced window that was within kFreezeLevel of
      // the recent peak level, not the current one, which may be silence, a
      // consonant or the fading end of a note, and that window's pitch. The
      // peak decays by kPeakDecay per hop.
      bool voiced = analyzed_.noise < 0.5f && pitch_hz > 0.0f;
      peak_rms_ = std::max(voiced ? analyzed_.rms : 0.0f, peak_rms_ * kPeakDecay);
      if (voiced && analyzed_.rms > kFreezeMinRms && analyzed_.rms >= kFreezeLevel * peak_rms_) {
        const float* unscaled = modulator_analyzer_.unscaled();
        std::copy(unscaled, unscaled + kFrozenLength, frozen_window_);
        frozen_period_ = sample_rate_ / pitch_hz;
      }
    }
    carrier_analyzer_.Analyze(hop_carrier_[slot], 1.0f, &carrier_analyzed_);
    float decimated[kFormantHop];
    for (int i = 0; i < kHop; ++i) {
      float x = formant_input_low_pass_.Process(hop_modulator_[slot][i]);
      if (i % kFormantDecimation == kFormantDecimation - 1) decimated[i / kFormantDecimation] = x;
    }
    if (analysis_formants_ && !holding) {
      // Unshifted, for the formants' ranges; FindFormants() shifts them.
      formant_analyzer_.Analyze(decimated, 1.0f, &formant_model_);
      FindFormants(formant_model_, &analyzed_);
    } else {
      formant_analyzer_.Push(decimated);
    }
    if (!holding && analyzed_.rms > kFreezeMinRms) KeepScanFrame();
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
  // At the end of Timbre, F2's band is this fraction of the note's
  // frequency wide.
  static constexpr float kOvertoneBandwidth = 0.1f;
  static constexpr float kMaxFormantQ = 200.0f;
  static constexpr float kOvertoneBoostDb = 9.0f;  // F2's, at full overtone.
  // How far F2 moves, in harmonics, before it snaps to another.
  static constexpr float kHarmonicHysteresis = 0.8f;
  // Each resonator's two band-passes in series have this fraction of its Q,
  // so that the pair's -3 dB band is as wide as one band-pass's at that Q:
  // sqrt(sqrt(2) - 1).
  static constexpr float kSeriesQ = 0.6436f;
  static constexpr float kFormantLevelerMax = 100.0f;  // 40 dB.
  // To the vocoder's loudness (LUFS), the leveler matching power.
  static constexpr float kFormantOutputGain = 1.0f;

  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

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
      // pulse, so their error is near zero and their ratio is huge. Without
      // whitening, the carrier stands for the error (a gain of 1). Held while
      // the carrier is silent.
      const LpcFrame& c = carrier_current_;
      float error = s.whiten_carrier ? c.gain : c.rms;
      const float average = s.carrier_changing ? 1.0f : kWhiteningAverage;
      carrier_power_ += average * (c.rms * c.rms - carrier_power_);
      error_power_ += average * (error * error - error_power_);
      if (error_power_ > 1e-10f) {
        whitening_gain_ = sqrtf(carrier_power_ / error_power_);
      }
      // Frozen: the grain that the analysis built starts playing.
      if (s.freeze && !s.freeze_scan && grain_built_ && !grain_playing_) {
        std::fill(grain_output_, grain_output_ + kGrainOutputSize, 0.0f);
        grain_countdown_ = 0.0f;
        grain_playing_ = true;
      }
    }
    analysis_formant_shift_ = s.formant_shift;
    analysis_freeze_ = s.freeze;
    analysis_freeze_scan_ = s.freeze_scan;
    analysis_freeze_position_ = s.freeze_position;
    analysis_freeze_wander_ = s.freeze_wander;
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
  void KeepScanFrame() {
    ScanFrame& f = scan_frames_[scan_write_];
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
    const float position = analysis_freeze_position_;
    if (fabsf(position - scan_reference_) > kScanMoved || !analysis_freeze_wander_) {
      scan_reference_ = position;
      scan_idle_hops_ = 0;
    } else if (scan_idle_hops_ < kScanIdleHops) {
      ++scan_idle_hops_;
    }
    if (scan_idle_hops_ >= kScanIdleHops) {
      scan_wander_amount_ += kScanWanderReturn * (1.0f - scan_wander_amount_);
    } else {
      scan_wander_amount_ -= kScanWanderLeave * scan_wander_amount_;
    }
    scan_wander_phase_ += kScanWanderHz * kHop / sample_rate_;
    if (scan_wander_phase_ >= 1.0f) scan_wander_phase_ -= 1.0f;
    const float last = static_cast<float>(scan_count_ - 1);
    float place = position * last + scan_wander_amount_ * kScanWanderFrames *
        sinf(2.0f * float(M_PI) * scan_wander_phase_);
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
      typedef std::complex<float> Complex;
      Complex* z = formant_roots_;
      for (int iteration = 0; iteration < kFormantIterations; ++iteration) {
        float largest = 0.0f;
        for (int i = 0; i < kFormantOrder; ++i) {
          Complex p = 1.0f;
          for (int j = 1; j <= kFormantOrder; ++j) p = p * z[i] + a[j];
          Complex d = 1.0f;
          for (int j = 0; j < kFormantOrder; ++j) {
            if (j != i) d *= z[i] - z[j];
          }
          Complex step = p / d;
          z[i] -= step;
          largest = std::max(largest, std::abs(step));
        }
        if (largest < 1e-5f) break;
      }
      // Narrow resonances, in rising frequency.
      const float rate = sample_rate_ / kFormantDecimation;
      float hz[kFormantOrder];
      int count = 0;
      bool finite = true;
      for (int i = 0; i < kFormantOrder; ++i) {
        finite = finite && std::isfinite(z[i].real()) && std::isfinite(z[i].imag());
        float radius = std::abs(z[i]);
        if (z[i].imag() <= 0.0f || radius <= 0.0f || radius >= 1.0f) continue;
        float bandwidth = -logf(radius) * rate / float(M_PI);
        if (bandwidth > kMaxFormantBandwidthHz) continue;
        float f = std::arg(z[i]) * rate / (2.0f * float(M_PI));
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
        formant_hz_[0] = f1 * analysis_formant_shift_;
        formant_hz_[1] = f2 * analysis_formant_shift_;
        float envelope[kMaxOrder + 1];
        StepUp(frame->k, modulator_order_, envelope);
        for (int i = 0; i < 2; ++i) {
          formant_amplitude_[i] = 1.0f / std::max(1e-6f,
              Magnitude(envelope, modulator_order_, 2.0f * float(M_PI) * formant_hz_[i] / sample_rate_));
        }
      }
    }
    std::copy(formant_hz_, formant_hz_ + 2, frame->formant_hz);
    std::copy(formant_amplitude_, formant_amplitude_ + 2, frame->formant_amplitude);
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

  // |A(e^jw)|.
  static float Magnitude(const float* a, int order, float w) {
    float re = 0.0f, im = 0.0f;
    for (int j = 0; j <= order; ++j) {
      re += a[j] * cosf(w * j);
      im -= a[j] * sinf(w * j);
    }
    return sqrtf(re * re + im * im);
  }

  // Once per sub-block: the resonators at the formants interpolated t of the
  // way through the hop, shaped by Settings::formant_overtone.
  void TuneFormants(float t, const Settings& s) {
    float overtone = s.formant_overtone;
    float note_hz = sample_rate_ / std::max(s.formant_period, 2.0f);
    float f1 = Lerp(previous_.formant_hz[0], current_.formant_hz[0], t);
    float f2 = Lerp(previous_.formant_hz[1], current_.formant_hz[1], t);
    float snap = std::min(1.0f, overtone / 0.6f);
    snap = snap * snap * (3.0f - 2.0f * snap);
    float ratio = f2 / note_hz;
    if (fabsf(ratio - formant_harmonic_) > kHarmonicHysteresis) {
      formant_harmonic_ = roundf(ratio);
    }
    float harmonic = std::max(2.0f, formant_harmonic_) * note_hz;
    float played = f2 * powf(harmonic / f2, snap);
    played = std::min(played, 0.45f * sample_rate_);
    float narrow = std::max(4.0f, played / (kOvertoneBandwidth * note_hz));
    formant_q_[0] = 3.0f * powf(8.0f / 3.0f, overtone);
    formant_q_[1] = std::min(kMaxFormantQ, 4.0f * powf(narrow / 4.0f, overtone));
    formant_overtone_ = overtone;
    formant_played_hz_ = played;
    formant_note_hz_ = note_hz;
    const float hz[2] = { f1, played };
    for (int i = 0; i < 2; ++i) {
      formant_resonator_[i][0].set_f_q<stmlib::FREQUENCY_ACCURATE>(
          hz[i] / sample_rate_, kSeriesQ * formant_q_[i]);
      formant_resonator_[i][1].set(formant_resonator_[i][0]);
    }
    formant_gain_[0] = Lerp(previous_.formant_amplitude[0], current_.formant_amplitude[0], t);
    formant_gain_[1] = Lerp(previous_.formant_amplitude[1], current_.formant_amplitude[1], t) *
        powf(10.0f, kOvertoneBoostDb * snap / 20.0f);
  }

  // The formant filter's voice, from the excitation, held at the power of the
  // vocoder's voice.
  float FormantVoice(float e, float vocoder) {
    using stmlib::FILTER_MODE_BAND_PASS_NORMALIZED;
    float y = 0.0f;
    for (int i = 0; i < 2; ++i) {
      y += formant_gain_[i] * formant_resonator_[i][1].Process<FILTER_MODE_BAND_PASS_NORMALIZED>(
          formant_resonator_[i][0].Process<FILTER_MODE_BAND_PASS_NORMALIZED>(e));
    }
    // The gains are the pre-emphasized envelope's heights: de-emphasized, as
    // the vocoder's voice.
    formant_de_emphasis_state_ = y + 0.95f * formant_de_emphasis_state_;
    y = formant_de_emphasis_state_;
    const float c = 1.0f / (0.02f * sample_rate_);
    formant_power_ += c * (y * y - formant_power_);
    vocoder_power_ += c * (vocoder * vocoder - vocoder_power_);
    if (vocoder_power_ > 1e-12f && formant_power_ > 1e-14f) {
      formant_leveler_ = std::max(1.0f / kFormantLevelerMax, std::min(kFormantLevelerMax,
          sqrtf(vocoder_power_ / formant_power_)));
    }
    return y * formant_leveler_ * kFormantOutputGain;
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
  static const int kScanIdleHops = 250;  // 2 s.
  static constexpr float kScanMoved = 0.005f;
  static constexpr float kScanWanderFrames = 3.90625f;  // 31.25 ms.
  static constexpr float kScanWanderHz = 0.1f;
  static constexpr float kScanWanderReturn = 0.01f;  // Per hop: about 0.8 s.
  static constexpr float kScanWanderLeave = 0.12f;   // Per hop: about 64 ms.
  struct ScanFrame {
    int16_t k[kScanOrder];  // k[1..], at full scale 1.
    float gain, rms, noise;
    float formant_hz[2];
    float formant_amplitude[2];
  };
  ScanFrame scan_frames_[kScanFrames];
  int scan_write_;
  int scan_count_;
  int scan_idle_hops_;
  float scan_wander_phase_;
  float scan_wander_amount_;  // 0 to 1.
  float scan_reference_;      // The position when it last moved.
  float scan_position_;       // In the ring, as played.
  bool analysis_freeze_scan_;      // Settings::freeze_scan for Analyze().
  float analysis_freeze_position_;  // Settings::freeze_position for Analyze().
  bool analysis_freeze_wander_;     // Settings::freeze_wander for Analyze().

  LpcFrame current_, previous_;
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

  // The formant filter. Analyze() side: whether to find formants, the last
  // ones found, and the roots they came from.
  bool analysis_formants_;
  float formant_hz_[2];
  float formant_amplitude_[2];
  std::complex<float> formant_roots_[kFormantOrder];
  stmlib::Svf formant_resonator_[2][2];  // F1's and F2's, two in series each.
  float formant_gain_[2];
  float formant_q_[2];
  float formant_overtone_;   // Settings::formant_overtone, for the page.
  float formant_harmonic_;   // The harmonic F2 snaps to.
  float formant_played_hz_;  // F2 as played (snapped).
  float formant_note_hz_;    // The note whose harmonics F2 snaps to.
  float formant_de_emphasis_state_;
  float formant_power_, vocoder_power_;  // The leveler's averages.
  float formant_leveler_;
};

}  // namespace warps

#endif  // WARPS_DSP_LPC_VOCODER_H_
