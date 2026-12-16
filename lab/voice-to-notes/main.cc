// The voice-to-notes prototype on the desktop.
//   voice_to_notes [name=value ...] file.f32 ...
// Each file is raw 32-bit float mono at 32 kHz. The settings are those of
// voice_to_notes::Settings. Prints a line for each file ("file <path> tuning
// <semitones>"), then its notes: start, end, sung pitch, note, velocity.
// With step=<seconds>, the notes on that grid instead ("file <path> cost <per
// hop> key <tonic> tuning <semitones> late <seconds>"): start and length in steps, note, velocity.
// With hops=1, what was measured in each 8 ms instead: voiced, pitch, level,
// dip, syllable measure, weight of the pitch.
//
// To build, here:
//   g++ -O2 -std=gnu++20 -ffp-contract=off -D_USE_MATH_DEFINES -DTEST -I. -I../.. main.cc -static -o voice_to_notes.exe
// To make a .f32 file:
//   ffmpeg -i sung.wav -ac 1 -ar 32000 -f f32le sung.f32

#include <cstdio>
#include <cstdlib>
#include <string>

#include "voice_to_notes.h"

int main(int argc, char** argv) {
  voice_to_notes::VoiceToNotes converter;
  voice_to_notes::Settings& s = converter.settings;
  float step = 0.0f;
  float print_hops = 0.0f;
  const struct { const char* name; float* value; } settings[] = {
    { "pitch_cost", &s.pitch_cost }, { "pitch_cost_cap", &s.pitch_cost_cap },
    { "unvoiced_cost", &s.unvoiced_cost }, { "rest_cost", &s.rest_cost },
    { "start_cost", &s.start_cost }, { "change_cost", &s.change_cost },
    { "repeat_cost", &s.repeat_cost }, { "dip_weight", &s.dip_weight },
    { "dip_floor", &s.dip_floor }, { "dip_cap", &s.dip_cap },
    { "quiet", &s.quiet }, { "min_seconds", &s.min_seconds }, { "step", &step }, { "hops", &print_hops },
    { "slide_seconds", &s.slide_seconds }, { "syllable_weight", &s.syllable_weight },
    { "syllable_floor", &s.syllable_floor }, { "syllable_cap", &s.syllable_cap },
    { "grid_start_cost", &s.grid_start_cost }, { "grid_change_cost", &s.grid_change_cost },
    { "slide_rate", &s.slide_rate },
    { "early", &s.early }, { "reach", &s.reach }, { "key_cost", &s.key_cost },
  };
  for (int a = 1; a < argc; ++a) {
    const std::string argument = argv[a];
    const size_t equals = argument.find('=');
    if (equals != std::string::npos) {
      bool known = false;
      for (const auto& setting : settings) {
        if (argument.substr(0, equals) == setting.name) {
          *setting.value = strtof(argument.c_str() + equals + 1, nullptr);
          known = true;
        }
      }
      if (!known) {
        fprintf(stderr, "unknown setting: %s\n", argument.c_str());
        return 1;
      }
      continue;
    }
    FILE* f = fopen(argument.c_str(), "rb");
    if (!f) {
      fprintf(stderr, "can't open %s\n", argument.c_str());
      return 1;
    }
    std::vector<float> samples;
    float buffer[4096];
    size_t read;
    while ((read = fread(buffer, sizeof(float), 4096, f)) > 0) samples.insert(samples.end(), buffer, buffer + read);
    fclose(f);
    if (step > 0.0f) {
      float cost;
      const auto grid = converter.ProcessOnGrid(samples.data(), samples.size(), step, &cost);
      printf("file %s cost %.3f key %d tuning %.3f late %.3f\n", argument.c_str(), cost, converter.key(),
          converter.tuning(), converter.late());
      for (const auto& n : grid) printf("%d %d %d %d\n", n.start, n.length, n.note, n.velocity);
      continue;
    }
    const auto notes = converter.Process(samples.data(), samples.size());
    if (print_hops > 0.0f) {
      for (const auto& h : converter.hops()) printf("%d %.2f %.1f %.1f %.1f %.2f\n", h.voiced, h.pitch, h.level, h.dip, h.syllable, h.weight);
      continue;
    }
    printf("file %s tuning %.3f\n", argument.c_str(), converter.tuning());
    for (const auto& n : notes) printf("%.3f %.3f %.2f %d %d\n", n.start, n.end, n.pitch, n.note, n.velocity);
  }
  return 0;
}
