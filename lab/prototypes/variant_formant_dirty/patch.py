"""Formant filter dirty-end prototype, a variant tree for the web build on the fork's formant
filter (with the subharmonic): the dirty end's amounts of stepped, coarse grid, bit errors,
overtones, harmonic jumps, resonator drive, sine mix and plucks from test controls 0 to 7
(defaulting to the fork's), and test control 8 for the subharmonic: as the fork (at the vocoder's power, consonants included),
or voiced only (fading out over about 10 ms while the frame played is unvoiced).

Copies lpc_vocoder.h unchanged: it includes "formant_filter.h" from its own directory.
"""
import shutil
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


shutil.copyfile(FORK / 'lpc_vocoder.h', OUT / 'lpc_vocoder.h')

patch('formant_filter.h', [
    ("""  FORMANT_SUB_TWO_OCTAVES,
  FORMANT_EFFECT_LAST
""", """  FORMANT_SUB_TWO_OCTAVES,
  FORMANT_SUB_VOICED_ONLY,  // The prototype's: 1 to fade the sub out when unvoiced.
  FORMANT_EFFECT_LAST
"""),
    ("""    sub_phase_ = sub_increment_ = sub_gain_ = 0.0f;
""", """    sub_phase_ = sub_increment_ = sub_gain_ = 0.0f;
    sub_voiced_ = false;
    sub_voicing_ = 0.0f;
"""),
    ("""    if (refractory_ > 0) --refractory_;
""", """    sub_voiced_ = voiced;
    if (refractory_ > 0) --refractory_;
"""),
    ("""    sub_gain_ = sub_level_ * sqrtf(vocoder_power_);
""", """    // The prototype's voiced only: towards 0 while the frame is unvoiced,
    // about 10 ms.
    sub_voicing_ += 0.05f * ((sub_voiced_ || effects_[FORMANT_SUB_VOICED_ONLY] < 0.5f ? 1.0f : 0.0f) -
                             sub_voicing_);
    sub_gain_ = sub_level_ * sub_voicing_ * sqrtf(vocoder_power_);
"""),
    ("""  float sub_gain_;  // UpdateGains()'s.
""", """  float sub_gain_;  // UpdateGains()'s.
  bool sub_voiced_;    // The prototype's: Hop()'s frame voiced,
  float sub_voicing_;  // and the sub's gain for it, 0 to 1.
"""),
])

patch('modulator.cc', [
    ("""  const float* end = dirty ? kFormantDirty : kFormantPretty;
""", """  // The prototype's: the dirty end's stepped, coarse grid, bit errors,
  // overtones, harmonic jumps, resonator drive, sine mix and plucks from the
  // page's test controls.
  float dirty_end[FORMANT_EFFECT_LAST];
  for (int i = 0; i < FORMANT_EFFECT_LAST; ++i) dirty_end[i] = kFormantDirty[i];
  const int adjustable[8] = { FORMANT_STEPPED, FORMANT_GRID, FORMANT_BIT_ERRORS, FORMANT_OVERTONES,
                              FORMANT_HARMONIC_JUMPS, FORMANT_RESONATOR_DRIVE, FORMANT_SINES,
                              FORMANT_PLUCKS };
  for (int k = 0; k < 8; ++k) dirty_end[adjustable[k]] = web_tests[k];
  const float* end = dirty ? dirty_end : kFormantPretty;
"""),
    ("""  effects[FORMANT_SUB_TWO_OCTAVES] = dirty ? 1.0f : 0.0f;
""", """  effects[FORMANT_SUB_TWO_OCTAVES] = dirty ? 1.0f : 0.0f;
  effects[FORMANT_SUB_VOICED_ONLY] = web_tests[8];
"""),
])

(HERE / 'web_variant.h').write_text("""// The formant filter dirty-end prototype's test controls (see patch.py).
#define VARIANT_TESTS "dirty stepped=0.972;dirty coarse grid=0.970;dirty bit errors=0.944;dirty overtones=0.863;dirty harmonic jumps=0.892;dirty resonator drive=1;dirty sine mix=0.241;dirty plucks=0.249;sub:as now,voiced only"
""", encoding='utf-8', newline='\n')
print('patched')
