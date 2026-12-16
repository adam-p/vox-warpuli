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
//
// With the tempo known, ProcessOnGrid() lets notes start only on its steps.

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
  // On a grid only:
  float syllable_weight = 2.0f;  // Off a start's cost, per dB a step's
  float syllable_floor = 5.5f;   // syllable measure is over this.
  float syllable_cap = 7.0f;     // The most it takes off, or adds.
  float grid_start_cost = 5.0f;  // A note after a rest.
  float grid_change_cost = 3.5f; // A note straight after another pitch.
  float slide_rate = 25.0f;      // Semitones per second: a hop whose pitch
                                 // moves this fast counts half for its note.
  float early = 0.065f;           // Seconds a syllable's consonant comes before
                                 // its step, the vowel being on it...
  float reach = 0.06f;           // ...and how far either side to look for it.
  float key_cost = 8.0f;         // A note outside the key.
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
  float bands[2][7];  // dB, each of kBandEdges, around each half of the hop,
                      // over 16 ms: longer than a low voice's period.
  float dip;    // dB the level is under the louder hops on both sides.
  float syllable;  // dB: the bands' dips, and how much the spectrum's shape
                   // changes here, each averaged over the bands.
  float weight; // Of the pitch: less while it slides.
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

  // For a recording made to a click: notes start only on the grid's steps.
  // The tuning and the (major) key are those that make the notes cheapest;
  // key_cost 0 for no key. Returns the search's cost per hop in cost, to
  // compare grids by.
  std::vector<GridNote> ProcessOnGrid(const float* samples, size_t size, float step_seconds, float* cost = nullptr) {
    const std::vector<Note> free = Process(samples, size);
    ToGrid(free, step_seconds, &late_);
    step_ = step_seconds;
    float best = 1e9f;
    int best_tuning = 0;
    const int keys = settings.key_cost > 0.0f ? 12 : 1;
    for (int t = -5; t < 5; ++t) {
      tuning_ = 0.1f * t;
      for (int key = 0; key < keys; ++key) {
        key_ = key;
        const float c = Search(nullptr);
        if (c < best) {
          best = c;
          best_tuning = t;
          best_key_ = key;
        }
      }
    }
    tuning_ = 0.1f * best_tuning;
    key_ = best_key_;
    std::vector<Note> notes;
    Search(&notes);
    SetVelocities(&notes);
    if (cost) *cost = best / hops_.size();
    std::vector<GridNote> result;
    for (const Note& note : notes) {
      GridNote g;
      g.start = int(floorf((note.start - late_) / step_ + 0.5f));
      g.length = std::max(1, int(floorf((note.end - late_) / step_ + 0.5f)) - g.start);
      g.note = note.note;
      g.velocity = note.velocity;
      if (g.start < 0) continue;
      if (!result.empty()) result.back().length = std::min(result.back().length, g.start - result.back().start);
      result.push_back(g);
    }
    step_ = 0.0f;
    return result;
  }

  // The tonic of the key last found, 0 (C) to 11.
  int key() const { return key_; }
  float late() const { return late_; }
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

  static const int kBands = 7;
  static constexpr float kBandEdges[kBands + 1] = { 150.0f, 400.0f, 800.0f, 1300.0f, 2000.0f, 3000.0f, 4200.0f, 6000.0f };
  // Two band-passes in a row.
  class BandPass {
   public:
    void Init(float low, float high) {
      const float centre = sqrtf(low * high);
      const float w = 2.0f * float(M_PI) * centre / kSampleRate;
      const float alpha = sinf(w) * (high - low) / (2.0f * centre);
      b0_ = alpha / (1.0f + alpha);
      a1_ = -2.0f * cosf(w) / (1.0f + alpha);
      a2_ = (1.0f - alpha) / (1.0f + alpha);
    }
    float Process(float x) {
      for (float* z : { z_[0], z_[1] }) {
        const float y = b0_ * x + z[0];
        z[0] = z[1] - a1_ * y;
        z[1] = -b0_ * x - a2_ * y;
        x = y;
      }
      return x;
    }

   private:
    float b0_, a1_, a2_;
    float z_[2][2] = { };
  };

  void Measure(const float* samples, size_t size) {
    const int hops = static_cast<int>(size / warps::kHop);
    hops_.assign(hops, Hop());
    // The level of each hop, from two one-pole high-passes at 150 Hz and the
    // tracker's kind of low-pass at 1 kHz.
    warps::ButterworthLowPass low_pass;
    low_pass.Init(1000.0f, kSampleRate);
    const float k = 1.0f - expf(-2.0f * float(M_PI) * 150.0f / kSampleRate);
    float slow_1 = 0.0f, slow_2 = 0.0f;
    BandPass bands[kBands];
    for (int b = 0; b < kBands; ++b) bands[b].Init(kBandEdges[b], kBandEdges[b + 1]);
    std::vector<float> levels(hops);
    std::vector<float> half_powers(2 * hops * kBands);
    for (int h = 0; h < hops; ++h) {
      float power = 0.0f;
      float band_power[2][kBands] = { };
      for (int i = 0; i < warps::kHop; ++i) {
        float x = low_pass.Process(samples[h * warps::kHop + i]);
        slow_1 += k * (x - slow_1);
        x -= slow_1;
        slow_2 += k * (x - slow_2);
        x -= slow_2;
        power += x * x;
        for (int b = 0; b < kBands; ++b) {
          const float y = bands[b].Process(samples[h * warps::kHop + i]);
          band_power[i >= warps::kHop / 2][b] += y * y;
        }
      }
      for (int half = 0; half < 2; ++half) {
        for (int b = 0; b < kBands; ++b) half_powers[(2 * h + half) * kBands + b] = band_power[half][b] / (warps::kHop / 2);
      }
      hops_[h].level = levels[h] = Decibels(power / warps::kHop);
    }
    if (hops == 0) return;
    for (int half = 0; half < 2 * hops; ++half) {
      for (int b = 0; b < kBands; ++b) {
        const float weights[4] = { 1.0f / 6.0f, 1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 6.0f };
        float power = 0.0f;
        for (int i = 0; i < 4; ++i) {
          power += weights[i] * half_powers[std::max(0, std::min(2 * hops - 1, half + i - 1)) * kBands + b];
        }
        hops_[half >> 1].bands[half & 1][b] = Decibels(power);
      }
    }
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

    for (int h = 0; h < hops; ++h) {
      hops_[h].dip = Dip([this](int i) { return hops_[i].level; }, h, hops, kDipHops);
      hops_[h].syllable = 0.0f;
      for (int half = 2 * h; half < 2 * h + 2; ++half) {
        float syllable = Change(half);
        for (int b = 0; b < kBands; ++b) {
          syllable += Dip([this, b](int i) { return Band(i, b); }, half, 2 * hops, 2 * kDipHops) / kBands;
        }
        hops_[h].syllable = std::max(hops_[h].syllable, syllable);
      }
      // The pitch's rate over two hops each way, or as many as are voiced.
      int from = h, to = h;
      while (from > 0 && h - from < 2 && hops_[from - 1].voiced) --from;
      while (to + 1 < hops && to - h < 2 && hops_[to + 1].voiced) ++to;
      const float rate = !hops_[h].voiced || from == to ? 0.0f
          : (hops_[to].pitch - hops_[from].pitch) / ((to - from) * kHopSeconds * settings.slide_rate);
      hops_[h].weight = 1.0f / (1.0f + rate * rate);
    }
  }

  // A band's level in a half hop.
  float Band(int half, int b) const { return hops_[half >> 1].bands[half & 1][b]; }

  // How far a level is under the loudest of those up to reach before it and
  // the loudest of those up to reach after it, whichever is less loud.
  template <typename Level>
  static float Dip(Level level, int h, int size, int reach) {
    float before = level(h), after = before;
    for (int i = 1; i <= reach; ++i) {
      if (h - i >= 0) before = std::max(before, level(h - i));
      if (h + i < size) after = std::max(after, level(h + i));
    }
    return std::min(before, after) - level(h);
  }

  // How much the bands' levels, next to each other, differ between the half
  // hops around 24 ms before and after.
  float Change(int half) const {
    if (half < 8 || half + 8 >= 2 * int(hops_.size())) return 0.0f;
    float change[kBands], mean = 0.0f;
    for (int b = 0; b < kBands; ++b) {
      change[b] = 0.0f;
      for (int i = 4; i <= 8; ++i) change[b] += (Band(half + i, b) - Band(half - i, b)) / 5.0f;
      mean += change[b] / kBands;
    }
    float sum = 0.0f;
    for (int b = 0; b < kBands; ++b) sum += fabsf(change[b] - mean) / kBands;
    return sum;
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
    std::vector<Note> notes;
    Search(&notes);
    FoldSlides(&notes);
    SetVelocities(&notes);
    return notes;
  }

  bool InKey(int note) const { return (0xab5 >> ((note - key_ + 120) % 12)) & 1; }  // Major: bits 0 2 4 5 7 9 11.

  // Whether a step of the grid begins at this hop.
  bool OnStep(int h) const {
    return floorf((h * kHopSeconds - late_) / step_) != floorf(((h - 1) * kHopSeconds - late_) / step_);
  }

  // The cheapest sequence of notes and rests; returns its cost.
  float Search(std::vector<Note>* notes) {
    const int hops = static_cast<int>(hops_.size());
    if (hops == 0) return 0.0f;
    const bool on_grid = step_ > 0.0f;
    const int reach = int(settings.reach / kHopSeconds + 0.5f);
    const int early = int(settings.early / kHopSeconds + 0.5f);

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
      const bool may_start = !on_grid || h == 0 || OnStep(h);
      if (!on_grid) {
        for (int i = std::max(0, h - 2); i <= h; ++i) dip = std::max(dip, hops_[i].dip);
      } else if (may_start) {
        for (int i = std::max(0, h - early - reach); i <= std::min(hops - 1, h - early + reach); ++i) dip = std::max(dip, hops_[i].syllable);
      }
      float start, change, repeat;
      if (on_grid) {
        // Here a start can cost less than nothing: each step is asked once
        // whether a syllable starts there, and the same pitch going on would
        // otherwise always be cheaper.
        const float syllable = std::max(-settings.syllable_cap, std::min(settings.syllable_cap,
            settings.syllable_weight * (dip - settings.syllable_floor)));
        start = settings.grid_start_cost;
        change = settings.grid_change_cost - syllable;
        repeat = -syllable;
      } else {
        dip = std::min(dip, settings.dip_cap) - settings.dip_floor;
        const float bonus = settings.dip_weight * std::max(dip, 0.0f);
        start = std::max(settings.start_cost - bonus, 0.5f);
        change = std::max(settings.change_cost - bonus, 0.5f);
        repeat = std::max(settings.repeat_cost - bonus, 0.5f);
      }

      int best = 0;  // The cheapest note so far.
      for (int n = 1; n < kNotes; ++n) if (cost[n] < cost[best]) best = n;
      uint8_t* from = &came_from[h * (kNotes + 1)];
      for (int n = 0; n < kNotes; ++n) {
        next[n] = cost[n];
        from[n] = n;
        const float started[3] = { cost[kRest] + start, cost[best] + change, cost[n] + repeat };
        const int source[3] = { kRest, best, n };
        const float outside = on_grid && settings.key_cost > 0.0f && !InKey(kLowestNote + n) ? settings.key_cost : 0.0f;
        for (int i = 0; i < 3 && may_start; ++i) {
          if (i == 1 && best == n) continue;
          if (started[i] + outside < next[n]) {
            next[n] = started[i] + outside;
            from[n] = kStarted + source[i];
          }
        }
        next[n] += hop.voiced
            ? (on_grid ? hop.weight : 1.0f) * std::min(settings.pitch_cost * fabsf(hop.pitch - tuning_ - (kLowestNote + n)), settings.pitch_cost_cap)
            : settings.unvoiced_cost;
      }
      next[kRest] = std::min(cost[kRest], cost[best]);
      from[kRest] = cost[kRest] <= cost[best] ? kRest : best;
      if (hop.voiced) next[kRest] += settings.rest_cost;
      std::copy(next, next + kNotes + 1, cost);
    }

    int state = static_cast<int>(std::min_element(cost, cost + kNotes + 1) - cost);
    const float total = cost[state];
    if (!notes) return total;
    int end = hops;
    for (int h = hops - 1; h >= 0; --h) {
      const uint8_t from = came_from[h * (kNotes + 1) + state];
      const int previous = from & (kStarted - 1);
      if (state == kRest) {
        if (previous != kRest) end = h;
      } else if (from & kStarted) {
        AddNote(h, end, kLowestNote + state, notes);
        end = h;
      }
      state = previous;
    }
    std::reverse(notes->begin(), notes->end());
    return total;
  }

  void AddNote(int start, int end, int note, std::vector<Note>* notes) {
    // Unvoiced hops at the ends are the consonant before and the breath after.
    if (step_ <= 0.0f) while (start < end && !hops_[start].voiced) ++start;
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
  float step_ = 0.0f;  // Of the grid, in seconds; 0 for none.
  float late_ = 0.0f;
  int key_ = 0;
  int best_key_ = 0;
};

}  // namespace voice_to_notes

#endif  // VOICE_TO_NOTES_H_
