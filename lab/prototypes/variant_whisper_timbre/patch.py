"""Whisper Timbre prototype, a variant tree for the web build on the fork. Timbre: within 0.04
of noon the plain whisper (no comb); clockwise the comb filter's whole range (as the whole knob
before); counterclockwise, three effects, each to its slider's amount at the knob's end, with the
turn to a power (CCW curve, as the channel vocoder's):
- crowd: up to four more whisperers, each the voice's frames from 170 to 590 ms ago (times the
  crowd spread: 0.5 to 2) on noise of its own, joining one after another;
- fry: the noise in bursts at the pitch, sparser and lower towards 1 (to three octaves under the
  pitch, some bursts skipped): whisper, then vocal fry, then crackle;
- smear: the voice's frames followed slowly, 20 ms to 2 s: words drift and blur.

Test controls: 0 crowd, 1 crowd spread, 2 fry, 3 smear, 4 CCW curve. Copies lpc_vocoder.h (with
the crowd and the smear) and formant_filter.h beside it (lpc_vocoder.h includes it from its own
directory).
"""
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack/warps/dsp')
OUT = HERE / 'warps' / 'dsp'
OUT.mkdir(parents=True, exist_ok=True)
shutil.copyfile(FORK / 'formant_filter.h', OUT / 'formant_filter.h')


def patched(name, pairs):
    s = (FORK / name).read_bytes().decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        assert s.count(old) == 1, old
        s = s.replace(old, new)
    (OUT / name).write_bytes(s.encode('utf-8'))


patched('lpc_vocoder.h', [
    ('                                    // overtones and plucks take.\n  };\n', '''                                    // overtones and plucks take.
    // The prototype's whisper effects: the crowd's amount (0 to 1) and the
    // scale of its delays; the smear (0 to 1).
    float crowd = 0.0f;
    float crowd_spread = 1.0f;
    float smear = 0.0f;
  };
'''),
    ('    noise_state_ = 12345;\n', '''    noise_state_ = 12345;
    crowd_write_ = crowd_count_ = 0;
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& voice = crowd_[v];
      std::fill(voice.k, voice.k + kCrowdOrder + 1, 0.0f);
      std::fill(voice.state, voice.state + kCrowdOrder + 1, 0.0f);
      std::fill(voice.whiten_state, voice.whiten_state + kCrowdWhitenOrder + 1, 0.0f);
      voice.previous_gain = voice.gain = voice.de_emphasis = voice.pre_emphasis = 0.0f;
      voice.noise = 54321u * (v + 1);
      voice.active = false;
    }
    std::fill(smeared_k_, smeared_k_ + kMaxOrder + 1, 0.0f);
    smeared_power_ = 0.0f;
'''),
    ('    const float tone_coefficient = 1.0f - expf(-2.0f * float(M_PI) * s.tone_hz / sample_rate_);\n', '''    const float tone_coefficient = 1.0f - expf(-2.0f * float(M_PI) * s.tone_hz / sample_rate_);
    // The smear: the frames followed with a time constant of 20 ms to 2 s.
    const float smear_samples = 0.02f * powf(100.0f, s.smear) * sample_rate_;
    const float smear_sample = 1.0f - expf(-1.0f / smear_samples);
    const float smear_sub_block = 1.0f - expf(-float(kCoefficientSubBlock) / smear_samples);
    // The flattened envelope's loss of level, made up (as measured: 3.1 dB
    // at 0.25, 4.8 at 0.5, 6.7 at 1).
    const float smear_makeup = powf(2.0f, 6.7f * powf(s.smear, 0.6f) / 6.0206f);
'''),
    ('        if (s.formant_filter) TuneFormants(t_k, s);\n', '''        if (s.formant_filter) TuneFormants(t_k, s);
        if (s.smear > 0.0f) {
          for (int i = 1; i <= modulator_order_; ++i) {
            smeared_k_[i] += smear_sub_block * (modulator_k_[i] - smeared_k_[i]);
          }
        } else {
          std::copy(modulator_k_, modulator_k_ + modulator_order_ + 1, smeared_k_);
        }
        if (s.crowd > 0.0f) CrowdCoefficients(t_k, s.crowd_spread);
'''),
    ('      float modulator_gain = Lerp(previous_.gain, current_.gain, t);\n', '''      float modulator_gain = Lerp(previous_.gain, current_.gain, t);
      // In power, so that pauses do not take away from the average level.
      smeared_power_ += smear_sample * (modulator_gain * modulator_gain - smeared_power_);
      if (s.smear > 0.0f) modulator_gain = sqrtf(smeared_power_) * smear_makeup;
'''),
    ('      float y = Synthesize(e * modulator_gain, modulator_k_);\n',
     '      float y = Synthesize(e * modulator_gain, s.smear > 0.0f ? smeared_k_ : modulator_k_);\n'),
    ('      float voice = de_emphasis_state_;\n',
     '''      float voice = de_emphasis_state_;
      if (s.crowd > 0.0f) {
        voice = CrowdVoices(voice, t, carrier_rms, whitening_gain * kExcitationGain * s.excitation_trim,
                            s.whiten_carrier, s.crowd);
      }
'''),
    ('    analysis_formant_shift_ = s.formant_shift;\n', '    PushCrowdFrame();\n    analysis_formant_shift_ = s.formant_shift;\n'),
    ('  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }\n', '''  static float Lerp(float a, float b, float t) { return a + (b - a) * t; }

  // The prototype's crowd: a ring of the frames played, and voices that play
  // them again later, each on noise of its own.
  static const int kCrowdVoices = 4;
  static const int kCrowdOrder = 40;
  static const int kCrowdFrames = 160;  // 1.28 s of hops.
  static const int kCrowdWhitenOrder = 8;  // At least the carrier's order.
  struct CrowdFrame {
    float k[kCrowdOrder + 1];
    float gain;
  };
  struct CrowdVoice {
    float k[kCrowdOrder + 1];
    float state[kCrowdOrder + 1];
    float whiten_state[kCrowdWhitenOrder + 1];
    float previous_gain, gain;
    float pre_emphasis, de_emphasis;
    uint32_t noise;
    bool active;
  };

  void PushCrowdFrame() {
    CrowdFrame& frame = crowd_frames_[crowd_write_];
    const int order = std::min(modulator_order_, int(kCrowdOrder));
    for (int i = 1; i <= order; ++i) frame.k[i] = current_.k[i];
    frame.gain = current_.gain;
    crowd_write_ = (crowd_write_ + 1) % kCrowdFrames;
    crowd_count_ = std::min(crowd_count_ + 1, int(kCrowdFrames));
  }

  void CrowdCoefficients(float t_k, float spread) {
    static const int kDelays[kCrowdVoices] = { 21, 36, 53, 74 };  // Hops: 170 to 590 ms.
    const int order = std::min(modulator_order_, int(kCrowdOrder));
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& voice = crowd_[v];
      const int delay = std::min(int(kDelays[v] * spread + 0.5f), kCrowdFrames - 3);
      voice.active = crowd_count_ >= delay + 2;
      if (!voice.active) continue;
      const CrowdFrame& a = crowd_frames_[(crowd_write_ - 2 - delay + 2 * kCrowdFrames) % kCrowdFrames];
      const CrowdFrame& b = crowd_frames_[(crowd_write_ - 1 - delay + 2 * kCrowdFrames) % kCrowdFrames];
      for (int i = 1; i <= order; ++i) voice.k[i] = Lerp(a.k[i], b.k[i], t_k);
      voice.previous_gain = a.gain;
      voice.gain = b.gain;
    }
  }

  // The voice and the crowd's, joining one after another over the amount, at
  // the voice's power (each on noise of its own: uncorrelated). Each voice's
  // noise at the carrier's level goes the carrier's way (pre-emphasis,
  // whitening, its gain), so that its excitation has the voice's tilt.
  float CrowdVoices(float voice, float t, float carrier_rms, float excitation_gain, bool whiten,
                    float amount) {
    const int order = std::min(modulator_order_, int(kCrowdOrder));
    const int whiten_order = std::min(carrier_order_, int(kCrowdWhitenOrder));
    float sum = voice;
    float power = 1.0f;
    for (int v = 0; v < kCrowdVoices; ++v) {
      CrowdVoice& c = crowd_[v];
      const float g = std::max(0.0f, std::min(1.0f, amount * kCrowdVoices - v));
      if (g <= 0.0f || !c.active) continue;
      c.noise = c.noise * 1664525u + 1013904223u;
      const float noise = (float(c.noise >> 8) / 16777216.0f - 0.5f) * 3.4641f;
      const float x = noise * carrier_rms;
      const float pre_emphasized = x - 0.95f * c.pre_emphasis;
      c.pre_emphasis = x;
      const float excitation = excitation_gain *
          (whiten ? AnalysisLattice(pre_emphasized, carrier_k_, whiten_order, c.whiten_state) : x);
      const float y = SynthesisLattice(excitation * Lerp(c.previous_gain, c.gain, t), c.k, order, c.state);
      c.de_emphasis = y + 0.95f * c.de_emphasis;
      sum += g * c.de_emphasis;
      power += g * g;
    }
    return sum / sqrtf(power);
  }

  CrowdFrame crowd_frames_[kCrowdFrames];
  int crowd_write_;
  int crowd_count_;
  CrowdVoice crowd_[kCrowdVoices];
  float smeared_k_[kMaxOrder + 1];
  float smeared_power_;
'''),
])

patched('modulator.cc', [
    ('const float kWhisperTone = 0.5f;\n', '''const float kWhisperTone = 0.5f;

// The prototype's whisper Timbre: each side's turn past 0.04 of noon, 0 to
// 1, and the counterclockwise effects' curve.
static void WhisperTurn(float variation, float* ccw, float* cw) {
  *ccw = std::max(0.0f, (0.46f - variation) / 0.46f);
  *cw = std::max(0.0f, (variation - 0.54f) / 0.46f);
}

static float WhisperCurve(float ccw) {
  return ccw > 0.0f ? powf(ccw, 0.5f * powf(4.0f, web_tests[4])) : 0.0f;
}

static float whisper_fry_phase = 0.0f;
static float whisper_fry_envelope = 0.0f;
'''),
    ('''  if (model == VOICE_MODEL_FORMANT_FILTER) {
    settings.formant_period = 1.0f / oscillator_.midi_to_increment(note);
  }
''', '''  if (model == VOICE_MODEL_FORMANT_FILTER) {
    settings.formant_period = 1.0f / oscillator_.midi_to_increment(note);
  }
  if (model == VOICE_MODEL_WHISPER) {
    float ccw, cw;
    WhisperTurn(parameters_.variation, &ccw, &cw);
    const float curve = WhisperCurve(ccw);
    settings.crowd = curve * web_tests[0];
    settings.crowd_spread = 0.5f * powf(4.0f, web_tests[1]);
    settings.smear = curve * web_tests[3];
  }
'''),
    ('  float feedback = kMaxCombFeedback * parameters_.variation;\n', '''  float ccw, cw;
  WhisperTurn(parameters_.variation, &ccw, &cw);
  float feedback = kMaxCombFeedback * cw;
  // The fry: bursts at the pitch, down to three octaves under it, shorter,
  // and some skipped; the bursts' level made up for their duty.
  const float fry = WhisperCurve(ccw) * web_tests[2];
  const float fry_increment = oscillator_.midi_to_increment(note) * powf(2.0f, -3.0f * fry);
  const float fry_period = 1.0f / fry_increment;
  const float fry_burst = fry_period * (1.0f - 0.85f * fry);
  const float fry_decay = expf(-1.0f / fry_burst);
  const float fry_skip = 0.7f * fry * fry;
  const float fry_duty = fry_burst / (2.0f * fry_period) *
      (1.0f - expf(-2.0f * fry_period / fry_burst)) * (1.0f - fry_skip);
  // And 6.8 dB more at full, as measured (K-weighted, fortuneteller).
  const float fry_gain = powf(2.0f, fry * 6.8f / 6.0206f) / sqrtf(std::max(fry_duty, 0.03f));
'''),
    ('    float noise = (static_cast<float>(noise_state_ >> 8) / 16777216.0f - 0.5f) * 2.0f;\n', '''    float noise = (static_cast<float>(noise_state_ >> 8) / 16777216.0f - 0.5f) * 2.0f;
    if (fry > 0.0f) {
      whisper_fry_phase += fry_increment;
      if (whisper_fry_phase >= 1.0f) {
        whisper_fry_phase -= 1.0f;
        if (stmlib::Random::GetFloat() >= fry_skip) whisper_fry_envelope = 1.0f;
      }
      noise *= (1.0f - fry) + fry * whisper_fry_envelope * fry_gain;
      whisper_fry_envelope *= fry_decay;
    }
'''),
])

(HERE / 'web_variant.h').write_text("""// The whisper Timbre prototype's test controls (see patch.py).
#define VARIANT_TESTS "crowd=0.6;crowd spread=0.5;fry=0.6;smear=0.5;CCW curve=0.25"
""", encoding='utf-8', newline='\n')
print('patched')
