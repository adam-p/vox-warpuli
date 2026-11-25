// Renders a voice through web/worklet.js and build/web/warps.wasm in Node,
// with a stand-in for the AudioWorklet global scope, to check the browser
// build without a browser. Writes the output as mono 16-bit.
//
//   node web/render.mjs <voice.wav, 16-bit mono 32 kHz> <out.wav> <rate>
//                       <Level 1> <Level 2> <Algorithm> <Timbre>

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const [voicePath, outPath, rate, ...pots] = process.argv.slice(2);
const sampleRate = Number(rate);

function readWav(file) {
  const b = fs.readFileSync(file);
  let offset = 12;
  while (b.toString('ascii', offset, offset + 4) !== 'data') {
    offset += 8 + b.readUInt32LE(offset + 4);
  }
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
    constructor() {
      this.port = {postMessage: (m) => toWorklet.push(m), onmessage: null};
    }
  },
  registerProcessor: (name, cls) => { Processor = cls; },
  WebAssembly, Math, Int16Array, Float32Array, Uint8Array, String, Array,
};
vm.runInNewContext(fs.readFileSync(path.join(here, 'worklet.js'), 'utf8'), scope);

const wasm = fs.readFileSync(path.join(here, '..', 'build', 'web', 'warps.wasm'));
const processor = new Processor({processorOptions: {wasm}});
const send = (m) => processor.port.onmessage({data: m});
pots.forEach((value, index) => send({type: 'pot', index, value: Number(value)}));
const voice = readWav(voicePath);
send({type: 'voice', samples: voice});
send({type: 'play', playing: true});
while (!toWorklet.some((m) => m.type === 'ready' || m.type === 'error')) {
  await new Promise((resolve) => setTimeout(resolve, 10));
}
const error = toWorklet.find((m) => m.type === 'error');
if (error) throw new Error(error.message);

const length = Math.floor(voice.length * sampleRate / 32000);
const out = new Float32Array(length);
const quantum = 128;
for (let i = 0; i + quantum <= length; i += quantum) {
  const channel = new Float32Array(quantum);
  processor.process([], [[channel]]);
  out.set(channel, i);
}
writeWav(outPath, out, sampleRate);
const states = toWorklet.filter((m) => m.type === 'state');
const last = states[states.length - 1];
const hex = (v) => v.toString(16).padStart(6, '0');
console.log(`main LED ${hex(last.diagnostics.main_led)}, oscillator LED ${hex(last.diagnostics.osc_led)}`);
