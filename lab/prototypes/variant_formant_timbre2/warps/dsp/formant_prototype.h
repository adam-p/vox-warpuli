// The formant filter Timbre prototype (see ../../patch.py): included inside
// LpcVocoder's class body. Settings::formant_layout picks the layout:
//
// 1 to 4: noon (0.475 to 0.525) the talking filter; clockwise
//   (Settings::formant_cw, 0 to 1) the overtones, F1 then F2, then FSK;
//   counterclockwise (Settings::formant_ccw, 0 to 1):
//   1 stepped: F1 and F2 (not their gains) sampled and held, 8 to 200 ms; over
//     the second half, frequencies on a grid of 12 to 3 steps an octave.
//   2 smear: F1 and F2 slowed, 20 ms to 4 s (their gains not).
//   3 drive: F1's Q 3 to 24 and up to 24 dB of drive into a saturating
//     state-variable filter; F2's Q 4 to 8, 12 dB.
//   4 plucks: at each syllable onset, two decaying sines at the harmonics
//     nearest F1 and F2, decay 60 to 720 ms, louder with the knob.
// 5 sinewave speech, the whole knob (formant_cw): to 0.33 the resonators
//   crossfade to sines at F1 and F2; to 0.67 the sines are pulled onto the
//   major pentatonic scale of the note; to 1 each new scale note restarts
//   an envelope, decay 400 to 80 ms.
//
// Clockwise overtones: F1 snaps to a harmonic (second or higher) over the
// first third, F2 over the second, each narrowing to the Q of the module's
// 12:30 sound and raised (F1 3 dB, F2 9 dB); over the last third both jump
// between their harmonic and the next one up on random bits, 6 to 60 baud.

 public:
  float proto_f_hz_[2];   // F1 and F2 as played, for the page.
  float proto_note_hz_;

 private:
  static float ProtoSmooth(float x) {
    x = std::max(0.0f, std::min(1.0f, x));
    return x * x * (3.0f - 2.0f * x);
  }
  static float ProtoClamp(float x) { return std::max(0.0f, std::min(1.0f, x)); }

  float proto_harmonic_[2];
  uint32_t proto_bits_state_;
  float proto_baud_phase_;
  int proto_bit_[2];
  float proto_held_hz_[2];
  float proto_hold_countdown_;
  float proto_smeared_log_hz_[2];
  float proto_drive_s1_[2], proto_drive_s2_[2], proto_drive_power_[2];
  float proto_drive_g_[2], proto_drive_k_[2], proto_drive_gain_[2], proto_drive_peak_;
  float proto_valley_rms_;
  int proto_refractory_;
  float proto_pluck_phase_[2], proto_pluck_hz_[2], proto_pluck_amplitude_[2];
  float proto_pluck_decay_, proto_pluck_mix_, proto_voice_peak_;
  float proto_sine_phase_[2], proto_sine_hz_[2], proto_sine_gain_[2];
  float proto_sine_degree_[2], proto_sine_envelope_[2];
  float proto_sine_mix_, proto_sine_envelope_amount_, proto_sine_decay_;
  float proto_excitation_power_, proto_enveloped_state_;

  void PrototypeInit() {
    for (int i = 0; i < 2; ++i) {
      proto_f_hz_[i] = proto_held_hz_[i] = formant_hz_[i];
      proto_harmonic_[i] = 0.0f;
      proto_bit_[i] = 0;
      proto_smeared_log_hz_[i] = logf(formant_hz_[i]);
      proto_drive_s1_[i] = proto_drive_s2_[i] = proto_drive_power_[i] = 0.0f;
      proto_drive_g_[i] = 0.1f;
      proto_drive_k_[i] = 0.3f;
      proto_drive_gain_[i] = 1.0f;
      proto_pluck_phase_[i] = proto_pluck_hz_[i] = proto_pluck_amplitude_[i] = 0.0f;
      proto_sine_phase_[i] = proto_sine_hz_[i] = proto_sine_gain_[i] = 0.0f;
      proto_sine_degree_[i] = -100.0f;
      proto_sine_envelope_[i] = 0.0f;
    }
    proto_note_hz_ = 200.0f;
    proto_bits_state_ = 1;
    proto_baud_phase_ = 0.0f;
    proto_hold_countdown_ = 0.0f;
    proto_drive_peak_ = 0.0f;
    proto_valley_rms_ = 0.0f;
    proto_refractory_ = 0;
    proto_pluck_decay_ = 0.999f;
    proto_pluck_mix_ = proto_voice_peak_ = 0.0f;
    proto_sine_mix_ = proto_sine_envelope_amount_ = 0.0f;
    proto_sine_decay_ = 0.999f;
    proto_excitation_power_ = proto_enveloped_state_ = 0.0f;
  }

  // At a hop boundary: the plucks' onsets.
  void PrototypeHop(const Settings& s) {
    if (s.formant_layout != 4) return;
    const float rms = current_.rms;
    if (proto_refractory_ > 0) --proto_refractory_;
    proto_valley_rms_ = std::min(rms, proto_valley_rms_ * 1.06f + 1e-6f);
    if (s.formant_ccw > 0.0f && rms > kFreezeMinRms && rms > 2.0f * proto_valley_rms_ &&
        proto_refractory_ == 0) {
      proto_refractory_ = 12;  // About 100 ms.
      proto_valley_rms_ = rms;
      for (int i = 0; i < 2; ++i) {
        float harmonic = std::max(1.0f, roundf(current_.formant_hz[i] / proto_note_hz_));
        proto_pluck_hz_[i] = std::min(harmonic * proto_note_hz_, 0.45f * sample_rate_);
        proto_pluck_phase_[i] = 0.0f;
        proto_pluck_amplitude_[i] = i == 0 ? 1.0f : 0.5f;
      }
    }
  }

  // Once per sub-block, in place of TuneFormants().
  void TunePrototype(float t, const Settings& s) {
    const int layout = s.formant_layout;
    const float note_hz = sample_rate_ / std::max(s.formant_period, 2.0f);
    const float block = kCoefficientSubBlock / sample_rate_;
    const float a = s.formant_ccw;
    const float b = s.formant_cw;
    proto_note_hz_ = note_hz;
    float f[2], g[2];
    float q[2] = { 3.0f, 4.0f };
    for (int i = 0; i < 2; ++i) {
      f[i] = Lerp(previous_.formant_hz[i], current_.formant_hz[i], t);
      g[i] = Lerp(previous_.formant_amplitude[i], current_.formant_amplitude[i], t);
    }

    if (layout == 1 && a > 0.0f) {
      proto_hold_countdown_ -= block;
      if (proto_hold_countdown_ <= 0.0f) {
        proto_hold_countdown_ = 0.008f * powf(25.0f, a);
        const float steps = a > 0.5f ? 12.0f * powf(0.25f, (a - 0.5f) / 0.5f) : 0.0f;
        for (int i = 0; i < 2; ++i) {
          float hz = f[i];
          if (steps > 0.0f) hz = 100.0f * powf(2.0f, roundf(steps * log2f(hz / 100.0f)) / steps);
          proto_held_hz_[i] = hz;
        }
      }
      for (int i = 0; i < 2; ++i) f[i] = proto_held_hz_[i];
    } else {
      proto_hold_countdown_ = 0.0f;
    }

    const float tau = 0.02f * powf(200.0f, a);
    const float c = layout == 2 && a > 0.0f ? 1.0f - expf(-block / tau) : 1.0f;
    for (int i = 0; i < 2; ++i) {
      proto_smeared_log_hz_[i] += c * (logf(f[i]) - proto_smeared_log_hz_[i]);
      if (layout == 2) f[i] = expf(proto_smeared_log_hz_[i]);
    }

    if (layout == 3) {
      const float q_driven[2] = { 3.0f * powf(8.0f, a), 4.0f * powf(2.0f, a) };
      const float drive_db[2] = { 24.0f * a, 12.0f * a };
      for (int i = 0; i < 2; ++i) {
        proto_drive_g_[i] = tanf(float(M_PI) * std::min(f[i], 0.45f * sample_rate_) / sample_rate_);
        proto_drive_k_[i] = 1.0f / q_driven[i];
        proto_drive_gain_[i] = powf(10.0f, drive_db[i] / 20.0f);
      }
    }

    if (layout == 4) {
      proto_pluck_decay_ = expf(-1.0f / (0.06f * powf(12.0f, a) * sample_rate_));
      proto_pluck_mix_ = 1.5f * a;
    }

    if (layout >= 1 && layout <= 4 && b > 0.0f) {
      const float snap[2] = { ProtoSmooth(b / 0.33f), ProtoSmooth((b - 0.33f) / 0.33f) };
      const float boost_db[2] = { 3.0f, 9.0f };
      const float fsk = ProtoClamp((b - 0.67f) / 0.33f);
      if (fsk > 0.0f) {
        proto_baud_phase_ += 6.0f * powf(10.0f, fsk) * block;
        if (proto_baud_phase_ >= 1.0f) {
          proto_baud_phase_ -= floorf(proto_baud_phase_);
          proto_bits_state_ = proto_bits_state_ * 1664525u + 1013904223u;
          proto_bit_[0] = (proto_bits_state_ >> 20) & 1;
          proto_bit_[1] = (proto_bits_state_ >> 24) & 1;
        }
      } else {
        proto_bit_[0] = proto_bit_[1] = 0;
      }
      for (int i = 0; i < 2; ++i) {
        if (snap[i] <= 0.0f) continue;
        const float ratio = f[i] / note_hz;
        if (fabsf(ratio - proto_harmonic_[i]) > kHarmonicHysteresis) proto_harmonic_[i] = roundf(ratio);
        const float harmonic = (std::max(2.0f, proto_harmonic_[i]) + proto_bit_[i]) * note_hz;
        f[i] = std::min(f[i] * powf(harmonic / f[i], snap[i]), 0.45f * sample_rate_);
        const float narrow = std::max(q[i], f[i] / (kOvertoneBandwidth * note_hz));
        q[i] = std::min(kMaxFormantQ, q[i] * powf(narrow / q[i], 0.56f * snap[i]));
        g[i] *= powf(10.0f, boost_db[i] * snap[i] / 20.0f);
      }
    }

    if (layout == 5) {
      proto_sine_mix_ = ProtoSmooth(b / 0.33f);
      const float pull = ProtoSmooth((b - 0.33f) / 0.33f);
      proto_sine_envelope_amount_ = ProtoClamp((b - 0.67f) / 0.33f);
      proto_sine_decay_ = expf(-1.0f / (0.4f * powf(0.2f, proto_sine_envelope_amount_) * sample_rate_));
      static const float kDegrees[6] = { 0.0f, 2.0f, 4.0f, 7.0f, 9.0f, 12.0f };
      for (int i = 0; i < 2; ++i) {
        const float semitones = 12.0f * log2f(f[i] / note_hz);
        if (fabsf(semitones - proto_sine_degree_[i]) > 1.5f) {
          const float octave = floorf(semitones / 12.0f);
          const float within = semitones - 12.0f * octave;
          float nearest = 0.0f;
          for (float d : kDegrees) {
            if (fabsf(within - d) < fabsf(within - nearest)) nearest = d;
          }
          proto_sine_degree_[i] = 12.0f * octave + nearest;
          proto_sine_envelope_[i] = 1.0f;
        }
        const float scale_hz = note_hz * powf(2.0f, proto_sine_degree_[i] / 12.0f);
        proto_sine_hz_[i] = std::min(f[i] * powf(scale_hz / f[i], pull), 0.45f * sample_rate_);
        proto_sine_gain_[i] = g[i] * (i == 0 ? 1.0f : 0.7f);
      }
    }

    for (int i = 0; i < 2; ++i) {
      proto_f_hz_[i] = layout == 5 && proto_sine_mix_ > 0.5f ? proto_sine_hz_[i] : f[i];
      formant_q_[i] = q[i];
      formant_resonator_[i][0].set_f_q<stmlib::FREQUENCY_ACCURATE>(
          std::min(f[i], 0.45f * sample_rate_) / sample_rate_, kSeriesQ * q[i]);
      formant_resonator_[i][1].set(formant_resonator_[i][0]);
      formant_gain_[i] = g[i];
    }
    formant_played_hz_ = proto_f_hz_[1];
    formant_note_hz_ = note_hz;
  }

  // In place of FormantVoice().
  float PrototypeVoice(float e, float vocoder, const Settings& s) {
    using stmlib::FILTER_MODE_BAND_PASS_NORMALIZED;
    const int layout = s.formant_layout;
    float y = 0.0f;
    if (layout == 3 && s.formant_ccw > 0.0f) {
      // A state-variable band-pass whose band output saturates, driven at a
      // level relative to its input's running power (about 100 ms), but no
      // more than 20 dB under its recent peak, so that quiet stretches do not
      // drive the next onset hard; the input soft-limited at 3.
      proto_drive_peak_ = std::max(proto_drive_power_[0], proto_drive_peak_ * 0.99999f);
      for (int i = 0; i < 2; ++i) {
        proto_drive_power_[i] += 0.0003f * (e * e - proto_drive_power_[i]);
        const float level = sqrtf(std::max(proto_drive_power_[i], 0.01f * proto_drive_peak_)) + 1e-9f;
        const float drive = 0.3f * proto_drive_gain_[i] / level;
        const float u = 3.0f * stmlib::SoftClip(e * drive / 3.0f);
        const float G = proto_drive_g_[i], K = proto_drive_k_[i];
        const float hp = (u - (K + G) * proto_drive_s1_[i] - proto_drive_s2_[i]) / (1.0f + G * (K + G));
        const float v1 = G * hp;
        const float bp = stmlib::SoftClip(v1 + proto_drive_s1_[i]);
        proto_drive_s1_[i] = bp + v1;
        const float v2 = G * bp;
        const float lp = v2 + proto_drive_s2_[i];
        proto_drive_s2_[i] = lp + v2;
        y += formant_gain_[i] * bp * K / drive;
      }
    } else {
      for (int i = 0; i < 2; ++i) {
        y += formant_gain_[i] * formant_resonator_[i][1].Process<FILTER_MODE_BAND_PASS_NORMALIZED>(
            formant_resonator_[i][0].Process<FILTER_MODE_BAND_PASS_NORMALIZED>(e));
      }
    }
    // Sinewave speech: the leveler follows the sines without their
    // envelopes, which are applied after it.
    float enveloped = 0.0f;
    if (layout == 5) {
      proto_excitation_power_ += 0.001f * (e * e - proto_excitation_power_);
      const float level = 0.3f * sqrtf(proto_excitation_power_);
      float sines = 0.0f;
      float sines_enveloped = 0.0f;
      for (int i = 0; i < 2; ++i) {
        proto_sine_phase_[i] += proto_sine_hz_[i] / sample_rate_;
        if (proto_sine_phase_[i] >= 1.0f) proto_sine_phase_[i] -= 1.0f;
        const float sine = proto_sine_gain_[i] * sinf(2.0f * float(M_PI) * proto_sine_phase_[i]);
        sines += sine;
        sines_enveloped += sine * (1.0f + proto_sine_envelope_amount_ * (proto_sine_envelope_[i] - 1.0f));
        proto_sine_envelope_[i] *= proto_sine_decay_;
      }
      const float resonators = y;
      y = (1.0f - proto_sine_mix_) * resonators + proto_sine_mix_ * level * sines;
      enveloped = (1.0f - proto_sine_mix_) * resonators + proto_sine_mix_ * level * sines_enveloped;
    }
    formant_de_emphasis_state_ = y + 0.95f * formant_de_emphasis_state_;
    y = formant_de_emphasis_state_;
    proto_enveloped_state_ = enveloped + 0.95f * proto_enveloped_state_;
    const float c = 1.0f / (0.02f * sample_rate_);
    formant_power_ += c * (y * y - formant_power_);
    vocoder_power_ += c * (vocoder * vocoder - vocoder_power_);
    if (vocoder_power_ > 1e-12f && formant_power_ > 1e-14f) {
      formant_leveler_ = std::max(1.0f / kFormantLevelerMax, std::min(kFormantLevelerMax,
          sqrtf(vocoder_power_ / formant_power_)));
    }
    float out = (layout == 5 ? proto_enveloped_state_ : y) * formant_leveler_ * kFormantOutputGain;
    if (layout == 4) {
      proto_voice_peak_ = std::max(vocoder_power_, proto_voice_peak_ * 0.99998f);
      float plucks = 0.0f;
      for (int i = 0; i < 2; ++i) {
        proto_pluck_phase_[i] += proto_pluck_hz_[i] / sample_rate_;
        if (proto_pluck_phase_[i] >= 1.0f) proto_pluck_phase_[i] -= 1.0f;
        plucks += proto_pluck_amplitude_[i] * sinf(2.0f * float(M_PI) * proto_pluck_phase_[i]);
        proto_pluck_amplitude_[i] *= proto_pluck_decay_;
      }
      out += proto_pluck_mix_ * sqrtf(proto_voice_peak_) * plucks;
    }
    return out;
  }
