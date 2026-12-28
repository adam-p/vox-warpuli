"""Stored voice prototype, a variant tree for the web build: something to hear with nothing
patched into input 2. Two ideas, chosen by the page's test controls (web_tests[], see
web_variant.h):

- Stored voice: a sentence stored in flash as LPC frames (or, to compare, as 4-bit audio, or
  the recording itself), made audio again and put where input 2 comes in, ahead of every
  analysis, so that every zone and control works on it (StoredVoice). Input 1's triggers
  play its syllables instead of working the freeze switch; the Level 2 knob and CV pick the
  syllable, and with the knob fully counter-clockwise the sentence runs in order.
- Filled freeze: the freeze switch's rings (LpcVocoder's and the channel vocoder's) filled
  at power-up with the sentence's opening, so that the button has something to hold. The
  first sound in input 2 empties them.

web_tests[]: 0 the stored voice, the filled freeze, or neither; 1 whether the page's voice is
patched into input 2; 2 the stored voice's format; 3 whether a syllable is stretched to the
time between triggers; 4 a ramp LFO as if patched into the Algorithm CV, in the filled
freeze, and 5 its speed, a quarter to four times the voice's, 0.5 its own.

FillFreezeRings() plays the opening through the firmware's own analyses, once in the formant
filter zone (whose LPC frames keep the formants too) and once in the channel vocoder's; it
sets the rings' counts directly, which the web build allows (web/warps_web.cc reads the
headers with their private members public).

Writes warps/cv_scaler.cc and warps/dsp/{modulator.cc,modulator.h,parameters.h} from the
repository's; stored_voice.h beside them is written by hand, and stored_voice_data.h by
voice_data.py.

  uv run prototypes/variant_stored_voice/patch.py
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def patch(name, pairs):
    s = (REPO / 'warps' / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new)
    out = HERE / 'warps' / name
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(s.encode('utf-8'))


patch('dsp/parameters.h', [
    ("""  bool modulator_boost;
""", """  bool modulator_boost;
  // The prototype's: the stored voice's syllable, from Level 2, from 0 to 1
  // over them, or -1 for none (the sentence in order).
  float stored_selection;
"""),
])
patch('cv_scaler.cc', [
    ("""  boost_ = level_2_db > (boost_ ? kBoostOffDb : kBoostOnDb);
""", """  // The stored voice's syllable: the knob plus the CV, 5 V the whole range.
  const float selection = level_2 + level_2_volts / 5.0f;
  p->stored_selection = level_2_envelope_ && level_2_volts < 0.1f
      ? -1.0f : max(0.0f, min(1.0f, selection));
  boost_ = level_2_db > (boost_ ? kBoostOffDb : kBoostOnDb);
"""),
])
patch('dsp/modulator.h', [
    ("""#include "warps/dsp/pitch_tracker.h"
""", """#include "warps/dsp/pitch_tracker.h"
#include "warps/dsp/stored_voice.h"
"""),
    ("""  // out: the input at gain, averaged; dry: the same without the average.
""", """  bool open() const { return hold_ > 0; }

  // out: the input at gain, averaged; dry: the same without the average.
"""),
    ("""  void FreezeFromInput1(const ShortFrame* input, size_t size);
""", """  void FreezeFromInput1(const ShortFrame* input, size_t size);
  // The prototype's (see patch.py).
  void PlayStoredVoice(float* modulator, float* aux_output, size_t size);
  void FillFreezeRings();
  void EmptyFreezeRings();

  StoredVoice stored_voice_;
  bool stored_playing_;
  bool stored_trigger_;
  int32_t stored_trigger_hold_off_;  // Samples.
  float stored_hit_;  // The last hit's level, dying away.
  float stored_hit_decay_;
  int32_t stored_settling_;  // Samples left for Level 2's filters to settle.
  StoredVoice ring_voice_;           // What FillFreezeRings() plays.
  bool filling_rings_;
  bool fill_silent_;
  int filled_with_;   // The format, or -1 before they are filled.
  bool rings_stored_;  // They hold the stored voice still.
  float ramp_;
"""),
])
patch('dsp/modulator.cc', [
    ("""#include "stmlib/dsp/units.h"

namespace warps {
""", """#include "stmlib/dsp/units.h"

extern float web_tests[];  // The page's test controls (see patch.py).

namespace warps {

// The stored voice's gain while it fills the freeze switch's rings, taken off
// again after, so that the quiet frames are kept too: the rings leave out those
// under -40 dBFS, half of the opening.
const float kFillGain = 10.0f;

// Input 1's hits, for the stored voice's syllables (see FreezeFromInput1()).
const float kStoredHitRise = 1.4f;
const float kStoredHitDecaySeconds = 0.1f;
const float kStoredHitHoldOffSeconds = 0.05f;
"""),
    ("""  tracked_note_.store(48.0f, memory_order_relaxed);
}
""", """  tracked_note_.store(48.0f, memory_order_relaxed);
  stored_voice_.Init();
  ring_voice_.Init();
  stored_playing_ = stored_trigger_ = false;
  stored_trigger_hold_off_ = 0;
  stored_hit_ = 0.0f;
  stored_hit_decay_ = expf(-1.0f / (kStoredHitDecaySeconds * sample_rate));
  stored_settling_ = static_cast<int32_t>(0.5f * sample_rate);
  filling_rings_ = fill_silent_ = rings_stored_ = false;
  filled_with_ = -1;
  ramp_ = 0.0f;
}

void Modulator::EmptyFreezeRings() {
  vocoder_.scan_count_ = vocoder_.scan_write_ = 0;
  channel_vocoder_->scan_count_ = channel_vocoder_->scan_write_ = 0;
}

void Modulator::FillFreezeRings() {
  const Parameters played = parameters_;
  const float kRingSeconds = 1.6f;  // "To be, or not to be".
  EmptyFreezeRings();
  filling_rings_ = true;
  ShortFrame in[20] = { }, out[20];
  parameters_.freeze = parameters_.freeze_switch = false;
  parameters_.formant_shift = 0.5f;
  parameters_.variation = 0.5f;
  parameters_.carrier_shape = CARRIER_SHAPE_SAW;
  for (int pass = 0; pass < 2; ++pass) {
    parameters_.voice_model = pass ? VOICE_MODEL_CHANNEL_VOCODER : VOICE_MODEL_FORMANT_FILTER;
    // Silence first, for the last sound to die away and the zone to change.
    const int silent = static_cast<int>(0.2f * sample_rate_ / 20);
    const int blocks = silent + static_cast<int>(kRingSeconds * sample_rate_ / 20);
    for (int block = 0; block < blocks + silent; ++block) {
      fill_silent_ = block < silent || block >= blocks;
      if (block == silent) ring_voice_.Restart();
      Process(in, out, 20);
      if (analysis_pending()) Analyze();
    }
  }
  for (int i = 0; i < vocoder_.scan_count_; ++i) {
    vocoder_.scan_frames_[i].gain /= kFillGain;
    vocoder_.scan_frames_[i].rms /= kFillGain;
  }
  for (int i = 0; i < channel_vocoder_->scan_count_; ++i) {
    for (int band = 0; band < kNumBands; ++band) {
      channel_vocoder_->scan_frames_[i][band] = static_cast<uint16_t>(
          channel_vocoder_->scan_frames_[i][band] / kFillGain + 0.5f);
    }
  }
  filling_rings_ = false;
  parameters_ = played;
  rings_stored_ = true;
}

void Modulator::PlayStoredVoice(float* modulator, float* aux_output, size_t size) {
  const StoredVoice::Format format = static_cast<StoredVoice::Format>(static_cast<int>(web_tests[2]));
  if (filling_rings_) {
    if (fill_silent_) fill(&modulator[0], &modulator[size], 0.0f);
    else ring_voice_.Render(format, false, false, -1.0f, modulator, size);
    for (size_t i = 0; i < size; ++i) modulator[i] *= kFillGain;
    copy(&modulator[0], &modulator[size], &aux_output[0]);
    return;
  }
  if (stored_playing_) {
    stored_voice_.Render(format, web_tests[3] == 0.0f, stored_trigger_,
                         stored_settling_ > 0 ? -1.0f : parameters_.stored_selection,
                         modulator, size);
    copy(&modulator[0], &modulator[size], &aux_output[0]);
  }
  stored_settling_ = max<int32_t>(0, stored_settling_ - static_cast<int32_t>(size));
  stored_trigger_ = false;
  stored_trigger_hold_off_ = max<int32_t>(0, stored_trigger_hold_off_ - static_cast<int32_t>(size));
  // The first sound in input 2 empties the rings, once they are not held.
  if (rings_stored_ && !stored_playing_ && modulator_input_.open() && !parameters_.freeze_switch) {
    EmptyFreezeRings();
    rings_stored_ = false;
  }
}
"""),
    ("""    copy(&input[0], &input[size], &output[0]);
    return;
  }
  float* carrier = buffer_[0];
""", """    copy(&input[0], &input[size], &output[0]);
    return;
  }
  if (!filling_rings_) {
    // Before input 1 is read: its triggers are the stored voice's from here.
    const bool play = web_tests[0] == 0.0f;
    if (play && !stored_playing_) stored_voice_.Restart();
    stored_playing_ = play;
    const bool filled = web_tests[0] == 1.0f;
    if (!filled) {
      filled_with_ = -1;
      if (rings_stored_ && !parameters_.freeze_switch) {
        EmptyFreezeRings();
        rings_stored_ = false;
      }
    } else if (filled_with_ != static_cast<int>(web_tests[2])) {
      filled_with_ = static_cast<int>(web_tests[2]);
      FillFreezeRings();
    }
    if (filled && web_tests[4] == 1.0f) {
      // A place in the ring a hop, at the voice's own speed.
      const int count = parameters_.voice_model == VOICE_MODEL_CHANNEL_VOCODER
          ? channel_vocoder_->scan_count() : vocoder_.scan_count_;
      ramp_ += Pow2(4.0f * web_tests[5] - 2.0f) * size / (256.0f * max(count, 25));
      ramp_ -= static_cast<int>(ramp_);
      parameters_.freeze_position = ramp_;
      parameters_.freeze_cv = true;
    }
    if (web_tests[1] == 0.0f) {
      for (size_t i = 0; i < size; ++i) input[i].r = 0;
    }
  }
  float* carrier = buffer_[0];
"""),
    ("""  if (jacks_) {
    FreezeFromInput1(input, size);
  }
""", """  if (jacks_ && !filling_rings_) {
    FreezeFromInput1(input, size);
  }
"""),
    ("""      aux_output,
      2,
      size);
""", """      aux_output,
      2,
      size);
  PlayStoredVoice(modulator, aux_output, size);
"""),
    ("""    if (trigger_rise_armed_ && trigger_high_pass_ > kTriggerThreshold) {
""", """    if (stored_playing_) {
      // A hit: over kStoredHitRise times what is left of the last, so that a
      // drum's own cycles, dying away, are not hits.
      stored_hit_ *= stored_hit_decay_;
      if (trigger_high_pass_ > max(kTriggerThreshold, kStoredHitRise * stored_hit_) &&
          stored_trigger_hold_off_ <= 0) {
        stored_trigger_ = true;
        stored_trigger_hold_off_ = static_cast<int32_t>(kStoredHitHoldOffSeconds * sample_rate_);
      }
      stored_hit_ = max(stored_hit_, trigger_high_pass_);
      continue;
    }
    if (trigger_rise_armed_ && trigger_high_pass_ > kTriggerThreshold) {
"""),
])
print('patched')
