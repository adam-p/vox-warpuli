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

#ifndef WARPS_DSP_MODULATOR_H_
#define WARPS_DSP_MODULATOR_H_

#include <atomic>

#include "stmlib/stmlib.h"
#include "stmlib/dsp/dsp.h"
#include "stmlib/dsp/parameter_interpolator.h"

#include "warps/dsp/channel_vocoder.h"
#include "warps/dsp/chords.h"
#include "warps/dsp/fm_voice.h"
#include "warps/dsp/lpc_vocoder.h"
#include "warps/dsp/oscillator.h"
#include "warps/dsp/parameters.h"
#include "warps/dsp/pitch_tracker.h"
#include "warps/dsp/stored_voice.h"
#include "warps/dsp/swarm.h"

namespace warps {

const size_t kMaxBlockSize = 96;

typedef struct { short l; short r; } ShortFrame;

// Input 2, the modulator: each sample averaged with the one before, which
// nulls half the sample rate (the codec's lowest bit flickers there, at about
// -88 dBFS on Adam's unit; the rest of its noise is at about -96 dBFS) at the
// cost of 3 dB at 8 kHz; then a gate; then the gain. The aux output's dry
// voice skips the average (the flicker is inaudible there, even at Level 2's
// most) but has the same gate and gain.
//
// The gate follows the signal's power, rising with a time constant of about
// 3 ms and falling with one of about 30 ms (on noise, it then sits about 5
// dB over the noise's mean power; stock Warps' faster rise sat about 8 dB
// over it). Once the power has been
// under the threshold for kGateHold samples, the gate closes to silence
// with a time constant of about 20 ms; it reopens within about a
// millisecond. Otherwise the vocoder plays the carrier shaped by the
// converter's noise whenever there is no voice. The threshold is
// kGateThreshold, 11 dB above that noise; with the codec's analog boost
// (which raises the voice but not the noise) kBoostedGateThreshold, 24 dB
// under quiet line-level speech (about -66 dBFS from a TE EP-2350 Ting,
// before the boost). At 32 kHz.
class ModulatorInput {
 public:
  ModulatorInput() { }
  ~ModulatorInput() { }

  void Init() {
    previous_ = 0.0f;
    level_ = 0.0f;
    gate_ = 0.0f;
    hold_ = 0;
    gain_ = 0.0f;
    fade_ = 1.0f;
  }

  // The codec's gain on the input changed by power_ratio: the gate's level
  // follows, so that it does not open on the old level against a new
  // threshold.
  void RescaleLevel(float power_ratio) {
    level_ *= power_ratio;
  }

  bool open() const { return hold_ > 0; }

  // out: the input at gain, averaged; dry: the same without the average.
  // boost: the codec's analog boost is on. fade: the input's level before
  // the gate, 0 to 1, reached linearly over the block.
  void Process(float gain, bool boost, float fade, const short* in, float* out,
               float* dry, size_t in_stride, size_t size) {
    stmlib::ParameterInterpolator gain_modulation(&gain_, gain, size);
    stmlib::ParameterInterpolator fade_modulation(&fade_, fade, size);
    const float threshold = boost ? kBoostedGateThreshold : kGateThreshold;
    float previous = previous_;
    float level = level_;
    float gate = gate_;
    int32_t hold = hold_;
    for (size_t i = 0; i < size; ++i) {
      float x = fade_modulation.Next() * static_cast<float>(*in) / 32768.0f;
      in += in_stride;
      float s = 0.5f * (x + previous);
      previous = x;
      float error = s * s - level;
      level += error * (error > 0.0f ? kLevelAttack : kLevelRelease);
      if (level >= threshold) {
        hold = kGateHold;
        gate += kGateOpen * (1.0f - gate);
      } else if (hold > 0) {
        --hold;
      } else {
        gate -= kGateClose * gate;
      }
      const float gated_gain = gate * gain_modulation.Next();
      out[i] = s * gated_gain;
      dry[i] = x * gated_gain;
    }
    previous_ = previous;
    level_ = level;
    gate_ = gate;
    hold_ = hold;
  }

 private:
  static constexpr float kGateThreshold = 3.16e-9f;  // -85 dBFS, as power.
  static constexpr float kBoostedGateThreshold = 1.12e-8f;  // -79.5 dBFS.
  static constexpr float kLevelAttack = 0.01f;  // About 3 ms.
  static constexpr float kLevelRelease = 0.001f;  // About 30 ms.
  static const int32_t kGateHold = 1600;  // 50 ms.
  static constexpr float kGateOpen = 0.03f;  // About 1 ms.
  static constexpr float kGateClose = 0.0016f;  // About 20 ms.

  float previous_;
  float level_;
  float gate_;  // 0: closed, 1: open.
  int32_t hold_;  // Samples left before the gate starts closing.
  float gain_;
  float fade_;

  DISALLOW_COPY_AND_ASSIGN(ModulatorInput);
};

class SaturatingAmplifier {
 public:
  SaturatingAmplifier() { }
  ~SaturatingAmplifier() { }
  void Init() {
    level_ = 0.0f;
  }

  void Process(
      float drive,
      float limit,
      short* in,
      float* out,
      size_t in_stride,
      size_t size) {
    // Process noise gate
    float level = level_;
    for (size_t i = 0; i < size; ++i) {
      float s = static_cast<float>(*in) / 32768.0f;
      float error = s * s - level;
      level += error * (error > 0.0f ? 0.1f: 0.0001f);
      s *= level <= 0.0001f ? (1.0f / 0.0001f) * level : 1.0f;
      out[i] = s;
      in += in_stride;
    }
    level_ = level;
    
    // Process overdrive / gain
    float drive_2 = drive * drive;
    float pre_gain_a = drive * 0.5f;
    float pre_gain_b = drive_2 * drive_2 * drive * 24.0f;
    float pre_gain = pre_gain_a + (pre_gain_b - pre_gain_a) * drive_2;
    float drive_squished = drive * (2.0f - drive);
    float post_gain = 1.0f / stmlib::SoftClip(
          0.33f + drive_squished * (pre_gain - 0.33f));
    stmlib::ParameterInterpolator pre_gain_modulation(
        &pre_gain_,
        pre_gain,
        size);
    stmlib::ParameterInterpolator post_gain_modulation(
        &post_gain_,
        post_gain,
        size);
    
    if (limit == 0.0f) {
      for (size_t i = 0; i < size; ++i) out[i] *= pre_gain_modulation.Next();
      return;
    }
    for (size_t i = 0; i < size; ++i) {
      float pre = pre_gain_modulation.Next() * out[i];
      float post = stmlib::SoftClip(pre) * post_gain_modulation.Next();
      out[i] = pre + (post - pre) * limit;
    }
  }

 private:
  float level_;
  float post_gain_;
  float pre_gain_;
  float unclipped_gain_;

  DISALLOW_COPY_AND_ASSIGN(SaturatingAmplifier);
};

class Modulator {
 public:
  Modulator() { }
  ~Modulator() { }

  // channel_vocoder (VOICE_MODEL_CHANNEL_VOCODER's) and chords (the chords
  // and the swarm carrier) are kept outside the modulator so that the
  // firmware can place them in CCM (main RAM cannot hold them beside the rest
  // and leave room for the stack).
  void Init(float sample_rate, ChannelVocoder* channel_vocoder, Chords* chords);
  // Whether the pitch tracker hears a pitch in the modulator now.
  inline bool tracking() const { return pitch_tracker_.voiced(); }
  // Whether a Timbre of variation is at the voice model's neutral position,
  // where it adds nothing: the vocoder's fully counter-clockwise, the channel
  // vocoder's, choir's, formant filter's and whisper's about noon. The chords
  // zone has none (Timbre picks the chord), nor has the knob's freeze.
  bool timbre_neutral(float variation) const;
  // Audio interrupt side.
  void Process(ShortFrame* input, ShortFrame* output, size_t size);
  // Main loop side: tracks the pitch of the modulator's last complete hop,
  // then see LpcVocoder::Analyze().
  inline bool analysis_pending() const { return vocoder_.analysis_pending(); }
  void Analyze();
  // The same a step at a time (see LpcVocoder::AnalyzeStep()): the pitch
  // tracker goes with the first. Returns whether steps are left.
  bool AnalyzeStep();

  inline Parameters* mutable_parameters() { return &parameters_; }
  inline const Parameters& parameters() { return parameters_; }
  
  // The aux output (the dry voice) is delayed by this many samples (26 ms at
  // 32 kHz) to line up with the main output: the LPC analysis (its 24 ms
  // window, run every 8 ms hop and heard from the next) puts the main output's
  // onsets 22 to 28 ms behind the voice's in every zone, the channel
  // vocoder's included.
  static const int32_t kAuxDelay = 832;

  // VOICE_MODEL_WHISPER's comb filter delay line: periods up to this many
  // samples (31 Hz); longer ones are taken an octave up.
  static const int kCombSize = 1024;

  inline bool bypass() const { return bypass_; }
  inline void set_bypass(bool bypass) { bypass_ = bypass; }

  // Off, for a host without the module's jacks (the Deluge), Process() leaves
  // out what only they need: the aux output (silent) and input 1's trigger.
  inline void set_jacks(bool jacks) { jacks_ = jacks; }

  // The codec's analog boost on input 2 (its line input gain from +1.5 dB to
  // +12 dB), as Parameters::modulator_boost asks for it. The codec's gain and
  // the samples already converted cannot change together, so Process()
  // fades input 2 out over a block, then asks for the codec's gain
  // (codec_boost()); the main loop sets it and reports it
  // (set_codec_boost_applied()); after kBoostSettleBlocks more blocks, for
  // the converter's pipeline, Process() takes the boost off the gain (or
  // stops), moves the gate's threshold (input_boost()), and fades input 2
  // back in. A dip of a few milliseconds, only as the knob crosses over.
  static constexpr float kInputBoost = 3.3497f;  // +10.5 dB.
  inline bool codec_boost() const { return codec_boost_.load(std::memory_order_relaxed); }
  inline void set_codec_boost_applied(bool boost) {
    codec_boost_applied_.store(boost, std::memory_order_relaxed);
  }
  inline bool input_boost() const { return input_boost_; }

 private:
  void RenderWhisper(float note, bool tone, float* carrier, size_t size);
  void RingModulate(float note, float* out, size_t size);
  // CARRIER_SHAPE_FM's shape for this block (its movement advanced).
  FmShape FmCarrierShape(size_t size);
  // With an internal carrier, input 1 works the freeze switch. Runs every
  // block, whatever the carrier.
  void FreezeFromInput1(const ShortFrame* input, size_t size);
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

  bool bypass_;
  bool jacks_;
  
  Parameters parameters_;
  
  SaturatingAmplifier amplifier_;  // Input 1, the external carrier.
  ModulatorInput modulator_input_;  // Input 2.
  // The boost's switch (see kInputBoost).
  enum BoostSwitch {
    BOOST_STEADY,
    BOOST_FADING_OUT,
    BOOST_WAITING,  // For the main loop to set the codec's gain.
    BOOST_SETTLING,
    BOOST_FADING_IN
  };
  static const int32_t kBoostSettleBlocks = 4;
  void SwitchBoost();
  BoostSwitch boost_switch_;
  int32_t boost_settle_;
  bool input_boost_;  // The boost is taken off the gain.
  float input_fade_;  // Input 2's level, 0 to 1, for the switch.
  std::atomic<bool> codec_boost_;
  std::atomic<bool> codec_boost_applied_;
  Oscillator oscillator_;
  FmVoice fm_voice_;          // CARRIER_SHAPE_FM's.
  float fm_movement_phase_;   // Its index's sweep (kFmMovementHz).
  Swarm swarm_;  // VOICE_MODEL_CHOIR's.
  // VOICE_MODEL_CHORDS' chord, and the swarm carrier (its unison). Given to
  // Init().
  Chords* chords_;
  ChannelVocoder* channel_vocoder_;  // Given to Init().
  LpcVocoder vocoder_;
  PitchTracker pitch_tracker_;
  // The modulator's tracked pitch as a MIDI note: written by Analyze(), read
  // by Process().
  std::atomic<float> tracked_note_;

  float swarm_sum_[kMaxBlockSize];  // The swarm's saws, before they are scaled.
  float comb_[kCombSize];
  int32_t comb_write_;
  uint32_t noise_state_;
  float fry_phase_;     // VOICE_MODEL_WHISPER's fry: the bursts'.
  float fry_envelope_;
  float sample_rate_;
  // The freeze switch's wander (see kWanderSeconds).
  float wander_reference_;  // The position when it last moved.
  int32_t wander_idle_;     // Samples since.
  float wander_amount_;     // 0 to 1.
  float wander_phase_;
  // The channel vocoder's formant shift: held while the freeze switch is on.
  float channel_formant_shift_;

  // The voice model and knob freeze playing, which follow Parameters' once the
  // main output has faded out (see kModelChangeHold).
  VoiceModel active_model_;
  bool active_freeze_;
  int32_t model_change_countdown_;
  float model_change_fade_;

  // VOICE_MODEL_VOCODER's ring modulator: a sine as a rotating phasor.
  float ring_cos_;
  float ring_sin_;

  // Input 1 working the freeze switch (FreezeFromInput1()).
  float trigger_coefficient_;
  float trigger_high_pass_;
  float trigger_previous_;
  bool trigger_rise_armed_;  // Back under kTriggerRearm since the last rise.
  bool trigger_fall_armed_;
  size_t trigger_hold_off_;  // Samples left before an edge can count.
  float buffer_[4][kMaxBlockSize];

  // See kAuxDelay: the aux output's samples, oldest at aux_delay_index_.
  short aux_delay_[kAuxDelay];
  int32_t aux_delay_index_;
  
  DISALLOW_COPY_AND_ASSIGN(Modulator);
};

}  // namespace warps

#endif  // WARPS_DSP_MODULATOR_H_
