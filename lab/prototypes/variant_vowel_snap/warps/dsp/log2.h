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
// -----------------------------------------------------------------------------
//
// Cheap base-2 logarithm and exponential.

#ifndef WARPS_DSP_LOG2_H_
#define WARPS_DSP_LOG2_H_

#include <cstdint>
#include <cstring>

#include "stmlib/dsp/units.h"

namespace warps {

// log2(x), x > 0: the exponent, and the mantissa's by the series of
// atanh (within about 2e-5).
inline float Log2(float x) {
  uint32_t bits;
  std::memcpy(&bits, &x, sizeof(bits));
  const float exponent = static_cast<float>(static_cast<int>((bits >> 23) & 0xff) - 127);
  bits = (bits & 0x007fffff) | 0x3f800000;
  float mantissa;  // 1 to 2.
  std::memcpy(&mantissa, &bits, sizeof(mantissa));
  const float t = (mantissa - 1.0f) / (mantissa + 1.0f);
  const float t2 = t * t;
  return exponent + t * (2.8853901f + t2 * (0.9617967f + t2 * (0.5770780f + t2 * 0.4121986f)));
}

// 2^x, |x| up to 10, by stmlib's table of semitones (within 0.4 cent).
inline float Pow2(float x) { return stmlib::SemitonesToRatio(12.0f * x); }

}  // namespace warps

#endif  // WARPS_DSP_LOG2_H_
