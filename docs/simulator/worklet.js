// AudioWorkletProcessor running the Warps firmware build (warps.wasm) at its
// 32 kHz, in 20-sample blocks, and resampling its main or aux output (mono) to
// the audio context's rate (cubic Hermite) when that is not 32 kHz.
//
// Messages from the page: {type: 'pot', index, value} (0 Level 1, 1 Level 2,
// 2 Algorithm, 3 Timbre; 0 to 1), {type: 'button', pressed},
// {type: 'carrier', value} (a CarrierShape), {type: 'follow', value} (0 or 1),
// {type: 'freeze', value} (the freeze switch, 0 or 1),
// {type: 'fm_ratio', value} (an index in kFmRatios), {type: 'freeze_on_gate',
// value} (0 or 1), {type: 'wander', value} (0 stops the freeze switch's
// Wander; page only),
// {type: 'algorithm_cv', value} (volts), {type: 'level_1_cv', value} (volts),
// {type: 'voice', samples} (a Float32Array at 32 kHz, looped into the
// modulator input), {type: 'loop', start, end} (the samples it loops, end
// excluded; the whole voice until set), {type: 'seek', position} (a sample),
// {type: 'play', playing}, {type: 'test', index, value} (a variant's test
// control), {type: 'listen', value} ('main' or 'aux': the output played),
// {type: 'input1', source, volts, hz} (what is patched into input 1, the
// carrier input: 'off', 'drums', 'dense drums', 'saw', 'pad', 'plucks', 'gate' or
// 'trigger'; its peak level in volts, full scale taken as 8 V; the saw's
// frequency, and the pad's and the plucks' root). To
// the page: {type: 'ready', tests} (the variant's VARIANT_TESTS), then about
// 30 times a second {type: 'state', diagnostics, modulatorK, levels,
// position}: diagnostics by name (see DIAGNOSTICS in warps_web.cc), the
// current frame's reflection coefficients k[1..order], and the levels of the
// input and of both outputs since the last state.

const kSampleRate = 32000;
const kInput1FullScaleVolts = 8;

// A drum loop for input 1: two bars at 120 BPM (4 s), kick, snare and hats,
// peaks at 1. The same every time (its own random numbers). Dense: more
// kicks, ghost snares and claps, hats on every sixteenth, open hats on the
// offbeats, a shaker throughout and toms, squashed: more of the time filled
// with sound for the vocoder to shape, and louder.
function drumLoop(dense) {
  const step = kSampleRate / 8;  // A sixteenth at 120 BPM.
  const out = new Float32Array(32 * step);
  let seed = 1;
  const random = () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 4294967296 * 2 - 1; };
  const add = (start, length, f) => {
    for (let i = 0; i < length && start + i < out.length; ++i) out[start + i] += f(i / kSampleRate);
  };
  for (let s = 0; s < 32; ++s) {
    const at = s * step;
    const beat = s % 16;
    if (dense) {
      // Closed hats on every sixteenth, accented on the beat.
      let last = 0;
      add(at, 0.06 * kSampleRate, (t) => {
        const n = random();
        const y = n - last;
        last = n;
        return (beat % 4 === 0 ? 0.3 : 0.18) * y * Math.exp(-t / 0.02);
      });
      // A shaker: noise swelling over each sixteenth.
      add(at, step, (t) => 0.12 * random() * Math.sin(Math.PI * t * kSampleRate / step) ** 2);
      if (beat % 4 === 2) {
        last = 0;
        add(at, 0.25 * kSampleRate, (t) => {
          const n = random();
          const y = n - last;
          last = n;
          return 0.22 * y * Math.exp(-t / 0.12);
        });
      }
      if ([7, 9, 15].includes(beat)) {
        add(at, 0.15 * kSampleRate, (t) => 0.25 * random() * Math.exp(-t / 0.05));
      }
      if (beat === 4 || beat === 12) {
        // A clap: three quick bursts, then a tail.
        add(at, 0.3 * kSampleRate, (t) => {
          const burst = t < 0.03 ? Math.exp(-((t * 1000) % 10) / 2) : Math.exp(-(t - 0.03) / 0.08);
          return 0.45 * random() * burst;
        });
      }
      if (beat === 13 || beat === 14) {
        const hz = beat === 13 ? 140 : 100;
        add(at, 0.3 * kSampleRate, (t) => 0.5 * Math.sin(2 * Math.PI * hz * t) * Math.exp(-t / 0.12));
      }
    }
    if ((dense ? [0, 3, 6, 8, 10, 11, 14] : [0, 6, 8, 11]).includes(beat)) {
      let phase = 0;
      add(at, 0.5 * kSampleRate, (t) => {
        phase += (45 + 80 * Math.exp(-t / 0.04)) / kSampleRate;
        return Math.sin(2 * Math.PI * phase) * Math.exp(-t / 0.25);
      });
    }
    if (beat === 4 || beat === 12) {
      add(at, 0.4 * kSampleRate, (t) => 0.6 * random() * Math.exp(-t / 0.12) +
          0.5 * Math.sin(2 * Math.PI * 180 * t) * Math.exp(-t / 0.08));
    }
    if (!dense && (beat % 2 === 0 || beat === 15)) {
      let last = 0;
      add(at, 0.1 * kSampleRate, (t) => {
        const n = random();
        const y = n - last;
        last = n;
        return 0.25 * y * Math.exp(-t / 0.03);
      });
    }
  }
  let peak = 0;
  for (const x of out) peak = Math.max(peak, Math.abs(x));
  for (let i = 0; i < out.length; ++i) out[i] /= peak;
  if (dense) {
    // Squashed, as a drum bus compressor would: about 8 dB louder.
    for (let i = 0; i < out.length; ++i) out[i] = Math.tanh(4 * out[i]) / Math.tanh(4);
  }
  return out;
}

// A saw, -1 to 1, band-limited with a two-sample polyBLEP: phase 0 to 1,
// increment the phase's step a sample.
function saw(phase, increment) {
  let y = 2 * phase - 1;
  if (phase < increment) {
    const t = phase / increment;
    y -= t + t - t * t - 1;
  } else if (phase > 1 - increment) {
    const t = (phase - 1) / increment;
    y -= t * t + t + t + 1;
  }
  return y;
}

// A state-variable low-pass (topology-preserving transform).
class LowPass {
  constructor() { this.ic1 = this.ic2 = 0; }
  process(x, hz, q) {
    const g = Math.tan(Math.PI * Math.min(hz, 0.45 * kSampleRate) / kSampleRate);
    const k = 1 / q;
    const a1 = 1 / (1 + g * (g + k));
    const a2 = g * a1;
    const a3 = g * a2;
    const v3 = x - this.ic2;
    const v1 = a1 * this.ic1 + a2 * v3;
    const v2 = this.ic2 + a2 * this.ic1 + a3 * v3;
    this.ic1 = 2 * v1 - this.ic1;
    this.ic2 = 2 * v2 - this.ic2;
    return v2;
  }
}

// The pad's and the plucks' chords, in semitones from the root: i, VI, III,
// VII of the minor key, two seconds each.
const kChords = [[0, 3, 7, 12], [-4, 0, 3, 8], [3, 7, 10, 15], [-2, 2, 5, 10]];
const kChordSeconds = 2;

// The pad: each chord's four notes as three saws detuned by 7 cents, through
// a low-pass sweeping from 300 Hz to about 3 kHz and back every 12.5 s.
class Pad {
  constructor() {
    this.t = 0;
    this.phases = new Float32Array(12).map((_, i) => (i * 0.618) % 1);
    this.filter = new LowPass();
  }
  next(root) {
    const chord = kChords[Math.floor(this.t / (kChordSeconds * kSampleRate)) % kChords.length];
    let sum = 0;
    for (let n = 0; n < 4; ++n) {
      for (let d = 0; d < 3; ++d) {
        const i = 3 * n + d;
        const increment = root * 2 ** ((chord[n] + 0.07 * (d - 1)) / 12) / kSampleRate;
        sum += saw(this.phases[i], increment);
        this.phases[i] += increment;
        if (this.phases[i] >= 1) this.phases[i] -= 1;
      }
    }
    const sweep = 0.5 - 0.5 * Math.cos(2 * Math.PI * this.t / (12.5 * kSampleRate));
    const y = this.filter.process(sum, 300 * 2 ** (3.3 * sweep), 2);
    ++this.t;
    return Math.tanh(0.35 * y);
  }
}

// The plucks: the chords arpeggiated in eighths at 120 BPM, an octave up, each
// note two saws detuned by 5 cents with a fast attack, decaying over about
// 0.35 s through a low-pass closing from about 6 kHz; four voices in turn.
class Plucks {
  constructor() {
    this.t = 0;
    this.voices = Array.from({length: 4}, () => ({age: 1e9, note: 0, phases: [0, 0.5], filter: new LowPass()}));
  }
  next(root) {
    const eighth = 0.25 * kSampleRate;
    if (this.t % eighth === 0) {
      const step = this.t / eighth;
      const chord = kChords[Math.floor(this.t / (kChordSeconds * kSampleRate)) % kChords.length];
      const voice = this.voices[step % 4];
      voice.age = 0;
      voice.note = chord[[0, 1, 2, 3, 1, 2, 3, 2][step % 8]] + 12;
    }
    let sum = 0;
    for (const voice of this.voices) {
      const t = voice.age / kSampleRate;
      if (t > 2) continue;
      let x = 0;
      for (let d = 0; d < 2; ++d) {
        const increment = root * 2 ** ((voice.note + 0.05 * (2 * d - 1)) / 12) / kSampleRate;
        x += saw(voice.phases[d], increment);
        voice.phases[d] += increment;
        if (voice.phases[d] >= 1) voice.phases[d] -= 1;
      }
      const envelope = Math.min(1, t / 0.002) * Math.exp(-t / 0.35);
      sum += envelope * voice.filter.process(x, 400 + 6000 * Math.exp(-t / 0.12), 1.2);
      ++voice.age;
    }
    ++this.t;
    return Math.tanh(0.6 * sum);
  }
}

// An ASCII C string from the module's memory. (AudioWorkletGlobalScope has
// no TextDecoder.)
function cString(memory, pointer) {
  const bytes = new Uint8Array(memory.buffer, pointer);
  let s = '';
  for (let i = 0; bytes[i]; ++i) s += String.fromCharCode(bytes[i]);
  return s;
}

class WarpsProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.exports = null;
    this.voice = null;
    this.position = 0;
    this.loopStart = this.loopEnd = 0;
    this.playing = false;
    this.listen = 'main';
    this.input1 = {source: 'off', volts: 5, hz: 110};
    this.input1Phase = 0;
    this.input1Position = 0;
    this.drums = null;
    this.denseDrums = null;
    this.pad = new Pad();
    this.plucks = new Plucks();
    this.pending = [];  // Messages that arrive before the module is ready.
    this.step = kSampleRate / sampleRate;
    this.phase = 0;
    this.history = new Float32Array(4);  // Last four 32 kHz output samples.
    this.blockIndex = 0;
    this.stateCountdown = 0;
    this.resetLevels();
    this.port.onmessage = (e) => {
      if (this.exports) this.handle(e.data); else this.pending.push(e.data);
    };
    WebAssembly.instantiate(options.processorOptions.wasm, {}).then((result) => {
      const x = result.instance.exports;
      x._initialize();
      x.warps_init();
      this.blockSize = x.warps_block_size();
      this.input = new Int16Array(x.memory.buffer, x.warps_input(), 2 * this.blockSize);
      this.output = new Int16Array(x.memory.buffer, x.warps_output(), 2 * this.blockSize);
      this.blockIndex = this.blockSize;
      this.names = cString(x.memory, x.warps_diagnostic_names()).split(',').filter((n) => n);
      this.diagnostics = new Float32Array(x.memory.buffer, x.warps_diagnostics(), x.warps_diagnostic_count());
      this.exports = x;
      for (const message of this.pending) this.handle(message);
      this.pending = [];
      this.port.postMessage({type: 'ready', tests: cString(x.memory, x.warps_test_names())});
    }, (error) => {
      this.port.postMessage({type: 'error', message: String(error)});
    });
  }

  handle(message) {
    const x = this.exports;
    switch (message.type) {
      case 'pot': x.warps_set_pot(message.index, message.value); break;
      case 'button': x.warps_set_button(message.pressed ? 1 : 0); break;
      case 'carrier': x.warps_set_carrier(message.value); break;
      case 'follow': x.warps_set_follow(message.value); break;
      case 'freeze': x.warps_set_freeze(message.value); break;
      case 'fm_ratio': x.warps_set_fm_ratio(message.value); break;
      case 'freeze_on_gate': x.warps_set_freeze_on_gate(message.value); break;
      case 'wander': x.warps_set_wander(message.value); break;
      case 'algorithm_cv': x.warps_set_algorithm_cv(message.value); break;
      case 'level_1_cv': x.warps_set_level_1_cv(message.value); break;
      case 'voice':
        this.voice = message.samples;
        this.position = this.loopStart = 0;
        this.loopEnd = message.samples.length;
        break;
      case 'loop':
        this.loopStart = message.start;
        this.loopEnd = message.end;
        if (this.position < this.loopStart || this.position >= this.loopEnd) this.position = this.loopStart;
        break;
      case 'seek': this.position = Math.max(this.loopStart, Math.min(this.loopEnd - 1, message.position)); break;
      case 'play': this.playing = message.playing; break;
      case 'test': x.warps_set_test(message.index, message.value); break;
      case 'listen': this.listen = message.value; break;
      case 'input1':
        this.input1 = {source: message.source, volts: message.volts, hz: message.hz};
        if (message.source === 'drums' && !this.drums) this.drums = drumLoop(false);
        if (message.source === 'dense drums' && !this.denseDrums) this.denseDrums = drumLoop(true);
        break;
    }
  }

  // k[1..order] of the frame whose k[] is at `pointer`.
  coefficients(pointer, order) {
    return Array.from(new Float32Array(this.exports.memory.buffer, pointer + 4, order));
  }

  resetLevels() {
    this.levels = {count: 0, inputPower: 0, inputPeak: 0, outputPower: 0, outputPeak: 0, auxPower: 0, auxPeak: 0, clipped: 0};
  }

  // The next sample patched into input 1 (this.input1), -1 to 1.
  nextInput1() {
    const {source, volts, hz} = this.input1;
    if (source === 'off') return 0;
    const scale = volts / kInput1FullScaleVolts;
    let x = 0;
    if (source === 'drums' || source === 'dense drums') {
      const loop = source === 'drums' ? this.drums : this.denseDrums;
      x = loop[this.input1Position % loop.length];
      this.input1Position = (this.input1Position + 1) % loop.length;
    } else if (source === 'pad') {
      x = this.pad.next(hz);
    } else if (source === 'plucks') {
      x = this.plucks.next(hz);
    } else if (source === 'gate') {
      x = this.input1Position < kSampleRate ? 1 : 0;  // 1 s high, 1 s low.
      this.input1Position = (this.input1Position + 1) % (2 * kSampleRate);
    } else if (source === 'trigger') {
      x = this.input1Position < 0.01 * kSampleRate ? 1 : 0;  // 10 ms every second.
      this.input1Position = (this.input1Position + 1) % kSampleRate;
    } else if (source === 'saw') {
      x = saw(this.input1Phase, hz / kSampleRate);
      this.input1Phase += hz / kSampleRate;
      if (this.input1Phase >= 1) this.input1Phase -= 1;
    }
    return x * scale;
  }

  // The next 32 kHz sample of the output listened to (this.listen).
  next() {
    const levels = this.levels;
    if (this.blockIndex === this.blockSize) {
      const voice = this.voice;
      for (let i = 0; i < this.blockSize; ++i) {
        let s = 0;
        if (voice && this.playing) {
          s = voice[this.position];
          if (++this.position >= this.loopEnd) this.position = this.loopStart;
        }
        s = Math.max(-1, Math.min(1, s));
        levels.inputPower += s * s;
        levels.inputPeak = Math.max(levels.inputPeak, Math.abs(s));
        const s1 = this.playing ? Math.max(-1, Math.min(1, this.nextInput1())) : 0;
        this.input[2 * i] = Math.round(s1 * 32767);
        this.input[2 * i + 1] = Math.round(s * 32767);
      }
      this.exports.warps_process();
      this.blockIndex = 0;
    }
    const sample = this.output[2 * this.blockIndex];
    const y = sample / 32768;
    const aux = this.output[2 * this.blockIndex + 1] / 32768;
    ++this.blockIndex;
    levels.count += 1;
    levels.outputPower += y * y;
    levels.outputPeak = Math.max(levels.outputPeak, Math.abs(y));
    levels.auxPower += aux * aux;
    levels.auxPeak = Math.max(levels.auxPeak, Math.abs(aux));
    if (sample >= 32767 || sample <= -32768) levels.clipped += 1;
    return this.listen === 'aux' ? aux : y;
  }

  process(inputs, outputs) {
    if (!this.exports) return true;
    const out = outputs[0];
    const h = this.history;
    const left = out[0];
    for (let i = 0; i < left.length; ++i) {
      while (this.phase >= 1) {
        this.phase -= 1;
        h[0] = h[1]; h[1] = h[2]; h[2] = h[3]; h[3] = this.next();
      }
      // Hermite between h[1] and h[2].
      const t = this.phase;
      const c1 = 0.5 * (h[2] - h[0]);
      const c2 = h[0] - 2.5 * h[1] + 2 * h[2] - 0.5 * h[3];
      const c3 = 0.5 * (h[3] - h[0]) + 1.5 * (h[1] - h[2]);
      left[i] = ((c3 * t + c2) * t + c1) * t + h[1];
      this.phase += this.step;
    }
    for (let c = 1; c < out.length; ++c) out[c].set(left);
    this.stateCountdown -= left.length;
    if (this.stateCountdown <= 0) {
      this.stateCountdown += sampleRate / 30;
      this.exports.warps_diagnostics();
      const diagnostics = {};
      this.names.forEach((name, i) => { diagnostics[name] = this.diagnostics[i]; });
      const l = this.levels;
      const n = Math.max(1, l.count);
      this.port.postMessage({
        type: 'state',
        diagnostics,
        modulatorK: this.coefficients(this.exports.warps_modulator_k(), diagnostics.modulator_order),
        levels: {
          inputRms: Math.sqrt(l.inputPower / n), inputPeak: l.inputPeak,
          outputRms: Math.sqrt(l.outputPower / n), outputPeak: l.outputPeak, clipped: l.clipped,
          auxRms: Math.sqrt(l.auxPower / n), auxPeak: l.auxPeak,
        },
        position: this.voice ? this.position / kSampleRate : 0,
      });
      this.resetLevels();
    }
    return true;
  }
}

registerProcessor('warps', WarpsProcessor);
