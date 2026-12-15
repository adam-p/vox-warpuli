// The voice-to-notes prototype on the desktop.
//   voice_to_notes [name=value ...] file.f32 ...
// Each file is raw 32-bit float mono at 32 kHz. The settings are those of
// voice_to_notes::Settings. Prints a line for each file ("file <path> tuning
// <semitones>"), then its notes: start, end, sung pitch, note, velocity.
// With step=<seconds>, the notes on that grid instead ("file <path> tuning
// <semitones> late <seconds>"): start and length in steps, note, velocity.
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
  const struct { const char* name; float* value; } settings[] = {
    { "pitch_cost", &s.pitch_cost }, { "pitch_cost_cap", &s.pitch_cost_cap },
    { "unvoiced_cost", &s.unvoiced_cost }, { "rest_cost", &s.rest_cost },
    { "start_cost", &s.start_cost }, { "change_cost", &s.change_cost },
    { "repeat_cost", &s.repeat_cost }, { "dip_weight", &s.dip_weight },
    { "dip_floor", &s.dip_floor }, { "dip_cap", &s.dip_cap },
    { "quiet", &s.quiet }, { "min_seconds", &s.min_seconds }, { "step", &step },
    { "slide_seconds", &s.slide_seconds },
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
    const auto notes = converter.Process(samples.data(), samples.size());
    if (step > 0.0f) {
      float late;
      const auto grid = voice_to_notes::ToGrid(notes, step, &late);
      printf("file %s tuning %.3f late %.3f\n", argument.c_str(), converter.tuning(), late);
      for (const auto& n : grid) printf("%d %d %d %d\n", n.start, n.length, n.note, n.velocity);
      continue;
    }
    printf("file %s tuning %.3f\n", argument.c_str(), converter.tuning());
    for (const auto& n : notes) printf("%.3f %.3f %.2f %d %d\n", n.start, n.end, n.pitch, n.note, n.velocity);
  }
  return 0;
}
