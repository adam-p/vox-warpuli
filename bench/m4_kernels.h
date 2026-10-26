// Benchmark entry points shared by tools/m4_profile.py (emulated) and
// firmware/warps_bench (on the Warps). Each takes at most four pointer
// arguments, so that all arguments are passed in r0-r3.

#ifndef VOCODER_LAB_BENCH_M4_KERNELS_H_
#define VOCODER_LAB_BENCH_M4_KERNELS_H_

#include "lpc_vocoder.h"
#include "warps/dsp/modulator.h"
#include "warps/dsp/sample_rate_converter.h"

typedef warps::SampleRateConverter<warps::SRC_DOWN, 3, 36> SrcDown3;
typedef warps::SampleRateConverter<warps::SRC_UP, 3, 36> SrcUp3;

extern "C" {

// Object sizes, read by the emulator harness to allocate memory.
extern const unsigned kSizeofLpcVocoder;
extern const unsigned kSizeofSaturatingAmplifier;
extern const unsigned kSizeofSrcDown3;
extern const unsigned kSizeofSrcUp3;

void BenchLpcInit(void* memory);
// The audio interrupt's share of one hop: Process() on kHop samples at
// 32 kHz with the default settings, ending at a hop boundary.
void BenchLpcProcess(warps::LpcVocoder* vocoder, const float* modulator,
                     const float* carrier, float* out);
// The main loop's share of one hop: Analyze() on the hop just completed.
void BenchLpcAnalyze(warps::LpcVocoder* vocoder);

void BenchSaturatingAmplifierInit(void* memory);
// Calibration reference: the Warps source states this costs 5.8% CPU per
// channel (warps/dsp/modulator.cc). Called as in warps::Modulator::Process:
// once per channel per 60-sample block at 96 kHz, input stride 2.
void BenchSaturatingAmplifier(warps::SaturatingAmplifier* amplifier, short* in,
                              float* out, float* out_raw);

void BenchSrcInit(void* down_memory, void* up_memory);
// 96 kHz -> 32 kHz, one channel of one 60-sample Warps block.
void BenchSrcDown3(SrcDown3* src, const float* in, float* out);
// 32 kHz -> 96 kHz, one channel of one 60-sample Warps block.
void BenchSrcUp3(SrcUp3* src, const float* in, float* out);

}  // extern "C"

#endif  // VOCODER_LAB_BENCH_M4_KERNELS_H_
