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

#include "warps/cv_scaler.h"
#include "warps/drivers/codec.h"
#include "warps/drivers/debug_pin.h"
#include "warps/drivers/debug_port.h"
#include "warps/drivers/system.h"
#include "warps/drivers/version.h"
#include "warps/dsp/modulator.h"
#include "warps/settings.h"
#include "warps/ui.h"

#include "stm32f4xx.h"

// #define PROFILE_INTERRUPT 1

using namespace warps;
using namespace stmlib;

Codec codec;
CvScaler cv_scaler;
DebugPort debug_port;
Modulator modulator;
// In CCM: main RAM cannot hold them beside the modulator and leave room for
// the stack.
ChannelVocoder channel_vocoder __attribute__ ((section (".ccmdata")));
Chords chords __attribute__ ((section (".ccmdata")));
Settings settings;
Ui ui;

// 1600 blocks per second, as the original 60-sample blocks at 96 kHz: the UI
// clock and the CV filters depend on this rate.
const int32_t kSampleRate = 32000;
const size_t kBlockSize = 20;

// The codec's line input gain registers: +1.5 dB, and for input 2's analog
// boost +12 dB, the most (Modulator::kInputBoost is the difference).
const int32_t kLineInputGain = 24;
const int32_t kBoostedLineInputGain = 31;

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

// Diagnostic build: the last audio interrupt's and the last Analyze()'s
// durations in CPU cycles (168 MHz), by the cycle counter; Analyze()'s is wall
// clock, the interrupts within it included. Read by Ui::Poll().
volatile uint32_t diag_interrupt_cycles = 0;
volatile uint32_t diag_analyze_cycles = 0;

void FillBuffer(Codec::Frame* input, Codec::Frame* output, size_t n) {
  const uint32_t start = DWT->CYCCNT;
#ifdef PROFILE_INTERRUPT
  TIC
#endif  // PROFILE_INTERRUPT
  cv_scaler.Read(modulator.mutable_parameters());
  modulator.Process((ShortFrame*)input, (ShortFrame*)output, n);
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
  diag_interrupt_cycles = DWT->CYCCNT - start;
}

void Init() {
  System sys;
  Version version;

  sys.Init(true);
  version.Init();
  // Diagnostic build: the cycle counter.
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  // Init modulator.
  modulator.Init(kSampleRate, &channel_vocoder, &chords);
  settings.Init();
  cv_scaler.Init(settings.mutable_calibration_data());
  
  ui.Init(&settings, &cv_scaler, &modulator);
  
  if (!codec.Init(!version.revised(), kSampleRate)) {
    ui.Panic();
  }
  if (!codec.Start(kBlockSize, &FillBuffer)) {
    ui.Panic();
  }
  codec.set_line_input_gain(kLineInputGain);  // Max input level: 16Vpp.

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
  bool codec_boost = false;
  while (1) {
    ui.DoEvents();
    // Input 2's analog boost, when the modulator asks for it (see
    // Modulator::kInputBoost).
    bool boost = modulator.codec_boost();
    if (boost != codec_boost) {
      codec.set_line_input_gain(1, boost ? kBoostedLineInputGain : kLineInputGain);
      codec_boost = boost;
      modulator.set_codec_boost_applied(boost);
    }
    if (modulator.analysis_pending()) {
      const uint32_t start = DWT->CYCCNT;
      modulator.Analyze();
      diag_analyze_cycles = DWT->CYCCNT - start;
    }
  }
}
