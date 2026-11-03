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
// Swarm chords: a chord on a root, each note a small swarm of saws
// (polyBLEP) spread +-kSpread cents and each drifting at random by up to
// kDrift cents, towards a new target every 0.1 to 0.4 s. Just intonation.
//
// A value from 0 to 1 picks one of kChords in equal steps, and within its
// step the voicing: close below kOpenFrom, open (the upper notes spread over
// two octaves) from there, and from kSubFrom an octave below the root fading
// in, to its full level at the step's end. The chord and the voicing change
// only once the value is kHysteresis past a boundary, so that a noisy pot or
// CV does not flicker between them. The notes are slots: the root, two upper
// notes (kSawsPerNote saws each) and the sub-octave (kSubSaws). Levels move
// with a time constant of kFadeSeconds; a slot whose pitch changes fades out
// to kSwitchLevel, takes its new pitch, and fades back in. The sum is held at
// one saw's level (the saws are mostly uncorrelated), then low-passed as
// Oscillator's saw is.

#ifndef WARPS_DSP_CHORDS_H_
#define WARPS_DSP_CHORDS_H_

#include <algorithm>
#include <cmath>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/units.h"
#include "stmlib/utils/random.h"

namespace warps {

class Chords {
 public:
  static const int kSlots = 4;  // The root, two upper notes, the sub-octave.
  static const int kSawsPerNote = 8;
  static const int kSubSaws = 4;
  static const int kChords = 6;

  // The upper notes' ratios to the root, close and open; 0: silent.
  struct Chord {
    const char* name;
    float close[2];
    float open[2];
  };

  static const Chord& GetChord(int index) {
    static const Chord chords[kChords] = {
      { "unison", { 0.0f, 0.0f }, { 0.0f, 0.0f } },
      { "fifth", { 1.5f, 0.0f }, { 3.0f, 0.0f } },
      { "fifth and octave", { 1.5f, 2.0f }, { 2.0f, 3.0f } },
      { "major", { 1.25f, 1.5f }, { 1.5f, 2.5f } },
      { "minor", { 1.2f, 1.5f }, { 1.5f, 2.4f } },
      { "sus4", { 4.0f / 3.0f, 1.5f }, { 1.5f, 8.0f / 3.0f } },
    };
    return chords[index];
  }

  void Init(float sample_rate) {
    sample_rate_ = sample_rate;
    for (int n = 0; n < kSlots; ++n) {
      level_[n] = n == 0 ? 1.0f : 0.0f;
      ratio_[n] = n == kSlots - 1 ? 0.5f : 1.0f;
      for (int s = 0; s < kSawsPerNote; ++s) {
        Saw& saw = saws_[n][s];
        saw.phase = stmlib::Random::GetFloat();
        // Golden-ratio places in the spread.
        float golden = (n * kSawsPerNote + s + 1) * 0.618034f;
        saw.place = 2.0f * (golden - static_cast<int>(golden)) - 1.0f;
        saw.drift = saw.drift_target = 0.0f;
        saw.countdown = (n * kSawsPerNote + s) * 97;
        saw.next_sample = 0.0f;
      }
    }
    fade_ = 1.0f - expf(-1.0f / (kFadeSeconds * sample_rate));
    lp_coefficient_ = 1.0f - expf(-2.0f * 3.14159265f * 5450.0f / sample_rate);
    lp_state_ = 0.0f;
    chord_ = 0;
    open_ = false;
    sub_ = 0.0f;
  }

  // out: the chord on a root (its frequency over the sample rate), at about
  // one saw's level (-1 to 1 peaks). value: the chord and its voicing.
  void Render(float root_increment, float value, float* out, size_t size) {
    const float position = value * kChords;
    const float margin = kHysteresis * kChords;
    if (position < chord_ - margin || position > chord_ + 1 + margin) {
      chord_ = std::max(0, std::min(kChords - 1, static_cast<int>(position)));
    }
    const float within = std::max(0.0f, std::min(1.0f, position - chord_));
    open_ = open_ ? within > kOpenFrom - margin : within > kOpenFrom + margin;
    sub_ = std::max(0.0f, std::min(1.0f, (within - kSubFrom) / (1.0f - kSubFrom)));
    const Chord& chord = GetChord(chord_);
    const float* upper = open_ ? chord.open : chord.close;
    float target_ratio[kSlots] = { 1.0f, upper[0], upper[1], 0.5f };
    float target_level[kSlots] = { 1.0f, upper[0] > 0.0f ? 1.0f : 0.0f,
                                   upper[1] > 0.0f ? 1.0f : 0.0f, sub_ };

    // A slot whose pitch changes fades out first, then takes the new pitch.
    float fade_to[kSlots];
    float power = 0.0f;
    for (int n = 0; n < kSlots; ++n) {
      if (target_level[n] > 0.0f && target_ratio[n] != ratio_[n]) {
        if (level_[n] < kSwitchLevel) {
          ratio_[n] = target_ratio[n];
          fade_to[n] = target_level[n];
        } else {
          fade_to[n] = 0.0f;
        }
      } else {
        fade_to[n] = target_level[n];
      }
      power += target_level[n] * target_level[n] * Saws(n);
    }
    const float normalization = 1.0f / sqrtf(std::max(1.0f, power));

    // Each slot's level moves once a block, reached linearly over it; a slot
    // silent at both ends is skipped (its phases stand still). Four saws at
    // a time, in registers (as Swarm's), summed into out.
    std::fill(&out[0], &out[size], 0.0f);
    const float block_fade = std::min(1.0f, fade_ * size);
    for (int n = 0; n < kSlots; ++n) {
      const float start = level_[n];
      const float end = start + block_fade * (fade_to[n] - start);
      level_[n] = end;
      if (start < kSilent && end < kSilent && fade_to[n] == 0.0f) continue;
      const float level_step = (end - start) / size;
      for (int group = 0; group < Saws(n); group += 4) {
        float phase[4], next_sample[4], increment[4];
        for (int j = 0; j < 4; ++j) {
          Saw& saw = saws_[n][group + j];
          // A new drift target now and then; the drift glides to it, over
          // about 60 ms at 20-sample blocks at 32 kHz.
          saw.countdown -= static_cast<int32_t>(size);
          if (saw.countdown <= 0) {
            saw.drift_target = kDrift * (2.0f * stmlib::Random::GetFloat() - 1.0f);
            saw.countdown = static_cast<int32_t>(
                (0.1f + 0.3f * stmlib::Random::GetFloat()) * sample_rate_);
          }
          saw.drift += 0.0005f * size * (saw.drift_target - saw.drift);
          float cents = kSpread * saw.place + saw.drift;
          increment[j] = std::min(0.45f,
              root_increment * ratio_[n] * stmlib::SemitonesToRatio(0.01f * cents));
          phase[j] = saw.phase;
          next_sample[j] = saw.next_sample;
        }
        float level = start;
        for (size_t i = 0; i < size; ++i) {
          level += level_step;
          float sum = 0.0f;
          for (int j = 0; j < 4; ++j) {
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
            sum += this_sample * 2.0f - 1.0f;
          }
          out[i] += sum * level;
        }
        for (int j = 0; j < 4; ++j) {
          saws_[n][group + j].phase = phase[j];
          saws_[n][group + j].next_sample = next_sample[j];
        }
      }
    }
    // Oscillator's low-pass, once on the sum (it is linear).
    float lp = lp_state_;
    for (size_t i = 0; i < size; ++i) {
      lp += lp_coefficient_ * (out[i] * normalization - lp);
      out[i] = lp;
    }
    lp_state_ = lp;
  }

  // For the page: the chord, whether open, and the sub-octave's level.
  int chord() const { return chord_; }
  bool open() const { return open_; }
  float sub() const { return sub_; }

 private:
  static constexpr float kSpread = 12.0f;  // Cents either side.
  static constexpr float kDrift = 6.0f;    // Cents.
  static constexpr float kFadeSeconds = 0.015f;
  static constexpr float kSilent = 1e-3f;  // A slot fading to this is skipped.
  // A slot changing pitch takes the new one once faded to this: after about
  // 70 ms.
  static constexpr float kSwitchLevel = 0.01f;
  static constexpr float kOpenFrom = 0.35f;  // Of a chord's step.
  static constexpr float kHysteresis = 0.005f;  // Of the value.
  static constexpr float kSubFrom = 0.6f;

  struct Saw {
    float phase;
    float place;  // -1 to 1 in the spread.
    float drift, drift_target;
    int32_t countdown;
    float next_sample;
  };

  static int Saws(int slot) { return slot == kSlots - 1 ? kSubSaws : kSawsPerNote; }

  float sample_rate_;
  Saw saws_[kSlots][kSawsPerNote];
  float level_[kSlots];
  float ratio_[kSlots];  // The slot's pitch, kept while it fades out.
  float fade_;
  float lp_coefficient_;
  float lp_state_;
  int chord_;
  bool open_;
  float sub_;
};

}  // namespace warps

#endif  // WARPS_DSP_CHORDS_H_
