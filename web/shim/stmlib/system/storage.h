// Browser build: no flash. Loads fail, so Settings::Init() takes its
// defaults, as on a freshly flashed module; saves are dropped.

#ifndef STMLIB_SYSTEM_STORAGE_H_
#define STMLIB_SYSTEM_STORAGE_H_

#include "stmlib/stmlib.h"

namespace stmlib {

template<uint32_t sector_index>
class Storage {
 public:
  template<typename T>
  static void ParsimoniousSave(const T& data, uint16_t* version_token) { }

  template<typename T>
  static bool ParsimoniousLoad(T* data, uint16_t* version_token) {
    return false;
  }
};

}  // namespace stmlib

#endif  // STMLIB_SYSTEM_STORAGE_H_
