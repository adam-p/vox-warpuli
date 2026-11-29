// ---- DSP (pure functions, no DOM) ----
const FS = 16000;
const TAU = Math.PI * 2;

function fft(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      let t = re[i]; re[i] = re[j]; re[j] = t;
      t = im[i]; im[i] = im[j]; im[j] = t;
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = -TAU / len, wr = Math.cos(ang), wi = Math.sin(ang), half = len >> 1;
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let j = 0; j < half; j++) {
        const p = i + j, q = p + half;
        const br = re[q] * cr - im[q] * ci, bi = re[q] * ci + im[q] * cr;
        re[q] = re[p] - br; im[q] = im[p] - bi;
        re[p] += br; im[p] += bi;
        const ncr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = ncr;
      }
    }
  }
}

function hann(N) {
  const w = new Float64Array(N);
  for (let n = 0; n < N; n++) w[n] = 0.5 - 0.5 * Math.cos(TAU * n / (N - 1));
  return w;
}

// Gaussian lag window, the same shape the firmware uses (80 Hz wide).
function lagWindow(p, hz) {
  const w = new Float64Array(p + 1);
  for (let i = 0; i <= p; i++) { const x = TAU * hz * i / FS; w[i] = Math.exp(-0.5 * x * x); }
  return w;
}

function autocorr(x, p, lagw) {
  const N = x.length, r = new Float64Array(p + 1);
  for (let k = 0; k <= p; k++) {
    let s = 0;
    for (let n = k; n < N; n++) s += x[n] * x[n - k];
    r[k] = s / N * (lagw ? lagw[k] : 1);
  }
  r[0] *= 1 + 1e-9;
  return r;
}

// Prediction x^[n] = sum a[j] x[n-j]; A(z) = 1 - sum a[j] z^-j.
function levinson(r, p) {
  const a = new Float64Array(p + 1), k = new Float64Array(p + 1), tmp = new Float64Array(p + 1);
  let E = r[0];
  if (!(E > 1e-14)) return { a, k, E: 0 };
  for (let i = 1; i <= p; i++) {
    let acc = r[i];
    for (let j = 1; j < i; j++) acc -= a[j] * r[i - j];
    let ki = acc / E;
    if (ki > 0.9999) ki = 0.9999; else if (ki < -0.9999) ki = -0.9999;
    tmp.set(a);
    a[i] = ki;
    for (let j = 1; j < i; j++) a[j] = tmp[j] - ki * tmp[i - j];
    E *= 1 - ki * ki;
    k[i] = ki;
  }
  return { a, k, E };
}

function kToA(k, p, a, tmp) {
  a.fill(0);
  for (let i = 1; i <= p; i++) {
    tmp.set(a);
    a[i] = k[i];
    for (let j = 1; j < i; j++) a[j] = tmp[j] - k[i] * tmp[i - j];
  }
}

// |A(e^jw)|^2 at frequency f.
function aMag2(a, p, f) {
  const w = TAU * f / FS;
  let re = 1, im = 0;
  for (let j = 1; j <= p; j++) { re -= a[j] * Math.cos(w * j); im += a[j] * Math.sin(w * j); }
  return re * re + im * im;
}

// Klatt's two-pole resonator, unity gain at DC.
class Reso {
  constructor() { this.y1 = 0; this.y2 = 0; this.A = 1; this.B = 0; this.C = 0; }
  set(f, bw) {
    const T = 1 / FS;
    this.C = -Math.exp(-TAU * bw * T);
    this.B = 2 * Math.exp(-Math.PI * bw * T) * Math.cos(TAU * f * T);
    this.A = 1 - this.B - this.C;
  }
  tick(x) {
    const y = this.A * x + this.B * this.y1 + this.C * this.y2;
    this.y2 = this.y1; this.y1 = y;
    return y;
  }
}
function resoMag(F, bw, f) {
  const T = 1 / FS;
  const C = -Math.exp(-TAU * bw * T), B = 2 * Math.exp(-Math.PI * bw * T) * Math.cos(TAU * F * T), A = 1 - B - C;
  const w = TAU * f / FS;
  const re = 1 - B * Math.cos(w) - C * Math.cos(2 * w), im = B * Math.sin(w) + C * Math.sin(2 * w);
  return Math.abs(A) / Math.hypot(re, im);
}

// Peterson & Barney (1952), average adult male formants.
const VOWELS = [
  { word: 'heed', ipa: 'i', F: [270, 2290, 3010] },
  { word: 'hid', ipa: 'ɪ', F: [390, 1990, 2550] },
  { word: 'head', ipa: 'ɛ', F: [530, 1840, 2480] },
  { word: 'had', ipa: 'æ', F: [660, 1720, 2410] },
  { word: 'hod', ipa: 'ɑ', F: [730, 1090, 2440] },
  { word: 'hawed', ipa: 'ɔ', F: [570, 840, 2410] },
  { word: 'hood', ipa: 'ʊ', F: [440, 1020, 2240] },
  { word: "who'd", ipa: 'u', F: [300, 870, 2240] },
  { word: 'hud', ipa: 'ʌ', F: [640, 1190, 2390] },
  { word: 'heard', ipa: 'ɝ', F: [490, 1350, 1690] },
];

const FRAME_BW = [80, 100, 140, 250];
const TILT = 0.97;
const FRAME_N = 384; // 24 ms at 16 kHz, the firmware's window length.

// One analysis window of a steady vowel: an impulse train (every harmonic
// equal) through a -6 dB/octave tilt and four formant resonators.
function makeFrame(F, f0) {
  const P = Math.max(2, Math.round(FS / f0));
  const FF = [F[0], F[1], F[2], 3500];
  const res = FF.map((f, i) => { const r = new Reso(); r.set(f, FRAME_BW[i]); return r; });
  const L = 3072, x = new Float64Array(L);
  let t = 0;
  for (let n = 0; n < L; n++) {
    t = (n % P === 0 ? 1 : 0) + TILT * t;
    let y = t;
    for (const r of res) y = r.tick(y);
    x[n] = y;
  }
  return { raw: x.slice(L - FRAME_N - 1), f0: FS / P, F: FF };
}
function frameTrueDb(fr, f) {
  const w = TAU * f / FS;
  let m = 1 / Math.hypot(1 - TILT * Math.cos(w), TILT * Math.sin(w));
  for (let i = 0; i < 4; i++) m *= resoMag(fr.F[i], FRAME_BW[i], f);
  return 20 * Math.log10(m);
}
// Power spectrum (dB) of the Hann-windowed frame, 1024-point FFT.
function frameSpectrum(raw) {
  const N = 1024, re = new Float64Array(N), im = new Float64Array(N), w = hann(FRAME_N);
  for (let n = 0; n < FRAME_N; n++) re[n] = raw[n + 1] * w[n];
  fft(re, im);
  const db = new Float64Array(N / 2 + 1), pw = new Float64Array(N / 2 + 1);
  for (let i = 0; i <= N / 2; i++) { pw[i] = re[i] * re[i] + im[i] * im[i]; db[i] = 10 * Math.log10(pw[i] + 1e-20); }
  return { db, pw, binHz: FS / N };
}
// LPC of the frame. Returns a, k, E and the analyzed signal (for the residual).
function frameLpc(raw, order, preemph, lag) {
  const x = new Float64Array(FRAME_N), w = hann(FRAME_N);
  for (let n = 0; n < FRAME_N; n++) x[n] = preemph ? raw[n + 1] - 0.95 * raw[n] : raw[n + 1];
  const xw = x.map((v, n) => v * w[n]);
  const r = autocorr(xw, order, lag ? lagWindow(order, 80) : null);
  const L = levinson(r, order);
  const res = new Float64Array(FRAME_N);
  for (let n = 0; n < FRAME_N; n++) {
    let e = x[n];
    for (let j = 1; j <= order && j <= n; j++) e -= L.a[j] * x[n - j];
    res[n] = e;
  }
  return { ...L, x, res };
}
function lpcDb(L, order, f, preemph) {
  let p = L.E / aMag2(L.a, order, f);
  if (preemph) { const w = TAU * f / FS; p /= (1 - 0.95 * Math.cos(w)) ** 2 + (0.95 * Math.sin(w)) ** 2; }
  return 10 * Math.log10(p + 1e-30);
}

// Durand-Kerner roots of z^p - a1 z^(p-1) - ... - ap.
function polyRoots(a, p) {
  const c = [1];
  for (let j = 1; j <= p; j++) c.push(-a[j]);
  const R = [];
  for (let i = 0; i < p; i++) { const ang = TAU * (i + 0.25) / p + 0.4; R.push([0.9 * Math.cos(ang), 0.9 * Math.sin(ang)]); }
  for (let it = 0; it < 600; it++) {
    let maxd = 0;
    for (let i = 0; i < p; i++) {
      const zr = R[i][0], zi = R[i][1];
      let pr = 1, pi = 0;
      for (let j = 1; j <= p; j++) { const nr = pr * zr - pi * zi + c[j]; pi = pr * zi + pi * zr; pr = nr; }
      let dr = 1, di = 0;
      for (let j = 0; j < p; j++) {
        if (j === i) continue;
        const er = zr - R[j][0], ei = zi - R[j][1];
        const nr = dr * er - di * ei; di = dr * ei + di * er; dr = nr;
      }
      const den = dr * dr + di * di;
      if (!(den > 1e-300)) continue;
      const qr = (pr * dr + pi * di) / den, qi = (pi * dr - pr * di) / den;
      R[i] = [zr - qr, zi - qi];
      maxd = Math.max(maxd, Math.abs(qr) + Math.abs(qi));
    }
    if (maxd < 1e-12) break;
  }
  return R;
}
// Poles as resonances, and F1/F2 picked the way the formant filter picks them.
function polesToFormants(R) {
  const res = [];
  for (const [re, im] of R) {
    if (im <= 1e-9) continue;
    const r = Math.hypot(re, im);
    res.push({ re, im, f: Math.atan2(im, re) * FS / TAU, bw: -Math.log(Math.min(r, 0.999999)) * FS / Math.PI });
  }
  res.sort((p, q) => p.f - q.f);
  const narrow = res.filter(q => q.bw < 500);
  const f1 = narrow.find(q => q.f >= 200 && q.f <= 1100) || null;
  const f2 = f1 ? (narrow.find(q => q.f > f1.f + 1 && q.f <= 3200) || null) : null;
  return { res, f1, f2 };
}

// ---- Glottal source and a crude formant-synthesis talker ----
function rosenberg(p) {
  if (p < 0.4) return 0.5 * (1 - Math.cos(Math.PI * p / 0.4));
  if (p < 0.56) return Math.cos(Math.PI * (p - 0.4) / 0.32);
  return 0;
}
function rng(seed) { let s = seed >>> 0; return () => { s = (s * 1664525 + 1013904223) >>> 0; return s / 4294967296; }; }

// keys: [ms, F1, F2, F3, voicing, aspiration, frication, frication Hz, f0]
function synthKeys(keys, vibrato) {
  const L = Math.round(keys[keys.length - 1][0] / 1000 * FS);
  const out = new Float32Array(L);
  const casc = [new Reso(), new Reso(), new Reso(), new Reso()];
  const fric = new Reso();
  const rnd = rng(7);
  let ki = 0, phase = 0, gPrev = 0, jit = 0;
  const v = new Array(9);
  for (let n = 0; n < L; n++) {
    const ms = n / FS * 1000;
    while (ki < keys.length - 2 && keys[ki + 1][0] <= ms) ki++;
    const A = keys[ki], B = keys[ki + 1];
    const t = Math.min(1, Math.max(0, (ms - A[0]) / Math.max(1e-6, B[0] - A[0])));
    for (let i = 1; i < 9; i++) v[i] = A[i] + (B[i] - A[i]) * t;
    if ((n & 7) === 0) {
      casc[0].set(v[1], 70); casc[1].set(v[2], 90); casc[2].set(v[3], 130); casc[3].set(3500, 250);
      fric.set(v[7], v[7] * 0.35);
    }
    jit += (rnd() - 0.5) * 0.02; jit *= 0.995;
    const f0 = v[8] * (1 + 0.004 * jit + (vibrato ? 0.012 * Math.sin(TAU * 5.2 * n / FS) : 0));
    phase += f0 / FS; if (phase >= 1) phase -= 1;
    const g = rosenberg(phase), dg = g - gPrev; gPrev = g;
    const noise = (rnd() - 0.5) * 2;
    let x = dg * v[4] * 6 + noise * v[5] * 0.25;
    for (const r of casc) x = r.tick(x);
    x += fric.tick(noise * v[6]) * 0.17;
    out[n] = x;
  }
  normalizePeak(out, 0.9);
  return out;
}
const TALKER_KEYS = [
  [0, 700, 1200, 2500, 0, 0, 0, 5500, 125],
  [90, 720, 1150, 2500, 0, 0, 0, 5500, 125],
  [125, 740, 1180, 2500, 1, 0, 0, 5500, 128],
  [210, 720, 1250, 2500, 1, 0, 0, 5500, 135],
  [330, 340, 2100, 2700, 0.9, 0, 0, 5500, 142],
  [355, 300, 2150, 2800, 0, 0, 0.3, 5500, 142],
  [385, 300, 2150, 2800, 0, 0, 1, 5500, 142],
  [500, 300, 2200, 2900, 0, 0, 1, 5500, 145],
  [530, 280, 2250, 2950, 1, 0, 0.1, 5500, 148],
  [545, 280, 2250, 2950, 1, 0, 0, 5500, 148],
  [700, 280, 2250, 2950, 1, 0, 0, 5500, 135],
  [860, 320, 900, 2300, 1, 0, 0, 5500, 115],
  [960, 310, 870, 2250, 0.9, 0, 0, 5500, 105],
  [1030, 310, 870, 2250, 0, 0, 0, 5500, 100],
  [1200, 530, 1840, 2480, 0, 0, 0, 5500, 150],
  [1215, 530, 1840, 2480, 0, 0.9, 0, 5500, 150],
  [1280, 530, 1840, 2480, 0, 0.9, 0, 5500, 150],
  [1310, 530, 1840, 2480, 1, 0.1, 0, 5500, 152],
  [1400, 500, 1800, 2500, 1, 0, 0, 5500, 146],
  [1440, 360, 1100, 2600, 0.7, 0, 0, 5500, 140],
  [1500, 360, 1000, 2600, 0.7, 0, 0, 5500, 135],
  [1560, 570, 900, 2410, 1, 0, 0, 5500, 130],
  [1700, 500, 880, 2400, 1, 0, 0, 5500, 120],
  [1820, 330, 850, 2300, 0.8, 0, 0, 5500, 110],
  [1900, 330, 850, 2300, 0, 0, 0, 5500, 105],
  [2150, 330, 850, 2300, 0, 0, 0, 5500, 105],
];
function singerKeys() {
  const seq = [['hod', 110], ['head', 123.47], ['heed', 138.59], ['hawed', 146.83], ["who'd", 164.81], ['hod', 138.59], ['heed', 110]];
  const k = [];
  const F = w => VOWELS.find(v => v.word === w).F;
  let t = 80;
  const f0 = seq[0];
  k.push([0, ...F(f0[0]), 0, 0, 0, 5500, f0[1]]);
  k.push([t, ...F(f0[0]), 0, 0, 0, 5500, f0[1]]);
  k.push([t + 40, ...F(f0[0]), 1, 0, 0, 5500, f0[1]]);
  for (let i = 0; i < seq.length; i++) {
    const [w, hz] = seq[i];
    if (i > 0) k.push([t + 70, ...F(w), 1, 0, 0, 5500, hz]);
    t += 480;
    k.push([t, ...F(w), 1, 0, 0, 5500, hz]);
  }
  k.push([t + 80, ...F(seq[seq.length - 1][0]), 0, 0, 0, 5500, 110]);
  k.push([t + 250, ...F(seq[seq.length - 1][0]), 0, 0, 0, 5500, 110]);
  return k;
}

function normalizePeak(x, target) {
  let m = 0;
  for (let i = 0; i < x.length; i++) m = Math.max(m, Math.abs(x[i]));
  if (m > 0) { const g = target / m; for (let i = 0; i < x.length; i++) x[i] *= g; }
  return x;
}
function rms(x) { let s = 0; for (let i = 0; i < x.length; i++) s += x[i] * x[i]; return Math.sqrt(s / Math.max(1, x.length)); }
// Same loudness for everything played, so comparisons are fair.
function levelMatch(x) {
  const r = rms(x);
  if (r > 0) { const g = 0.12 / r; for (let i = 0; i < x.length; i++) x[i] *= g; }
  let m = 0;
  for (let i = 0; i < x.length; i++) m = Math.max(m, Math.abs(x[i]));
  if (m > 0.98) normalizePeak(x, 0.98);
  return x;
}

// ---- Biquads ----
function bandpassCoefs(fc, Q) {
  const w = TAU * fc / FS, al = Math.sin(w) / (2 * Q), a0 = 1 + al;
  return [al / a0, 0, -al / a0, -2 * Math.cos(w) / a0, (1 - al) / a0];
}
function lowpassCoefs(fc, Q) {
  const w = TAU * fc / FS, al = Math.sin(w) / (2 * Q), c = Math.cos(w), a0 = 1 + al;
  return [(1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0, -2 * c / a0, (1 - al) / a0];
}
function biquad(x, c, out) {
  const [b0, b1, b2, a1, a2] = c;
  let x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  out = out || new Float32Array(x.length);
  for (let n = 0; n < x.length; n++) {
    const xn = x[n], y = b0 * xn + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = xn; y2 = y1; y1 = y;
    out[n] = y;
  }
  return out;
}

// ---- YIN pitch tracker (as the firmware: 8 kHz, 32 ms window, 60-1000 Hz, threshold 0.12) ----
const YIN = { fs: FS / 2, W: 256, minLag: 8, maxLag: 133, thr: 0.12, hop16: 128 };
function decimate2(x) {
  const c = lowpassCoefs(1000, 0.707);
  const y = biquad(biquad(x, c), c);
  const d = new Float32Array(x.length >> 1);
  for (let i = 0; i < d.length; i++) d[i] = y[2 * i];
  return d;
}
function yinCmnd(xd, end) {
  const { W, maxLag } = YIN, d = new Float64Array(maxLag + 1), c = new Float64Array(maxLag + 1);
  const s0 = end - W;
  for (let tau = 1; tau <= maxLag; tau++) {
    let s = 0;
    for (let j = s0; j < end; j++) { const v = xd[j] - xd[j - tau]; s += v * v; }
    d[tau] = s;
  }
  c[0] = 1;
  let run = 0;
  for (let tau = 1; tau <= maxLag; tau++) { run += d[tau]; c[tau] = run > 0 ? d[tau] * tau / run : 1; }
  return c;
}
function yinPick(c) {
  const { minLag, maxLag, thr } = YIN;
  for (let tau = minLag; tau < maxLag; tau++) {
    if (c[tau] < thr) {
      while (tau + 1 < maxLag && c[tau + 1] < c[tau]) tau++;
      const a = c[tau - 1], b = c[tau], d = c[tau + 1], den = a - 2 * b + d;
      const off = den !== 0 ? 0.5 * (a - d) / den : 0;
      return { tau: tau + Math.max(-0.5, Math.min(0.5, off)), at: tau };
    }
  }
  return null;
}
function yinTrack(x) {
  const xd = decimate2(x);
  const hops = Math.floor(x.length / YIN.hop16), pitch = new Float32Array(hops);
  for (let h = 0; h < hops; h++) {
    const end = (h + 1) * (YIN.hop16 >> 1);
    if (end - YIN.W - YIN.maxLag < 0 || end > xd.length) continue;
    let p = 0;
    for (let j = end - YIN.W; j < end; j++) p += xd[j] * xd[j];
    if (p / YIN.W < 1e-5) continue;
    const pick = yinPick(yinCmnd(xd, end));
    if (pick) pitch[h] = YIN.fs / pick.tau;
  }
  return { pitch, xd };
}

// ---- Carriers ----
function polyblep(t, dt) {
  if (t < dt) { t /= dt; return t + t - t * t - 1; }
  if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
  return 0;
}
// freq: Float32Array of Hz per sample.
function makeCarrier(kind, freq) {
  const L = freq.length, out = new Float32Array(L), rnd = rng(11);
  if (kind === 'noise') {
    for (let n = 0; n < L; n++) out[n] = (rnd() - 0.5) * 3.4641;
    return out;
  }
  const cents = kind === 'swarm' ? [-21, -14, -7, 0, 7, 14, 21] : [0];
  const V = cents.map((c, i) => ({ c, ph: rnd(), drift: 0, target: 0, left: 0 }));
  for (let n = 0; n < L; n++) {
    let s = 0;
    for (const v of V) {
      if (kind === 'swarm') {
        if (--v.left <= 0) { v.target = (rnd() - 0.5) * 16; v.left = Math.round((0.1 + 0.3 * rnd()) * FS); }
        v.drift += (v.target - v.drift) * 0.0008;
      }
      const dt = freq[n] * Math.pow(2, (v.c + v.drift) / 1200) / FS;
      v.ph += dt; if (v.ph >= 1) v.ph -= 1;
      s += 2 * v.ph - 1 - polyblep(v.ph, dt);
    }
    out[n] = s / Math.sqrt(V.length);
  }
  return out;
}
// Per-sample carrier pitch: a fixed note, or the tracked pitch (held through
// unvoiced hops, glided over about 20 ms).
function carrierFreq(L, mode, note, track) {
  const f = new Float32Array(L);
  if (mode !== 'follow') { f.fill(440 * Math.pow(2, (note - 69) / 12)); return f; }
  let last = 0;
  for (const p of track) if (p > 0) { last = p; break; }
  if (!last) last = 130.81;
  let cur = last;
  const a = 1 - Math.exp(-1 / (0.02 * FS));
  for (let n = 0; n < L; n++) {
    const h = Math.min(track.length - 1, Math.floor(n / YIN.hop16));
    if (track[h] > 0) last = track[h];
    cur += (last - cur) * a;
    f[n] = cur;
  }
  return f;
}

// ---- LPC vocoder: the 🟩 vocoder in miniature ----
// The modulator's envelope every 8 ms hop from a 24 ms window (pre-emphasis,
// 80 Hz lag window, Levinson-Durbin), the carrier whitened by its own order-4
// LPC, unvoiced frames (zero-crossing rate) blended to noise, reflection
// coefficients interpolated across the hop, then de-emphasis.
function lpcVocode(mod, car, order, shiftOct) {
  const HOP = 128, WIN = FRAME_N, L = Math.min(mod.length, car.length);
  const scale = Math.pow(2, shiftOct);
  const me = new Float32Array(L), ce = new Float32Array(L);
  for (let n = 1; n < L; n++) { me[n] = mod[n] - 0.95 * mod[n - 1]; ce[n] = car[n] - 0.95 * car[n - 1]; }
  const w = hann(WIN), lag = lagWindow(order, 80), lag4 = lagWindow(4, 80);
  const hops = Math.ceil(L / HOP);
  const frames = [];
  const buf = new Float64Array(WIN);
  for (let h = 0; h < hops; h++) {
    const end = Math.min(L, (h + 1) * HOP) - 1;
    for (let i = 0; i < WIN; i++) {
      const pos = end - (WIN - 1 - i) * scale;
      const i0 = Math.floor(pos), fr = pos - i0;
      const a = i0 >= 0 && i0 < L ? me[i0] : 0, b = i0 + 1 >= 0 && i0 + 1 < L ? me[i0 + 1] : 0;
      buf[i] = (a + (b - a) * fr) * w[i];
    }
    const Lm = levinson(autocorr(buf, order, lag), order);
    let zc = 0;
    for (let i = Math.max(1, end - WIN + 1); i <= end; i++) if ((mod[i] >= 0) !== (mod[i - 1] >= 0)) zc++;
    const noise = Math.max(0, Math.min(1, (zc / WIN - 0.3) / 0.3));
    for (let i = 0; i < WIN; i++) { const j = end - WIN + 1 + i; buf[i] = j >= 0 ? ce[j] * w[i] : 0; }
    const Lc = levinson(autocorr(buf, 4, lag4), 4);
    frames.push({ k: Lm.k, g: Math.sqrt(Math.max(0, Lm.E)), noise, ca: Lc.a });
  }
  const out = new Float32Array(L), y = new Float64Array(order + 1), a = new Float64Array(order + 1), tmp = new Float64Array(order + 1);
  const kk = new Float64Array(order + 1), cx = new Float64Array(5);
  const rnd = rng(3);
  let resPow = 1e-4, de = 0;
  const pa = 1 - Math.exp(-1 / (0.02 * FS));
  const empty = { k: new Float64Array(order + 1), g: 0, noise: 0, ca: new Float64Array(5) };
  for (let n = 0; n < L; n++) {
    const h = Math.floor(n / HOP), pos = n % HOP;
    const cur = h >= 1 ? frames[h - 1] : empty, prev = h >= 2 ? frames[h - 2] : empty;
    if ((pos & 15) === 0) {
      const t = (pos + 16) / HOP;
      for (let i = 1; i <= order; i++) kk[i] = prev.k[i] + (cur.k[i] - prev.k[i]) * t;
      kToA(kk, order, a, tmp);
    }
    const t = (pos + 1) / HOP;
    const g = prev.g + (cur.g - prev.g) * t, nz = prev.noise + (cur.noise - prev.noise) * t;
    for (let j = 4; j > 0; j--) cx[j] = cx[j - 1];
    cx[0] = ce[n];
    let wc = cx[0];
    for (let j = 1; j <= 4; j++) wc -= cur.ca[j] * cx[j];
    resPow += (wc * wc - resPow) * pa;
    const ex = Math.sqrt(1 - nz) * wc / Math.sqrt(resPow + 1e-12) + Math.sqrt(nz) * (rnd() - 0.5) * 3.4641;
    let s = g * ex;
    for (let j = 1; j <= order; j++) s += a[j] * y[j];
    for (let j = order; j > 1; j--) y[j] = y[j - 1];
    y[1] = s;
    de = s + 0.95 * de;
    out[n] = de;
  }
  return out;
}

// ---- Channel vocoder: the 🟧 channel vocoder in miniature ----
function bandEdges(bands, lo, hi) {
  const e = [];
  for (let i = 0; i <= bands; i++) e.push(lo * Math.pow(hi / lo, i / bands));
  return e;
}
function channelVocode(mod, car, bands, releaseMs) {
  const L = Math.min(mod.length, car.length), out = new Float32Array(L);
  const e = bandEdges(bands, 120, 7000);
  const att = 1 - Math.exp(-1 / (0.002 * FS)), rel = 1 - Math.exp(-1 / (releaseMs / 1000 * FS));
  const catt = 1 - Math.exp(-1 / (0.005 * FS)), crel = 1 - Math.exp(-1 / (0.05 * FS));
  const floor = rms(car) * 0.01 + 1e-9;
  const mb = new Float32Array(L), cb = new Float32Array(L), t1 = new Float32Array(L);
  for (let b = 0; b < bands; b++) {
    const fc = Math.sqrt(e[b] * e[b + 1]), Q = fc / (e[b + 1] - e[b]);
    const c = bandpassCoefs(fc, Q);
    biquad(biquad(mod, c, t1), c, mb);
    biquad(biquad(car, c, t1), c, cb);
    let me = 0, ceEnv = 0;
    for (let n = 0; n < L; n++) {
      const m = Math.abs(mb[n]); me += (m - me) * (m > me ? att : rel);
      const cc = Math.abs(cb[n]); ceEnv += (cc - ceEnv) * (cc > ceEnv ? catt : crel);
      out[n] += cb[n] / Math.max(ceEnv, floor) * me;
    }
  }
  return out;
}

// ---- Spectrogram: 512-point FFT every 4 ms, 0-5 kHz ----
function spectrogram(x) {
  const N = 512, hop = 64, rows = Math.round(5000 / (FS / N));
  const cols = Math.max(1, Math.floor((x.length - N) / hop) + 1);
  const db = new Float32Array(cols * rows), w = hann(N), re = new Float64Array(N), im = new Float64Array(N);
  let max = -200;
  for (let c = 0; c < cols; c++) {
    re.fill(0); im.fill(0);
    for (let n = 0; n < N; n++) { const v = x[c * hop + n]; re[n] = (v || 0) * w[n]; }
    fft(re, im);
    for (let r = 0; r < rows; r++) {
      const v = 10 * Math.log10(re[r] * re[r] + im[r] * im[r] + 1e-12);
      db[c * rows + r] = v;
      if (v > max) max = v;
    }
  }
  return { db, cols, rows, max, hopSec: hop / FS, winSec: N / FS };
}

if (typeof module !== 'undefined') module.exports = { FS, VOWELS, makeFrame, frameTrueDb, frameSpectrum, frameLpc, lpcDb, polyRoots, polesToFormants, synthKeys, TALKER_KEYS, singerKeys, yinTrack, yinCmnd, yinPick, makeCarrier, carrierFreq, lpcVocode, channelVocode, spectrogram, rms, levelMatch, YIN };
