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
// Oscillator.

#ifndef WARPS_DSP_OSCILLATOR_H_
#define WARPS_DSP_OSCILLATOR_H_

#include "stmlib/stmlib.h"
#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/filter.h"
#include "stmlib/dsp/units.h"

#include "warps/dsp/parameters.h"

namespace warps {

enum OscillatorShape {
  OSCILLATOR_SHAPE_SAW,
  OSCILLATOR_SHAPE_NOISE
};

class Oscillator {
 public:
  Oscillator() { }
  ~Oscillator() { }
  
  void Init(float sample_rate); 
  
  // Returns the gain that brings out to the saw's RMS level (0.57).
  float Render(
      OscillatorShape shape,
      float note,
      float* modulation,
      float* out,
      size_t size) {
    return shape == OSCILLATOR_SHAPE_NOISE
        ? RenderNoise(note, modulation, out, size)
        : RenderSaw(note, modulation, out, size);
  }

  // Phase increment per sample, from MIDI note -48 up to 12 kHz.
  inline float midi_to_increment(float midi_pitch) const {
    if (midi_pitch < -48.0f) {
      midi_pitch = -48.0f;
    }
    float increment = 440.0f * one_hertz_ * \
        stmlib::SemitonesToRatioSafe(midi_pitch - 69.0f);
    return increment < max_increment_ ? increment : max_increment_;
  }

 private:
  float Duck(
      const float* internal,
      const float* external,
      float* destination,
      size_t size);

  float RenderSaw(float, float*, float*, size_t);
  float RenderNoise(float, float*, float*, size_t);
  
  static inline float ThisBlepSample(float t) {
    return 0.5f * t * t;
  }
  static inline float NextBlepSample(float t) {
    t = 1.0f - t;
    return -0.5f * t * t;
  }

  float phase_;
  float phase_increment_;
  float next_sample_;
  float lp_state_;

  float external_input_level_;
  float one_hertz_;
  float max_increment_;
  float saw_lp_coefficient_;

  stmlib::Svf filter_;

  DISALLOW_COPY_AND_ASSIGN(Oscillator);
};

}  // namespace warps

#endif  // WARPS_DSP_OSCILLATOR_H_
