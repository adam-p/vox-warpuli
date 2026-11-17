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
// The FM carrier's voice: two operators, a sine carrier phase-modulated by a
// sine at a fixed ratio of its frequency (FmShape::ratio), so that its
// partials keep their place on the note as the note moves; the modulator fed
// back on itself (FmShape::feedback, in radians), which bends it from a sine
// towards a saw, as a DX7 operator's feedback does. Phase modulation by
// FmShape::index radians. Peaks at kFmVoiceLevel, a sine's RMS brought to the
// saw's (0.57).

#ifndef WARPS_DSP_FM_VOICE_H_
#define WARPS_DSP_FM_VOICE_H_

#include <algorithm>

#include "stmlib/stmlib.h"

namespace warps {

const float kFmVoiceLevel = 0.816f;

// The ratios of the modulator's frequency to the carrier's, chosen with
// Parameters::fm_ratio: on the note's harmonics (x1, x2, x3, x4, x5) or the
// octave below's (x0.5, x1.5, x3.5), or inharmonic but the same at every note
// (x0.71, x1.41, x2.76).
const int kNumFmRatios = 11;
const float kFmRatios[kNumFmRatios] = {
  0.5f, 0.70710678f, 1.0f, 1.41421356f, 1.5f, 2.0f, 2.76f, 3.0f, 3.5f, 4.0f, 5.0f };

struct FmShape {
  float ratio;
  float index;     // Radians.
  float feedback;  // Radians.
};

// sin(2 pi x) for any x, by an odd polynomial on the quarter wave (error
// under 2e-4 of full scale).
inline float SineOfCycles(float x) {
  x -= static_cast<float>(static_cast<int32_t>(x));
  if (x < 0.0f) x += 1.0f;
  // To -0.25..0.25 of a cycle, where the sine is odd and monotonic.
  if (x > 0.75f) {
    x -= 1.0f;
  } else if (x > 0.25f) {
    x = 0.5f - x;
  }
  const float t = 2.0f * x * 3.14159265f;
  const float t2 = t * t;
  return t * (1.0f + t2 * (-0.16666667f + t2 * (0.0083333310f + t2 * -0.00019840874f)));
}

class FmVoice {
 public:
  void Init() {
    carrier_phase_ = modulator_phase_ = previous_ = 0.0f;
  }

  // Adds the voice at `increment` (cycles a sample) into out, its level
  // ramped from start to end over the block.
  void Render(float increment, const FmShape& shape, float start, float end,
              float* out, size_t size) {
    const float modulator_increment = std::min(0.49f, increment * shape.ratio);
    const float feedback = shape.feedback * (1.0f / (2.0f * 3.14159265f));
    const float index = shape.index * (1.0f / (2.0f * 3.14159265f));
    const float level_step = (end - start) / size;
    float level = start * kFmVoiceLevel;
    const float level_increment = level_step * kFmVoiceLevel;
    float carrier_phase = carrier_phase_;
    float modulator_phase = modulator_phase_;
    float previous = previous_;
    for (size_t i = 0; i < size; ++i) {
      level += level_increment;
      carrier_phase += increment;
      if (carrier_phase >= 1.0f) carrier_phase -= 1.0f;
      modulator_phase += modulator_increment;
      if (modulator_phase >= 1.0f) modulator_phase -= 1.0f;
      const float m = SineOfCycles(modulator_phase + feedback * previous);
      previous = m;
      out[i] += level * SineOfCycles(carrier_phase + index * m);
    }
    carrier_phase_ = carrier_phase;
    modulator_phase_ = modulator_phase;
    previous_ = previous;
  }

 private:
  float carrier_phase_;
  float modulator_phase_;
  float previous_;  // The modulator's last output, for its feedback.
};

}  // namespace warps

#endif  // WARPS_DSP_FM_VOICE_H_
