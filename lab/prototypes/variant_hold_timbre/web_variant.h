// The hold+Timbre prototype's test controls (see patch.py).
#define VARIANT_TESTS "#Saw;saw to pulse=0;pulse width=0;hard sync=0;sub octave=0;#Swarm;swarm spread=0.2;swarm drift=0.2;swarm drift speed=0.5;swarm registers:unison,octaves,fifths;#Noise;noise density=1;noise bursts=0;noise colour=0.5;noise peak=0.5;#External carrier;external:as now,whitened;external drive=0;external fold=0;external octave down=0;external saw blend=0;#Every carrier;breath=0;glide=0;vibrato depth=0;vibrato rate=0.5;vibrato delay=0.3;jitter=0;shimmer=0;fry=0;sibilance=0.5;dispersion=0;tone=0.25;smear=0;#Syllables;syllable pitch (following):off,held;syllable pluck=0;carrier:as chosen,talking string;string decay=0.7;string brightness=0.9"
#define VARIANT_DIAGNOSTICS(X) \
  X(onsets, static_cast<float>(modulator.prototype_.onsets())) \
  X(string_db, 10.0f * log10f(modulator.prototype_.string_power() + 1e-12f)) \
  X(internal_gain, kInternalCarrierGain)
