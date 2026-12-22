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
// Chords: a chord on a root, in just intonation, each note voiced as one of
// ChordVoice:
// - CHORD_VOICE_SAW: one saw (polyBLEP);
// - CHORD_VOICE_SWARM: a small swarm of saws spread +-kSpread cents and each
//   drifting at random by up to kDrift cents, towards a new target every 0.1
//   to 0.4 s;
// - CHORD_VOICE_NOISE: uniform noise through a feedback comb filter at the
//   note's period (kCombFeedback), pitched;
// - CHORD_VOICE_FM: the FM carrier's voice (FmVoice, set_fm_shape()).
//
// A value from 0 to 1 picks one of kSteps, step n centred at
// n / (kSteps - 1), the first and last at the ends, so that evenly spaced
// voltages sit in the middle of each. The first kSingleChords chords have a
// step each, close; the others two, close then open: the lower of the two
// upper notes an octave up, the rest held. Over each step the sub-octave
// rises from none to its full level. The sixth and the sevenths leave out the
// fifth. The step changes only once the value is kHysteresis past a boundary,
// so that a noisy pot or CV does not flicker between them. The notes are
// slots: the root, two upper notes (kSawsPerNote saws each in a swarm) and
// the sub-octave (kSubSaws).
// Levels move with a time constant of kFadeSeconds; a slot whose pitch
// changes fades out to kSwitchLevel, takes its new pitch, and fades back in.
// The sum is held at one saw's level (the notes are mostly uncorrelated);
// the saws are then low-passed as Oscillator's saw is (not the combs or the
// FM voices).

#ifndef WARPS_DSP_CHORDS_H_
#define WARPS_DSP_CHORDS_H_

#include <algorithm>
#include <cmath>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/units.h"
#include "stmlib/utils/random.h"

#include "warps/dsp/fm_voice.h"
#include "warps/dsp/lanes.h"

namespace warps {

enum ChordVoice {
  CHORD_VOICE_SAW,
  CHORD_VOICE_SWARM,
  CHORD_VOICE_NOISE,
  CHORD_VOICE_FM
};

class Chords {
 public:
  static const int kSlots = 4;  // The root, two upper notes, the sub-octave.
  static const int kSawsPerNote = 8;
  static const int kSubSaws = 4;
  static const int kChords = 12;
  // Unison (which has no open voicing), and the fifth and the fifth and
  // octave (whose open voicings put a note too high).
  static const int kSingleChords = 3;
  static const int kSteps = kSingleChords + 2 * (kChords - kSingleChords);
  // CHORD_VOICE_NOISE's comb filter delay lines: periods up to this many
  // samples (31 Hz); longer ones are taken an octave up.
  static const int kCombSize = 1024;

  // The upper notes' ratios to the root, close; 0: silent.
  struct Chord {
    const char* name;
    float upper[2];
  };

  static const Chord& GetChord(int index) {
    static const Chord chords[kChords] = {
      { "unison", { 0.0f, 0.0f } },
      { "fifth", { 1.5f, 0.0f } },
      { "fifth and octave", { 1.5f, 2.0f } },
      { "sus2", { 9.0f / 8.0f, 1.5f } },
      { "sus4", { 4.0f / 3.0f, 1.5f } },
      { "major", { 1.25f, 1.5f } },
      { "major 6", { 1.25f, 5.0f / 3.0f } },
      { "major 7", { 1.25f, 15.0f / 8.0f } },
      { "dominant 7", { 1.25f, 7.0f / 4.0f } },
      { "minor", { 1.2f, 1.5f } },
      { "minor 7", { 1.2f, 9.0f / 5.0f } },
      { "diminished", { 1.2f, 7.0f / 5.0f } },
    };
    return chords[index];
  }

  static int StepChord(int step) {
    return step < kSingleChords ? step : kSingleChords + (step - kSingleChords) / 2;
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
      std::fill(&comb_[n][0], &comb_[n][kCombSize], 0.0f);
      comb_live_[n] = false;
      fm_[n].Init();
    }
    fm_shape_.ratio = 1.0f;
    fm_shape_.index = fm_shape_.feedback = 0.0f;
    comb_write_ = 0;
    noise_state_ = 1;
    fade_ = 1.0f - expf(-1.0f / (kFadeSeconds * sample_rate));
    lp_coefficient_ = 1.0f - expf(-2.0f * 3.14159265f * 5450.0f / sample_rate);
    lp_state_ = 0.0f;
    step_ = 0;
    sub_ = 0.0f;
  }

  // out: the chord on a root (its frequency over the sample rate), at about
  // one saw's level (-1 to 1 peaks). value: the step, and the place
  // in it.
  void Render(float root_increment, float value, ChordVoice voice, float* out,
              size_t size) {
    const float position = value * (kSteps - 1) + 0.5f;
    const float margin = kHysteresis * (kSteps - 1);
    if (position < step_ - margin || position > step_ + 1 + margin) {
      step_ = std::max(0, std::min(kSteps - 1, static_cast<int>(position)));
    }
    // The first and last steps are half as wide.
    const float low = step_ == 0 ? 0.5f : step_;
    const float high = step_ == kSteps - 1 ? kSteps - 0.5f : step_ + 1;
    sub_ = std::max(0.0f, std::min(1.0f, (position - low) / (high - low)));
    const float* upper = GetChord(chord()).upper;
    float target_ratio[kSlots] = {
        1.0f, open() ? 2.0f * upper[0] : upper[0], upper[1], 0.5f };
    float target_level[kSlots] = { 1.0f, upper[0] > 0.0f ? 1.0f : 0.0f,
                                   upper[1] > 0.0f ? 1.0f : 0.0f, sub_ };

    // A slot whose pitch changes fades out first, then takes the new pitch
    // (a comb starting empty, so that it does not ring at the old one).
    float fade_to[kSlots];
    float power = 0.0f;
    for (int n = 0; n < kSlots; ++n) {
      if (target_level[n] > 0.0f && target_ratio[n] != ratio_[n]) {
        if (level_[n] < kSwitchLevel) {
          ratio_[n] = target_ratio[n];
          fade_to[n] = target_level[n];
          std::fill(&comb_[n][0], &comb_[n][kCombSize], 0.0f);
        } else {
          fade_to[n] = 0.0f;
        }
      } else {
        fade_to[n] = target_level[n];
      }
      float voices = voice == CHORD_VOICE_SWARM ? Saws(n) : 1.0f;
      power += target_level[n] * target_level[n] * voices;
    }
    const float normalization = 1.0f / sqrtf(std::max(1.0f, power));

    // Each slot's level moves once a block, reached linearly over it; a slot
    // silent at both ends is skipped (its phases stand still).
    std::fill(&out[0], &out[size], 0.0f);
    const float block_fade = std::min(1.0f, fade_ * size);
    float start[kSlots], end[kSlots];
    bool sounding[kSlots];
    for (int n = 0; n < kSlots; ++n) {
      start[n] = level_[n];
      end[n] = start[n] + block_fade * (fade_to[n] - start[n]);
      level_[n] = end[n];
      sounding[n] = !(start[n] < kSilent && end[n] < kSilent && fade_to[n] == 0.0f);
    }
    if (voice == CHORD_VOICE_NOISE) {
      RenderCombs(root_increment, start, end, sounding, out, size);
      for (size_t i = 0; i < size; ++i) out[i] *= normalization;
      return;
    }
    if (voice == CHORD_VOICE_FM) {
      for (int n = 0; n < kSlots; ++n) {
        if (sounding[n]) {
          fm_[n].Render(std::min(0.45f, root_increment * ratio_[n]), fm_shape_,
                        start[n], end[n], out, size);
        }
      }
      for (size_t i = 0; i < size; ++i) out[i] *= normalization;
      return;
    }
    std::fill(&comb_live_[0], &comb_live_[kSlots], false);
    for (int n = 0; n < kSlots; ++n) {
      if (!sounding[n]) continue;
      if (voice == CHORD_VOICE_SWARM) {
        RenderSwarm(n, root_increment, start[n], end[n], out, size);
      } else {
        RenderSaw(n, root_increment, start[n], end[n], out, size);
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

  // CHORD_VOICE_FM's shape, for the next Render().
  void set_fm_shape(const FmShape& shape) { fm_shape_ = shape; }

  // The step, its chord and whether that is open, and the sub-octave's level.
  int step() const { return step_; }
  int chord() const { return StepChord(step_); }
  bool open() const {
    return step_ >= kSingleChords && (step_ - kSingleChords) % 2 == 1;
  }
  float sub() const { return sub_; }

 private:
  static constexpr float kSpread = 12.0f;  // Cents either side.
  static constexpr float kDrift = 6.0f;    // Cents.
  static constexpr float kFadeSeconds = 0.015f;
  static constexpr float kSilent = 1e-3f;  // A slot fading to this is skipped.
  // A slot changing pitch takes the new one once faded to this: after about
  // 70 ms.
  static constexpr float kSwitchLevel = 0.01f;
  static constexpr float kHysteresis = 0.005f;  // Of the value.
  static constexpr float kCombFeedback = 0.95f;
  static constexpr float kCombGain = 1.8f;

  struct Saw {
    float phase;
    float place;  // -1 to 1 in the spread.
    float drift, drift_target;
    int32_t countdown;
    float next_sample;
  };

  static int Saws(int slot) { return slot == kSlots - 1 ? kSubSaws : kSawsPerNote; }

  // Slot n's swarm, its level from start to end over the block, summed into
  // out: four saws at a time, in registers (as Swarm's).
  void RenderSwarm(int n, float root_increment, float start, float end,
                   float* out, size_t size) {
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
#if WARPS_LANES
      for (size_t from = 0; from < size; from += lanes::kMaxSawsSize) {
        const size_t count = std::min(size - from, lanes::kMaxSawsSize);
        alignas(8) float saws[4 * lanes::kMaxSawsSize];
        lanes::RenderSaws(phase, next_sample, increment, saws, count);
        size_t i = 0;
        for (; i + 4 <= count; i += 4) {
          using namespace lanes;
          F4 saw[4];
          LoadAcross(saws + 4 * i, saw);
          alignas(8) float levels[4];
          for (int k = 0; k < 4; ++k) levels[k] = level += level_step;
          const F4 sum = Add(Add(Add(saw[0], saw[1]), saw[2]), saw[3]);
          Store(out + from + i, MulAdd(Load(out + from + i), sum, Load(levels)));
        }
        for (; i < count; ++i) {
          level += level_step;
          float sum = 0.0f;
          for (int j = 0; j < 4; ++j) sum += saws[4 * i + j];
          out[from + i] += sum * level;
        }
      }
#else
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
#endif
      for (int j = 0; j < 4; ++j) {
        saws_[n][group + j].phase = phase[j];
        saws_[n][group + j].next_sample = next_sample[j];
      }
    }
  }

  // Slot n's first saw alone, at the note itself, summed into out.
  void RenderSaw(int n, float root_increment, float start, float end,
                 float* out, size_t size) {
    const float level_step = (end - start) / size;
    const float increment = std::min(0.45f, root_increment * ratio_[n]);
    Saw& saw = saws_[n][0];
    float phase = saw.phase;
    float next_sample = saw.next_sample;
    float level = start;
    for (size_t i = 0; i < size; ++i) {
      level += level_step;
      float this_sample = next_sample;
      next_sample = 0.0f;
      phase += increment;
      if (phase >= 1.0f) {
        phase -= 1.0f;
        float t = phase / increment;
        this_sample -= 0.5f * t * t;
        next_sample += 0.5f * (1.0f - t) * (1.0f - t);
      }
      next_sample += phase;
      out[i] += (this_sample * 2.0f - 1.0f) * level;
    }
    saw.phase = phase;
    saw.next_sample = next_sample;
  }

  // The sounding slots' combs, fed the same noise, each at a saw's level
  // (a comb's power gain for white noise is 1 / (1 - feedback^2), less what
  // the delay's interpolation takes: kCombGain), summed into out. A comb
  // starts empty whenever its slot starts sounding.
  void RenderCombs(float root_increment, const float* start, const float* end,
                   const bool* sounding, float* out, size_t size) {
    const float normalization = kCombGain * sqrtf(1.0f - kCombFeedback * kCombFeedback);
    int32_t delay[kSlots];
    float fractional[kSlots], level[kSlots], level_step[kSlots];
    for (int n = 0; n < kSlots; ++n) {
      if (sounding[n] && !comb_live_[n]) {
        std::fill(&comb_[n][0], &comb_[n][kCombSize], 0.0f);
      }
      comb_live_[n] = sounding[n];
      float period = 1.0f / (root_increment * ratio_[n]);
      while (period > kCombSize - 2) {
        period *= 0.5f;
      }
      period = std::max(period, 2.0f);
      delay[n] = static_cast<int32_t>(period);
      fractional[n] = period - delay[n];
      level[n] = start[n] * normalization;
      level_step[n] = (end[n] - start[n]) * normalization / size;
    }
    int32_t write = comb_write_;
    uint32_t noise_state = noise_state_;
    for (size_t i = 0; i < size; ++i) {
      noise_state = noise_state * 1664525u + 1013904223u;
      float noise = (static_cast<float>(noise_state >> 8) / 16777216.0f - 0.5f) * 2.0f;
      float sum = 0.0f;
      for (int n = 0; n < kSlots; ++n) {
        if (!sounding[n]) continue;
        float* comb = comb_[n];
        int32_t read = write - delay[n];
        float a = comb[read & (kCombSize - 1)];
        float b = comb[(read - 1) & (kCombSize - 1)];
        float y = noise + kCombFeedback * (a + (b - a) * fractional[n]);
        comb[write] = y;
        level[n] += level_step[n];
        sum += y * level[n];
      }
      out[i] = sum;
      write = (write + 1) & (kCombSize - 1);
    }
    comb_write_ = write;
    noise_state_ = noise_state;
  }

  float sample_rate_;
  Saw saws_[kSlots][kSawsPerNote];
  float level_[kSlots];
  float ratio_[kSlots];  // The slot's pitch, kept while it fades out.
  float comb_[kSlots][kCombSize];
  bool comb_live_[kSlots];  // The slot's comb was sounding last block.
  FmVoice fm_[kSlots];
  FmShape fm_shape_;
  int32_t comb_write_;
  uint32_t noise_state_;
  float fade_;
  float lp_coefficient_;
  float lp_state_;
  int step_;
  float sub_;
};

}  // namespace warps

#endif  // WARPS_DSP_CHORDS_H_
