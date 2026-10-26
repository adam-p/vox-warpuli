// Output coupling test firmware for Mutable Instruments Warps (STM32F405).
//
// Plays a square wave at half of full scale on both outputs, 5 s at the
// positive level then 5 s at the negative level, with the codec at 32 kHz as
// in the LPC vocoder firmware. The main LED is green during the positive half
// and red during the negative half. On a scope or voltmeter, a DC-coupled
// output holds each level for the whole 5 s; an AC-coupled one decays
// towards 0 V after each edge. The voltage of each half gives the output
// scale.
//
// The firmware never writes to flash.

#include "warps/drivers/codec.h"
#include "warps/drivers/leds.h"
#include "warps/drivers/system.h"
#include "warps/drivers/version.h"

using namespace warps;

namespace {

const int32_t kSampleRate = 32000;
const size_t kBlockSize = 20;
const uint32_t kHalfPeriod = 5 * kSampleRate;
const short kLevel = 16384;  // Half of full scale.

Codec codec;
Leds leds;
uint32_t position = 0;

void FillBuffer(Codec::Frame* input, Codec::Frame* output, size_t n) {
  (void)input;
  const bool positive = position < kHalfPeriod;
  leds.set_main(positive ? 0 : 255, positive ? 255 : 0, 0);
  leds.set_osc(0, 0);
  leds.Write();
  while (n--) {
    const short s = position < kHalfPeriod ? kLevel : -kLevel;
    output->l = s;
    output->r = s;
    ++output;
    position = (position + 1) % (2 * kHalfPeriod);
  }
}

}  // namespace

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
  if (!codec.Init(!version.revised(), kSampleRate)) {
    while (true) {
      leds.set_main(255, 0, 0);
      leds.set_osc(255, 0);
      leds.Write();
    }
  }
  codec.Start(kBlockSize, &FillBuffer);
  while (true) { }
}
