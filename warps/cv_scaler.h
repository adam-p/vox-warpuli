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
// CV scaler.

#ifndef WARPS_CV_SCALER_H_
#define WARPS_CV_SCALER_H_

#include "stmlib/stmlib.h"

#include "warps/drivers/adc.h"
#include "warps/drivers/codec.h"
#include "warps/drivers/normalization_probe.h"

#include "warps/dsp/parameters.h"
#include "warps/parasites/dsp/parameters.h"
#include "warps/settings.h"

namespace warps {

// Stock's, for Parasites' modes (see CvScaler::ReadParasites()): whether the
// normalization probe's noise shows up in a jack, which it does when nothing
// is patched there.
class NormalizationDetector {
 public:
  NormalizationDetector() { }
  ~NormalizationDetector() { }

  void Init(float lp_coefficient, float threshold) {
    score_ = 0.0f;
    state_ = false;
    threshold_ = threshold;
    lp_coefficient_ = lp_coefficient;
  }

  void Process(float x, float y) {
    // x is supposed to be centered!
    score_ += lp_coefficient_ * (x * y - score_);

    float hysteresis = state_ ? -0.05f * threshold_ : 0.0f;
    state_ = score_ >= (threshold_ + hysteresis);
  }

  inline bool normalized() const { return state_; }

 private:
  float score_;
  float lp_coefficient_;
  float threshold_;
  bool state_;

  DISALLOW_COPY_AND_ASSIGN(NormalizationDetector);
};

// The knobs that the button's hold can borrow (see Ui): their parameters keep
// their value while locked.
enum LockedPot {
  LOCKED_POT_ALGORITHM,
  LOCKED_POT_TIMBRE,
  LOCKED_POT_LAST
};

class CvScaler {
 public:
  CvScaler() { }
  ~CvScaler() { }
  
  void Init(CalibrationData* calibration_data);
  void Read(Parameters* parameters);

  // Parasites' modes. They detect the unpatched jacks as stock does, by
  // toggling the normalization probe at random each block; vox-warpuli holds
  // it low. StartParasites() before the first ReadParasites(),
  // StopParasites() after the last.
  void StartParasites();
  void StopParasites();
  void ReadParasites(parasites::Parameters* parameters);
  // Silences an audio input with nothing patched, as stock does.
  void DetectAudioNormalization(Codec::Frame* in, size_t size);
  // Stock's correction of the knobs' taper.
  float UnwrapPot(float x) const;

  // As stock: the normalization probe held low in Parasites' modes until
  // CalibrateC3(), so that CalibrateOffsets() reads the unpatched Level CV
  // jacks at 0 V.
  void StartCalibration() {
    normalization_probe_enabled_ = false;
  }

  void CalibrateC1() {
    cv_c1_ = adc_.float_value(ADC_LEVEL_1_CV);
  }

  void CalibrateOffsets() {
    for (size_t i = 1; i < 4; ++i) {
      calibration_data_->offset[i] = adc_.float_value(i);
    }
  }
  
  bool CalibrateC3() {
    float c3 = adc_.float_value(ADC_LEVEL_1_CV); // 0.5818181818181818
    float c1 = cv_c1_; // 0.8
    float delta = c3 - c1;
    bool success = delta > -0.4f && delta < -0.1f;
    if (success) {
      calibration_data_->pitch_scale = 24.0f / (c3 - c1);
      calibration_data_->pitch_offset = 12.0f - \
          calibration_data_->pitch_scale * c1;
      calibration_data_->offset[0] = c1 + 0.5f * (c1 - c3);
    }
    normalization_probe_enabled_ = true;
    return success;
  }

  // The Timbre and Algorithm knobs alone, without their CV, 0 to 1.
  inline float timbre_pot() const { return lp_state_[ADC_PARAMETER_POT]; }
  inline float algorithm_pot() const { return lp_state_[ADC_ALGORITHM_POT]; }
  // The Algorithm knob's latest reading, unfiltered: no lag behind the knob,
  // but noisier.
  inline float algorithm_pot_raw() const {
    return adc_.float_value(ADC_ALGORITHM_POT);
  }
  // For a reading of the Algorithm knob alone (algorithm_pot()): the voice
  // model's zone it is in, and its position there, 0 at the zone's start to 1
  // at its end (the formant shift without the CV: none at 0.5). False in the
  // freeze positions at either end.
  bool AlgorithmZonePosition(float pot, int32_t* zone, float* position) const;

  // Lock(): the knob's parameter keeps its value from now. Unlock(): the
  // parameter follows the knob again at once, from wherever it was turned to.
  void Lock(LockedPot pot);
  void Unlock(LockedPot pot);

  inline bool ready_for_calibration() const {
    return adc_.float_value(ADC_LEVEL_2_CV) > 0.8f && \
         adc_.float_value(ADC_LEVEL_1_CV) > 0.7f;
  }
  
  inline uint8_t adc_value(size_t index) const {
    return adc_.value(index) >> 8;
  }

 private:
  Adc adc_;
  CalibrationData* calibration_data_;
  // Held low in vox-warpuli: the unpatched Level CV jacks, normalled to it,
  // then read 0 V. Stock Warps toggled it every block to detect cables, and
  // its switching was audible as static on input 2 at high gain; Parasites'
  // modes still do (see StartParasites()).
  NormalizationProbe normalization_probe_;
  NormalizationDetector normalization_detector_[4];
  bool normalization_probe_value_[2];
  bool normalization_probe_enabled_;  // Toggled at random, or held low.

  // The knob's value for its parameter (see Lock()).
  float PotValue(LockedPot pot, int32_t adc);
  void DetectNormalization();

  float lp_state_[ADC_LAST];
  bool locked_[LOCKED_POT_LAST];
  float locked_value_[LOCKED_POT_LAST];
  bool freeze_;
  int32_t zone_;  // Index in the Algorithm knob's voice model zones.
  bool boost_;  // Parameters::modulator_boost, with its hysteresis.
  bool level_2_envelope_;  // Level 2's CV is a VCA (kLevel2EnvelopeOn).
  bool freeze_cv_;  // Parameters::freeze_cv, held for the rest of the freeze.
  float transpose_pot_;
  float note_cv_;
  float note_pot_;
  float note_pot_quantized_;
  float parasites_note_cv_;
  float parasites_note_pot_;
  float cv_c1_;

  DISALLOW_COPY_AND_ASSIGN(CvScaler);
};

}  // namespace warps

#endif  // WARPS_CV_SCALER_H_
