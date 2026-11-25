// Syllable triggers through the simulator: the aux output's pulses step a
// sequencer that sets Level 1's CV, as a patch on the module would.
//
//   node render_triggers.mjs <warps.wasm> <voice.wav> <out prefix> <L1> <L2> <Algo> <Timbre>
//        [seq=semitones,...] [follow=1]
//
// Writes <prefix>_clicks.wav (the voice with a click at each trigger),
// <prefix>_sequence.wav (the main output, the sequence stepped by the
// triggers) and <prefix>_triggers.csv (each trigger's time and step). Mono.

import fs from 'node:fs';
import vm from 'node:vm';

const [wasmPath, voicePath, prefix, ...rest] = process.argv.slice(2);
const pots = rest.filter((a) => !a.includes('=')).map(Number);
const options = Object.fromEntries(rest.filter((a) => a.includes('=')).map((a) => a.split(/=(.*)/s).slice(0, 2)));
const sampleRate = 32000;
const sequence = (options.seq || '0,3,7,10,12,10,7,3').split(',').map(Number);

function readWav(file) {
  const b = fs.readFileSync(file);
  let offset = 12;
  while (b.toString('ascii', offset, offset + 4) !== 'data') offset += 8 + b.readUInt32LE(offset + 4);
  const n = b.readUInt32LE(offset + 4) / 2;
  const samples = new Float32Array(n);
  for (let i = 0; i < n; ++i) samples[i] = b.readInt16LE(offset + 8 + 2 * i) / 32768;
  return samples;
}

function writeWav(file, samples, rate) {
  const b = Buffer.alloc(44 + 2 * samples.length);
  b.write('RIFF', 0); b.writeUInt32LE(36 + 2 * samples.length, 4); b.write('WAVEfmt ', 8);
  b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
  b.writeUInt32LE(rate, 24); b.writeUInt32LE(2 * rate, 28); b.writeUInt16LE(2, 32);
  b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(2 * samples.length, 40);
  for (let i = 0; i < samples.length; ++i) {
    b.writeInt16LE(Math.max(-32768, Math.min(32767, Math.round(samples[i] * 32768))), 44 + 2 * i);
  }
  fs.writeFileSync(file, b);
}

let Processor = null;
const toWorklet = [];
const scope = {
  sampleRate,
  AudioWorkletProcessor: class {
    constructor() { this.port = {postMessage: (m) => toWorklet.push(m), onmessage: null}; }
  },
  registerProcessor: (name, cls) => { Processor = cls; },
  WebAssembly, Math, Int16Array, Float32Array, Uint8Array, String, Array,
};
vm.runInNewContext(fs.readFileSync('D:/Code-Misc/eurorack-firmware/vocoder-lab/web/worklet.js', 'utf8'), scope);

const processor = new Processor({processorOptions: {wasm: fs.readFileSync(wasmPath)}});
while (!processor.exports && !toWorklet.some((m) => m.type === 'error')) {
  await new Promise((resolve) => setTimeout(resolve, 10));
}
const error = toWorklet.find((m) => m.type === 'error');
if (error) throw new Error(error.message);
const x = processor.exports;
pots.forEach((value, index) => x.warps_set_pot(index, value));
if (options.follow) x.warps_set_follow(Number(options.follow));
// tests=a,b,...: a variant's test controls; diag=name,...: diagnostics logged with the pitch.
(options.tests ? options.tests.split(',') : []).forEach((v, i) => x.warps_set_test(i, Number(v)));
const extra = options.diag ? options.diag.split(',') : [];
x.warps_set_level_1_cv(sequence[0] / 12);

const n = x.warps_block_size();
const input = processor.input;
const output = processor.output;
const block = (voice, start, main, aux) => {
  for (let i = 0; i < n; ++i) {
    input[2 * i] = 0;
    input[2 * i + 1] = voice ? Math.round(Math.max(-1, Math.min(1, voice[start + i] || 0)) * 32767) : 0;
  }
  x.warps_process();
  if (main) {
    for (let i = 0; i < n; ++i) {
      main[start + i] = output[2 * i] / 32768;
      aux[start + i] = output[2 * i + 1] / 32768;
    }
  }
};
for (let i = 0; i < 0.5 * sampleRate; i += n) block(null, 0, null, null);

const voice = readWav(voicePath);
const main = new Float32Array(voice.length);
const aux = new Float32Array(voice.length);
const triggers = [];
const pitch = [];
const names = processor.names;
const diagnostics = processor.diagnostics;
let step = 0;
let high = false;
for (let i = 0; i + n <= voice.length; i += n) {
  block(voice, i, main, aux);
  if (Math.floor((i + n) / 256) > Math.floor(i / 256)) {
    x.warps_diagnostics();
    const voiced = diagnostics[names.indexOf('tracker_voiced')];
    const hz = diagnostics[names.indexOf('tracker_frequency')];
    const aperiodicity = diagnostics[names.indexOf('tracker_aperiodicity')];
    const more = extra.map((name) => ',' + diagnostics[names.indexOf(name)].toFixed(3)).join('');
    pitch.push(`${((i + n) / sampleRate).toFixed(3)},${voiced ? (12 * Math.log2(hz / 440) + 69).toFixed(2) : ''},${aperiodicity.toFixed(3)}${more}`);
  }
  for (let j = i; j < i + n; ++j) {
    const rising = aux[j] > 0.5 && !high;
    high = aux[j] > 0.5;
    if (rising) {
      step = (step + 1) % sequence.length;
      x.warps_set_level_1_cv(sequence[step] / 12);
      triggers.push([j / sampleRate, step]);
    }
  }
}

// A click: 3 ms of 2 kHz, decaying, at the voice's peak (click=ratio to
// the peak, default 1), over the voice at half its level.
let peak = 0;
for (const s of voice) peak = Math.max(peak, Math.abs(s));
const clickLevel = peak * Number(options.click || 1);
const clicks = voice.map((s) => 0.5 * s);
for (const [t] of triggers) {
  const start = Math.round(t * sampleRate);
  for (let k = 0; k < 0.003 * sampleRate && start + k < clicks.length; ++k) {
    clicks[start + k] += 0.5 * clickLevel * Math.sin(2 * Math.PI * 2000 * k / sampleRate) * Math.exp(-k / (0.001 * sampleRate));
  }
}
writeWav(`${prefix}_clicks.wav`, clicks, sampleRate);
writeWav(`${prefix}_sequence.wav`, main, sampleRate);
writeWav(`${prefix}_aux.wav`, aux, sampleRate);
fs.writeFileSync(`${prefix}_pitch.csv`, [['t,note,aperiodicity', ...extra].join(','), ...pitch].join('\n') + '\n');
fs.writeFileSync(`${prefix}_triggers.csv`, ['t,step', ...triggers.map(([t, s]) => `${t.toFixed(3)},${s}`)].join('\n') + '\n');
console.log(`${triggers.length} triggers in ${(voice.length / sampleRate).toFixed(1)} s`);
