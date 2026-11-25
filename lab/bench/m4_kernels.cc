// Definitions of the benchmark entry points declared in m4_kernels.h.

#include "m4_kernels.h"

#include <new>

extern "C" {

const unsigned kSizeofLpcVocoder = sizeof(warps::LpcVocoder);
const unsigned kSizeofSaturatingAmplifier = sizeof(warps::SaturatingAmplifier);
const unsigned kSizeofSrcDown3 = sizeof(SrcDown3);
const unsigned kSizeofSrcUp3 = sizeof(SrcUp3);

void BenchLpcInit(void* memory) {
  warps::LpcVocoder* vocoder = new (memory) warps::LpcVocoder();
  vocoder->Init(32000.0f, 40, 4, 80.0f);
}

void BenchLpcProcess(warps::LpcVocoder* vocoder, const float* modulator,
                     const float* carrier, float* out) {
  const warps::LpcVocoder::Settings settings;
  vocoder->Process(modulator, carrier, out, warps::kHop, settings);
}

void BenchLpcAnalyze(warps::LpcVocoder* vocoder) {
  vocoder->Analyze(0.0f, 0.0f);
}

void BenchSaturatingAmplifierInit(void* memory) {
  warps::SaturatingAmplifier* amplifier = new (memory) warps::SaturatingAmplifier();
  amplifier->Init();
}

void BenchSaturatingAmplifier(warps::SaturatingAmplifier* amplifier, short* in,
                              float* out, float* out_raw) {
  amplifier->Process(0.7f, 1.0f, in, out, out_raw, 2, 60);
}

void BenchSrcInit(void* down_memory, void* up_memory) {
  (new (down_memory) SrcDown3())->Init();
  (new (up_memory) SrcUp3())->Init();
}

void BenchSrcDown3(SrcDown3* src, const float* in, float* out) {
  src->Process(in, out, 60);
}

void BenchSrcUp3(SrcUp3* src, const float* in, float* out) {
  src->Process(in, out, 20);
}

}  // extern "C"
