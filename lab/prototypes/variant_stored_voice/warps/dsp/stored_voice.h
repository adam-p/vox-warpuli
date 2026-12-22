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
// Prototype: a sentence stored in flash (stored_voice_data.h), played as if it
// came in at input 2, at 32 kHz.
//
// What it plays:
// - With no trigger in the last kTriggeredSeconds and nothing selected, the
//   sentence, over and over, kPauseSeconds apart.
// - At each trigger, a syllable: the one selected, or else the next. Stretched,
//   it lasts as long as the time between the last two triggers: its loudest
//   voiced frame is held, or, if there is less time than the syllable took, all
//   of it plays faster. As spoken, it plays once and stops.
// - With no triggers, a newly selected syllable plays up to its loudest voiced
//   frame, which is held until another is selected.
// Only the LPC frames can be held or change speed: audio plays as spoken.

#ifndef WARPS_DSP_STORED_VOICE_H_
#define WARPS_DSP_STORED_VOICE_H_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "warps/dsp/stored_voice_data.h"

namespace warps {

class StoredVoice {
 public:
  enum Format { FORMAT_LPC, FORMAT_ADPCM, FORMAT_PCM };
  enum State { STATE_SENTENCE, STATE_SYLLABLE, STATE_HOLDING, STATE_RESTING };

  StoredVoice() { }
  ~StoredVoice() { }

  void Init() {
    for (int j = 0; j < kHalfTaps; ++j) {
      // A half-band low-pass's odd taps, under a Hann window.
      const float t = j + 0.5f;
      const float w = 0.5f + 0.5f * cosf(float(M_PI) * t / kHalfTaps);
      taps_[j] = (j & 1 ? -1.0f : 1.0f) * w / (float(M_PI) * t);
    }
    float sum = 0.0f;
    for (int j = 0; j < kHalfTaps; ++j) sum += 2.0f * taps_[j];
    for (int j = 0; j < kHalfTaps; ++j) taps_[j] /= sum;
    std::fill(history_, history_ + 2 * kHalfTaps, 0.0f);
    std::fill(k_, k_ + kStoredVoiceOrder, 0.0f);
    std::fill(lattice_, lattice_ + kStoredVoiceOrder + 1, 0.0f);
    gain_ = voicing_ = level_ = de_emphasis_ = next_pulse_ = 0.0f;
    pitch_ = 100.0f;
    phase_ = 0.0f;
    noise_ = 1;
    frame_ = -1;
    update_ = 0;
    selected_ = -1;
    since_trigger_ = kTriggeredSeconds * kRate;
    next_ = 0;
    format_ = FORMAT_LPC;
    StartSentence(0);
  }

  // From the sentence's start.
  void Restart() {
    next_ = 0;
    since_trigger_ = kTriggeredSeconds * kRate;
    StartSentence(0);
  }

  // selection: from 0 to 1 over the syllables, or negative for none. size is
  // even.
  void Render(Format format, bool stretch, bool trigger, float selection, float* out, size_t size) {
    if (format != format_) {
      format_ = format;
      // Audio can only start at a syllable.
      if (state_ == STATE_SENTENCE) StartSentence(std::max(syllable_, 0));
      else state_ = STATE_RESTING;
    }
    Plan(stretch && format == FORMAT_LPC, trigger, selection);
    for (size_t i = 0; i < size; i += 2) {
      Next(out + i);
    }
  }

  State state() const { return state_; }
  // The syllable playing, or -1.
  int syllable() const { return state_ == STATE_RESTING || pause_ > 0.0f ? -1 : syllable_; }

 private:
  static constexpr float kRate = 16000.0f;
  static constexpr float kTriggeredSeconds = 4.0f;
  static constexpr float kPauseSeconds = 1.0f;
  static constexpr float kLongestSeconds = 2.0f;  // Between triggers, to stretch to.
  static constexpr float kFastest = 2.5f;
  static constexpr float kSelectionMargin = 0.15f;  // Of a syllable.
  static const int kUpdate = 8;  // Samples between the parameters' steps (0.5 ms).
  static constexpr float kSmoothing = 0.2f;  // Of the way there a step.
  static constexpr float kFade = 1.0f / (0.003f * kRate);
  static const int kHalfTaps = 12;
  // Against the recording's bands over 7 kHz, through the vocoder and channel
  // vocoder zones: 20 and 6 dB off at 0, 4 and 2 at 0.7, 4 and 3 at 1.
  static constexpr float kMirror = 0.7f;
  // The place is a whole number: adding a frame's fraction a sample at a time
  // in floats loses about 1% of the time by the sentence's end.
  static const int32_t kPlaceSample = 256;
  static const int32_t kPlaceFrame = kPlaceSample * kStoredVoiceHop;

  void StartSentence(int syllable) {
    state_ = STATE_SENTENCE;
    pause_ = 0.0f;
    speed_ = 1.0f;
    hold_ = 0.0f;
    syllable_ = syllable;
    Seek(syllable);
  }

  // Frames to hold: negative for as long as it is selected.
  void StartSyllable(int syllable, float speed, float hold) {
    state_ = STATE_SYLLABLE;
    pause_ = 0.0f;
    speed_ = speed;
    hold_ = hold;
    syllable_ = syllable;
    Seek(syllable);
  }

  void Seek(int syllable) {
    const StoredSyllable& s = kStoredSyllables[syllable];
    place_ = s.start * kPlaceFrame;
    sample_ = s.start * kStoredVoiceHop;
    predicted_ = s.adpcm_predicted;
    index_ = s.adpcm_index;
    if (format_ != FORMAT_LPC) level_ = 0.0f;
  }

  void Plan(bool stretch, bool trigger, float selection) {
    int selected = -1;
    if (selection >= 0.0f) {
      const float x = selection * kStoredVoiceSyllables;
      selected = selected_;
      if (selected < 0 || x < selected - kSelectionMargin || x > selected + 1 + kSelectionMargin) {
        selected = std::max(0, std::min(kStoredVoiceSyllables - 1, static_cast<int>(x)));
      }
    }
    const bool changed = selected != selected_;
    selected_ = selected;
    const bool triggered = since_trigger_ < kTriggeredSeconds * kRate;
    if (trigger) {
      const float interval = since_trigger_;
      since_trigger_ = 0.0f;
      const int syllable = selected >= 0 ? selected : next_;
      next_ = (syllable + 1) % kStoredVoiceSyllables;
      const StoredSyllable& s = kStoredSyllables[syllable];
      float speed = 1.0f, hold = 0.0f;
      if (stretch && interval < kLongestSeconds * kRate) {
        const float length = s.end - s.start;
        const float room = interval / kStoredVoiceHop;
        speed = std::max(1.0f, std::min(kFastest, length / room));
        hold = std::max(0.0f, room - length);
      }
      StartSyllable(syllable, speed, hold);
    } else if (!triggered) {
      if (selected >= 0) {
        if (changed) {
          StartSyllable(selected, 1.0f, format_ == FORMAT_LPC ? -1.0f : 0.0f);
          next_ = (selected + 1) % kStoredVoiceSyllables;
        }
      } else if (state_ != STATE_SENTENCE) {
        StartSentence(next_);
      }
    }
  }

  // The next sample at 16 kHz, to two at 32 kHz.
  void Next(float* out) {
    if (since_trigger_ < kTriggeredSeconds * kRate) since_trigger_ += 1.0f;
    bool sounding = state_ != STATE_RESTING;
    if (state_ == STATE_SENTENCE && pause_ > 0.0f) {
      pause_ -= 1.0f;
      sounding = false;
      if (pause_ <= 0.0f) StartSentence(0);
    }
    level_ += std::max(-kFade, std::min(kFade, (sounding ? 1.0f : 0.0f) - level_));
    if (format_ == FORMAT_PCM) {
      for (int i = 0; i < 2; ++i) {
        const int n = 2 * sample_ + i;
        out[i] = sounding && n < kStoredVoiceSamples32
            ? kStoredPcm[n] * (level_ * kStoredVoiceLevel / 32768.0f) : 0.0f;
      }
      if (sounding) Advance();
      return;
    }
    const float x = level_ * kStoredVoiceLevel * (format_ == FORMAT_LPC ? Synthesize() : Decode(sounding));
    if (sounding) Advance();
    // Up to 32 kHz: the samples, and between them the half-band filter.
    std::copy(history_ + 1, history_ + 2 * kHalfTaps, history_);
    history_[2 * kHalfTaps - 1] = x;
    float between = 0.0f;
    for (int j = 0; j < kHalfTaps; ++j) {
      between += taps_[j] * (history_[kHalfTaps - 1 - j] + history_[kHalfTaps + j]);
    }
    // Consonants' noise mirrored above 8 kHz, where the frames hold nothing:
    // every other sample's sign turned, at mirror's level, added.
    const float mirror = format_ == FORMAT_LPC ? kMirror * (1.0f - voicing_) : 0.0f;
    out[0] = history_[kHalfTaps - 1] * (1.0f + mirror);
    out[1] = between * (1.0f - mirror);
  }

  void Advance() {
    ++sample_;
    if (state_ == STATE_HOLDING) {
      if (hold_ < 0.0f) return;
      hold_ -= 1.0f / kStoredVoiceHop;
      if (hold_ > 0.0f) return;
      hold_ = 0.0f;
      state_ = STATE_SYLLABLE;
    }
    place_ += static_cast<int32_t>(speed_ * kPlaceSample + 0.5f);
    if (state_ == STATE_SYLLABLE) {
      const StoredSyllable& s = kStoredSyllables[syllable_];
      if (hold_ != 0.0f && place_ >= s.vowel * kPlaceFrame) {
        place_ = s.vowel * kPlaceFrame;
        state_ = STATE_HOLDING;
      } else if (place_ >= s.end * kPlaceFrame) {
        state_ = STATE_RESTING;
      }
      return;
    }
    while (syllable_ + 1 < kStoredVoiceSyllables && place_ >= kStoredSyllables[syllable_ + 1].start * kPlaceFrame) {
      ++syllable_;
    }
    next_ = (syllable_ + 1) % kStoredVoiceSyllables;
    if (place_ >= (kStoredVoiceFrames - 1) * kPlaceFrame) pause_ = kPauseSeconds * kRate;
  }

  // The LPC frame at place_: a buzz at the stored pitch, and noise, in the
  // proportion of its voicing, through its all-pole filter.
  float Synthesize() {
    if (--update_ < 0) {
      update_ = kUpdate - 1;
      const int frame = std::min<int>(place_ / kPlaceFrame, kStoredVoiceFrames - 2);
      if (frame != frame_) {
        frame_ = frame;
        DecodeFrame(kStoredFrames[frame], &a_);
        DecodeFrame(kStoredFrames[frame + 1], &b_);
      }
      const float t = std::min(static_cast<float>(place_ - frame * kPlaceFrame) / kPlaceFrame, 1.0f);
      for (int i = 0; i < kStoredVoiceOrder; ++i) {
        k_[i] += kSmoothing * (a_.k[i] + t * (b_.k[i] - a_.k[i]) - k_[i]);
      }
      gain_ += kSmoothing * (a_.gain + t * (b_.gain - a_.gain) - gain_);
      voicing_ += kSmoothing * (a_.voicing + t * (b_.voicing - a_.voicing) - voicing_);
      pitch_ += kSmoothing * (a_.pitch + t * (b_.pitch - a_.pitch) - pitch_);
      buzz_gain_ = sqrtf(voicing_);
      noise_gain_ = sqrtf(3.0f * (1.0f - voicing_));  // Uniform, to a power of 1.
    }
    float buzz = next_pulse_;
    next_pulse_ = 0.0f;
    const float increment = pitch_ / kRate;
    phase_ += increment;
    if (phase_ >= 1.0f) {
      phase_ -= 1.0f;
      // Between this sample and the next, by when it fell due.
      const float late = phase_ / increment;
      const float pulse = sqrtf(1.0f / increment);
      buzz += pulse * late;
      next_pulse_ = pulse * (1.0f - late);
    }
    noise_ = noise_ * 1664525u + 1013904223u;
    const float noise = static_cast<int32_t>(noise_) * (1.0f / 2147483648.0f);
    float e = gain_ * (buzz * buzz_gain_ + noise * noise_gain_);
    for (int m = kStoredVoiceOrder; m > 0; --m) {
      e -= k_[m - 1] * lattice_[m - 1];
      lattice_[m] = lattice_[m - 1] + k_[m - 1] * e;
    }
    lattice_[0] = e;
    de_emphasis_ = e + 0.9f * de_emphasis_;
    return de_emphasis_;
  }

  // The next sample of the IMA ADPCM audio.
  float Decode(bool sounding) {
    if (!sounding || sample_ >= kStoredVoiceSamples) return 0.0f;
    static const int16_t steps[89] = {
      7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
      97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
      724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
      4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
      18500, 20350, 22385, 24623, 27086, 29794, 32767 };
    static const int8_t indices[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
    const uint8_t code = (kStoredAdpcm[sample_ >> 1] >> (sample_ & 1 ? 4 : 0)) & 15;
    const int32_t step = steps[index_];
    int32_t delta = step >> 3;
    if (code & 4) delta += step;
    if (code & 2) delta += step >> 1;
    if (code & 1) delta += step >> 2;
    predicted_ = std::max<int32_t>(-32768, std::min<int32_t>(32767, predicted_ + (code & 8 ? -delta : delta)));
    index_ = std::max(0, std::min(88, index_ + indices[code & 7]));
    return predicted_ / 32768.0f;
  }

  struct Frame {
    float gain, pitch, voicing;
    float k[kStoredVoiceOrder];
  };
  static void DecodeFrame(const uint8_t* bytes, Frame* frame) {
    frame->gain = bytes[0] ? powf(10.0f, 0.375f * (bytes[0] - 255) / 20.0f) : 0.0f;
    frame->pitch = 50.0f * exp2f(bytes[1] / 96.0f);
    frame->voicing = bytes[2] / 255.0f;
    for (int i = 0; i < kStoredVoiceOrder; ++i) {
      frame->k[i] = sinf(static_cast<int8_t>(bytes[3 + i]) * (float(M_PI) / 254.0f));
    }
  }

  Format format_;
  State state_;
  int syllable_;         // Playing, or last played.
  int selected_;         // Or -1.
  int next_;             // The next trigger's, with none selected.
  float since_trigger_;  // Samples at 16 kHz.
  float pause_;          // Likewise, left before the sentence starts again.
  int32_t place_;        // kPlaceFrame a frame.
  float speed_;
  float hold_;           // Frames left to hold.
  int sample_;           // The audio's place, at 16 kHz.
  int32_t predicted_;
  int index_;

  int frame_;  // a_'s.
  Frame a_, b_;
  int update_;
  float k_[kStoredVoiceOrder];
  float gain_, voicing_, pitch_, buzz_gain_, noise_gain_;
  float phase_, next_pulse_;
  uint32_t noise_;
  float lattice_[kStoredVoiceOrder + 1];
  float de_emphasis_;
  float level_;  // 0 to 1, fading in and out.
  float taps_[kHalfTaps];
  float history_[2 * kHalfTaps];
};

}  // namespace warps

#endif  // WARPS_DSP_STORED_VOICE_H_
