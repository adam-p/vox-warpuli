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
  
enum OscillatorShape {
  OSCILLATOR_SHAPE_SAW,
  OSCILLATOR_SHAPE_PULSE,
  OSCILLATOR_SHAPE_NOISE
};

enum VoiceModel {
  // The carrier (internal oscillator at note, or input 1) shaped by the
  // modulator's envelope. Variation: ring modulation of the output by a sine,
  // from none (the classic vocoder) through 1/8 to 4 times the note's
  // frequency.
  VOICE_MODEL_VOCODER,
  // Stock Warps' 20-band vocoder, at 32 kHz (see ChannelVocoder), its
  // internal saw a swarm of eight (Chords' unison). Variation: the release
  // time, from fast to slow, the bands frozen from 0.93.
  VOICE_MODEL_CHANNEL_VOCODER,
  // The LPC vocoder with the internal oscillator at the modulator's own
  // pitch. Variation: how far that pitch is rounded to the nearest semitone.
  VOICE_MODEL_PITCH_FOLLOW,
  // The internal oscillator at the modulator's own pitch, joined by a swarm
  // of detuned saws. Variation, mirrored about noon (the internal oscillator
  // alone): clockwise the swarm, counter-clockwise none; each side ends in
  // digital effects (see Swarm).
  VOICE_MODEL_CHOIR,
  // The LPC vocoder, its internal carrier a chord of small saw swarms at
  // note (see Chords). Variation: the chord in six steps (unison, fifth,
  // fifth and octave, major, minor, sus4), and within each the voicing, from
  // close to open, then an octave below fading in.
  VOICE_MODEL_CHORDS,
  // Two resonators at the voice's first two formants in place of its whole
  // envelope (see LpcVocoder). Variation: below 0.5 the internal oscillator
  // at note, from 0.5 at the modulator's own pitch; from a talking filter at
  // noon to overtone singing towards either end.
  VOICE_MODEL_FORMANT_FILTER,
  // Whispered: noise in place of the carrier (internal or input 1).
  // Variation: from white noise to noise comb-filtered at note, pitched.
  VOICE_MODEL_WHISPER
};

struct Parameters {
  float modulator_drive;  // Input 2's amplifier drive, from Level 2.
  VoiceModel voice_model;
  bool freeze;          // Hold the modulator's voice, played at note.
  float formant_shift;  // 0..1: an octave down to an octave up, 0.5 = none.
  float note;           // Internal oscillator, VOICE_MODEL_VOCODER, and the
                        // ring modulation's reference.
  // The voice model's own control, 0..1 (see VoiceModel).
  float variation;
  // VOICE_MODEL_PITCH_FOLLOW, VOICE_MODEL_CHOIR and the followed half of
  // VOICE_MODEL_FORMANT_FILTER: the semitones added to the tracked pitch.
  float transpose;

  int32_t carrier_shape;  // 0 = external
};

}  // namespace warps

#endif  // WARPS_DSP_PARAMETERS_H_
