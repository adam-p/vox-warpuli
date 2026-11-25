"""FM carrier ratios and movement prototype: a variant tree for the web build on the fork
(lpc-vocoder, which has the FM carrier).

The FM ratio (the page's FM ratio row, or hold and turn Timbre) gains x0.71, x2.76, x3.5, x4 and
x5: eleven steps in ascending order (x0.5, x0.71, x1, x1.41, x1.5, x2, x2.76, x3, x3.5, x4, x5),
x2 still the default. The FM carrier's fixed values become test controls: 0 depth (index
8 x depth radians; default 0.6, the firmware's), 1 feedback (1.5 x radians; default 0.5), 2
movement (the share of the index swept away; default 0.4), 3 movement period (16^x seconds:
1 to 16 s; default 0.5, 4 s, the firmware's).
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps')
OUT = HERE / 'warps'


def patched(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old)
        s = s.replace(old, new)
    (OUT / name).parent.mkdir(parents=True, exist_ok=True)
    (OUT / name).write_bytes(s.encode('utf-8'))


patched('dsp/fm_voice.h', [
    ('''const int kNumFmRatios = 6;
const float kFmRatios[kNumFmRatios] = { 0.5f, 1.0f, 1.41421356f, 1.5f, 2.0f, 3.0f };''',
     '''const int kNumFmRatios = 11;
const float kFmRatios[kNumFmRatios] = {
  0.5f, 0.70710678f, 1.0f, 1.41421356f, 1.5f, 2.0f, 2.76f, 3.0f, 3.5f, 4.0f, 5.0f };'''),
])

patched('ui.cc', [
    ('''const int32_t kDefaultFmRatio = 4;''', '''const int32_t kDefaultFmRatio = 5;'''),
    ('''    // The ratio: red, yellow, green, cyan, blue, magenta from x0.5 to x3.
    static const uint8_t kRatioColours[kNumFmRatios][3] = {
      { 255, 0, 0 }, { 255, 200, 0 }, { 0, 255, 0 },
      { 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 } };''',
     '''    // The ratio: round the colour wheel from red at x0.5 to magenta at x5.
    static const uint8_t kRatioColours[kNumFmRatios][3] = {
      { 255, 0, 0 }, { 255, 100, 0 }, { 255, 200, 0 }, { 150, 255, 0 }, { 0, 255, 0 },
      { 0, 255, 150 }, { 0, 255, 255 }, { 0, 120, 255 }, { 0, 0, 255 }, { 150, 0, 255 },
      { 255, 0, 255 } };'''),
])

patched('dsp/modulator.cc', [
    ('''  fm_movement_phase_ += size * kFmMovementHz / sample_rate_;''',
     '''  // The prototype's test controls (see patch.py).
  const float period = powf(16.0f, web_tests[3]);
  fm_movement_phase_ += size / (period * sample_rate_);'''),
    ('''  fm.index = kFmIndex * (1.0f - kFmMovement * sweep);
  fm.feedback = kFmFeedback;''', '''  fm.index = 8.0f * web_tests[0] * (1.0f - web_tests[2] * sweep);
  fm.feedback = 1.5f * web_tests[1];'''),
])

(HERE / 'web_variant.h').write_text(
    '// The FM ratios and movement prototype\'s test controls (see patch.py).\n'
    '#define VARIANT_TESTS "depth=0.6;feedback=0.5;movement=0.4;movement period=0.5"\n',
    encoding='utf-8', newline='\n')
print('patch ok')
