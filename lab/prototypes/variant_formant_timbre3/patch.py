"""Formant filter Timbre prototype 3, a variant tree for the web build: copies the fork's
lpc_vocoder.h and modulator.cc and hooks in warps/dsp/formant_prototype.h, a slider per
ingredient of a "decayed transmission" (described there), from web_tests[] through Settings::formant_tests. Timbre is
unused in the formant filter zone.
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
    int formant_layout = 0;         // 1: the prototype's (formant_prototype.h),
    const float* formant_tests = nullptr;  // with its sliders.
"""),
    ("""    formant_leveler_ = 1.0f;
    analysis_pending_.store(false);
""", """    formant_leveler_ = 1.0f;
    PrototypeInit();
    analysis_pending_.store(false);
"""),
    ("""  void TuneFormants(float t, const Settings& s) {
""", """  void TuneFormants(float t, const Settings& s) {
    if (s.formant_layout != 0) {
      TunePrototype(t, s);
      return;
    }
"""),
    ("""      if (s.formant_filter) voice = FormantVoice(e * modulator_gain, voice);
""", """      if (s.formant_filter) {
        voice = s.formant_layout != 0 ? PrototypeVoice(e * modulator_gain, voice, s)
                                      : FormantVoice(e * modulator_gain, voice);
      }
"""),
    ("""    analysis_formant_shift_ = s.formant_shift;
    analysis_freeze_ = s.freeze;
""", """    if (s.formant_filter && s.formant_layout != 0) PrototypeHop(s);
    analysis_formant_shift_ = s.formant_shift;
    analysis_freeze_ = s.freeze;
"""),
    ("""  float formant_leveler_;
};
""", """  float formant_leveler_;

#include "warps/dsp/formant_prototype.h"
};
"""),
])

patch('modulator.cc', [
    ("""    settings.formant_overtone = max(0.0f, min(1.0f,
        (parameters_.variation - kTalkingFilterWidth) / kOvertoneRamp));
""", """    settings.formant_layout = 1;  // The prototype's (variant_formant_timbre3/patch.py).
    settings.formant_tests = web_tests;
"""),
])

(HERE / 'web_variant.h').write_text("""// The formant filter Timbre prototype 3's test controls and diagnostics (see patch.py);
// page.py adds the two stage orders as test controls 11 and 12.
#define VARIANT_TESTS "smear;stepped;coarse grid;bit errors;overtones;harmonic jumps;dropouts;resonator drive;sine mix;plucks;output drive"
#define VARIANT_DIAGNOSTICS(X) \\
  X(formant_f1_played_hz, v.proto_f_hz_[0]) \\
  X(formant_f2_played_hz, v.proto_f_hz_[1])
""", encoding='utf-8', newline='\n')
print('patched')
