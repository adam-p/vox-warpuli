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
// either way, held to the bands' own power (see Process()). Unchanged
// otherwise.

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
  }

  void Process(
      const float* modulator,
      const float* carrier,
      float* out,
      size_t size) {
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
      float a = follower_[source_band_integral].peak();
      float b = follower_[source_band_integral + 1].peak();
      float band_gain = (a + (b - a) * source_band_fractional);
      if (outside > 0.0f) {
        band_gain *= 1.0f / (1.0f + outside);
      }
      gain_[i].carrier = band_gain;
      gain_[i].vocoder = 1.0f - formant_shift_amount;
      float peak = follower_[i].peak();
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
    limiter_.Process(out, 1.4f, size);
  }

  void set_release_time(float release_time) {
    release_time_ = release_time;
  }

  void set_formant_shift(float formant_shift) {
    formant_shift_ = formant_shift;
  }

 private:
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

  DISALLOW_COPY_AND_ASSIGN(ChannelVocoder);
};

}  // namespace warps

#endif  // WARPS_DSP_CHANNEL_VOCODER_H_
