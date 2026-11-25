// Generated test signals: carriers and synthetic sung vowels.

#ifndef VOCODER_LAB_SIGNALS_H_
#define VOCODER_LAB_SIGNALS_H_

#include <cmath>
#include <cstdint>
#include <vector>

inline float MidiToHz(float note) {
  return 440.0f * powf(2.0f, (note - 69.0f) / 12.0f);
}

// Four chords (Am7, Fmaj7, C, G voicings), 2 seconds each, looping. Each note
// is `voices_per_note` naive saws spread over `detune_semitones`.
inline std::vector<float> ChordCarrier(float seconds, float sample_rate,
                                       int voices_per_note = 2,
                                       float detune_semitones = 0.16f) {
  static const int kChords[4][4] = {
    { 45, 52, 55, 60 }, { 41, 48, 52, 57 }, { 48, 55, 60, 64 }, { 43, 50, 55, 59 },
  };
  const int num_oscillators = 4 * voices_per_note;
  std::vector<float> phase(num_oscillators);
  for (int v = 0; v < num_oscillators; ++v) {
    phase[v] = v * 0.618034f - floorf(v * 0.618034f);
  }
  std::vector<float> out(static_cast<size_t>(seconds * sample_rate));
  const size_t chord_length = static_cast<size_t>(2.0f * sample_rate);
  for (size_t i = 0; i < out.size(); ++i) {
    const int* chord = kChords[(i / chord_length) % 4];
    float s = 0.0f;
    for (int v = 0; v < num_oscillators; ++v) {
      int voice = v / 4;
      float spread = voices_per_note > 1
          ? float(voice) / float(voices_per_note - 1) - 0.5f
          : 0.0f;
      phase[v] += MidiToHz(chord[v % 4] + detune_semitones * spread) / sample_rate;
      if (phase[v] >= 1.0f) phase[v] -= 1.0f;
      s += 2.0f * phase[v] - 1.0f;
    }
    out[i] = s * 0.72f / num_oscillators;
  }
  return out;
}

inline std::vector<float> SawCarrier(float seconds, float sample_rate, float note) {
  std::vector<float> out(static_cast<size_t>(seconds * sample_rate));
  const float increment = MidiToHz(note) / sample_rate;
  float phase = 0.0f;
  for (float& s : out) {
    phase += increment;
    if (phase >= 1.0f) phase -= 1.0f;
    s = (2.0f * phase - 1.0f) * 0.3f;
  }
  return out;
}

// Formant frequencies (Hz) of the synthetic vowels a, e, i, o, u.
const float kVowelFormants[5][3] = {
  { 800, 1150, 2900 }, { 400, 1600, 2700 }, { 270, 2300, 3000 },
  { 450, 800, 2830 }, { 325, 700, 2530 },
};
const float kVowelBandwidths[3] = { 80, 90, 120 };
const float kVowelGains[3] = { 1.0f, 0.5f, 0.25f };

// Sung vowels: a 130 Hz pulse train through three formant resonators, cycling
// a-e-i-o-u. Each vowel lasts 1.6 s: held for 1.2 s, then a 0.4 s glide.
inline std::vector<float> Vowels(float seconds, float sample_rate) {
  std::vector<float> out(static_cast<size_t>(seconds * sample_rate));
  float y1[3] = { 0 }, y2[3] = { 0 };
  float phase = 0.0f;
  uint32_t rng = 1;
  for (size_t i = 0; i < out.size(); ++i) {
    float t = float(i) / sample_rate / 1.6f;
    int a = int(t) % 5, b = (a + 1) % 5;
    float glide = t - floorf(t);
    glide = glide < 0.75f ? 0.0f : (glide - 0.75f) * 4.0f;
    float f0 = 130.0f * (1.0f + 0.01f * sinf(2.0f * float(M_PI) * 5.0f * i / sample_rate));
    phase += f0 / sample_rate;
    float excitation = 0.0f;
    if (phase >= 1.0f) {
      phase -= 1.0f;
      excitation = 1.0f;
    }
    rng = rng * 1664525u + 1013904223u;
    excitation += 0.02f * (float(rng >> 8) / 16777216.0f - 0.5f);
    float s = 0.0f;
    for (int k = 0; k < 3; ++k) {
      float fc = kVowelFormants[a][k] + (kVowelFormants[b][k] - kVowelFormants[a][k]) * glide;
      float r = expf(-float(M_PI) * kVowelBandwidths[k] / sample_rate);
      float c1 = 2.0f * r * cosf(2.0f * float(M_PI) * fc / sample_rate), c2 = -r * r;
      float y = (1.0f - r) * excitation + c1 * y1[k] + c2 * y2[k];
      y2[k] = y1[k];
      y1[k] = y;
      s += kVowelGains[k] * y;
    }
    out[i] = s * 4.0f;
  }
  return out;
}

#endif  // VOCODER_LAB_SIGNALS_H_
