// Benchmark entry points for tools/m4_profile.py that run the fork's
// warps::Modulator as warps/warps.cc does: Process() on one 20-sample block
// at 32 kHz in the audio interrupt, Analyze() in the main loop. Built
// against the fork (EURORACK_DIR), in an executable of its own: the fork's
// warps classes share their names with the stock ones in m4_kernels.cc.

#include <new>

#include "warps/dsp/modulator.h"

extern "C" {

// extern: a namespace-scope const would have internal linkage, and the
// emulator reads these by symbol.
extern const unsigned kSizeofModulator = sizeof(warps::Modulator);
extern const unsigned kModulatorBlockSize = 20;

// carrier_shape: 0 = external carrier (input 1), 1 to 3 = internal saw,
// pulse, noise. voice_model: a warps::VoiceModel; variation_percent: its
// variation, 0 to 100. Formant shift is on, for its costlier path.
void BenchModulatorInit(void* memory, int carrier_shape, int voice_model,
                        int variation_percent) {
  warps::Modulator* modulator = new (memory) warps::Modulator();
  modulator->Init(32000.0f);
  warps::Parameters* p = modulator->mutable_parameters();
  p->modulator_drive = 0.615f;  // Amplifier gain about 1.
  p->voice_model = static_cast<warps::VoiceModel>(voice_model);
  p->freeze = false;
  p->formant_shift = 0.75f;
  p->note = 48.0f;
  p->variation = variation_percent / 100.0f;
  p->transpose = 0.0f;
  p->carrier_shape = carrier_shape;
}

void BenchModulatorProcess(warps::Modulator* modulator, warps::ShortFrame* input,
                           warps::ShortFrame* output) {
  modulator->Process(input, output, kModulatorBlockSize);
}

// Freezes the modulator's voice, played at `note`.
void BenchModulatorFreeze(warps::Modulator* modulator, int note) {
  warps::Parameters* p = modulator->mutable_parameters();
  p->voice_model = warps::VOICE_MODEL_VOCODER;
  p->freeze = true;
  p->note = static_cast<float>(note);
}

// The main loop's step: returns 1 if a hop was complete and analyzed.
int BenchModulatorAnalyze(warps::Modulator* modulator) {
  if (!modulator->analysis_pending()) return 0;
  modulator->Analyze();
  return 1;
}

}  // extern "C"
