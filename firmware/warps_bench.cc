// Benchmark firmware for Mutable Instruments Warps (STM32F405).
//
// At power-up, times the kernels of bench/m4_kernels.cc with the DWT cycle
// counter, interrupts disabled, on the same inputs as tools/m4_profile.py.
// Then plays each result as a sine on both outputs, frequency proportional to
// the result; the button steps through the results, shown by the main LED's
// colour:
//
//   0 red      LPC hop, mean cycles               Hz = cycles / 1000
//   1 yellow   LPC hop, max cycles                Hz = cycles / 1000
//   2 green    SaturatingAmplifier, mean cycles   Hz = cycles / 10
//   3 cyan     SrcDown3, mean cycles              Hz = cycles / 10
//   4 blue     SrcUp3, mean cycles                Hz = cycles / 10
//   5 magenta  RMS of the LPC output              Hz = RMS * 5000
//
// The firmware never writes to flash.

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "bench_data.h"
#include "m4_kernels.h"
#include "warps/drivers/codec.h"
#include "warps/drivers/leds.h"
#include "warps/drivers/switches.h"
#include "warps/drivers/system.h"
#include "warps/drivers/version.h"

using namespace warps;

namespace {

const int kNumResults = 6;
const float kHertzPerUnit[kNumResults] = {
  1.0f / 1000.0f, 1.0f / 1000.0f, 1.0f / 10.0f, 1.0f / 10.0f, 1.0f / 10.0f, 5000.0f
};
const uint8_t kResultColors[kNumResults][3] = {
  { 255, 0, 0 }, { 255, 160, 0 }, { 0, 255, 0 }, { 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 }
};
const float kSampleRate = 96000.0f;
const size_t kCodecBlockSize = 60;
const size_t kSpan = (kBenchWarmupHops + kBenchMeasuredHops) * kHop;
const size_t kWarpsBlock = 60;

Codec codec;
Leds leds;
Switches switches;

float results[kNumResults];
volatile int current_result = 0;
float phase = 0.0f;

// Working buffers in RAM, as a firmware port would have them.
float modulator[kSpan];
float carrier[kSpan];
float out[kSpan];
short amplifier_in[kBenchCalls * kWarpsBlock * 2];
float amplifier_out[kWarpsBlock];
float amplifier_raw[kWarpsBlock];
float src_in[kBenchCalls * kWarpsBlock];
float src_out[kWarpsBlock];

alignas(8) uint8_t vocoder_memory[sizeof(LpcVocoder)];
alignas(8) uint8_t amplifier_memory[sizeof(SaturatingAmplifier)];
alignas(8) uint8_t src_down_memory[sizeof(SrcDown3)];
alignas(8) uint8_t src_up_memory[sizeof(SrcUp3)];

void StartCycleCounter() {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

// Cycles taken by f(), with interrupts disabled, minus the measurement's own
// overhead.
template<typename F>
uint32_t Cycles(F f) {
  __disable_irq();
  uint32_t start = DWT->CYCCNT;
  f();
  uint32_t elapsed = DWT->CYCCNT - start;
  __enable_irq();
  return elapsed;
}

void RunBenchmarks() {
  const uint32_t overhead = Cycles([] { });
  auto measure = [overhead](auto f) { return float(Cycles(f) - overhead); };

  std::copy(kBenchModulator, kBenchModulator + kSpan, modulator);
  std::copy(kBenchCarrier, kBenchCarrier + kSpan, carrier);
  std::copy(kBenchAmplifierIn, kBenchAmplifierIn + kBenchCalls * kWarpsBlock * 2, amplifier_in);
  std::copy(kBenchSrcIn, kBenchSrcIn + kBenchCalls * kWarpsBlock, src_in);
  std::fill(amplifier_raw, amplifier_raw + kWarpsBlock, 0.0f);

  LpcVocoder* vocoder = reinterpret_cast<LpcVocoder*>(vocoder_memory);
  BenchLpcInit(vocoder);
  float lpc_sum = 0.0f, lpc_max = 0.0f;
  for (size_t hop = 0; hop < kBenchWarmupHops + kBenchMeasuredHops; ++hop) {
    size_t offset = hop * kHop;
    float cycles = measure([=] {
      BenchLpcProcess(vocoder, modulator + offset, carrier + offset, out + offset);
    });
    if (hop >= kBenchWarmupHops) {
      lpc_sum += cycles;
      lpc_max = std::max(lpc_max, cycles);
    }
  }
  results[0] = lpc_sum / kBenchMeasuredHops;
  results[1] = lpc_max;

  SaturatingAmplifier* amplifier = reinterpret_cast<SaturatingAmplifier*>(amplifier_memory);
  BenchSaturatingAmplifierInit(amplifier);
  SrcDown3* down = reinterpret_cast<SrcDown3*>(src_down_memory);
  SrcUp3* up = reinterpret_cast<SrcUp3*>(src_up_memory);
  BenchSrcInit(down, up);
  float amplifier_sum = 0.0f, down_sum = 0.0f, up_sum = 0.0f;
  for (size_t call = 0; call < kBenchCalls; ++call) {
    float a = measure([=] {
      BenchSaturatingAmplifier(amplifier, amplifier_in + call * kWarpsBlock * 2,
                               amplifier_out, amplifier_raw);
    });
    float d = measure([=] { BenchSrcDown3(down, src_in + call * kWarpsBlock, src_out); });
    float u = measure([=] { BenchSrcUp3(up, src_in + call * 20, src_out); });
    if (call > 0) {  // As the emulation: the first call is discarded.
      amplifier_sum += a;
      down_sum += d;
      up_sum += u;
    }
  }
  results[2] = amplifier_sum / (kBenchCalls - 1);
  results[3] = down_sum / (kBenchCalls - 1);
  results[4] = up_sum / (kBenchCalls - 1);

  double square_sum = 0.0;
  for (size_t i = kBenchWarmupHops * kHop; i < kSpan; ++i) {
    square_sum += double(out[i]) * double(out[i]);
  }
  results[5] = float(sqrt(square_sum / (kSpan - kBenchWarmupHops * kHop)));
}

void UpdateUi() {
  switches.Debounce();
  if (switches.just_pressed(0)) {
    current_result = (current_result + 1) % kNumResults;
  }
  const uint8_t* color = kResultColors[current_result];
  leds.set_main(color[0], color[1], color[2]);
  leds.set_osc(0, 0);
  leds.Write();
}

void FillBuffer(Codec::Frame* input, Codec::Frame* output, size_t n) {
  (void)input;
  UpdateUi();
  const float increment = results[current_result] * kHertzPerUnit[current_result] / kSampleRate;
  while (n--) {
    phase += increment;
    if (phase >= 1.0f) phase -= 1.0f;
    short s = static_cast<short>(8192.0f * sinf(2.0f * float(M_PI) * phase));
    output->l = s;
    output->r = s;
    ++output;
  }
}

}  // namespace

// std::vector (LpcVocoder's frame recording, unused here) references these
// libstdc++ helpers, whose library versions throw and so pull in the C++
// unwinder, which the stock linker script has no section for. With
// exceptions disabled they are never reached.
namespace std {
void __throw_length_error(const char*) { while (1); }
void __throw_bad_alloc() { while (1); }
void __throw_bad_array_new_length() { while (1); }
}  // namespace std
void* operator new(size_t size) { return malloc(size); }
void operator delete(void* pointer) noexcept { free(pointer); }
void operator delete(void* pointer, size_t) noexcept { free(pointer); }

// Interrupt handlers referenced by the startup code's vector table.
extern "C" {
void NMI_Handler() { }
void HardFault_Handler() { while (1); }
void MemManage_Handler() { while (1); }
void BusFault_Handler() { while (1); }
void UsageFault_Handler() { while (1); }
void SVC_Handler() { }
void DebugMon_Handler() { }
void PendSV_Handler() { }
void SysTick_Handler() { }
}

int main(void) {
  System sys;
  Version version;
  sys.Init(true);
  version.Init();
  leds.Init();
  switches.Init();
  leds.set_main(255, 255, 255);  // White while measuring.
  leds.Write();

  StartCycleCounter();
  RunBenchmarks();

  if (!codec.Init(!version.revised(), static_cast<int32_t>(kSampleRate))) {
    while (true) {
      leds.set_main(255, 0, 0);
      leds.set_osc(255, 0);
      leds.Write();
    }
  }
  codec.Start(kCodecBlockSize, &FillBuffer);
  while (true) { }
}
