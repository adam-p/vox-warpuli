// Browser build: the ADC. Convert() latches the knob positions the page set
// with set_pot(), and reads the CV inputs as unpatched jacks: 0 V by
// settings.cc's default calibration; the page can set the Algorithm CV.

#ifndef WARPS_DRIVERS_ADC_H_
#define WARPS_DRIVERS_ADC_H_

#include "stmlib/stmlib.h"

namespace warps {

enum AdcChannel {
  ADC_LEVEL_1_CV,
  ADC_LEVEL_2_CV,
  ADC_ALGORITHM_CV,
  ADC_PARAMETER_CV,
  ADC_LEVEL_1_POT,
  ADC_LEVEL_2_POT,
  ADC_ALGORITHM_POT,
  ADC_PARAMETER_POT,
  ADC_LAST
};

class Adc {
 public:
  Adc() { }
  ~Adc() { }

  void Init() {
    for (int i = 0; i < ADC_LAST; ++i) values_[i] = 0;
    Convert();
  }
  void DeInit() { }

  // Unpatched Level CV jacks carry the normalization probe, held low: 0 V,
  // where settings.cc's default pitch calibration (offset 100, scale -110)
  // gives no pitch; the Level 1 CV moves from there. Unpatched Algorithm and
  // Timbre CV jacks read its default offsets.
  void Convert() {
    values_[ADC_LEVEL_1_CV] = ToValue(100.0f / 110.0f - level_1_cv_);
    values_[ADC_LEVEL_2_CV] = ToValue(0.909f);
    values_[ADC_ALGORITHM_CV] = ToValue(0.495f - algorithm_cv_);
    values_[ADC_PARAMETER_CV] = ToValue(0.505f);
    for (int i = 0; i < 4; ++i) {
      values_[ADC_LEVEL_1_POT + i] = ToValue(pots_[i]);
    }
  }

  inline uint16_t value(uint8_t channel) const { return values_[channel]; }
  inline float float_value(uint8_t channel) const {
    return static_cast<float>(values_[channel]) / 65536.0f;
  }
  inline const uint16_t* values() { return &values_[0]; }

  // Knob positions, 0 to 1, in AdcChannel order from ADC_LEVEL_1_POT.
  static void set_pot(int index, float value) { pots_[index] = value; }

  // The Algorithm CV, in ADC units from its 0 V.
  static void set_algorithm_cv(float value) { algorithm_cv_ = value; }

  // The Level 1 CV, in ADC units from its 0 V.
  static void set_level_1_cv(float value) { level_1_cv_ = value; }

 private:
  static uint16_t ToValue(float x) {
    return static_cast<uint16_t>((x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x) * 65535.0f + 0.5f);
  }

  uint16_t values_[ADC_LAST];
  static float pots_[4];
  static float algorithm_cv_;
  static float level_1_cv_;

  DISALLOW_COPY_AND_ASSIGN(Adc);
};

}  // namespace warps

#endif  // WARPS_DRIVERS_ADC_H_
