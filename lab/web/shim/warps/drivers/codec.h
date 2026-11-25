// Browser build: the codec's frame type, for CvScaler.

#ifndef WARPS_DRIVERS_CODEC_H_
#define WARPS_DRIVERS_CODEC_H_

namespace warps {

class Codec {
 public:
  typedef struct {
    short l;
    short r;
  } Frame;
};

}  // namespace warps

#endif  // WARPS_DRIVERS_CODEC_H_
