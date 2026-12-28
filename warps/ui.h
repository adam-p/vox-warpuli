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
// User interface

#ifndef WARPS_UI_H_
#define WARPS_UI_H_

#include "stmlib/stmlib.h"

#include "stmlib/ui/event_queue.h"

#include "warps/drivers/leds.h"
#include "warps/drivers/switches.h"

#include "warps/cv_scaler.h"

#include "warps/dsp/modulator.h"
#include "warps/parasites/dsp/modulator.h"

namespace warps {

class Settings;

enum UiMode {
  UI_MODE_NORMAL,
  UI_MODE_CALIBRATION_C1,
  UI_MODE_CALIBRATION_C3,
UI_MODE_CALIBRATION_ERROR,
  UI_MODE_PANIC
};

enum FactoryTestingCommand {
  FACTORY_TESTING_READ_POT,
  FACTORY_TESTING_READ_CV,
  FACTORY_TESTING_READ_GATE,
  FACTORY_TESTING_SET_BYPASS,
  FACTORY_TESTING_CALIBRATE
};

class Ui {
 public:
  Ui() { }
  ~Ui() { }
  
  // The two modulators share their memory (see warps.cc): only the running
  // feature mode's is touched.
  void Init(
      Settings* settings,
      CvScaler* cv_scaler,
      Modulator* modulator,
      parasites::Modulator* parasites_modulator);
  // The feature mode chosen, whose modulator the shell runs (see warps.cc).
  inline parasites::FeatureMode feature_mode() const { return feature_mode_; }
  // The shell has started feature_mode()'s modulator, or between two of
  // Parasites' modes has kept it: the settings go to it.
  void StartFeatureMode();
  void Poll();
  void DoEvents();
  void Panic() {
    mode_ = UI_MODE_PANIC;
  }
  
  uint8_t HandleFactoryTestingRequest(uint8_t command);
  
 private:
  void OnSwitchPressed(const stmlib::Event& e);
  void OnSwitchReleased(const stmlib::Event& e);

  void StartCalibration();
  void CalibrateC1();
  void CalibrateC3();

  void UpdateCarrierShape();
  void UpdateFollow();
  void UpdateFmRatio();
  void UpdateParasitesCarrierShape();
  inline bool vox_warpuli() const {
    return running_feature_mode_ == parasites::FEATURE_MODE_VOX_WARPULI;
  }
  // While the button is held: a knob turned past kBorrowMoved is borrowed
  // for its setting.
  void PollBorrowedKnobs(uint32_t now);
  // The main LED while a knob is borrowed: its setting.
  void ShowSetting(uint32_t now);
  // The LEDs in UI_MODE_NORMAL in Parasites' modes, as in Parasites.
  void PollParasites(uint32_t now);

  stmlib::EventQueue<16> queue_;

  Leds leds_;
  Switches switches_;

  Settings* settings_;
  CvScaler* cv_scaler_;
  Modulator* modulator_;
  parasites::Modulator* parasites_modulator_;

  parasites::FeatureMode feature_mode_;  // Chosen (see feature_mode()).
  parasites::FeatureMode running_feature_mode_;  // Since StartFeatureMode().
  // While the Algorithm knob is borrowed: the feature mode it points at,
  // chosen on release.
  int32_t feature_mode_choice_;
  uint8_t parasites_carrier_shape_;  // parasites::Parameters::carrier_shape.

  UiMode mode_;
  uint32_t press_time_;
  // The press started in UI_MODE_NORMAL as a tap, and may yet be a hold (or
  // in Parasites' modes, turn Algorithm).
  bool tap_pending_;
  // A tap's time, for a second one within kDoubleTap, and the freeze switch
  // before it, which a double tap or a hold puts back.
  bool tap_recent_;
  uint32_t last_tap_;
  bool freeze_before_tap_;
  uint8_t carrier_shape_;
  bool follow_;
  int32_t fm_ratio_;  // Parameters::fm_ratio.
  // The knobs' positions at the press; which knobs this hold has borrowed,
  // and the last one turned; whether a setting changed (saved on release).
  float press_pots_[LOCKED_POT_LAST];
  bool borrowed_[LOCKED_POT_LAST];
  LockedPot last_borrowed_;
  bool hold_borrowed_;  // This hold borrowed a knob (read on release).
  bool setting_changed_;
  uint32_t setting_flash_;  // When a setting last changed (clock ticks); 0: none.
  // The Timbre knob's position when it last moved, and when (clock ticks):
  // the main LED flashes as Timbre turns into its neutral position only
  // while the knob is moving, not on its CV.
  float timbre_pot_;
  uint32_t timbre_moved_;
  bool timbre_neutral_;
  int32_t chord_step_;  // Modulator::chord_step() at the last reading.
  uint32_t voicing_flash_;  // As neutral_flash_, for the chord's voicing.
  // The same for the Algorithm knob, which flashes it as it crosses the
  // middle of a zone: the zone (-1 in the freeze positions) and the position
  // in it from the middle at the last reading, and whether the next crossing
  // counts.
  float algorithm_pot_;
  uint32_t algorithm_moved_;
  int32_t algorithm_zone_;
  float algorithm_from_middle_;
  bool algorithm_armed_;
  uint32_t neutral_flash_;  // When the flash started; 0: none.

  // Parasites' colours: each feature mode's while choosing it (Parasites'
  // feature_mode_palette_), the Algorithm knob's in the Meta mode (stock's
  // palette_) and in the others (Parasites' freq_shifter_palette_).
  static const uint8_t feature_mode_palette_[10][3];
  static const uint8_t parasites_meta_palette_[10][3];
  static const uint8_t parasites_algorithm_palette_[10][3];

  DISALLOW_COPY_AND_ASSIGN(Ui);
};

}  // namespace warps

#endif  // WARPS_UI_H_
