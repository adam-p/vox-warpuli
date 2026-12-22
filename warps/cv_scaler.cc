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
#include "warps/parasites/resources.h"

namespace warps {

using namespace std;
using namespace stmlib;

// Algorithm knob: freeze within kFreezeEnd of either end of its reading, let go
// at kFreezeRelease, as VOICE_MODEL_VOCODER so that the frozen voice is played
// at the pitch; between them equal zones, one for each voice model in
// kVoiceModelZones from counterclockwise. The reading is at its limit for about
// 25 degrees of travel at either end (22 clockwise), measured on one unit, so
// the freezes cannot be narrower than that. The position within a zone is the
// formant shift, an octave down at the zone's start to an octave up at its end.
// Each zone boundary has kHysteresis on either side. The Algorithm CV adds to
// the formant shift within the zone, with kFormantShiftCvScale: the scale the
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
const float kFreezeEnd = 0.002f;
const float kFreezeRelease = 0.004f;
const float kHysteresis = 0.01f;
const float kFormantShiftCvScale = 2.0f;

// The Algorithm CV with the freeze switch: once past kFreezeCvPresent (about
// 0.2 V), it stands for the knob until the switch is let go: 0 V is the middle of
// the voice held, and the ends of the ADC's range, about +-5 V, its ends. No jack
// is sensed, so a cable held near 0 V is taken for none.
const float kFreezeCvPresent = 0.02f;

// Level 1 knob when the pitch follows the modulator's (Parameters::follow):
// transposition in whole semitones, up to kMaxTranspose either side of noon.
const float kMaxTranspose = 24.0f;

// Level 1 knob: the pitch, from MIDI note kLevel1Bottom fully
// counter-clockwise (C1) over kLevel1Range semitones (to C6); its CV adds
// to it at 1 V an octave.
const float kLevel1Bottom = 24.0f;
const float kLevel1Range = 60.0f;

// Level 2 knob: input 2's gain, evenly in dB from kLevel2MinDb to
// kLevel2MaxDb fully clockwise (noon +10 dB), and over the first
// kLevel2Fade of its travel from silence (kLevel2SilentDb) fully
// counter-clockwise. The vocoder is tuned for voices at about -32 dBFS RMS:
// a 10 Vpp Eurorack voice (about -20 dBFS RMS) sits around 8:15, quiet
// line-level speech (about -66 dBFS) around 4:00, with 16 dB to spare. Its
// CV adds kLevel2CvDbPerVolt to the knob's dB, up to kLevel2MaxDb; at or
// below kLevel2SilentDb the voice is silent. With the knob fully
// counter-clockwise (below kLevel2EnvelopeOn, until past kLevel2EnvelopeOff)
// the CV is a VCA instead: the gain in proportion to the voltage, silent at
// 0 V, unity at kLevel2EnvelopeVolts, so that an envelope fades the voice in
// from nothing as it would through a VCA (in dB, a 5 V envelope fell 10 dB
// short and its lower half was inaudible). Just past it, a 5 V CV gives
// about -2.5 dB, so the change is near seamless. CV inputs read
// kCvVoltsPerUnit volts for each unit of the ADC away from their 0 V offset
// (the Level CVs about -1 V to +8 V).
// The knob's gain above kBoostOnDb asks for the codec's analog boost (see
// Modulator::kInputBoost), and below kBoostOffDb lets it go: quiet sources
// get it, losing headroom they do not need.
const float kLevel2MinDb = -30.0f;
const float kLevel2MaxDb = 50.0f;
const float kLevel2Fade = 0.02f;
const float kLevel2CvDbPerVolt = 10.0f;
const float kLevel2SilentDb = -60.0f;
const float kLevel2EnvelopeOn = 0.004f;
const float kLevel2EnvelopeOff = 0.006f;
const float kLevel2EnvelopeVolts = 5.0f;
const float kCvVoltsPerUnit = 9.1667f;
const float kBoostOnDb = 20.0f;
const float kBoostOffDb = 18.0f;

void CvScaler::Init(CalibrationData* calibration_data) {
  calibration_data_ = calibration_data;

  adc_.Init();
  normalization_probe_.Init();
  normalization_probe_.Write(false);
  normalization_probe_enabled_ = true;
  freeze_ = false;
  zone_ = 0;
  freeze_cv_ = false;
  boost_ = false;
  level_2_envelope_ = false;
  transpose_pot_ = 0.0f;
  note_cv_ = 0.0f;
  note_pot_ = 0.0f;
  fill(&lp_state_[0], &lp_state_[ADC_LAST], 0.0f);
  for (int32_t i = 0; i < LOCKED_POT_LAST; ++i) {
    locked_[i] = false;
    locked_value_[i] = 0.0f;
  }
}

void CvScaler::Lock(LockedPot pot) {
  locked_[pot] = true;
  locked_value_[pot] = lp_state_[pot == LOCKED_POT_ALGORITHM ? ADC_ALGORITHM_POT : ADC_PARAMETER_POT];
}

void CvScaler::Unlock(LockedPot pot) {
  locked_[pot] = false;
}

bool CvScaler::AlgorithmZonePosition(
    float pot, int32_t* zone, float* position) const {
  if (pot <= kFreezeRelease || pot >= 1.0f - kFreezeRelease) {
    return false;
  }
  const float zone_width = (1.0f - 2.0f * kFreezeRelease) / kNumVoiceModelZones;
  const float zones = (pot - kFreezeRelease) / zone_width;
  *zone = static_cast<int32_t>(zones);
  CONSTRAIN(*zone, 0, kNumVoiceModelZones - 1);
  *position = zones - *zone;
  return true;
}

float CvScaler::PotValue(LockedPot pot, int32_t adc) {
  return locked_[pot] ? locked_value_[pot] : lp_state_[adc];
}

#define FILTER(NAME, lp_coefficient) \
  { \
    lp_state_[ADC_ ## NAME ## _POT] += 0.33f * lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _POT) - lp_state_[ADC_ ## NAME ## _POT]); \
    lp_state_[ADC_ ## NAME ## _CV] += lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _CV) - lp_state_[ADC_ ## NAME ## _CV]); \
  }

void CvScaler::Read(Parameters* p) {
  // Modulation parameters.
  // The Level 1 knob and CV are the internal oscillator's pitch (below); the
  // external carrier has a fixed gain.
  FILTER(LEVEL_1, 0.08f);
  FILTER(LEVEL_2, 0.08f);
  FILTER(PARAMETER, 0.08f);
  p->variation = PotValue(LOCKED_POT_TIMBRE, ADC_PARAMETER_POT) +
      2.0f * (calibration_data_->offset[ADC_PARAMETER_CV] - lp_state_[ADC_PARAMETER_CV]);
  CONSTRAIN(p->variation, 0.0f, 1.0f);

  // Algorithm: the knob alone chooses the voice model (or freeze); the CV
  // moves the formant shift within its zone.
  FILTER(ALGORITHM, 0.08f);
  float algorithm = PotValue(LOCKED_POT_ALGORITHM, ADC_ALGORITHM_POT);
  float algorithm_cv = calibration_data_->offset[ADC_ALGORITHM_CV] - lp_state_[ADC_ALGORITHM_CV];
  const float freeze_end = freeze_ ? kFreezeRelease : kFreezeEnd;
  freeze_ = algorithm <= freeze_end || algorithm >= 1.0f - freeze_end;
  p->freeze = freeze_;
  const float zone_width = (1.0f - 2.0f * kFreezeRelease) / kNumVoiceModelZones;
  float zone_start = kFreezeRelease + zone_ * zone_width;
  if (algorithm < zone_start - kHysteresis ||
      algorithm > zone_start + zone_width + kHysteresis) {
    zone_ = static_cast<int32_t>((algorithm - kFreezeRelease) / zone_width);
    CONSTRAIN(zone_, 0, kNumVoiceModelZones - 1);
    zone_start = kFreezeRelease + zone_ * zone_width;
  }
  p->voice_model = freeze_ ? VOICE_MODEL_VOCODER : kVoiceModelZones[zone_];
  const float zone_position = (algorithm - zone_start) / zone_width;
  p->formant_shift = zone_position + kFormantShiftCvScale * algorithm_cv;
  CONSTRAIN(p->formant_shift, 0.0f, 1.0f);

  // The freeze switch's position in the voice held.
  freeze_cv_ = p->freeze_switch && (freeze_cv_ || fabsf(algorithm_cv) > kFreezeCvPresent);
  p->freeze_cv = freeze_cv_;
  p->freeze_position = p->freeze_cv
      ? 0.5f + algorithm_cv
      : zone_position;
  CONSTRAIN(p->freeze_position, 0.0f, 1.0f);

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
  
  note = kLevel1Range * adc_.float_value(ADC_LEVEL_1_POT) + kLevel1Bottom;
  note_pot_ += 0.1f * (note - note_pot_);
  p->note = note_pot_ + note_cv_;

  // Input 2's gain (see kLevel2MinDb). The analog boost goes by the knob
  // alone, so that the CV does not switch it.
  float level_2 = lp_state_[ADC_LEVEL_2_POT];
  float level_2_db = kLevel2MinDb + (kLevel2MaxDb - kLevel2MinDb) * level_2;
  if (level_2 < kLevel2Fade) {
    level_2_db -= (kLevel2MinDb - kLevel2SilentDb) * (1.0f - level_2 / kLevel2Fade);
  }
  float level_2_volts = kCvVoltsPerUnit *
      (calibration_data_->offset[ADC_LEVEL_2_CV] - lp_state_[ADC_LEVEL_2_CV]);
  level_2_envelope_ = level_2 <
      (level_2_envelope_ ? kLevel2EnvelopeOff : kLevel2EnvelopeOn);
  if (level_2_envelope_) {
    p->modulator_gain = max(level_2_volts, 0.0f) / kLevel2EnvelopeVolts;
  } else {
    float gain_db = level_2_db + kLevel2CvDbPerVolt * level_2_volts;
    CONSTRAIN(gain_db, kLevel2SilentDb, kLevel2MaxDb);
    // dB as semitones: a doubling is 6.0206 dB and 12 semitones.
    p->modulator_gain = gain_db <= kLevel2SilentDb ? 0.0f
        : SemitonesToRatio(gain_db * (12.0f / 6.0206f));
  }
  boost_ = level_2_db > (boost_ ? kBoostOffDb : kBoostOnDb);
  p->modulator_boost = boost_;

  // Transposition, when the pitch follows the modulator's: the knob in whole
  // semitones, changing only once it is past the next one by a margin, plus
  // the pitch CV (0 at 0 V).
  float transpose = 2.0f * kMaxTranspose * (lp_state_[ADC_LEVEL_1_POT] - 0.5f);
  if (fabsf(transpose - transpose_pot_) > 0.6f) {
    transpose_pot_ = roundf(transpose);
  }
  p->transpose = transpose_pot_ + note_cv_;

  adc_.Convert();
}

// Parasites' modes: Parasites' own reading of the knobs and CVs (its
// cv_scaler.cc), with stock's detection of the unpatched jacks.

void CvScaler::StartParasites() {
  for (int32_t i = 0; i < 4; ++i) {
    normalization_detector_[i].Init(0.01f, 0.5f);
  }
  normalization_probe_value_[0] = normalization_probe_value_[1] = false;
  parasites_note_cv_ = 0.0f;
  parasites_note_pot_ = 0.0f;
}

void CvScaler::StopParasites() {
  normalization_probe_.Write(false);
}

float CvScaler::UnwrapPot(float x) const {
  return Interpolate(parasites::lut_pot_curve, x, 512.0f);
}

#define BIND(destination, NAME, unwrap, scale, lp_coefficient, attenuate) \
  { \
    lp_state_[ADC_ ## NAME ## _POT] += 0.33f * lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _POT) - lp_state_[ADC_ ## NAME ## _POT]); \
    lp_state_[ADC_ ## NAME ## _CV] += lp_coefficient * (adc_.float_value(ADC_ ## NAME ## _CV) - lp_state_[ADC_ ## NAME ## _CV]); \
    float pot = lp_state_[ADC_ ## NAME ## _POT]; \
    if (unwrap) pot = UnwrapPot(pot); \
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
  normalization_probe_.Write(normalization_probe_enabled_ && normalization_probe_value_[0]);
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
    float y = static_cast<float>(count) / static_cast<float>(size >> 4);
    float x = normalization_probe_value_[0] ? -1.0f : 1.0f;

    normalization_detector_[channel + 2].Process(x, y);
    if (normalization_detector_[channel + 2].normalized()) {
      for (size_t i = 0; i < size; ++i) {
        input_samples[i * 2] = 0;
      }
    }
  }
}

void CvScaler::ReadParasites(parasites::Parameters* p) {
  // Modulation parameters.
  BIND(p->channel_drive[0], LEVEL_1, false, 1.6f, 0.5f, true);
  BIND(p->channel_drive[1], LEVEL_2, false, 1.6f, 0.5f, true);
  BIND(p->modulation_algorithm, ALGORITHM, true, 2.0f, 0.08f, false);
  BIND(p->modulation_parameter, PARAMETER, false, 2.0f, 0.08f, false);

  // Prevent wavefolder bleed caused by a slight offset in the pot or ADC.
  if (p->modulation_algorithm <= 0.125f) {
    p->modulation_algorithm = p->modulation_algorithm * 1.08f - 0.01f;
    CONSTRAIN(p->modulation_algorithm, 0.0f, 1.0f);
  }

  // Raw parameter mappings (no scaling).
  p->raw_algorithm_pot = UnwrapPot(lp_state_[ADC_ALGORITHM_POT]);
  float raw_algorithm_cv = -lp_state_[ADC_ALGORITHM_CV];
  raw_algorithm_cv += calibration_data_->offset[ADC_ALGORITHM_CV];

  p->raw_algorithm_cv = raw_algorithm_cv * 2.0f;
  CONSTRAIN(p->raw_algorithm_cv, -1.0f, 1.0f);

  float raw_algorithm = lp_state_[ADC_ALGORITHM_POT] + raw_algorithm_cv * 2.0f;
  CONSTRAIN(raw_algorithm, 0.0f, 1.0f);
  p->raw_algorithm = raw_algorithm;

  float level_1_pot = lp_state_[ADC_LEVEL_1_POT];
  float level_1_cv = calibration_data_->offset[ADC_LEVEL_1_CV] - lp_state_[ADC_LEVEL_1_CV];
  float level_1_value = level_1_pot * level_1_cv * 1.6f;
  CONSTRAIN(level_1_value, 0.0f, 1.0f);
  p->raw_level[0] = level_1_value;

  float level_2_pot = lp_state_[ADC_LEVEL_2_POT];
  float level_2_cv = calibration_data_->offset[ADC_LEVEL_2_CV] - lp_state_[ADC_LEVEL_2_CV];
  float level_2_value = level_2_pot * level_2_cv * 1.6f;
  CONSTRAIN(level_2_value, 0.0f, 1.0f);
  p->raw_level[1] = level_2_value;

  // Internal oscillator parameters.
  float note;
  note = calibration_data_->pitch_offset;
  note += adc_.float_value(ADC_LEVEL_1_CV) * calibration_data_->pitch_scale;
  float interval = note - parasites_note_cv_;
  if (interval < -0.4f || interval > 0.4f) {
    parasites_note_cv_ = note;
  } else {
    parasites_note_cv_ += 0.1f * interval;
  }

  note = 60.0f * adc_.float_value(ADC_LEVEL_1_POT) + 12.0f;
  parasites_note_pot_ += 0.1f * (note - parasites_note_pot_);
  p->note = parasites_note_pot_ + parasites_note_cv_;

  DetectNormalization();

  for (int32_t i = 0; i < 2; ++i) {
    if (normalization_detector_[i].normalized()) {
      float pot = lp_state_[ADC_LEVEL_1_POT + i];
      p->channel_drive[i] = pot * pot;
      p->raw_level[i] = pot;
    }
  }
  if (normalization_detector_[0].normalized()) {
    p->note = parasites_note_pot_ + 24.0f;
  }

  adc_.Convert();
}

}  // namespace warps
