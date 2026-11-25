"""Variant of the aux-triggers branch: the onset detector's level is the pitch tracker's
decimated signal (low-passed at 1 kHz) high-passed at BAND_LOW_HZ, so that rumble and air on
the microphone (below about 60 Hz) do not count. Copies the branch's files here and patches."""
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).parent
FORK = Path('D:/Code-Misc/eurorack-firmware/eurorack')
band_low_hz = sys.argv[1] if len(sys.argv) > 1 else '150.0'


def show(path):
    return subprocess.run(['git', '-C', str(FORK), 'show', f'aux-triggers:{path}'], check=True,
                          capture_output=True, text=True).stdout


def replace(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


(HERE / 'warps/dsp').mkdir(parents=True, exist_ok=True)
for name in ['modulator.h']:
    (HERE / 'warps/dsp' / name).write_text(show(f'warps/dsp/{name}'), newline='\n')

t = show('warps/dsp/pitch_tracker.h')
t = replace(t, """    power_ = 0.0f;
    voiced_ = false;""", """    power_ = 0.0f;
    {
      const float w = tanf(3.14159265f * kBandLowHz / rate_);
      const float norm = 1.0f / (1.0f + w / 0.7071f + w * w);
      band_b0_ = norm;
      band_a1_ = 2.0f * (w * w - 1.0f) * norm;
      band_a2_ = (1.0f - w / 0.7071f + w * w) * norm;
      band_z1_ = band_z2_ = 0.0f;
      std::fill(hop_band_power_, hop_band_power_ + kHopsPerWindow, 0.0f);
      band_power_ = 0.0f;
    }
    voiced_ = false;""")
t = replace(t, """    for (int i = 0; i < kHop; ++i) {
      float x = low_pass_.Process(in[i]);
      if (phase_ == 0) *out++ = x;
      phase_ = (phase_ + 1) % kDecimation;
    }
""", """    float hop_band_power = 0.0f;
    for (int i = 0; i < kHop; ++i) {
      float x = low_pass_.Process(in[i]);
      if (phase_ == 0) {
        *out++ = x;
        // High-pass (transposed direct form II; b1 = -2 b0, b2 = b0).
        float y = band_b0_ * x + band_z1_;
        band_z1_ = -2.0f * band_b0_ * x - band_a1_ * y + band_z2_;
        band_z2_ = band_b0_ * x - band_a2_ * y;
        hop_band_power += y * y;
      }
      phase_ = (phase_ + 1) % kDecimation;
    }
    hop_band_power_[newest_block_] = hop_band_power / kDecimatedHop;
    band_power_ = 0.0f;
    for (int b = 0; b < kHopsPerWindow; ++b) band_power_ += hop_band_power_[b];
    band_power_ /= kHopsPerWindow;
""")
t = replace(t, """  float power() const { return power_; }""", """  float power() const { return power_; }
  // The same, high-passed at kBandLowHz: the voice's, without rumble.
  float band_power() const { return band_power_; }""")
t = replace(t, """  float power_;
  bool voiced_;""", f"""  float power_;
  static constexpr float kBandLowHz = {band_low_hz}f;
  float band_b0_, band_a1_, band_a2_, band_z1_, band_z2_;
  float hop_band_power_[kHopsPerWindow];
  float band_power_;
  bool voiced_;""")
(HERE / 'warps/dsp/pitch_tracker.h').write_text(t, newline='\n')

m = show('warps/dsp/modulator.cc')
m = replace(m, "const float rms = sqrtf(pitch_tracker_.power());", "const float rms = sqrtf(pitch_tracker_.band_power());")
(HERE / 'warps/dsp/modulator.cc').write_text(m, newline='\n')
print('patched, band from', band_low_hz, 'Hz')
