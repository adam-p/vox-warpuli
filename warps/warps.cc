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


#include <cstring>
#include <new>

#include "warps/cv_scaler.h"
#include "warps/drivers/codec.h"
#include "warps/drivers/debug_pin.h"
#include "warps/drivers/debug_port.h"
#include "warps/drivers/system.h"
#include "warps/drivers/version.h"
#include "warps/dsp/modulator.h"
#include "warps/parasites/dsp/modulator.h"
#include "warps/settings.h"
#include "warps/ui.h"

// #define PROFILE_INTERRUPT 1

using namespace warps;
using namespace stmlib;

// One feature mode runs at a time: vox-warpuli, or one of Parasites' modes
// (see Ui). Their state shares the RAM, which cannot hold both: in main RAM
// vox-warpuli's modulator or Parasites'; in the CCM vox-warpuli's channel
// vocoder and chords (main RAM cannot hold them beside its modulator and
// leave room for the stack) or the stock vocoder of Parasites' Meta mode.
// StartFeatureMode() clears the memory and constructs the mode's objects
// afresh, as at power-up.
union Modulators {
  Modulators() { }
  ~Modulators() { }
  Modulator vox_warpuli;
  parasites::Modulator parasites;
};

struct VoxWarpuliCcm {
  ChannelVocoder channel_vocoder;
  Chords chords;
};

union CcmState {
  CcmState() { }
  ~CcmState() { }
  VoxWarpuliCcm vox_warpuli;
  parasites::Vocoder parasites_vocoder;
};

Codec codec;
CvScaler cv_scaler;
DebugPort debug_port;
Modulators modulators;
CcmState ccm_state __attribute__ ((section (".ccmdata")));
Settings settings;
Ui ui;
Version version;

// 1600 blocks per second in both, the original 60-sample blocks at 96 kHz:
// the UI clock and the CV filters depend on this rate.
const int32_t kVoxWarpuliSampleRate = 32000;
const size_t kVoxWarpuliBlockSize = 20;
const int32_t kParasitesSampleRate = 96000;
const size_t kParasitesBlockSize = 60;

// The codec's line input gain registers: +1.5 dB, and for input 2's analog
// boost (vox-warpuli only) +12 dB, the most (Modulator::kInputBoost is the
// difference).
const int32_t kLineInputGain = 24;
const int32_t kBoostedLineInputGain = 31;

// Before the codec restarts at the other sample rate, the output fades out
// over kFadeOutBlocks (20 ms), and stays silent until it stops.
const int32_t kFadeOutBlocks = 32;

parasites::FeatureMode running_feature_mode;
bool codec_boost;
volatile int32_t fade_out;  // Blocks left of the fade; -1: none.

inline bool vox_warpuli() {
  return running_feature_mode == parasites::FEATURE_MODE_VOX_WARPULI;
}

// Default interrupt handlers.
extern "C" {

void NMI_Handler() { }
void HardFault_Handler() { while (1); }
void MemManage_Handler() { while (1); }
void BusFault_Handler() { while (1); }
void UsageFault_Handler() { while (1); }
void SVC_Handler() { }
void DebugMon_Handler() { }
void PendSV_Handler() { }

}

void FillBuffer(Codec::Frame* input, Codec::Frame* output, size_t n) {
#ifdef PROFILE_INTERRUPT
  TIC
#endif  // PROFILE_INTERRUPT
  if (vox_warpuli()) {
    cv_scaler.Read(modulators.vox_warpuli.mutable_parameters());
    modulators.vox_warpuli.Process((ShortFrame*)input, (ShortFrame*)output, n);
  } else {
    cv_scaler.DetectAudioNormalization(input, n);
    cv_scaler.ReadParasites(modulators.parasites.mutable_parameters());
    modulators.parasites.Process(
        (parasites::ShortFrame*)input, (parasites::ShortFrame*)output, n);
  }
  if (fade_out >= 0) {
    const int32_t gain = fade_out * 65536 / kFadeOutBlocks;
    const int32_t step = 65536 / kFadeOutBlocks / static_cast<int32_t>(n);
    for (size_t i = 0; i < n; ++i) {
      const int32_t g = gain - step * static_cast<int32_t>(i);
      output[i].l = (output[i].l * g) >> 16;
      output[i].r = (output[i].r * g) >> 16;
    }
    if (fade_out) {
      --fade_out;
    }
  }
  ui.Poll();
  if (settings.freshly_baked()) {
    if (debug_port.readable()) {
      uint8_t command = debug_port.ImmediateRead();
      uint8_t response = ui.HandleFactoryTestingRequest(command);
      debug_port.Overwrite(response);
    }
  }
#ifdef PROFILE_INTERRUPT
  TOC
#endif  // PROFILE_INTERRUPT
}

// Starts ui.feature_mode() from scratch, with the codec stopped. The codec's
// Init() comes first: until Start() it calls no FillBuffer(), even for an
// interrupt left pending by Stop(), which would find the memory half cleared.
void StartFeatureMode() {
  const bool vox_warpuli_next =
      ui.feature_mode() == parasites::FEATURE_MODE_VOX_WARPULI;
  const int32_t sample_rate = vox_warpuli_next
      ? kVoxWarpuliSampleRate : kParasitesSampleRate;
  const size_t block_size = vox_warpuli_next
      ? kVoxWarpuliBlockSize : kParasitesBlockSize;
  if (!codec.Init(!version.revised(), sample_rate)) {
    ui.Panic();
  }

  running_feature_mode = ui.feature_mode();
  memset(static_cast<void*>(&modulators), 0, sizeof(modulators));
  memset(static_cast<void*>(&ccm_state), 0, sizeof(ccm_state));
  if (vox_warpuli()) {
    cv_scaler.StopParasites();
    new (&modulators.vox_warpuli) Modulator();
    new (&ccm_state.vox_warpuli) VoxWarpuliCcm();
    modulators.vox_warpuli.Init(
        kVoxWarpuliSampleRate,
        &ccm_state.vox_warpuli.channel_vocoder,
        &ccm_state.vox_warpuli.chords);
  } else {
    cv_scaler.StartParasites();
    new (&modulators.parasites) parasites::Modulator();
    new (&ccm_state.parasites_vocoder) parasites::Vocoder();
    modulators.parasites.Init(kParasitesSampleRate, &ccm_state.parasites_vocoder);
  }
  ui.StartFeatureMode();

  fade_out = -1;
  if (!codec.Start(block_size, &FillBuffer)) {
    ui.Panic();
  }
  codec.set_line_input_gain(kLineInputGain);  // Max input level: 16Vpp.
  codec_boost = false;
}

void Init() {
  System sys;

  sys.Init(true);
  version.Init();

  settings.Init();
  cv_scaler.Init(settings.mutable_calibration_data());
  ui.Init(&settings, &cv_scaler, &modulators.vox_warpuli, &modulators.parasites);
  StartFeatureMode();

  if (settings.freshly_baked()) {
#ifdef PROFILE_INTERRUPT
    DebugPin::Init();
#else
    debug_port.Init();
#endif  // PROFILE_INTERRUPT
  }
}

int main(void) {
  Init();
  while (1) {
    ui.DoEvents();
    const parasites::FeatureMode feature_mode = ui.feature_mode();
    if (feature_mode != running_feature_mode) {
      if (feature_mode != parasites::FEATURE_MODE_VOX_WARPULI && !vox_warpuli()) {
        // Between two of Parasites' modes, as in Parasites.
        running_feature_mode = feature_mode;
        ui.StartFeatureMode();
      } else if (fade_out < 0) {
        fade_out = kFadeOutBlocks;
      } else if (fade_out == 0) {
        codec.Stop();
        StartFeatureMode();
      }
    }
    if (vox_warpuli()) {
      // Input 2's analog boost, when the modulator asks for it (see
      // Modulator::kInputBoost).
      Modulator* modulator = &modulators.vox_warpuli;
      bool boost = modulator->codec_boost();
      if (boost != codec_boost) {
        codec.set_line_input_gain(1, boost ? kBoostedLineInputGain : kLineInputGain);
        codec_boost = boost;
        modulator->set_codec_boost_applied(boost);
      }
      if (modulator->analysis_pending()) {
        modulator->Analyze();
      }
    }
  }
}
