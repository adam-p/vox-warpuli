"""Follow snapping prototype, a variant tree for the web build on the fork (lpc-vocoder).

With follow on, the tracked pitch is snapped to a semitone before it becomes the carrier's note
(so both outputs hear it):
- your tuning: semitones shifted by the singer's own tuning, learned from steady voiced hops
  (the circular mean of each hop's fraction of a semitone, followed over about 8 s, starting
  from A440 at power-up);
- A440: standard semitones;
- off: as the fork.
A note changes once the pitch has been past the halfway point to another semitone by the hold
margin for 3 hops (24 ms) in a row; a voiced run's first hop takes its nearest semitone at once.

The aux output's gate (on): the aux output fades out (10 ms) once the tracker has heard 2 hops
in a row unvoiced, and back in (5 ms) when it is voiced again.

Test controls: 0 snap (your tuning, A440, off), 1 aux gate (on, off), 2 hold margin (0 to 0.5
semitone; default 0.2, so 0.1 semitone).
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)


def patched(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, old
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


patched('modulator.h', [
    ('''  void RingModulate(float note, float* out, size_t size);
''', '''  void RingModulate(float note, float* out, size_t size);
  // The prototype's snapping (Analyze() side) and the aux output's gate.
  float SnapNote(float note);
  float tuning_cos_, tuning_sin_;  // Followed over steady voiced hops.
  float tuning_;                   // Semitones from A440, -0.5 to 0.5.
  float snap_last_note_;
  float snapped_;                  // The semitone played, on the snapping grid.
  int snap_away_hops_;
  bool snap_voiced_;
  int unvoiced_hops_;
  std::atomic<bool> aux_open_;
  float aux_gain_;
'''),
])

patched('modulator.cc', [
    ('''  tracked_note_.store(48.0f, memory_order_relaxed);
}
''', '''  tracked_note_.store(48.0f, memory_order_relaxed);
  tuning_cos_ = 1.0f;
  tuning_sin_ = 0.0f;
  tuning_ = 0.0f;
  snap_last_note_ = 0.0f;
  snapped_ = 48.0f;
  snap_away_hops_ = 0;
  snap_voiced_ = false;
  unvoiced_hops_ = 0;
  aux_open_.store(false, memory_order_relaxed);
  aux_gain_ = 0.0f;
}

float Modulator::SnapNote(float note) {
  const int mode = int(web_tests[0] + 0.5f);  // 0 your tuning, 1 A440, 2 off.
  const float margin = 0.5f * web_tests[2];
  // The singer's tuning: steady hops only (within 0.15 semitone of the last),
  // each hop's place within its semitone as an angle, averaged over about 8 s.
  if (snap_voiced_ && fabsf(note - snap_last_note_) < 0.15f) {
    const float angle = 2.0f * float(M_PI) * (note - roundf(note));
    const float k = 1.0f / (8.0f * sample_rate_ / kHop);
    tuning_cos_ += k * (cosf(angle) - tuning_cos_);
    tuning_sin_ += k * (sinf(angle) - tuning_sin_);
    tuning_ = atan2f(tuning_sin_, tuning_cos_) / (2.0f * float(M_PI));
  }
  snap_last_note_ = note;
  if (mode == 2) {
    snap_voiced_ = true;
    return note;
  }
  const float offset = mode == 0 ? tuning_ : 0.0f;
  const float p = note - offset;
  if (!snap_voiced_) {
    snapped_ = roundf(p);
    snap_away_hops_ = 0;
  } else if (fabsf(p - snapped_) > 0.5f + margin) {
    if (++snap_away_hops_ >= 3) {
      snapped_ = roundf(p);
      snap_away_hops_ = 0;
    }
  } else {
    snap_away_hops_ = 0;
  }
  snap_voiced_ = true;
  return snapped_ + offset;
}
'''),
    ('''  if (pitch_tracker_.voiced()) {
    float note = 69.0f + 12.0f * log2f(pitch_tracker_.frequency() / 440.0f);
    tracked_note_.store(note, memory_order_relaxed);
  }''', '''  if (pitch_tracker_.voiced()) {
    float note = 69.0f + 12.0f * log2f(pitch_tracker_.frequency() / 440.0f);
    tracked_note_.store(SnapNote(note), memory_order_relaxed);
    unvoiced_hops_ = 0;
    aux_open_.store(true, memory_order_relaxed);
  } else {
    snap_voiced_ = false;
    if (++unvoiced_hops_ >= 2) aux_open_.store(false, memory_order_relaxed);
  }'''),
    ('''    output->r = Clip16(static_cast<int32_t>(*aux_output * 16384.0f));''', '''    const bool open = web_tests[1] >= 0.5f || aux_open_.load(memory_order_relaxed);
    aux_gain_ += (open ? 1.0f / (0.005f * sample_rate_) : -1.0f / (0.010f * sample_rate_));
    aux_gain_ = std::max(0.0f, std::min(1.0f, aux_gain_));
    output->r = Clip16(static_cast<int32_t>(*aux_output * aux_gain_ * 16384.0f));'''),
])

(HERE / 'web_variant.h').write_text(
    '// The follow snapping prototype\'s test controls (see patch.py).\n'
    '#define VARIANT_TESTS "snap:your tuning,A440,off;aux gate:on,off;hold margin=0.2"\n'
    '#define VARIANT_DIAGNOSTICS(X) \\\n'
    '  X(snap_tuning_cents, 100.0f * modulator.tuning_) \\\n'
    '  X(snap_note, modulator.snapped_) \\\n'
    '  X(aux_gain, modulator.aux_gain_)\n',
    newline='\n')
print('patched')
