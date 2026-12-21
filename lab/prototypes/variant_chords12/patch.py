"""Twelve chords prototype, a variant tree for the web build: the chords zone's Timbre picks
one of twelve chords, one chord a step, with no voicing or sub-octave within a step. The
steps' centres are evenly spaced with the first and last at the knob's ends (chord n at
n / 11 of Timbre: with the knob fully counter-clockwise, about n x 0.45 V of Timbre CV if
the jack reads +-5 V, not measured), so that a sequencer's voltages can sit in the middle
of each. Sevenths and the sixth are shell voicings (root, third, seventh or sixth; no fifth),
in the two upper-note slots. Just intonation, as before. Test controls (web_tests[]): 0 the
voicing for every chord (close, or open: the upper notes over two octaves), 1 the
sub-octave's level (0 none, 1 the firmware's full sub-octave at a step's end).

Writes warps/dsp/chords.h from the repository's.

  uv run prototypes/variant_chords12/patch.py
"""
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


patch('chords.h', [
    ("""// A value from 0 to 1 picks one of kChords in equal steps, and within its
// step the voicing: close below kOpenFrom, open (the upper notes spread over
// two octaves) from there, and from kSubFrom an octave below the root fading
// in, to its full level at the step's end. The chord and the voicing change
// only once the value is kHysteresis past a boundary, so that a noisy pot or
// CV does not flicker between them.""",
     """// The prototype's (see prototypes/variant_chords12/patch.py): a value from 0
// to 1 picks one of kChords, chord n centred at n / (kChords - 1), the first
// and last at the ends; the voicing and the sub-octave's level are the page's
// test controls (web_tests[0] and [1]). The chord changes only once the value
// is kHysteresis past a boundary, so that a noisy pot or CV does not flicker
// between them."""),
    ("""#include "warps/dsp/lanes.h"
""", """#include "warps/dsp/lanes.h"

extern float web_tests[];  // The page's test controls, in web/warps_web.cc.
"""),
    ("""  static const int kChords = 6;""", """  static const int kChords = 12;"""),
    ("""      { "unison", { 0.0f, 0.0f }, { 0.0f, 0.0f } },
      { "fifth", { 1.5f, 0.0f }, { 3.0f, 0.0f } },
      { "fifth and octave", { 1.5f, 2.0f }, { 2.0f, 3.0f } },
      { "major", { 1.25f, 1.5f }, { 1.5f, 2.5f } },
      { "minor", { 1.2f, 1.5f }, { 1.5f, 2.4f } },
      { "sus4", { 4.0f / 3.0f, 1.5f }, { 1.5f, 8.0f / 3.0f } },""",
     """      { "unison", { 0.0f, 0.0f }, { 0.0f, 0.0f } },
      { "fifth", { 1.5f, 0.0f }, { 3.0f, 0.0f } },
      { "fifth and octave", { 1.5f, 2.0f }, { 2.0f, 3.0f } },
      { "sus2", { 9.0f / 8.0f, 1.5f }, { 1.5f, 9.0f / 4.0f } },
      { "sus4", { 4.0f / 3.0f, 1.5f }, { 1.5f, 8.0f / 3.0f } },
      { "major", { 1.25f, 1.5f }, { 1.5f, 2.5f } },
      { "major 6", { 1.25f, 5.0f / 3.0f }, { 5.0f / 3.0f, 2.5f } },
      { "major 7", { 1.25f, 15.0f / 8.0f }, { 15.0f / 8.0f, 2.5f } },
      { "dominant 7", { 1.25f, 7.0f / 4.0f }, { 7.0f / 4.0f, 2.5f } },
      { "minor", { 1.2f, 1.5f }, { 1.5f, 2.4f } },
      { "minor 7", { 1.2f, 9.0f / 5.0f }, { 9.0f / 5.0f, 2.4f } },
      { "diminished", { 1.2f, 7.0f / 5.0f }, { 7.0f / 5.0f, 2.4f } },"""),
    ("""    const float position = value * kChords;
    const float margin = kHysteresis * kChords;
    if (position < chord_ - margin || position > chord_ + 1 + margin) {
      chord_ = std::max(0, std::min(kChords - 1, static_cast<int>(position)));
    }
    const float within = std::max(0.0f, std::min(1.0f, position - chord_));
    open_ = open_ ? within > kOpenFrom - margin : within > kOpenFrom + margin;
    sub_ = std::max(0.0f, std::min(1.0f, (within - kSubFrom) / (1.0f - kSubFrom)));""",
     """    const float position = value * (kChords - 1) + 0.5f;
    const float margin = kHysteresis * (kChords - 1);
    if (position < chord_ - margin || position > chord_ + 1 + margin) {
      chord_ = std::max(0, std::min(kChords - 1, static_cast<int>(position)));
    }
    open_ = web_tests[0] > 0.5f;
    sub_ = std::max(0.0f, std::min(1.0f, web_tests[1]));"""),
    ("""  static constexpr float kOpenFrom = 0.35f;  // Of a chord's step.
  static constexpr float kHysteresis = 0.005f;  // Of the value.
  static constexpr float kSubFrom = 0.6f;
""", """  static constexpr float kHysteresis = 0.005f;  // Of the value.
"""),
])
print('patched', OUT / 'chords.h')
