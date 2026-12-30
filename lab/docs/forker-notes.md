# Warps LPC: notes for people forking the firmware

The firmware is built to be changed. Swapping firmware takes a few minutes and a cable, so a patch's needs can drive a build: a fork-er doesn't have to wait for a setting to exist on the panel. This doc lists what is easy to tune, what it costs, and bigger ideas that were tried or designed but not shipped. The reasons behind what did ship are in `design-history.md`.

The firmware is this repository's root (Mutable Instruments' Warps code with the fork's changes); `lab/` has the tools around it.

## Changing and checking

- **Build and flash:** `make -f warps/makefile build/warps/warps.bin` at the repository's root, then `uv run tools/build_firmware.py --encode ../build/warps/warps.bin <out.wav>` in `lab/`, and play the WAV into the module in its bootloader.
- **Hear it first:** `uv run tools/build_web.py` builds the firmware's own code into the browser simulator (`build/web/`): the same DSP, knobs and button, at 32 kHz in 20-sample blocks, as on the module.
- **Check the CPU:** `uv run tools/m4_profile.py` runs the firmware in an emulated Cortex-M4 and prints each case's audio interrupt and analysis time. Add a case to its list for a new zone or carrier.
- **The budgets** (as of fork 2b820ca):
  - The module runs about 25 to 30% slower than the profiler's model. The channel vocoder zone is the tightest: keep its modelled worst block at or under about 72% of the audio interrupt (77% modelled was over 90% on the module). Keep the modelled worst `Analyze()` under about 3.6 ms of its 8 ms.
  - Main RAM: about 11 KB free, including the stack, which goes about 5 KB deep. CCM (64 KB, data only): about 4 KB free.
  - The diagnostic branch `diag-late-analysis` lights the LEDs on a late analysis or an audio interrupt over 90% of its block: the way to check a heavy change on the module.

## The Algorithm CV across the whole knob

To sequence jumps between zones, or into the knob's freeze, a patch needs the Algorithm CV to move along the whole knob. In this firmware it doesn't: the Algorithm knob alone chooses the zone (or the knob's freeze), and the CV only moves the formant shift within the zone (`kFormantShiftCvScale`, the stock firmware's scale), or, with the freeze switch on, the place in the held voice (`kFreezeCvPresent`).

The change is in `CvScaler::Read()` (`warps/cv_scaler.cc`): add the CV to `algorithm` before `freeze_` and `zone_` are worked out (`algorithm += kFormantShiftCvScale * algorithm_cv;` then constrain it to 0 to 1: the stock firmware's scale, 0.2 of the knob a volt, so ±2.5 V from noon reaches either end), and take the CV out of `p->formant_shift`, since `zone_position` now carries it. Things to decide or know:

- **Hitting a zone:** with the CV added as is, a sequencer's voltages have to land inside the zones (each about 0.8 V wide at this scale), and the formant shift goes with wherever in the zone they land. For sequencing, a fixed voltage per zone may be easier: say 1 V a zone from 0 V, rounded, the knob still choosing the formant shift.
- **The knob's freeze:** the sum has to come within 0.002 of an end (`kFreezeEnd`), so the CV has to push past the end, which the constraint allows.
- **Jumps are not instant:** every zone change fades out, changes in the silence and fades back in (`kModelChangeHold`, about 50 ms in all), so fast sequences of zones will have gaps.
- **The freeze switch:** with the switch on, the same CV scans the held voice. Leaving the zone alone while the switch is on (adding the CV to `algorithm` only when `p->freeze_switch` is false) keeps the scan working.
- **No jack sensing:** an unpatched CV must read near 0 V. Zone boundaries have `kHysteresis` (0.01 of the knob) either side, so noise near a boundary doesn't flicker.

## Settings worth changing

| What | Where | Now |
|---|---|---|
| The zones on the Algorithm knob, their order and number | `kVoiceModelZones` in `warps/cv_scaler.cc` | six equal zones |
| The knob's freeze at the Algorithm ends | `kFreezeEnd`, `kFreezeRelease` in `warps/cv_scaler.cc` | within 0.002 of an end |
| Level 1's range (the internal carrier's pitch) | `kLevel1Bottom`, `kLevel1Range` in `warps/cv_scaler.cc` | C1 to C6 |
| Level 2's gain range and its CV's scale | `kLevel2MinDb`, `kLevel2MaxDb`, `kLevel2CvDbPerVolt` in `warps/cv_scaler.cc` | −30 to +50 dB; 10 dB a volt |
| The main output's level | `kOutputGain` in `warps/dsp/lpc_vocoder.h` (the channel vocoder takes it too, before its limiter) | +10 dB into a soft clip that reaches full scale |
| The freeze switch's Wander | `kWanderSeconds`, `kWanderHz` in `warps/dsp/modulator.cc` | ±31 ms of voice, every 10 s |
| The FM carrier's depth, feedback and movement | `kFmIndex`, `kFmFeedback`, `kFmMovement`, `kFmMovementHz` in `warps/dsp/modulator.cc` | index 4.8 radians, feedback 0.75 radians, depth down 20% and back every 10.7 s |
| The FM carrier's ratios | `kFmRatios` in `warps/dsp/fm_voice.h` (and the LED colours in `warps/ui.cc`) | eleven, ×0.5 to ×5 |
| Input 1's freeze trigger | `kTriggerThreshold`, `kTriggerHighPassHz`, `kTriggerHoldOffSeconds` in `warps/dsp/modulator.cc` | about 0.8 V; edges through a 16 Hz high-pass; none for 1 s after power-up |
| The Aux output's delay | `kAuxDelay` in `warps/dsp/modulator.h` | 26 ms, to line up with the main output |
| The button's timings | `kDoubleTap`, `kCarrierHold`, `kCalibrationHold` in `warps/ui.cc` | 250 ms, 1 s, 10 s |
| The vocoder's detail | `kModulatorOrder`, `kCarrierOrder` in `warps/dsp/modulator.cc` | 40 and 4 |
| The formant filter's blow-out (Timbre's last tenth at each end) | `kFormantBlowOutDrive` in `warps/dsp/modulator.cc`; its low-pass, `kOutputLowPassOpenDb`, `kOutputLowPassClosedDb`, `kOutputLowPassOpenHz`, `kOutputLowPassClosedHz` in `warps/dsp/formant_filter.h` | the output drive up to +24 dB; the low-pass from 16 kHz at +10 dB of drive to 4.5 kHz at +24 dB |

## Bigger changes

### The chords zone's chords

The chords are a table, `Chords::GetChord()` in `warps/dsp/chords.h`: each chord's two upper notes as ratios to the root (0 for a silent note), in just intonation. Timbre steps through them in order, each step centred at an even spacing (`kSteps` of them, the first and last at the knob's ends). Things to change:

- **Which chords, and how many:** remove, add, or reorder rows and set `kChords`. A set for one patch works too: only blues colours, say, or Eastern ones (a phrygian or hijaz flavour from a minor second, 16:15, over the root). With fewer chords each gets more of the knob and of the CV; with more, less (at 21 steps, as now, about 12° of the knob and 0.25 V each, which Adam found just enough by hand and with a joystick sequencing it).
- **Close, open, or both:** the first `kSingleChords` chords get one step, close; the others two, close then open (`open()`: the lower of the two upper notes an octave up). For close only, set `kSingleChords` to `kChords`; for open only, make `open()` true for every chord with a second step and set `kSteps` to `kChords`.
- **The order of the voicings:** close then open for every chord. The other order tried (2026-12-21), mirrored, alternates: close, open, then the next chord open, close, so that each step changes only the chord or only the voicing (sus4 open to major open moves the top note a semitone rather than dropping it most of an octave). In `open()`: `((step_ - kSingleChords) % 2 == 1) != ((step_ - kSingleChords) / 2 % 2 == 1)`. Adam on the two: "splitting hairs, but I guess I prefer the close-then-open one".
- **More notes:** only two upper notes (slots), which is why the sixth and the sevenths leave out the fifth. A third upper note costs another swarm of 8 saws per voice in the swarm carrier: check the CPU with `tools/m4_profile.py`.
- **The sub-octave:** taken out (2026-12-23). It was a slot an octave below the root, 4 saws in the swarm, in the trial at tag `archive/chords12-test` (c15cbfd) rising from none to full over each step (and in releases up to v1.2 fading in over the end of each of six chords). Adam: "It can be nice, although not terribly noticeable", and later "isn't worth it, and maybe even takes away from the character of the chords. But it's not bad!" To bring it back, take that commit's `chords.h`: a fourth slot at ratio 0.5, `kSubSaws`, and `sub_` set in `Render()`. It costs about 4 KB of CCM (its comb's delay line) and 4 saws.

### The freeze length

The freeze switch holds 2 s of voice: `kScanFrames` (250 hops of 8 ms) in two rings. `LpcVocoder`'s ring (`warps/dsp/lpc_vocoder.h`) keeps 112 bytes a frame (40 reflection coefficients in 16 bits, gain, level, noisiness, the note followed, F1 and F2 and their levels): 28 KB of main RAM. The channel vocoder's ring (`warps/dsp/channel_vocoder.h`) keeps 20 band levels in 16 bits, 40 bytes a frame: 10 KB of CCM.

Shorter is free. Longer is short of memory: about 0.4 s more fits in main RAM and about 0.8 s more in CCM. Beyond that, the frames have to shrink (fewer coefficients, 8-bit coefficients, the formant fields only in the formant filter zone) or the rings move. `kScanMinFrames` (200 ms of voice before a freeze holds) and Wander go with it.

### Input 1

With an internal carrier, input 1 works the freeze switch: a trigger toggles it, a gate holds it while high. Other uses were prototyped first, and a patch may want one of them instead:

- **Where a trigger ends and a gate begins:** `kGateSeconds` in `modulator.cc`, 50 ms: input 1 high that long with no fall is a gate, which turns the switch on until it falls. A patch with long triggers (some modules' are 50 ms or more) wants it higher; one that wants every pulse to toggle, whatever its length, can set it beyond any gate (until d2e52db this was a setting, by holding the button and turning Algorithm, which now chooses the feature mode).
- **Deep FM of the internal saws:** each saw's phase increment times (1 + depth × input 1), with the depth up to 8 times stock's (stock's: 10 Vpp swings the frequency 0.375 to 1.625 times). Let the increment go negative (through-zero FM: the phase runs backwards) and correct the backward wrap with the polyBLEP's signs flipped. Applied to the swarm's and the chords zone's saws too (`Chords::RenderSwarm()` and `RenderSaw()`), not only the oscillator's. Rich, but in tune only when input 1's pitch follows the carrier's (a matching sequence); under a sequence or with the pitch following the voice, a fixed input 1 drifts in and out of consonance. Whitening flattens FM's brightness, so the depth has to be well beyond stock's to be heard.
- **A comb struck by input 1:** a feedback comb (delay line of 2048 samples) at the note's period, an octave up while longer than the line, linear interpolation for the fraction; feedback from a decay time, 10^(−3 × period ÷ (T60 × sample rate)), T60 from 0.05 to 2 s; a one-pole low-pass in the loop for brightness; the output times √(1 − feedback²) (white noise's power gain undone), then brought to the saw's level (RMS 0.57) by its own power followed over about 0.5 s, at most +20 dB, so that drums keep their rhythm. Then replacing the carrier, added to it, or crossfading as input 1's level rises. Whiten the carrier in this mode whatever its shape. Drums or any sound become a pitched carrier; pitched input has the same caveat as the FM.
- **Stock behaviour:** input 1 lightly frequency-modulating the saw and replacing the noise (the noise ducked by input 1's power, about 3 ms attack and 0.3 s release, fully replaced from about −15 dBFS RMS); mild after the carrier's whitening.

See "Input 1 with an internal carrier" in `design-history.md`.

### Less whitening of the external carrier

Adam (2026-12-14): "Some users might prefer less or no whitening of the external carrier -- they might be more interested in preserving the character of the carrier." Whitening flattens the carrier's spectrum before the voice's envelope shapes it, so the voice gets every harmonic at an even level: clearer words, but much of the oscillator's own colour (its filter, its tilt, its formants) goes. Without it, that colour stays and multiplies with the voice's: a dark oscillator makes a muddy voice ("I tried getting a simple saw out of Plaits, and the resulting voice is pretty muddy", Adam, 2026-11-27, before the external carrier was whitened), a bright one a thin, buzzy one. The channel vocoder already never whitens.

- **None:** in `Modulator::Process()` (`warps/dsp/modulator.cc`), take `CARRIER_SHAPE_EXTERNAL` out of `whiten`. The level then follows the carrier's spectrum as well as its level: a 10 Vpp saw came out 10 dB louder than the internal saw unwhitened, within 0.5 dB whitened, so add a trim (on `settings.excitation_trim` for the external carrier), and listen across bright and dark oscillators.
- **Some:** `LpcVocoder::Process()` (`warps/dsp/lpc_vocoder.h`) already crossfades between the carrier as it is and whitened (`whiten_mix`, for switching without a click); holding the mix at a fraction for the external carrier (say 0.5) keeps part of the colour. The whitened carrier is a filtered copy of the carrier, so a part mix is itself a filter, which can dip where the two are out of phase; by ear.
- **Only the tilt:** `kCarrierOrder` (4) is how much of the carrier's shape whitening removes; an order of 1 or 2 flattens its overall tilt (the muddiness) but leaves resonances and formants. For the external carrier alone there is no need for a second analysis: the order-4 model's first one or two reflection coefficients are exactly the order-1 or order-2 model's, so `Whiten()` can run only that many lattice stages; the whitening gain then needs that order's prediction error (the carrier's power times the product of 1 - k squared over those stages) in place of the order-4 frame's `gain`.
- **On a knob:** no control is free for it; the button's carrier hold could cycle an external whitened and an external as it is (two LED colours), the way it cycles the internal carriers.

### The formant shift while frozen

Adam (2026-12-14): "users might want formant shift during freeze, rather than timbre access (heck, even I might). This might mean moving freeze-slide to the timbre knob." With the freeze switch on, the Algorithm knob's place in the zone (`zone_position`) is the place in the held voice (`p->freeze_position` in `CvScaler::Read()`, `warps/cv_scaler.cc`), and Timbre keeps working the zone's effects. To swap them, take `freeze_position` from Timbre (`p->variation`) while frozen, hold the variation at its value from the tap, and let `zone_position` go on to `p->formant_shift`. Two things to know:

- **The held frames are already shifted.** `LpcVocoder`'s ring keeps reflection coefficients from analyses made at the formant shift of their time (the shift is applied by `Analyze()` to the window, before the model is fitted), so a shift after the tap has no handle on them. Options: shift F1 and F2 alone (the formant filter's resonators take them directly, so that zone is cheap); or keep the held voice's audio rather than its frames and re-analyze it at the current shift (the earlier note on this: about 6 KB for one window's history, much more for 2 s). The channel vocoder's held bands can be shifted at playback, as its live bands are.
- **Timbre loses its job while frozen,** and Timbre's knob pickup after a hold (`LOCKED_POT_TIMBRE`) has to treat the switch's release like a hold's, or the zone's Timbre jumps to the knob.

### The tracked pitch on the Aux output

Adam (2026-12-14): "Make aux output produce a square wave that matches the tracked pitch. Then the user can use some other module to convert that to a pitch CV to be used elsewhere." The outputs are AC-coupled (no DC: see the design history's outputs section), so a pitch can leave only as audio, and a square at the voice's pitch is what pitch-to-CV converters read best. `Modulator::tracked_note_` holds the tracked pitch as a MIDI note (written by `Analyze()` every 8 ms hop). In the loop at the end of `Modulator::Process()` (`warps/dsp/modulator.cc`), write a square at that note to `output[i].r` in place of the delayed voice (`aux_delay_`): a phase accumulator at `oscillator_.midi_to_increment(note)`, its level fixed (about half of full scale, about 5 V peak, suits most converters). Things to decide:

- **While unvoiced** (consonants, pauses, where the tracker hears no pitch): hold the last note (the converter's CV stays put, which suits a sequence), or silence (which some converters read as a gate).
- **Glide:** the tracked note jumps every 8 ms; a short slew (10 to 20 ms) smooths octave slips but lags.
- **Timing:** the note lags the live voice by about 30 to 40 ms (the analysis' hop and window), and the main output by about the same, so the CV will land late on each syllable's pitch.
- **Range:** speech sits low (about 80 to 250 Hz); a converter that tracks poorly there may do better an octave or two up.

### Syllable triggers on the Aux output

A detector that fires a trigger at each syllable's onset, from the voice's level between 150 Hz and 1 kHz (6 dB over a slowly rising valley, 100 ms hold-off, a −50 dBFS floor, no voicing requirement). It sounded right on every test recording, but as a clock it was finicky with some sequencers (one would not advance from it), and the Aux output went to the dry voice instead. The code is at the tag `archive/aux-triggers` (5ddd53f), and the design history's outputs section has the trial: the detector's rules, the sequencers tried, and the verdict. Note that the outputs are AC-coupled: triggers only, no gates or pitch CV.

### Snapped pitch following

Rounding the followed pitch to a semitone before the carrier plays it, in `Modulator::Analyze()`:

- **The singer's own tuning, not A440:** singers' notes sit a consistent amount sharp or flat. Learn it as the circular mean of each steady voiced hop's fraction of a semitone (each fraction an angle on a circle, so that +0.45 and −0.45 average to 0.5, not 0), followed over about 8 s, starting from A440 at power-up. Snap to semitones shifted by it.
- **Hysteresis:** change note only once the pitch has been past the halfway point to the next semitone by a margin (0.1 to 0.2 semitone was best) for 3 hops (24 ms) in a row; a voiced run's first hop takes its nearest semitone at once.
- **A gate for a bare carrier:** fade it out (10 ms) once the voice has been unvoiced for 2 hops, back in (5 ms) when voiced again.

Unwanted on the main output (it is autotune, an aesthetic choice), but it is what makes a bare carrier that follows a voice sound in tune. Following a singer, the carrier's pitch is within a median 4 cents of the singer's (the tracker against vocadito's annotations: a median 7 to 9 cents), so the sourness of an unsnapped bare carrier is the singing itself: against each singer's own best-fit tuning, a third of the notes are more than 20 cents off, which a voice carries and a bare saw exposes. See "The outputs" in `design-history.md`.

### The knobs' pickup after a hold

Held, the button borrows Algorithm and Timbre for its settings; on release they jump to where they point (`CvScaler::Unlock()`), so a hold that left a knob far from its place moves the zone or Timbre there at once. That jump is bad for performing. Adam: "That knob behaviour change really affects its performance-ability -- because big jumps aren't okay." The pickup it replaced (forks eb3733d to 1c2ddb5):

- **At the press:** each borrowed knob's parameter keeps the value it had (`Lock()`: the filtered knob reading).
- **On release, for a knob that was turned:** the parameter stays at that value until the knob reaches it again. That is when the knob is within 0.005 of it, or has crossed it: record which side of the value the knob is on at the first reading after release, and pick up when the side changes, so that a fast turn past the value still counts. A knob that wasn't turned picks up at once.
- **A press while a pickup is pending must not cancel it.** Keep "held" apart from "locked", so that a tap neither re-locks at the knob's new place nor releases early.
- **What went wrong on the module:** choosing a setting by which half or step of the knob (trigger clockwise of noon) left the knob far from its zone. Turning among the zones on that side never crossed the old place, so the zone and its LED colour stuck, with nothing to show a pickup was pending. A fork that brings the pickup back may want the LED to show it (for example a slow dim blink), or settings changed by a small turn from where the knob was rather than by where it points.

### Stereo

Analysed, not built. Mono in with stereo out is cheap: one analysis, with the swarm's saws, the chord's notes, the whisper's crowd and the freeze's Wander spread per side, and a detuned second carrier for the LPC zones. Stereo in (internal carriers only) is expensive: two analyses, the RAM is short, and the external carrier goes. Both cost the Aux output's dry voice. See "Stereo (not built)" in `design-history.md`.
