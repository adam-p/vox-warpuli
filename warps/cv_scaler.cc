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
// Calibration settings.

#include "warps/cv_scaler.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/units.h"
#include "stmlib/system/storage.h"
#include "stmlib/utils/random.h"

#include "warps/dsp/parameters.h"

namespace warps {

using namespace std;
using namespace stmlib;

// Algorithm knob: equal zones up to kFreezeRelease, one for each voice model
// in kVoiceModelZones from fully counterclockwise, then freeze from
// kFreezeThreshold, as VOICE_MODEL_VOCODER so that the frozen voice is
// played at the pitch. The position within a zone is the formant
// shift, an octave down at the zone's start to an octave up at its end. Each
// zone boundary has kHysteresis on either side. The Algorithm CV adds to the
// formant shift within the zone, with kFormantShiftCvScale: the scale the
// stock firmware gives it across the whole knob. The Timbre knob and CV are
// the model's variation, frozen or not.
const VoiceModel kVoiceModelZones[] = {
  VOICE_MODEL_VOCODER,
  VOICE_MODEL_CHANNEL_VOCODER,
  VOICE_MODEL_CHOIR,
  VOICE_MODEL_CHORDS,
  VOICE_MODEL_FORMANT_FILTER,
  VOICE_MODEL_WHISPER,
};
const int32_t kNumVoiceModelZones = sizeof(kVoiceModelZones) / sizeof(kVoiceModelZones[0]);
const float kFreezeThreshold = 0.98f;
const float kFreezeRelease = 0.97f;
const float kHysteresis = 0.01f;
const float kFormantShiftCvScale = 2.0f;

// Level 1 knob when the pitch follows the modulator's (Parameters::follow):
// transposition in whole semitones, up to kMaxTranspose either side of noon.
const float kMaxTranspose = 24.0f;

// Level 2 knob: input 2's gain, evenly in dB from kLevel2MinDb fully
// counter-clockwise to kLevel2MaxDb fully clockwise (noon +10 dB), fading to
// silence over the first kLevel2Fade of its travel. The vocoder is tuned for
// voices at about -32 dBFS RMS: a 10 Vpp Eurorack voice (about -20 dBFS RMS)
// sits around 8:15, quiet line-level speech (about -66 dBFS) around 4:00,
// with 16 dB to spare. With a cable in its
// CV jack, a VCA: the CV opens it, with kLevel2CvScale, up to the knob's gain.
// The knob's gain above kBoostOnDb asks for the codec's analog boost (see
// Modulator::kInputBoost), and below kBoostOffDb lets it go: quiet sources
// get it, losing headroom they do not need.
const float kLevel2MinDb = -30.0f;
const float kLevel2MaxDb = 50.0f;
const float kLevel2Fade = 0.02f;
const float kLevel2CvScale = 1.6f;
const float kBoostOnDb = 20.0f;
const float kBoostOffDb = 18.0f;

void CvScaler::Init(CalibrationData* calibration_data) {
  calibration_data_ = calibration_data;

  adc_.Init();
  normalization_probe_.Init();
  freeze_ = false;
  zone_ = 0;
  boost_ = false;
  transpose_pot_ = 0.0f;
  note_cv_ = 0.0f;
  note_pot_ = 0.0f;
  fill(&lp_state_[0], &lp_state_[ADC_LAST], 0.0f);
  for (int32_t i = 0; i < 4; ++i) {
    normalization_detector_[i].Init(0.01f, 0.5f);
  }
  
  normalization_probe_enabled_ = true;
}

#define FILTER(NAME, lp_coefficient) \
  { \
    lp_state_[ADC_ ## NAME ## _POT] += 0.33f * lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _POT) - lp_state_[ADC_ ## NAME ## _POT]); \
    lp_state_[ADC_ ## NAME ## _CV] += lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _CV) - lp_state_[ADC_ ## NAME ## _CV]); \
  }

#define BIND(destination, NAME, scale, lp_coefficient, attenuate) \
  { \
    FILTER(NAME, lp_coefficient); \
    float pot = lp_state_[ADC_ ## NAME ## _POT]; \
    float cv = calibration_data_->offset[ADC_ ## NAME ## _CV] - lp_state_[ADC_ ## NAME ## _CV]; \
    float value = attenuate ? (pot * pot * cv * scale) : (pot + cv * scale); \
    CONSTRAIN(value, 0.0f, 1.0f); \
    destination = value; \
  }

void CvScaler::DetectNormalization() {
  // Check if the value read by the ADC is correlated with the noise sent to the
  // switch. If so, we can conclude that nothing is connected in the input.
  float x = normalization_probe_value_[1] ? 1.0f : -1.0f;
  for (size_t i = 0; i < 2; ++i) {
    float y = adc_.float_value(ADC_LEVEL_1_CV + i) - calibration_data_->normalization_detection_threshold[i];
    if (y > -0.1f && y < 0.1f) {
      y = y > 0.0f ? -1.0f : 1.0f;
    } else {
      y = 0.0f;
    }
    normalization_detector_[i].Process(x, y);
  }
  // Flip normalization probe for next round.
  normalization_probe_value_[1] = normalization_probe_value_[0];
  normalization_probe_value_[0] = (Random::GetWord() >> 31) & 1;
  bool new_state = normalization_probe_enabled_
      ? normalization_probe_value_[0]
      : normalization_probe_forced_state_;
  (void)new_state;
  normalization_probe_.Write(false);  // Probe test: held still.
}

void CvScaler::DetectAudioNormalization(Codec::Frame* in, size_t size) {
  for (int32_t channel = 0; channel < 2; ++channel) {
    int32_t count = 0;
    short* input_samples = &in->l + channel;
    for (size_t i = 0; i < size; i += 16) {
      short s = input_samples[i * 2];
      if (s > 50 && s < 1500) {
        ++count;
      } else if (s > -1500 && s < -50) {
        --count;
      }
    }
    float y = static_cast<float>(count) / static_cast<float>((size + 15) >> 4);
    float x = normalization_probe_value_[0] ? -1.0f : 1.0f;
    
    normalization_detector_[channel + 2].Process(x, y);
    if (normalization_detector_[channel + 2].normalized()) {
      for (size_t i = 0; i < size; ++i) {
        input_samples[i * 2] = 0;
      }
    }
  }
}

void CvScaler::Read(Parameters* p) {
  // Modulation parameters.
  // The Level 1 knob and CV are the internal oscillator's pitch (below); the
  // external carrier has a fixed gain.
  FILTER(LEVEL_1, 0.08f);
  FILTER(LEVEL_2, 0.08f);
  BIND(p->variation, PARAMETER, 2.0f, 0.08f, false);

  // Algorithm: the knob alone chooses the voice model (or freeze); the CV
  // moves the formant shift within its zone.
  FILTER(ALGORITHM, 0.08f);
  float algorithm = lp_state_[ADC_ALGORITHM_POT];
  float algorithm_cv = calibration_data_->offset[ADC_ALGORITHM_CV] - lp_state_[ADC_ALGORITHM_CV];
  freeze_ = algorithm >= (freeze_ ? kFreezeRelease : kFreezeThreshold);
  p->freeze = freeze_;
  const float zone_width = kFreezeRelease / kNumVoiceModelZones;
  float zone_start = zone_ * zone_width;
  if (algorithm < zone_start - kHysteresis ||
      algorithm > zone_start + zone_width + kHysteresis) {
    zone_ = static_cast<int32_t>(algorithm / zone_width);
    CONSTRAIN(zone_, 0, kNumVoiceModelZones - 1);
    zone_start = zone_ * zone_width;
  }
  p->voice_model = freeze_ ? VOICE_MODEL_VOCODER : kVoiceModelZones[zone_];
  p->formant_shift = (algorithm - zone_start) / zone_width +
      kFormantShiftCvScale * algorithm_cv;
  CONSTRAIN(p->formant_shift, 0.0f, 1.0f);

  // Internal oscillator parameters.
  float note;
  note = calibration_data_->pitch_offset;
  note += adc_.float_value(ADC_LEVEL_1_CV) * calibration_data_->pitch_scale;
  float interval = note - note_cv_;
  if (interval < -0.4f || interval > 0.4f) {
    note_cv_ = note;
  } else {
    note_cv_ += 0.1f * interval;
  }
  
  note = 60.0f * adc_.float_value(ADC_LEVEL_1_POT) + 12.0f;
  note_pot_ += 0.1f * (note - note_pot_);
  p->note = note_pot_ + note_cv_;
  
  DetectNormalization();
  
  // Input 2's gain (see kLevel2MinDb).
  float level_2 = lp_state_[ADC_LEVEL_2_POT];
  float level_2_db = kLevel2MinDb + (kLevel2MaxDb - kLevel2MinDb) * level_2;
  // dB as semitones: a doubling is 6.0206 dB and 12 semitones.
  float knob_gain = SemitonesToRatio(level_2_db * (12.0f / 6.0206f)) *
      min(1.0f, level_2 / kLevel2Fade);
  float vca = 1.0f;
  if (false) {  // Probe test: Level 2 CV taken as unpatched.
    vca = kLevel2CvScale *
        (calibration_data_->offset[ADC_LEVEL_2_CV] - lp_state_[ADC_LEVEL_2_CV]);
    CONSTRAIN(vca, 0.0f, 1.0f);
  }
  p->modulator_gain = knob_gain * vca;
  boost_ = level_2_db > (boost_ ? kBoostOffDb : kBoostOnDb);
  p->modulator_boost = boost_;

  if (true) {  // Probe test: Level 1 CV taken as unpatched.
    p->note = note_pot_ + 24.0f;
  }

  // Transposition, when the pitch follows the modulator's: the knob in whole
  // semitones, changing only once it is past the next one by a margin, plus
  // the pitch CV (0 at 0 V) when patched.
  float transpose = 2.0f * kMaxTranspose * (lp_state_[ADC_LEVEL_1_POT] - 0.5f);
  if (fabsf(transpose - transpose_pot_) > 0.6f) {
    transpose_pot_ = roundf(transpose);
  }
  p->transpose = transpose_pot_;
  if (false) {  // Probe test: Level 1 CV taken as unpatched.
    p->transpose += note_cv_;
  }

  adc_.Convert();
}

}  // namespace warps
