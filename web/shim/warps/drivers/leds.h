// Browser build: the LEDs. Write() publishes the colours for the page.

#ifndef WARPS_DRIVERS_LEDS_H_
#define WARPS_DRIVERS_LEDS_H_

#include "stmlib/stmlib.h"

namespace warps {

class Leds {
 public:
  Leds() { }
  ~Leds() { }

  void Init() { Clear(); }

  void set_main(uint8_t red, uint8_t green, uint8_t blue) {
    main_red_ = red;
    main_green_ = green;
    main_blue_ = blue;
  }

  void set_osc(uint8_t red, uint8_t green) {
    osc_red_ = red;
    osc_green_ = green;
  }

  void Clear() {
    set_main(0, 0, 0);
    set_osc(0, 0);
  }

  // 0xRRGGBB for the main LED, 0xRRGG00 for the oscillator LED.
  void Write() {
    main_ = (main_red_ << 16) | (main_green_ << 8) | main_blue_;
    osc_ = (osc_red_ << 16) | (osc_green_ << 8);
  }

  static uint32_t main() { return main_; }
  static uint32_t osc() { return osc_; }

 private:
  uint8_t main_red_;
  uint8_t main_green_;
  uint8_t main_blue_;
  uint8_t osc_red_;
  uint8_t osc_green_;
  static uint32_t main_;
  static uint32_t osc_;

  DISALLOW_COPY_AND_ASSIGN(Leds);
};

}  // namespace warps

#endif  // WARPS_DRIVERS_LEDS_H_
