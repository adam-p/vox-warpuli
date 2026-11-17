# Warps LPC: notes for people forking the firmware

The firmware is built to be changed. Swapping firmware takes a few minutes and a cable, so a patch's needs can drive a build: a fork-er doesn't have to wait for a setting to exist on the panel. This doc lists what is easy to tune, what it costs, and bigger ideas that were tried or designed but not shipped. The reasons behind what did ship are in `design-history.md`.

The firmware is the `lpc-vocoder` branch of the `eurorack` repository (Mutable Instruments' code with the fork's changes); this repository, `vocoder-lab`, has the tools around it.

## Changing and checking

- **Build and flash:** `make -f warps/makefile build/warps/warps.bin` in `eurorack`, then `uv run tools/build_firmware.py --encode <warps.bin> <out.wav>` here, and play the WAV into the module in its bootloader.
- **Hear it first:** `uv run tools/build_web.py` builds the firmware's own code into the browser simulator (`build/web/`): the same DSP, knobs and button, at 32 kHz in 20-sample blocks, as on the module.
- **Check the CPU:** `uv run tools/m4_profile.py` runs the firmware in an emulated Cortex-M4 and prints each case's audio interrupt and analysis time. Add a case to its list for a new zone or carrier.
- **The budgets** (as of fork 4231686):
  - The module runs about 25 to 30% slower than the profiler's model. The channel vocoder zone is the tightest: keep its modelled worst block at or under about 72% of the audio interrupt (77% modelled was over 90% on the module). Keep the modelled worst `Analyze()` under about 3.6 ms of its 8 ms.
  - Main RAM: about 11 KB free, including the stack, which goes about 5 KB deep. CCM (64 KB, data only): about 4 KB free.
  - The diagnostic branch `diag-late-analysis` lights the LEDs on a late analysis or an audio interrupt over 90% of its block: the way to check a heavy change on the module.

## Settings worth changing

| What | Where | Now |
|---|---|---|
| The zones on the Algorithm knob, their order and number | `kVoiceModelZones` in `warps/cv_scaler.cc` | six equal zones |
| The knob's freeze at the Algorithm ends | `kFreezeEnd`, `kFreezeRelease` in `warps/cv_scaler.cc` | within 0.002 of an end |
| Level 1's range (the internal carrier's pitch) | `kLevel1Bottom`, `kLevel1Range` in `warps/cv_scaler.cc` | C1 to C6 |
| Level 2's gain range and its CV's scale | `kLevel2MinDb`, `kLevel2MaxDb`, `kLevel2CvDbPerVolt` in `warps/cv_scaler.cc` | −30 to +50 dB; 10 dB a volt |
| The freeze switch's Wander | `kWanderSeconds`, `kWanderHz` in `warps/dsp/modulator.cc` | ±31 ms of voice, every 10 s |
| The FM carrier's depth, feedback and movement | `kFmIndex`, `kFmFeedback`, `kFmMovement`, `kFmMovementHz` in `warps/dsp/modulator.cc` | index 4.8 radians, feedback 0.75 radians, depth down 20% and back every 10.7 s |
| The FM carrier's ratios | `kFmRatios` in `warps/dsp/fm_voice.h` (and the LED colours in `warps/ui.cc`) | eleven, ×0.5 to ×5 |
| Input 1's freeze trigger | `kTriggerThreshold`, `kTriggerHighPassHz` in `warps/dsp/modulator.cc` | about 0.8 V; edges through a 16 Hz high-pass |
| The Aux output's delay | `kAuxDelay` in `warps/dsp/modulator.h` | 26 ms, to line up with the main output |
| The button's timings | `kDoubleTap`, `kCarrierHold`, `kCalibrationHold` in `warps/ui.cc` | 250 ms, 1 s, 10 s |
| The vocoder's detail | `kModulatorOrder`, `kCarrierOrder` in `warps/dsp/modulator.cc` | 40 and 4 |

## Bigger changes

### The freeze length

The freeze switch holds 2 s of voice: `kScanFrames` (250 hops of 8 ms) in two rings. `LpcVocoder`'s ring (`warps/dsp/lpc_vocoder.h`) keeps 112 bytes a frame (40 reflection coefficients in 16 bits, gain, level, noisiness, the note followed, F1 and F2 and their levels): 28 KB of main RAM. The channel vocoder's ring (`warps/dsp/channel_vocoder.h`) keeps 20 band levels in 16 bits, 40 bytes a frame: 10 KB of CCM.

Shorter is free. Longer is short of memory: about 0.4 s more fits in main RAM and about 0.8 s more in CCM. Beyond that, the frames have to shrink (fewer coefficients, 8-bit coefficients, the formant fields only in the formant filter zone) or the rings move. `kScanMinFrames` (200 ms of voice before a freeze holds) and Wander go with it.

### Input 1

With an internal carrier, input 1 works the freeze switch (a trigger toggles it, or a gate holds it). Other uses were prototyped first, and a patch may want one of them instead:

- **Deep FM of the internal saws:** input 1's own signal frequency-modulating every saw, through zero, with a depth. Rich, but in tune only when input 1's pitch follows the carrier's (a matching sequence); under a sequence or with the pitch following the voice, a fixed input 1 drifts in and out of consonance.
- **A comb struck by input 1:** input 1 exciting a comb filter tuned to the note, so that drums or any sound become a pitched carrier. Same caveat for pitched input.
- **Stock behaviour:** input 1 lightly frequency-modulating the saw and replacing the noise; mild after the carrier's whitening.

The prototypes' code is not in either repository yet. See "Input 1 with an internal carrier" in `design-history.md`.

### Syllable triggers on the Aux output

A detector that fires a trigger at each syllable's onset, from the voice's level between 150 Hz and 1 kHz (6 dB over a slowly rising valley, 100 ms hold-off, a −50 dBFS floor, no voicing requirement). It sounded right on every test recording, but as a clock it was finicky with some sequencers (one would not advance from it), and the Aux output went to the dry voice instead. The code is on the `eurorack` branch `aux-triggers` (d158101). Note that the outputs are AC-coupled: triggers only, no gates or pitch CV.

### Snapped pitch following

Rounding the followed pitch to semitones, of the singer's own tuning (learned from steady notes over about 8 s) rather than A440, with a 0.1 to 0.2 semitone margin before a note changes and the carrier gated between notes. Unwanted on the main output (it is autotune, an aesthetic choice), but it is what makes a bare carrier that follows a voice sound in tune. The prototype's code is not in either repository yet. See "The outputs" in `design-history.md`.

### Stereo

Analysed, not built. Mono in with stereo out is cheap: one analysis, with the swarm's saws, the chord's notes, the whisper's crowd and the freeze's Wander spread per side, and a detuned second carrier for the LPC zones. Stereo in (internal carriers only) is expensive: two analyses, the RAM is short, and the external carrier goes. Both cost the Aux output's dry voice. See "Stereo (not built)" in `design-history.md`.
