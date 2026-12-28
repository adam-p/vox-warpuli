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
// pitch follows the modulator's. Released after kCarrierHold, it puts the switch
// back and steps the carrier; held for kCalibrationHold (with both Level CV jacks
// unpatched), starts calibration. In the clock's ticks (see Poll()): 250 ms, 1 s
// and 4.9 s, Parasites' calibration hold, so that it is the same in every
// feature mode and in Parasites.
//
// Held, it borrows the Algorithm and Timbre knobs: their parameters stay as
// they were at the press. Turned past kBorrowMoved, a knob sets its setting
// instead, and the hold neither steps the carrier nor starts calibration, and
// puts the freeze switch back: Timbre the FM carrier's ratio (kFmRatios, in
// kNumFmRatios equal steps), Algorithm the feature mode (Parasites' modes,
// with vox-warpuli in place of its Vocoder: kNumFeatureModes stops on the
// knob, after stock's correction of the knob's taper, as in Parasites),
// chosen on release; each step taken kSettingHysteresis past its edge. On
// release, both knobs' parameters follow the knobs again at once, from
// wherever they were turned to: a zone or Timbre jumps rather than waiting
// for the knob to come back to it.
//
// In Parasites' modes, as in Parasites: released without turning Algorithm,
// it steps the carrier (external, then three shapes of the internal
// oscillator); held and turning Algorithm, it chooses the feature mode as
// above; held for kCalibrationHold, it starts calibration as above.
const uint32_t kDoubleTap = 400;
const uint32_t kCarrierHold = 1600;
const uint32_t kCalibrationHold = 7800;
const float kBorrowMoved = 0.02f;
const float kSettingHysteresis = 0.02f;
// The FM carrier's ratio until one is chosen: x2.
const int32_t kDefaultFmRatio = 5;
const int32_t kNumFeatureModes = parasites::FEATURE_MODE_META + 1;
// The main LED goes dark for kSettingFlash as a setting changes.
const uint32_t kSettingFlash = 160;  // 100 ms.

// The small LED's brightness, of 255, while the pitch follows the
// modulator's but the pitch tracker hears none.
const uint8_t kUntrackedBrightness = 32;

// The main LED goes dark for kNeutralFlash as the Timbre knob turns into the
// voice model's neutral position (Modulator::timbre_neutral()), the knob's
// own, without Timbre's CV, so that it flashes at the same place whatever
// the CV ("CV should be ignored for the flash indicator", Adam, 2026-11-23);
// only if the knob moved by kKnobMoved within the last kKnobMoving, so
// that a CV moving Timbre does not flash it; not before kNeutralFlashFrom,
// while the knobs' filters settle after power-up. In the clock's ticks:
// 100 ms, 500 ms, 1 s.
const uint32_t kNeutralFlash = 160;
const uint32_t kKnobMoving = 800;
const uint32_t kNeutralFlashFrom = 1600;
const float kKnobMoved = 0.003f;

// The same flash as the Algorithm knob crosses the middle of a voice model's
// zone, where the formant shift is none (Adam, 2026-12-20), with no dead zone
// there: the knob's own reading (CvScaler::AlgorithmZonePosition()), never
// the Algorithm CV, and only while the knob moves, as for Timbre. Not in the
// freeze positions, nor while the button is held (holding it and turning
// Algorithm changes a setting), nor while the freeze switch is on (the
// position in the zone is then the place in the held voice, not the formant
// shift). A crossing is the position in the zone passing 0.5 between two
// readings in the same zone, found on the unfiltered reading
// (algorithm_pot_raw()) so that it does not lag the knob by the filter's time
// constant (about 24 ms) in the direction of travel; whether the knob is
// moving is judged on the filtered one. After a crossing, the position must
// get kAlgorithmRearm (of a zone, about 2.5 degrees of the knob) from the
// middle before the next one counts, so that the knob's noise at the middle
// does not flash it again.
const float kAlgorithmRearm = 0.05f;

/* static */
const uint8_t Ui::feature_mode_palette_[10][3] = {
  { 255, 64, 0 },
  { 0, 192, 64 },
  { 255, 0, 64 },
  { 0, 255, 192 },
  { 64, 255, 0 },
  { 0, 0, 255 },
  { 255, 255, 0 },
  { 255, 0, 255 },
  { 0, 255, 192 },
  { 255, 0, 0 },
};

/* static */
const uint8_t Ui::parasites_meta_palette_[10][3] = {
  { 0, 192, 64 },
  { 64, 255, 0 },
  { 255, 255, 0 },
  { 255, 64, 0 },
  { 255, 0, 0 },
  { 255, 0, 64 },
  { 255, 0, 255 },
  { 0, 0, 255 },
  { 0, 255, 192 },
  { 0, 255, 192 },
};

/* static */
const uint8_t Ui::parasites_algorithm_palette_[10][3] = {
  { 0, 0, 64 },
  { 0, 0, 255 },
  { 0, 255, 192 },
  { 0, 192, 64 },
  { 64, 255, 0 },
  { 255, 255, 0 },
  { 255, 192, 0 },
  { 255, 64, 0 },
  { 255, 0, 0 },
  { 255, 0, 0 },
};

void Ui::Init(
    Settings* settings,
    CvScaler* cv_scaler,
    Modulator* modulator,
    parasites::Modulator* parasites_modulator) {
  leds_.Init();
  switches_.Init();

  mode_ = UI_MODE_NORMAL;
  settings_ = settings;
  cv_scaler_ = cv_scaler;
  modulator_ = modulator;
  parasites_modulator_ = parasites_modulator;
  tap_pending_ = false;
  tap_recent_ = false;
  last_tap_ = 0;
  freeze_before_tap_ = false;
  timbre_pot_ = 0.0f;
  timbre_moved_ = 0;
  timbre_neutral_ = false;
  chord_step_ = -1;
  voicing_flash_ = 0;
  algorithm_pot_ = 0.0f;
  algorithm_moved_ = 0;
  algorithm_zone_ = -1;
  algorithm_from_middle_ = 0.0f;
  algorithm_armed_ = true;
  neutral_flash_ = 0;

  for (int32_t i = 0; i < LOCKED_POT_LAST; ++i) {
    press_pots_[i] = 0.0f;
    borrowed_[i] = false;
  }
  last_borrowed_ = LOCKED_POT_TIMBRE;
  hold_borrowed_ = false;
  setting_changed_ = false;
  setting_flash_ = 0;

  carrier_shape_ = settings_->state().carrier_shape;
  if (carrier_shape_ > CARRIER_SHAPE_FM) {
    carrier_shape_ = CARRIER_SHAPE_SAW;
  }
  follow_ = settings_->state().follow != 0;
  const uint8_t fm_ratio_plus_one = settings_->state().fm_ratio_plus_one;
  fm_ratio_ = fm_ratio_plus_one && fm_ratio_plus_one <= kNumFmRatios
      ? fm_ratio_plus_one - 1 : kDefaultFmRatio;
  parasites_carrier_shape_ = settings_->state().parasites_carrier_shape & 3;
  const uint8_t feature_mode_plus_one = settings_->state().feature_mode_plus_one;
  feature_mode_ = feature_mode_plus_one && feature_mode_plus_one <= kNumFeatureModes
      ? static_cast<parasites::FeatureMode>(feature_mode_plus_one - 1)
      : parasites::FEATURE_MODE_VOX_WARPULI;
  running_feature_mode_ = feature_mode_;
  feature_mode_choice_ = feature_mode_;
}

void Ui::StartFeatureMode() {
  running_feature_mode_ = feature_mode_;
  if (vox_warpuli()) {
    tap_pending_ = false;
    tap_recent_ = false;
    modulator_->mutable_parameters()->freeze_switch = false;
    UpdateCarrierShape();
    UpdateFollow();
    UpdateFmRatio();
  } else {
    parasites_modulator_->set_feature_mode(feature_mode_);
    UpdateParasitesCarrierShape();
  }
}

void Ui::UpdateParasitesCarrierShape() {
  parasites_modulator_->mutable_parameters()->carrier_shape = parasites_carrier_shape_;
  settings_->mutable_state()->parasites_carrier_shape = parasites_carrier_shape_;
}

void Ui::UpdateCarrierShape() {
  modulator_->mutable_parameters()->carrier_shape = carrier_shape_;
  settings_->mutable_state()->carrier_shape = carrier_shape_;
}

void Ui::UpdateFollow() {
  modulator_->mutable_parameters()->follow = follow_;
  settings_->mutable_state()->follow = follow_ ? 1 : 0;
}

void Ui::UpdateFmRatio() {
  modulator_->mutable_parameters()->fm_ratio = fm_ratio_;
  settings_->mutable_state()->fm_ratio_plus_one = static_cast<uint8_t>(fm_ratio_ + 1);
}

void Ui::PollBorrowedKnobs(uint32_t now) {
  const float pots[LOCKED_POT_LAST] = { cv_scaler_->algorithm_pot(), cv_scaler_->timbre_pot() };
  for (int32_t i = 0; i < LOCKED_POT_LAST; ++i) {
    if (i == LOCKED_POT_TIMBRE && !vox_warpuli()) {
      continue;
    }
    if (!borrowed_[i] && fabsf(pots[i] - press_pots_[i]) > kBorrowMoved) {
      borrowed_[i] = true;
      if (!hold_borrowed_ && tap_pending_ && vox_warpuli()) {
        modulator_->mutable_parameters()->freeze_switch = freeze_before_tap_;
      }
      hold_borrowed_ = true;
      tap_pending_ = false;
      tap_recent_ = false;
    }
    if (!borrowed_[i]) {
      continue;
    }
    if (i == LOCKED_POT_TIMBRE) {
      // The step the knob is in, unless within kSettingHysteresis of the
      // current step's edges.
      const float step = 1.0f / kNumFmRatios;
      const float low = fm_ratio_ * step - kSettingHysteresis;
      const float high = (fm_ratio_ + 1) * step + kSettingHysteresis;
      if (pots[i] < low || pots[i] > high) {
        int32_t ratio = static_cast<int32_t>(pots[i] * kNumFmRatios);
        CONSTRAIN(ratio, 0, kNumFmRatios - 1);
        if (ratio != fm_ratio_) {
          fm_ratio_ = ratio;
          UpdateFmRatio();
          setting_changed_ = true;
          setting_flash_ = now;
        }
      }
    } else {
      // The stop the knob is nearest, unless within kSettingHysteresis (of
      // the knob) of the current choice's edges.
      const float stops = static_cast<float>(kNumFeatureModes - 1);
      const float position = cv_scaler_->UnwrapPot(pots[i]) * stops;
      const float hysteresis = kSettingHysteresis * stops;
      if (position < feature_mode_choice_ - 0.5f - hysteresis ||
          position > feature_mode_choice_ + 0.5f + hysteresis) {
        int32_t choice = static_cast<int32_t>(position + 0.5f);
        CONSTRAIN(choice, 0, kNumFeatureModes - 1);
        if (choice != feature_mode_choice_) {
          feature_mode_choice_ = choice;
          setting_flash_ = now;
        }
      }
    }
    if (fabsf(pots[i] - press_pots_[i]) > kBorrowMoved) {
      last_borrowed_ = static_cast<LockedPot>(i);
      press_pots_[i] = pots[i];
    }
  }
}

void Ui::ShowSetting(uint32_t now) {
  if (setting_flash_ && now - setting_flash_ < kSettingFlash) {
    leds_.set_main(0, 0, 0);
  } else if (last_borrowed_ == LOCKED_POT_ALGORITHM) {
    // The feature mode's colour, pulsing, as in Parasites.
    const int32_t ramp = now & 127;
    const int32_t pulse = (now & 255) < 128 ? 127 + ramp : 255 - ramp;
    const uint8_t* c = feature_mode_palette_[feature_mode_choice_];
    leds_.set_main((c[0] * pulse) >> 8, (c[1] * pulse) >> 8, (c[2] * pulse) >> 8);
  } else {
    // The ratio: round the colour wheel from red at x0.5 to magenta at x5.
    static const uint8_t kRatioColours[kNumFmRatios][3] = {
      { 255, 0, 0 }, { 255, 100, 0 }, { 255, 200, 0 }, { 150, 255, 0 }, { 0, 255, 0 },
      { 0, 255, 150 }, { 0, 255, 255 }, { 0, 120, 255 }, { 0, 0, 255 }, { 150, 0, 255 },
      { 255, 0, 255 } };
    const uint8_t* c = kRatioColours[fm_ratio_];
    leds_.set_main(c[0], c[1], c[2]);
  }
}

void Ui::PollParasites(uint32_t now) {
  if (hold_borrowed_ && switches_.pressed(0)) {
    ShowSetting(now);
  } else {
    // Main LED: the Algorithm parameter, through the mode's palette.
    const parasites::Parameters& p = parasites_modulator_->parameters();
    const bool meta = running_feature_mode_ == parasites::FEATURE_MODE_META;
    float zone = meta ? p.modulation_algorithm : p.raw_algorithm;
    const uint8_t (*palette)[3] = meta
        ? parasites_meta_palette_ : parasites_algorithm_palette_;
    zone *= 8.0f;
    MAKE_INTEGRAL_FRACTIONAL(zone);
    int32_t zone_fractional_i = static_cast<int32_t>(zone_fractional * 256.0f);
    uint8_t rgb[3];
    for (int32_t i = 0; i < 3; ++i) {
      int32_t a = palette[zone_integral][i];
      int32_t b = palette[zone_integral + 1][i];
      rgb[i] = a + ((b - a) * zone_fractional_i >> 8);
    }
    leds_.set_main(rgb[0], rgb[1], rgb[2]);
  }
  // Small LED: the carrier, off for the external, then green, yellow and red.
  leds_.set_osc(
      parasites_carrier_shape_ >= 2 ? 255 : 0,
      parasites_carrier_shape_ > 0 && parasites_carrier_shape_ <= 2 ? 255 : 0);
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
    if (mode_ == UI_MODE_NORMAL) {
      press_pots_[LOCKED_POT_ALGORITHM] = cv_scaler_->algorithm_pot();
      press_pots_[LOCKED_POT_TIMBRE] = cv_scaler_->timbre_pot();
      for (int32_t i = 0; i < LOCKED_POT_LAST; ++i) {
        borrowed_[i] = false;
        cv_scaler_->Lock(static_cast<LockedPot>(i));
      }
      hold_borrowed_ = false;
      setting_changed_ = false;
      feature_mode_choice_ = feature_mode_;
    }
  }

  if (switches_.pressed(0) && press_time_) {
    if (mode_ == UI_MODE_NORMAL) {
      PollBorrowedKnobs(system_clock.milliseconds());
    }
    if (!hold_borrowed_ && cv_scaler_->ready_for_calibration() &&
        (system_clock.milliseconds() - press_time_) >= kCalibrationHold) {
      queue_.AddEvent(CONTROL_SWITCH, 1, 0);
      press_time_ = 0;
    }
  }

  if (switches_.released(0)) {
    for (int32_t i = 0; i < LOCKED_POT_LAST; ++i) {
      cv_scaler_->Unlock(static_cast<LockedPot>(i));
      borrowed_[i] = false;
    }
    if (press_time_) {
      queue_.AddEvent(
          CONTROL_SWITCH,
          0,
          system_clock.milliseconds() - press_time_ + 1);
    }
  }
  
  bool blink = (system_clock.milliseconds() & 127) > 64;
  switch (mode_) {
    case UI_MODE_NORMAL:
      if (!vox_warpuli()) {
        PollParasites(system_clock.milliseconds());
        break;
      }
      {
        // Main LED: blue when the knob freezes, otherwise the voice model's
        // colour, the same whatever Timbre: the vocoder green; the channel
        // vocoder orange; the choir magenta; the chords yellow; the formant
        // filter white; the whisper cyan. The freeze switch pulses it.
        // Dark for a moment as the Timbre knob turns Timbre into its neutral
        // position (see kNeutralFlash) or to another chord (blue for another
        // voicing of the chord), and as the Algorithm knob crosses the middle
        // of a zone (see kAlgorithmRearm).
        const Parameters& p = modulator_->parameters();
        const uint32_t now = system_clock.milliseconds();
        const float timbre_pot = cv_scaler_->timbre_pot();
        if (fabsf(timbre_pot - timbre_pot_) > kKnobMoved) {
          timbre_pot_ = timbre_pot;
          timbre_moved_ = now;
        }
        const bool neutral = modulator_->timbre_neutral(timbre_pot);
        if (neutral && !timbre_neutral_ && now - timbre_moved_ < kKnobMoving &&
            now >= kNeutralFlashFrom) {
          neutral_flash_ = now;
        }
        timbre_neutral_ = neutral;
        // In the chords zone: dark as the knob changes the chord, blue as it
        // changes only the voicing; only while the Timbre knob moves, so that
        // a CV alone does not flash it.
        const int32_t step = modulator_->chord_step();
        if (step != chord_step_ && step >= 0 && chord_step_ >= 0 &&
            now - timbre_moved_ < kKnobMoving && now >= kNeutralFlashFrom) {
          if (Chords::StepChord(step) != Chords::StepChord(chord_step_)) {
            neutral_flash_ = now;
          } else {
            voicing_flash_ = now;
          }
        }
        chord_step_ = step;
        const float algorithm_pot = cv_scaler_->algorithm_pot();
        if (fabsf(algorithm_pot - algorithm_pot_) > kKnobMoved) {
          algorithm_pot_ = algorithm_pot;
          algorithm_moved_ = now;
        }
        int32_t zone;
        float position;
        if (cv_scaler_->AlgorithmZonePosition(
                cv_scaler_->algorithm_pot_raw(), &zone, &position)) {
          const float from_middle = position - 0.5f;
          const bool crossed = algorithm_armed_ && zone == algorithm_zone_ &&
              (from_middle < 0.0f) != (algorithm_from_middle_ < 0.0f);
          if (crossed) {
            algorithm_armed_ = false;
            if (now - algorithm_moved_ < kKnobMoving &&
                now >= kNeutralFlashFrom && !switches_.pressed(0) &&
                !p.freeze_switch) {
              neutral_flash_ = now;
            }
          }
          if (fabsf(from_middle) > kAlgorithmRearm) {
            algorithm_armed_ = true;
          }
          algorithm_zone_ = zone;
          algorithm_from_middle_ = from_middle;
        } else {
          algorithm_zone_ = -1;
        }
        const uint8_t shift = p.freeze_switch && (now & 1023) < 512 ? 2 : 0;
        auto set_main = [&](uint8_t r, uint8_t g, uint8_t b) {
          leds_.set_main(r >> shift, g >> shift, b >> shift);
        };
        if (hold_borrowed_ && switches_.pressed(0)) {
          ShowSetting(now);
        } else if (neutral_flash_ && now - neutral_flash_ < kNeutralFlash) {
          leds_.set_main(0, 0, 0);
        } else if (voicing_flash_ && now - voicing_flash_ < kNeutralFlash) {
          leds_.set_main(0, 0, 255);
        } else if (p.freeze) {
          set_main(0, 0, 255);
        } else {
          switch (p.voice_model) {
            case VOICE_MODEL_VOCODER:
              set_main(0, 255, 0);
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
              set_main(0, 255, 255);
              break;
          }
        }
        // Small LED: the carrier, off for the external, green for the saw,
        // yellow for the swarm, red for the noise, amber for the FM; dimmed
        // while the pitch follows the modulator's and the pitch tracker hears
        // none.
        uint8_t brightness = follow_ && !modulator_->tracking()
            ? kUntrackedBrightness : 255;
        switch (carrier_shape_) {
          case CARRIER_SHAPE_SAW: leds_.set_osc(0, brightness); break;
          case CARRIER_SHAPE_SWARM: leds_.set_osc(brightness, brightness); break;
          case CARRIER_SHAPE_NOISE: leds_.set_osc(brightness, 0); break;
          case CARRIER_SHAPE_FM: leds_.set_osc(brightness, brightness >> 2); break;
          default: leds_.set_osc(0, 0); break;
        }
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
  
  if (vox_warpuli() ? modulator_->bypass() : parasites_modulator_->bypass()) {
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
          if (vox_warpuli()) {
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
          } else {
            tap_pending_ = true;
          }
          break;
      }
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
  if (hold_borrowed_) {
    if (feature_mode_choice_ != feature_mode_) {
      // The shell starts it (see warps.cc).
      feature_mode_ = static_cast<parasites::FeatureMode>(feature_mode_choice_);
      settings_->mutable_state()->feature_mode_plus_one =
          static_cast<uint8_t>(feature_mode_ + 1);
      setting_changed_ = true;
    }
    if (setting_changed_) {
      settings_->Save();
    }
  } else if (!vox_warpuli()) {
    if (tap_pending_) {
      parasites_carrier_shape_ = (parasites_carrier_shape_ + 1) & 3;
      UpdateParasitesCarrierShape();
      settings_->Save();
    }
  } else if (tap_pending_ && static_cast<uint32_t>(e.data - 1) >= kCarrierHold) {
    // A hold: the freeze switch back, and the next carrier.
    modulator_->mutable_parameters()->freeze_switch = freeze_before_tap_;
    tap_recent_ = false;
    carrier_shape_ = (carrier_shape_ + 1) % (CARRIER_SHAPE_FM + 1);
    UpdateCarrierShape();
    settings_->Save();
  }
  tap_pending_ = false;
}

void Ui::StartCalibration() {
  cv_scaler_->StartCalibration();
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
      if (vox_warpuli()) {
        modulator_->set_bypass(argument);
      } else {
        parasites_modulator_->set_bypass(argument);
      }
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
            if (vox_warpuli()) {
              carrier_shape_ = 0;
              UpdateCarrierShape();
            } else {
              parasites_carrier_shape_ = 0;
              UpdateParasitesCarrierShape();
            }
            break;
        }
      }
      break;
  }
  return reply;
}

}  // namespace warps
