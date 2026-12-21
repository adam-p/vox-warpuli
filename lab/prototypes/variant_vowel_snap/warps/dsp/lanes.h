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
// Four floats at once (WARPS_LANES, on with NEON), for the channel vocoder's
// bands and the pitch tracker's correlations on the Deluge's Cortex-A9, where the scalar code
// waits on each multiply's result. Each lane does the scalar code's operations
// in the same order, so the output is the same, but for NEON's flushing of
// denormals (below -750 dB) to zero. Warps' Cortex-M4 has no vectors: there
// the scalar code stays. Defining WARPS_LANES without NEON builds the lanes as
// plain arrays, to check on a desktop that they match the scalar code.

#ifndef WARPS_DSP_LANES_H_
#define WARPS_DSP_LANES_H_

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
inline F4 Abs(F4 a) { return vabsq_f32(a); }
inline F4 Max(F4 a, F4 b) { return vmaxq_f32(a, b); }
// a > 0, for any a but a NaN. Compared as integers: without -ffast-math, GCC
// makes vcgtq_f32 (and vnegq_f32) four scalar operations through the stack.
inline M4 Positive(F4 a) { return vcgtq_s32(vreinterpretq_s32_f32(a), vdupq_n_s32(0)); }
inline F4 Add(F4 a, F4 b) { return vaddq_f32(a, b); }
inline F4 Sub(F4 a, F4 b) { return vsubq_f32(a, b); }
inline F4 Mul(F4 a, F4 b) { return vmulq_f32(a, b); }
// a + b * c, the product rounded before the sum (not fused), as the scalar
// a += b * c without -ffast-math.
inline F4 MulAdd(F4 a, F4 b, F4 c) { return vmlaq_f32(a, b, c); }
inline F4 Neg(F4 a) {
  return vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(a), vdupq_n_u32(0x80000000u)));
}
inline F4 Select(M4 m, F4 a, F4 b) { return vbslq_f32(m, a, b); }
// a + b * lane i of c, as MulAdd().
template<int i>
inline F4 MulAddLane(F4 a, F4 b, F4 c) {
  return vmlaq_lane_f32(a, b, i < 2 ? vget_low_f32(c) : vget_high_f32(c), i & 1);
}
// The last 4 - n lanes of a, then the first n of b.
template<int n>
inline F4 Shift(F4 a, F4 b) { return vextq_f32(a, b, n); }
// a wrapped to 0 to 1, for a from 0 to under 2. (Compared as integers: see
// Positive().)
inline F4 Wrap(F4 a) {
  const F4 one = vdupq_n_f32(1.0f);
  const uint32x4_t over = vcgeq_s32(vreinterpretq_s32_f32(a), vreinterpretq_s32_f32(one));
  return vsubq_f32(a, vreinterpretq_f32_u32(vandq_u32(over, vreinterpretq_u32_f32(one))));
}
// Four vectors from p, transposed: lane i of c[k] is p[4 * i + k].
inline void LoadAcross(const float* p, F4* c) {
  const float32x4x4_t v = vld4q_f32(p);
  c[0] = v.val[0];
  c[1] = v.val[1];
  c[2] = v.val[2];
  c[3] = v.val[3];
}
// How many lanes differ.
inline int CountDifferent(M4 a, M4 b) {
  const uint32x4_t ones = vshrq_n_u32(veorq_u32(a, b), 31);
  const uint32x2_t pairs = vpadd_u32(vget_low_u32(ones), vget_high_u32(ones));
  return static_cast<int>(vget_lane_u32(vpadd_u32(pairs, pairs), 0));
}
#else
struct F4 { float x[4]; };
struct M4 { uint32_t x[4]; };
inline F4 Dup(float v) { F4 r; for (int i = 0; i < 4; ++i) r.x[i] = v; return r; }
inline F4 Load(const float* p) { F4 r; for (int i = 0; i < 4; ++i) r.x[i] = p[i]; return r; }
inline void Store(float* p, F4 a) { for (int i = 0; i < 4; ++i) p[i] = a.x[i]; }
inline M4 LoadMask(const uint32_t* p) { M4 r; for (int i = 0; i < 4; ++i) r.x[i] = p[i]; return r; }
inline F4 Abs(F4 a) { for (int i = 0; i < 4; ++i) a.x[i] = a.x[i] < 0.0f ? -a.x[i] : a.x[i]; return a; }
inline F4 Max(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] = b.x[i] > a.x[i] ? b.x[i] : a.x[i]; return a; }
inline M4 Positive(F4 a) { M4 r; for (int i = 0; i < 4; ++i) r.x[i] = a.x[i] > 0.0f ? 0xffffffffu : 0; return r; }
inline F4 Add(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] += b.x[i]; return a; }
inline F4 Sub(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] -= b.x[i]; return a; }
inline F4 Mul(F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.x[i] *= b.x[i]; return a; }
inline F4 MulAdd(F4 a, F4 b, F4 c) { for (int i = 0; i < 4; ++i) a.x[i] += b.x[i] * c.x[i]; return a; }
inline F4 Neg(F4 a) { for (int i = 0; i < 4; ++i) a.x[i] = -a.x[i]; return a; }
inline F4 Select(M4 m, F4 a, F4 b) {
  for (int i = 0; i < 4; ++i) a.x[i] = m.x[i] ? a.x[i] : b.x[i];
  return a;
}
template<int i>
inline F4 MulAddLane(F4 a, F4 b, F4 c) { return MulAdd(a, b, Dup(c.x[i])); }
template<int n>
inline F4 Shift(F4 a, F4 b) { F4 r; for (int i = 0; i < 4; ++i) r.x[i] = i + n < 4 ? a.x[i + n] : b.x[i + n - 4]; return r; }
inline F4 Wrap(F4 a) { for (int i = 0; i < 4; ++i) if (a.x[i] >= 1.0f) a.x[i] -= 1.0f; return a; }
inline void LoadAcross(const float* p, F4* c) { for (int k = 0; k < 4; ++k) for (int i = 0; i < 4; ++i) c[k].x[i] = p[4 * i + k]; }
inline int CountDifferent(M4 a, M4 b) { int n = 0; for (int i = 0; i < 4; ++i) n += a.x[i] != b.x[i]; return n; }
#endif

// Lane i of a.
inline float Lane(F4 a, int i) {
  float x[4];
  Store(x, a);
  return x[i];
}

// LpcVocoder's lattice filters. A stage waits on the last one's f, which on the
// Cortex-A9 is 8 cycles for a multiply-add, twice a stage. But the products
// k * state need only the state as it was, so they can be made ahead, four at
// a time, and f is a chain of 4-cycle subtractions; the state's multiply-adds
// follow, four at a time. The same operations on the same values: the same
// results. In assembly, as GCC moves a lane to or from a scalar register by
// way of the integer ones.

// Stages order down to order - 8 * eights + 1 of SynthesisLattice(), given
// k + order and state + order:
//   f -= k[i] * state[i - 1];  state[i] = state[i - 1] + k[i] * f;
inline float SynthesisStages(float f, const float* k, float* state, int eights) {
#if defined(__ARM_NEON)
  register float chain __asm__("s12") = f;
  const float* k_read = k - 3;
  const float* state_read = state - 4;
  float* state_write = state - 3;
  const int back = -16;
  // Stages i to i - 3: k in q8, the state in q9, their products in q0, and the
  // fs in q1 (s7 is stage i's); the next four's in q10, q11, q2, and q3, read
  // while the first four's chain runs. The last turn's read ahead is of its
  // own second four again, as there are no more.
  __asm__ volatile(
      "vld1.32 {d16-d17}, [%[k]], %[back]\n\t"
      "vld1.32 {d18-d19}, [%[read]], %[back]\n\t"
      "vmul.f32 q0, q8, q9\n"
      "1:\n\t"
      "vld1.32 {d20-d21}, [%[k]], %[back]\n\t"
      "subs %[n], %[n], #1\n\t"
      "vld1.32 {d22-d23}, [%[read]], %[back]\n\t"
      "it eq\n\t"
      "subeq %[k], %[k], %[back]\n\t"
      "vsub.f32 s7, s12, s3\n\t"
      "it eq\n\t"
      "subeq %[read], %[read], %[back]\n\t"
      "vmul.f32 q2, q10, q11\n\t"
      "vsub.f32 s6, s7, s2\n\t"
      "vsub.f32 s5, s6, s1\n\t"
      "vsub.f32 s4, s5, s0\n\t"
      "vmla.f32 q9, q8, q1\n\t"
      "vsub.f32 s15, s4, s11\n\t"
      "vld1.32 {d16-d17}, [%[k]], %[back]\n\t"
      "vsub.f32 s14, s15, s10\n\t"
      "vst1.32 {d18-d19}, [%[write]], %[back]\n\t"
      "vld1.32 {d18-d19}, [%[read]], %[back]\n\t"
      "vsub.f32 s13, s14, s9\n\t"
      "vmul.f32 q0, q8, q9\n\t"
      "vsub.f32 s12, s13, s8\n\t"
      "vmla.f32 q11, q10, q3\n\t"
      "vst1.32 {d22-d23}, [%[write]], %[back]\n\t"
      "bne 1b\n"
      : [k] "+r"(k_read), [read] "+r"(state_read), [write] "+r"(state_write), [n] "+r"(eights), "+t"(chain)
      : [back] "r"(back)
      : "cc", "memory", "q0", "q1", "q2", "s13", "s14", "s15", "q8", "q9", "q10", "q11");
  return chain;
#else
  for (; eights > 0; --eights) {
    for (int four = 0; four < 2; ++four, k -= 4, state -= 4) {
      const F4 ks = Load(k - 3), old = Load(state - 4);
      const F4 products = Mul(ks, old);
      F4 fs;
      for (int i = 3; i >= 0; --i) fs.x[i] = f -= products.x[i];
      Store(state - 3, MulAdd(old, ks, fs));
    }
  }
  return f;
#endif
}

// Four stages of AnalysisLattice(), from k[0] and state[0]:
//   f_next = f + k[i] * state[i];  b_next = state[i] + k[i] * f;  state[i] = b;
// All but state[0], which is returned for the caller to store: its b is the
// one given. b_next: the last stage's.
inline float AnalysisStages(float* f, float b, const float* k, float* state, float* b_next) {
#if defined(__ARM_NEON)
  register float f0 __asm__("s4") = *f;
  register float f4 __asm__("s8");
  register float b4 __asm__("s11");
  float* state_write = state + 1;
  // The products in q0, the fs in q1 (s4 is the first stage's).
  __asm__ volatile(
      "vld1.32 {d16-d17}, [%[k]]\n\t"
      "vld1.32 {d18-d19}, [%[state]]\n\t"
      "vmul.f32 q0, q8, q9\n\t"
      "vadd.f32 s5, s4, s0\n\t"
      "vadd.f32 s6, s5, s1\n\t"
      "vadd.f32 s7, s6, s2\n\t"
      "vmla.f32 q9, q8, q1\n\t"
      "vadd.f32 %[f4], s7, s3\n\t"
      "vst1.32 {d18}, [%[write]]!\n\t"
      "vst1.32 {d19[0]}, [%[write]]\n\t"
      "vmov d5, d19\n\t"
      : [f4] "=&t"(f4), "=&t"(b4), [write] "+r"(state_write)
      : [k] "r"(k), [state] "r"(state), "t"(f0)
      : "memory", "q0", "s5", "s6", "s7", "s10", "q8", "q9");
  *f = f4;
  *b_next = b4;
#else
  const F4 ks = Load(k), old = Load(state);
  const F4 products = Mul(ks, old);
  F4 fs;
  float g = *f;
  for (int i = 0; i < 4; ++i) {
    fs.x[i] = g;
    g += products.x[i];
  }
  const F4 bs = MulAdd(old, ks, fs);
  for (int i = 0; i < 3; ++i) state[i + 1] = bs.x[i];
  *f = g;
  *b_next = bs.x[3];
#endif
  return b;
}

// Four polyBLEP saws (Swarm's and Chords'), -1 to 1, interleaved: lane k of
// sample i at out[4 * i + k]. increment: under 0.5 (so that a saw doesn't wrap
// at two samples running). A saw wraps once in many samples, so the
// lanes run as if none did, and then each wrap's two samples are put right.
// size: 1 to kMaxSawsSize.
const size_t kMaxSawsSize = 32;

inline void RenderSaws(float* phase, float* next_sample, const float* increment, float* out, size_t size) {
  union {
    alignas(8) float phases[4 * kMaxSawsSize];
    int32_t bits[4 * kMaxSawsSize];  // In the same order: they are positive.
  };
  const F4 steps = Load(increment);
  const F4 minus_one = Dup(-1.0f);
  const F4 two = Dup(2.0f);
  F4 p = Load(phase);
  F4 next = Load(next_sample);
  for (size_t i = 0; i < size; ++i) {
    Store(out + 4 * i, Add(Mul(next, two), minus_one));
    p = Wrap(Add(p, steps));
    Store(phases + 4 * i, p);
    next = p;
  }
  for (int k = 0; k < 4; ++k) {
    const float step = increment[k];
    const float last = phases[4 * (size - 1) + k];
    float last_next = last;
    // With a step to spare for rounding.
    if (phase[k] + step * (size + 1) >= 1.0f) {
      const int32_t* const lane = bits + k;
      union { float value; int32_t bits; } before = { phase[k] };
      for (size_t i = 0; i < size; ++i) {
        const int32_t now = lane[4 * i];
        if (now < before.bits) {
          const float q = phases[4 * i + k];
          const float previous = i == 0 ? next_sample[k] : phases[4 * (i - 1) + k];
          const float t = q / step;
          out[4 * i + k] = (previous - 0.5f * t * t) * 2.0f - 1.0f;
          const float n = 0.5f * (1.0f - t) * (1.0f - t) + q;
          if (i + 1 < size) {
            out[4 * (i + 1) + k] = n * 2.0f - 1.0f;
          } else {
            last_next = n;
          }
        }
        before.bits = now;
      }
    }
    phase[k] = last;
    next_sample[k] = last_next;
  }
}

}  // namespace lanes
}  // namespace warps

#endif  // WARPS_LANES

#endif  // WARPS_DSP_LANES_H_
