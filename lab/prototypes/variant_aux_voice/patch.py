"""Aux output prototype, a variant tree for the web build on the fork (lpc-vocoder): the aux
output carries the voice (input 2 after Level 2's gain, the boost and the gate), high-passed
(fourth-order Butterworth), optionally only while it is unvoiced (zero-crossing rate, as
LpcAnalyzer's voicing, averaged over 5 ms; the gate fades over 5 ms), and delayed to line up
with the main output. For listening, the page plays the main output with the aux output mixed in.

Test controls: 0 aux level (0 off, then -12 dB to +24 dB; 0.667 is +12 dB), 1 listen (main + aux,
aux alone, main alone), 2 cutoff (4, 2.5, 6 kHz), 3 gate (gated, plain), 4 delay (32, 0, 16,
48 ms).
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
  // The prototype's aux output: the voice, high-passed, gated, delayed.
  void ProcessAuxVoice(const float* voice, size_t size);
  static const int kAuxDelaySize = 2048;
  float aux_voice_[kMaxBlockSize];
  float aux_delay_[kAuxDelaySize];
  int aux_delay_write_;
  float aux_cutoff_;
  float aux_b0_[2], aux_a1_[2], aux_a2_[2], aux_z1_[2], aux_z2_[2];
  float aux_zcr_, aux_gate_, aux_last_;
'''),
])

patched('modulator.cc', [
    ('''  tracked_note_.store(48.0f, memory_order_relaxed);
}
''', '''  tracked_note_.store(48.0f, memory_order_relaxed);
  fill(&aux_delay_[0], &aux_delay_[kAuxDelaySize], 0.0f);
  aux_delay_write_ = 0;
  aux_cutoff_ = 0.0f;
  for (int i = 0; i < 2; ++i) aux_z1_[i] = aux_z2_[i] = 0.0f;
  aux_zcr_ = aux_gate_ = aux_last_ = 0.0f;
}

void Modulator::ProcessAuxVoice(const float* voice, size_t size) {
  static const float kCutoffs[3] = { 4000.0f, 2500.0f, 6000.0f };
  static const float kDelays[4] = { 0.032f, 0.0f, 0.016f, 0.048f };
  const float cutoff = kCutoffs[std::min(2, std::max(0, int(web_tests[2] + 0.5f)))];
  if (cutoff != aux_cutoff_) {
    aux_cutoff_ = cutoff;
    const float q[2] = { 0.5412f, 1.3066f };
    const float w = tanf(float(M_PI) * cutoff / sample_rate_);
    for (int i = 0; i < 2; ++i) {
      const float norm = 1.0f / (1.0f + w / q[i] + w * w);
      aux_b0_[i] = norm;
      aux_a1_[i] = 2.0f * (w * w - 1.0f) * norm;
      aux_a2_[i] = (1.0f - w / q[i] + w * w) * norm;
    }
  }
  const bool gated = web_tests[3] < 0.5f;
  const int delay = int(kDelays[std::min(3, std::max(0, int(web_tests[4] + 0.5f)))] * sample_rate_);
  const float average = 1.0f - expf(-1.0f / (0.005f * sample_rate_));
  for (size_t i = 0; i < size; ++i) {
    const float x = voice[i];
    aux_zcr_ += average * (((x >= 0.0f) != (aux_last_ >= 0.0f) ? 1.0f : 0.0f) - aux_zcr_);
    aux_last_ = x;
    const float noise = std::max(0.0f, std::min(1.0f, (aux_zcr_ - 0.15f) / 0.15f));
    aux_gate_ += average * ((gated ? noise : 1.0f) - aux_gate_);
    float y = x;
    for (int s = 0; s < 2; ++s) {
      // High-pass, transposed direct form II (b1 = -2 b0, b2 = b0).
      const float out = aux_b0_[s] * y + aux_z1_[s];
      aux_z1_[s] = -2.0f * aux_b0_[s] * y - aux_a1_[s] * out + aux_z2_[s];
      aux_z2_[s] = aux_b0_[s] * y - aux_a2_[s] * out;
      y = out;
    }
    aux_delay_[aux_delay_write_] = y * aux_gate_;
    aux_voice_[i] = aux_delay_[(aux_delay_write_ - delay + kAuxDelaySize) % kAuxDelaySize];
    aux_delay_write_ = (aux_delay_write_ + 1) % kAuxDelaySize;
  }
}
'''),
    ('''  // The pitch: Level 1's, or the modulator's own, transposed.
''', '''  ProcessAuxVoice(modulator, size);

  // The pitch: Level 1's, or the modulator's own, transposed.
'''),
    ('''  while (size--) {
    output->l = Clip16(static_cast<int32_t>(*main_output * 32768.0f));
    output->r = Clip16(static_cast<int32_t>(*aux_output * 16384.0f));
    ++main_output;
    ++aux_output;
    ++output;
  }''', '''  const float aux_level = web_tests[0] <= 0.0f ? 0.0f
      : powf(10.0f, (-12.0f + 36.0f * web_tests[0]) / 20.0f);
  const int listen = int(web_tests[1] + 0.5f);
  for (size_t i = 0; i < size; ++i) {
    const float aux = aux_voice_[i] * aux_level;
    const float heard = listen == 1 ? aux : listen == 2 ? main_output[i] : main_output[i] + aux;
    output[i].l = Clip16(static_cast<int32_t>(heard * 32768.0f));
    output[i].r = Clip16(static_cast<int32_t>(aux * 32768.0f));
  }'''),
])

(HERE / 'web_variant.h').write_text(
    '// The aux output prototype\'s test controls (see patch.py).\n'
    '#define VARIANT_TESTS "aux level=0.667;listen:main + aux,aux alone,main alone;'
    'cutoff:4 kHz,2.5 kHz,6 kHz;gate:gated,plain;delay:32 ms,none,16 ms,48 ms"\n'
    '#define VARIANT_DIAGNOSTICS(X) \\\n'
    '  X(aux_gate, modulator.aux_gate_) \\\n'
    '  X(aux_zero_crossings, modulator.aux_zcr_)\n',
    newline='\n')
print('patched')
