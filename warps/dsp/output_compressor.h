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
// The main output's compressor: a feed-forward compressor on the output's
// peak envelope, its makeup gain, and a soft clip at full scale. Speech peaks
// stand about 16 dB above its average, so gain alone runs into the clip long
// before the average is as loud as a held synth tone; the compressor lowers
// the peaks so that the makeup can raise the average.

#ifndef WARPS_DSP_OUTPUT_COMPRESSOR_H_
#define WARPS_DSP_OUTPUT_COMPRESSOR_H_

#include <algorithm>
#include <cmath>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/dsp.h"

#include "warps/dsp/log2.h"

namespace warps {

class OutputCompressor {
 public:
  OutputCompressor() { }
  ~OutputCompressor() { }

  struct Settings {
    float threshold_db;  // Of the peak envelope, in dBFS.
    float ratio;         // Above the threshold.
    float makeup_db;
    float attack_seconds;
    float release_seconds;
  };

  void Init(float sample_rate, const Settings& settings) {
    s_ = settings;
    attack_ = 1.0f - expf(-1.0f / (s_.attack_seconds * sample_rate));
    release_ = 1.0f - expf(-1.0f / (s_.release_seconds * sample_rate));
    envelope_ = 0.0f;
    gain_ = Pow2(s_.makeup_db / 6.0206f);
  }

  // The envelope over the block first, then the gain for the block's end,
  // reached across the block: the compressor sees each block's peaks before
  // it plays them.
  void Process(float* in_out, size_t size) {
    float envelope = envelope_;
    for (size_t i = 0; i < size; ++i) {
      const float a = fabsf(in_out[i]);
      envelope += (a > envelope ? attack_ : release_) * (a - envelope);
    }
    envelope_ = envelope;
    const float over = std::max(6.0206f * Log2(envelope + 1e-9f) - s_.threshold_db, 0.0f);
    const float target = Pow2((s_.makeup_db - over * (1.0f - 1.0f / s_.ratio)) / 6.0206f);
    const float step = (target - gain_) / static_cast<float>(size);
    float gain = gain_;
    for (size_t i = 0; i < size; ++i) {
      gain += step;
      in_out[i] = stmlib::SoftClip(in_out[i] * gain);
    }
    gain_ = target;
  }

 private:
  Settings s_;
  float attack_;
  float release_;
  float envelope_;
  float gain_;

  DISALLOW_COPY_AND_ASSIGN(OutputCompressor);
};

}  // namespace warps

#endif  // WARPS_DSP_OUTPUT_COMPRESSOR_H_
