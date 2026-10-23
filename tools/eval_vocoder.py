"""Measurements for vocoder renders.

Commands:
  vowels <wav...>           Envelope fidelity on the generated vowels
                            (render --modulator vowels): correlation with the
                            exact formant envelope, and F1/F2 peak errors.
  against <dry.wav> <wav...> Envelope fidelity against a dry modulator.
  silence <wav...>          Share of 20 ms frames below -50 dBFS RMS.

Envelopes are smoothed with a cepstral lifter, and a linear tilt (dB against
log-frequency) is removed before correlating, so a carrier's overall
brightness does not count as an envelope error.
"""
import sys
import wave

import numpy as np

# Must match kVowelFormants, kVowelBandwidths and kVowelGains in src/signals.h.
FORMANTS = [(800, 1150, 2900), (400, 1600, 2700), (270, 2300, 3000),
            (450, 800, 2830), (325, 700, 2530)]
BANDWIDTHS = (80, 90, 120)
GAINS = (1.0, 0.5, 0.25)
F_LO, F_HI = 150.0, 5000.0


def load(path):
    with wave.open(path) as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 2:
            raise ValueError(f'{path}: expected mono 16-bit')
        x = np.frombuffer(w.readframes(w.getnframes()), '<i2') / 32768.0
        return x, w.getframerate()


def smoothed_envelope_db(segment, sample_rate, lifter_s=0.003):
    n = len(segment)
    spectrum = np.abs(np.fft.rfft(segment * np.hanning(n))) + 1e-9
    cepstrum = np.fft.irfft(np.log(spectrum))
    cut = int(lifter_s * sample_rate)
    cepstrum[cut:n - cut] = 0.0
    envelope = np.fft.rfft(cepstrum).real * 20 / np.log(10)
    return np.fft.rfftfreq(n, 1.0 / sample_rate), envelope


def true_vowel_envelope_db(freqs, vowel, sample_rate):
    z = np.exp(-2j * np.pi * freqs / sample_rate)
    h = np.zeros_like(z)
    for fc, bw, g in zip(FORMANTS[vowel], BANDWIDTHS, GAINS):
        r = np.exp(-np.pi * bw / sample_rate)
        c1, c2 = 2 * r * np.cos(2 * np.pi * fc / sample_rate), -r * r
        h = h + g * (1 - r) / (1 - c1 * z - c2 * z * z)
    return 20 * np.log10(np.abs(h) + 1e-12)


def detrended_correlation(freqs, a, b):
    sel = (freqs >= F_LO) & (freqs <= F_HI)
    log_f = np.log2(freqs[sel])

    def detrend(v):
        return v - np.polyval(np.polyfit(log_f, v, 1), log_f)

    return np.corrcoef(detrend(a[sel]), detrend(b[sel]))[0, 1]


def peak_frequency(freqs, envelope, lo, hi):
    sel = (freqs >= lo) & (freqs <= hi)
    return freqs[sel][np.argmax(envelope[sel])]


def score_vowels(path):
    """Held part of each vowel, both 8 s cycles of the 16 s sequence."""
    x, sr = load(path)
    n = int(0.064 * sr)
    correlations, f1_errors, f2_errors = [], [], []
    for cycle_start in (0.0, 8.0):
        for v in range(5):
            for t in np.arange(0.25, 1.1, 0.1):
                i = int((cycle_start + 1.6 * v + t) * sr)
                if i + n > len(x):
                    continue
                freqs, env = smoothed_envelope_db(x[i:i + n], sr)
                truth = true_vowel_envelope_db(freqs, v, sr)
                correlations.append(detrended_correlation(freqs, env, truth))
                f1 = peak_frequency(freqs, env, 200, 1000)
                f2 = peak_frequency(freqs, env, max(f1 + 250, 600), 3200)
                f1_errors.append(abs(12 * np.log2(f1 / FORMANTS[v][0])))
                f2_errors.append(abs(12 * np.log2(f2 / FORMANTS[v][1])))
    return np.mean(correlations), np.median(f1_errors), np.median(f2_errors)


def score_against(dry_path, path):
    """Mean envelope correlation over 50 ms steps where the dry signal is not silent."""
    d, dsr = load(dry_path)
    x, sr = load(path)
    nd, nx = int(0.064 * dsr), int(0.064 * sr)
    duration = min(len(d) / dsr, len(x) / sr) - 0.07
    correlations = []
    for t in np.arange(0.0, duration, 0.05):
        seg_d = d[int(t * dsr):int(t * dsr) + nd]
        seg_x = x[int(t * sr):int(t * sr) + nx]
        if np.sqrt(np.mean(seg_d ** 2)) < 0.01:
            continue
        fd, ed = smoothed_envelope_db(seg_d, dsr)
        fx, ex = smoothed_envelope_db(seg_x, sr)
        correlations.append(detrended_correlation(fd, np.interp(fd, fx, ex), ed))
    return np.mean(correlations)


def silent_fraction(path, threshold_db=-50.0):
    x, sr = load(path)
    n = int(0.02 * sr)
    frames = x[:len(x) // n * n].reshape(-1, n)
    rms_db = 10 * np.log10(np.mean(frames ** 2, axis=1) + 1e-12)
    return np.mean(rms_db < threshold_db)


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    command, args = argv[1], argv[2:]
    if command == 'vowels':
        for path in args:
            r, e1, e2 = score_vowels(path)
            print(f'{path}: envelope r={r:.3f}  F1 err={e1:.1f} st  F2 err={e2:.1f} st')
    elif command == 'against':
        dry = args[0]
        for path in args[1:]:
            print(f'{path}: envelope r={score_against(dry, path):.3f}')
    elif command == 'silence':
        for path in args:
            print(f'{path}: silent {100 * silent_fraction(path):.1f}%')
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv)
