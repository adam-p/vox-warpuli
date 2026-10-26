// Runs warps::PitchTracker on a recording, hop by hop as the firmware would,
// and writes a mono WAV for listening: the recording mixed with a sine at the
// tracked pitch (silent while unvoiced). Prints statistics.
//
// Usage: pitch_track in.wav out.wav [--csv track.csv]
//
// The input must be mono 16-bit at 32 kHz.

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "warps/dsp/pitch_tracker.h"
#include "wav_io.h"

namespace {

const uint32_t kSampleRate = 32000;

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc != 3 && !(argc == 5 && std::string(argv[3]) == "--csv")) {
      throw std::runtime_error("usage: pitch_track in.wav out.wav [--csv track.csv]");
    }
    std::vector<float> in = ReadWavMono16(argv[1], kSampleRate);
    FILE* csv = argc == 5 ? fopen(argv[4], "w") : nullptr;
    if (csv) fprintf(csv, "time_s,frequency_hz,voiced,aperiodicity\n");

    warps::PitchTracker tracker;
    tracker.Init(kSampleRate);
    const size_t hops = in.size() / warps::kHop;
    std::vector<float> sine(hops * warps::kHop, 0.0f);
    float phase = 0.0f, frequency = 0.0f, amplitude = 0.0f;
    float previous_voiced_frequency = 0.0f;
    size_t voiced_hops = 0, octave_jumps = 0;
    for (size_t hop = 0; hop < hops; ++hop) {
      tracker.Process(&in[hop * warps::kHop]);
      const bool voiced = tracker.voiced();
      if (csv) {
        fprintf(csv, "%.4f,%.2f,%d,%.4f\n", double(hop + 1) * warps::kHop / kSampleRate,
                tracker.frequency(), voiced ? 1 : 0, tracker.aperiodicity());
      }
      if (voiced) {
        ++voiced_hops;
        float ratio = previous_voiced_frequency > 0.0f
            ? tracker.frequency() / previous_voiced_frequency : 1.0f;
        if (ratio > 1.8f || ratio < 0.55f) ++octave_jumps;
        previous_voiced_frequency = tracker.frequency();
      }
      // The sine glides to the new frequency and fades in or out over the hop.
      const float target_frequency = tracker.frequency();
      const float target_amplitude = voiced ? 0.25f : 0.0f;
      for (int i = 0; i < warps::kHop; ++i) {
        float t = (i + 1.0f) / warps::kHop;
        float f = frequency + (target_frequency - frequency) * t;
        float a = amplitude + (target_amplitude - amplitude) * t;
        phase += f / kSampleRate;
        phase -= floorf(phase);
        sine[hop * warps::kHop + i] = a * sinf(2.0f * float(M_PI) * phase);
      }
      frequency = target_frequency;
      amplitude = target_amplitude;
    }
    if (csv) fclose(csv);

    std::vector<float> mix(sine.size());
    for (size_t i = 0; i < mix.size(); ++i) mix[i] = 0.5f * in[i] + sine[i];
    WriteWavMono16(argv[2], mix, kSampleRate);
    printf("%zu hops, %.1f%% voiced, %zu jumps of more than ~an octave between "
           "consecutive voiced hops\n",
           hops, 100.0 * voiced_hops / hops, octave_jumps);
  } catch (const std::exception& e) {
    fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
  return 0;
}
