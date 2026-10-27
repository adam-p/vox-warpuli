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
// Fourth-order Butterworth low-pass (two biquads, bilinear transform), the
// anti-aliasing filter before decimation.

#ifndef WARPS_DSP_BUTTERWORTH_LOW_PASS_H_
#define WARPS_DSP_BUTTERWORTH_LOW_PASS_H_

#include <cmath>

namespace warps {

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

}  // namespace warps

#endif  // WARPS_DSP_BUTTERWORTH_LOW_PASS_H_
