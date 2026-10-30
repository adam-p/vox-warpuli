// Browser build of the Warps LPC fork: the firmware's Modulator, CvScaler, Ui
// and Settings, wired as warps/warps.cc wires them, against the fake drivers
// in web/shim. The page's AudioWorklet calls the exports below.

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE  // Native builds, to compare with the browser's.
#endif

#include "warps/cv_scaler.h"
#include "warps/dsp/modulator.h"
#include "warps/settings.h"
#include "warps/ui.h"

using namespace warps;

namespace warps {

float Adc::pots_[4];
bool NormalizationProbe::state_;
uint32_t Leds::main_;
uint32_t Leds::osc_;
bool Switches::pressed_;

}  // namespace warps

const int32_t kSampleRate = 32000;
const size_t kBlockSize = 20;

CvScaler cv_scaler;
Modulator modulator;
Settings settings;
Ui ui;

// Codec frames: l is the carrier input and the main output, r the modulator
// input and the aux output.
ShortFrame input[kBlockSize];
ShortFrame output[kBlockSize];

extern "C" {

EMSCRIPTEN_KEEPALIVE void warps_init() {
  modulator.Init(kSampleRate);
  settings.Init();
  cv_scaler.Init(settings.mutable_calibration_data());
  ui.Init(&settings, &cv_scaler, &modulator);
}

EMSCRIPTEN_KEEPALIVE ShortFrame* warps_input() { return input; }
EMSCRIPTEN_KEEPALIVE ShortFrame* warps_output() { return output; }
EMSCRIPTEN_KEEPALIVE int warps_block_size() { return kBlockSize; }

// One block: the audio interrupt's FillBuffer(), then one pass of the main
// loop, which on the module runs between interrupts.
EMSCRIPTEN_KEEPALIVE void warps_process() {
  cv_scaler.DetectAudioNormalization((Codec::Frame*)input, kBlockSize);
  cv_scaler.Read(modulator.mutable_parameters());
  modulator.Process(input, output, kBlockSize);
  ui.Poll();
  ui.DoEvents();
  if (modulator.analysis_pending()) {
    modulator.Analyze();
  }
}

// Knob positions, 0 to 1: Level 1, Level 2, Algorithm, Timbre.
EMSCRIPTEN_KEEPALIVE void warps_set_pot(int index, float value) {
  Adc::set_pot(index, value);
}

EMSCRIPTEN_KEEPALIVE void warps_set_button(int pressed) {
  Switches::set_pressed(pressed != 0);
}

EMSCRIPTEN_KEEPALIVE uint32_t warps_main_led() { return Leds::main(); }
EMSCRIPTEN_KEEPALIVE uint32_t warps_osc_led() { return Leds::osc(); }

// The Parameters that CvScaler and Ui last set, for the page to show:
// voice_model, freeze, formant_shift, note, variation, transpose,
// carrier_shape, modulator_drive.
float parameters[8];

EMSCRIPTEN_KEEPALIVE float* warps_parameters() {
  const Parameters& p = modulator.parameters();
  parameters[0] = p.voice_model;
  parameters[1] = p.freeze;
  parameters[2] = p.formant_shift;
  parameters[3] = p.note;
  parameters[4] = p.variation;
  parameters[5] = p.transpose;
  parameters[6] = p.carrier_shape;
  parameters[7] = p.modulator_drive;
  return parameters;
}

}  // extern "C"
