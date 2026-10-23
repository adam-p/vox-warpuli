// Entry points for tools/m4_profile.py, which links this file for the
// Cortex-M4 (Warps' STM32F405) and runs it in an emulator to count executed
// instructions. Each entry point takes at most four pointer arguments, so that
// all arguments are passed in r0-r3.

#include <new>

#include "lpc_vocoder.h"
#include "warps/dsp/modulator.h"
#include "warps/dsp/sample_rate_converter.h"

typedef warps::SampleRateConverter<warps::SRC_DOWN, 3, 36> SrcDown3;
typedef warps::SampleRateConverter<warps::SRC_UP, 3, 36> SrcUp3;

// Object sizes, read by the harness to allocate memory. The brace-less
// extern "C" also gives these const objects external linkage.
extern "C" const unsigned kSizeofLpcVocoder = sizeof(LpcVocoder);
extern "C" const unsigned kSizeofSaturatingAmplifier = sizeof(warps::SaturatingAmplifier);
extern "C" const unsigned kSizeofSrcDown3 = sizeof(SrcDown3);
extern "C" const unsigned kSizeofSrcUp3 = sizeof(SrcUp3);

extern "C" void BenchLpcInit(void* memory) {
  LpcVocoder* vocoder = new (memory) LpcVocoder();
  vocoder->Init(32000.0f, 40, 4, 80.0f);
}

// One hop (kHop samples at 32 kHz) with the default settings.
extern "C" void BenchLpcProcess(LpcVocoder* vocoder, const float* modulator,
                                const float* carrier, float* out) {
  const LpcVocoder::Settings settings;
  vocoder->Process(modulator, carrier, out, settings, false);
}

extern "C" void BenchSaturatingAmplifierInit(void* memory) {
  warps::SaturatingAmplifier* amplifier = new (memory) warps::SaturatingAmplifier();
  amplifier->Init();
}

// Calibration reference: the Warps source states this costs 5.8% CPU per
// channel (warps/dsp/modulator.cc). Called as in warps::Modulator::Process:
// once per channel per 60-sample block at 96 kHz, input stride 2.
extern "C" void BenchSaturatingAmplifier(warps::SaturatingAmplifier* amplifier,
                                         short* in, float* out, float* out_raw) {
  amplifier->Process(0.7f, 1.0f, in, out, out_raw, 2, 60);
}

extern "C" void BenchSrcInit(void* down_memory, void* up_memory) {
  (new (down_memory) SrcDown3())->Init();
  (new (up_memory) SrcUp3())->Init();
}

// 96 kHz -> 32 kHz, one channel of one 60-sample Warps block.
extern "C" void BenchSrcDown3(SrcDown3* src, const float* in, float* out) {
  src->Process(in, out, 60);
}

// 32 kHz -> 96 kHz, one channel of one 60-sample Warps block.
extern "C" void BenchSrcUp3(SrcUp3* src, const float* in, float* out) {
  src->Process(in, out, 20);
}
