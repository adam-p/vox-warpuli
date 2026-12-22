// Renders the stored voice prototype in Node through its built page's worklet (after
// page.py), as raw float32 at 32 kHz, and its state 30 times a second as CSV.
//
//   node render.mjs BUILD OUT.f32 key=value...
//
// keys: seconds=N  pots=L1,L2,Algo,Timbre  tests=a,b,... (see patch.py)  carrier=N
//       follow=0|1  freeze=0|1  steps=HZ (triggers in input 1, as the page's sequencer)
//       input1=SOURCE  stopsteps=SECONDS  listen=main|aux  voice=FILE.wav (input 2, 16-bit mono
//       32 kHz; needs tests' second value 1)  at=SECONDS:TYPE:INDEX:VALUE (more than one,
//       separated by "/": a message at that time, TYPE pot, test, or freeze)
import fs from 'node:fs';
import vm from 'node:vm';

const [build, outPath, ...rest] = process.argv.slice(2);
const o = Object.fromEntries(rest.map((a) => a.split(/=(.*)/s).slice(0, 2)));
const sampleRate = 32000;
let Processor = null;
const states = [];
let ready = false;
vm.runInNewContext(fs.readFileSync(`${build}/worklet.js`, 'utf8'), {
  sampleRate, WebAssembly, Math, Int16Array, Float32Array, Uint8Array, String, Array,
  AudioWorkletProcessor: class {
    constructor() {
      this.port = {onmessage: null, postMessage: (m) => {
        if (m.type === 'error') throw new Error(m.message);
        if (m.type === 'ready') ready = true;
        if (m.type === 'state') states.push([time, m.diagnostics]);
      }};
    }
  },
  registerProcessor: (name, cls) => { Processor = cls; },
});
let time = 0;
const processor = new Processor({processorOptions: {wasm: fs.readFileSync(`${build}/warps.wasm`)}});
const send = (m) => processor.port.onmessage({data: m});
while (!ready) await new Promise((resolve) => setTimeout(resolve, 5));
const tests = (o.tests || '0,0,0,0,0,0.5').split(',').map(Number);
tests.forEach((value, index) => send({type: 'test', index, value}));
(o.pots || '0.35,0,0.0867,0').split(',').map(Number).forEach((value, index) => send({type: 'pot', index, value}));
send({type: 'carrier', value: Number(o.carrier ?? 1)});
send({type: 'follow', value: Number(o.follow ?? 0)});
send({type: 'freeze', value: Number(o.freeze ?? 0)});
send({type: 'listen', value: o.listen || 'main'});
if (o.steps || o.input1) send({type: 'input1', source: o.input1 || 'sequencer', volts: 5, hz: 110});
if (o.voice) {
  const b = fs.readFileSync(o.voice);
  let at = 12;
  while (b.toString('ascii', at, at + 4) !== 'data') at += 8 + b.readUInt32LE(at + 4);
  send({type: 'voice', samples: Float32Array.from({length: b.readUInt32LE(at + 4) / 2}, (_, i) => b.readInt16LE(at + 8 + 2 * i) / 32768)});
}
send({type: 'play', playing: true});
const events = (o.at ? o.at.split('/') : []).map((e) => e.split(':')).map(([t, type, index, value]) => ({t: Number(t), m: {type, index: Number(index), value: Number(value)}}));
const blocks = Math.round(Number(o.seconds ?? 10) * sampleRate / 128);
const out = new Float32Array(blocks * 128);
let step = 1.2;  // After the trigger input's hold-off at power-up.
for (let b = 0; b < blocks; ++b) {
  time = b * 128 / sampleRate;
  while (events.length && events[0].t <= time) send(events.shift().m);
  if (o.steps && time >= step && time < Number(o.stopsteps ?? 1e9)) {
    send({type: 'sequencer_step'});
    step += 1 / Number(o.steps);
  }
  processor.process([], [[out.subarray(b * 128, b * 128 + 128)]]);
}
fs.writeFileSync(outPath, Buffer.from(out.buffer));
const names = ['stored_syllable', 'stored_state', 'rings_stored', 'scan_frames', 'channel_scan_frames', 'scan_position',
  'channel_scan_position', 'tracker_voiced', 'tracked_note', 'modulator_noise', 'modulator_rms', 'freeze_switch'];
fs.writeFileSync(outPath.replace(/\.f32$/, '.csv'), ['t,' + names.join(','),
  ...states.map(([t, x]) => [t.toFixed(3), ...names.map((n) => Number(x[n].toFixed(4)))].join(','))].join('\n') + '\n');
