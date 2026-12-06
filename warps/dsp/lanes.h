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
// Four floats at once (WARPS_LANES, on with NEON), for the filter bank and the
// pitch tracker's correlations on the Deluge's Cortex-A9, where the scalar code
// waits on each multiply's result. Each lane does the scalar code's operations
// in the same order, so the output is the same, but for NEON's flushing of
// denormals (below -750 dB) to zero. Warps' Cortex-M4 has no vectors: there
// the scalar code stays. Defining WARPS_LANES without NEON builds the lanes as
// plain arrays, to check on a desktop that they match the scalar code.

#ifndef WARPS_DSP_LANES_H_
#define WARPS_DSP_LANES_H_

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__ARM_NEON) && !defined(WARPS_LANES)
#define WARPS_LANES 1
#endif

#if WARPS_LANES && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#if WARPS_LANES

namespace warps {
namespace lanes {

#if defined(__ARM_NEON)
typedef float32x4_t F4;
typedef uint32x4_t M4;
inline F4 Dup(float x) { return vdupq_n_f32(x); }
inline F4 Load(const float* p) { return vld1q_f32(p); }
inline void Store(float* p, F4 a) { vst1q_f32(p, a); }
inline M4 LoadMask(const uint32_t* p) { return vld1q_u32(p); }
inline F4 Add(F4 a, F4 b) { return vaddq_f32(a, b); }
inline F4 Sub(F4 a, F4 b) { return vsubq_f32(a, b); }
inline F4 Mul(F4 a, F4 b) { return vmulq_f32(a, b); }
// a + b * c, the product rounded before the sum (not fused), as the scalar
// a += b * c without -ffast-math.
inline F4 MulAdd(F4 a, F4 b, F4 c) { return vmlaq_f32(a, b, c); }
inline F4 Neg(F4 a) { return vnegq_f32(a); }
inline F4 Abs(F4 a) { return vabsq_f32(a); }
inline M4 Greater(F4 a, F4 b) { return vcgtq_f32(a, b); }
inline F4 Select(M4 m, F4 a, F4 b) { return vbslq_f32(m, a, b); }
// Lane k from p[k][j], and back.
inline F4 Gather(const float* const* p, size_t j) {
  F4 v = vld1q_dup_f32(p[0] + j);
  v = vld1q_lane_f32(p[1] + j, v, 1);
  v = vld1q_lane_f32(p[2] + j, v, 2);
  return vld1q_lane_f32(p[3] + j, v, 3);
}
inline void Scatter(float* const* p, size_t j, F4 v) {
  vst1q_lane_f32(p[0] + j, v, 0);
  vst1q_lane_f32(p[1] + j, v, 1);
  vst1q_lane_f32(p[2] + j, v, 2);
  vst1q_lane_f32(p[3] + j, v, 3);
}
#else
struct F4 { float x[4]; };
struct M4 { uint32_t x[4]; };
inline F4 Dup(float v) { F4 r; for (int i = 0; i < 4; ++i) r.x[i] = v; return r; }
inline F4 Load(const float* p) { F4 r; for (int i = 0; i < 4; ++i) r.x[i] = p[i]; return r; }
inline void Store(float* p, F4 a) { for (int i = 0; i < 4; ++i) p[i] = a.x[i]; }
inline M4 LoadMask(const uint32_t* p) { M4 r; for (int i = 0; i < 4; ++i) r.x[i] = p[i]; return r; }
inline F4 Add(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] += b.x[i]; return a; }
inline F4 Sub(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] -= b.x[i]; return a; }
inline F4 Mul(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] *= b.x[i]; return a; }
inline F4 MulAdd(F4 a, F4 b, F4 c) { for (int i = 0; i < 4; ++i) a.x[i] += b.x[i] * c.x[i]; return a; }
inline F4 Neg(F4 a) { for (int i = 0; i < 4; ++i) a.x[i] = -a.x[i]; return a; }
inline F4 Abs(F4 a) { for (int i = 0; i < 4; ++i) a.x[i] = fabsf(a.x[i]); return a; }
inline M4 Greater(F4 a, F4 b) {
  M4 m;
  for (int i = 0; i < 4; ++i) m.x[i] = a.x[i] > b.x[i] ? 0xffffffffu : 0u;
  return m;
}
inline F4 Select(M4 m, F4 a, F4 b) {
  for (int i = 0; i < 4; ++i) a.x[i] = m.x[i] ? a.x[i] : b.x[i];
  return a;
}
inline F4 Gather(const float* const* p, size_t j) {
  F4 v;
  for (int i = 0; i < 4; ++i) v.x[i] = p[i][j];
  return v;
}
inline void Scatter(float* const* p, size_t j, F4 v) {
  for (int i = 0; i < 4; ++i) p[i][j] = v.x[i];
}
#endif

// Lane i of a.
inline float Lane(F4 a, int i) {
  float x[4];
  Store(x, a);
  return x[i];
}

}  // namespace lanes
}  // namespace warps

#endif  // WARPS_LANES

#endif  // WARPS_DSP_LANES_H_
