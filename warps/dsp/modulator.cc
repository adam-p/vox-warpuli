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

namespace warps {

using namespace std;
using namespace stmlib;

// LPC orders: the modulator's spectral envelope, and the carrier's spectrum
// that whitening removes.
const int kModulatorOrder = 40;
const int kCarrierOrder = 4;

// Brings the internal oscillators to RMS 0.15, the carrier level that
// LpcVocoder's excitation gain is set for.
const float kInternalCarrierGain = 0.26f;

// Input 1's amplifier drive for the external carrier: a gain of 0.42, which
// brings a standard 10 Vpp saw (the input's full scale is 16 Vpp) to RMS
// 0.15, as kInternalCarrierGain does for the internal oscillators.
const float kExternalCarrierDrive = 0.514f;

// VOICE_MODEL_CHOIR: the semitones from the tracked pitch of the voices after
// the first (which plays the pitch itself), one chord for each equal step of
// the variation. Intervals are just (3/2, 5/4, 6/5, 4/3): the voices'
// coinciding harmonics then match exactly instead of beating, as equal
// temperament's do. No key is needed, since every voice is a ratio of the
// tracked pitch.
const float kJustFifth = 7.01955f;
const float kJustMajorThird = 3.86314f;
const float kJustMinorThird = 3.15641f;
const float kJustFourth = 4.98045f;
const float kChords[][Modulator::kChoirVoices - 1] = {
  { 0.1f, -0.1f, 0.05f },  // Unison, detuned by up to 10 cents.
  { 12.0f, -12.0f, 24.0f },  // Octaves.
  { kJustFifth, 12.0f, -12.0f },  // Fifth.
  { kJustMajorThird, kJustFifth, 12.0f },  // Major.
  { kJustMinorThird, kJustFifth, 12.0f },  // Minor.
  { kJustFourth, kJustFifth, 12.0f },  // Suspended fourth.
};
const int32_t kNumChords = sizeof(kChords) / sizeof(kChords[0]);

// VOICE_MODEL_VOCODER: ring modulation of the output by a sine at a ratio of
// the note's frequency, from kMinRingRatio to kMaxRingRatio (exponentially)
// over the variation, faded in over its first kRingFade. Tied to the note,
// the ring modulation sounds the same on every note, and plays it in tune at
// whole ratios (an octave down at half ratios); at a fixed frequency, the
// output's pitch would be about twice that frequency whatever the note.
const float kMinRingRatio = 0.125f;
const float kMaxRingRatio = 4.0f;
const float kRingFade = 0.1f;

// VOICE_MODEL_LPC10: up to kLpc10FidelityEnd of the variation, the LPC-10
// voice from kLpc10MinOrder coefficients and the chips' fidelity to
// kLpc10MaxOrder (exponentially) and full fidelity; then, up to
// kNaturalVoiceEnd, a crossfade to the natural voice.
const int32_t kLpc10MinOrder = 3;
const float kLpc10FidelityEnd = 0.55f;
const float kNaturalVoiceEnd = 0.9f;

// VOICE_MODEL_WHISPER: the comb filter's feedback at the full variation, and
// the gain that brings the output to the internal saw's (noise excitations
// come out about 11 dB lower at the same carrier level).
const float kMaxCombFeedback = 0.98f;
const float kWhisperGain = 3.5f;

void Modulator::Init(float sample_rate) {
  bypass_ = false;

  for (int32_t i = 0; i < 2; ++i) {
    amplifier_[i].Init();
  }
  oscillator_.Init(sample_rate);
  for (int32_t i = 0; i < kChoirVoices - 1; ++i) {
    choir_oscillators_[i].Init(sample_rate);
  }
  fill(&comb_[0], &comb_[kCombSize], 0.0f);
  comb_write_ = 0;
  noise_state_ = 1;
  ring_cos_ = 1.0f;
  ring_sin_ = 0.0f;
  vocoder_.Init(sample_rate, kModulatorOrder, kCarrierOrder);
  pitch_tracker_.Init(sample_rate);
  tracked_note_.store(48.0f, memory_order_relaxed);
}

void Modulator::Analyze() {
  // Before the vocoder's analysis, which hands the hop back to Process().
  pitch_tracker_.Process(vocoder_.analysis_modulator_hop());
  if (pitch_tracker_.voiced()) {
    float note = 69.0f + 12.0f * log2f(pitch_tracker_.frequency() / 440.0f);
    tracked_note_.store(note, memory_order_relaxed);
  }
  vocoder_.Analyze(pitch_tracker_.voiced() ? pitch_tracker_.frequency() : 0.0f);
}

void Modulator::Process(ShortFrame* input, ShortFrame* output, size_t size) {
  if (bypass_) {
    copy(&input[0], &input[size], &output[0]);
    return;
  }
  float* carrier = buffer_[0];
  float* modulator = buffer_[1];
  float* aux_output = buffer_[2];
  float* main_output = buffer_[3];
  
  if (!parameters_.carrier_shape) {
    fill(&aux_output[0], &aux_output[size], 0.0f);
  }
  
  // Convert audio inputs to float and apply gain, without saturation: the
  // vocoder soft-clips its own output.
  short* input_samples = &input->l;
  if (!parameters_.carrier_shape) {
    amplifier_[0].Process(
        kExternalCarrierDrive,
        0.0f,
        input_samples,
        buffer_[0],
        aux_output,
        2,
        size);
  }
  amplifier_[1].Process(
      parameters_.modulator_drive,
      0.0f,
      input_samples + 1,
      buffer_[1],
      aux_output,
      2,
      size);

  // If necessary, render carrier. Otherwise, sum signals 1 and 2 for aux out.
  if (parameters_.carrier_shape) {
    // Scale phase-modulation input.
    for (size_t i = 0; i < size; ++i) {
      internal_modulation_[i] = static_cast<float>(input[i].l) / 32768.0f;
    }
    OscillatorShape shape = static_cast<OscillatorShape>(
        parameters_.carrier_shape - 1);
    VoiceModel model = parameters_.voice_model;
    float note = parameters_.note;
    if (model == VOICE_MODEL_PITCH_FOLLOW || model == VOICE_MODEL_CHOIR) {
      float tracked = tracked_note_.load(memory_order_relaxed);
      float snap = model == VOICE_MODEL_PITCH_FOLLOW ? parameters_.variation : 0.0f;
      note = tracked + snap * (roundf(tracked) - tracked) + parameters_.transpose;
    }
    float carrier_gain = kInternalCarrierGain * oscillator_.Render(
        shape,
        note,
        internal_modulation_,
        aux_output,
        size);
    for (size_t i = 0; i < size; ++i) {
      carrier[i] = aux_output[i] * carrier_gain;
    }
    if (model == VOICE_MODEL_CHOIR) {
      int32_t chord = static_cast<int32_t>(parameters_.variation * kNumChords);
      CONSTRAIN(chord, 0, kNumChords - 1);
      for (int32_t v = 0; v < kChoirVoices - 1; ++v) {
        float gain = kInternalCarrierGain * choir_oscillators_[v].Render(
            shape,
            note + kChords[chord][v],
            internal_modulation_,
            voice_,
            size);
        for (size_t i = 0; i < size; ++i) {
          carrier[i] += voice_[i] * gain;
          aux_output[i] += voice_[i];
        }
      }
      // The voices are mostly uncorrelated: the sum at one voice's level.
      const float scale = 1.0f / sqrtf(static_cast<float>(kChoirVoices));
      for (size_t i = 0; i < size; ++i) {
        carrier[i] *= scale;
        aux_output[i] *= scale;
      }
    }
  }
  
  if (parameters_.voice_model == VOICE_MODEL_WHISPER) {
    RenderWhisper(carrier, aux_output, size);
  }

  LpcVocoder::Settings settings;
  settings.freeze = parameters_.freeze;
  // The internal noise is white but for its resonance, which whitening would
  // flatten. The whisper's noise replaces the carrier and is whitened.
  settings.whiten_carrier =
      parameters_.carrier_shape != 1 + OSCILLATOR_SHAPE_NOISE ||
      parameters_.voice_model == VOICE_MODEL_WHISPER;
  if (parameters_.voice_model == VOICE_MODEL_LPC10) {
    float variation = parameters_.variation;
    float fidelity = min(variation / kLpc10FidelityEnd, 1.0f);
    settings.lpc10_order = static_cast<int32_t>(kLpc10MinOrder * powf(
        static_cast<float>(kLpc10MaxOrder) / kLpc10MinOrder, fidelity) + 0.5f);
    settings.lpc10_fidelity = fidelity;
    settings.natural_voice = (variation - kLpc10FidelityEnd) / (kNaturalVoiceEnd - kLpc10FidelityEnd);
    CONSTRAIN(settings.natural_voice, 0.0f, 1.0f);
    settings.natural_voice_period = 1.0f / oscillator_.midi_to_increment(parameters_.note);
  }
  settings.formant_shift = SemitonesToRatio(24.0f * (parameters_.formant_shift - 0.5f));
  vocoder_.Process(modulator, carrier, main_output, size, settings);
  if (parameters_.voice_model == VOICE_MODEL_VOCODER && parameters_.variation > 0.0f) {
    RingModulate(main_output, size);
  }

  // Convert back to integer and clip.
  while (size--) {
    output->l = Clip16(static_cast<int32_t>(*main_output * 32768.0f));
    output->r = Clip16(static_cast<int32_t>(*aux_output * 16384.0f));
    ++main_output;
    ++aux_output;
    ++output;
  }
}

void Modulator::RenderWhisper(float* carrier, float* aux_output, size_t size) {
  // Uniform noise through a feedback comb filter at the note's period, with
  // linear interpolation, at the internal oscillators' level: the comb's
  // power gain for white noise is 1 / (1 - feedback^2).
  float feedback = kMaxCombFeedback * parameters_.variation;
  float period = 1.0f / oscillator_.midi_to_increment(parameters_.note);
  while (period > kCombSize - 2) {
    period *= 0.5f;
  }
  period = max(period, 2.0f);
  int32_t delay = static_cast<int32_t>(period);
  float fractional = period - delay;
  float normalization = sqrtf(1.0f - feedback * feedback);
  for (size_t i = 0; i < size; ++i) {
    noise_state_ = noise_state_ * 1664525u + 1013904223u;
    float noise = (static_cast<float>(noise_state_ >> 8) / 16777216.0f - 0.5f) * 2.0f;
    int32_t read = comb_write_ - delay;
    float a = comb_[read & (kCombSize - 1)];
    float b = comb_[(read - 1) & (kCombSize - 1)];
    float y = noise + feedback * (a + (b - a) * fractional);
    comb_[comb_write_] = y;
    comb_write_ = (comb_write_ + 1) & (kCombSize - 1);
    aux_output[i] = y * normalization;
    carrier[i] = aux_output[i] * kInternalCarrierGain * kWhisperGain;
  }
}

void Modulator::RingModulate(float* out, size_t size) {
  // out * (dry + wet * cos), at the input's power: the cosine's mean square
  // is 1/2.
  float depth = min(parameters_.variation / kRingFade, 1.0f);
  float dry = 1.0f - depth;
  float wet = depth * sqrtf(2.0f);
  float normalization = 1.0f / sqrtf(dry * dry + depth * depth);
  dry *= normalization;
  wet *= normalization;
  float ratio = kMinRingRatio * powf(kMaxRingRatio / kMinRingRatio, parameters_.variation);
  float increment = min(ratio * oscillator_.midi_to_increment(parameters_.note), 0.45f);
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
