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
// Parameters of the modulator.

#ifndef WARPS_DSP_PARAMETERS_H_
#define WARPS_DSP_PARAMETERS_H_

#include "stmlib/stmlib.h"

namespace warps {
  
// The carrier, stepped by the button: input 1, or an internal one.
enum CarrierShape {
  CARRIER_SHAPE_EXTERNAL,
  CARRIER_SHAPE_SAW,    // Oscillator's saw.
  CARRIER_SHAPE_SWARM,  // Eight detuned, drifting saws (Chords' unison).
  CARRIER_SHAPE_NOISE,  // Oscillator's noise.
  CARRIER_SHAPE_FM      // Two-operator FM (FmVoice), at Parameters::fm_ratio.
};

enum VoiceModel {
  // The carrier (internal, at the pitch, or input 1) shaped by the
  // modulator's envelope. Variation: ring modulation of the output by a sine,
  // from none (the classic vocoder) through 1/8 to 4 times the note's
  // frequency.
  VOICE_MODEL_VOCODER,
  // Stock Warps' 20-band vocoder, at 32 kHz (see ChannelVocoder).
  // Variation, about noon (the plain vocoder): counter-clockwise effects on
  // the band levels (stutter, compression, stepped levels, quantize,
  // shuffle); clockwise a lengthening release with contrast, partial freeze
  // and shuffle, the bands frozen at the end (see Modulator).
  VOICE_MODEL_CHANNEL_VOCODER,
  // The internal carrier joined by a swarm of detuned saws. Variation,
  // mirrored about noon (the internal carrier alone): clockwise the swarm,
  // counter-clockwise none; each side ends in digital effects (see Swarm).
  VOICE_MODEL_CHOIR,
  // The LPC vocoder, its internal carrier a chord on the pitch (see Chords):
  // a saw a note for the saw, a small swarm a note for the swarm, noise
  // comb-filtered at each note for the noise. Variation: the chord in six
  // steps (unison, fifth, fifth and octave, major, minor, sus4), and within
  // each the voicing, from close to open, then an octave below fading in.
  VOICE_MODEL_CHORDS,
  // Two resonators at the voice's first two formants in place of its whole
  // envelope (see LpcVocoder). Variation, about noon (a talking filter):
  // effects that decay it, "dirty" counter-clockwise and "pretty" clockwise
  // (see FormantFilter and Modulator).
  VOICE_MODEL_FORMANT_FILTER,
  // Whispered: noise in place of the carrier (internal or input 1), with the
  // internal saw or swarm under it. Variation, about noon (the plain
  // whisper): counter-clockwise a crowd of whispers, fry and smear;
  // clockwise noise comb-filtered at the pitch, pitched.
  VOICE_MODEL_WHISPER
};

struct Parameters {
  float modulator_gain;   // Input 2's gain, from Level 2 (linear).
  // Input 2 should have the codec's analog boost (Modulator::kInputBoost),
  // which the main loop applies; see Modulator::set_input_boost().
  bool modulator_boost;
  // The prototype's: the stored voice's syllable, from Level 2, from 0 to 1
  // over them, or -1 for none (the sentence in order).
  float stored_selection;
  VoiceModel voice_model;
  bool freeze;          // The Algorithm knob's: hold the modulator's voice, played
                        // at note.
  // The button's: hold the modulator's recent frames, in any zone, the zone
  // keeping its carrier and its variation.
  bool freeze_switch;
  // With an internal carrier, input 1 works the freeze switch: a gate holds
  // it while high, or else each trigger toggles it.
  bool freeze_on_gate;
  float freeze_position;  // The position in them, 0 the oldest to 1 the newest.
  bool freeze_cv;         // The Algorithm CV is setting freeze_position.
  float formant_shift;  // 0..1: an octave down to an octave up, 0.5 = none.
  float note;           // The pitch from Level 1, as a MIDI note.
  // The voice model's own control, 0..1 (see VoiceModel).
  float variation;
  // The pitch follows the modulator's own (tracked) pitch, transposed by
  // transpose semitones, instead of note: for the internal carriers, the ring
  // modulation, the comb filters, the formant filter's harmonics and freeze.
  bool follow;
  float transpose;

  int32_t carrier_shape;  // CarrierShape.
  int32_t fm_ratio;       // CARRIER_SHAPE_FM's, an index in kFmRatios.
};

}  // namespace warps

#endif  // WARPS_DSP_PARAMETERS_H_
