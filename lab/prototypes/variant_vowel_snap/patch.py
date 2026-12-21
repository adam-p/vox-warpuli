"""Vowel snap prototype, a variant tree for the web build: in the formant filter zone, the
F1 and F2 that LpcVocoder::FindFormants() measures are pulled toward the nearest vowel of
Peterson & Barney's (1952) ten adult-male averages, before the formant shift moves them.
Test controls (web_tests[]): 0 the snap amount (0 the measured formants, 1 the vowel's,
between them in log frequency), 1 the glide between snapped vowels (0 to 80 ms, a one-pole
on log frequency). The nearest vowel is by distance in octaves, F2's weighted half, and
changes only once another vowel is kSnapHysteresis octaves nearer. The resonators' gains
stay the voice's envelope at the measured formants (shifted), not at the snapped ones, so
that a formant keeps its strength wherever it is moved.

Writes warps/dsp/lpc_vocoder.h from the repository's, and copies the headers it includes
from its own directory (formant_filter.h, lanes.h, and log2.h) unchanged.

  uv run prototypes/variant_vowel_snap/patch.py
"""
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
SOURCE = REPO / 'warps' / 'dsp'
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)


def patch(name, pairs):
    s = (SOURCE / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


for name in ['formant_filter.h', 'lanes.h', 'log2.h']:
    shutil.copyfile(SOURCE / name, OUT / name)

patch('lpc_vocoder.h', [
    # The page's test controls, defined in web/warps_web.cc.
    ("""#include "lanes.h"
""", """#include "lanes.h"

extern float web_tests[];
"""),
    # The snap's state starts empty.
    ("""    formant_hz_[0] = 500.0f;
    formant_hz_[1] = 1500.0f;
""", """    formant_hz_[0] = 500.0f;
    formant_hz_[1] = 1500.0f;
    snap_vowel_ = -1;
    measured_hz_[0] = 500.0f;
    measured_hz_[1] = 1500.0f;
"""),
    # Snapped before the formant shift; the gains from the measured formants.
    ("""      if (finite && f1 > 0.0f && f2 > 0.0f) {
        formant_hz_[0] = f1 * analysis_formant_shift_;
        formant_hz_[1] = f2 * analysis_formant_shift_;
        float envelope[kMaxOrder + 1];
        StepUp(frame->k, modulator_order_, envelope);
        for (int i = 0; i < 2; ++i) {
          formant_amplitude_[i] = 1.0f / std::max(1e-6f,
              Magnitude(envelope, modulator_order_, 2.0f * float(M_PI) * formant_hz_[i] / sample_rate_));
        }
      }""", """      if (finite && f1 > 0.0f && f2 > 0.0f) {
        measured_hz_[0] = f1;
        measured_hz_[1] = f2;
        SnapVowel(&f1, &f2);
        formant_hz_[0] = f1 * analysis_formant_shift_;
        formant_hz_[1] = f2 * analysis_formant_shift_;
        float envelope[kMaxOrder + 1];
        StepUp(frame->k, modulator_order_, envelope);
        for (int i = 0; i < 2; ++i) {
          formant_amplitude_[i] = 1.0f / std::max(1e-6f,
              Magnitude(envelope, modulator_order_,
                        2.0f * float(M_PI) * measured_hz_[i] * analysis_formant_shift_ / sample_rate_));
        }
      }"""),
    # The vowels and the snap.
    ("""  // The step-up recursion: k[1..order] -> a[0..order], A(z) = 1 + a1 z^-1 + ...""",
     """  // The prototype's vowel snap (see patch.py): Peterson & Barney's (1952)
  // adult-male averages of F1 and F2, in Hz.
  static constexpr int kSnapVowels = 10;
  static constexpr float kSnapHysteresis = 0.08f;  // Octaves.
  static constexpr float kSnapF2Weight = 0.5f;
  static constexpr float kSnapMaxGlideSeconds = 0.08f;

  static const float* SnapVowelHz(int vowel) {
    static const float vowels[kSnapVowels][2] = {
      { 270.0f, 2290.0f },  // i, heed
      { 390.0f, 1990.0f },  // I, hid
      { 530.0f, 1840.0f },  // E, head
      { 660.0f, 1720.0f },  // ae, had
      { 730.0f, 1090.0f },  // a, hod
      { 570.0f, 840.0f },   // open o, hawed
      { 440.0f, 1020.0f },  // U, hood
      { 300.0f, 870.0f },   // u, who'd
      { 640.0f, 1190.0f },  // wedge, hud
      { 490.0f, 1350.0f },  // er, heard
    };
    return vowels[vowel];
  }

  float SnapDistance(float log_f1, float log_f2, int vowel) const {
    const float* v = SnapVowelHz(vowel);
    const float d1 = log_f1 - log2f(v[0]);
    const float d2 = log_f2 - log2f(v[1]);
    return sqrtf(d1 * d1 + kSnapF2Weight * d2 * d2);
  }

  void SnapVowel(float* f1, float* f2) {
    const float amount = web_tests[0];
    const float log_f[2] = { log2f(*f1), log2f(*f2) };
    int nearest = 0;
    float nearest_distance = 1e9f;
    for (int v = 0; v < kSnapVowels; ++v) {
      const float d = SnapDistance(log_f[0], log_f[1], v);
      if (d < nearest_distance) {
        nearest_distance = d;
        nearest = v;
      }
    }
    const bool start = snap_vowel_ < 0;
    if (start || nearest_distance <
        SnapDistance(log_f[0], log_f[1], snap_vowel_) - kSnapHysteresis) {
      snap_vowel_ = nearest;
    }
    const float glide = web_tests[1] * kSnapMaxGlideSeconds;
    const float coefficient = glide <= 0.0f
        ? 1.0f : 1.0f - expf(-kHop / (sample_rate_ * glide));
    for (int i = 0; i < 2; ++i) {
      const float target = log2f(SnapVowelHz(snap_vowel_)[i]);
      if (start) snap_log_hz_[i] = target;
      snap_log_hz_[i] += coefficient * (target - snap_log_hz_[i]);
    }
    if (amount > 0.0f) {
      *f1 = exp2f(log_f[0] + amount * (snap_log_hz_[0] - log_f[0]));
      *f2 = exp2f(log_f[1] + amount * (snap_log_hz_[1] - log_f[1]));
    }
  }

  // The step-up recursion: k[1..order] -> a[0..order], A(z) = 1 + a1 z^-1 + ..."""),
    ("""  float formant_amplitude_[2];
  std::complex<float> formant_roots_[kFormantOrder];""",
     """  float formant_amplitude_[2];
  std::complex<float> formant_roots_[kFormantOrder];
  int snap_vowel_;         // The nearest vowel, or -1 before the first.
  float snap_log_hz_[2];   // The snapped F1 and F2, gliding, in octaves.
  float measured_hz_[2];   // The last F1 and F2 measured, unshifted."""),
])
print('patched', OUT / 'lpc_vocoder.h')
