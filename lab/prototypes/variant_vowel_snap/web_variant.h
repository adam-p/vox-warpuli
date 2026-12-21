// The vowel snap prototype's test controls and diagnostics (see patch.py).
#define VARIANT_TESTS "#Vowel snap;snap amount=1;snap glide=0.25"
#define VARIANT_DIAGNOSTICS(X) \
  X(snap_vowel, static_cast<float>(modulator.vocoder_.snap_vowel_)) \
  X(measured_f1_hz, modulator.vocoder_.measured_hz_[0]) \
  X(measured_f2_hz, modulator.vocoder_.measured_hz_[1])
