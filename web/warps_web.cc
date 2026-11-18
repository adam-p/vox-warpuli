// Browser build of the Warps LPC fork: the firmware's Modulator, CvScaler, Ui
// and Settings, wired as warps/warps.cc wires them, against the fake drivers
// in web/shim. The page's AudioWorklet calls the exports below.
//
// modulator.cc is compiled here rather than on its own, so that the
// diagnostics can use its constants (kMinRingRatio, ...), and the
// fork's headers are read with private members public, so that they can read
// the DSP's state. The standard headers come first, unaffected.
//
// A prototype's variant tree (tools/build_web.py --variant), first on the
// include path, replaces fork files and may add, with web_variant.h,
// diagnostics (VARIANT_DIAGNOSTICS) and test controls for its page
// (VARIANT_TESTS: names separated by ";", each either a value from 0 to 1,
// optionally "name=default", or, as "name:option,option,...", the index of an
// option), whose values its code reads from web_tests[].

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <inttypes.h>
#include <math.h>
#include <stddef.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE  // Native builds, to compare with the browser's.
#endif

// The page's test controls' values (see VARIANT_TESTS), for a variant's code.
const int kMaxTests = 48;
float web_tests[kMaxTests];

#define private public
#include "warps/cv_scaler.h"
#include "warps/dsp/modulator.cc"
#include "warps/settings.h"
#include "warps/ui.h"
#undef private

#if __has_include("web_variant.h")
#include "web_variant.h"
#endif
#ifndef VARIANT_DIAGNOSTICS
#define VARIANT_DIAGNOSTICS(X)
#endif
#ifndef VARIANT_TESTS
#define VARIANT_TESTS ""
#endif

using namespace warps;

namespace warps {

float Adc::pots_[4];
float Adc::algorithm_cv_;
float Adc::level_1_cv_;
bool NormalizationProbe::state_;
uint32_t Leds::main_;
uint32_t Leds::osc_;
bool Switches::pressed_;

}  // namespace warps

const int32_t kSampleRate = 32000;
const size_t kBlockSize = 20;

CvScaler cv_scaler;
Modulator modulator;
ChannelVocoder channel_vocoder;
Chords chords;
bool codec_boost = false;  // The codec's line input gain on input 2.
// Page only: the freeze switch's Wander stopped (see warps_set_wander()).
bool wander_off = false;
Settings settings;
Ui ui;

// Codec frames: l is the carrier input and the main output, r the modulator
// input and the aux output.
ShortFrame input[kBlockSize];
ShortFrame output[kBlockSize];

// Diagnostics: name and value, the values worked out in warps_diagnostics()
// as Modulator::Process() and LpcVocoder work them out.
#define DIAGNOSTICS(X) \
  X(zone, cv_scaler.zone_) \
  X(voice_model, p.voice_model) \
  X(freeze, p.freeze) \
  X(formant_shift, p.formant_shift) \
  X(formant_octaves, 2.0f * (p.formant_shift - 0.5f)) \
  X(note, p.note) \
  X(note_hz, NoteHz(p.note)) \
  X(variation, p.variation) \
  X(follow, p.follow) \
  X(transpose, p.transpose) \
  X(carrier_shape, p.carrier_shape) \
  X(fm_ratio, p.fm_ratio) \
  X(freeze_on_gate, p.freeze_on_gate) \
  X(modulator_gain_db, 20.0f * log10f(std::max(p.modulator_gain, 1e-6f))) \
  X(input_boost, modulator.input_boost()) \
  X(tracker_frequency, modulator.pitch_tracker_.frequency()) \
  X(tracker_voiced, modulator.pitch_tracker_.voiced()) \
  X(tracker_aperiodicity, modulator.pitch_tracker_.aperiodicity()) \
  X(tracked_note, tracked) \
  X(carrier_note, carrier_note) \
  X(carrier_hz, NoteHz(carrier_note)) \
  X(swarm_count, swarm.count) \
  X(swarm_spread_cents, swarm.spread) \
  X(swarm_drift_cents, swarm.drift) \
  X(swarm_octave_up, swarm.up) \
  X(swarm_octave_down, swarm.down) \
  X(swarm_phaser, swarm.phaser) \
  X(swarm_phaser_feedback, swarm.phaser_feedback) \
  X(swarm_carrier_amount, swarm.carrier_amount) \
  X(swarm_carrier_rate_held_hz, modulator.swarm_.carrier_rate()) \
  X(swarm_output_amount, swarm.output_amount) \
  X(swarm_output_rate_held_hz, modulator.swarm_.output_rate()) \
  X(swarm_stutter, swarm.stutter) \
  X(swarm_stutter_ms, 1000.0f * modulator.swarm_.stutter_length() / kSampleRate) \
  X(swarm_stutter_repeating, modulator.swarm_.stutter_repeating()) \
  X(ring_depth, ring_depth) \
  X(ring_ratio, ring_ratio) \
  X(ring_hz, ring_increment * kSampleRate) \
  X(chords_chord, modulator.chords_->chord()) \
  X(chords_open, modulator.chords_->open()) \
  X(chords_sub, modulator.chords_->sub()) \
  X(formant_f1_hz, v.current_.formant_hz[0]) \
  X(formant_f2_hz, v.current_.formant_hz[1]) \
  X(formant_f2_db, 20.0f * log10f(v.current_.formant_amplitude[1] / v.current_.formant_amplitude[0])) \
  X(formant_f1_played_hz, v.formant_filter_.played_hz(0)) \
  X(formant_f2_played_hz, v.formant_filter_.played_hz(1)) \
  X(formant_q1, v.formant_filter_.q(0)) \
  X(formant_q2, v.formant_filter_.q(1)) \
  X(formant_leveler_db, 20.0f * log10f(v.formant_filter_.leveler())) \
  X(formant_smear, v.formant_filter_.effect(FORMANT_SMEAR)) \
  X(formant_stepped, v.formant_filter_.effect(FORMANT_STEPPED)) \
  X(formant_grid, v.formant_filter_.effect(FORMANT_GRID)) \
  X(formant_bit_errors, v.formant_filter_.effect(FORMANT_BIT_ERRORS)) \
  X(formant_overtones, v.formant_filter_.effect(FORMANT_OVERTONES)) \
  X(formant_harmonic_jumps, v.formant_filter_.effect(FORMANT_HARMONIC_JUMPS)) \
  X(formant_resonator_drive, v.formant_filter_.effect(FORMANT_RESONATOR_DRIVE)) \
  X(formant_sines, v.formant_filter_.effect(FORMANT_SINES)) \
  X(formant_plucks, v.formant_filter_.effect(FORMANT_PLUCKS)) \
  X(formant_output_drive, v.formant_filter_.effect(FORMANT_OUTPUT_DRIVE)) \
  X(formant_subharmonic, v.formant_filter_.effect(FORMANT_SUBHARMONIC)) \
  X(comb_feedback, kMaxCombFeedback * whisper_comb) \
  X(whisper_crowd, whisper_effects * kWhisperCrowd) \
  X(whisper_fry, whisper_effects * kWhisperFry) \
  X(whisper_smear, whisper_effects * kWhisperSmear) \
  X(comb_hz, kSampleRate / comb_period) \
  X(modulator_order, v.modulator_order_) \
  X(modulator_gain, v.current_.gain) \
  X(modulator_rms, v.current_.rms) \
  X(modulator_noise, v.current_.noise) \
  X(whitening_gain, v.whitening_gain_) \
  X(freeze_peak_rms, v.peak_rms_) \
  X(freeze_grain_playing, v.grain_playing_) \
  X(freeze_grain_hz, v.grain_length_ ? 2.0f * kSampleRate / v.grain_length_ : 0.0f) \
  X(freeze_switch, p.freeze_switch) \
  X(scan_position, v.scan_position_) \
  X(scan_holding, scan_holding) \
  X(scan_note, scan_note) \
  X(scan_frames, v.scan_count_) \
  X(scan_frames_most, LpcVocoder::kScanFrames) \
  X(scan_frames_least, LpcVocoder::kScanMinFrames) \
  X(scan_wander_amount, modulator.wander_amount_) \
  X(channel_scan_frames, modulator.channel_vocoder_->scan_count()) \
  X(channel_scan_holding, modulator.channel_vocoder_->holding()) \
  X(channel_scan_position, modulator.channel_vocoder_->scan_played()) \
  X(freeze_cv, p.freeze_cv) \
  X(main_led, Leds::main()) \
  X(osc_led, Leds::osc()) \
  VARIANT_DIAGNOSTICS(X)

#define DIAGNOSTIC_NAME(name, value) #name ","
#define DIAGNOSTIC_COUNT(name, value) + 1
#define DIAGNOSTIC_VALUE(name, value) diagnostics[i++] = static_cast<float>(value);

const char kDiagnosticNames[] = DIAGNOSTICS(DIAGNOSTIC_NAME);
float diagnostics[0 DIAGNOSTICS(DIAGNOSTIC_COUNT)];

float NoteHz(float note) {
  return modulator.oscillator_.midi_to_increment(note) * kSampleRate;
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void warps_init() {
  modulator.Init(kSampleRate, &channel_vocoder, &chords);
  settings.Init();
  cv_scaler.Init(settings.mutable_calibration_data());
  ui.Init(&settings, &cv_scaler, &modulator);
}

EMSCRIPTEN_KEEPALIVE ShortFrame* warps_input() { return input; }
EMSCRIPTEN_KEEPALIVE ShortFrame* warps_output() { return output; }
EMSCRIPTEN_KEEPALIVE int warps_block_size() { return kBlockSize; }

// One block: the audio interrupt's FillBuffer(), then one pass of the main
// loop, which on the module runs between interrupts.
EMSCRIPTEN_KEEPALIVE void warps_process() {
  // The codec's analog boost on input 2, as the converter would see it.
  if (codec_boost) {
    for (size_t i = 0; i < kBlockSize; ++i) {
      input[i].r = stmlib::Clip16(static_cast<int32_t>(input[i].r * Modulator::kInputBoost));
    }
  }
  cv_scaler.Read(modulator.mutable_parameters());
  if (wander_off) {
    // As if the held place had just moved: Wander stays at none.
    modulator.wander_idle_ = 0;
    modulator.wander_amount_ = 0.0f;
  }
  modulator.Process(input, output, kBlockSize);
  ui.Poll();
  ui.DoEvents();
  // The main loop's part in warps.cc: the boost, as the modulator asks.
  codec_boost = modulator.codec_boost();
  modulator.set_codec_boost_applied(codec_boost);
  if (modulator.analysis_pending()) {
    modulator.Analyze();
  }
}

// Knob positions, 0 to 1: Level 1, Level 2, Algorithm, Timbre.
EMSCRIPTEN_KEEPALIVE void warps_set_pot(int index, float value) {
  Adc::set_pot(index, value);
}

EMSCRIPTEN_KEEPALIVE void warps_set_button(int pressed) {
  Switches::set_pressed(pressed != 0);
}

// The page's own controls for what the button does: the carrier (CarrierShape)
// and whether the pitch follows the modulator's.
EMSCRIPTEN_KEEPALIVE void warps_set_carrier(int shape) {
  ui.carrier_shape_ = shape;
  ui.UpdateCarrierShape();
}

// The button's hold settings (see Ui): the FM carrier's ratio (an index in
// kFmRatios) and whether a gate in input 1 holds the freeze switch (or each
// trigger toggles it).
EMSCRIPTEN_KEEPALIVE void warps_set_fm_ratio(int ratio) {
  ui.fm_ratio_ = ratio;
  ui.UpdateFmRatio();
}

EMSCRIPTEN_KEEPALIVE void warps_set_freeze_on_gate(int gate) {
  ui.freeze_on_gate_ = gate != 0;
  ui.UpdateFreezeOnGate();
}

// Page only, not on the module: 1 stops the freeze switch's Wander, so that
// the held place stays exactly where it is.
EMSCRIPTEN_KEEPALIVE void warps_set_wander(int on) {
  wander_off = on == 0;
}

EMSCRIPTEN_KEEPALIVE void warps_set_follow(int follow) {
  ui.follow_ = follow != 0;
  ui.UpdateFollow();
}

// The Algorithm CV, in volts: about +-5 V is the ADC's whole range.
EMSCRIPTEN_KEEPALIVE void warps_set_algorithm_cv(float volts) {
  Adc::set_algorithm_cv(volts / 10.0f);
}

// The Level 1 CV, in volts, 1 V an octave: settings.cc's default pitch
// calibration takes 110 semitones per ADC unit.
EMSCRIPTEN_KEEPALIVE void warps_set_level_1_cv(float volts) {
  Adc::set_level_1_cv(12.0f * volts / 110.0f);
}

EMSCRIPTEN_KEEPALIVE void warps_set_freeze(int on) {
  modulator.mutable_parameters()->freeze_switch = on != 0;
}

// The variant's test controls (VARIANT_TESTS), and setting their values.
EMSCRIPTEN_KEEPALIVE const char* warps_test_names() { return VARIANT_TESTS; }
EMSCRIPTEN_KEEPALIVE void warps_set_test(int index, float value) {
  if (index >= 0 && index < kMaxTests) {
    web_tests[index] = value;
  }
}

// Comma-separated, one for each value of warps_diagnostics().
EMSCRIPTEN_KEEPALIVE const char* warps_diagnostic_names() { return kDiagnosticNames; }
EMSCRIPTEN_KEEPALIVE int warps_diagnostic_count() {
  return sizeof(diagnostics) / sizeof(diagnostics[0]);
}

EMSCRIPTEN_KEEPALIVE float* warps_diagnostics() {
  const Parameters& p = modulator.parameters_;
  const LpcVocoder& v = modulator.vocoder_;
  const VoiceModel model = p.voice_model;

  float tracked = modulator.tracked_note_.load(std::memory_order_relaxed);
  // As Modulator::Process(): the freeze switch's scan plays the notes kept
  // with its frames.
  const bool channel_model = modulator.active_model_ == VOICE_MODEL_CHANNEL_VOCODER;
  const bool scan_holding = channel_model ? modulator.channel_vocoder_->holding() : v.scanning();
  const float scan_note = channel_model ? modulator.channel_vocoder_->held_note() : v.scan_note();
  float carrier_note = p.follow ? (scan_holding ? scan_note : tracked) + p.transpose : p.note;
  const Swarm::Shape swarm = Swarm::GetShape(p.variation);

  bool ring = model == VOICE_MODEL_VOCODER && p.variation > 0.0f;
  float ring_depth = ring ? std::min(std::max(
      (p.variation - kRingNeutral) / (kRingFade - kRingNeutral), 0.0f), 1.0f) : 0.0f;
  float ring_ratio = kMinRingRatio * powf(kMaxRingRatio / kMinRingRatio, p.variation);
  float ring_increment = ring
      ? std::min(ring_ratio * modulator.oscillator_.midi_to_increment(carrier_note), 0.45f)
      : 0.0f;

  // Modulator::RenderWhisper().
  float comb_period = 1.0f / modulator.oscillator_.midi_to_increment(carrier_note);
  while (comb_period > Modulator::kCombSize - 2) {
    comb_period *= 0.5f;
  }
  comb_period = std::max(comb_period, 2.0f);
  float whisper_comb, whisper_effects;
  WhisperTimbre(p.variation, &whisper_comb, &whisper_effects);

  int i = 0;
  DIAGNOSTICS(DIAGNOSTIC_VALUE)
  return diagnostics;
}


// The current frame's reflection coefficients, k[1..order] (Diagnostics
// modulator_order).
EMSCRIPTEN_KEEPALIVE const float* warps_modulator_k() { return modulator.vocoder_.current_.k; }

}  // extern "C"
