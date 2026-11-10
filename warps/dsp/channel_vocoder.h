// Copyright 2014 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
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
// Channel vocoder.
//
// Stock Warps' Vocoder (warps/dsp/vocoder.h and .cc), header-only, on the 32 kHz
// filter bank; the formant shift moves the bands' levels by up to an octave
// either way, held to the bands' own power (see Process()).
//
// Not stock either, scan (set_scan()): every kScanHop samples whose input is
// louder than kScanMinRms, the bands' levels join a ring of kScanFrames, so that
// pauses do not. Scanning, the ring stops being written and the bands take their
// levels from it at the position, 0 the oldest frame and 1 the newest, moved by
// the offset in seconds of voice, adjacent frames interpolated; they glide there
// with a time constant from kScanGlideShortest to kScanGlideLongest over the
// glide amount. The bands crossfade between their own levels and the held ones
// over kScanMixSamples. Until kScanMinFrames are held, the bands stay live.

#ifndef WARPS_DSP_CHANNEL_VOCODER_H_
#define WARPS_DSP_CHANNEL_VOCODER_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/units.h"

#include "warps/dsp/filter_bank.h"
#include "warps/dsp/limiter.h"

namespace warps {

const float kFollowerGain = sqrtf(kNumBands);

class EnvelopeFollower {
 public:
  EnvelopeFollower() { }
  ~EnvelopeFollower() { }

  void Init() {
    envelope_ = smoothed_[0] = smoothed_[1] = 0.0f;
    freeze_ = false;
    smoothing_ = 1.0f;
    attack_ = decay_ = 0.1f;
    peak_ = 0.0f;
  };

  // Not stock: the coefficient of two one-poles smoothing the envelope (see
  // Process()); 1: none.
  void set_smoothing(float smoothing) {
    smoothing_ = smoothing;
  }

  void set_attack(float attack) {
    attack_ = attack;
  }

  void set_decay(float decay) {
    decay_ = decay;
  }

  void set_freeze(bool freeze) {
    freeze_ = freeze;
  }

  // Not stock: the envelope goes through two one-poles (smoothing_). At fast
  // releases a band holding two or more of the voice's harmonics has an
  // envelope that beats at the voice's pitch, and that beat, imposed on the
  // carrier's band, is a staticky, buzzy grit off the carrier's harmonics.
  void Process(const float* in, float* out, size_t size) {
    float envelope = envelope_;
    float smoothed_0 = smoothed_[0];
    float smoothed_1 = smoothed_[1];
    const float smoothing = freeze_ ? 0.0f : smoothing_;
    float attack = freeze_ ? 0.0f : attack_;
    float decay = freeze_ ? 0.0f : decay_;
    float peak = 0.0f;
    while (size--) {
      float error = fabs(*in++ * kFollowerGain) - envelope;
      envelope += (error > 0.0f ? attack : decay) * error;
      smoothed_0 += smoothing * (envelope - smoothed_0);
      smoothed_1 += smoothing * (smoothed_0 - smoothed_1);
      if (smoothed_1 > peak) {
        peak = smoothed_1;
      }
      *out++ = smoothed_1;
    }
    envelope_ = envelope;
    smoothed_[0] = smoothed_0;
    smoothed_[1] = smoothed_1;
    float error = peak - peak_;
    peak_ += (error > 0.0f ? 0.5f : 0.1f) * error;
  }

  inline float peak() const { return peak_; }
  inline float level() const { return smoothed_[1]; }  // The last sample's.

 private:
  float attack_;
  float decay_;
  float envelope_;
  float smoothed_[2];
  float smoothing_;
  float peak_;
  float freeze_;

  DISALLOW_COPY_AND_ASSIGN(EnvelopeFollower);
};

struct BandGain {
  float carrier;
  float vocoder;
};

class ChannelVocoder {
 public:
  ChannelVocoder() { }
  ~ChannelVocoder() { }

  void Init(float sample_rate) {
    modulator_filter_bank_.Init(sample_rate);
    carrier_filter_bank_.Init(sample_rate);
    limiter_.Init();
    output_low_pass_.Init();
    output_low_pass_.set_f_q<stmlib::FREQUENCY_ACCURATE>(kOutputLowPassHz / sample_rate, 0.707f);

    darker_state_ = 0.0f;
    darker_coefficient_ = 1.0f - expf(-2.0f * 3.14159265f * kDarkerHz / sample_rate);

    release_time_ = 0.5f;
    formant_shift_ = 0.5f;

    BandGain zero;
    zero.carrier = 0.0f;
    zero.vocoder = 0.0f;
    std::fill(&previous_gain_[0], &previous_gain_[kNumBands], zero);
    std::fill(&gain_[0], &gain_[kNumBands], zero);

    for (int32_t i = 0; i < kNumBands; ++i) {
      follower_[i].Init();
    }

    sample_rate_ = sample_rate;
    scan_ = false;
    scan_position_ = scan_offset_seconds_ = scan_glide_ = 0.0f;
    scan_write_ = scan_count_ = scan_samples_ = 0;
    scan_power_ = 0.0f;
    scan_mix_ = 0.0f;
    scan_played_ = 0.0f;
    holding_ = false;
    std::fill(&held_[0], &held_[kNumBands], 0.0f);
    std::fill(&held_previous_[0], &held_previous_[kNumBands], 0.0f);
  }

  // scan: whether to scan the ring (the freeze switch); position: 0 to 1;
  // offset_seconds: seconds of voice added to it; glide: 0 to 1.
  void set_scan(bool scan, float position, float offset_seconds, float glide) {
    scan_ = scan;
    scan_position_ = position;
    scan_offset_seconds_ = offset_seconds;
    scan_glide_ = glide;
  }

  // Diagnostics: the frames held, whether they are played, and where.
  inline int32_t scan_count() const { return scan_count_; }
  inline bool holding() const { return holding_; }
  inline float scan_played() const { return scan_played_; }

  void Process(
      const float* modulator,
      const float* carrier,
      float* out,
      size_t size) {
    // Scan (see the top): the held levels, and how much of them is heard.
    const bool was_holding = holding_;
    holding_ = scan_ && scan_count_ >= kScanMinFrames;
    if (holding_) {
      ScanLevels(!was_holding, size);
    }
    const float mix_start = scan_mix_;
    const float mix_step = static_cast<float>(size) / kScanMixSamples;
    scan_mix_ = holding_ ? std::min(1.0f, scan_mix_ + mix_step) : std::max(0.0f, scan_mix_ - mix_step);
    const float mix_end = scan_mix_;
    if (!holding_) {
      for (size_t j = 0; j < size; ++j) {
        scan_power_ += modulator[j] * modulator[j];
      }
    }

    // Run through filter banks.
    modulator_filter_bank_.Analyze(modulator, size);
    carrier_filter_bank_.Analyze(carrier, size);

    // Set the attack/release release_time of envelope followers. Not stock:
    // over 8 octaves (stock 6), for releases 4 times as long at the end.
    float f = 80.0f * stmlib::SemitonesToRatio(-96.0f * release_time_);
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float rate = modulator_filter_bank_.band(i).sample_rate;
      follower_[i].set_smoothing(1.0f - expf(-2.0f * 3.14159265f * kSmoothingHz / rate));
      float decay = f / rate;
      follower_[i].set_attack(decay * 2.0f);
      follower_[i].set_decay(decay * 0.5f);
      follower_[i].set_freeze(release_time_ > 0.995f);
      f *= 1.2599f;  // 2 ** (4/12.0), a third octave.
    }

    // Compute the amplitude (or modulation amount) in all bands.
    //
    // Not stock: the formant shift moves the bands' levels by up to an
    // octave either way (formant_shift_ 0 to 1, 0.5 none, as the fork's
    // zones): band i takes band i - 3 octaves' level (three bands to the
    // octave), the source bands' peak levels interpolated, a level beyond
    // the last or first band fading. Stock squeezed or stretched the bands'
    // spacing instead (by up to 4 either way), which piled a downward
    // shift's levels into the bands under the carrier's fundamental, leaving
    // one tone. As stock, the bands blend from their own envelopes at no
    // shift to the moved peak levels (formant_shift_amount), and the moved
    // levels are held to the power of the bands' own.
    float formant_shift_amount = 2.0f * fabs(formant_shift_ - 0.5f);
    formant_shift_amount *= (2.0f - formant_shift_amount);
    formant_shift_amount *= (2.0f - formant_shift_amount);
    const float bands_moved = 3.0f * 2.0f * (formant_shift_ - 0.5f);
    const float kLastBand = kNumBands - 1.0001f;
    float own_power = 0.0f;
    float moved_power = 0.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      float source = static_cast<float>(i) - bands_moved;
      float outside = source < 0.0f ? -source : source - kLastBand;
      float source_band = source;
      CONSTRAIN(source_band, 0.0f, kLastBand);
      MAKE_INTEGRAL_FRACTIONAL(source_band);
      float a = BandLevel(source_band_integral, mix_end);
      float b = BandLevel(source_band_integral + 1, mix_end);
      float band_gain = (a + (b - a) * source_band_fractional);
      if (outside > 0.0f) {
        band_gain *= 1.0f / (1.0f + outside);
      }
      gain_[i].carrier = band_gain;
      gain_[i].vocoder = 1.0f - formant_shift_amount;
      float peak = BandLevel(i, mix_end);
      own_power += peak * peak;
      moved_power += band_gain * band_gain;
    }
    float normalization = moved_power > 1e-12f ? sqrtf(own_power / moved_power) : 1.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      gain_[i].carrier *= normalization * formant_shift_amount;
    }

    for (int32_t i = 0; i < kNumBands; ++i) {
      size_t band_size = size / modulator_filter_bank_.band(i).decimation_factor;
      const float step = 1.0f / static_cast<float>(band_size);

      float* carrier = carrier_filter_bank_.band(i).samples;
      float* modulator = modulator_filter_bank_.band(i).samples;
      float* envelope = tmp_;

      follower_[i].Process(modulator, envelope, band_size);
      if (mix_start > 0.0f || mix_end > 0.0f) {
        // Toward the held level, both ramped over the block.
        const float held_step = (held_[i] - held_previous_[i]) * step;
        const float mix_band_step = (mix_end - mix_start) * step;
        float held = held_previous_[i];
        float mix = mix_start;
        for (size_t j = 0; j < band_size; ++j) {
          held += held_step;
          mix += mix_band_step;
          envelope[j] += mix * (held - envelope[j]);
        }
      }
      held_previous_[i] = held_[i];

      float vocoder_gain = previous_gain_[i].vocoder;
      float vocoder_gain_increment = (gain_[i].vocoder - vocoder_gain) * step;
      float carrier_gain = previous_gain_[i].carrier;
      float carrier_gain_increment = (gain_[i].carrier - carrier_gain) * step;
      for (size_t j = 0; j < band_size; ++j) {
        carrier[j] *= (carrier_gain + vocoder_gain * envelope[j]);
        vocoder_gain += vocoder_gain_increment;
        carrier_gain += carrier_gain_increment;
      }

      previous_gain_[i] = gain_[i];
    }

    if (!holding_) {
      KeepScanFrame(size);
    }

    carrier_filter_bank_.Synthesize(out, size);
    // Not stock: the top band, a high-pass from 7 kHz, passes the carrier's
    // highest harmonics whenever the voice has any hiss, a fizz 7 to 12 dB
    // above the LPC vocoder's from 8 to 16 kHz.
    output_low_pass_.Process<stmlib::FILTER_MODE_LOW_PASS>(out, out, size);
    // Not stock: a first-order shelf, kDarkerGain above about kDarkerHz,
    // against a saw's buzz.
    for (size_t i = 0; i < size; ++i) {
      darker_state_ += darker_coefficient_ * (out[i] - darker_state_);
      out[i] = darker_state_ + kDarkerGain * (out[i] - darker_state_);
    }
    // Stock's 1.4, 3 dB up: with a saw and the pitch following, the LPC
    // vocoder was about 3 dB louder. Here rather than the trim after it, so
    // that the limiter still holds the output under full scale.
    limiter_.Process(out, 2.0f, size);
  }

  void set_release_time(float release_time) {
    release_time_ = release_time;
  }

  void set_formant_shift(float formant_shift) {
    formant_shift_ = formant_shift;
  }

 private:
  static const int32_t kScanFrames = 250;    // 2 s of kScanHop.
  static const int32_t kScanHop = 256;       // 8 ms, as LpcVocoder's.
  static const int32_t kScanMinFrames = 25;  // 200 ms.
  static constexpr float kScanMinRms = 0.01f;  // -40 dBFS, as LpcVocoder's.
  static constexpr float kScanLevelScale = 8192.0f;  // Levels to 16 bits, up to 8.
  static constexpr float kScanGlideShortest = 0.005f;  // Seconds.
  static constexpr float kScanGlideLongest = 2.0f;
  static constexpr float kScanMixSamples = 640.0f;  // 20 ms.

  // A band's level for the gains: the follower's peak, toward the held level.
  inline float BandLevel(int32_t band, float mix) const {
    const float live = follower_[band].peak();
    return live + mix * (held_[band] - live);
  }

  // Not holding: every kScanHop samples, the bands' levels join the ring if the
  // input was louder than kScanMinRms.
  void KeepScanFrame(size_t size) {
    scan_samples_ += static_cast<int32_t>(size);
    if (scan_samples_ < kScanHop) return;
    if (scan_power_ > kScanMinRms * kScanMinRms * scan_samples_) {
      uint16_t* frame = scan_frames_[scan_write_];
      for (int32_t i = 0; i < kNumBands; ++i) {
        float level = follower_[i].level() * kScanLevelScale;
        frame[i] = static_cast<uint16_t>(std::min(65535.0f, std::max(0.0f, level)));
      }
      scan_write_ = (scan_write_ + 1) % kScanFrames;
      scan_count_ = std::min(scan_count_ + 1, kScanFrames);
    }
    scan_samples_ -= kScanHop;
    scan_power_ = 0.0f;
  }

  // Holding: the held levels glide toward the ring's at the position; at once
  // when holding starts.
  void ScanLevels(bool start, size_t size) {
    const float last = static_cast<float>(scan_count_ - 1);
    float place = scan_position_ * last + scan_offset_seconds_ * sample_rate_ / kScanHop;
    place = std::max(0.0f, std::min(place, last));
    scan_played_ = place / last;
    const int32_t index = static_cast<int32_t>(place);
    const float t = place - index;
    const int32_t oldest = (scan_write_ - scan_count_ + kScanFrames) % kScanFrames;
    const uint16_t* a = scan_frames_[(oldest + index) % kScanFrames];
    const uint16_t* b = scan_frames_[(oldest + std::min(index + 1, scan_count_ - 1)) % kScanFrames];
    const float glide_seconds = kScanGlideShortest *
        powf(kScanGlideLongest / kScanGlideShortest, scan_glide_);
    const float coefficient = start ? 1.0f : 1.0f - expf(-static_cast<float>(size) / (glide_seconds * sample_rate_));
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float target = (a[i] + (b[i] - a[i]) * t) / kScanLevelScale;
      held_[i] += coefficient * (target - held_[i]);
    }
  }

  static constexpr float kOutputLowPassHz = 8000.0f;
  // The envelopes' smoothing, below the voice's pitch (see
  // EnvelopeFollower::Process()).
  static constexpr float kSmoothingHz = 30.0f;
  static constexpr float kDarkerHz = 2000.0f;
  static constexpr float kDarkerGain = 0.63f;  // -4 dB.

  float release_time_;
  float formant_shift_;
  stmlib::Svf output_low_pass_;
  float darker_state_;
  float darker_coefficient_;

  BandGain previous_gain_[kNumBands];
  BandGain gain_[kNumBands];

  float tmp_[kMaxFilterBankBlockSize];

  FilterBank modulator_filter_bank_;
  FilterBank carrier_filter_bank_;
  Limiter limiter_;
  EnvelopeFollower follower_[kNumBands];

  float sample_rate_;
  bool scan_;
  float scan_position_;
  float scan_offset_seconds_;
  float scan_glide_;
  uint16_t scan_frames_[kScanFrames][kNumBands];
  int32_t scan_write_;
  int32_t scan_count_;
  int32_t scan_samples_;  // Since the last frame.
  float scan_power_;      // The input's, since the last frame.
  bool holding_;
  float scan_mix_;        // 0 the bands' own levels, 1 the held.
  float scan_played_;     // The place played, 0 to 1.
  float held_[kNumBands];
  float held_previous_[kNumBands];  // At the start of the block.

  DISALLOW_COPY_AND_ASSIGN(ChannelVocoder);
};

}  // namespace warps

#endif  // WARPS_DSP_CHANNEL_VOCODER_H_
