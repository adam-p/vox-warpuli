// Copyright 2015 Emilie Gillet.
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
// Settings storage.

#ifndef WARPS_SETTINGS_H_
#define WARPS_SETTINGS_H_

#include "stmlib/stmlib.h"

namespace warps {
  
struct CalibrationData {
  float pitch_offset;
  float pitch_scale;
  float offset[4];
  // Unused since the normalization probe is held low (see CvScaler); kept
  // so that the stock firmware's saved calibration keeps its layout.
  float normalization_detection_threshold[2];
  uint8_t padding[28];
};

struct State {
  uint8_t carrier_shape;
  // The pitch follows the modulator's (Parameters::follow). In the stock
  // firmware's byte for its easter egg mode, keeping its layout so that its
  // saved calibration still loads.
  uint8_t follow;
  // Parameters::fm_ratio + 1, so that 0, which the 2 bytes of padding these
  // replace held, means none chosen yet (Ui's default).
  uint8_t fm_ratio_plus_one;
  uint8_t freeze_on_gate;  // Parameters::freeze_on_gate.
};

struct SettingsData {
  CalibrationData calibration_data; // 60 bytes
  State state;  // 4 bytes
};

class Settings {
 public:
  Settings() { }
  ~Settings() { }
  
  void Init();
  void Save();
  
  inline CalibrationData* mutable_calibration_data() {
    return &data_.calibration_data;
  }
  
  inline State* mutable_state() {
    return &data_.state;
  }

  inline const State& state() const {
    return data_.state;
  }
  
  // True when no calibration data has been found on flash sector 1, that is
  // to say when the module has just been flashed.
  inline bool freshly_baked() const {
    return freshly_baked_;
  }
  
 private:
  bool freshly_baked_;
  SettingsData data_;
  uint16_t version_token_;
  
  DISALLOW_COPY_AND_ASSIGN(Settings);
};

}  // namespace warps

#endif  // WARPS_SETTINGS_H_
