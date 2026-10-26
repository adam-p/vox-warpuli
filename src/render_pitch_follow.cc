// Renders a recording through the fork's warps::Modulator in
// VOICE_MODEL_PITCH_FOLLOW: the internal oscillator at the recording's
// tracked pitch, shaped by its envelope. Runs as the firmware does: 20-sample
// blocks at 32 kHz, and Modulator::Analyze() (pitch tracking, then LPC
// analysis) whenever a hop is complete.
//
// Usage: render_pitch_follow in.wav out.wav [--shape saw|pulse|noise]
//                            [--snap AMOUNT] [--transpose SEMITONES]
//   --snap: how far the pitch is rounded to the nearest semitone, 0 to 1.
//
// The input must be mono 16-bit at 32 kHz; the output is the main output.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

#include "warps/dsp/modulator.h"
#include "wav_io.h"

namespace {

const uint32_t kSampleRate = 32000;
const size_t kBlockSize = 20;  // As warps/warps.cc.

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc < 3) {
      throw std::runtime_error("usage: render_pitch_follow in.wav out.wav "
                               "[--shape saw|pulse|noise] [--snap AMOUNT] [--transpose SEMITONES]");
    }
    int carrier_shape = 1;
    float snap = 0.0f, transpose = 0.0f;
    for (int i = 3; i < argc; ++i) {
      std::string option = argv[i];
      if (option == "--shape" && i + 1 < argc) {
        std::string shape = argv[++i];
        carrier_shape = shape == "saw" ? 1 : shape == "pulse" ? 2 : shape == "noise" ? 3 : 0;
        if (!carrier_shape) throw std::runtime_error("--shape must be saw, pulse or noise");
      } else if (option == "--snap" && i + 1 < argc) {
        snap = static_cast<float>(atof(argv[++i]));
      } else if (option == "--transpose" && i + 1 < argc) {
        transpose = static_cast<float>(atof(argv[++i]));
      } else {
        throw std::runtime_error("unknown option " + option);
      }
    }
    std::vector<float> in = ReadWavMono16(argv[1], kSampleRate);

    warps::Modulator modulator;
    modulator.Init(kSampleRate);
    warps::Parameters* p = modulator.mutable_parameters();
    p->carrier_shape = carrier_shape;
    p->channel_drive[0] = 0.0f;
    p->channel_drive[1] = 0.615f;  // Modulator amplifier gain about 1.
    p->voice_model = warps::VOICE_MODEL_PITCH_FOLLOW;
    p->freeze = false;
    p->formant_shift = 0.5f;
    p->note = 48.0f;
    p->snap = snap;
    p->transpose = transpose;

    const size_t blocks = in.size() / kBlockSize;
    std::vector<float> out(blocks * kBlockSize);
    for (size_t b = 0; b < blocks; ++b) {
      warps::ShortFrame input[kBlockSize], output[kBlockSize];
      for (size_t i = 0; i < kBlockSize; ++i) {
        float x = in[b * kBlockSize + i] * 32768.0f;
        input[i].l = 0;
        input[i].r = static_cast<short>(std::max(-32768.0f, std::min(32767.0f, x)));
      }
      modulator.Process(input, output, kBlockSize);
      if (modulator.analysis_pending()) modulator.Analyze();
      for (size_t i = 0; i < kBlockSize; ++i) out[b * kBlockSize + i] = output[i].l / 32768.0f;
    }
    WriteWavMono16(argv[2], out, kSampleRate);
  } catch (const std::exception& e) {
    fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
  return 0;
}
