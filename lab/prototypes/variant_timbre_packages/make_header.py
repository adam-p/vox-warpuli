"""Version 4 of the hold+Timbre prototype's header, from version 3's (copied here): the Timbre
packages. The page's controls are only the packages'; the version 3 effects they use keep their
code, reading the amounts the packages set for the block (Effective()) in place of the page's."""
from pathlib import Path

HERE = Path(__file__).resolve().parent
p = HERE / 'warps/dsp/hold_timbre_prototype.h'
s = p.read_bytes().decode('utf-8')

reps = [
    ("""// The hold+Timbre prototype (web build only): every idea from
// vocoder-lab/docs/hold-timbre-ideas.md that might sound interesting, each on
// a test control of the page (web_tests[], in the order of PrototypeTest and
// of VARIANT_TESTS in web_variant.h). At the controls' defaults the module's
// own code runs, so the page sounds exactly as the firmware.
""",
     """// The Timbre packages prototype (web build only), version 4 of the hold+Timbre
// prototype: packages of the effects from version 3 at Timbre's ends. The
// page's controls (web_tests[], from T_PACKAGE_CCW on, in the order of
// VARIANT_TESTS in web_variant.h) are only the packages'; the effects before
// them read the amounts SetPackages() sets for each block. At the controls'
// defaults the module's own code runs, so the page sounds exactly as the
// firmware.
"""),
    ("""  T_JITTER, T_SHIMMER, T_FRY,
""", """  T_JITTER, T_SHIMMER, T_FRY, T_UNDER,
"""),
    ("""  T_SYLLABLE_PITCH, T_PLUCK, T_STRING, T_STRING_DECAY, T_STRING_BRIGHTNESS,
  T_LAST
};""", """  T_SYLLABLE_PITCH, T_PLUCK, T_STRING, T_STRING_DECAY, T_STRING_BRIGHTNESS,
  // The page's controls: the package on each side of Timbre, whether the
  // zone's own Timbre effect stays under it, and each package's amounts at
  // the side's end.
  T_PACKAGE_CCW, T_PACKAGE_CW, T_ZONE_EFFECT,
  T_ROUGH_BREATH, T_ROUGH_SHIMMER, T_ROUGH_JITTER, T_ROUGH_FRY,
  T_SUB_FRY, T_SUB_UNDER,
  T_HUM_SMEAR, T_HUM_FRY,
  T_LAST
};

enum Package { PACKAGE_NONE, PACKAGE_ROUGH, PACKAGE_SUB, PACKAGE_HUM };"""),
    ("""  0.0f, 0.0f, 0.0f,
  0.5f, 0.0f, 0.25f, 0.0f,
  0.0f, 0.0f, 0.0f, 0.7f, 0.9f,
};

inline float Test(PrototypeTest t) { return web_tests[t]; }
""", """  0.0f, 0.0f, 0.0f, 0.0f,
  0.5f, 0.0f, 0.25f, 0.0f,
  0.0f, 0.0f, 0.0f, 0.7f, 0.9f,
  0.0f, 0.0f, 0.0f,
  0.5f, 0.6f, 0.8f, 0.3f,
  0.5f, 0.6f,
  0.4f, 0.2f,
};

// The effects' amounts for this block, set by HoldTimbrePrototype::SetPackages().
inline float* Effective() {
  static float effective[T_PACKAGE_CCW];
  return effective;
}

inline float Test(PrototypeTest t) {
  return t >= T_PACKAGE_CCW ? web_tests[t - T_PACKAGE_CCW] : Effective()[t];
}
"""),
    ("""inline bool Changed(PrototypeTest t) { return fabsf(web_tests[t] - kTestDefaults[t]) > 1e-4f; }""",
     """inline bool Changed(PrototypeTest t) { return fabsf(Test(t) - kTestDefaults[t]) > 1e-4f; }"""),
    ("""    for (int t = 0; t < T_LAST; ++t) web_tests[t] = kTestDefaults[t];
""", """    for (int t = 0; t < T_PACKAGE_CCW; ++t) Effective()[t] = kTestDefaults[t];
    for (int t = T_PACKAGE_CCW; t < T_LAST; ++t) web_tests[t - T_PACKAGE_CCW] = kTestDefaults[t];
    package_ = PACKAGE_NONE;
    under_sign_ = 1.0f;
    under_next_ = 0.0f;
"""),
    # The octave under: a square at half the note, from the same period count as the fry.
    ("""    const float follow = 1.0f - expf(-1.0f / (0.02f * sample_rate_));
    for (size_t i = 0; i < size; ++i) {
      period_phase_ += increment;
      if (period_phase_ >= 1.0f) {
        period_phase_ -= 1.0f;
        ++period_count_;
""", """    const float follow = 1.0f - expf(-1.0f / (0.02f * sample_rate_));
    const float under = Test(T_UNDER);
    const float under_makeup = 1.0f / sqrtf(1.0f + under * under);
    for (size_t i = 0; i < size; ++i) {
      // The octave under, a square at half the note, its edges band-limited
      // (polyBLEP, one sample late).
      float under_sample = under_next_;
      under_next_ = 0.0f;
      period_phase_ += increment;
      if (period_phase_ >= 1.0f) {
        period_phase_ -= 1.0f;
        ++period_count_;
        const float t = period_phase_ / increment;
        const float sign = (period_count_ & 1) ? -1.0f : 1.0f;
        const float step = sign - under_sign_;
        under_sample += step * 0.5f * t * t;
        under_next_ -= step * 0.5f * (1.0f - t) * (1.0f - t);
        under_sign_ = sign;
"""),
    ("""      if (shimmer > 0.0f || fry > 0.0f) x *= period_gain_;
""", """      under_next_ += under_sign_;
      if (shimmer > 0.0f || fry > 0.0f) x *= period_gain_;
      if (under > 0.0f) x = under_makeup * (x + under * sqrtf(carrier_power_) * under_sample);
"""),
    ("""    return Changed(T_BREATH) || Changed(T_SHIMMER) || Changed(T_FRY) || Changed(T_JITTER);
  }
""", """    return Changed(T_BREATH) || Changed(T_SHIMMER) || Changed(T_FRY) || Changed(T_JITTER) ||
        Changed(T_UNDER);
  }

  // The packages, once a block before anything reads the effects: the
  // package on Timbre's side, from nothing within kPackageNoon of noon to its
  // amounts at the side's end, in proportion to the turn (the rough
  // package's fry only over the second half of it).
  void SetPackages(float timbre) {
    float* e = Effective();
    for (int t = 0; t < T_PACKAGE_CCW; ++t) e[t] = kTestDefaults[t];
    package_ = static_cast<int>(Test(timbre >= 0.5f ? T_PACKAGE_CW : T_PACKAGE_CCW) + 0.5f);
    const float d = std::max(0.0f, std::min(1.0f,
        (fabsf(timbre - 0.5f) - kPackageNoon) / (0.5f - kPackageNoon)));
    const float late = std::max(0.0f, 2.0f * d - 1.0f);
    switch (package_) {
      case PACKAGE_ROUGH:
        e[T_BREATH] = d * Test(T_ROUGH_BREATH);
        e[T_SHIMMER] = d * Test(T_ROUGH_SHIMMER);
        e[T_JITTER] = d * Test(T_ROUGH_JITTER);
        e[T_FRY] = late * Test(T_ROUGH_FRY);
        break;
      case PACKAGE_SUB:
        e[T_FRY] = d * Test(T_SUB_FRY);
        e[T_UNDER] = d * Test(T_SUB_UNDER);
        break;
      case PACKAGE_HUM:
        e[T_SMEAR] = d * Test(T_HUM_SMEAR);
        e[T_FRY] = d * Test(T_HUM_FRY);
        break;
      default:
        break;
    }
  }

  // The Timbre the zone itself gets: unchanged, unless the side has a
  // package and the zone's own effect is replaced. Then the zone's neutral
  // place (the vocoder's is fully counter-clockwise), but in the choir
  // clockwise only up to where the digital effect begins, keeping the swarm,
  // the octaves and the phaser. The chords zone's Timbre picks the chord, so
  // it stays.
  float ZoneTimbre(float timbre, bool vocoder, bool choir, bool chords) const {
    if (package_ == PACKAGE_NONE || Test(T_ZONE_EFFECT) < 0.5f || chords) return timbre;
    if (vocoder) return 0.0f;
    if (choir && timbre >= 0.5f) return std::min(timbre, kChoirDigitalStart);
    return 0.5f;
  }
"""),
    ("""  float jitter_;
  float carrier_power_;
""", """  float jitter_;
  float carrier_power_;
  int package_;
  float under_sign_, under_next_;
  static constexpr float kPackageNoon = 0.04f;
  static constexpr float kChoirDigitalStart = 0.82f;  // Swarm::GetShape().
"""),
]
for old, new in reps:
    assert s.count(old) == 1, old[:80]
    s = s.replace(old, new)
p.write_bytes(s.encode('utf-8'))
print('header ok')
