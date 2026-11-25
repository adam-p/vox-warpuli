// The input 1 prototype's test controls (see patch.py).
#define VARIANT_TESTS "input 1:as now,comb,FM;FM depth=0.5;comb with:replacing the carrier,added to the carrier,ducking the carrier;comb decay=0.5;comb brightness=0.6"
#define VARIANT_DIAGNOSTICS(X) \
  X(input_1_rms_db, 20.0f * log10f(std::max(modulator.input_1_rms_, 1e-6f)))
