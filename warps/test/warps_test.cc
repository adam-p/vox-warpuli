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


#include <cmath>
#include <cstdint>  // stmlib/test/wav_writer.h uses it without including it.
#include <cstdio>

#include "stmlib/test/wav_writer.h"

#include "warps/dsp/modulator.h"

using namespace warps;
using namespace std;
using namespace stmlib;

ChannelVocoder channel_vocoder;
Chords chords;

const size_t kSampleRate = 32000;
const size_t kBlockSize = 20;

// Runs one block as the firmware does: Process() in the audio interrupt, then
// Analyze() in the main loop when a hop is complete.
void ProcessBlock(Modulator* modulator, ShortFrame* input, ShortFrame* output) {
  modulator->Process(input, output, kBlockSize);
  if (modulator->analysis_pending()) {
    modulator->Analyze();
  }
}

void TestModulator() {
  FILE* fp_in = fopen("audio_samples/modulation_32k.wav", "rb");
  WavWriter wav_writer(2, kSampleRate, 15);
  wav_writer.Open("warps_modulator.wav");
  
  fseek(fp_in, 48, SEEK_SET);
  
  Modulator modulator;
  modulator.Init(kSampleRate, &channel_vocoder, &chords);
  
  Parameters* p = modulator.mutable_parameters();
  
  while (!wav_writer.done()) {
    float triangle = wav_writer.triangle();
    
    p->carrier_shape = CARRIER_SHAPE_SAW;
    p->modulator_gain = 0.375f;
    p->voice_model = VOICE_MODEL_VOCODER;
    p->variation = 0.0f;
    p->modulator_boost = false;
    p->follow = false;
    p->transpose = 0.0f;
    p->freeze = false;
    p->freeze_switch = false;
    p->freeze_position = 0.0f;
    p->freeze_cv = false;
    p->formant_shift = triangle;
    p->note = 48.0f;

    ShortFrame input[kBlockSize];
    ShortFrame output[kBlockSize];
    
    if (fread(
            input,
            sizeof(ShortFrame),
            kBlockSize,
            fp_in) != kBlockSize) {
      break;
    }
    
    for (size_t i = 0; i < kBlockSize; ++i) {
      input[i].r = input[i].l;
      input[i].l = 0;
    }
    ProcessBlock(&modulator, input, output);
    wav_writer.WriteFrames((short*)(output), kBlockSize);
  }
  fclose(fp_in);
}

// The internal carrier swept over Level 1's range (C1 to C6 and back), heard
// through the vocoder on a steady voice: a saw at 110 Hz, at about the level
// the vocoder is tuned for (-32 dBFS RMS). Nothing outputs the bare carrier:
// the aux output is the voice.
void TestOscillators() {
  WavWriter wav_writer(2, kSampleRate, 15);
  wav_writer.Open("warps_oscillator.wav");
  
  Modulator modulator;
  modulator.Init(kSampleRate, &channel_vocoder, &chords);
  
  Parameters* p = modulator.mutable_parameters();
  
  p->carrier_shape = CARRIER_SHAPE_SWARM;
  p->modulator_gain = 1.0f;
  p->voice_model = VOICE_MODEL_VOCODER;
  p->variation = 0.0f;
  p->modulator_boost = false;
  p->follow = false;
  p->transpose = 0.0f;
  p->freeze = false;
  p->freeze_switch = false;
  p->freeze_position = 0.0f;
  p->freeze_cv = false;
  p->formant_shift = 0.5f;

  float voice_phase = 0.0f;
  while (!wav_writer.done()) {
    float triangle = wav_writer.triangle();
    p->note = 24.0f + triangle * 60.0f;

    ShortFrame input[kBlockSize];
    for (size_t i = 0; i < kBlockSize; ++i) {
      input[i].l = 0;
      input[i].r = static_cast<short>(1400.0f * (2.0f * voice_phase - 1.0f));
      voice_phase += 110.0f / kSampleRate;
      if (voice_phase >= 1.0f) {
        voice_phase -= 1.0f;
      }
    }
    ShortFrame output[kBlockSize];
    ProcessBlock(&modulator, input, output);
    wav_writer.WriteFrames((short*)(output), kBlockSize);
  }
}

void TestGain() {
  WavWriter wav_writer(2, kSampleRate, 10);
  wav_writer.Open("warps_gain.wav");
  
  Modulator modulator;
  modulator.Init(kSampleRate, &channel_vocoder, &chords);
  
  Parameters* p = modulator.mutable_parameters();
  
  float phase = 0.0f;
  while (!wav_writer.done()) {
    float triangle = wav_writer.triangle();
    
    p->carrier_shape = CARRIER_SHAPE_EXTERNAL;
    p->modulator_gain = triangle * 2.0f;
    p->voice_model = VOICE_MODEL_VOCODER;
    p->variation = 0.0f;
    p->modulator_boost = false;
    p->follow = false;
    p->transpose = 0.0f;
    p->freeze = false;
    p->freeze_switch = false;
    p->freeze_position = 0.0f;
    p->freeze_cv = false;
    p->formant_shift = 0.5f;
    p->note = 36.0f;

    ShortFrame input[kBlockSize];
    ShortFrame output[kBlockSize];
    
    for (size_t i = 0; i < kBlockSize; ++i) {
      input[i].l = 20480.0f * sinf(phase * 2 * M_PI);
      input[i].r = 20480.0f * sinf(phase * 2 * M_PI);
      phase += 220.0f / kSampleRate;
      if (phase >= 1.0f) {
        phase -= 1.0f;
      }
    }
  
    ProcessBlock(&modulator, input, output);
    wav_writer.WriteFrames((short*)output, kBlockSize);
  }
}

int main(void) {
  TestModulator();
  TestOscillators();
  TestGain();
}
