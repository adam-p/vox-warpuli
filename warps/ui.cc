// Copyright 2014 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// User interface.

#include "warps/ui.h"

#include <algorithm>
#include <cmath>

#include "stmlib/system/system_clock.h"
#include "stmlib/dsp/units.h"

#include "warps/cv_scaler.h"

namespace warps {

using namespace std;
using namespace stmlib;

// The button: a press toggles the freeze switch at once, for playing it in time.
// A second press within kDoubleTap puts the switch back and toggles whether the
// pitch follows the modulator's. Held for kCarrierHold, it puts the switch back
// and steps the carrier; held for kCalibrationHold (with both Level CV jacks
// unpatched), starts calibration. In the clock's ticks (see Poll()): 250 ms, 1 s
// and 10 s.
const uint32_t kDoubleTap = 400;
const uint32_t kCarrierHold = 1600;
const uint32_t kCalibrationHold = 16000;

// The small LED's brightness, of 255, while the pitch follows the
// modulator's but the pitch tracker hears none.
const uint8_t kUntrackedBrightness = 32;

// The main LED goes dark for kNeutralFlash as Timbre turns into the voice
// model's neutral position (Modulator::timbre_neutral()), if the Timbre knob
// moved by kTimbreMoved within the last kTimbreMoving, so that a CV moving
// Timbre does not flash it; not before kNeutralFlashFrom, while the knobs'
// filters settle after power-up. In the clock's ticks: 100 ms, 500 ms, 1 s.
const uint32_t kNeutralFlash = 160;
const uint32_t kTimbreMoving = 800;
const uint32_t kNeutralFlashFrom = 1600;
const float kTimbreMoved = 0.003f;

void Ui::Init(Settings* settings, CvScaler* cv_scaler, Modulator* modulator) {
  leds_.Init();
  switches_.Init();

  mode_ = UI_MODE_NORMAL;
  settings_ = settings;
  cv_scaler_ = cv_scaler;
  modulator_ = modulator;
  tap_pending_ = false;
  tap_recent_ = false;
  last_tap_ = 0;
  freeze_before_tap_ = false;
  modulator_->mutable_parameters()->freeze_switch = false;
  timbre_pot_ = 0.0f;
  timbre_moved_ = 0;
  timbre_neutral_ = false;
  neutral_flash_ = 0;

  carrier_shape_ = settings_->state().carrier_shape;
  UpdateCarrierShape();
  follow_ = settings_->state().follow != 0;
  UpdateFollow();
}

void Ui::UpdateCarrierShape() {
  modulator_->mutable_parameters()->carrier_shape = carrier_shape_;
  settings_->mutable_state()->carrier_shape = carrier_shape_;
}

void Ui::UpdateFollow() {
  modulator_->mutable_parameters()->follow = follow_;
  settings_->mutable_state()->follow = follow_ ? 1 : 0;
}

void Ui::Poll() {
  // Called at 1.6kHz instead of 1kHz, so the "milliseconds" clock actually runs
  // 1.6x faster. Not a big deal since it is used only for controlling LED
  // blinking rate and detecting long button presses.
  system_clock.Tick();
  switches_.Debounce();
  if (switches_.just_pressed(0)) {
    queue_.AddEvent(CONTROL_SWITCH, 0, 0);
    press_time_ = system_clock.milliseconds();
  }
  
  if (switches_.pressed(0) && press_time_) {
    if (tap_pending_ && (system_clock.milliseconds() - press_time_) >= kCarrierHold) {
      queue_.AddEvent(CONTROL_SWITCH, 2, 0);
      tap_pending_ = false;
    }
    if (cv_scaler_->ready_for_calibration() && (system_clock.milliseconds() - press_time_) >= kCalibrationHold) {
      queue_.AddEvent(CONTROL_SWITCH, 1, 0);
      press_time_ = 0;
    }
  }
  
  if (switches_.released(0) && press_time_) {
    queue_.AddEvent(
        CONTROL_SWITCH,
        0,
        system_clock.milliseconds() - press_time_ + 1);
  }
  
  bool blink = (system_clock.milliseconds() & 127) > 64;
  switch (mode_) {
    case UI_MODE_NORMAL:
      {
        // Main LED: blue when the knob freezes, otherwise the voice model's
        // colour, some with the variation: the vocoder green, dimming as the
        // ring modulation rises; the channel vocoder orange; the choir magenta;
        // the chords yellow; the formant filter white; the whisper cyan,
        // brightening as its comb makes it pitched. The freeze switch pulses it.
        // Dark for a moment as the Timbre knob turns Timbre into its neutral
        // position (see kNeutralFlash).
        const Parameters& p = modulator_->parameters();
        const uint32_t now = system_clock.milliseconds();
        const float timbre_pot = cv_scaler_->timbre_pot();
        if (fabsf(timbre_pot - timbre_pot_) > kTimbreMoved) {
          timbre_pot_ = timbre_pot;
          timbre_moved_ = now;
        }
        const bool neutral = modulator_->timbre_neutral();
        if (neutral && !timbre_neutral_ && now - timbre_moved_ < kTimbreMoving &&
            now >= kNeutralFlashFrom) {
          neutral_flash_ = now;
        }
        timbre_neutral_ = neutral;
        uint8_t variation = static_cast<uint8_t>(255.0f * p.variation);
        const uint8_t shift = p.freeze_switch && (now & 1023) < 512 ? 2 : 0;
        auto set_main = [&](uint8_t r, uint8_t g, uint8_t b) {
          leds_.set_main(r >> shift, g >> shift, b >> shift);
        };
        if (neutral_flash_ && now - neutral_flash_ < kNeutralFlash) {
          leds_.set_main(0, 0, 0);
        } else if (p.freeze) {
          set_main(0, 0, 255);
        } else {
          switch (p.voice_model) {
            case VOICE_MODEL_VOCODER:
              set_main(0, 255 - variation * 3 / 4, 0);
              break;
            case VOICE_MODEL_CHANNEL_VOCODER:
              set_main(255, 80, 0);
              break;
            case VOICE_MODEL_CHOIR:
              set_main(255, 0, 255);
              break;
            case VOICE_MODEL_CHORDS:
              set_main(255, 200, 0);
              break;
            case VOICE_MODEL_FORMANT_FILTER:
              set_main(255, 255, 255);
              break;
            case VOICE_MODEL_WHISPER:
              {
                // Brightening with the comb, clockwise of the noon band
                // (0.54, 138 of 255).
                const uint8_t comb = variation > 138 ? (variation - 138) * 255 / 117 : 0;
                set_main(0, 64 + comb * 3 / 4, 64 + comb * 3 / 4);
              }
              break;
          }
        }
        // Small LED: the carrier, off for the external, green for the saw,
        // yellow for the swarm, red for the noise; dimmed while the pitch
        // follows the modulator's and the pitch tracker hears none.
        uint8_t brightness = follow_ && !modulator_->tracking()
            ? kUntrackedBrightness : 255;
        leds_.set_osc(
            carrier_shape_ >= CARRIER_SHAPE_SWARM ? brightness : 0,
            carrier_shape_ == CARRIER_SHAPE_SAW ||
                carrier_shape_ == CARRIER_SHAPE_SWARM ? brightness : 0);
      }
      break;
    
    case UI_MODE_CALIBRATION_C1:
      leds_.set_main(0, blink ? 255 : 0, blink ? 64 : 0);
      leds_.set_osc(blink ? 255 : 0, blink ? 255 : 0);
      break;

    case UI_MODE_CALIBRATION_C3:
      leds_.set_main(blink ? 255 : 0, 0, blink ? 32 : 0);
      leds_.set_osc(blink ? 255 : 0, 0);
      break;

case UI_MODE_PANIC:
    case UI_MODE_CALIBRATION_ERROR:
      leds_.set_osc(blink ? 255 : 0, 0);
      leds_.set_main(blink ? 255 : 0, 0, 0);
      break;
  }
  
  if (modulator_->bypass()) {
    uint16_t red = system_clock.milliseconds() & 4095;
    uint16_t green = (system_clock.milliseconds() + 1333) & 4095;
    uint16_t blue = (system_clock.milliseconds() + 2667) & 4095;
    green = green < 2048 ? green : 4095 - green;
    red = red < 2048 ? red : 4095 - red;
    blue = blue < 2048 ? blue : 4095 - blue;
    leds_.set_osc(255, 255);
    leds_.set_main(red >> 3, green >> 3, blue >> 3);
  }
  leds_.Write();
}

void Ui::OnSwitchPressed(const Event& e) {
  switch (e.control_id) {
    case 0:
      switch (mode_) {
        case UI_MODE_CALIBRATION_C1:
          CalibrateC1();
          break;
        case UI_MODE_CALIBRATION_C3:
          CalibrateC3();
          break;
default:
          {
            Parameters* p = modulator_->mutable_parameters();
            const uint32_t now = system_clock.milliseconds();
            if (tap_recent_ && now - last_tap_ < kDoubleTap) {
              p->freeze_switch = freeze_before_tap_;
              follow_ = !follow_;
              UpdateFollow();
              settings_->Save();
              tap_recent_ = false;
              tap_pending_ = false;
            } else {
              freeze_before_tap_ = p->freeze_switch;
              p->freeze_switch = !p->freeze_switch;
              last_tap_ = now;
              tap_recent_ = true;
              tap_pending_ = true;
            }
          }
          break;
      }
      break;

    case 2:
      modulator_->mutable_parameters()->freeze_switch = freeze_before_tap_;
      tap_recent_ = false;
      carrier_shape_ = (carrier_shape_ + 1) & 3;
      UpdateCarrierShape();
      settings_->Save();
      break;

    case 1:
      tap_pending_ = false;
      StartCalibration();
      break;

default:
      break;
  }
}

void Ui::OnSwitchReleased(const Event& e) {
  tap_pending_ = false;
}

void Ui::StartCalibration() {
  mode_ = UI_MODE_CALIBRATION_C1;
}

void Ui::CalibrateC1() {
  cv_scaler_->CalibrateC1();
  cv_scaler_->CalibrateOffsets();
  mode_ = UI_MODE_CALIBRATION_C3;
}

void Ui::CalibrateC3() {
  if (cv_scaler_->CalibrateC3()) {
    settings_->Save();
    mode_ = UI_MODE_NORMAL;
  } else {
    mode_ = UI_MODE_CALIBRATION_ERROR;
  }
}

void Ui::DoEvents() {
  while (queue_.available()) {
    Event e = queue_.PullEvent();
    if (e.control_type == CONTROL_SWITCH) {
      if (e.data == 0) {
        OnSwitchPressed(e);
      } else {
        OnSwitchReleased(e);
      }
    }
  }
  if (mode_ == UI_MODE_CALIBRATION_ERROR) {
    if (queue_.idle_time() > 6000) {
      mode_ = UI_MODE_NORMAL;
    }
  } else {
    if (queue_.idle_time() > 1000) {
      queue_.Touch();
    }
  }
}

uint8_t Ui::HandleFactoryTestingRequest(uint8_t command) {
  uint8_t argument = command & 0x1f;
  command = command >> 5;
  uint8_t reply = 0;
  switch (command) {
    case FACTORY_TESTING_READ_POT:
    case FACTORY_TESTING_READ_CV:
      reply = cv_scaler_->adc_value(argument);
      break;
      
case FACTORY_TESTING_READ_GATE:
      return switches_.pressed(argument);
      break;
      
    case FACTORY_TESTING_SET_BYPASS:
      modulator_->set_bypass(argument);
      break;
      
    case FACTORY_TESTING_CALIBRATE:
      {
        switch (argument) {
          case 0:
            StartCalibration();
            break;
            
          case 1:
            CalibrateC1();
            break;
            
          case 2:
            CalibrateC3();
            break;
            
          case 5:
            // The end of the factory procedure: the carrier back to the
            // external one.
            carrier_shape_ = 0;
            UpdateCarrierShape();
            break;
        }
      }
      break;
  }
  return reply;
}

}  // namespace warps
