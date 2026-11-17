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
// carrier input: 'off', 'drums', 'sine', 'saw', 'gate' or 'trigger'; its peak level in
// volts, full scale taken as 8 V; the oscillators' frequency). To
// the page: {type: 'ready', tests} (the variant's VARIANT_TESTS), then about
// 30 times a second {type: 'state', diagnostics, modulatorK, levels,
// position}: diagnostics by name (see DIAGNOSTICS in warps_web.cc), the
// current frame's reflection coefficients k[1..order], and the levels of the
// input and of both outputs since the last state.

const kSampleRate = 32000;
const kInput1FullScaleVolts = 8;

// A drum loop for input 1: two bars at 120 BPM (4 s), kick, snare and hats,
// peaks at 1. The same every time (its own random numbers).
function drumLoop() {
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
    if ([0, 6, 8, 11].includes(beat)) {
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
    if (beat % 2 === 0 || beat === 15) {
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
  return out;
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
        if (message.source === 'drums' && !this.drums) this.drums = drumLoop();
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
    if (source === 'drums') {
      x = this.drums[this.input1Position];
      this.input1Position = (this.input1Position + 1) % this.drums.length;
    } else if (source === 'gate') {
      x = this.input1Position < kSampleRate ? 1 : 0;  // 1 s high, 1 s low.
      this.input1Position = (this.input1Position + 1) % (2 * kSampleRate);
    } else if (source === 'trigger') {
      x = this.input1Position < 0.01 * kSampleRate ? 1 : 0;  // 10 ms every second.
      this.input1Position = (this.input1Position + 1) % kSampleRate;
    } else {
      x = source === 'sine' ? Math.sin(2 * Math.PI * this.input1Phase) : 2 * this.input1Phase - 1;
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
