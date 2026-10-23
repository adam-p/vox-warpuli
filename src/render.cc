// Renders a modulator WAV through either the stock Warps filter-bank vocoder
// (warps::Modulator, 96 kHz) or the LPC vocoder (32 kHz).
//
// Usage:
//   render --method filterbank|lpc --modulator vowels|<path.wav> --out out.wav
//          [--carrier chord|dense-chord|saw|<path.wav>]
//          filterbank: [--algorithm 0.8] [--timbre 0.5]
//          lpc:        [--order 40] [--carrier-order 4] [--lag-window-hz 80]
//                      [--tone 0.25] [--tone-hz 1000] [--dispersion 0]
//                      [--breath 0] [--sibilance 1]
//                      [--replay-speed <frames per hop>]
//
// Input WAVs must be mono 16-bit at the method's sample rate.

#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "lpc_vocoder.h"
#include "signals.h"
#include "wav_io.h"
#include "warps/dsp/modulator.h"

namespace {

const uint32_t kFilterBankSampleRate = 96000;
const uint32_t kLpcSampleRate = 32000;

class Arguments {
 public:
  Arguments(int argc, char** argv) {
    for (int i = 1; i < argc; i += 2) {
      std::string key = argv[i];
      if (key.rfind("--", 0) != 0 || i + 1 >= argc) {
        throw std::runtime_error("expected --name value pairs, got " + key);
      }
      values_[key.substr(2)] = argv[i + 1];
    }
  }

  std::string Get(const std::string& name, const std::string& fallback) {
    used_[name] = true;
    auto it = values_.find(name);
    return it == values_.end() ? fallback : it->second;
  }

  std::string Require(const std::string& name) {
    used_[name] = true;
    auto it = values_.find(name);
    if (it == values_.end()) throw std::runtime_error("missing --" + name);
    return it->second;
  }

  float GetFloat(const std::string& name, float fallback) {
    std::string value = Get(name, "");
    return value.empty() ? fallback : std::stof(value);
  }

  bool Has(const std::string& name) {
    used_[name] = true;
    return values_.count(name) != 0;
  }

  // Rejects options that no code path read, so that typos don't pass silently.
  void CheckAllUsed() const {
    for (const auto& kv : values_) {
      if (!used_.count(kv.first)) {
        throw std::runtime_error("unknown or inapplicable option --" + kv.first);
      }
    }
  }

 private:
  std::map<std::string, std::string> values_;
  std::map<std::string, bool> used_;
};

// "vowels" is the generated 16 s a-e-i-o-u sequence (see signals.h).
std::vector<float> MakeModulator(const std::string& name, uint32_t sample_rate) {
  return name == "vowels" ? Vowels(16.0f, sample_rate) : ReadWavMono16(name, sample_rate);
}

std::vector<float> MakeCarrier(const std::string& name, float seconds,
                               uint32_t sample_rate) {
  std::vector<float> carrier;
  if (name == "chord") {
    carrier = ChordCarrier(seconds, sample_rate);
  } else if (name == "dense-chord") {
    carrier = ChordCarrier(seconds, sample_rate, 5, 0.3f);
  } else if (name == "saw") {
    carrier = SawCarrier(seconds, sample_rate, 45.0f);
  } else {
    carrier = ReadWavMono16(name, sample_rate);
  }
  carrier.resize(static_cast<size_t>(seconds * sample_rate), 0.0f);
  return carrier;
}

std::vector<float> RenderFilterBank(const std::vector<float>& modulator,
                                    const std::vector<float>& carrier,
                                    float algorithm, float timbre) {
  const size_t kBlockSize = 96;
  warps::Modulator m;
  m.Init(kFilterBankSampleRate);
  size_t n = modulator.size() / kBlockSize * kBlockSize;
  std::vector<float> out(n);
  for (size_t i = 0; i < n; i += kBlockSize) {
    warps::Parameters* p = m.mutable_parameters();
    p->carrier_shape = 0;  // External carrier.
    p->channel_drive[0] = 0.7f;
    p->channel_drive[1] = 0.7f;
    p->modulation_algorithm = algorithm;
    p->modulation_parameter = timbre;
    p->note = 45.0f;
    warps::ShortFrame in[kBlockSize], o[kBlockSize];
    for (size_t j = 0; j < kBlockSize; ++j) {
      in[j].l = static_cast<short>(carrier[i + j] * 32767.0f);
      in[j].r = static_cast<short>(modulator[i + j] * 32767.0f);
    }
    m.Process(in, o, kBlockSize);
    for (size_t j = 0; j < kBlockSize; ++j) out[i + j] = o[j].l / 32768.0f;
  }
  return out;
}

std::vector<float> RenderLpc(const std::vector<float>& modulator,
                             const std::vector<float>& carrier, int order,
                             int carrier_order, float lag_window_hz,
                             const LpcVocoder::Settings& settings, bool replay) {
  LpcVocoder vocoder;
  vocoder.Init(kLpcSampleRate, order, carrier_order, lag_window_hz);
  size_t n = modulator.size() / kHop * kHop;
  std::vector<float> out(n);
  if (replay) {
    // First pass records the modulator as frames; the carrier is irrelevant.
    std::vector<float> silence(kHop, 0.0f), discard(kHop);
    for (size_t i = 0; i < n; i += kHop) {
      vocoder.Process(&modulator[i], silence.data(), discard.data(),
                      LpcVocoder::Settings(), true);
    }
    std::vector<float> zeros(kHop, 0.0f);
    LpcVocoder::Settings playback = settings;
    playback.use_playback = true;
    for (size_t i = 0; i < n; i += kHop) {
      vocoder.Process(zeros.data(), &carrier[i], &out[i], playback, false);
    }
  } else {
    for (size_t i = 0; i < n; i += kHop) {
      vocoder.Process(&modulator[i], &carrier[i], &out[i], settings, false);
    }
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    Arguments args(argc, argv);
    const std::string method = args.Require("method");
    const std::string carrier_name = args.Get("carrier", "chord");
    const std::string out_path = args.Require("out");
    std::vector<float> out;
    uint32_t sample_rate;
    if (method == "filterbank") {
      sample_rate = kFilterBankSampleRate;
      std::vector<float> modulator = MakeModulator(args.Require("modulator"), sample_rate);
      std::vector<float> carrier = MakeCarrier(
          carrier_name, float(modulator.size()) / sample_rate, sample_rate);
      out = RenderFilterBank(modulator, carrier, args.GetFloat("algorithm", 0.8f),
                             args.GetFloat("timbre", 0.5f));
    } else if (method == "lpc") {
      sample_rate = kLpcSampleRate;
      std::vector<float> modulator = MakeModulator(args.Require("modulator"), sample_rate);
      std::vector<float> carrier = MakeCarrier(
          carrier_name, float(modulator.size()) / sample_rate, sample_rate);
      LpcVocoder::Settings s;
      s.tone = args.GetFloat("tone", s.tone);
      s.tone_hz = args.GetFloat("tone-hz", s.tone_hz);
      s.dispersion = args.GetFloat("dispersion", s.dispersion);
      s.breath = args.GetFloat("breath", s.breath);
      s.sibilance = args.GetFloat("sibilance", s.sibilance);
      bool replay = args.Has("replay-speed");
      s.playback_speed = args.GetFloat("replay-speed", 1.0f);
      int order = static_cast<int>(args.GetFloat("order", 40.0f));
      int carrier_order = static_cast<int>(args.GetFloat("carrier-order", 4.0f));
      if (order < 1 || order > kMaxOrder || carrier_order < 1 || carrier_order > kMaxOrder) {
        throw std::runtime_error("orders must be between 1 and " + std::to_string(kMaxOrder));
      }
      out = RenderLpc(modulator, carrier, order, carrier_order,
                      args.GetFloat("lag-window-hz", 80.0f), s, replay);
    } else {
      throw std::runtime_error("--method must be filterbank or lpc");
    }
    args.CheckAllUsed();
    WriteWavMono16(out_path, out, sample_rate);
  } catch (const std::exception& e) {
    fprintf(stderr, "render: %s\n", e.what());
    return 1;
  }
  return 0;
}
