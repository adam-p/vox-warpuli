"""Freeze prototype v2, as a variant tree for the web build
(tools/build_web.py --variant): copies the fork's files with freeze as a switch.

Button: a press toggles the freeze switch at once; a second press within 250 ms
undoes that and toggles follow; held for 1 s, undoes that and steps the carrier.
The page has its own Freeze control too.

The switch freezes in any zone: the zone keeps its carrier and its Timbre, and
the vocoder plays frames from a ring of the last 4 s of the modulator's analysis
that were louder than kFreezeMinRms. The Algorithm position in the zone and its
CV (Parameters::formant_shift) are the position in the Hold most recent seconds,
0 the oldest, in place of the formant shift. In the channel vocoder zone, which
has no frames, the switch holds the bands instead, and the formant shift stays.
Talking in that zone adds nothing to the ring.

Wander (a page control, default 0.25): the position moves by +-0.25 s times its
value at 0.2 Hz, fading out (about 64 ms) when the position moves by more than
0.005, back in (about 0.8 s) 2 s after it last did.

The knob's end stays, for comparing: page control Knob freeze: now (the fork's)
or scan (Timbre the position, in VOICE_MODEL_VOCODER).

This build runs the formant filter's analysis in every zone, so that the ring's
frames can be played in the formant filter zone: on the module that costs CPU.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps')


def patch(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, (name, old[:70], s.count(old))
        s = s.replace(old, new)
    out = HERE / 'warps' / name
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(s.encode('utf-8'))


patch('dsp/parameters.h', [
    ("""  bool freeze;          // Hold the modulator's voice, played at note.
""", """  bool freeze;          // Hold the modulator's voice, played at note.
  bool freeze_switch;   // Scan the held frames, in any zone.
"""),
])

patch('dsp/lpc_vocoder.h', [
    ("""    bool freeze = false;          // Hold the modulator's last voiced window.
""", """    bool freeze = false;          // Hold the modulator's last voiced window.
    bool freeze_scan = false;     // Frozen: scan frames, with the carrier.
    float freeze_position = 0.0f; // Scan: 0 the oldest of the hold, 1 the newest.
    float freeze_wander = 0.0f;   // Scan: 0 to 1.
    int freeze_hold_frames = 125; // Scan: how many of the newest frames.
"""),
    ("""    grain_playing_ = false;
    std::fill(grain_output_, grain_output_ + kGrainOutputSize, 0.0f);
""", """    grain_playing_ = false;
    scan_write_ = scan_count_ = scan_idle_hops_ = 0;
    scan_wander_phase_ = scan_wander_amount_ = 0.0f;
    scan_position_ = scan_reference_ = 0.0f;
    analysis_freeze_scan_ = false;
    analysis_freeze_position_ = analysis_freeze_wander_ = 0.0f;
    analysis_freeze_hold_frames_ = 125;
    std::fill(grain_output_, grain_output_ + kGrainOutputSize, 0.0f);
"""),
    ("""      grain_playing_ = grain_playing_ && s.freeze;
""", """      grain_playing_ = grain_playing_ && s.freeze && !s.freeze_scan;
"""),
    ("""      modulator_analyzer_.Push(hop_modulator_[slot]);
      modulator_analyzer_.AnalyzeUnscaled(frozen_window_, &analyzed_);
      if (!grain_built_) grain_built_ = BuildGrain();
""", """      modulator_analyzer_.Push(hop_modulator_[slot]);
      if (analysis_freeze_scan_) {
        ScanFrames();
      } else {
        modulator_analyzer_.AnalyzeUnscaled(frozen_window_, &analyzed_);
        if (!grain_built_) grain_built_ = BuildGrain();
      }
"""),
    ("""    if (analysis_formants_) {
      // Unshifted, for the formants' ranges; FindFormants() shifts them.
""", """    if (!analysis_freeze_) {
      // Unshifted, for the formants' ranges; FindFormants() shifts them.
"""),
    ("""      formant_analyzer_.Push(decimated);
    }
    analysis_pending_.store(false, std::memory_order_release);
""", """      formant_analyzer_.Push(decimated);
    }
    if (!analysis_freeze_ && analyzed_.rms > kFreezeMinRms) KeepScanFrame();
    analysis_pending_.store(false, std::memory_order_release);
"""),
    ("""      if (s.freeze && grain_built_ && !grain_playing_) {
""", """      if (s.freeze && !s.freeze_scan && grain_built_ && !grain_playing_) {
"""),
    ("""    analysis_freeze_ = s.freeze;
""", """    analysis_freeze_ = s.freeze;
    analysis_freeze_scan_ = s.freeze_scan;
    analysis_freeze_position_ = s.freeze_position;
    analysis_freeze_wander_ = s.freeze_wander;
    analysis_freeze_hold_frames_ = s.freeze_hold_frames;
"""),
    ("""  // The roots' starting points: a circle of radius 0.9, turned off the axis.
""", """  // Analyze() side, not frozen: the frame just analyzed joins the ring.
  void KeepScanFrame() {
    ScanFrame& f = scan_frames_[scan_write_];
    std::copy(analyzed_.k, analyzed_.k + kScanOrder + 1, f.k);
    f.gain = analyzed_.gain;
    f.rms = analyzed_.rms;
    f.noise = analyzed_.noise;
    std::copy(analyzed_.formant_hz, analyzed_.formant_hz + 2, f.formant_hz);
    std::copy(analyzed_.formant_amplitude, analyzed_.formant_amplitude + 2, f.formant_amplitude);
    scan_write_ = (scan_write_ + 1) % kScanFrames;
    scan_count_ = std::min(scan_count_ + 1, kScanFrames);
  }

  // Analyze() side, frozen: the frame at the position in the hold.
  void ScanFrames() {
    const int usable = std::min(scan_count_, analysis_freeze_hold_frames_);
    if (usable == 0) return;
    const float position = analysis_freeze_position_;
    if (fabsf(position - scan_reference_) > kScanMoved) {
      scan_reference_ = position;
      scan_idle_hops_ = 0;
    } else if (scan_idle_hops_ < kScanIdleHops) {
      ++scan_idle_hops_;
    }
    if (scan_idle_hops_ >= kScanIdleHops) {
      scan_wander_amount_ += 0.01f * (1.0f - scan_wander_amount_);
    } else {
      scan_wander_amount_ += 0.12f * (0.0f - scan_wander_amount_);
    }
    scan_wander_phase_ += 0.2f * kHop / sample_rate_;
    if (scan_wander_phase_ >= 1.0f) scan_wander_phase_ -= 1.0f;
    float place = position * (usable - 1) + scan_wander_amount_ * analysis_freeze_wander_ *
        kScanWanderFrames * sinf(2.0f * float(M_PI) * scan_wander_phase_);
    place = std::max(0.0f, std::min(place, float(usable - 1)));
    scan_position_ = usable > 1 ? place / (usable - 1) : 0.0f;
    int index = static_cast<int>(place);
    float t = place - index;
    int oldest = (scan_write_ - usable + kScanFrames) % kScanFrames;
    const ScanFrame& a = scan_frames_[(oldest + index) % kScanFrames];
    const ScanFrame& b = scan_frames_[(oldest + std::min(index + 1, usable - 1)) % kScanFrames];
    std::fill(analyzed_.k, analyzed_.k + kMaxOrder + 1, 0.0f);
    for (int i = 0; i <= kScanOrder; ++i) analyzed_.k[i] = Lerp(a.k[i], b.k[i], t);
    analyzed_.gain = Lerp(a.gain, b.gain, t);
    analyzed_.rms = Lerp(a.rms, b.rms, t);
    analyzed_.noise = Lerp(a.noise, b.noise, t);
    for (int i = 0; i < 2; ++i) {
      analyzed_.formant_hz[i] = Lerp(a.formant_hz[i], b.formant_hz[i], t);
      analyzed_.formant_amplitude[i] = Lerp(a.formant_amplitude[i], b.formant_amplitude[i], t);
    }
  }

  // The roots' starting points: a circle of radius 0.9, turned off the axis.
"""),
    ("""  float grain_countdown_;  // Samples until the next grain starts.
""", """  float grain_countdown_;  // Samples until the next grain starts.

  static const int kScanFrames = 500;  // 4 s of 8 ms hops.
  static const int kScanOrder = 40;    // The modulator's order.
  static const int kScanIdleHops = 250;  // 2 s.
  static constexpr float kScanMoved = 0.005f;
  static constexpr float kScanWanderFrames = 31.25f;  // 0.25 s.
  struct ScanFrame {
    float k[kScanOrder + 1];
    float gain, rms, noise;
    float formant_hz[2];
    float formant_amplitude[2];
  };
  ScanFrame scan_frames_[kScanFrames];
  int scan_write_;
  int scan_count_;
  int scan_idle_hops_;
  float scan_wander_phase_;
  float scan_wander_amount_;
  float scan_position_;
  float scan_reference_;
  bool analysis_freeze_scan_;
  float analysis_freeze_position_;
  float analysis_freeze_wander_;
  int analysis_freeze_hold_frames_;
"""),
])

patch('dsp/modulator.cc', [
    ("""  settings.freeze = parameters_.freeze;
""", """  const bool switch_frozen = parameters_.freeze_switch && !parameters_.freeze;
  const bool knob_scan = parameters_.freeze && web_tests[0] >= 0.5f;
  settings.freeze = parameters_.freeze || switch_frozen;
  settings.freeze_scan = switch_frozen || knob_scan;
  settings.freeze_position = knob_scan ? parameters_.variation : parameters_.formant_shift;
  settings.freeze_wander = web_tests[2];
  settings.freeze_hold_frames = 125 << static_cast<int>(web_tests[1]);
"""),
    ("""  if (model == VOICE_MODEL_VOCODER && parameters_.variation > 0.0f) {
""", """  if (model == VOICE_MODEL_VOCODER && parameters_.variation > 0.0f && !knob_scan) {
"""),
    ("""    float release_time = parameters_.variation;
""", """    float release_time = switch_frozen ? 1.0f : parameters_.variation;
"""),
])

patch('ui.h', [
    ("""  bool tap_pending_;
""", """  bool tap_pending_;
  bool tap_recent_;  // A first tap, within kDoubleTap of last_tap_ a second.
  uint32_t last_tap_;
  bool freeze_before_tap_;
"""),
])

patch('ui.cc', [
    ("""// The button, released after a press shorter than kFollowHold, steps the
// carrier; after a longer one (and before calibration starts), toggles
// whether the pitch follows the modulator's. In the clock's ticks (see
// Poll()): 1 s.
const uint32_t kFollowHold = 1600;
""", """// The button: a press toggles the freeze switch at once; a second press within
// kDoubleTap undoes that and toggles whether the pitch follows the modulator's;
// held for kCarrierHold, undoes that and steps the carrier. In the clock's ticks
// (see Poll()): 1 s and 250 ms.
const uint32_t kCarrierHold = 1600;
const uint32_t kDoubleTap = 400;
"""),
    ("""  tap_pending_ = false;

  carrier_shape_ = settings_->state().carrier_shape;
""", """  tap_pending_ = false;
  tap_recent_ = false;
  last_tap_ = 0;
  freeze_before_tap_ = false;
  modulator_->mutable_parameters()->freeze_switch = false;

  carrier_shape_ = settings_->state().carrier_shape;
"""),
    ("""  if (switches_.pressed(0) && press_time_) {
    if (cv_scaler_->ready_for_calibration()""", """  if (switches_.pressed(0) && press_time_) {
    if (tap_pending_ && (system_clock.milliseconds() - press_time_) >= kCarrierHold) {
      queue_.AddEvent(CONTROL_SWITCH, 2, 0);
      tap_pending_ = false;
    }
    if (cv_scaler_->ready_for_calibration()"""),
    ("""        uint8_t variation = static_cast<uint8_t>(255.0f * p.variation);
        if (p.freeze) {
          leds_.set_main(0, 0, 255);
        } else {
          switch (p.voice_model) {
            case VOICE_MODEL_VOCODER:
              leds_.set_main(0, 255 - variation * 3 / 4, 0);
              break;
            case VOICE_MODEL_CHANNEL_VOCODER:
              leds_.set_main(128, 255, 0);
              break;
            case VOICE_MODEL_CHOIR:
              leds_.set_main(255, 0, 255);
              break;
            case VOICE_MODEL_CHORDS:
              leds_.set_main(128, 0, 255);
              break;
            case VOICE_MODEL_FORMANT_FILTER:
              leds_.set_main(255, 255, 255);
              break;
            case VOICE_MODEL_WHISPER:
              leds_.set_main(0, 64 + variation * 3 / 4, 64 + variation * 3 / 4);
              break;
          }
        }
""", """        uint8_t variation = static_cast<uint8_t>(255.0f * p.variation);
        // The freeze switch pulses the zone's colour.
        const uint8_t shift = p.freeze_switch && (system_clock.milliseconds() & 1023) < 512 ? 2 : 0;
        auto set_main = [&](uint8_t r, uint8_t g, uint8_t b) {
          leds_.set_main(r >> shift, g >> shift, b >> shift);
        };
        if (p.freeze) {
          set_main(0, 0, 255);
        } else {
          switch (p.voice_model) {
            case VOICE_MODEL_VOCODER:
              set_main(0, 255 - variation * 3 / 4, 0);
              break;
            case VOICE_MODEL_CHANNEL_VOCODER:
              set_main(128, 255, 0);
              break;
            case VOICE_MODEL_CHOIR:
              set_main(255, 0, 255);
              break;
            case VOICE_MODEL_CHORDS:
              set_main(128, 0, 255);
              break;
            case VOICE_MODEL_FORMANT_FILTER:
              set_main(255, 255, 255);
              break;
            case VOICE_MODEL_WHISPER:
              set_main(0, 64 + variation * 3 / 4, 64 + variation * 3 / 4);
              break;
          }
        }
"""),
    ("""default:
          tap_pending_ = true;
          break;
      }
      break;
""", """default:
          {
            Parameters* p = modulator_->mutable_parameters();
            const uint32_t now = system_clock.milliseconds();
            if (tap_recent_ && now - last_tap_ < kDoubleTap) {
              p->freeze_switch = freeze_before_tap_;
              follow_ = !follow_;
              UpdateFollow();
              settings_->Save();
              tap_recent_ = false;
              tap_pending_ = false;
            } else {
              freeze_before_tap_ = p->freeze_switch;
              p->freeze_switch = !p->freeze_switch;
              last_tap_ = now;
              tap_recent_ = true;
              tap_pending_ = true;
            }
          }
          break;
      }
      break;

    case 2:
      modulator_->mutable_parameters()->freeze_switch = freeze_before_tap_;
      tap_recent_ = false;
      carrier_shape_ = (carrier_shape_ + 1) & 3;
      UpdateCarrierShape();
      settings_->Save();
      break;
"""),
    ("""  // e.data: how long the button was held, plus 1.
  if (!tap_pending_) {
    return;
  }
  tap_pending_ = false;
  if (static_cast<uint32_t>(e.data) < kFollowHold) {
    carrier_shape_ = (carrier_shape_ + 1) & 3;
    UpdateCarrierShape();
  } else {
    follow_ = !follow_;
    UpdateFollow();
  }
  settings_->Save();
""", """  tap_pending_ = false;
"""),
])

(HERE / 'web_variant.h').write_text("""// The freeze prototype's test controls, diagnostics and Freeze control (see patch.py).
#define VARIANT_TESTS "Knob freeze:now,scan;Hold:1 s,2 s,4 s;Wander=0.25"
#define VARIANT_DIAGNOSTICS(X) \\
  X(freeze_switch, p.freeze_switch) \\
  X(scan_position, v.scan_position_) \\
  X(scan_frames, v.scan_count_) \\
  X(scan_wander_amount, v.scan_wander_amount_)

extern warps::Modulator modulator;

extern "C" EMSCRIPTEN_KEEPALIVE void warps_set_freeze(int on) {
  modulator.mutable_parameters()->freeze_switch = on != 0;
}
""", encoding='utf-8', newline='\n')
print('patched')
