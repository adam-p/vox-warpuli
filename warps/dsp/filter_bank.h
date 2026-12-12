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
// Four bands at once (WARPS_LANES, see lanes.h): the bands of a group go
// through their filters four to a vector, each lane doing the scalar
// CrossoverSvf's operations in the same order.

#ifndef WARPS_DSP_FILTER_BANK_H_
#define WARPS_DSP_FILTER_BANK_H_

#include "stmlib/stmlib.h"

#include <algorithm>

#include "stmlib/dsp/filter.h"

#include "warps/dsp/lanes.h"
#include "warps/dsp/sample_rate_converter.h"

namespace warps {

const int32_t kNumBands = 20;
const int32_t kLowFactor = 4;
const int32_t kMaxDelay = 85;
// The bands' compensation delay lines, each at most kMaxDelay + 1 samples
// (stock: 6144 floats, sized for 96 kHz).
const int32_t kDelayLineSize = kNumBands * (kMaxDelay + 1);
const int32_t kMaxFilterBankBlockSize = 96;
#if WARPS_LANES
// Four sets of four low bands (of 13) and two of four high ones (of 7).
const int32_t kSampleMemorySize = kMaxFilterBankBlockSize * (4 * 4 / 4 + 2 * 4);
#else
const int32_t kSampleMemorySize = kMaxFilterBankBlockSize * kNumBands / 2;
#endif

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

  // Adds in (every stride-th sample of it), delayed, to out.
  void Add(const float* in, size_t stride, float* out, size_t size) {
    float* const line = delay_line_;
    const int32_t line_size = size_;
    int32_t head = head_;
    for (size_t j = 0; j < size; ++j) {
      line[head] = in[j * stride];
      // Not "% size_": the Deluge's Cortex-A9 has no divide instruction, and
      // this runs for every band, every sample.
      if (++head == line_size) head = 0;
      out[j] += line[head];
    }
    head_ = head;
  }

 private:
  float* delay_line_;
  int32_t size_;
  int32_t head_;

  DISALLOW_COPY_AND_ASSIGN(PooledDelayLine);
};

#if WARPS_LANES

// What a set of lanes holds besides band-passes: the bank's first band is a
// low-pass, its last one a high-pass.
enum LanesKind {
  LANES_BAND_PASS,
  LANES_LOW_PASS,
  LANES_HIGH_PASS
};

// Up to four consecutive bands of one group, their CrossoverSvfs' state and
// coefficients lane by lane: [pass][the svf's two stages]. Lanes past count
// repeat the last band.
struct BandLanes {
  int32_t first;  // The first band.
  int32_t count;  // 1 to 4.
  LanesKind kind;
  uint32_t other[4];  // The lanes of kind's low-pass or high-pass, all bits set.
  float f[2][4];
  float fq[2][4];
  float gain[4];
  float lp[2][2][4];
  float bp[2][2][4];
  float x[2][2][4];
  float* samples;  // See FilterBank::set_samples().
};

// One stage of a CrossoverSvf (stmlib/dsp/filter.h), four lanes, the scalar
// operations in their order:
//   lp += f * bp;  bp += -fq * bp - f * lp + in;
// then, band-passes only, bp += the last in (FILTER_MODE_BAND_PASS_NORMALIZED).
// In two parts, so that two stages' can overlap: Start() does not need the
// stage's input.
struct CrossoverStage {
  lanes::F4 lp, bp, x;
  lanes::F4 low;   // f * lp,
  lanes::F4 partial;  // and -fq * bp - low, from Start().

  inline void Start(lanes::F4 f, lanes::F4 minus_fq) {
    using namespace lanes;
    lp = MulAdd(lp, f, bp);
    low = Mul(f, lp);
    partial = Sub(Mul(minus_fq, bp), low);
  }

  template<LanesKind kind>
  inline lanes::F4 Finish(lanes::F4 in, lanes::F4 fq, lanes::M4 other) {
    using namespace lanes;
    bp = Add(bp, Add(partial, in));
    const F4 normalized = Add(bp, x);
    bp = kind == LANES_BAND_PASS ? normalized : Select(other, bp, normalized);
    x = in;
    const F4 band = Mul(bp, fq);
    if (kind == LANES_LOW_PASS) return Select(other, low, band);
    if (kind == LANES_HIGH_PASS) return Select(other, Sub(Sub(in, low), band), band);
    return band;
  }
};
#endif  // WARPS_LANES

struct Band {
  int32_t group;
  float sample_rate;
  float post_gain;
  stmlib::CrossoverSvf svf[2];
  int32_t decimation_factor;
#if !WARPS_LANES
  float* samples;
#endif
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
#if !WARPS_LANES
    float* samples = &samples_[0];
#endif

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
#if !WARPS_LANES
      b.samples = samples;
      samples += kMaxFilterBankBlockSize / b.decimation_factor;
#endif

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
#if WARPS_LANES
    num_lanes_ = 0;
    float* lane_samples = &samples_[0];
    for (int32_t i = 0; i < kNumBands; ) {
      BandLanes& l = lanes_[num_lanes_++];
      std::fill(reinterpret_cast<char*>(&l), reinterpret_cast<char*>(&l + 1), 0);
      l.first = i;
      l.count = 0;
      while (l.count < 4 && i < kNumBands && band_[i].group == band_[l.first].group) {
        ++l.count;
        ++i;
      }
      l.samples = lane_samples;
      lane_samples += 4 * kMaxFilterBankBlockSize / band_[l.first].decimation_factor;
      l.kind = l.first == 0 ? LANES_LOW_PASS
          : l.first + l.count == kNumBands ? LANES_HIGH_PASS : LANES_BAND_PASS;
      for (int32_t k = 0; k < 4; ++k) {
        const int32_t band = l.first + std::min(k, l.count - 1);
        const float* coefficients = kFilterBank32k[band];
        l.other[k] = band == 0 || band == kNumBands - 1 ? 0xffffffffu : 0;
        for (int32_t pass = 0; pass < 2; ++pass) {
          l.f[pass][k] = coefficients[pass * 2 + 3];
          l.fq[pass][k] = coefficients[pass * 2 + 4];
        }
        l.gain[k] = band_[band].post_gain;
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
#if WARPS_LANES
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

#if WARPS_LANES
  // The bands' sets, and a set's samples, its bands interleaved (lane k of
  // sample j at [4 * j + k]).
  inline int32_t num_sets() const { return num_lanes_; }
  inline const BandLanes& set(int32_t n) const { return lanes_[n]; }
  inline float* set_samples(int32_t n) { return lanes_[n].samples; }
  inline size_t set_decimation_factor(int32_t n) const {
    return band_[lanes_[n].first].decimation_factor;
  }

  // Analyze()'s filtering, four bands at a time: a pass at a time over the
  // block, as the scalar code does it. (All four stages of both passes in one
  // loop don't fit the Cortex-A9's 16 vector registers: most values went
  // through the stack, at about 380 cycles a sample.)
  void AnalyzeLanes(const float* in, size_t size) {
    const float* sources[2] = { tmp_, in };
    for (int32_t n = 0; n < num_lanes_; ++n) {
      BandLanes& l = lanes_[n];
      const Band& first = band_[l.first];
      const size_t band_size = size / first.decimation_factor;
      const float* input = sources[first.group];
      switch (l.kind) {
        case LANES_BAND_PASS: FilterLanes<LANES_BAND_PASS>(l, input, band_size); break;
        case LANES_LOW_PASS: FilterLanes<LANES_LOW_PASS>(l, input, band_size); break;
        case LANES_HIGH_PASS: FilterLanes<LANES_HIGH_PASS>(l, input, band_size); break;
      }
    }
  }

  template<LanesKind kind>
  void FilterLanes(BandLanes& l, const float* input, size_t size) {
    using namespace lanes;
    const F4 gain = Load(l.gain);
    float* samples = l.samples;
    FilterPass<kind>(l, 0, size,
        [=](size_t j) { return Dup(input[j]); },
        [=](size_t j, F4 v) { Store(samples + 4 * j, v); });
    FilterPass<kind>(l, 1, size,
        [=](size_t j) { return Load(samples + 4 * j); },
        [=](size_t j, F4 v) { Store(samples + 4 * j, Mul(v, gain)); });
  }

  // One pass, its second stage a sample behind its first, so that neither
  // waits for the other.
  template<LanesKind kind, typename Read, typename Write>
  static inline void FilterPass(BandLanes& l, int32_t pass, size_t size, Read read, Write write) {
    using namespace lanes;
    if (size == 0) return;
    const M4 other = LoadMask(l.other);
    const F4 f = Load(l.f[pass]), fq = Load(l.fq[pass]);
    const F4 minus_fq = Neg(fq);
    CrossoverStage a, b;
    a.lp = Load(l.lp[pass][0]); a.bp = Load(l.bp[pass][0]); a.x = Load(l.x[pass][0]);
    b.lp = Load(l.lp[pass][1]); b.bp = Load(l.bp[pass][1]); b.x = Load(l.x[pass][1]);
    a.Start(f, minus_fq);
    F4 between = a.template Finish<kind>(read(0), fq, other);
    for (size_t j = 1; j < size; ++j) {
      a.Start(f, minus_fq);
      b.Start(f, minus_fq);
      const F4 next = a.template Finish<kind>(read(j), fq, other);
      const F4 v = b.template Finish<kind>(between, fq, other);
      between = next;
      write(j - 1, v);
    }
    b.Start(f, minus_fq);
    write(size - 1, b.template Finish<kind>(between, fq, other));
    Store(l.lp[pass][0], a.lp); Store(l.bp[pass][0], a.bp); Store(l.x[pass][0], a.x);
    Store(l.lp[pass][1], b.lp); Store(l.bp[pass][1], b.bp); Store(l.x[pass][1], b.x);
  }
#endif

  void Synthesize(float* out, size_t size) {
    float* buffers[2] = { tmp_, out };

    std::fill(&buffers[0][0], &buffers[0][size / band_[0].decimation_factor], 0.0f);
#if WARPS_LANES
    int32_t n = 0;
#endif
    for (int32_t i = 0; i < kNumBands; ++i) {
      Band& b = band_[i];

      size_t band_size = size / b.decimation_factor;
#if WARPS_LANES
      if (i == lanes_[n].first + lanes_[n].count) ++n;
      b.delay_line.Add(lanes_[n].samples + i - lanes_[n].first, 4, buffers[b.group], band_size);
#else
      b.delay_line.Add(b.samples, 1, buffers[b.group], band_size);
#endif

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
  alignas(8) float samples_[kSampleMemorySize];
  float delay_buffer_[kDelayLineSize];

  Band band_[kNumBands + 1];

#if WARPS_LANES
  // The bands, four at a time (a group's bands don't share lanes with
  // another's): 13 low bands in 4, 7 others in 2.
  BandLanes lanes_[(kNumBands + 3) / 4 + 2];
  int32_t num_lanes_;
#endif

  DISALLOW_COPY_AND_ASSIGN(FilterBank);
};

}  // namespace warps

#endif  // WARPS_DSP_FILTER_BANK_H_
