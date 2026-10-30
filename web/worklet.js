// AudioWorkletProcessor running the Warps firmware build (warps.wasm) at its
// 32 kHz, in 20-sample blocks, and resampling its main output to the audio
// context's rate (cubic Hermite) when that is not 32 kHz.
//
// Messages from the page: {type: 'pot', index, value} (0 Level 1, 1 Level 2,
// 2 Algorithm, 3 Timbre; 0 to 1), {type: 'button', pressed},
// {type: 'voice', samples} (a Float32Array at 32 kHz, looped into the
// modulator input), {type: 'play', playing}. To the page: {type: 'ready'},
// then {type: 'state', mainLed, oscLed, parameters, position} about 30
// times a second (parameters: see warps_parameters() in warps_web.cc).

const kSampleRate = 32000;

class WarpsProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.exports = null;
    this.voice = null;
    this.position = 0;
    this.playing = false;
    this.pending = [];  // Messages that arrive before the module is ready.
    this.step = kSampleRate / sampleRate;
    this.phase = 0;
    this.history = new Float32Array(4);  // Last four 32 kHz output samples.
    this.block = null;
    this.blockIndex = 0;
    this.stateCountdown = 0;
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
      this.exports = x;
      for (const message of this.pending) this.handle(message);
      this.pending = [];
      this.port.postMessage({type: 'ready'});
    }, (error) => {
      this.port.postMessage({type: 'error', message: String(error)});
    });
  }

  handle(message) {
    const x = this.exports;
    switch (message.type) {
      case 'pot': x.warps_set_pot(message.index, message.value); break;
      case 'button': x.warps_set_button(message.pressed ? 1 : 0); break;
      case 'voice': this.voice = message.samples; this.position = 0; break;
      case 'play': this.playing = message.playing; break;
    }
  }

  // The next 32 kHz sample of the main output.
  next() {
    if (this.blockIndex === this.blockSize) {
      const voice = this.voice;
      for (let i = 0; i < this.blockSize; ++i) {
        let s = 0;
        if (voice && this.playing) {
          s = voice[this.position];
          this.position = (this.position + 1) % voice.length;
        }
        s = Math.max(-1, Math.min(1, s));
        this.input[2 * i] = 0;
        this.input[2 * i + 1] = Math.round(s * 32767);
      }
      this.exports.warps_process();
      this.blockIndex = 0;
    }
    return this.output[2 * this.blockIndex++] / 32768;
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
      const x = this.exports;
      this.port.postMessage({
        type: 'state',
        mainLed: x.warps_main_led(),
        oscLed: x.warps_osc_led(),
        parameters: Array.from(new Float32Array(x.memory.buffer, x.warps_parameters(), 8)),
        position: this.voice ? this.position / kSampleRate : 0,
      });
    }
    return true;
  }
}

registerProcessor('warps', WarpsProcessor);
