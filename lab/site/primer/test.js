const D = require('./dsp.js');
const { FS } = D;
const seg = (x, a, b) => D.rms(x.subarray(Math.round(a / 1000 * FS), Math.round(b / 1000 * FS)));
const dB = v => (20 * Math.log10(v + 1e-12)).toFixed(1);

let t = Date.now();
const talk = D.synthKeys(D.TALKER_KEYS, false);
console.log('talker len', talk.length / FS, 's', Date.now() - t, 'ms');
for (const [n, a, b] of [['I', 150, 300], ['s', 400, 490], ['ee', 560, 690], ['you', 870, 950], ['h', 1220, 1270], ['e', 1320, 1390], ['l', 1450, 1500], ['o', 1580, 1690], ['silence', 1100, 1180]])
  console.log(n.padEnd(8), dB(seg(talk, a, b)));

const sing = D.synthKeys(D.singerKeys(), true);
t = Date.now();
const yt = D.yinTrack(sing);
console.log('yin', Date.now() - t, 'ms');
const notes = [110, 123.47, 138.59, 146.83, 164.81, 138.59, 110];
for (let i = 0; i < 7; i++) {
  const mid = 80 + i * 480 + 300;
  const h = Math.floor(mid / 8);
  console.log('note', notes[i], 'tracked', yt.pitch[h].toFixed(1));
}
const ytt = D.yinTrack(talk);
let v = 0; for (const p of ytt.pitch) if (p > 0) v++;
console.log('talker voiced hops', v, '/', ytt.pitch.length, 'sample', Array.from(ytt.pitch.slice(15, 130)).map(p => Math.round(p)).join(' '));

for (const [name, src] of [['talk', talk], ['sing', sing]]) {
  const track = D.yinTrack(src).pitch;
  for (const kind of ['saw', 'swarm', 'noise']) {
    for (const mode of ['fixed', 'follow']) {
      const car = D.makeCarrier(kind, D.carrierFreq(src.length, mode, 48, track));
      t = Date.now();
      const o1 = D.lpcVocode(src, car, 20, 0);
      const t1 = Date.now() - t; t = Date.now();
      const o2 = D.channelVocode(src, car, 16, 30);
      const t2 = Date.now() - t;
      const bad = a => a.some(v => !Number.isFinite(v));
      console.log(name, kind, mode, 'lpc', t1, 'ms rms', dB(D.rms(o1)), bad(o1) ? 'NaN!' : '', '| chan', t2, 'ms rms', dB(D.rms(o2)), bad(o2) ? 'NaN!' : '');
    }
  }
}
// formant shift extremes
const car = D.makeCarrier('saw', D.carrierFreq(talk.length, 'fixed', 48, null));
for (const s of [-1, 1]) { const o = D.lpcVocode(talk, car, 20, s); console.log('shift', s, dB(D.rms(o)), o.some(v => !Number.isFinite(v))); }
// envelope tracking: ratio of vocoded segment level
const o = D.lpcVocode(talk, car, 20, 0);
for (const [n, a, b] of [['I', 150, 300], ['s', 400, 490], ['ee', 560, 690], ['silence', 1100, 1180], ['h', 1220, 1270]]) console.log('voc', n.padEnd(8), dB(seg(o, a, b)));

// frames: formants found
for (const vw of D.VOWELS) {
  const fr = D.makeFrame(vw.F, 120);
  const L = D.frameLpc(fr.raw, 10, true, false);
  const R = D.polyRoots(L.a, 10);
  const f = D.polesToFormants(R);
  console.log(vw.word.padEnd(6), vw.F.slice(0, 2).join('/'), '->', f.f1 && Math.round(f.f1.f), f.f2 && Math.round(f.f2.f));
}
t = Date.now();
const fr = D.makeFrame(D.VOWELS[0].F, 120);
const L48 = D.frameLpc(fr.raw, 48, true, true);
D.polyRoots(L48.a, 48);
console.log('order 48 roots', Date.now() - t, 'ms');
t = Date.now();
D.spectrogram(talk);
console.log('spectrogram', Date.now() - t, 'ms');

// Write WAVs for a look
const fs = require('fs');
function wav(path, x) {
  const b = Buffer.alloc(44 + x.length * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + x.length * 2, 4); b.write('WAVE', 8); b.write('fmt ', 12);
  b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22); b.writeUInt32LE(FS, 24); b.writeUInt32LE(FS * 2, 28);
  b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(x.length * 2, 40);
  for (let i = 0; i < x.length; i++) b.writeInt16LE(Math.max(-32767, Math.min(32767, Math.round(x[i] * 32767))), 44 + i * 2);
  fs.writeFileSync(path, b);
}
wav('talk.wav', talk); wav('sing.wav', sing); wav('voc.wav', D.levelMatch(o));
