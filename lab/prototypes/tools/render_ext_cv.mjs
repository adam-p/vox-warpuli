// render_variant.mjs with button presses and a knob sweep.
//
//   node render_ext.mjs <warps.wasm> <voice.wav> <out.wav> <L1> <L2> <Algo> <Timbre>
//        [presses=N] [sweep=pot:from:to] [levels=out.csv] [tests=a,b,...]
//
// presses: taps of the button before the voice starts (from saw: 1 pulse,
// 2 noise, 3 external). sweep: knob `pot` (0-3) moves linearly over the
// render. levels: the output's RMS in dB and the knob's value, every 0.25 s.

import fs from 'node:fs';
import vm from 'node:vm';

const [wasmPath, voicePath, outPath, ...rest] = process.argv.slice(2);
const pots = rest.filter((a) => !a.includes('=')).map(Number);
const options = Object.fromEntries(rest.filter((a) => a.includes('=')).map((a) => a.split(/=(.*)/s).slice(0, 2)));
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
const send = (m) => processor.port.onmessage({data: m});
pots.forEach((value, index) => send({type: 'pot', index, value}));
// follow=1: the pitch follows the voice.
if (options.follow) send({type: 'follow', value: Number(options.follow)});
// carrier=N: a CarrierShape (0 external, 1 saw, 2 swarm, 3 noise).
if (options.carrier) send({type: 'carrier', value: Number(options.carrier)});
// listen=aux: render the Aux output instead of the main.
if (options.listen) send({type: 'listen', value: options.listen});
// gatemode=1: a gate in input 1 holds the freeze switch (else triggers toggle it); fmratio=N.
if (options.gatemode) send({type: 'freeze_on_gate', value: Number(options.gatemode)});
// wander=0: the freeze switch's Wander stopped (page only).
if (options.wander) send({type: 'wander', value: Number(options.wander)});
if (options.fmratio) send({type: 'fm_ratio', value: Number(options.fmratio)});
// input1=source:volts:hz: what is patched into input 1 (worklet.js).
if (options.input1) {
  const [source, volts, hz] = options.input1.split(':');
  send({type: 'input1', source, volts: Number(volts || 5), hz: Number(hz || 110)});
}
(options.tests ? options.tests.split(',') : []).forEach((value, index) => send({type: 'test', index, value: Number(value)}));
const voice = readWav(voicePath);
send({type: 'voice', samples: voice});
while (!toWorklet.some((m) => m.type === 'ready' || m.type === 'error')) {
  await new Promise((resolve) => setTimeout(resolve, 10));
}
const error = toWorklet.find((m) => m.type === 'error');
if (error) throw new Error(error.message);

// Silence while the button is tapped: 100 ms down, 100 ms up per tap.
const run = (seconds) => {
  for (let i = 0; i < seconds * sampleRate; i += 128) processor.process([], [[new Float32Array(128)]]);
};
run(0.2);
for (let n = 0; n < Number(options.presses || 0); ++n) {
  send({type: 'button', pressed: true}); run(0.1);
  send({type: 'button', pressed: false}); run(0.1);
}
// hold: one press held this many seconds, after the taps.
if (options.hold) {
  send({type: 'button', pressed: true}); run(Number(options.hold));
  send({type: 'button', pressed: false}); run(0.1);
}
send({type: 'play', playing: true});

const sweep = options.sweep ? options.sweep.split(':').map(Number) : null;
const out = new Float32Array(voice.length);
const diagRows = [];
const levels = [];
const window = sampleRate / 4;
for (let i = 0; i + 128 <= voice.length; i += 128) {
  let knob = null;
  // buttons=seconds:held seconds[,...]: the button pressed at that time.
  for (const [t, held] of (options.buttons ? options.buttons.split(',').map((a) => a.split(':').map(Number)) : [])) {
    if (i <= t * sampleRate && t * sampleRate < i + 128) send({type: 'button', pressed: true});
    if (i <= (t + held) * sampleRate && (t + held) * sampleRate < i + 128) send({type: 'button', pressed: false});
  }
  // cv=seconds:volts[,...]: the Algorithm CV at that time.
  for (const [t, volts] of (options.cv ? options.cv.split(",").map((a) => a.split(":").map(Number)) : [])) {
    if (i <= t * sampleRate && t * sampleRate < i + 128) send({type: "algorithm_cv", value: volts});
  }
  // freeze=seconds: the freeze switch on from that time.
  if (options.freeze && i <= Number(options.freeze) * sampleRate && Number(options.freeze) * sampleRate < i + 128) {
    send({type: 'freeze', value: 1});
  }
  // seq=volts,volts,...:steps a second: the Level 1 CV stepped through the list, looping.
  if (options.seq) {
    const [list, rate] = options.seq.split(':');
    const volts = list.split(',').map(Number);
    const stepSamples = sampleRate / Number(rate);
    if (i % stepSamples < 128 || i === 0) {
      const step = Math.floor(i / stepSamples);
      if (i - step * stepSamples < 128) send({type: 'level_1_cv', value: volts[step % volts.length]});
    }
  }
  // testat=seconds:index:value[,...]: a test control set at that time.
  for (const [t, index, value] of (options.testat ? options.testat.split(',').map((a) => a.split(':').map(Number)) : [])) {
    if (i <= t * sampleRate && t * sampleRate < i + 128) send({type: 'test', index, value});
  }
  // at=seconds:pot:value[,...]: a knob jumps at that time.
  for (const [t, pot, value] of (options.at ? options.at.split(',').map((a) => a.split(':').map(Number)) : [])) {
    if (i <= t * sampleRate && t * sampleRate < i + 128) send({type: 'pot', index: pot, value});
  }
  if (sweep) {
    // sweep=pot:from:to[:start seconds]: from that time to the end.
    const start = (sweep[3] || 0) * sampleRate;
    const x = Math.max(0, (i - start) / (voice.length - start));
    knob = sweep[1] + (sweep[2] - sweep[1]) * x;
    send({type: 'pot', index: sweep[0], value: knob});
  }
  const channel = new Float32Array(128);
  processor.process([], [[channel]]);
  out.set(channel, i);
  // diag=file:name,name,...: those diagnostics after every 128 samples.
  if (options.diag) {
    processor.exports.warps_diagnostics();
    const names = options.diag.split(/:(?!\/)/)[1].split(',');
    diagRows.push([(i / sampleRate).toFixed(4), ...names.map((n) => processor.diagnostics[processor.names.indexOf(n)])].join(','));
  }
  if ((i + 128) % window < 128) {
    const start = i + 128 - window;
    if (start >= 0) {
      let power = 0;
      for (let j = start; j < i + 128; ++j) power += out[j] * out[j];
      levels.push(`${((i + 128) / sampleRate).toFixed(2)},${(10 * Math.log10(power / window + 1e-12)).toFixed(1)},${knob ?? ''}`);
    }
  }
}
writeWav(outPath, out, sampleRate);
if (options.levels) fs.writeFileSync(options.levels, ['t,rms_db,knob', ...levels].join('\n') + '\n');
// csv=file:name,name: the chosen diagnostics, one row per state message.
if (options.diag) {
  const [file, names] = options.diag.split(/:(?!\/)/);
  fs.writeFileSync(file, ['t,' + names, ...diagRows].join('\n') + '\n');
}
if (options.csv) {
  const [file, names] = options.csv.split(/:(?!\/)/);
  const columns = names.split(',');
  const rows = toWorklet.filter((m) => m.type === 'state')
      .map((m) => [m.position.toFixed(3), ...columns.map((c) => m.diagnostics[c])].join(','));
  fs.writeFileSync(file, ['t,' + columns.join(','), ...rows].join('\n') + '\n');
}
