"""Formant filter Timbre prototype 2, a variant tree for the web build: copies the fork's
lpc_vocoder.h and modulator.cc and hooks in warps/dsp/formant_prototype.h (the layouts,
described there), chosen by the page's test control Timbre layout (web_tests[0]):
now, stepped, smear, drive, plucks (each with the overtones clockwise), sinewave speech.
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
    int formant_layout = 0;         // The prototype's (formant_prototype.h).
    float formant_ccw = 0.0f;
    float formant_cw = 0.0f;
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
""", """    if (s.formant_filter) PrototypeHop(s);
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
""", """    // The prototype's layouts (see variant_formant_timbre2/patch.py).
    const float v = parameters_.variation;
    const int layout = static_cast<int>(web_tests[0]);
    settings.formant_layout = layout;
    if (layout == 0) {
      settings.formant_overtone = max(0.0f, min(1.0f, (v - kTalkingFilterWidth) / kOvertoneRamp));
    } else if (layout == 5) {
      settings.formant_cw = v;
    } else {
      settings.formant_ccw = max(0.0f, min(1.0f, (0.475f - v) / 0.475f));
      settings.formant_cw = max(0.0f, min(1.0f, (v - 0.525f) / 0.475f));
    }
"""),
])

(HERE / 'web_variant.h').write_text("""// The formant filter Timbre prototype 2's test control and diagnostics (see patch.py).
#define VARIANT_TESTS "Timbre layout:now,stepped,smear,drive,plucks,sinewave speech"
#define VARIANT_DIAGNOSTICS(X) \\
  X(formant_f1_played_hz, v.proto_f_hz_[0]) \\
  X(formant_f2_played_hz, v.proto_f_hz_[1])
""", encoding='utf-8', newline='\n')
print('patched')
