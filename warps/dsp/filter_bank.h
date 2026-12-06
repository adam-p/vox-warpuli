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
// Filter bank.
//
// Stock Warps' (warps/dsp/filter_bank.h and .cc), header-only, for 32 kHz
// instead of 96 kHz: the 13 low bands at 8 kHz (decimated by kLowFactor
// instead of 12), the other 7 at the full rate (stock: 6 at 32 kHz, decimated
// by 3, and the top band at 96 kHz). The coefficients are stock's design
// script's (warps/resources/filter_bank.py) at 32 kHz: the low and middle
// bands' match stock's table; the top band's filter is redesigned at 32 kHz,
// with stock's post gain (3.08: the script's 21 times the normalized
// frequency, at 96 kHz; at 32 kHz the formula gives 9.24, which boosts the
// consonants far above stock's). The delay compensation is capped at
// kMaxDelay, stock's 256 samples at 96 kHz.
//
// Four bands at once (WARPS_FILTER_BANK_LANES, on with NEON): the bands of a
// group go through their filters four to a vector, each lane doing the scalar
// CrossoverSvf's operations in the same order, so the output is the same (the
// Deluge's Cortex-A9 waits on each multiply's result in the scalar filters; on
// Warps' Cortex-M4, without vectors, the scalar code stays).

#ifndef WARPS_DSP_FILTER_BANK_H_
#define WARPS_DSP_FILTER_BANK_H_

#include "stmlib/stmlib.h"

#include <algorithm>

#include "stmlib/dsp/filter.h"

#include "warps/dsp/sample_rate_converter.h"

#if defined(__ARM_NEON) && !defined(WARPS_FILTER_BANK_LANES)
#define WARPS_FILTER_BANK_LANES 1
#endif

#if WARPS_FILTER_BANK_LANES && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace warps {

const int32_t kNumBands = 20;
const int32_t kLowFactor = 4;
const int32_t kMaxDelay = 85;
// The bands' compensation delay lines, each at most kMaxDelay + 1 samples
// (stock: 6144 floats, sized for 96 kHz).
const int32_t kDelayLineSize = kNumBands * (kMaxDelay + 1);
const int32_t kMaxFilterBankBlockSize = 96;
const int32_t kSampleMemorySize = kMaxFilterBankBlockSize * kNumBands / 2;

// Per band: the decimation factor, the delay (in band samples), the post
// gain, then the two SVF passes' f and fq (filter_bank_32k.py).
const float kFilterBank32k[kNumBands][7] = {
    { 4.0f, 110.0f, 1.0f, -0.070277658f, 0.023742332f, -0.040362765f, 0.056418206f },  // 87 Hz
    { 4.0f, 306.0f, 0.25f, -0.093391482f, 0.01518494f, -0.07931045f, 0.012906813f },  // 110 Hz
    { 4.0f, 243.0f, 0.25f, -0.11752539f, 0.019091875f, -0.099826083f, 0.01623626f },  // 139 Hz
    { 4.0f, 192.0f, 0.25f, -0.14784031f, 0.023990198f, -0.12561026f, 0.020417171f },  // 175 Hz
    { 4.0f, 153.0f, 0.25f, -0.1858796f, 0.030122815f, -0.15798903f, 0.025663595f },  // 220 Hz
    { 4.0f, 121.0f, 0.25f, -0.23354158f, 0.037786484f, -0.19860178f, 0.032241848f },  // 277 Hz
    { 4.0f, 96.0f, 0.25f, -0.2931359f, 0.047339801f, -0.24945857f, 0.040482987f },  // 349 Hz
    { 4.0f, 76.0f, 0.25f, -0.36742521f, 0.059209145f, -0.31299238f, 0.050798739f },  // 440 Hz
    { 4.0f, 60.0f, 0.25f, -0.45962348f, 0.073889121f, -0.39208779f, 0.063702751f },  // 554 Hz
    { 4.0f, 48.0f, 0.25f, -0.57329424f, 0.091930585f, -0.49004713f, 0.079841098f },  // 698 Hz
    { 4.0f, 38.0f, 0.25f, -0.71203981f, 0.11390254f, -0.61041588f, 0.10004081f },  // 880 Hz
    { 4.0f, 30.0f, 0.25f, -0.8787817f, 0.14029861f, -0.75651257f, 0.12539756f },  // 1109 Hz
    { 4.0f, 24.0f, 0.25f, -1.0742833f, 0.17131753f, -0.93036289f, 0.1574589f },  // 1397 Hz
    { 1.0f, 76.0f, 0.25f, -0.36742521f, 0.059209145f, -0.31299238f, 0.050798739f },  // 1760 Hz
    { 1.0f, 60.0f, 0.25f, -0.45962348f, 0.073889121f, -0.39208779f, 0.063702751f },  // 2217 Hz
    { 1.0f, 48.0f, 0.25f, -0.57329424f, 0.091930585f, -0.49004713f, 0.079841098f },  // 2794 Hz
    { 1.0f, 38.0f, 0.25f, -0.71203981f, 0.11390254f, -0.61041588f, 0.10004081f },  // 3520 Hz
    { 1.0f, 30.0f, 0.25f, -0.8787817f, 0.14029861f, -0.75651257f, 0.12539756f },  // 4435 Hz
    { 1.0f, 24.0f, 0.25f, -1.0742833f, 0.17131753f, -0.93036289f, 0.1574589f },  // 5588 Hz
    { 1.0f, 8.0f, 3.08f, -1.1160129f, 0.319953f, -1.1734319f, 0.8539634f },  // 7040 Hz
};

class PooledDelayLine {
 public:
  PooledDelayLine() { }
  ~PooledDelayLine() { }

  void Init(float* ptr, int32_t delay) {
    delay_line_ = ptr;
    size_ = delay + 1;
    head_ = 0;
    std::fill(&ptr[0], &ptr[size_], 0.0f);
  }

  inline int32_t size() const { return size_; }

  float ReadWrite(float value) {
    delay_line_[head_] = value;
    // Not "% size_": the Deluge's Cortex-A9 has no divide instruction, and
    // this runs for every band, every sample.
    if (++head_ == size_) head_ = 0;
    return delay_line_[head_];
  };

 private:
  float* delay_line_;
  int32_t size_;
  int32_t head_;

  DISALLOW_COPY_AND_ASSIGN(PooledDelayLine);
};

#if WARPS_FILTER_BANK_LANES
// Four floats, with NEON or (for checking on a desktop) without.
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
inline F4 Neg(F4 a) { return vnegq_f32(a); }
inline F4 Select(M4 m, F4 a, F4 b) { return vbslq_f32(m, a, b); }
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
inline F4 Neg(F4 a) { for (int i = 0; i < 4; ++i) a.x[i] = -a.x[i]; return a; }
inline F4 Select(M4 m, F4 a, F4 b) {
  for (int i = 0; i < 4; ++i) a.x[i] = m.x[i] ? a.x[i] : b.x[i];
  return a;
}
#endif
}  // namespace lanes

// Up to four consecutive bands of one group, their CrossoverSvfs' state and
// coefficients lane by lane: [pass][the svf's two stages].
struct BandLanes {
  int32_t first;  // The first band.
  int32_t count;  // 1 to 4; the other lanes run idle.
  uint32_t band_pass[4];  // FILTER_MODE_BAND_PASS_NORMALIZED's lanes,
  uint32_t low_pass[4];   // FILTER_MODE_LOW_PASS's,
  uint32_t high_pass[4];  // FILTER_MODE_HIGH_PASS's (all bits set).
  float f[2][4];
  float fq[2][4];
  float gain[4];
  float lp[2][2][4];
  float bp[2][2][4];
  float x[2][2][4];
};

// One stage of a CrossoverSvf (stmlib/dsp/filter.h), four lanes, each in its
// own mode, the scalar operations in their order.
inline lanes::F4 CrossoverStage(
    lanes::F4 in, lanes::F4& lp, lanes::F4& bp, lanes::F4& x,
    lanes::F4 f, lanes::F4 fq,
    lanes::M4 band_pass, lanes::M4 low_pass, lanes::M4 high_pass) {
  using namespace lanes;
  lp = Add(lp, Mul(f, bp));
  // bp += -fq * bp - f * lp + in;  then, band-passes, bp += x.
  bp = Add(bp, Add(Sub(Mul(Neg(fq), bp), Mul(f, lp)), in));
  bp = Select(band_pass, Add(bp, x), bp);
  x = in;
  const F4 low = Mul(lp, f);
  const F4 band = Mul(bp, fq);
  const F4 high = Sub(Sub(in, low), band);
  return Select(low_pass, low, Select(high_pass, high, band));
}
#endif  // WARPS_FILTER_BANK_LANES

struct Band {
  int32_t group;
  float sample_rate;
  float post_gain;
  stmlib::CrossoverSvf svf[2];
  int32_t decimation_factor;
  float* samples;
  PooledDelayLine delay_line;
  int32_t delay;
};

class FilterBank {
 public:
  FilterBank() { }
  ~FilterBank() { }

  void Init(float sample_rate) {
    low_src_down_.Init();
    low_src_up_.Init();

    int32_t max_delay = 0;
    float* samples = &samples_[0];

    int32_t group = -1;
    int32_t decimation_factor = -1;
    for (int32_t i = 0; i < kNumBands; ++i) {
      const float* coefficients = kFilterBank32k[i];

      Band& b = band_[i];

      b.decimation_factor = static_cast<int32_t>(coefficients[0]);

      if (b.decimation_factor != decimation_factor) {
        decimation_factor = b.decimation_factor;
        ++group;
      }

      b.group = group;
      b.sample_rate = sample_rate / static_cast<float>(b.decimation_factor);
      b.samples = samples;
      samples += kMaxFilterBankBlockSize / b.decimation_factor;

      b.delay = static_cast<int32_t>(coefficients[1]);
      b.delay *= b.decimation_factor;
      b.post_gain = coefficients[2];

      max_delay = std::max(max_delay, b.delay);
      for (int32_t pass = 0; pass < 2; ++pass) {
        b.svf[pass].Init();
        b.svf[pass].set_f_fq(
            coefficients[pass * 2 + 3],
            coefficients[pass * 2 + 4]);
      }
    }
    band_[kNumBands].group = band_[kNumBands - 1].group + 1;
#if WARPS_FILTER_BANK_LANES
    num_lanes_ = 0;
    for (int32_t i = 0; i < kNumBands; ) {
      BandLanes& l = lanes_[num_lanes_++];
      std::fill(reinterpret_cast<char*>(&l), reinterpret_cast<char*>(&l + 1), 0);
      l.first = i;
      l.count = 0;
      while (l.count < 4 && i < kNumBands && band_[i].group == band_[l.first].group) {
        const int32_t k = l.count++;
        const float* coefficients = kFilterBank32k[i];
        l.low_pass[k] = i == 0 ? 0xffffffffu : 0;
        l.high_pass[k] = i == kNumBands - 1 ? 0xffffffffu : 0;
        l.band_pass[k] = i != 0 && i != kNumBands - 1 ? 0xffffffffu : 0;
        for (int32_t pass = 0; pass < 2; ++pass) {
          l.f[pass][k] = coefficients[pass * 2 + 3];
          l.fq[pass][k] = coefficients[pass * 2 + 4];
        }
        l.gain[k] = band_[i].post_gain;
        ++i;
      }
    }
#endif
    max_delay = std::min(max_delay, kMaxDelay);
    float* delay_ptr = &delay_buffer_[0];
    for (int32_t i = 0; i < kNumBands; ++i) {
      Band& b = band_[i];
      int32_t compensation = max_delay - b.delay;
      if (b.group == 0) {
        compensation -= kLowFactor * \
            (low_src_down_.delay() + low_src_up_.delay());
      }
      compensation = std::max(compensation - b.decimation_factor / 2, int32_t(0));
      b.delay_line.Init(delay_ptr, compensation / b.decimation_factor);
      delay_ptr += b.delay_line.size();
    }
  }

  void Analyze(const float* in, size_t size) {
    low_src_down_.Process(in, tmp_, size);
#if WARPS_FILTER_BANK_LANES
    AnalyzeLanes(in, size);
#else

    const float* sources[2] = { tmp_, in };
    for (int32_t i = 0; i < kNumBands; ++i) {
      Band& b = band_[i];
      const size_t band_size = size / b.decimation_factor;
      const float* input = sources[b.group];

      for (int32_t pass = 0; pass < 2; ++pass) {
        const float* source = pass == 0 ? input : b.samples;
        float* destination = b.samples;
        if (i == 0) {
          b.svf[pass].Process<stmlib::FILTER_MODE_LOW_PASS>(
              source, destination, band_size);
        } else if (i == kNumBands - 1) {
          b.svf[pass].Process<stmlib::FILTER_MODE_HIGH_PASS>(
              source, destination, band_size);
        } else {
          b.svf[pass].Process<stmlib::FILTER_MODE_BAND_PASS_NORMALIZED>(
              source, destination, band_size);
        }
      }
      // Apply post-gain
      const float gain = b.post_gain;
      float* output = b.samples;
      for (size_t i = 0; i < band_size; ++i) {
        output[i] *= gain;
      }
    }
#endif
  }

#if WARPS_FILTER_BANK_LANES
  // Analyze()'s filtering, four bands at a time: per sample, the input through
  // both passes' two stages and the post gain, as the scalar code does it pass
  // by pass over the block. A group's lanes go through each stage together, so
  // that their dependency chains can overlap (one lane's alone left the
  // Cortex-A9 waiting on each operation's result).
  void AnalyzeLanes(const float* in, size_t size) {
    const float* sources[2] = { tmp_, in };
    for (int32_t n = 0; n < num_lanes_; ) {
      int32_t count = 1;
      while (n + count < num_lanes_ &&
             band_[lanes_[n + count].first].group == band_[lanes_[n].first].group) {
        ++count;
      }
      const Band& first = band_[lanes_[n].first];
      const size_t band_size = size / first.decimation_factor;
      const float* input = sources[first.group];
      switch (count) {
        case 1: AnalyzeGroup<1>(&lanes_[n], input, band_size); break;
        case 2: AnalyzeGroup<2>(&lanes_[n], input, band_size); break;
        case 3: AnalyzeGroup<3>(&lanes_[n], input, band_size); break;
        default: AnalyzeGroup<4>(&lanes_[n], input, band_size); break;
      }
      n += count;
    }
  }

  // kSets of one group's BandLanes (at most 4 of them).
  template<int32_t kSets>
  void AnalyzeGroup(BandLanes* sets, const float* input, size_t band_size) {
    using namespace lanes;
    // [set][pass * 2 + stage]
    F4 lp[kSets][4], bp[kSets][4], x[kSets][4];
    F4 f[kSets][2], fq[kSets][2], gain[kSets];
    M4 band_pass[kSets], low_pass[kSets], high_pass[kSets];
    float* out[kSets][4];
    for (int32_t c = 0; c < kSets; ++c) {
      BandLanes& l = sets[c];
      for (int32_t pass = 0; pass < 2; ++pass) {
        f[c][pass] = Load(l.f[pass]);
        fq[c][pass] = Load(l.fq[pass]);
        for (int32_t stage = 0; stage < 2; ++stage) {
          lp[c][pass * 2 + stage] = Load(l.lp[pass][stage]);
          bp[c][pass * 2 + stage] = Load(l.bp[pass][stage]);
          x[c][pass * 2 + stage] = Load(l.x[pass][stage]);
        }
      }
      gain[c] = Load(l.gain);
      band_pass[c] = LoadMask(l.band_pass);
      low_pass[c] = LoadMask(l.low_pass);
      high_pass[c] = LoadMask(l.high_pass);
      for (int32_t k = 0; k < 4; ++k) {
        out[c][k] = band_[l.first + std::min(k, l.count - 1)].samples;
      }
    }
    for (size_t j = 0; j < band_size; ++j) {
      F4 v[kSets];
      for (int32_t c = 0; c < kSets; ++c) v[c] = Dup(input[j]);
      for (int32_t stage = 0; stage < 4; ++stage) {
        for (int32_t c = 0; c < kSets; ++c) {
          v[c] = CrossoverStage(v[c], lp[c][stage], bp[c][stage], x[c][stage],
                                f[c][stage / 2], fq[c][stage / 2],
                                band_pass[c], low_pass[c], high_pass[c]);
        }
      }
      for (int32_t c = 0; c < kSets; ++c) {
        float result[4];
        Store(result, Mul(v[c], gain[c]));
        for (int32_t k = sets[c].count; k-- > 0; ) {
          out[c][k][j] = result[k];
        }
      }
    }
    for (int32_t c = 0; c < kSets; ++c) {
      BandLanes& l = sets[c];
      for (int32_t pass = 0; pass < 2; ++pass) {
        for (int32_t stage = 0; stage < 2; ++stage) {
          Store(l.lp[pass][stage], lp[c][pass * 2 + stage]);
          Store(l.bp[pass][stage], bp[c][pass * 2 + stage]);
          Store(l.x[pass][stage], x[c][pass * 2 + stage]);
        }
      }
    }
  }
#endif

  void Synthesize(float* out, size_t size) {
    float* buffers[2] = { tmp_, out };

    std::fill(&buffers[0][0], &buffers[0][size / band_[0].decimation_factor], 0.0f);
    for (int32_t i = 0; i < kNumBands; ++i) {
      Band& b = band_[i];

      size_t band_size = size / b.decimation_factor;
      float* s = buffers[b.group];
      for (size_t j = 0; j < band_size; ++j) {
        s[j] += b.delay_line.ReadWrite(b.samples[j]);
      }

      // The low bands' sum, up-sampled, starts the full-rate sum.
      if (band_[i + 1].group != b.group && b.group == 0) {
        low_src_up_.Process(tmp_, out, band_size);
      }
    }
  }

  const Band& band(int32_t index) {
    return band_[index];
  }

 private:
  SampleRateConverter<SRC_DOWN, kLowFactor, 48> low_src_down_;
  SampleRateConverter<SRC_UP, kLowFactor, 48> low_src_up_;

  float tmp_[kMaxFilterBankBlockSize];
  float samples_[kSampleMemorySize];
  float delay_buffer_[kDelayLineSize];

  Band band_[kNumBands + 1];

#if WARPS_FILTER_BANK_LANES
  // The bands, four at a time (a group's bands don't share lanes with
  // another's): 13 low bands in 4, 7 others in 2.
  BandLanes lanes_[(kNumBands + 3) / 4 + 2];
  int32_t num_lanes_;
#endif

  DISALLOW_COPY_AND_ASSIGN(FilterBank);
};

}  // namespace warps

#endif  // WARPS_DSP_FILTER_BANK_H_
