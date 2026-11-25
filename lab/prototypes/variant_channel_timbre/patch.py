"""Channel vocoder Timbre prototype, a variant tree for the web build on the fork's channel
vocoder. Timbre, layout A: noon (within 0.04) the plain channel vocoder at a short release;
clockwise the release lengthens to the freeze at the end while band level contrast and partial
freeze rise; counterclockwise the release stays short while stutter on the band levels,
compression, stepped levels and quantized levels rise. Band shuffle on either side. Each effect
rises with the square of the turn to its slider's amount at the knob's end.

The band levels are processed once per block, in order: shuffle, stepped levels, stutter, partial
freeze, then contrast or compression, then quantize.

Test controls: 0 noon release; clockwise 1 contrast, 2 partial freeze, 3 shuffle;
counterclockwise 4 stutter, 5 stutter reversed, 6 compression, 7 stepped levels, 8 level quantize,
9 shuffle; 10 the shuffle's kind (mirror, scatter); 11 the curve of the counterclockwise effects
but the stutter.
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


patched('channel_vocoder.h', [
    ('#include "stmlib/dsp/units.h"\n', '#include "stmlib/dsp/units.h"\n#include "stmlib/utils/random.h"\n'),
    ('  void set_release_time(float release_time) {\n', '''  // The prototype's Timbre effects on the band levels, each 0 to 1.
  struct Effects {
    float shuffle;
    bool scatter;  // The shuffle's kind: otherwise mirrored.
    float stepped;
    float stutter;
    float stutter_reverse;
    float partial_freeze;
    float contrast;
    float compression;
    float quantize;
  };

  void set_effects(const Effects& effects) {
    effects_ = effects;
  }

  void set_release_time(float release_time) {
'''),
    ('    std::fill(&held_previous_[0], &held_previous_[kNumBands], 0.0f);\n  }\n', '''    std::fill(&held_previous_[0], &held_previous_[kNumBands], 0.0f);

    effects_ = Effects();
    effects_active_ = false;
    effect_samples_ = 0;
    step_countdown_ = 0;
    std::fill(&stutter_buffers_[0][0][0], &stutter_buffers_[0][0][0] + 2 * kStutterLongest * kNumBands, 0.0f);
    stutter_capture_ = stutter_buffers_[0];
    stutter_loop_ = stutter_buffers_[1];
    stutter_position_ = 0;
    stutter_length_ = stutter_loop_length_ = kStutterLongest;
    stutter_repeating_ = stutter_reverse_ = false;
    stutter_mix_ = 0.0f;
    partial_active_ = false;
    for (int32_t i = 0; i < kNumBands; ++i) {
      stepped_[i] = frozen_level_[i] = freeze_mix_[i] = processed_[i] = 0.0f;
      frozen_[i] = false;
      freeze_countdown_[i] = i + 1;
      effect_weight_[i] = effect_weight_previous_[i] = 0.0f;
      effect_level_[i] = effect_level_previous_[i] = 0.0f;
      effect_gain_[i] = effect_gain_previous_[i] = 1.0f;
    }
  }
'''),
    ('    float formant_shift_amount = 2.0f * fabs(formant_shift_ - 0.5f);\n',
     '    ProcessEffects(size);\n    float formant_shift_amount = 2.0f * fabs(formant_shift_ - 0.5f);\n'),
    ('    const float live = follower_[band].peak();\n',
     '    const float live = effects_active_ ? processed_[band] : follower_[band].peak();\n'),
    ('      follower_[i].Process(modulator, envelope, band_size);\n', '''      follower_[i].Process(modulator, envelope, band_size);
      if (effects_active_) {
        // Toward the processed level by the weight, then the gain, all ramped
        // over the block.
        float weight = effect_weight_previous_[i];
        float level = effect_level_previous_[i];
        float gain = effect_gain_previous_[i];
        const float weight_step = (effect_weight_[i] - weight) * step;
        const float level_step = (effect_level_[i] - level) * step;
        const float gain_step = (effect_gain_[i] - gain) * step;
        for (size_t j = 0; j < band_size; ++j) {
          weight += weight_step;
          level += level_step;
          gain += gain_step;
          envelope[j] = (envelope[j] + weight * (level - envelope[j])) * gain;
        }
        effect_weight_previous_[i] = effect_weight_[i];
        effect_level_previous_[i] = effect_level_[i];
        effect_gain_previous_[i] = effect_gain_[i];
      }
'''),
    ('  static constexpr float kOutputLowPassHz = 8000.0f;\n', '''  // The prototype's Timbre effects: frames of kEffectHop samples.
  static const int32_t kEffectHop = 160;         // 5 ms.
  static const int32_t kStutterLongest = 40;     // Frames: 200 ms, at amount 0.
  static const int32_t kStutterShortest = 4;     // 20 ms, at amount 1.

  void ProcessEffects(size_t size) {
    const Effects& e = effects_;
    effects_active_ = e.shuffle > 0.0f || e.stepped > 0.0f || e.stutter > 0.0f ||
        e.partial_freeze > 0.0f || e.contrast > 0.0f || e.compression > 0.0f ||
        e.quantize > 0.0f || stutter_mix_ > 0.001f || partial_active_;
    if (!effects_active_) {
      for (int32_t i = 0; i < kNumBands; ++i) {
        effect_weight_previous_[i] = 0.0f;
        effect_gain_previous_[i] = 1.0f;
        effect_level_previous_[i] = follower_[i].level();
      }
      return;
    }
    effect_samples_ += static_cast<int32_t>(size);
    const bool frame = effect_samples_ >= kEffectHop;
    if (frame) {
      effect_samples_ -= kEffectHop;
    }

    float live[kNumBands];
    float x[kNumBands];
    for (int32_t i = 0; i < kNumBands; ++i) {
      live[i] = follower_[i].level();
    }

    // Shuffle: each band's level toward another band's.
    static const uint8_t kScatter[kNumBands] = {
        7, 15, 2, 18, 10, 0, 13, 5, 19, 3, 11, 17, 1, 8, 14, 4, 16, 6, 12, 9 };
    for (int32_t i = 0; i < kNumBands; ++i) {
      const int32_t source = e.scatter ? kScatter[i] : kNumBands - 1 - i;
      x[i] = live[i] + e.shuffle * (live[source] - live[i]);
    }

    // Stepped: every band's level held for 10 to 160 ms.
    if (frame && --step_countdown_ <= 0) {
      std::copy(&x[0], &x[kNumBands], &stepped_[0]);
      step_countdown_ = static_cast<int32_t>(2.0f * powf(16.0f, e.stepped) + 0.5f);
    }
    const float step_weight = std::min(1.0f, e.stepped * 10.0f);
    for (int32_t i = 0; i < kNumBands; ++i) {
      x[i] += step_weight * (stepped_[i] - x[i]);
    }

    // Stutter: slices of frames, 200 ms at amount 0 to 20 ms at 1; with
    // probability amount squared a slice repeats a captured one, forwards or
    // backwards: the slice just heard if it was live, else (one time in four)
    // the slice captured meanwhile, or the same again (as Swarm's stutter).
    if (frame) {
      std::copy(&x[0], &x[kNumBands], &stutter_capture_[stutter_position_][0]);
      if (++stutter_position_ >= stutter_length_) {
        const int32_t captured_length = stutter_length_;
        const bool was_repeating = stutter_repeating_;
        stutter_repeating_ = stmlib::Random::GetFloat() < e.stutter * e.stutter;
        if (stutter_repeating_) {
          if (!was_repeating || stmlib::Random::GetFloat() < 0.25f) {
            std::swap(stutter_capture_, stutter_loop_);
            stutter_loop_length_ = captured_length;
            stutter_reverse_ = stmlib::Random::GetFloat() < e.stutter_reverse;
          }
          stutter_length_ = stutter_loop_length_;
        } else {
          const float length = kStutterLongest *
              powf(static_cast<float>(kStutterShortest) / kStutterLongest, e.stutter);
          stutter_length_ = static_cast<int32_t>(length + 0.5f);
        }
        stutter_position_ = 0;
      }
    }
    const float stutter_change = (stutter_repeating_ ? 1.0f : 0.0f) - stutter_mix_;
    const float stutter_most = static_cast<float>(size) / kEffectHop;
    stutter_mix_ += std::max(-stutter_most, std::min(stutter_most, stutter_change));
    if (stutter_mix_ > 0.0f) {
      const int32_t place = stutter_reverse_
          ? stutter_loop_length_ - 1 - std::min(stutter_position_, stutter_loop_length_ - 1)
          : std::min(stutter_position_, stutter_loop_length_ - 1);
      const float* repeated = stutter_loop_[place];
      for (int32_t i = 0; i < kNumBands; ++i) {
        x[i] += stutter_mix_ * (repeated[i] - x[i]);
      }
    }

    // Partial freeze: each band in turn, every 0.3 to 2 s, held with
    // probability the amount, or let go.
    partial_active_ = false;
    const float freeze_most = static_cast<float>(size) / 960.0f;  // 30 ms.
    for (int32_t i = 0; i < kNumBands; ++i) {
      if (frame && --freeze_countdown_[i] <= 0) {
        const bool frozen = stmlib::Random::GetFloat() < e.partial_freeze;
        if (frozen && !frozen_[i]) {
          frozen_level_[i] = x[i];
        }
        frozen_[i] = frozen;
        freeze_countdown_[i] = 60 + stmlib::Random::GetWord() % 340;
      }
      const float change = (frozen_[i] ? 1.0f : 0.0f) - freeze_mix_[i];
      freeze_mix_[i] += std::max(-freeze_most, std::min(freeze_most, change));
      x[i] += freeze_mix_[i] * (frozen_level_[i] - x[i]);
      partial_active_ = partial_active_ || freeze_mix_[i] > 0.001f;
    }

    // Contrast or compression: the levels against the loudest to a power
    // (over 1 only the loudest bands stay open, under 1 they flatten), the
    // bands' total power kept.
    float gains[kNumBands];
    std::fill(&gains[0], &gains[kNumBands], 1.0f);
    const float power = 1.0f + 5.0f * e.contrast - 0.9f * e.compression;
    if (power != 1.0f) {
      float loudest = 0.0f;
      float before = 0.0f;
      for (int32_t i = 0; i < kNumBands; ++i) {
        loudest = std::max(loudest, x[i]);
        before += x[i] * x[i];
      }
      if (loudest > 1e-6f) {
        float shaped[kNumBands];
        float after = 0.0f;
        for (int32_t i = 0; i < kNumBands; ++i) {
          shaped[i] = x[i] > 0.0f ? loudest * powf(x[i] / loudest, power) : 0.0f;
          after += shaped[i] * shaped[i];
        }
        const float keep = after > 1e-12f ? sqrtf(before / after) : 1.0f;
        for (int32_t i = 0; i < kNumBands; ++i) {
          gains[i] = x[i] > 1e-6f ? std::min(16.0f, shaped[i] * keep / x[i]) : 1.0f;
        }
      }
    }

    // Quantize: each level rounded to steps of up to 18 dB.
    if (e.quantize > 0.0f) {
      const float step = 3.0f * e.quantize;  // Doublings.
      for (int32_t i = 0; i < kNumBands; ++i) {
        const float level = x[i] * gains[i];
        if (level > 1e-6f) {
          const float doublings = logf(level) / 0.6931472f;
          const float rounded = floorf(doublings / step + 0.5f) * step;
          gains[i] = std::min(16.0f, gains[i] * powf(2.0f, rounded - doublings));
        }
      }
    }

    for (int32_t i = 0; i < kNumBands; ++i) {
      effect_weight_[i] = 1.0f - (1.0f - e.shuffle) * (1.0f - step_weight) *
          (1.0f - stutter_mix_) * (1.0f - freeze_mix_[i]);
      effect_level_[i] = x[i];
      effect_gain_[i] = gains[i];
      processed_[i] = x[i] * gains[i];
    }
  }

  Effects effects_;
  bool effects_active_;
  int32_t effect_samples_;
  int32_t step_countdown_;
  float stepped_[kNumBands];
  float stutter_buffers_[2][kStutterLongest][kNumBands];
  float (*stutter_capture_)[kNumBands];
  float (*stutter_loop_)[kNumBands];
  int32_t stutter_position_;
  int32_t stutter_length_;
  int32_t stutter_loop_length_;
  bool stutter_repeating_;
  bool stutter_reverse_;
  float stutter_mix_;
  bool frozen_[kNumBands];
  int32_t freeze_countdown_[kNumBands];
  float frozen_level_[kNumBands];
  float freeze_mix_[kNumBands];
  bool partial_active_;
  float processed_[kNumBands];
  float effect_weight_[kNumBands];
  float effect_weight_previous_[kNumBands];
  float effect_level_[kNumBands];
  float effect_level_previous_[kNumBands];
  float effect_gain_[kNumBands];
  float effect_gain_previous_[kNumBands];

  static constexpr float kOutputLowPassHz = 8000.0f;
'''),
])

patched('modulator.cc', [
    ('''    float release_time = parameters_.variation;
    channel_vocoder_->set_release_time(release_time * (2.0f - release_time));
''', '''    // The prototype's Timbre: within 0.04 of noon the plain vocoder at the
    // noon release; each side's effects rise with the square of the turn;
    // clockwise the release lengthens to the freeze at the end.
    const float half = 0.46f;
    const float ccw = max(0.0f, (half - parameters_.variation) / half);
    const float cw = max(0.0f, (parameters_.variation - 0.54f) / half);
    const float noon_release = web_tests[0];
    channel_vocoder_->set_release_time(noon_release + (1.0f - noon_release) * cw * (2.0f - cw));
    ChannelVocoder::Effects effects = ChannelVocoder::Effects();
    effects.contrast = cw * cw * web_tests[1];
    effects.partial_freeze = cw * cw * web_tests[2];
    // All but the stutter: the turn to a power of 0.5 (test control 11 at 0),
    // 1 (0.5) or 2 (1).
    const float ccw_curve = powf(ccw, 0.5f * powf(4.0f, web_tests[11]));
    effects.shuffle = cw * cw * web_tests[3] + ccw_curve * web_tests[9];
    effects.stutter = ccw * ccw * web_tests[4];
    effects.stutter_reverse = web_tests[5];
    effects.compression = ccw_curve * web_tests[6];
    effects.stepped = ccw_curve * web_tests[7];
    effects.quantize = ccw_curve * web_tests[8];
    effects.scatter = web_tests[10] > 0.5f;
    channel_vocoder_->set_effects(effects);
'''),
])

(HERE / 'web_variant.h').write_text("""// The channel vocoder Timbre prototype's test controls (see patch.py).
#define VARIANT_TESTS "noon release=0.25;CW contrast=0.6;CW partial freeze=0.5;CW shuffle=0.5;CCW stutter=0.3;CCW stutter reversed=0.3;CCW compression=0.3;CCW stepped levels=0.4;CCW level quantize=0.3;CCW shuffle=0.3;shuffle:mirror,scatter;CCW curve=0.25"
""", encoding='utf-8', newline='\n')
print('patched')
