// Copyright 2014 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// Modulator.

#include "warps/dsp/modulator.h"

#include <algorithm>
#include <cmath>

#include "stmlib/dsp/units.h"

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

using namespace std;
using namespace stmlib;

// LPC orders: the modulator's spectral envelope, and the carrier's spectrum
// that whitening removes.
const int kModulatorOrder = 40;
const int kCarrierOrder = 4;

// Brings the internal oscillators to RMS 0.15, the carrier level that
// LpcVocoder's excitation gain is set for.
const float kInternalCarrierGain = 0.26f;

// CARRIER_SHAPE_FM (FmVoice): its index in radians, swept down by up to
// kFmMovement and back every 1 / kFmMovementHz seconds; its modulator's
// feedback in radians. Not whitened: whitening so predictable a carrier
// reaches about 54 dB of gain, and lags a jump of the note by a hop or two,
// long enough for jumps up to burst by about 12 dB. kFmTrim brings it, so
// unwhitened, to about the saw's level.
const float kFmIndex = 4.8f;
const float kFmFeedback = 0.75f;
const float kFmMovement = 0.2f;
// Every 10.7 s: near the freeze switch's Wander's 10 s (kWanderHz) but not
// on it, so that the two line up only every 2.5 minutes or so.
const float kFmMovementHz = 1.0f / 10.7f;
const float kFmTrim = 0.355f;  // -9 dB.

// With an internal carrier, input 1 works the freeze switch (see
// FreezeFromInput1()): high-passed at kTriggerHighPassHz, so that an edge
// leaves a spike whether it reaches the codec AC-coupled or not; a spike past
// kTriggerThreshold (about 0.8 V) is an edge, and the next edge the same way
// waits until the high-passed input is back within kTriggerRearm. No edge
// counts for kTriggerHoldOffSeconds after power-up, so that the codec's
// start does not freeze the module.
const float kTriggerHighPassHz = 16.0f;
const float kTriggerThreshold = 0.1f;
const float kTriggerRearm = 0.05f;
const float kTriggerHoldOffSeconds = 1.0f;

// Input 1's amplifier drive for the external carrier: a gain of 0.42, which
// brings a standard 10 Vpp saw (the input's full scale is 16 Vpp) to RMS
// 0.15, as kInternalCarrierGain does for the internal oscillators.
const float kExternalCarrierDrive = 0.514f;

// VOICE_MODEL_VOCODER: ring modulation of the output by a sine at a ratio of
// the note's frequency, from kMinRingRatio to kMaxRingRatio (exponentially)
// over the variation, none up to kRingNeutral (Timbre's neutral position,
// in the pot's flat end), then faded in up to kRingFade. Tied to the note,
// the ring modulation sounds the same on every note, and plays it in tune at
// whole ratios (an octave down at half ratios); at a fixed frequency, the
// output's pitch would be about twice that frequency whatever the note.
const float kMinRingRatio = 0.125f;
const float kMaxRingRatio = 4.0f;
const float kRingNeutral = 0.01f;
const float kRingFade = 0.1f;

// VOICE_MODEL_CHANNEL_VOCODER: the output trim (-2 dB; ChannelVocoder's
// limiter sets the zone's loudness against the LPC vocoder's); the noise
// carrier's gain, to the
// saw's loudness (white noise spreads its power over all the bands, the saw
// mostly over the low ones, where the voice's power is).
const float kChannelVocoderTrim = 0.8f;
const float kChannelNoiseGain = 3.9f;
// Its Timbre (Adam's, 2026-11-09, from a slider for each; of the old Timbre,
// the release alone: "unimpressive and/or underutilized"). Within kChannelNoon
// of noon the plain vocoder at kChannelNoonRelease. Clockwise the release
// lengthens to the freeze at the end while the contrast, the partial freeze and
// the shuffle rise with the square of the turn. Counterclockwise the release
// stays short while the effects rise, the stutter with the square of the turn
// and the others, which are hard to hear at small amounts, with the turn to
// kChannelDirtyCurve ("timbre is about 0.3 before I hear anything change").
const float kChannelNoon = 0.04f;
const float kChannelNoonRelease = 0.25f;
const float kChannelSingingContrast = 0.6f;
const float kChannelSingingPartialFreeze = 0.5f;
const float kChannelSingingShuffle = 0.5f;
const float kChannelDirtyCurve = 0.7071f;
const float kChannelDirtyStutter = 0.3f;
const float kChannelDirtyStutterReverse = 0.3f;
const float kChannelDirtyCompression = 0.3f;
const float kChannelDirtyStepped = 0.6f;
const float kChannelDirtyQuantize = 0.6f;
const float kChannelDirtyShuffle = 0.3f;
// The effects take away some of the loudness: made up at each side's end
// (K-weighted, on fortuneteller and happy_birthday, against noon).
const float kChannelDirtyTrimDb = 1.9f;
const float kChannelSingingTrimDb = 5.0f;

// VOICE_MODEL_FORMANT_FILTER: the formant filter's effects (FormantEffect)
// over the variation. Within kFormantNoon of noon, none: the talking filter.
// Each side, each effect rises to its end's amount at kFormantEnd of the way
// (kFormantDirty counterclockwise, kFormantPretty clockwise) with the square
// of the turn, after which the output drive alone rises to full. (Linearly it
// "gets too messy too fast", Adam, 2026-11-09.) Adam's endpoints (2026-11-08),
// found by ear with a slider for each effect: "This one gets dirty" and "This
// one gets weirdly pretty", with "a little bit of turn at the end where the
// overdrive goes to max, in case I want to blow it out" (at both ends since
// 2026-11-09). The subharmonic (2026-11-09): a square two octaves down on the
// dirty side, a sine an octave down on the pretty side. The dirty end
// re-tuned (2026-11-09) with less of the pretty: nearly no overtones, a
// quarter of the resonator drive, no sines and no plucks. The pretty end
// re-tuned (2026-11-09) by the same sliders ("The plucky sounds (maybe not
// literally the plucks) are maybe too much"): no harmonic jumps, and much
// less of the plucks, the sines, the subharmonic and the overtones, for more
// smear. The dirty end again (2026-11-09): less stepped, grid, bit errors,
// jumps and output drive, with the choir's digital effect added; its stutter
// (and with it the output's sample-rate reduction, which ran only with the
// stutter) removed 2026-11-12 ("I don't love the static in the dirty end").
const float kFormantNoon = 0.04f;  // 0.025 until 2026-11-09: hard to find.
const float kFormantEnd = 0.9f;
// Smear, stepped, grid, bit errors, overtones, harmonic jumps, resonator
// drive, sines, plucks, output drive, subharmonic.
const float kFormantDirty[FORMANT_EFFECT_LAST] = {
    0.145f, 0.828f, 0.699f, 0.538f, 0.032f, 0.564f, 0.252f, 0.0f, 0.0f, 0.422f, 0.3f };
const float kFormantPretty[FORMANT_EFFECT_LAST] = {
    0.588f, 0.159f, 0.147f, 0.721f, 0.452f, 0.0f, 0.191f, 0.277f, 0.134f, 0.345f, 0.155f };
// Each side's effects add to the voice's loudness (the subharmonic, the
// plucks, the sines): the output is trimmed by this much at each end,
// with the square of the turn as the effects grow ("it gets louder further CW
// and CCW", Adam, 2026-11-09; K-weighted, on fortuneteller and
// happy_birthday, against noon).
const float kFormantDirtyTrimDb = -1.25f;
const float kFormantPrettyTrimDb = -0.85f;
// Over the pretty end's last stretch, as the output drive rises to full ("Timbre
// fully CW is too loud", Adam, 2026-11-09: no louder by the K-weighted level,
// but the clipped sound is denser).
const float kFormantPrettyBlowOutTrimDb = -3.0f;
// The output drive the blow-out rises to at each end: +24 dB over the running
// level (FormantFilter's -12 dB at 0 to +36 dB at 1). It went to +36 dB,
// "ear-splittingly loud" with the clipping's hiss (Adam, 2026-12-01; "The
// dynamics there are really a bit much"), with FormantFilter's low-pass.
const float kFormantBlowOutDrive = 0.75f;
// The choir's carrier sample-rate reduction (see Swarm) at the dirty end,
// rising as the effects do, in Swarm::Shape's units (Adam's, 2026-11-09, from
// a slider).
const float kFormantDirtyCarrierRate = 0.6241f;

// The formant filter's effects and carrier sample rate at the variation; returns
// the output's trim.
static float FormantEffects(float variation, float* effects, Swarm::Shape* digital) {
  const float half = 0.5f - kFormantNoon;
  const float ccw = (half - variation) / half;
  const float cw = (variation - 0.5f - kFormantNoon) / half;
  const bool dirty = ccw > 0.0f;
  const float turn = dirty ? ccw : max(cw, 0.0f);  // Of the side, 0 to 1.
  const float* end = dirty ? kFormantDirty : kFormantPretty;
  const float ramp = min(turn / kFormantEnd, 1.0f);
  for (int i = 0; i < FORMANT_SUB_SQUARE; ++i) {
    effects[i] = ramp * ramp * end[i];
  }
  float blow_out = 0.0f;
  if (turn > kFormantEnd) {
    blow_out = min((turn - kFormantEnd) / (1.0f - kFormantEnd), 1.0f);
    effects[FORMANT_OUTPUT_DRIVE] += blow_out * (kFormantBlowOutDrive - effects[FORMANT_OUTPUT_DRIVE]);
  }
  effects[FORMANT_SUB_SQUARE] = dirty ? 1.0f : 0.0f;
  effects[FORMANT_SUB_TWO_OCTAVES] = dirty ? 1.0f : 0.0f;
  if (dirty) {
    digital->carrier_amount = ramp * ramp * kFormantDirtyCarrierRate;
  }
  const float trim_db = dirty ? ramp * ramp * kFormantDirtyTrimDb
      : ramp * ramp * kFormantPrettyTrimDb + blow_out * kFormantPrettyBlowOutTrimDb;
  return SemitonesToRatio(trim_db * (12.0f / 6.0206f));  // A doubling: 6.02 dB.
}

// A change of voice model (or to or from the knob's freeze): one engine or
// carrier cannot take over from another without a click, and the new one needs
// time: the carrier's whitening is the old carrier's until a whole analysis
// window of the new one has been adopted (up to five hops), which made noise
// through a saw's whitening up to 20 dB too loud, and a channel vocoder or LPC
// vocoder starting up holds stale states. So the main output fades out over
// kModelChangeFade samples with the old model still playing, the model changes
// in the silence, and after kModelChangeHold samples it fades back in.
const int32_t kModelChangeHold = 1280;  // 40 ms.
const float kModelChangeFade = 160.0f;  // 5 ms.

// The freeze switch's wander: the position in the voice held moves by
// +-kWanderSeconds of voice at kWanderHz, fading in (time constant about 0.8 s)
// once the position has moved by no more than kWanderMoved for kWanderIdle
// samples and the Algorithm CV has not taken it over, and out (about 64 ms) as
// soon as either happens.
const float kWanderSeconds = 0.03125f;
const float kWanderHz = 0.1f;
const float kWanderMoved = 0.005f;
const int32_t kWanderIdle = 64000;  // 2 s.
const float kWanderReturn = 0.01f / 256.0f;  // Per sample.
const float kWanderLeave = 0.12f / 256.0f;

// From kLowNote down to kLowestTrimmedNote, the excitation of a pitched internal
// carrier falls by 3 dB: at the same power, each octave down packs twice the
// energy into each pulse, which raises the peaks by 3 dB, and C1 clipped. Further
// down it stays there: the level falls by itself.
const float kLowNote = 36.0f;  // C2.
const float kLowestTrimmedNote = 24.0f;  // C1.
const float kLowNoteSemitonesPerSemitone = 0.5f;

// VOICE_MODEL_WHISPER: the comb filter's feedback at the full variation; the
// gain that brings the output to the internal saw's (noise excitations come
// out about 11 dB lower at the same carrier level); the internal saw's or
// swarm's level under the noise.
const float kMaxCombFeedback = 0.98f;
const float kWhisperGain = 3.5f;
const float kWhisperTone = 0.5f;
// Its Timbre (2026-11-09; of the old, the comb alone over the whole knob:
// "Probably the full range of Timbre should be on half a turn and we find
// something else for the other half"). Within kWhisperNoon of noon the plain
// whisper; clockwise the comb's whole range; counterclockwise, with the turn
// to kWhisperCurve, the crowd, the fry and the smear (see LpcVocoder's
// Settings and RenderWhisper()) to Adam's amounts, found with a slider each.
const float kWhisperNoon = 0.04f;
const float kWhisperCurve = 0.7071f;
const float kWhisperCrowd = 0.594f;
const float kWhisperFry = 0.501f;
const float kWhisperSmear = 0.5f;

// The whisper's Timbre: the comb's share and the counterclockwise effects'.
static void WhisperTimbre(float variation, float* comb, float* effects) {
  const float half = 0.5f - kWhisperNoon;
  const float ccw = max((half - variation) / half, 0.0f);
  *comb = max((variation - 0.5f - kWhisperNoon) / half, 0.0f);
  *effects = ccw > 0.0f ? Pow2(max(-10.0f, kWhisperCurve * Log2(ccw))) : 0.0f;
}
// The output, to the other zones' loudness (it was 3 to 5 dB louder on speech).
const float kWhisperTrim = 0.7f;

void Modulator::Init(float sample_rate, ChannelVocoder* channel_vocoder,
                     Chords* chords) {
  bypass_ = false;
  jacks_ = true;

  amplifier_.Init();
  modulator_input_.Init();
  boost_switch_ = BOOST_STEADY;
  boost_settle_ = 0;
  input_boost_ = false;
  input_fade_ = 1.0f;
  codec_boost_.store(false, memory_order_relaxed);
  codec_boost_applied_.store(false, memory_order_relaxed);
  oscillator_.Init(sample_rate);
  swarm_.Init(sample_rate);
  chords_ = chords;
  chords_->Init(sample_rate);
  channel_vocoder_ = channel_vocoder;
  channel_vocoder_->Init(sample_rate);
  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
  fill(&aux_delay_[0], &aux_delay_[kAuxDelay], 0);
  aux_delay_index_ = 0;
  fm_voice_.Init();
  fm_movement_phase_ = 0.0f;
  trigger_coefficient_ = expf(-2.0f * M_PI_F * kTriggerHighPassHz / sample_rate);
  trigger_high_pass_ = trigger_previous_ = 0.0f;
  trigger_rise_armed_ = trigger_fall_armed_ = false;
  trigger_hold_off_ = static_cast<size_t>(kTriggerHoldOffSeconds * sample_rate);
  fry_phase_ = fry_envelope_ = 0.0f;
  noise_state_ = 1;
  ring_cos_ = 1.0f;
  ring_sin_ = 0.0f;
  sample_rate_ = sample_rate;
  wander_reference_ = 0.0f;
  wander_idle_ = 0;
  wander_amount_ = 0.0f;
  wander_phase_ = 0.0f;
  channel_formant_shift_ = 0.5f;
  active_model_ = VOICE_MODEL_VOCODER;
  active_freeze_ = false;
  model_change_countdown_ = 0;
  model_change_fade_ = 1.0f;
  vocoder_.Init(sample_rate, kModulatorOrder, kCarrierOrder);
  pitch_tracker_.Init(sample_rate);
  tracked_note_.store(48.0f, memory_order_relaxed);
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

void Modulator::Analyze() {
  while (AnalyzeStep()) { }
}

bool Modulator::AnalyzeStep() {
  if (vocoder_.analysis_started()) {
    return vocoder_.AnalyzeStep(0.0f, 0.0f);  // Read by the first step only.
  }
  // Before the vocoder's analysis, which hands the hop back to Process().
  pitch_tracker_.Process(vocoder_.analysis_modulator_hop());
  if (pitch_tracker_.voiced()) {
    float note = 69.0f + 12.0f * log2f(pitch_tracker_.frequency() / 440.0f);
    tracked_note_.store(note, memory_order_relaxed);
  }
  return vocoder_.AnalyzeStep(pitch_tracker_.voiced() ? pitch_tracker_.frequency() : 0.0f,
                              tracked_note_.load(memory_order_relaxed));
}

void Modulator::Process(ShortFrame* input, ShortFrame* output, size_t size) {
  if (bypass_) {
    copy(&input[0], &input[size], &output[0]);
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
  float* modulator = buffer_[1];  // The voice.
  float* aux_output = buffer_[2];  // The voice, dry (see ModulatorInput).
  float* main_output = buffer_[3];

  // Convert audio inputs to float and apply gain, without saturation: the
  // vocoder soft-clips its own output.
  short* input_samples = &input->l;
  if (!parameters_.carrier_shape) {
    amplifier_.Process(
        kExternalCarrierDrive,
        0.0f,
        input_samples,
        carrier,
        2,
        size);
  }
  if (jacks_ && !filling_rings_) {
    FreezeFromInput1(input, size);
  }
  SwitchBoost();
  modulator_input_.Process(
      parameters_.modulator_gain / (input_boost_ ? kInputBoost : 1.0f),
      input_boost_,
      input_fade_,
      input_samples + 1,
      modulator,
      aux_output,
      2,
      size);
  PlayStoredVoice(modulator, aux_output, size);

  // The pitch: Level 1's, or the modulator's own, transposed.
  if (model_change_fade_ <= 0.0f && (parameters_.voice_model != active_model_ ||
                                     parameters_.freeze != active_freeze_)) {
    active_model_ = parameters_.voice_model;
    active_freeze_ = parameters_.freeze;
    model_change_countdown_ = kModelChangeHold;
  }
  const VoiceModel model = active_model_;
  // Following, the freeze switch's scan plays the notes kept with the frames
  // it plays (the channel vocoder's as of the last block); the knob's freeze
  // follows the live voice.
  float followed = tracked_note_.load(memory_order_relaxed);
  if (model == VOICE_MODEL_CHANNEL_VOCODER ? channel_vocoder_->holding() : vocoder_.scanning()) {
    followed = model == VOICE_MODEL_CHANNEL_VOCODER
        ? channel_vocoder_->held_note() : vocoder_.scan_note();
  }
  const float note = parameters_.follow
      ? followed + parameters_.transpose
      : parameters_.note;
  LpcVocoder::Settings settings;
  // The digital effect: the choir's, and the formant filter's dirty end's.
  Swarm::Shape swarm_shape = Swarm::Shape();
  float formant_trim = 1.0f;
  if (model == VOICE_MODEL_CHOIR) {
    swarm_shape = Swarm::GetShape(parameters_.variation);
  } else if (model == VOICE_MODEL_FORMANT_FILTER) {
    settings.formant_filter = true;
    formant_trim = FormantEffects(parameters_.variation, settings.formant_effects, &swarm_shape);
  }
  const CarrierShape shape = static_cast<CarrierShape>(parameters_.carrier_shape);
  // The internal noise is white but for its resonance, which whitening would
  // flatten; the FM carrier is not whitened either (see kFmIndex). The
  // whisper's noise and the chords' combs replace the noise and are whitened;
  // so is the choir's carrier, once the swarm's saws join it (their low
  // harmonics, unwhitened, would come out about 12 dB louder). The external
  // carrier is whitened in every zone but the channel vocoder (which never
  // whitens), as the internal saw is: unwhitened, its own spectral tilt
  // stayed in the voice ("I tried getting a simple saw out of Plaits, and the
  // resulting voice is pretty muddy", Adam, 2026-11-27), and whitened it
  // "helps intelligibility a lot" (the hold+Timbre prototype, 2026-11-19).
  // Unwhitened, a 10 Vpp saw came out 10 dB louder than the internal saw;
  // whitened, within 0.5 dB. In the choir it had been whitened only
  // clockwise of noon, and the switch clicked there.
  const bool whiten = shape == CARRIER_SHAPE_SAW || shape == CARRIER_SHAPE_SWARM ||
      (shape == CARRIER_SHAPE_EXTERNAL && model != VOICE_MODEL_CHANNEL_VOCODER) ||
      model == VOICE_MODEL_WHISPER ||
      (model == VOICE_MODEL_CHORDS && shape != CARRIER_SHAPE_FM) ||
      (model == VOICE_MODEL_CHOIR && parameters_.variation >
          (shape == CARRIER_SHAPE_FM ? 0.5f + Swarm::kNoon : 0.5f));

  // The internal carriers.
  if (shape != CARRIER_SHAPE_EXTERNAL) {
    if (shape == CARRIER_SHAPE_SWARM || model == VOICE_MODEL_CHORDS) {
      // The chords zone's chord, each note voiced as the carrier; otherwise
      // the swarm, Chords' unison. At a saw's level.
      ChordVoice voice = shape == CARRIER_SHAPE_SAW ? CHORD_VOICE_SAW
          : shape == CARRIER_SHAPE_SWARM ? CHORD_VOICE_SWARM
          : shape == CARRIER_SHAPE_FM ? CHORD_VOICE_FM
          : CHORD_VOICE_NOISE;
      if (shape == CARRIER_SHAPE_FM) {
        chords_->set_fm_shape(FmCarrierShape(size));
      }
      chords_->Render(
          oscillator_.midi_to_increment(note),
          model == VOICE_MODEL_CHORDS ? parameters_.variation : 0.0f,
          voice,
          carrier,
          size);
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= kInternalCarrierGain;
      }
    } else if (shape == CARRIER_SHAPE_FM) {
      fill(&carrier[0], &carrier[size], 0.0f);
      fm_voice_.Render(min(0.45f, oscillator_.midi_to_increment(note)), FmCarrierShape(size),
                       kInternalCarrierGain, kInternalCarrierGain, carrier, size);
    } else {
      float carrier_gain = kInternalCarrierGain * oscillator_.Render(
          shape == CARRIER_SHAPE_NOISE ? OSCILLATOR_SHAPE_NOISE : OSCILLATOR_SHAPE_SAW,
          note,
          carrier,
          size);
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= carrier_gain;
      }
    }
    // kFmTrim where the FM carrier is the LPC vocoder's (or the whisper's
    // tone): not the channel vocoder's, which never whitens, nor in the choir
    // whitened among the swarm's saws.
    if (shape == CARRIER_SHAPE_FM && model != VOICE_MODEL_CHANNEL_VOCODER &&
        !(model == VOICE_MODEL_CHOIR && whiten)) {
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= kFmTrim;
      }
    }
    if (model == VOICE_MODEL_CHOIR) {
      swarm_.RenderCarrier(
          swarm_shape,
          oscillator_,
          note,
          kInternalCarrierGain,
          shape != CARRIER_SHAPE_NOISE,
          carrier,
          swarm_sum_,
          size);
    } else if (swarm_shape.carrier_amount > 0.0f) {
      swarm_.ReduceCarrierRate(
          swarm_shape, oscillator_, note, shape != CARRIER_SHAPE_NOISE, carrier, size);
    }
  } else if (model == VOICE_MODEL_CHOIR) {
    // The external carrier: the choir's carrier effects (the swarm's saws are
    // the internal oscillator's), its sample-rate reduction at harmonics of
    // the note, as the output's is ("CW, there aren't more saws being added,
    // nor in the CCW direction. So what's the timbre knob doing?", Adam,
    // 2026-11-28). The formant filter's dirty end, likewise.
    swarm_.Ensemble(swarm_shape, carrier, size);
    swarm_.ProcessCarrier(swarm_shape, oscillator_, note, true, carrier, size);
  } else if (swarm_shape.carrier_amount > 0.0f) {
    swarm_.ReduceCarrierRate(swarm_shape, oscillator_, note, true, carrier, size);
  }

  if (model == VOICE_MODEL_WHISPER) {
    RenderWhisper(note, shape == CARRIER_SHAPE_SAW || shape == CARRIER_SHAPE_SWARM ||
                  shape == CARRIER_SHAPE_FM, carrier, size);
  }

  // The freeze switch's wander (see kWanderSeconds).
  if (!parameters_.freeze_switch || parameters_.freeze_cv ||
      fabsf(parameters_.freeze_position - wander_reference_) > kWanderMoved) {
    wander_reference_ = parameters_.freeze_position;
    wander_idle_ = 0;
  } else if (wander_idle_ < kWanderIdle) {
    wander_idle_ += static_cast<int32_t>(size);
  }
  const float wander_target = wander_idle_ >= kWanderIdle ? 1.0f : 0.0f;
  const float wander_rate = wander_target > wander_amount_ ? kWanderReturn : kWanderLeave;
  wander_amount_ += min(1.0f, wander_rate * size) * (wander_target - wander_amount_);
  wander_phase_ += kWanderHz * size / sample_rate_;
  if (wander_phase_ >= 1.0f) {
    wander_phase_ -= 1.0f;
  }
  const float wander_seconds = wander_amount_ * kWanderSeconds * sinf(2.0f * M_PI_F * wander_phase_);

  // The knob's freeze goes first: it is the vocoder's, with the grain. With an
  // external carrier, whose pitch the note does not know, it plays the
  // carrier instead.
  settings.freeze = active_freeze_ || parameters_.freeze_switch;
  settings.freeze_scan = !active_freeze_ && parameters_.freeze_switch;
  settings.freeze_grain = shape != CARRIER_SHAPE_EXTERNAL;
  settings.freeze_position = parameters_.freeze_position;
  settings.freeze_offset_seconds = wander_seconds;
  settings.carrier_changing = model_change_countdown_ > 0;
  if (note < kLowNote && model != VOICE_MODEL_WHISPER &&
      (shape == CARRIER_SHAPE_SAW || shape == CARRIER_SHAPE_SWARM ||
       shape == CARRIER_SHAPE_FM)) {
    settings.excitation_trim = SemitonesToRatio(
        kLowNoteSemitonesPerSemitone * (max(note, kLowestTrimmedNote) - kLowNote));
  }
  settings.freeze_period = 1.0f / oscillator_.midi_to_increment(note);
  settings.whiten_carrier = whiten;
  if (model == VOICE_MODEL_FORMANT_FILTER) {
    settings.formant_period = 1.0f / oscillator_.midi_to_increment(note);
  }
  if (model == VOICE_MODEL_WHISPER) {
    float comb, effects;
    WhisperTimbre(parameters_.variation, &comb, &effects);
    settings.crowd = effects * kWhisperCrowd;
    settings.smear = effects * kWhisperSmear;
  }
  // The channel vocoder makes its own voice; the LPC vocoder only collects
  // the hops, for the pitch tracker.
  const bool channel = model == VOICE_MODEL_CHANNEL_VOCODER && !active_freeze_;
  if (!parameters_.freeze_switch) {
    channel_formant_shift_ = parameters_.formant_shift;
  }
  settings.synthesize = !channel;
  settings.formant_shift = SemitonesToRatio(24.0f * (parameters_.formant_shift - 0.5f));
  vocoder_.Process(modulator, carrier, main_output, size, settings);
  if (model == VOICE_MODEL_FORMANT_FILTER) {
    for (size_t i = 0; i < size; ++i) main_output[i] *= formant_trim;
  }
  if (model == VOICE_MODEL_VOCODER && parameters_.variation > 0.0f) {
    RingModulate(note, main_output, size);
  }
  if (model == VOICE_MODEL_CHOIR) {
    swarm_.ProcessOutput(swarm_shape, oscillator_, note, main_output, size);
  }
  if (channel) {
    // At stock Warps' carrier level, without kInternalCarrierGain (the
    // external carrier comes in at the same level as the internal).
    const float carrier_gain = (shape == CARRIER_SHAPE_NOISE ? kChannelNoiseGain : 1.0f) /
        kInternalCarrierGain;
    for (size_t i = 0; i < size; ++i) {
      carrier[i] *= carrier_gain;
    }
    // With the freeze switch, the bands scan their own ring at the formant
    // shift set before it, Timbre's effects on the held levels as on the live:
    // the position in the zone is the place in the voice now.
    const float half = 0.5f - kChannelNoon;
    const float dirty = max((half - parameters_.variation) / half, 0.0f);
    const float singing = max((parameters_.variation - 0.5f - kChannelNoon) / half, 0.0f);
    channel_vocoder_->set_release_time(
        kChannelNoonRelease + (1.0f - kChannelNoonRelease) * singing * (2.0f - singing));
    const float dirty_squared = dirty * dirty;
    const float dirty_curve = dirty > 0.0f
        ? Pow2(max(-10.0f, kChannelDirtyCurve * Log2(dirty))) : 0.0f;
    const float singing_squared = singing * singing;
    channel_vocoder_->set_output_gain(kOutputGain * Pow2(
        (dirty_curve * kChannelDirtyTrimDb + singing_squared * kChannelSingingTrimDb) / 6.0206f));
    ChannelVocoder::Effects effects;
    effects.shuffle = singing_squared * kChannelSingingShuffle + dirty_curve * kChannelDirtyShuffle;
    effects.stepped = dirty_curve * kChannelDirtyStepped;
    effects.stutter = dirty_squared * kChannelDirtyStutter;
    effects.stutter_reverse = kChannelDirtyStutterReverse;
    effects.partial_freeze = singing_squared * kChannelSingingPartialFreeze;
    effects.contrast = singing_squared * kChannelSingingContrast;
    effects.compression = dirty_curve * kChannelDirtyCompression;
    effects.quantize = dirty_curve * kChannelDirtyQuantize;
    channel_vocoder_->set_effects(effects);
    channel_vocoder_->set_formant_shift(channel_formant_shift_);
    channel_vocoder_->set_scan(parameters_.freeze_switch, parameters_.freeze_position,
                               wander_seconds, tracked_note_.load(memory_order_relaxed));
    channel_vocoder_->Process(modulator, carrier, main_output, size);
    for (size_t i = 0; i < size; ++i) {
      main_output[i] *= kChannelVocoderTrim;
    }
  }

  if (model == VOICE_MODEL_WHISPER) {
    for (size_t i = 0; i < size; ++i) {
      main_output[i] *= kWhisperTrim;
    }
  }

  // See kModelChangeHold. The fade is an S curve.
  const bool silent = model_change_countdown_ > 0 ||
      parameters_.voice_model != active_model_ || parameters_.freeze != active_freeze_;
  if (silent || model_change_fade_ < 1.0f) {
    const float fade_step = (silent ? -1.0f : 1.0f) / kModelChangeFade;
    float fade = model_change_fade_;
    for (size_t i = 0; i < size; ++i) {
      fade = max(0.0f, min(1.0f, fade + fade_step));
      main_output[i] *= fade * fade * (3.0f - 2.0f * fade);
    }
    model_change_fade_ = fade;
  }
  model_change_countdown_ = max<int32_t>(0, model_change_countdown_ - static_cast<int32_t>(size));

  // Convert back to integer and clip. The aux output: the voice, dry (input 2
  // after Level 2's gain, the boost and the gate), at input 2's scale,
  // soft-clipped, since Level 2 can raise it by 50 dB, and delayed to line up
  // with the main output (kAuxDelay).
  if (!jacks_) {
    for (size_t i = 0; i < size; ++i) {
      output[i].l = Clip16(static_cast<int32_t>(main_output[i] * 32768.0f));
      output[i].r = 0;
    }
    return;
  }
  for (size_t i = 0; i < size; ++i) {
    output[i].l = Clip16(static_cast<int32_t>(main_output[i] * 32768.0f));
    output[i].r = aux_delay_[aux_delay_index_];
    aux_delay_[aux_delay_index_] = Clip16(static_cast<int32_t>(SoftClip(aux_output[i]) * 32767.0f));
    if (++aux_delay_index_ == kAuxDelay) {
      aux_delay_index_ = 0;
    }
  }
}

void Modulator::SwitchBoost() {
  // A step a block (see kInputBoost); input_fade_ is reached over the block.
  switch (boost_switch_) {
    case BOOST_STEADY:
      if (parameters_.modulator_boost != input_boost_) {
        boost_switch_ = BOOST_FADING_OUT;
        input_fade_ = 0.0f;
      }
      break;
    case BOOST_FADING_OUT:
      codec_boost_.store(!input_boost_, memory_order_relaxed);
      boost_switch_ = BOOST_WAITING;
      break;
    case BOOST_WAITING:
      if (codec_boost_applied_.load(memory_order_relaxed) ==
          codec_boost_.load(memory_order_relaxed)) {
        boost_settle_ = kBoostSettleBlocks;
        boost_switch_ = BOOST_SETTLING;
      }
      break;
    case BOOST_SETTLING:
      if (--boost_settle_ <= 0) {
        input_boost_ = codec_boost_.load(memory_order_relaxed);
        modulator_input_.RescaleLevel(input_boost_
            ? kInputBoost * kInputBoost
            : 1.0f / (kInputBoost * kInputBoost));
        input_fade_ = 1.0f;
        boost_switch_ = BOOST_FADING_IN;
      }
      break;
    case BOOST_FADING_IN:
      boost_switch_ = BOOST_STEADY;
      break;
  }
}

FmShape Modulator::FmCarrierShape(size_t size) {
  fm_movement_phase_ += size * kFmMovementHz / sample_rate_;
  if (fm_movement_phase_ >= 1.0f) {
    fm_movement_phase_ -= 1.0f;
  }
  const float sweep = 0.5f * (1.0f - cosf(2.0f * M_PI_F * fm_movement_phase_));
  FmShape fm;
  fm.ratio = kFmRatios[max(0, min(kNumFmRatios - 1, static_cast<int>(parameters_.fm_ratio)))];
  fm.index = kFmIndex * (1.0f - kFmMovement * sweep);
  fm.feedback = kFmFeedback;
  return fm;
}

void Modulator::FreezeFromInput1(const ShortFrame* input, size_t size) {
  // A rise freezes (with a gate) or toggles the freeze switch (with
  // triggers), as a tap of the button does; with a gate, a fall releases it.
  // Each once per edge, so that the button still works between edges. The
  // high-pass runs with the external carrier too, so that switching to an
  // internal one is not an edge; only no edge is armed meanwhile.
  const bool gate = parameters_.freeze_on_gate;
  const bool internal = parameters_.carrier_shape != CARRIER_SHAPE_EXTERNAL;
  for (size_t i = 0; i < size; ++i) {
    const float x = static_cast<float>(input[i].l) / 32768.0f;
    trigger_high_pass_ = trigger_coefficient_ * (trigger_high_pass_ + x - trigger_previous_);
    trigger_previous_ = x;
    if (trigger_hold_off_ || !internal) {
      trigger_hold_off_ -= trigger_hold_off_ ? 1 : 0;
      trigger_rise_armed_ = trigger_fall_armed_ = false;
      continue;
    }
    if (stored_playing_) {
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
      trigger_rise_armed_ = false;
      parameters_.freeze_switch = gate ? true : !parameters_.freeze_switch;
    } else if (!trigger_rise_armed_ && trigger_high_pass_ < kTriggerRearm) {
      trigger_rise_armed_ = true;
    }
    if (trigger_fall_armed_ && trigger_high_pass_ < -kTriggerThreshold) {
      trigger_fall_armed_ = false;
      if (gate) {
        parameters_.freeze_switch = false;
      }
    } else if (!trigger_fall_armed_ && trigger_high_pass_ > -kTriggerRearm) {
      trigger_fall_armed_ = true;
    }
  }
}

void Modulator::RenderWhisper(float note, bool tone, float* carrier, size_t size) {
  // Uniform noise through a feedback comb filter at the note's period, with
  // linear interpolation, at the internal oscillators' level: the comb's
  // power gain for white noise is 1 / (1 - feedback^2). With tone, the
  // internal carrier (in carrier) under it, at kWhisperTone.
  // The fry: the noise in bursts at the pitch, down to three octaves under it,
  // shorter, and some skipped; the bursts' level made up for their duty, and
  // by 6.8 dB more at full (as measured, K-weighted, on fortuneteller).
  float comb, effects;
  WhisperTimbre(parameters_.variation, &comb, &effects);
  float feedback = kMaxCombFeedback * comb;
  const float fry = effects * kWhisperFry;
  const float fry_increment = oscillator_.midi_to_increment(note) * Pow2(-3.0f * fry);
  const float fry_period = 1.0f / fry_increment;
  const float fry_burst = fry_period * (1.0f - 0.85f * fry);
  const float fry_decay = expf(-1.0f / fry_burst);
  const float fry_skip = 0.7f * fry * fry;
  const float fry_duty = fry_burst / (2.0f * fry_period) *
      (1.0f - expf(-2.0f * fry_period / fry_burst)) * (1.0f - fry_skip);
  const float fry_gain = Pow2(fry * 6.8f / 6.0206f) / sqrtf(max(fry_duty, 0.03f));
  float period = 1.0f / oscillator_.midi_to_increment(note);
  while (period > kCombSize - 2) {
    period *= 0.5f;
  }
  period = max(period, 2.0f);
  int32_t delay = static_cast<int32_t>(period);
  float fractional = period - delay;
  float normalization = sqrtf(1.0f - feedback * feedback);
  const float tone_level = tone ? kWhisperTone : 0.0f;
  for (size_t i = 0; i < size; ++i) {
    noise_state_ = noise_state_ * 1664525u + 1013904223u;
    float noise = (static_cast<float>(noise_state_ >> 8) / 16777216.0f - 0.5f) * 2.0f;
    if (fry > 0.0f) {
      fry_phase_ += fry_increment;
      if (fry_phase_ >= 1.0f) {
        fry_phase_ -= 1.0f;
        if (stmlib::Random::GetFloat() >= fry_skip) fry_envelope_ = 1.0f;
      }
      noise *= (1.0f - fry) + fry * fry_envelope_ * fry_gain;
      fry_envelope_ *= fry_decay;
    }
    int32_t read = comb_write_ - delay;
    float a = comb_[read & (kCombSize - 1)];
    float b = comb_[(read - 1) & (kCombSize - 1)];
    float y = noise + feedback * (a + (b - a) * fractional);
    comb_[comb_write_] = y;
    comb_write_ = (comb_write_ + 1) & (kCombSize - 1);
    float whisper = y * normalization;
    carrier[i] = whisper * kInternalCarrierGain * kWhisperGain + carrier[i] * tone_level;
  }
}

bool Modulator::timbre_neutral(float variation) const {
  if (parameters_.freeze) {
    return false;
  }
  const float from_noon = fabsf(variation - 0.5f);
  switch (parameters_.voice_model) {
    case VOICE_MODEL_VOCODER:
      return variation <= kRingNeutral;
    case VOICE_MODEL_CHANNEL_VOCODER:
      return from_noon <= kChannelNoon;
    case VOICE_MODEL_CHOIR:
      return from_noon <= Swarm::kNoon;
    case VOICE_MODEL_FORMANT_FILTER:
      return from_noon <= kFormantNoon;
    case VOICE_MODEL_WHISPER:
      return from_noon <= kWhisperNoon;
    default:
      return false;
  }
}

void Modulator::RingModulate(float note, float* out, size_t size) {
  // out * (dry + wet * cos), at the input's power: the cosine's mean square
  // is 1/2.
  float depth = min(max(
      (parameters_.variation - kRingNeutral) / (kRingFade - kRingNeutral),
      0.0f), 1.0f);
  float dry = 1.0f - depth;
  float wet = depth * sqrtf(2.0f);
  float normalization = 1.0f / sqrtf(dry * dry + depth * depth);
  dry *= normalization;
  wet *= normalization;
  float ratio = kMinRingRatio * powf(kMaxRingRatio / kMinRingRatio, parameters_.variation);
  float increment = min(ratio * oscillator_.midi_to_increment(note), 0.45f);
  float angle = 2.0f * M_PI_F * increment;
  float c = cosf(angle);
  float s = sinf(angle);
  float x = ring_cos_;
  float y = ring_sin_;
  for (size_t i = 0; i < size; ++i) {
    out[i] *= dry + wet * x;
    float rotated = x * c - y * s;
    y = x * s + y * c;
    x = rotated;
  }
  // Keeps the phasor on the unit circle, against rounding.
  float radius = 1.0f / sqrtf(x * x + y * y);
  ring_cos_ = x * radius;
  ring_sin_ = y * radius;
}

}  // namespace warps
