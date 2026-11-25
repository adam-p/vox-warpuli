// The Timbre packages prototype's test controls (see patch.py).
#define VARIANT_TESTS "#Timbre packages;counter-clockwise package:as now,rough,sub,hum;clockwise package:as now,rough,sub,hum;zone effect:replaced,kept;#Rough;rough breath=0.5;rough shimmer=0.6;rough jitter=0.8;rough fry=0.3;#Sub;sub fry=0.5;sub octave under=0.6;#Hum;hum smear=0.4;hum fry=0.2"
#define VARIANT_DIAGNOSTICS(X) \
  X(onsets, static_cast<float>(modulator.prototype_.onsets())) \
  X(string_db, 10.0f * log10f(modulator.prototype_.string_power() + 1e-12f)) \
  X(internal_gain, kInternalCarrierGain)
