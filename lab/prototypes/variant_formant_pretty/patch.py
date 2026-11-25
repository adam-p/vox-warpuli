"""Formant filter ends prototype, a variant tree for the web build on the fork's formant filter:
one end's amounts of every effect from test controls 0 to 10: smear, stepped, coarse grid, bit
errors, overtones, harmonic jumps, resonator drive, sine mix, plucks, output drive, subharmonic.
Test control 14 says which end (0 pretty, 1 dirty); page.py's buttons set it and load the fork's
amounts. Test controls 11 to 13 set the choir's digital effect at that end, by Swarm's code: its
stutter, the carrier's sample rate and the output's, 1 being the depth the choir reaches at its
knob's ends.

Copies lpc_vocoder.h and formant_filter.h unchanged: lpc_vocoder.h includes
"formant_filter.h" from its own directory.
"""
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)
shutil.copyfile(FORK / 'lpc_vocoder.h', OUT / 'lpc_vocoder.h')
shutil.copyfile(FORK / 'formant_filter.h', OUT / 'formant_filter.h')

s = (FORK / 'modulator.cc').read_bytes().decode('utf-8').replace('\r\n', '\n')


def replace(old, new):
    global s
    assert s.count(old) == 1, old
    s = s.replace(old, new)


replace("  const float* end = dirty ? kFormantDirty : kFormantPretty;\n", """  // The prototype's: the end being edited (test control 14: 0 pretty, 1
  // dirty) takes its amounts from the page's test controls.
  float edited_end[FORMANT_EFFECT_LAST];
  for (int i = 0; i < FORMANT_EFFECT_LAST; ++i) {
    edited_end[i] = i < FORMANT_SUB_SQUARE ? web_tests[i] : 0.0f;
  }
  const float* end = dirty == (web_tests[14] > 0.5f) ? edited_end
      : dirty ? kFormantDirty : kFormantPretty;
""")

replace("  if (dirty) {\n    digital->stutter", """  // The prototype's: the end being edited takes its digital effect from the
  // page's test controls; 1 is the choir's depth at its knob's ends
  // (kMaxDigital 0.85 gives these).
  if (dirty == (web_tests[14] > 0.5f)) {
    digital->stutter = ramp * ramp * web_tests[11] * 0.85f;
    digital->carrier_amount = ramp * ramp * web_tests[12] * 0.8333f;
    digital->output_amount = ramp * ramp * web_tests[13] * 0.7f;
  } else if (dirty) {
    digital->stutter""")

(OUT / 'modulator.cc').write_bytes(s.encode('utf-8'))

(HERE / 'web_variant.h').write_text("""// The formant filter ends prototype's test controls (see patch.py).
#define VARIANT_TESTS "smear=0.588;stepped=0.159;coarse grid=0.147;bit errors=0.721;overtones=0.452;harmonic jumps=0;resonator drive=0.191;sine mix=0.277;plucks=0.134;output drive=0.345;subharmonic=0.155;choir stutter=0;choir carrier rate=0;choir output rate=0;sliders edit:pretty,dirty"
""", encoding='utf-8', newline='\n')
print('patched')
