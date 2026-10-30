// Browser build: the normalization probe, read back by the fake Adc.

#ifndef WARPS_DRIVERS_NORMALIZATION_PROBE_H_
#define WARPS_DRIVERS_NORMALIZATION_PROBE_H_

#include "stmlib/stmlib.h"

namespace warps {

class NormalizationProbe {
 public:
  NormalizationProbe() { }
  ~NormalizationProbe() { }

  void Init() { }

  static inline void Write(bool value) { state_ = value; }
  static inline bool state() { return state_; }

 private:
  static bool state_;

  DISALLOW_COPY_AND_ASSIGN(NormalizationProbe);
};

}  // namespace warps

#endif  // WARPS_DRIVERS_NORMALIZATION_PROBE_H_
