// The stored voice prototype's test controls and diagnostics (see patch.py).
#define VARIANT_TESTS \
  "#What input 2 hears;with nothing patched:stored voice,filled freeze,silence;" \
  "input 2:nothing patched,the voice below;" \
  "#The stored voice;stored as:LPC frames,4-bit audio,the recording;" \
  "each syllable:stretched to the clock,as spoken;" \
  "#The filled freeze;Algorithm CV:as set,ramp LFO;ramp speed=0.5"
#define VARIANT_DIAGNOSTICS(X) \
  X(stored_syllable, modulator.stored_playing_ ? modulator.stored_voice_.syllable() : -1) \
  X(stored_state, modulator.stored_playing_ ? modulator.stored_voice_.state() : -1) \
  X(rings_stored, modulator.rings_stored_)
