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
// with the time constant kScanGlideSeconds. The bands crossfade between their
// own levels and the held ones over kScanMixSamples, and the effects (below)
// work on the result, held or not. Until kScanMinFrames are held, the bands stay
// live.
// Each frame also keeps the note followed then (set_scan()'s note), played
// back at the same place and gliding as the levels do (held_note()), so that
// following the voice, the frozen melody moves with the frozen words.
//
// Not stock either, the effects on the band levels (set_effects(), Modulator's
// Timbre), once per block and in this order: shuffle (each band toward the
// mirrored band's level); stepped (every band's level held, 10 to 160 ms);
// stutter (slices of frames repeated while the carrier keeps playing); partial
// freeze (bands held at random, 0.3 to 2 s at a time); contrast or compression
// (the levels against the loudest to a power, the bands' total power kept);
// quantize (each level rounded, in steps of up to 18 dB).

#ifndef WARPS_DSP_CHANNEL_VOCODER_H_
#define WARPS_DSP_CHANNEL_VOCODER_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/units.h"
#include "stmlib/utils/random.h"

#include "warps/dsp/filter_bank.h"
#include "warps/dsp/limiter.h"
#include "warps/dsp/log2.h"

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

#if WARPS_LANES
// A set of bands' EnvelopeFollowers (FilterBank::set()), a band to a lane.
struct FollowerLanes {
  float envelope[4];
  float smoothed[2][4];
  float smoothing[4];
  float attack[4];
  float decay[4];
  float peak[4];

  // EnvelopeFollower::Process(), in and out interleaved.
  void Process(const float* in, float* out, size_t size, bool freeze) {
    using namespace lanes;
    const F4 zero = Dup(0.0f);
    const F4 follower_gain = Dup(kFollowerGain);
    const F4 smooth = freeze ? zero : Load(smoothing);
    const F4 rise = freeze ? zero : Load(attack);
    const F4 fall = freeze ? zero : Load(decay);
    F4 e = Load(envelope);
    F4 s0 = Load(smoothed[0]);
    F4 s1 = Load(smoothed[1]);
    F4 highest = zero;
    for (size_t j = 0; j < size; ++j) {
      const F4 error = Sub(Abs(Mul(Load(in + 4 * j), follower_gain)), e);
      e = MulAdd(e, Select(Positive(error), rise, fall), error);
      s0 = MulAdd(s0, smooth, Sub(e, s0));
      s1 = MulAdd(s1, smooth, Sub(s0, s1));
      highest = Max(highest, s1);
      Store(out + 4 * j, s1);
    }
    Store(envelope, e);
    Store(smoothed[0], s0);
    Store(smoothed[1], s1);
    const F4 p = Load(peak);
    const F4 error = Sub(highest, p);
    Store(peak, MulAdd(p, Select(Positive(error), Dup(0.5f), Dup(0.1f)), error));
  }
};
#endif  // WARPS_LANES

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

    std::fill(&previous_carrier_gain_[0], &previous_carrier_gain_[kPaddedBands], 0.0f);
    std::fill(&carrier_gain_[0], &carrier_gain_[kPaddedBands], 0.0f);
    previous_vocoder_gain_ = vocoder_gain_ = 0.0f;

    followers_release_time_ = -1.0f;  // Set by the first Process().
    followers_freeze_ = false;
#if WARPS_LANES
    std::fill(&followers_[0], &followers_[kMaxSets], FollowerLanes());
    for (int32_t n = 0, i = 0; n < modulator_filter_bank_.num_sets(); ++n) {
      for (int32_t k = 0; k < modulator_filter_bank_.set(n).count; ++k, ++i) {
        band_set_[i] = n;
        band_lane_[i] = k;
      }
    }
#endif
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float smoothing = 1.0f - expf(
          -2.0f * 3.14159265f * kSmoothingHz / modulator_filter_bank_.band(i).sample_rate);
#if WARPS_LANES
      followers_[band_set_[i]].smoothing[band_lane_[i]] = smoothing;
#else
      follower_[i].Init();
      follower_[i].set_smoothing(smoothing);
#endif
    }

    sample_rate_ = sample_rate;
    scan_ = false;
    scan_position_ = scan_offset_seconds_ = 0.0f;
    scan_write_ = scan_count_ = scan_samples_ = 0;
    scan_power_ = 0.0f;
    scan_mix_ = 0.0f;
    scan_played_ = 0.0f;
    scan_glide_size_ = 0;
    scan_glide_coefficient_ = 1.0f;
    holding_ = false;
    note_ = held_note_ = 0.0f;
    std::fill(&held_[0], &held_[kNumBands], 0.0f);
    std::fill(&held_previous_[0], &held_previous_[kNumBands], 0.0f);

    effects_ = Effects();
    output_gain_ = 1.0f;
    effects_active_ = false;
    block_index_ = 0;
    step_countdown_ = 0;
    std::fill(&stutter_buffers_[0][0][0], &stutter_buffers_[0][0][0] + 2 * kStutterLongest * kNumBands, 0);
    stutter_capture_ = stutter_buffers_[0];
    stutter_loop_ = stutter_buffers_[1];
    stutter_position_ = 0;
    stutter_length_ = stutter_loop_length_ = kStutterLongest;
    stutter_repeating_ = stutter_reverse_ = false;
    stutter_mix_ = 0.0f;
    partial_active_ = false;
    for (int32_t i = 0; i < kNumBands; ++i) {
      stepped_[i] = frozen_level_[i] = freeze_mix_[i] = processed_[i] = 0.0f;
      frozen_[i] = false;
      freeze_countdown_[i] = i + 1;
      effect_weight_[i] = effect_weight_previous_[i] = 0.0f;
      effect_level_[i] = effect_level_previous_[i] = 0.0f;
      effect_gain_[i] = effect_gain_previous_[i] = shape_gain_[i] = quantize_gain_[i] = 1.0f;
    }
  }

  // scan: whether to scan the ring (the freeze switch); position: 0 to 1;
  // offset_seconds: seconds of voice added to it.
  // note: the note followed now (the last voiced pitch), kept with the frames.
  void set_scan(bool scan, float position, float offset_seconds, float note) {
    scan_ = scan;
    note_ = note;
    scan_position_ = position;
    scan_offset_seconds_ = offset_seconds;
  }

  // Diagnostics: the frames held, whether they are played, and where.
  inline int32_t scan_count() const { return scan_count_; }
  inline bool holding() const { return holding_; }
  inline float scan_played() const { return scan_played_; }
  // While holding, the note kept with the frames at the place played.
  inline float held_note() const { return held_note_; }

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
    if (release_time_ != followers_release_time_) {
      followers_release_time_ = release_time_;
      followers_freeze_ = release_time_ > 0.995f;
      float f = 80.0f * stmlib::SemitonesToRatio(-96.0f * release_time_);
      for (int32_t i = 0; i < kNumBands; ++i) {
        const float rate = modulator_filter_bank_.band(i).sample_rate;
        float decay = f / rate;
#if WARPS_LANES
        followers_[band_set_[i]].attack[band_lane_[i]] = decay * 2.0f;
        followers_[band_set_[i]].decay[band_lane_[i]] = decay * 0.5f;
#else
        follower_[i].set_attack(decay * 2.0f);
        follower_[i].set_decay(decay * 0.5f);
        follower_[i].set_freeze(followers_freeze_);
#endif
        f *= 1.2599f;  // 2 ** (4/12.0), a third octave.
      }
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
    ProcessEffects(size);
    float formant_shift_amount = 2.0f * fabs(formant_shift_ - 0.5f);
    formant_shift_amount *= (2.0f - formant_shift_amount);
    formant_shift_amount *= (2.0f - formant_shift_amount);
    vocoder_gain_ = 1.0f - formant_shift_amount;
    if (formant_shift_amount == 0.0f) {
      std::fill(&carrier_gain_[0], &carrier_gain_[kNumBands], 0.0f);
    } else {
      ShiftLevels(formant_shift_amount, mix_end);
    }

#if WARPS_LANES
    for (int32_t n = 0; n < modulator_filter_bank_.num_sets(); ++n) {
      const size_t band_size = size / modulator_filter_bank_.set_decimation_factor(n);
      followers_[n].Process(modulator_filter_bank_.set_samples(n), envelope_, band_size, followers_freeze_);
      ApplyBands(n, envelope_, carrier_filter_bank_.set_samples(n), band_size, mix_start, mix_end);
    }
#else
    for (int32_t i = 0; i < kNumBands; ++i) {
      const size_t band_size = size / modulator_filter_bank_.band(i).decimation_factor;
      follower_[i].Process(modulator_filter_bank_.band(i).samples, envelope_, band_size);
      ApplyBands(i, envelope_, carrier_filter_bank_.band(i).samples, band_size, mix_start, mix_end);
    }
#endif
    std::copy(&held_[0], &held_[kNumBands], &held_previous_[0]);
    if (effects_active_) {
      std::copy(&effect_weight_[0], &effect_weight_[kNumBands], &effect_weight_previous_[0]);
      std::copy(&effect_level_[0], &effect_level_[kNumBands], &effect_level_previous_[0]);
      std::copy(&effect_gain_[0], &effect_gain_[kNumBands], &effect_gain_previous_[0]);
    }
    std::copy(&carrier_gain_[0], &carrier_gain_[kNumBands], &previous_carrier_gain_[0]);
    previous_vocoder_gain_ = vocoder_gain_;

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
    float darker = darker_state_;
    const float darker_coefficient = darker_coefficient_;
    for (size_t i = 0; i < size; ++i) {
      darker += darker_coefficient * (out[i] - darker);
      out[i] = darker + kDarkerGain * (out[i] - darker);
    }
    darker_state_ = darker;
    // Stock's 1.4, 3 dB up: with a saw and the pitch following, the LPC
    // vocoder was about 3 dB louder. Here rather than the trim after it, so
    // that the limiter still holds the output under full scale.
    limiter_.Process(out, 2.0f * output_gain_, size);
  }

  // The effects on the band levels (see the top), each 0 to 1, the stutter's
  // reversed share a chance.
  struct Effects {
    float shuffle;
    float stepped;
    float stutter;
    float stutter_reverse;
    float partial_freeze;
    float contrast;
    float compression;
    float quantize;
  };

  void set_effects(const Effects& effects) {
    effects_ = effects;
  }

  // Before the limiter, so that it still holds the output under full scale.
  void set_output_gain(float output_gain) {
    output_gain_ = output_gain;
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
  static constexpr float kScanGlideSeconds = 0.05f;
  static constexpr float kScanMixSamples = 640.0f;  // 20 ms.

  // Of the arrays that ApplyBand() reads four bands at a time, from any band.
  static const int32_t kPaddedBands = kNumBands + 3;

  // How much of the held levels a block hears (scan_mix_ at its start and end).
  enum HeldMix {
    HELD_NONE,
    HELD_MIXED,
    HELD_ONLY  // The bands' own envelopes unheard.
  };

  // The moved levels (see Process()), into carrier_gain_.
  void ShiftLevels(float formant_shift_amount, float mix) {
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
      float a = BandLevel(source_band_integral, mix);
      float b = BandLevel(source_band_integral + 1, mix);
      float band_gain = (a + (b - a) * source_band_fractional);
      if (outside > 0.0f) {
        band_gain *= 1.0f / (1.0f + outside);
      }
      carrier_gain_[i] = band_gain;
      float peak = BandLevel(i, mix);
      own_power += peak * peak;
      moved_power += band_gain * band_gain;
    }
    float normalization = moved_power > 1e-12f ? sqrtf(own_power / moved_power) : 1.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      carrier_gain_[i] *= normalization * formant_shift_amount;
    }
  }

  // ApplyBand() for the held mix and the effects there are now. index: the
  // band, or the set of bands.
  void ApplyBands(int32_t index, const float* envelope, float* carrier, size_t band_size,
                  float mix_start, float mix_end) {
    const float step = 1.0f / static_cast<float>(band_size);
    if (mix_start >= 1.0f && mix_end >= 1.0f) {
      if (effects_active_) {
        ApplyBand<HELD_ONLY, true>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      } else {
        ApplyBand<HELD_ONLY, false>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      }
    } else if (mix_start > 0.0f || mix_end > 0.0f) {
      if (effects_active_) {
        ApplyBand<HELD_MIXED, true>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      } else {
        ApplyBand<HELD_MIXED, false>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      }
    } else {
      if (effects_active_) {
        ApplyBand<HELD_NONE, true>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      } else {
        ApplyBand<HELD_NONE, false>(index, envelope, carrier, band_size, mix_start, mix_end, step);
      }
    }
  }

#if !WARPS_LANES
  // Band i's envelope, in one pass: toward the held level (kHeldMix), then
  // toward the effects' level by their weight and times their gain (kEffects),
  // then on the carrier; everything ramped over the block.
  template<HeldMix kHeldMix, bool kEffects>
  void ApplyBand(
      int32_t i,
      const float* envelope,
      float* carrier,
      size_t band_size,
      float mix_start,
      float mix_end,
      float step) {
    float held = held_previous_[i];
    float mix = mix_start;
    const float held_step = (held_[i] - held_previous_[i]) * step;
    const float mix_step = (mix_end - mix_start) * step;
    float weight = effect_weight_previous_[i];
    float level = effect_level_previous_[i];
    float gain = effect_gain_previous_[i];
    const float weight_step = (effect_weight_[i] - weight) * step;
    const float level_step = (effect_level_[i] - level) * step;
    const float gain_step = (effect_gain_[i] - gain) * step;
    float vocoder_gain = previous_vocoder_gain_;
    const float vocoder_gain_increment = (vocoder_gain_ - vocoder_gain) * step;
    float carrier_gain = previous_carrier_gain_[i];
    const float carrier_gain_increment = (carrier_gain_[i] - carrier_gain) * step;
    for (size_t j = 0; j < band_size; ++j) {
      float e;
      if (kHeldMix == HELD_ONLY) {
        held += held_step;
        e = held;
      } else if (kHeldMix == HELD_MIXED) {
        held += held_step;
        mix += mix_step;
        e = envelope[j];
        e += mix * (held - e);
      } else {
        e = envelope[j];
      }
      if (kEffects) {
        weight += weight_step;
        level += level_step;
        gain += gain_step;
        e = (e + weight * (level - e)) * gain;
      }
      carrier[j] *= (carrier_gain + vocoder_gain * e);
      vocoder_gain += vocoder_gain_increment;
      carrier_gain += carrier_gain_increment;
    }
  }
#else
  // The scalar ApplyBand()'s operations, for set n's bands, interleaved.
  template<HeldMix kHeldMix, bool kEffects>
  void ApplyBand(
      int32_t n,
      const float* envelope,
      float* carrier,
      size_t band_size,
      float mix_start,
      float mix_end,
      float step) {
    using namespace lanes;
    const int32_t first = modulator_filter_bank_.set(n).first;
    const F4 steps = Dup(step);
    F4 held = Load(&held_previous_[first]);
    const F4 held_step = Mul(Sub(Load(&held_[first]), held), steps);
    F4 mix = Dup(mix_start);
    const F4 mix_step = Dup((mix_end - mix_start) * step);
    F4 weight = Load(&effect_weight_previous_[first]);
    const F4 weight_step = Mul(Sub(Load(&effect_weight_[first]), weight), steps);
    F4 level = Load(&effect_level_previous_[first]);
    const F4 level_step = Mul(Sub(Load(&effect_level_[first]), level), steps);
    F4 gain = Load(&effect_gain_previous_[first]);
    const F4 gain_step = Mul(Sub(Load(&effect_gain_[first]), gain), steps);
    F4 vocoder_gain = Dup(previous_vocoder_gain_);
    const F4 vocoder_gain_increment = Dup((vocoder_gain_ - previous_vocoder_gain_) * step);
    F4 carrier_gain = Load(&previous_carrier_gain_[first]);
    const F4 carrier_gain_increment = Mul(Sub(Load(&carrier_gain_[first]), carrier_gain), steps);
    for (size_t j = 0; j < band_size; ++j) {
      F4 e;
      if (kHeldMix == HELD_ONLY) {
        held = Add(held, held_step);
        e = held;
      } else if (kHeldMix == HELD_MIXED) {
        held = Add(held, held_step);
        mix = Add(mix, mix_step);
        e = Load(envelope + 4 * j);
        e = MulAdd(e, mix, Sub(held, e));
      } else {
        e = Load(envelope + 4 * j);
      }
      if (kEffects) {
        weight = Add(weight, weight_step);
        level = Add(level, level_step);
        gain = Add(gain, gain_step);
        e = Mul(MulAdd(e, weight, Sub(level, e)), gain);
      }
      Store(carrier + 4 * j, Mul(Load(carrier + 4 * j), MulAdd(carrier_gain, vocoder_gain, e)));
      vocoder_gain = Add(vocoder_gain, vocoder_gain_increment);
      carrier_gain = Add(carrier_gain, carrier_gain_increment);
    }
  }
#endif  // WARPS_LANES

  // A band's follower: the envelope's peak, and its last value.
#if WARPS_LANES
  inline float FollowerPeak(int32_t band) const { return followers_[band_set_[band]].peak[band_lane_[band]]; }
  inline float FollowerLevel(int32_t band) const {
    return followers_[band_set_[band]].smoothed[1][band_lane_[band]];
  }
#else
  inline float FollowerPeak(int32_t band) const { return follower_[band].peak(); }
  inline float FollowerLevel(int32_t band) const { return follower_[band].level(); }
#endif

  // A band's level for the gains: the follower's peak toward the held level,
  // or that put through the effects.
  inline float BandLevel(int32_t band, float mix) const {
    if (effects_active_) {
      return processed_[band];
    }
    const float live = FollowerPeak(band);
    return live + mix * (held_[band] - live);
  }

  // A band's level for the effects: the follower's toward the held level.
  inline float SourceLevel(int32_t band) const {
    const float live = FollowerLevel(band);
    return live + scan_mix_ * (held_[band] - live);
  }

  // Not holding: every kScanHop samples, the bands' levels join the ring if the
  // input was louder than kScanMinRms.
  void KeepScanFrame(size_t size) {
    scan_samples_ += static_cast<int32_t>(size);
    if (scan_samples_ < kScanHop) return;
    if (scan_power_ > kScanMinRms * kScanMinRms * scan_samples_) {
      uint16_t* frame = scan_frames_[scan_write_];
      for (int32_t i = 0; i < kNumBands; ++i) {
        float level = FollowerLevel(i) * kScanLevelScale;
        frame[i] = static_cast<uint16_t>(std::min(65535.0f, std::max(0.0f, level)));
      }
      scan_notes_[scan_write_] = note_;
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
    if (size != scan_glide_size_) {
      scan_glide_size_ = size;
      scan_glide_coefficient_ = 1.0f - expf(-static_cast<float>(size) / (kScanGlideSeconds * sample_rate_));
    }
    const float coefficient = start ? 1.0f : scan_glide_coefficient_;
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float target = (a[i] + (b[i] - a[i]) * t) / kScanLevelScale;
      held_[i] += coefficient * (target - held_[i]);
    }
    const float note_a = scan_notes_[(oldest + index) % kScanFrames];
    const float note_b = scan_notes_[(oldest + std::min(index + 1, scan_count_ - 1)) % kScanFrames];
    held_note_ += coefficient * (note_a + (note_b - note_a) * t - held_note_);
  }

  // The effects (see the top): frames of kEffectHop samples.
  static const int32_t kEffectBlocks = 8;     // 5 ms, in 20-sample blocks.
  static const int32_t kEffectHop = 160;
  static const int32_t kStutterLongest = 40;  // Frames: 200 ms, at amount 0.
  static constexpr float kStutterShortening = -3.3219f;  // Doublings: to 20 ms at 1.
  static constexpr float kMostContrastPower = 5.0f;     // Added to 1.
  static constexpr float kMostCompressionPower = 0.9f;  // Taken from 1.
  static constexpr float kMostQuantizeStep = 3.0f;      // Doublings: 18 dB.
  static constexpr float kMostEffectGain = 16.0f;
  static const int32_t kGainBlocks = 4;

  void ProcessEffects(size_t size) {
    const Effects& e = effects_;
    effects_active_ = (e.shuffle > 0.0f || e.stepped > 0.0f || e.stutter > 0.0f ||
        e.partial_freeze > 0.0f || e.contrast > 0.0f || e.compression > 0.0f ||
        e.quantize > 0.0f || stutter_mix_ > 0.001f || partial_active_);
    if (!effects_active_) {
      for (int32_t i = 0; i < kNumBands; ++i) {
        effect_weight_previous_[i] = 0.0f;
        effect_gain_[i] = effect_gain_previous_[i] = 1.0f;
        effect_level_previous_[i] = SourceLevel(i);
      }
      return;
    }
    // The work that is not done every block takes blocks of its own, so that
    // no one block has it all: the frames on block 0 of kEffectBlocks, the
    // contrast or compression on 1 and 5, the quantize on 3 and 7.
    block_index_ = (block_index_ + 1) % kEffectBlocks;
    const bool frame = block_index_ == 0;

    float x[kNumBands];
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float own = SourceLevel(i);
      x[i] = own + e.shuffle * (SourceLevel(kNumBands - 1 - i) - own);
    }

    if (frame && --step_countdown_ <= 0) {
      std::copy(&x[0], &x[kNumBands], &stepped_[0]);
      step_countdown_ = static_cast<int32_t>(2.0f * Pow2(4.0f * e.stepped) + 0.5f);
    }
    const float step_weight = std::min(1.0f, e.stepped * 10.0f);
    for (int32_t i = 0; i < kNumBands; ++i) {
      x[i] += step_weight * (stepped_[i] - x[i]);
    }

    if (frame) {
      StutterFrame(x);
    }
    const float stutter_change = (stutter_repeating_ ? 1.0f : 0.0f) - stutter_mix_;
    const float stutter_most = static_cast<float>(size) / kEffectHop;
    stutter_mix_ += std::max(-stutter_most, std::min(stutter_most, stutter_change));
    if (stutter_mix_ > 0.0f) {
      const int32_t forwards = std::min(stutter_position_, stutter_loop_length_ - 1);
      const uint16_t* repeated = stutter_loop_[
          stutter_reverse_ ? stutter_loop_length_ - 1 - forwards : forwards];
      for (int32_t i = 0; i < kNumBands; ++i) {
        x[i] += stutter_mix_ * (repeated[i] / kScanLevelScale - x[i]);
      }
    }

    partial_active_ = false;
    const float freeze_most = static_cast<float>(size) / 960.0f;  // 30 ms.
    for (int32_t i = 0; i < kNumBands; ++i) {
      if (frame && --freeze_countdown_[i] <= 0) {
        const bool frozen = stmlib::Random::GetFloat() < e.partial_freeze;
        if (frozen && !frozen_[i]) {
          frozen_level_[i] = x[i];
        }
        frozen_[i] = frozen;
        freeze_countdown_[i] = 60 + stmlib::Random::GetWord() % 340;
      }
      const float change = (frozen_[i] ? 1.0f : 0.0f) - freeze_mix_[i];
      freeze_mix_[i] += std::max(-freeze_most, std::min(freeze_most, change));
      x[i] += freeze_mix_[i] * (frozen_level_[i] - x[i]);
      partial_active_ = partial_active_ || freeze_mix_[i] > 0.001f;
    }

    // The gains every kGainBlocks (the levels are smoothed at kSmoothingHz),
    // and glide towards them every block.
    const int32_t gain_block = block_index_ % kGainBlocks;
    if (gain_block == 1) {
      std::fill(&shape_gain_[0], &shape_gain_[kNumBands], 1.0f);
      const float power = 1.0f + kMostContrastPower * e.contrast - kMostCompressionPower * e.compression;
      if (power != 1.0f) {
        ShapeLevels(x, power, shape_gain_);
      }
    } else if (gain_block == 3) {
      std::fill(&quantize_gain_[0], &quantize_gain_[kNumBands], 1.0f);
      if (e.quantize > 0.0f) {
        const float step = kMostQuantizeStep * e.quantize;
        for (int32_t i = 0; i < kNumBands; ++i) {
          const float level = x[i] * shape_gain_[i];
          if (level > 1e-6f) {
            const float doublings = Log2(level);
            quantize_gain_[i] = Pow2(floorf(doublings / step + 0.5f) * step - doublings);
          }
        }
      }
    }

    for (int32_t i = 0; i < kNumBands; ++i) {
      effect_weight_[i] = 1.0f - (1.0f - e.shuffle) * (1.0f - step_weight) *
          (1.0f - stutter_mix_) * (1.0f - freeze_mix_[i]);
      effect_level_[i] = x[i];
      const float gain_target = std::min(kMostEffectGain, shape_gain_[i] * quantize_gain_[i]);
      effect_gain_[i] += (1.0f / kGainBlocks) * (gain_target - effect_gain_[i]);
      processed_[i] = x[i] * effect_gain_[i];
    }
  }

  // A frame of the stutter: slices of frames, 200 ms at amount 0 to 20 ms at
  // 1; with probability amount squared a slice repeats a captured one,
  // forwards or backwards: the slice just heard if it was live, else (one
  // time in four) the slice captured meanwhile, or the same again (as Swarm's
  // stutter).
  void StutterFrame(const float* x) {
    const Effects& e = effects_;
    uint16_t* captured = stutter_capture_[stutter_position_];
    for (int32_t i = 0; i < kNumBands; ++i) {
      captured[i] = static_cast<uint16_t>(std::min(65535.0f, x[i] * kScanLevelScale));
    }
    if (++stutter_position_ < stutter_length_) {
      return;
    }
    const int32_t captured_length = stutter_length_;
    const bool was_repeating = stutter_repeating_;
    stutter_repeating_ = stmlib::Random::GetFloat() < e.stutter * e.stutter;
    if (stutter_repeating_) {
      if (!was_repeating || stmlib::Random::GetFloat() < 0.25f) {
        std::swap(stutter_capture_, stutter_loop_);
        stutter_loop_length_ = captured_length;
        stutter_reverse_ = stmlib::Random::GetFloat() < e.stutter_reverse;
      }
      stutter_length_ = stutter_loop_length_;
    } else {
      const float length = kStutterLongest * Pow2(kStutterShortening * e.stutter);
      stutter_length_ = static_cast<int32_t>(length + 0.5f);
    }
    stutter_position_ = 0;
  }

  // Contrast (power over 1: only the loudest bands stay open) or compression
  // (under 1: they flatten): the levels against the loudest to the power, the
  // bands' total power kept.
  void ShapeLevels(const float* x, float power, float* gains) const {
    float loudest = 0.0f;
    float before = 0.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      loudest = std::max(loudest, x[i]);
      before += x[i] * x[i];
    }
    if (loudest <= 1e-6f) {
      return;
    }
    float shaped[kNumBands];
    float after = 0.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      shaped[i] = x[i] > 0.0f ? loudest * Pow2(std::max(-10.0f, power * Log2(x[i] / loudest))) : 0.0f;
      after += shaped[i] * shaped[i];
    }
    const float keep = after > 1e-12f ? sqrtf(before / after) : 1.0f;
    for (int32_t i = 0; i < kNumBands; ++i) {
      if (x[i] > 1e-6f) {
        gains[i] = std::min(kMostEffectGain, shaped[i] * keep / x[i]);
      }
    }
  }

  Effects effects_;
  float output_gain_;
  bool effects_active_;
  int32_t block_index_;
  int32_t step_countdown_;
  float stepped_[kNumBands];
  uint16_t stutter_buffers_[2][kStutterLongest][kNumBands];  // As scan_frames_.
  uint16_t (*stutter_capture_)[kNumBands];
  uint16_t (*stutter_loop_)[kNumBands];
  int32_t stutter_position_;
  int32_t stutter_length_;
  int32_t stutter_loop_length_;
  bool stutter_repeating_;
  bool stutter_reverse_;
  float stutter_mix_;
  bool frozen_[kNumBands];
  int32_t freeze_countdown_[kNumBands];
  float frozen_level_[kNumBands];
  float freeze_mix_[kNumBands];
  bool partial_active_;
  float processed_[kNumBands];
  float effect_weight_[kPaddedBands];
  float effect_weight_previous_[kPaddedBands];
  float effect_level_[kPaddedBands];
  float effect_level_previous_[kPaddedBands];
  float effect_gain_[kPaddedBands];
  float effect_gain_previous_[kPaddedBands];
  float shape_gain_[kNumBands];
  float quantize_gain_[kNumBands];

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

  // The bands' gains on the carrier itself, and on it times the envelope.
  float previous_carrier_gain_[kPaddedBands];
  float carrier_gain_[kPaddedBands];
  float previous_vocoder_gain_;
  float vocoder_gain_;

#if WARPS_LANES
  alignas(8) float envelope_[4 * kMaxFilterBankBlockSize];
#else
  float envelope_[kMaxFilterBankBlockSize];
#endif

  FilterBank modulator_filter_bank_;
  FilterBank carrier_filter_bank_;
  Limiter limiter_;
#if WARPS_LANES
  static const int32_t kMaxSets = (kNumBands + 3) / 4 + 2;  // FilterBank's.
  FollowerLanes followers_[kMaxSets];
  uint8_t band_set_[kNumBands];   // Each band's set,
  uint8_t band_lane_[kNumBands];  // and its lane there.
#else
  EnvelopeFollower follower_[kNumBands];
#endif
  float followers_release_time_;  // The release_time_ that they are set for.
  bool followers_freeze_;

  float sample_rate_;
  bool scan_;
  float scan_position_;
  float scan_offset_seconds_;
  uint16_t scan_frames_[kScanFrames][kNumBands];
  float scan_notes_[kScanFrames];
  float note_;       // set_scan()'s.
  float held_note_;  // See held_note().
  int32_t scan_write_;
  int32_t scan_count_;
  int32_t scan_samples_;  // Since the last frame.
  float scan_power_;      // The input's, since the last frame.
  bool holding_;
  float scan_mix_;        // 0 the bands' own levels, 1 the held.
  float scan_played_;     // The place played, 0 to 1.
  size_t scan_glide_size_;        // The block size scan_glide_coefficient_ is for.
  float scan_glide_coefficient_;  // Per block, for kScanGlideSeconds.
  float held_[kPaddedBands];
  float held_previous_[kPaddedBands];  // At the start of the block.

  DISALLOW_COPY_AND_ASSIGN(ChannelVocoder);
};

}  // namespace warps

#endif  // WARPS_DSP_CHANNEL_VOCODER_H_
