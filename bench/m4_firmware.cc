// Benchmark entry points for tools/m4_profile.py that run the fork's
// warps::Modulator as warps/warps.cc does: Process() on one 20-sample block
// at 32 kHz in the audio interrupt, Analyze() in the main loop. Built
// against the fork (EURORACK_DIR), in an executable of its own: the fork's
// warps classes share their names with the stock ones in m4_kernels.cc.

#include <new>

#include "warps/dsp/modulator.h"
#include "warps/dsp/pitch_tracker.h"

extern "C" {

// extern: a namespace-scope const would have internal linkage, and the
// emulator reads these by symbol.
extern const unsigned kSizeofModulator = sizeof(warps::Modulator);
extern const unsigned kModulatorBlockSize = 20;
extern const unsigned kSizeofPitchTracker = sizeof(warps::PitchTracker);

// carrier_shape: 0 = external carrier (input 1), 1 to 3 = internal saw,
// pulse, noise. Glide and formant shift are on, for their costlier paths.
void BenchModulatorInit(void* memory, int carrier_shape) {
  warps::Modulator* modulator = new (memory) warps::Modulator();
  modulator->Init(32000.0f);
  warps::Parameters* p = modulator->mutable_parameters();
  p->channel_drive[0] = 0.615f;  // Amplifier gain about 1.
  p->channel_drive[1] = 0.615f;
  p->glide = 0.5f;
  p->freeze = false;
  p->formant_shift = 0.75f;
  p->note = 48.0f;
  p->carrier_shape = carrier_shape;
}

void BenchModulatorProcess(warps::Modulator* modulator, warps::ShortFrame* input,
                           warps::ShortFrame* output) {
  modulator->Process(input, output, kModulatorBlockSize);
}

// The main loop's step: returns 1 if a hop was complete and analyzed.
int BenchModulatorAnalyze(warps::Modulator* modulator) {
  if (!modulator->analysis_pending()) return 0;
  modulator->Analyze();
  return 1;
}

// The pitch tracker, not yet part of Modulator: one hop of kHop samples.
void BenchPitchTrackerInit(void* memory) {
  warps::PitchTracker* tracker = new (memory) warps::PitchTracker();
  tracker->Init(32000.0f);
}

void BenchPitchTrackerProcess(warps::PitchTracker* tracker, const float* in) {
  tracker->Process(in);
}

}  // extern "C"
