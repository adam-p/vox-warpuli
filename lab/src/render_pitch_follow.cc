// Renders a recording through the fork's warps::Modulator with the pitch
// following the recording's own (Parameters::follow): the internal carrier at
// the tracked pitch, in one of the voice models. Runs as the firmware does:
// 20-sample blocks at 32 kHz, and Modulator::Analyze() (pitch tracking, then
// LPC analysis) whenever a hop is complete.
//
// Usage: render_pitch_follow in.wav out.wav
//            [--model vocoder|channel|choir|chords|formant|whisper]
//            [--shape saw|swarm|noise] [--timbre VARIATION]
//            [--transpose SEMITONES] [--gain-db DB]
//   --timbre: the voice model's variation, 0 to 1; by default its neutral
//             position (0 for the vocoder and chords, 0.5 for the others).
//   --gain-db: input 2's gain (Level 2), 0 dB by default.
//
// The input must be mono 16-bit at 32 kHz; the output is the main output.

#include <algorithm>
#include <cmath>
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

const char* const kModels[] = {"vocoder", "channel", "choir", "chords", "formant", "whisper"};
const char* const kShapes[] = {"saw", "swarm", "noise"};

// Kept outside main(): the firmware places them in CCM, and they are large.
warps::ChannelVocoder channel_vocoder;
warps::Chords chords;
warps::Modulator modulator;

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc < 3) {
      throw std::runtime_error(
          "usage: render_pitch_follow in.wav out.wav "
          "[--model vocoder|channel|choir|chords|formant|whisper] "
          "[--shape saw|swarm|noise] [--timbre VARIATION] "
          "[--transpose SEMITONES] [--gain-db DB]");
    }
    int model = 0;
    int shape = warps::CARRIER_SHAPE_SAW;
    float timbre = -1.0f, transpose = 0.0f, gain_db = 0.0f;
    for (int i = 3; i < argc; ++i) {
      std::string option = argv[i];
      if (option == "--model" && i + 1 < argc) {
        std::string name = argv[++i];
        auto found = std::find(std::begin(kModels), std::end(kModels), name);
        if (found == std::end(kModels)) {
          throw std::runtime_error("--model must be vocoder, channel, choir, chords, formant or whisper");
        }
        model = static_cast<int>(found - std::begin(kModels));
      } else if (option == "--shape" && i + 1 < argc) {
        std::string name = argv[++i];
        auto found = std::find(std::begin(kShapes), std::end(kShapes), name);
        if (found == std::end(kShapes)) throw std::runtime_error("--shape must be saw, swarm or noise");
        shape = warps::CARRIER_SHAPE_SAW + static_cast<int>(found - std::begin(kShapes));
      } else if (option == "--timbre" && i + 1 < argc) {
        timbre = static_cast<float>(atof(argv[++i]));
      } else if (option == "--transpose" && i + 1 < argc) {
        transpose = static_cast<float>(atof(argv[++i]));
      } else if (option == "--gain-db" && i + 1 < argc) {
        gain_db = static_cast<float>(atof(argv[++i]));
      } else {
        throw std::runtime_error("unknown option " + option);
      }
    }
    const warps::VoiceModel voice_model = static_cast<warps::VoiceModel>(model);
    if (timbre < 0.0f) {
      timbre = voice_model == warps::VOICE_MODEL_VOCODER ||
          voice_model == warps::VOICE_MODEL_CHORDS ? 0.0f : 0.5f;
    }
    std::vector<float> in = ReadWavMono16(argv[1], kSampleRate);

    modulator.Init(kSampleRate, &channel_vocoder, &chords);
    warps::Parameters* p = modulator.mutable_parameters();
    p->modulator_gain = powf(10.0f, gain_db / 20.0f);
    p->modulator_boost = false;
    p->voice_model = voice_model;
    p->freeze = false;
    p->freeze_switch = false;
    p->freeze_position = 0.0f;
    p->freeze_cv = false;
    p->formant_shift = 0.5f;
    p->note = 48.0f;
    p->variation = timbre;
    p->follow = true;
    p->transpose = transpose;
    p->carrier_shape = shape;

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
