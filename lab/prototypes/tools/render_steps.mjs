// Steps a knob through evenly spaced positions in one run of the simulator,
// replaying the same stretch of the voice at each, and writes each position's
// window of output, end to end, as raw float32 (little-endian). With
// mode=sweep, plays the whole voice once instead, a knob (or, with
// sweeptest=N, test control N) moving from `from` to `to` over it.
//
//   node render_steps.mjs <build dir> <voice.wav, 16-bit mono 32 kHz> <out.f32> key=value...
//
// The build directory is tools/build_web.py's output (its worklet.js and
// warps.wasm). keys: pots=L1,L2,Algo,Timbre  carrier=N (CarrierShape)
//       follow=0|1  pot=3 (the stepped knob)  from=0 to=1 steps=241
//       positions=a,b,... (in place of from, to and steps)  start=seconds
//       (the voice's stretch)  settle=seconds window=seconds  tests=a,b,...
//       steptest=N:a,b,... (test control N's value at each step)
//       mode=sweep  sweeptest=N  csv=file:name,name (with mode=sweep: those
//       diagnostics, one row per state message)
// Used for the chords zone's Timbre (chords_timbre_check.py) and the vowel
// snap (variant_vowel_snap/check.py); see docs/design-history.md.
import fs from 'node:fs';
import vm from 'node:vm';

const [webDir, voicePath, outPath, ...rest] = process.argv.slice(2);
const o = Object.fromEntries(rest.map((a) => a.split('=')));
const sampleRate = 32000;

function readWav(file) {
  const b = fs.readFileSync(file);
  let offset = 12;
  while (b.toString('ascii', offset, offset + 4) !== 'data') offset += 8 + b.readUInt32LE(offset + 4);
  const n = b.readUInt32LE(offset + 4) / 2;
  const samples = new Float32Array(n);
  for (let i = 0; i < n; ++i) samples[i] = b.readInt16LE(offset + 8 + 2 * i) / 32768;
  return samples;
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
vm.runInNewContext(fs.readFileSync(`${webDir}/worklet.js`, 'utf8'), scope);
const processor = new Processor({processorOptions: {wasm: fs.readFileSync(`${webDir}/warps.wasm`)}});
const send = (m) => processor.port.onmessage({data: m});

const pots = (o.pots || '0.5,0.1875,0.5,0.5').split(',').map(Number);
pots.forEach((value, index) => send({type: 'pot', index, value}));
(o.tests ? o.tests.split(',') : []).forEach((value, index) => send({type: 'test', index, value: Number(value)}));
send({type: 'voice', samples: readWav(voicePath)});
while (!toWorklet.some((m) => m.type === 'ready' || m.type === 'error')) {
  await new Promise((resolve) => setTimeout(resolve, 10));
}
const error = toWorklet.find((m) => m.type === 'error');
if (error) throw new Error(error.message);
send({type: 'carrier', value: Number(o.carrier ?? 1)});
send({type: 'follow', value: Number(o.follow ?? 0)});

const block = () => {
  const channel = new Float32Array(128);
  processor.process([], [[channel]]);
  return channel;
};
const run = (seconds) => { for (let i = 0; i < seconds * sampleRate; i += 128) block(); };
run(0.3);
send({type: 'play', playing: true});

const pot = Number(o.pot ?? 3);
const from = Number(o.from ?? 0), to = Number(o.to ?? 1);
if (o.mode === 'sweep') {
  // The whole voice once, the knob moving from `from` to `to` over it.
  const voiceLength = readWav(voicePath).length;
  const out = new Float32Array(Math.floor(voiceLength / 128) * 128);
  // sweeptest=N: sweep test control N instead of a knob.
  send({type: 'seek', position: 0});
  toWorklet.length = 0;
  for (let i = 0; i < out.length; i += 128) {
    const value = from + (to - from) * i / out.length;
    if (o.sweeptest !== undefined) send({type: 'test', index: Number(o.sweeptest), value});
    else send({type: 'pot', index: pot, value});
    out.set(block(), i);
  }
  fs.writeFileSync(outPath, Buffer.from(out.buffer));
  console.log(`swept ${out.length} samples -> ${outPath}`);
  // csv=file:name,name: the chosen diagnostics, one row per state message.
  if (o.csv) {
    const [file, names] = o.csv.split(/:(?!\/)/);
    const columns = names.split(',');
    const rows = toWorklet.filter((m) => m.type === 'state')
        .map((m) => [m.position.toFixed(3), ...columns.map((c) => m.diagnostics[c])].join(','));
    fs.writeFileSync(file, ['t,' + columns.join(','), ...rows].join('\n') + '\n');
  }
  process.exit(0);
}
// positions=a,b,...: these knob positions instead of evenly spaced steps.
const positions = o.positions ? o.positions.split(',').map(Number) : null;
const steps = positions ? positions.length : Number(o.steps ?? 241);
const start = Math.round(Number(o.start ?? 0) * sampleRate);
const settle = Number(o.settle ?? 0.5), window = Number(o.window ?? 1.5);
const windowBlocks = Math.round(window * sampleRate / 128);
const out = new Float32Array(steps * windowBlocks * 128);
// steptest=N:a,b,...: test control N set to these values, one a step.
const stepTest = o.steptest ? o.steptest.split(':') : null;
for (let s = 0; s < steps; ++s) {
  if (stepTest) send({type: 'test', index: Number(stepTest[0]), value: Number(stepTest[1].split(',')[s])});
  send({type: 'pot', index: pot, value: positions ? positions[s] : from + (to - from) * s / (steps - 1)});
  send({type: 'seek', position: start});
  run(settle);
  for (let b = 0; b < windowBlocks; ++b) out.set(block(), (s * windowBlocks + b) * 128);
}
fs.writeFileSync(outPath, Buffer.from(out.buffer));
console.log(`${steps} positions x ${windowBlocks * 128} samples -> ${outPath}`);
