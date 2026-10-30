// Browser build: the button, debounced as switches.cc does, from the state
// the page set with set_pressed().

#ifndef WARPS_DRIVERS_SWITCHES_H_
#define WARPS_DRIVERS_SWITCHES_H_

#include "stmlib/stmlib.h"

namespace warps {

const uint8_t kNumSwitches = 1;

class Switches {
 public:
  Switches() { }
  ~Switches() { }

  void Init() { switch_state_[0] = 0xff; }

  // The pin reads high when the button is up.
  void Debounce() {
    switch_state_[0] = (switch_state_[0] << 1) | (pressed_ ? 0 : 1);
  }

  inline bool released(uint8_t index) const {
    return switch_state_[index] == 0x7f;
  }

  inline bool just_pressed(uint8_t index) const {
    return switch_state_[index] == 0x80;
  }

  inline bool pressed(uint8_t index) const {
    return switch_state_[index] == 0x00;
  }

  inline bool pressed_immediate(uint8_t index) const {
    return pressed_;
  }

  static void set_pressed(bool pressed) { pressed_ = pressed; }

 private:
  uint8_t switch_state_[kNumSwitches];
  static bool pressed_;

  DISALLOW_COPY_AND_ASSIGN(Switches);
};

}  // namespace warps

#endif  // WARPS_DRIVERS_SWITCHES_H_
