"""Formant filter Timbre prototype, a variant tree for the web build: copies the fork's
lpc_vocoder.h and modulator.cc with three Timbre layouts for the formant filter zone,
chosen by the page's test control Timbre layout (web_tests[0]):

now: as the fork: talking filter to 0.1, then the overtone amount rises to 1 by 0.9.
squeeze: the overtone amount rises from 0.05 to kModemOvertone at the knob's end: the
  whole knob from the talking filter to what Adam liked at about 12:30 (Timbre 0.55),
  and no further, so F2's Q stops near 24.
mirror: noon (0.45 to 0.55) the talking filter; clockwise F2's overtone amount rises to
  kModemOvertone at the end, as squeeze; counterclockwise the same on F1: F1 snaps to a
  harmonic of the note (the second or higher), narrows and rises by the same boost.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)


def patch(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


patch('lpc_vocoder.h', [
    ("""    float formant_overtone = 0.0f;  // 0: talking filter; 1: overtone singing.
""", """    float formant_overtone = 0.0f;  // 0: talking filter; 1: overtone singing.
    float formant_f1_overtone = 0.0f;  // The same on F1 (the prototype's mirror).
"""),
    ("""    float overtone = s.formant_overtone;
    float note_hz = sample_rate_ / std::max(s.formant_period, 2.0f);
    float f1 = Lerp(previous_.formant_hz[0], current_.formant_hz[0], t);
""", """    float overtone = s.formant_overtone;
    float note_hz = sample_rate_ / std::max(s.formant_period, 2.0f);
    float f1_heard = Lerp(previous_.formant_hz[0], current_.formant_hz[0], t);
    // F1's overtone, as F2's below.
    const float overtone1 = s.formant_f1_overtone;
    float snap1 = std::min(1.0f, overtone1 / 0.6f);
    snap1 = snap1 * snap1 * (3.0f - 2.0f * snap1);
    const float ratio1 = f1_heard / note_hz;
    if (fabsf(ratio1 - formant_harmonic1_) > kHarmonicHysteresis) {
      formant_harmonic1_ = roundf(ratio1);
    }
    const float harmonic1 = std::max(2.0f, formant_harmonic1_) * note_hz;
    float f1 = f1_heard * powf(harmonic1 / f1_heard, snap1);
    f1 = std::min(f1, 0.45f * sample_rate_);
    const float narrow1 = std::max(3.0f, f1 / (kOvertoneBandwidth * note_hz));
    formant_f1_played_hz_ = f1;
"""),
    ("""    formant_q_[0] = 3.0f * powf(8.0f / 3.0f, overtone);
""", """    formant_q_[0] = overtone1 > 0.0f
        ? std::min(kMaxFormantQ, 3.0f * powf(narrow1 / 3.0f, overtone1))
        : 3.0f * powf(8.0f / 3.0f, overtone);
"""),
    ("""    formant_gain_[0] = Lerp(previous_.formant_amplitude[0], current_.formant_amplitude[0], t);
""", """    formant_gain_[0] = Lerp(previous_.formant_amplitude[0], current_.formant_amplitude[0], t) *
        powf(10.0f, kOvertoneBoostDb * snap1 / 20.0f);
"""),
    ("""    formant_overtone_ = 0.0f;
""", """    formant_overtone_ = 0.0f;
    formant_harmonic1_ = 0.0f;
    formant_f1_played_hz_ = 0.0f;
"""),
    ("""  float formant_harmonic_;   // The harmonic F2 snaps to.
""", """  float formant_harmonic_;   // The harmonic F2 snaps to.
  float formant_harmonic1_;  // The prototype's: the harmonic F1 snaps to,
  float formant_f1_played_hz_;  // and F1 as played.
"""),
])

patch('modulator.cc', [
    ("""    settings.formant_overtone = max(0.0f, min(1.0f,
        (parameters_.variation - kTalkingFilterWidth) / kOvertoneRamp));
""", """    // The prototype's layouts (see variant_formant_timbre/patch.py).
    const float v = parameters_.variation;
    const float kModemOvertone = 0.56f;
    const int layout = static_cast<int>(web_tests[0]);
    if (layout == 0) {
      settings.formant_overtone = max(0.0f, min(1.0f, (v - kTalkingFilterWidth) / kOvertoneRamp));
    } else if (layout == 1) {
      settings.formant_overtone = kModemOvertone * max(0.0f, min(1.0f, (v - 0.05f) / 0.95f));
    } else {
      settings.formant_overtone = kModemOvertone * max(0.0f, min(1.0f, (v - 0.55f) / 0.45f));
      settings.formant_f1_overtone = kModemOvertone * max(0.0f, min(1.0f, (0.45f - v) / 0.45f));
    }
"""),
])

(HERE / 'web_variant.h').write_text("""// The formant filter Timbre prototype's test control and diagnostics (see patch.py).
#define VARIANT_TESTS "Timbre layout:now,squeeze,mirror"
#define VARIANT_DIAGNOSTICS(X) \\
  X(formant_f1_played_hz, v.formant_f1_played_hz_)
""", encoding='utf-8', newline='\n')
print('patched')
