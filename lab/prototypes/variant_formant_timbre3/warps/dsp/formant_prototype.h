// The formant filter Timbre prototype 3 (see ../../patch.py): included inside
// LpcVocoder's class body. One slider per ingredient of a "decayed
// transmission" (Settings::formant_tests, kTest* below), all 0 the talking
// filter; Timbre unused. Two groups of stages, each in an order the page sets
// (kTestFormantOrder, kTestSoundOrder: stage ids as base-8 digits, the first
// stage the lowest; the default order if not a permutation):
//
// The formant stages, per sub-block, on F1 and F2 (kFormant*), then the
// resonators (two state-variable band-passes in series each, saturating, with
// the resonator drive), de-emphasis and the leveler; then the sound stages,
// per sample (kSound*).
//
// smear: F1 and F2 slowed, 20 ms to 4 s.
// stepped: F1 and F2 sampled and held, 30 to 300 ms.
// coarse grid: F1 and F2 on a grid of 8 to 1 steps an octave.
// bit errors: F1 or F2 at a random frequency in its range for 30 ms (or one
//   step, if longer), 0.5 to 20 times a second.
// overtones: F1 snaps to a harmonic (second or higher) over the first half,
//   F2 over the second, each narrowing to the Q of the module's 12:30 sound
//   and raised (F1 3 dB, F2 9 dB).
// harmonic jumps: each formant moves up one harmonic of the note on random
//   bits, 6 to 60 baud.
// dropouts: 40 to 120 ms, 0.2 to 5 times a second; a fifth of them gaps
//   (silence, at the dropout gaps stage), the rest repeats (the formants,
//   their levels and the power the leveler aims at held, at the dropout
//   repeats stage, the leveler raised no further, and gliding back to the
//   live formants over 30 ms).
// resonator drive: the resonators' input -18 to +36 dB over its running
//   level (no more than 20 dB under its recent peak), F1's Q 3 to 18; F2
//   half the dB.
// sine mix: crossfaded to sines at F1 and F2, held at the vocoder's power.
// plucks: at each onset (a level rise of 6 dB, or F1 or F2 moving more than
//   a fifth since the last pluck), decaying sines at the harmonic numbers
//   nearest F1 and F2, which follow the note; decay 60 to 720 ms, louder.
// output drive: a soft clipper, -12 to +36 dB over the running level of
//   what reaches it, its output at about that level.

 public:
  float proto_f_hz_[2];  // F1 and F2 as played, for the page.

 private:
  enum {
    kTestSmear, kTestStepped, kTestGrid, kTestBitErrors, kTestOvertones, kTestJumps,
    kTestDropouts, kTestDrive, kTestSines, kTestPlucks, kTestOutputDrive,
    kTestFormantOrder, kTestSoundOrder,
  };
  enum {
    kFormantSmear, kFormantStepped, kFormantGrid, kFormantBitErrors, kFormantOvertones,
    kFormantJumps, kFormantRepeats, kFormantStages,
  };
  enum { kSoundSines, kSoundGaps, kSoundPlucks, kSoundOutputDrive, kSoundStages };

  const float* proto_tests_;  // Settings::formant_tests.
  float ProtoTest(int i) const { return std::max(0.0f, std::min(1.0f, proto_tests_[i])); }
  static float ProtoSmooth(float x) {
    x = std::max(0.0f, std::min(1.0f, x));
    return x * x * (3.0f - 2.0f * x);
  }
  float ProtoRandom() {
    proto_random_ = proto_random_ * 1664525u + 1013904223u;
    return float(proto_random_ >> 8) / 16777216.0f;
  }
  static void ProtoOrder(float encoded, int n, int* order) {
    int value = static_cast<int>(encoded + 0.5f);
    int seen = 0;
    bool valid = true;
    for (int i = 0; i < n; ++i) {
      order[i] = value % 8;
      value /= 8;
      valid = valid && order[i] < n && !(seen & (1 << order[i]));
      seen |= 1 << order[i];
    }
    if (!valid) {
      for (int i = 0; i < n; ++i) order[i] = i;
    }
  }
  // A running level for a drive: about 100 ms, no more than 20 dB under its
  // recent peak.
  static float ProtoLevel(float x, float* power, float* peak) {
    *power += 0.0003f * (x * x - *power);
    *peak = std::max(*power, *peak * 0.99999f);
    return sqrtf(std::max(*power, 0.01f * *peak)) + 1e-9f;
  }

  // A zero-delay-feedback state-variable band-pass, peak gain 1, whose band
  // state saturates.
  struct ProtoSvf {
    float s1, s2, g, k;
    float Process(float x) {
      const float hp = (x - (k + g) * s1 - s2) / (1.0f + g * (k + g));
      const float v1 = g * hp;
      const float bp = stmlib::SoftClip(v1 + s1);
      s1 = bp + v1;
      const float v2 = g * bp;
      const float lp = v2 + s2;
      s2 = lp + v2;
      return bp * k;
    }
  };

  uint32_t proto_random_;
  int proto_formant_order_[kFormantStages];
  int proto_sound_order_[kSoundStages];
  ProtoSvf proto_svf_[2][2];
  float proto_drive_gain_[2], proto_drive_power_, proto_drive_peak_;
  float proto_harmonic_[2];
  float proto_baud_phase_;
  int proto_bit_[2];
  float proto_held_hz_[2], proto_hold_countdown_;
  float proto_smeared_log_hz_[2];
  int proto_error_formant_;
  float proto_error_hz_, proto_error_left_;
  float proto_drop_left_;
  bool proto_drop_mute_, proto_drop_capture_;
  float proto_drop_hz_[2], proto_drop_gain_[2], proto_drop_power_, proto_drop_leveler_;
  float proto_drop_release_;  // 1 at a repeat's end, falling to 0.
  static constexpr float kDropRelease = 0.03f;
  float proto_mute_gain_;
  float proto_sine_phase_[2], proto_sine_hz_[2], proto_sine_gain_[2], proto_sine_mix_;
  float proto_sine_de_emphasis_state_, proto_sine_power_;
  float proto_note_hz_;
  float proto_valley_rms_;
  int proto_refractory_;
  float proto_pluck_formant_hz_[2];
  float proto_pluck_harmonic_[2], proto_pluck_phase_[2], proto_pluck_amplitude_[2];
  float proto_pluck_decay_, proto_pluck_mix_, proto_voice_peak_;
  float proto_output_drive_, proto_output_power_, proto_output_peak_, proto_clipped_power_;

  void PrototypeInit() {
    static const float kNone[16] = { 0.0f };
    proto_tests_ = kNone;
    proto_random_ = 1;
    ProtoOrder(0.0f, kFormantStages, proto_formant_order_);
    ProtoOrder(0.0f, kSoundStages, proto_sound_order_);
    for (int i = 0; i < 2; ++i) {
      for (int j = 0; j < 2; ++j) proto_svf_[i][j] = ProtoSvf{ 0.0f, 0.0f, 0.1f, 0.3f };
      proto_drive_gain_[i] = 1.0f;
      proto_f_hz_[i] = proto_held_hz_[i] = proto_drop_hz_[i] = formant_hz_[i];
      proto_harmonic_[i] = 0.0f;
      proto_bit_[i] = 0;
      proto_smeared_log_hz_[i] = logf(formant_hz_[i]);
      proto_drop_gain_[i] = 0.0f;
      proto_sine_phase_[i] = proto_sine_hz_[i] = proto_sine_gain_[i] = 0.0f;
      proto_pluck_formant_hz_[i] = formant_hz_[i];
      proto_pluck_harmonic_[i] = proto_pluck_phase_[i] = proto_pluck_amplitude_[i] = 0.0f;
    }
    proto_drive_power_ = proto_drive_peak_ = 0.0f;
    proto_baud_phase_ = 0.0f;
    proto_hold_countdown_ = 0.0f;
    proto_error_formant_ = 0;
    proto_error_hz_ = proto_error_left_ = 0.0f;
    proto_drop_left_ = 0.0f;
    proto_drop_mute_ = proto_drop_capture_ = false;
    proto_drop_power_ = 0.0f;
    proto_drop_leveler_ = 1.0f;
    proto_drop_release_ = 0.0f;
    proto_mute_gain_ = 1.0f;
    proto_sine_mix_ = 0.0f;
    proto_sine_de_emphasis_state_ = proto_sine_power_ = 0.0f;
    proto_note_hz_ = 200.0f;
    proto_valley_rms_ = 0.0f;
    proto_refractory_ = 0;
    proto_pluck_decay_ = 0.999f;
    proto_pluck_mix_ = proto_voice_peak_ = 0.0f;
    proto_output_drive_ = proto_output_power_ = proto_output_peak_ = proto_clipped_power_ = 0.0f;
  }

  // At a hop boundary: the plucks' onsets.
  void PrototypeHop(const Settings& s) {
    if (s.formant_tests) proto_tests_ = s.formant_tests;
    const float plucks = ProtoTest(kTestPlucks);
    const float rms = current_.rms;
    if (proto_refractory_ > 0) --proto_refractory_;
    proto_valley_rms_ = std::min(rms, proto_valley_rms_ * 1.06f + 1e-6f);
    bool vowel_moved = false;
    for (int i = 0; i < 2; ++i) {
      vowel_moved = vowel_moved || fabsf(log2f(current_.formant_hz[i] / proto_pluck_formant_hz_[i])) > 7.0f / 12.0f;
    }
    const bool rose = rms > 2.0f * proto_valley_rms_;
    if (plucks > 0.0f && rms > kFreezeMinRms && current_.noise < 0.5f && (rose || vowel_moved) &&
        proto_refractory_ == 0) {
      proto_refractory_ = 12;  // About 100 ms.
      proto_valley_rms_ = rms;
      for (int i = 0; i < 2; ++i) {
        proto_pluck_formant_hz_[i] = current_.formant_hz[i];
        proto_pluck_harmonic_[i] = std::max(1.0f, roundf(current_.formant_hz[i] / proto_note_hz_));
        proto_pluck_phase_[i] = 0.0f;
        proto_pluck_amplitude_[i] = i == 0 ? 1.0f : 0.5f;
      }
    }
  }

  // Once per sub-block, in place of TuneFormants().
  void TunePrototype(float t, const Settings& s) {
    if (s.formant_tests) proto_tests_ = s.formant_tests;
    ProtoOrder(proto_tests_[kTestFormantOrder], kFormantStages, proto_formant_order_);
    ProtoOrder(proto_tests_[kTestSoundOrder], kSoundStages, proto_sound_order_);
    const float note_hz = sample_rate_ / std::max(s.formant_period, 2.0f);
    const float block = kCoefficientSubBlock / sample_rate_;
    proto_note_hz_ = note_hz;
    float f[2], g[2];
    float q[2] = { 3.0f, 4.0f };
    for (int i = 0; i < 2; ++i) {
      f[i] = Lerp(previous_.formant_hz[i], current_.formant_hz[i], t);
      g[i] = Lerp(previous_.formant_amplitude[i], current_.formant_amplitude[i], t);
    }
    const float stepped = ProtoTest(kTestStepped);
    const float hold = 0.03f * powf(10.0f, stepped);

    // A dropout starts here; its stages act on it.
    const float dropouts = ProtoTest(kTestDropouts);
    if (proto_drop_left_ > 0.0f) {
      proto_drop_left_ -= block;
    } else if (dropouts > 0.0f && ProtoRandom() < 0.2f * powf(25.0f, dropouts) * block) {
      proto_drop_left_ = 0.04f + 0.08f * ProtoRandom();
      proto_drop_mute_ = ProtoRandom() < 0.2f;
      proto_drop_capture_ = true;
    }

    for (int stage : proto_formant_order_) {
      switch (stage) {
        case kFormantSmear: {
          const float smear = ProtoTest(kTestSmear);
          const float c = smear > 0.0f ? 1.0f - expf(-block / (0.02f * powf(200.0f, smear))) : 1.0f;
          for (int i = 0; i < 2; ++i) {
            proto_smeared_log_hz_[i] += c * (logf(f[i]) - proto_smeared_log_hz_[i]);
            f[i] = expf(proto_smeared_log_hz_[i]);
          }
          break;
        }
        case kFormantStepped:
          if (stepped > 0.0f) {
            proto_hold_countdown_ -= block;
            if (proto_hold_countdown_ <= 0.0f) {
              proto_hold_countdown_ = hold;
              for (int i = 0; i < 2; ++i) proto_held_hz_[i] = f[i];
            }
            for (int i = 0; i < 2; ++i) f[i] = proto_held_hz_[i];
          } else {
            proto_hold_countdown_ = 0.0f;
          }
          break;
        case kFormantGrid: {
          const float grid = ProtoTest(kTestGrid);
          if (grid > 0.0f) {
            const float steps = 8.0f * powf(0.125f, grid);
            for (int i = 0; i < 2; ++i) {
              f[i] = 100.0f * powf(2.0f, roundf(steps * log2f(f[i] / 100.0f)) / steps);
            }
          }
          break;
        }
        case kFormantBitErrors: {
          const float errors = ProtoTest(kTestBitErrors);
          if (proto_error_left_ > 0.0f) {
            proto_error_left_ -= block;
            f[proto_error_formant_] = proto_error_hz_;
          } else if (errors > 0.0f && ProtoRandom() < 0.5f * powf(40.0f, errors) * block) {
            proto_error_formant_ = ProtoRandom() < 0.5f ? 0 : 1;
            proto_error_hz_ = proto_error_formant_ == 0 ? 200.0f * powf(5.5f, ProtoRandom())
                                                        : 600.0f * powf(5.33f, ProtoRandom());
            proto_error_left_ = stepped > 0.0f ? std::max(0.03f, hold) : 0.03f;
          }
          break;
        }
        case kFormantOvertones: {
          const float overtones = ProtoTest(kTestOvertones);
          if (overtones > 0.0f) {
            const float snap[2] = { ProtoSmooth(overtones / 0.5f), ProtoSmooth((overtones - 0.5f) / 0.5f) };
            const float boost_db[2] = { 3.0f, 9.0f };
            for (int i = 0; i < 2; ++i) {
              if (snap[i] <= 0.0f) continue;
              const float ratio = f[i] / note_hz;
              if (fabsf(ratio - proto_harmonic_[i]) > kHarmonicHysteresis) proto_harmonic_[i] = roundf(ratio);
              const float harmonic = std::max(2.0f, proto_harmonic_[i]) * note_hz;
              f[i] = f[i] * powf(harmonic / f[i], snap[i]);
              const float narrow = std::max(q[i], f[i] / (kOvertoneBandwidth * note_hz));
              q[i] = std::min(kMaxFormantQ, q[i] * powf(narrow / q[i], 0.56f * snap[i]));
              g[i] *= powf(10.0f, boost_db[i] * snap[i] / 20.0f);
            }
          }
          break;
        }
        case kFormantJumps: {
          const float jumps = ProtoTest(kTestJumps);
          if (jumps > 0.0f) {
            proto_baud_phase_ += 6.0f * powf(10.0f, jumps) * block;
            if (proto_baud_phase_ >= 1.0f) {
              proto_baud_phase_ -= floorf(proto_baud_phase_);
              proto_bit_[0] = ProtoRandom() < 0.5f;
              proto_bit_[1] = ProtoRandom() < 0.5f;
            }
            for (int i = 0; i < 2; ++i) {
              const float n = std::max(1.0f, roundf(f[i] / note_hz));
              f[i] *= (n + proto_bit_[i]) / n;
            }
          }
          break;
        }
        case kFormantRepeats:
          if (proto_drop_capture_) {
            for (int i = 0; i < 2; ++i) {
              proto_drop_hz_[i] = f[i];
              proto_drop_gain_[i] = g[i];
            }
            proto_drop_power_ = vocoder_power_;
            proto_drop_leveler_ = formant_leveler_;
            proto_drop_capture_ = false;
          }
          if (proto_drop_left_ > 0.0f && !proto_drop_mute_) {
            for (int i = 0; i < 2; ++i) {
              f[i] = proto_drop_hz_[i];
              g[i] = proto_drop_gain_[i];
            }
            proto_drop_release_ = 1.0f;
          } else if (proto_drop_release_ > 0.0f) {
            // Back to the live formants over kDropRelease, so that their
            // levels do not jump past the leveler.
            const float r = proto_drop_release_;
            for (int i = 0; i < 2; ++i) {
              f[i] *= powf(proto_drop_hz_[i] / f[i], r);
              g[i] += r * (proto_drop_gain_[i] - g[i]);
            }
            proto_drop_release_ = std::max(0.0f, r - block / kDropRelease);
          }
          break;
      }
    }

    // Resonator drive.
    const float drive = ProtoTest(kTestDrive);
    const float drive_db[2] = { -18.0f + 54.0f * drive, -18.0f + 27.0f * drive };
    q[0] *= powf(6.0f, drive);

    for (int i = 0; i < 2; ++i) {
      f[i] = std::min(f[i], 0.45f * sample_rate_);
      proto_f_hz_[i] = f[i];
      formant_q_[i] = q[i];
      for (int j = 0; j < 2; ++j) {
        proto_svf_[i][j].g = tanf(float(M_PI) * f[i] / sample_rate_);
        proto_svf_[i][j].k = 1.0f / (kSeriesQ * q[i]);
      }
      proto_drive_gain_[i] = powf(10.0f, drive_db[i] / 20.0f);
      formant_gain_[i] = g[i];
      proto_sine_hz_[i] = f[i];
      proto_sine_gain_[i] = g[i] * (i == 0 ? 1.0f : 0.7f);
    }
    proto_sine_mix_ = ProtoTest(kTestSines);
    const float plucks = ProtoTest(kTestPlucks);
    proto_pluck_decay_ = expf(-1.0f / (0.06f * powf(12.0f, plucks) * sample_rate_));
    proto_pluck_mix_ = 1.5f * plucks;
    proto_output_drive_ = ProtoTest(kTestOutputDrive);
    formant_played_hz_ = f[1];
    formant_note_hz_ = note_hz;
  }

  // In place of FormantVoice().
  float PrototypeVoice(float e, float vocoder, const Settings& s) {
    // The resonators, with the resonator drive.
    const float level = ProtoLevel(e, &proto_drive_power_, &proto_drive_peak_);
    float y = 0.0f;
    for (int i = 0; i < 2; ++i) {
      const float drive = 0.3f * proto_drive_gain_[i] / level;
      const float u = 3.0f * stmlib::SoftClip(e * drive / 3.0f);
      y += formant_gain_[i] * proto_svf_[i][1].Process(proto_svf_[i][0].Process(u)) / drive;
    }
    formant_de_emphasis_state_ = y + 0.95f * formant_de_emphasis_state_;
    y = formant_de_emphasis_state_;
    const bool repeating = proto_drop_left_ > 0.0f && !proto_drop_mute_;
    const float c = 1.0f / (0.02f * sample_rate_);
    formant_power_ += c * (y * y - formant_power_);
    vocoder_power_ += c * (vocoder * vocoder - vocoder_power_);
    // A repeat holds the power the leveler aims at, but never raises the
    // leveler above its gain at the repeat's start: the excitation keeps the
    // voice's level, and raising a quiet stretch to the held power would
    // burst at the next syllable.
    const float target_power = repeating ? proto_drop_power_ : vocoder_power_;
    if (target_power > 1e-12f && formant_power_ > 1e-14f) {
      formant_leveler_ = std::max(1.0f / kFormantLevelerMax, std::min(kFormantLevelerMax,
          sqrtf(target_power / formant_power_)));
      if (repeating) formant_leveler_ = std::min(formant_leveler_, proto_drop_leveler_);
    }
    float x = y * formant_leveler_ * kFormantOutputGain;

    const float mute_target = proto_drop_left_ > 0.0f && proto_drop_mute_ ? 0.0f : 1.0f;
    proto_mute_gain_ += 0.03f * (mute_target - proto_mute_gain_);  // 1 ms ramps.

    for (int stage : proto_sound_order_) {
      switch (stage) {
        case kSoundSines:
          if (proto_sine_mix_ > 0.0f) {
            // De-emphasized as the resonators', held at the vocoder's power.
            float sines = 0.0f;
            for (int i = 0; i < 2; ++i) {
              proto_sine_phase_[i] += proto_sine_hz_[i] / sample_rate_;
              if (proto_sine_phase_[i] >= 1.0f) proto_sine_phase_[i] -= 1.0f;
              sines += proto_sine_gain_[i] * sinf(2.0f * float(M_PI) * proto_sine_phase_[i]);
            }
            proto_sine_de_emphasis_state_ = sines + 0.95f * proto_sine_de_emphasis_state_;
            sines = proto_sine_de_emphasis_state_;
            proto_sine_power_ += c * (sines * sines - proto_sine_power_);
            const float gain = proto_sine_power_ > 1e-14f
                ? std::min(kFormantLevelerMax, sqrtf(vocoder_power_ / proto_sine_power_)) : 0.0f;
            x = (1.0f - proto_sine_mix_) * x + proto_sine_mix_ * gain * sines * kFormantOutputGain;
          }
          break;
        case kSoundGaps:
          x *= proto_mute_gain_;
          break;
        case kSoundPlucks:
          if (proto_pluck_mix_ > 0.0f) {
            proto_voice_peak_ = std::max(vocoder_power_, proto_voice_peak_ * 0.99998f);
            float plucks = 0.0f;
            for (int i = 0; i < 2; ++i) {
              const float hz = std::min(proto_pluck_harmonic_[i] * proto_note_hz_, 0.45f * sample_rate_);
              proto_pluck_phase_[i] += hz / sample_rate_;
              if (proto_pluck_phase_[i] >= 1.0f) proto_pluck_phase_[i] -= 1.0f;
              plucks += proto_pluck_amplitude_[i] * sinf(2.0f * float(M_PI) * proto_pluck_phase_[i]);
              proto_pluck_amplitude_[i] *= proto_pluck_decay_;
            }
            x += proto_pluck_mix_ * sqrtf(proto_voice_peak_) * plucks;
          }
          break;
        case kSoundOutputDrive:
          if (proto_output_drive_ > 0.0f) {
            // Driven relative to the running level of what reaches it, then
            // brought back to that level: unity gain while it is linear, a
            // clipped signal's full scale at that level once it clips, and
            // the rest measured (about 100 ms averages, within 12 dB).
            const float reference = ProtoLevel(x, &proto_output_power_, &proto_output_peak_);
            const float k = 0.3f * powf(10.0f, (-12.0f + 48.0f * proto_output_drive_) / 20.0f);
            const float clipped = stmlib::SoftClip(x / reference * k) * reference / std::min(k, 1.0f);
            proto_clipped_power_ += 0.0003f * (clipped * clipped - proto_clipped_power_);
            const float makeup = proto_clipped_power_ > 1e-14f
                ? std::max(0.25f, std::min(4.0f, sqrtf(proto_output_power_ / proto_clipped_power_))) : 1.0f;
            x = clipped * makeup;
          }
          break;
      }
    }
    return x;
  }
