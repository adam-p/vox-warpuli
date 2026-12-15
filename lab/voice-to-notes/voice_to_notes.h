// Copyright 2026 Adam Pritchard.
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
//
// -----------------------------------------------------------------------------
//
// Turns a recording of one voice into notes, with the whole recording at hand.
//
// Every hop (8 ms) is measured: its pitch (PitchTracker), and its level from
// 150 Hz to 1 kHz (without rumble and sibilants). The singer's tuning is
// learned over the recording. A Viterbi search then finds the cheapest
// sequence of notes and rests: a hop costs by how far its pitch is from its
// note, and starting a note costs a fixed amount, less where the level dips
// (the consonant of a "da"), so a repeated note is split only at a dip.

#ifndef VOICE_TO_NOTES_H_
#define VOICE_TO_NOTES_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "warps/dsp/pitch_tracker.h"

namespace voice_to_notes {

const float kSampleRate = 32000.0f;
const float kHopSeconds = warps::kHop / kSampleRate;

struct Settings {
  float pitch_cost = 0.5f;       // Per semitone from the note, per hop.
  float pitch_cost_cap = 1.4f;   // The most a hop's pitch costs.
  float unvoiced_cost = 0.8f;   // An unvoiced hop in a note.
  float rest_cost = 1.4f;        // A voiced hop in a rest.
  float start_cost = 6.0f;       // A note after a rest.
  float change_cost = 8.0f;      // A note straight after another pitch.
  float repeat_cost = 7.0f;     // A note straight after the same pitch.
  float dip_weight = 2.5f;       // Off the costs above, per dB of dip.
  float dip_floor = 4.5f;        // dB: a shallower dip is no consonant.
  float dip_cap = 16.0f;         // dB: a deeper dip counts no more.
  float quiet = 22.0f;           // dB under the loud hops: silence.
  float min_seconds = 0.06f;     // Shorter notes are dropped.
  float slide_seconds = 0.1f;    // A shorter note that runs straight into a
                                 // longer one is the slide into it.
};

struct Note {
  float start;    // Seconds.
  float end;
  float pitch;    // The sung pitch: a MIDI note, with its fraction.
  int note;       // The nearest semitone, in the singer's tuning.
  int velocity;   // 1 to 127.
};

// A note on the grid: in steps from the recording's start.
struct GridNote {
  int start;
  int length;
  int note;
  int velocity;
};

// Moves the notes onto a grid of step_seconds. A singer is early or late by
// about the same amount throughout, and so is the recording: that is learned
// as the circular mean of each start's fraction of a step, and taken off, up
// to a quarter of a step. Where two notes fall on one step, the second moves
// to the next step if it is free there; otherwise the longer one is kept.
inline std::vector<GridNote> ToGrid(const std::vector<Note>& notes, float step_seconds, float* late_seconds = nullptr) {
  float c = 0.0f, s = 0.0f;
  for (const Note& note : notes) {
    const float angle = 2.0f * float(M_PI) * note.start / step_seconds;
    const float weight = note.end - note.start;
    c += weight * cosf(angle);
    s += weight * sinf(angle);
  }
  float late = c == 0.0f && s == 0.0f ? 0.0f : atan2f(s, c) / (2.0f * float(M_PI));
  late = std::max(-0.25f, std::min(0.25f, late));
  if (late_seconds) *late_seconds = late * step_seconds;

  std::vector<GridNote> result;
  std::vector<float> seconds;  // Each kept note's, as sung.
  for (size_t i = 0; i < notes.size(); ++i) {
    const Note& note = notes[i];
    GridNote g;
    g.start = std::max(0, int(floorf(note.start / step_seconds - late + 0.5f)));
    const int end = int(floorf(note.end / step_seconds - late + 0.5f));
    g.note = note.note;
    g.velocity = note.velocity;
    if (!result.empty() && g.start <= result.back().start) {
      const int next = i + 1 < notes.size() ? int(floorf(notes[i + 1].start / step_seconds - late + 0.5f)) : 1 << 30;
      if (note.end - note.start >= 0.5f * step_seconds && seconds.back() >= 0.5f * step_seconds &&
          next > result.back().start + 1) {
        g.start = result.back().start + 1;
      } else if (note.end - note.start > seconds.back()) {
        g.start = result.back().start;
        result.pop_back();
        seconds.pop_back();
      } else {
        continue;
      }
    }
    g.length = std::max(1, end - g.start);
    if (!result.empty()) result.back().length = std::min(result.back().length, g.start - result.back().start);
    result.push_back(g);
    seconds.push_back(note.end - note.start);
  }
  return result;
}

struct Hop {
  float pitch;  // MIDI note; only if voiced.
  float level;  // dB, 150 Hz to 1 kHz.
  float dip;    // dB the level is under the louder hops on both sides.
  bool voiced;
};

class VoiceToNotes {
 public:
  Settings settings;

  // samples: at kSampleRate. Returns the notes in order, not overlapping.
  std::vector<Note> Process(const float* samples, size_t size) {
    Measure(samples, size);
    FindTuning();
    return Segment();
  }

  const std::vector<Hop>& hops() const { return hops_; }
  // Semitones the singer is from A440, -0.5 to 0.5.
  float tuning() const { return tuning_; }

 private:
  static const int kLowestNote = 34;   // Bb1, 58 Hz: the tracker's floor.
  static const int kHighestNote = 84;  // C6: above its ceiling.
  static const int kNotes = kHighestNote - kLowestNote + 1;
  static const int kRest = kNotes;     // The rest's state.
  // The pitch is of a window whose middle is about 20 ms (2.5 hops) before
  // the newest sample; the level is of the newest hop, its middle 0.5 hop
  // before it.
  static const int kPitchLateHops = 2;

  static float Decibels(float power) { return 10.0f * log10f(power + 1e-10f); }

  void Measure(const float* samples, size_t size) {
    const int hops = static_cast<int>(size / warps::kHop);
    hops_.assign(hops, Hop());
    // The level of each hop, from two one-pole high-passes at 150 Hz and the
    // tracker's kind of low-pass at 1 kHz.
    warps::ButterworthLowPass low_pass;
    low_pass.Init(1000.0f, kSampleRate);
    const float k = 1.0f - expf(-2.0f * float(M_PI) * 150.0f / kSampleRate);
    float slow_1 = 0.0f, slow_2 = 0.0f;
    std::vector<float> levels(hops);
    for (int h = 0; h < hops; ++h) {
      float power = 0.0f;
      for (int i = 0; i < warps::kHop; ++i) {
        float x = low_pass.Process(samples[h * warps::kHop + i]);
        slow_1 += k * (x - slow_1);
        x -= slow_1;
        slow_2 += k * (x - slow_2);
        x -= slow_2;
        power += x * x;
      }
      hops_[h].level = levels[h] = Decibels(power / warps::kHop);
    }
    if (hops == 0) return;
    // The loud hops' level, for the gain into the tracker (whose threshold of
    // silence is absolute) and for what counts as silence.
    std::sort(levels.begin(), levels.end());
    loud_ = levels[(hops - 1) * 9 / 10];
    const float gain = powf(10.0f, (-18.0f - loud_) / 20.0f);

    warps::PitchTracker tracker;
    tracker.Init(kSampleRate);
    float block[warps::kHop];
    for (int h = 0; h < hops + kPitchLateHops; ++h) {
      for (int i = 0; i < warps::kHop; ++i) {
        block[i] = h < hops ? gain * samples[h * warps::kHop + i] : 0.0f;
      }
      tracker.Process(block);
      if (h < kPitchLateHops) continue;
      Hop& hop = hops_[h - kPitchLateHops];
      hop.voiced = tracker.voiced() && hop.level > loud_ - settings.quiet;
      hop.pitch = hop.voiced ? 69.0f + 12.0f * log2f(tracker.frequency() / 440.0f) : 0.0f;
    }

    // The dip: how far a hop is under the loudest hop within kDipHops before
    // it and the loudest within kDipHops after it, whichever is less loud.
    for (int h = 0; h < hops; ++h) {
      float before = hops_[h].level, after = hops_[h].level;
      for (int i = 1; i <= kDipHops; ++i) {
        if (h - i >= 0) before = std::max(before, hops_[h - i].level);
        if (h + i < hops) after = std::max(after, hops_[h + i].level);
      }
      hops_[h].dip = std::min(before, after) - hops_[h].level;
    }
  }
  static const int kDipHops = 12;  // 96 ms.

  // The circular mean of each steady hop's fraction of a semitone.
  void FindTuning() {
    float c = 0.0f, s = 0.0f;
    for (size_t h = 1; h < hops_.size(); ++h) {
      if (!hops_[h].voiced || !hops_[h - 1].voiced) continue;
      if (fabsf(hops_[h].pitch - hops_[h - 1].pitch) > 0.1f) continue;
      const float angle = 2.0f * float(M_PI) * hops_[h].pitch;
      c += cosf(angle);
      s += sinf(angle);
    }
    tuning_ = c == 0.0f && s == 0.0f ? 0.0f : atan2f(s, c) / (2.0f * float(M_PI));
  }

  std::vector<Note> Segment() {
    const int hops = static_cast<int>(hops_.size());
    std::vector<Note> notes;
    if (hops == 0) return notes;

    // came_from: the state before, or kStarted + it where a note starts.
    const uint8_t kStarted = 128;
    std::vector<uint8_t> came_from(hops * (kNotes + 1));
    float cost[kNotes + 1], next[kNotes + 1];
    std::fill(cost, cost + kNotes, 1e9f);
    cost[kRest] = 0.0f;
    for (int h = 0; h < hops; ++h) {
      const Hop& hop = hops_[h];
      // The deepest dip in the last few hops: a note starts as the level
      // comes back up.
      float dip = 0.0f;
      for (int i = std::max(0, h - 2); i <= h; ++i) dip = std::max(dip, hops_[i].dip);
      dip = std::min(dip, settings.dip_cap) - settings.dip_floor;
      const float bonus = settings.dip_weight * std::max(dip, 0.0f);
      const float start = std::max(settings.start_cost - bonus, 0.5f);
      const float change = std::max(settings.change_cost - bonus, 0.5f);
      const float repeat = std::max(settings.repeat_cost - bonus, 0.5f);

      int best = 0;  // The cheapest note so far.
      for (int n = 1; n < kNotes; ++n) if (cost[n] < cost[best]) best = n;
      uint8_t* from = &came_from[h * (kNotes + 1)];
      for (int n = 0; n < kNotes; ++n) {
        next[n] = cost[n];
        from[n] = n;
        const float started[3] = { cost[kRest] + start, cost[best] + change, cost[n] + repeat };
        const int source[3] = { kRest, best, n };
        for (int i = 0; i < 3; ++i) {
          if (i == 1 && best == n) continue;
          if (started[i] < next[n]) {
            next[n] = started[i];
            from[n] = kStarted + source[i];
          }
        }
        next[n] += hop.voiced
            ? std::min(settings.pitch_cost * fabsf(hop.pitch - tuning_ - (kLowestNote + n)), settings.pitch_cost_cap)
            : settings.unvoiced_cost;
      }
      next[kRest] = std::min(cost[kRest], cost[best]);
      from[kRest] = cost[kRest] <= cost[best] ? kRest : best;
      if (hop.voiced) next[kRest] += settings.rest_cost;
      std::copy(next, next + kNotes + 1, cost);
    }

    int state = static_cast<int>(std::min_element(cost, cost + kNotes + 1) - cost);
    int end = hops;
    for (int h = hops - 1; h >= 0; --h) {
      const uint8_t from = came_from[h * (kNotes + 1) + state];
      const int previous = from & (kStarted - 1);
      if (state == kRest) {
        if (previous != kRest) end = h;
      } else if (from & kStarted) {
        AddNote(h, end, kLowestNote + state, &notes);
        end = h;
      }
      state = previous;
    }
    std::reverse(notes.begin(), notes.end());
    FoldSlides(&notes);
    SetVelocities(&notes);
    return notes;
  }

  void AddNote(int start, int end, int note, std::vector<Note>* notes) {
    // Unvoiced hops at the ends are the consonant before and the breath after.
    while (start < end && !hops_[start].voiced) ++start;
    while (end > start && !hops_[end - 1].voiced) --end;
    if ((end - start) * kHopSeconds < settings.min_seconds) return;
    std::vector<float> pitches;
    for (int h = start; h < end; ++h) if (hops_[h].voiced) pitches.push_back(hops_[h].pitch);
    std::nth_element(pitches.begin(), pitches.begin() + pitches.size() / 2, pitches.end());
    Note result;
    result.start = start * kHopSeconds;
    result.end = end * kHopSeconds;
    result.pitch = pitches[pitches.size() / 2];
    result.note = note;
    result.velocity = 0;
    notes->push_back(result);
  }

  void FoldSlides(std::vector<Note>* notes) {
    std::vector<Note> kept;
    for (size_t i = 0; i < notes->size(); ++i) {
      Note& note = (*notes)[i];
      if (i + 1 < notes->size()) {
        Note& next = (*notes)[i + 1];
        const float seconds = note.end - note.start;
        if (seconds < settings.slide_seconds && seconds < next.end - next.start &&
            next.start - note.end < 1.5f * kHopSeconds) {
          next.start = note.start;
          continue;
        }
      }
      kept.push_back(note);
    }
    notes->swap(kept);
  }

  // 1.5 per dB, around 90 for the notes' median level.
  void SetVelocities(std::vector<Note>* notes) {
    std::vector<float> levels;
    for (const Note& note : *notes) {
      float loudest = -100.0f;
      for (int h = int(note.start / kHopSeconds + 0.5f); h < int(note.end / kHopSeconds + 0.5f); ++h) {
        loudest = std::max(loudest, hops_[h].level);
      }
      levels.push_back(loudest);
    }
    if (levels.empty()) return;
    std::vector<float> sorted = levels;
    std::sort(sorted.begin(), sorted.end());
    const float median = sorted[sorted.size() / 2];
    for (size_t i = 0; i < levels.size(); ++i) {
      const float velocity = 90.0f + 1.5f * (levels[i] - median);
      (*notes)[i].velocity = int(std::max(40.0f, std::min(127.0f, velocity)) + 0.5f);
    }
  }

  std::vector<Hop> hops_;
  float loud_;
  float tuning_;
};

}  // namespace voice_to_notes

#endif  // VOICE_TO_NOTES_H_
