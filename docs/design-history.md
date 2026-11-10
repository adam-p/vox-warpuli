# Warps LPC: design history

What was tried in turning Mutable Instruments Warps into an LPC vocoder, what was kept, what was discarded, and why. It is a record for the people working on it and for anyone reading it later, so it keeps the reasons and the verdicts, not just the outcomes.

The firmware is the fork in `eurorack/`, branch `lpc-vocoder`; this lab (`vocoder-lab/`) holds the desktop renderer, the prototypes' tooling, the CPU model and the web simulator. Commits are given as `fork abc1234` or `lab abc1234`. Quotes are the module owner's (Adam's) verdicts after listening, on renders, the web simulator or the module itself. Dates are when a decision was made.

A guiding rule from early on: rank ideas by how they sound and play, not by faithfulness to the Speak & Spell or other LPC heritage.

## Where things stand (2026-11-09)

- The Algorithm knob: the knob's freeze at both ends, and six zones between them: vocoder, channel vocoder, choir, chords, formant filter, whisper. The position within a zone is the formant shift (an octave either way); Timbre is each zone's own control.
- The button: tap for the freeze switch, double-tap to switch the pitch between Level 1 and the voice (follow), hold 1 s for the next carrier (saw, swarm, noise, external), hold 10 s for calibration.
- The freeze switch holds the last 2 s of voice in whichever zone is playing; the position in the zone, or the Algorithm CV, scans it.
- Level 1 runs from C1 to C6. Level 2 is input 2's gain in dB, with a gate and the codec's analog boost for quiet sources.
- The formant filter's Timbre (fork 5c3f7e2): a talking filter at noon, effects decaying it like a damaged transmission counterclockwise ("dirty") and clockwise ("pretty"), to be heard on the module.
- Open: the parked items under "Open" below.

## The Algorithm knob's layout

- **Stock Warps:** cross-modulation algorithms on the knob; all replaced by the LPC vocoder at 32 kHz (fork a60c93f).
- **Glide on the Algorithm knob** (rejected): at 0.1 s it "sounds drunk", beyond that unintelligible. Removed in fork 7ae92c6.
- **Five zones, then freeze** (2026-10-26, fork de903ac to 3a96ad9): vocoder, pitch follow, choir, LPC-10 and one more, equal zones below 0.97, freeze from 0.98. Adam wants "fundamentally different voice models on the big knob", inspired by but not limited to the Pocket Operator PO-35.
- **Formant shift on Algorithm, Timbre per zone** (fork 495cd06, 2026-10-28): Timbre had been the formant shift; it became every zone's variation, and the position within a zone (plus the Algorithm CV) became the formant shift, an octave down at the zone's start, none at its centre, an octave up at its end. Adam: "it's okay if things are magic."
- **Seven zones** (2026-11-02): vocoder, channel vocoder, pitch follow, choir, chords, formant filter, whisper. "All three as zones, seven in total. I'll see how that feels on hardware."
- **Six zones** (fork 7b6df52, 2026-11-03): pitch follow removed when following the voice became a global switch.
- **The knob's ends:** both ends are infinite hit targets (Fitts's law): reached blind by turning past them, so they suit states with no sub-variation. Freeze has been at the clockwise end throughout; since fork 3bd97f1 the knob's freeze is at both ends ("now+ring" on both ends, "for now"; Adam isn't sure freeze is the best use of them but had no better idea).
- **The pot's flat ends** (measured 2026-11-07, with a test firmware whose LED showed the reading's distance from the ends): the Algorithm pot reads its limit for about 25 degrees from the counterclockwise stop and 22 from the clockwise one, then rises at a normal slope. No threshold can make an end state narrower than that, and removing the freeze would only hold a zone's end instead, so the freeze stays there. Zones are about 42 degrees each, not the 49 a linear 300 degrees would give.

## Voice models

### Vocoder zone's Timbre

- **Talk box** (carrier whitening blend): discarded; heard as identical to the classic vocoder with internal carriers (pre-emphasis already flattens a saw).
- **Breath** (noise blended into the excitation, up to 0.85; fork 8616b12): "fine", but laid on top; at high breath the pitch is lost. A comb at the carrier's pitch kept it (feedback 0.5 to 0.8 preferred, 0.8 "awfully clean"). Removed in fork 75cd275: not interesting enough, and it overlapped whisper.
- **Prototypes for its replacement:** hard sync of the internal saw ("not a ton of variation"); sine fold of the output ("not exciting"); ring modulation of the output at 20 Hz to 2 kHz ("pretty cool", lots of sweet spots, but too much range for the arc, and a fixed frequency lost the melody: the output's pitch was twice the ring frequency on every note).
- **Kept:** ring modulation at a ratio of the note, 1/8 to 4, faded in over the first tenth (fork 495cd06). Whole ratios play the note in tune.

### Pitch follow zone (removed)

The carrier on the voice's tracked pitch, Timbre a snap to semitones. Snap was inaudible on speech (measured: speech sits a median 26 cents from a semitone, so full snap moved it 18 cents): "seems to do nothing", then "Snap isn't contributing much". Removed in fork 7b6df52 when following became a global switch. A forced-snap "autotune" zone is in the backlog.

### Choir

- **Four oscillators on the tracked pitch, Timbre stepping through six chords** (just intonation since fork 8616b12; equal temperament beat audibly): heard as discordant; the octave a "cartoon motorcycle revving".
- **Prototypes:** an ensemble ("cool and nice", needs more variation), a harmonizer of chords ("cool", chords not distinct enough; open voicings thin and dissonant), a syllable arpeggio ("sounds bad", dropped). Wanted instead: the ensemble getting thicker and thicker, a swarm of supersaws.
- **Swarm, versions 1 to 16** (web prototype page): v1 "isn't swarm enough... This all needs to be MORE"; v2 24 unison saws with octave layers at the unison's whole power, "It's better". A chorus was inaudible: its motion was barely more than the swarm's own (a chorus is buried in a swarm). Bit crushing on the carrier was inaudible but at 1 bit (the vocoder erases periodic reshaping); bit crushing on the output was loud harsh noise, disliked; sample rate reduction on the carrier was clicky below about 200 Hz and pitched low below 500 Hz; on the output, destructive too early, and from about 13 kHz the voice's pitch seemed to drop (aliases folding into an inharmonic series), fixed by rounding both rates to whole multiples of the carrier's frequency. A stutter was "definitely cool". Combinations were the sum of their parts.
- **Kept** (fork 3a4bcd8, 2026-10-29): Timbre mirrored about noon: one plain saw at noon; counterclockwise the digital effect (stutter, then the carrier's and output's sample rates); clockwise saws join (to 25), an octave up, an octave down, a phaser, then the digital effect. Plain stretch shrunk to 5% (fork 4e66ee7). "I like it. Let's call this done for now."
- Backlog: LED feedback for Timbre's sections in this zone.

### LPC-10 zone (retired)

Speak & Spell style: 8 kHz, chip bit depths, 24 ms frames. Timbre as the order, 4 to 16: no audible difference. Prototypes of frame length, stepped frames, reduced bits, resonance, drive inside the lattice and bit errors: none liked ("an ugly warble", "ugly"). Order 1 to 64 without a lag window was "pretty good"; the target became "from almost incomprehensibly digitized to so smooth as to be almost natural". A macro (order, bits, frame rate, an "air" band) wasn't "good and cool enough" to justify the zone. Its natural end, the voice's own residual re-pitched to Level 1 (fork a7fbcac, a PSOLA pitch shifter), sounded choppy after noon on the module ("brings my voice in in a choppy way"), likely the tracker's voicing flicker; removed in fork 2530fff. The zone was "still very underwhelming. Very." and was retired on 2026-10-30. Its chip sound is to come back as a digital effect somewhere, placement undecided (restore from fork 1bc1f54's `lpc_vocoder.h`).

### Formant filter

Two resonators on the voice's first two formants instead of the whole envelope, found from the roots of an order-10 model at 8 kHz (peak-picking the 32 kHz envelope put F1 on range edges and F2 on F3). Prototype versions 1 to 8: overtone singing (F2 snapping to the note's harmonics) was the cool part; the talking filter alone was "an on/off kind of thing"; too much whistle at first ("I'd instantly want to LPF it"), fixed by a missing de-emphasis and settling F2's boost at +9 dB; formants found on the formant-shifted model made F1 fall below its search range (fixed: found unshifted, then shifted); consonants through the filter rather than the full vocoder (the full vocoder's consonant bursts sounded wrong). A winner, built into the seven zones.

On the module (2026-11-07), Timbre up to 11:00 changed nothing noticeable; 11:00 to 12:30 gave "a kind of cool modem-esque feel"; beyond, "it doesn't get more interesting, but the high tones start hurting". That is where F2 finishes snapping and its boost arrives; above it only the resonances narrow toward pure tones at 1 to 3 kHz. Prototyped (web page, renders in `renders/*/formant_timbre/`): squeeze (the whole knob from talking filter to the 12:30 sound) and mirror (talking filter at noon, F2 overtones clockwise, F1 overtones counterclockwise for lower tones). Adam, before hearing them: "this doesn't sound exciting. But we'll see!" Both rejected (2026-11-08): squeeze "just has more dead space" (the old layout already had too much between fully counterclockwise and noon); mirror: half a turn to the modem sound is still more than needed, and F1's overtones counterclockwise are "nice, but unexciting". Adam's direction: from noon clockwise, low tones added and then high tones, and something completely different counterclockwise; "Or maybe just completely different for the whole thing."

Prototype 2 (2026-11-08, the same web page, renders in `renders/*/formant_timbre_2/`), from a brainstorm Adam answered with "Prototype all of them!". Four layouts share a clockwise half and the talking filter at noon: F1 snaps to the note's harmonics over the first third (the low tones), F2 over the second (reaching the 12:30 sound by about 2:30), and over the last third both jump between neighbouring harmonics on random bits, 6 to 60 baud, as a modem's tones switch; the resonances stop narrowing at the 12:30 sound's Q. F1's boost had to be cut from 12 to 3 dB: once snapped, each resonator passes one harmonic, so only the gains set the balance, and at 12 dB F1 left 1 to 2% of the power in 1 to 4 kHz (the 12:30 sound has about 40%). Their counterclockwise halves: stepped (F1 and F2 sampled and held, 8 to 200 ms, then on a coarse pitch grid; holding their gains too made bursts against the leveler, so they are not held), smear (the formants slowed, 20 ms to 4 s), drive (F1 resonant into a saturating state-variable filter, a talking acid filter; its drive needed a floor under quiet stretches, which clicked at the next onset), plucks (a decaying sine at the harmonics nearest F1 and F2 at each syllable onset). The fifth, sinewave speech (Remez et al., 1981), takes the whole knob: the resonators crossfade to sines at F1 and F2, which are then pulled onto the note's major pentatonic scale, and finally each new note restarts a decaying envelope. Verdict (2026-11-08): "I'm not in love. Some are okay, but none are justifying the whole timbre knob." Stepped: "Sounds like a breakage distortion, which is okay but not the most exciting", and noticeable only most of the way round (holds under about 30 ms are hardly different from the 8 ms hop's own steps). Smear: "I'm barely okay with the smear we already have. This isn't better." Drive: "Starts a bit too strong and then doesn't get much stronger. I do like distortion, though." (Its input was normalized so that it saturated from the first degree.) Plucks: Adam's son's favourite; "pretty, but... I'm not sure it would get used much"; disharmonious in follow mode (a pluck keeps the harmonic of the pitch at its onset while the voice moves on), and the level-rise onsets miss a voice that moves up and down without stopping (the `dynamic` recording). Sinewave speech: "very much loses the formant-ness". Adam's direction: some together "might turn into a cool decayed transmission-corruption distortion: overtones, stepped, drive, sine, smear", combinations unknown. On sinewave speech against the overtones, flipping between them: "it's a similar effect, but different pitches to the effect."

Prototype 3 (2026-11-08, the same web page, version 3): instead of guessing combinations, one slider per ingredient, Timbre unused, for Adam to find combinations by ear and paste back with Copy settings (the page's limit of four test controls raised to 16, lab 76f5619). Ingredients: drive (now clean at first: the resonators' input from -18 to +36 dB over its running level, both resonators' band-passes saturating, F1's Q 3 to 18), overtones (F1 then F2 snapping), harmonic jumps (6 to 60 baud), stepped (30 to 300 ms), and three new ones for a damaged transmission rather than plain breakage: bit errors (F1 or F2 at a random frequency for 30 ms or one step), dropouts (40 to 120 ms of silence or of the last frame repeated), and a coarse grid (8 to 1 steps an octave); then sine mix (distorted by the drive), smear, and plucks with two fixes: onsets also on a vowel change (F1 or F2 moving more than a fifth), and the harmonic number held so a pluck follows the pitch. Measured on fortuneteller, each alone at full: level within 1 dB of the talking filter but for plucks (+6 dB); drive raises the share of power in 1 to 4 kHz from 7% to 69% (distortion's harmonics, possibly painful); dropouts click at their edges (up to 10 blocks); overtones at full give 10% in 1 to 4 kHz, against about 40% in the firmware's 12:30 sound (F1 snapped onto a harmonic passes it at full gain).

Prototype 3, version 6 (2026-11-08): Adam noticed the plucks were never overdriven and asked whether the stages run in the displayed order. They did not, and could not entirely: stages that move F1 and F2 (smear, stepped, coarse grid, bit errors, overtones, harmonic jumps, dropout repeats) must come before the sound is made, and the drive was inside the resonators, which anything added after them (the plucks) never reaches. Each group's order became configurable (chips to drag, Adam's choice over tap arrows: "I'm basically only doing this on desktop"), and drive split in two: resonator drive (as before) and output drive, a soft clipper placeable among the sound stages (sine mix, dropout gaps, plucks, output drive; it now comes last by default, so the plucks are driven). Dropouts, "a bit too stark", became four in five repeats and one in five gaps ("Although I think we end up just removing dropouts completely"); repeats burst up to +7 dB, first by holding the leveler's gain while the voice's level moved under it, then by jumping back to the live formants past the leveler's 20 ms average, cut back to +4 dB by never raising the leveler during a repeat and gliding back over 30 ms.

Adam's endpoints (2026-11-09), from prototype 3's sliders: "These are a lot of combinations to go through! I ended up never reordering the effects, because the output drive gave me what I wanted." Two, "This one gets dirty" and "This one gets weirdly pretty", for either side of noon, scaled linearly; "a little bit of turn at the end where the overdrive goes to max, in case I want to blow it out"; "I don't like the dropouts"; and "Some effects need to go to about maximum before they're noticeable (e.g., stepped and coarse grid), while others get heavy fast." Dirty: smear 0.145, stepped 0.972, coarse grid 0.970, bit errors 0.944, overtones 0.863, harmonic jumps 0.892, resonator drive 1, sine mix 0.241, plucks 0.249, output drive 0.570. Pretty: smear 0.373, stepped 0.159, coarse grid 0.147, bit errors, overtones and harmonic jumps 1, resonator drive 0.169, sine mix 1, plucks 0.604, output drive 0.350.

Built into the fork (5c3f7e2, 2026-11-09; Adam chose dirty counterclockwise, as the choir's digital side, and the fork over another prototype): a FormantFilter class (`warps/dsp/formant_filter.h`) with the effects in the default order, without dropouts or reordering; Timbre the talking filter within 0.025 of noon, each effect rising linearly to the dirty endpoint at 7:00 and to the pretty one at 4:04 (0.9 of the clockwise half), then the output drive alone to full at 5:00. Smear became a one-pole on the frequencies in hertz rather than octaves (the pretty end about 0.8 dB quieter than the prototype's). The first port modelled at 103.6% CPU, Analyze 8.7 ms of the 8 ms hop: about 40 library transcendentals (powf, tanf, logf, expf, sinf, cosf) every 16 samples, and square roots and divisions every sample. Worked out once per hop when Timbre moves, with stmlib's tangent approximation and semitone tables, a series log2 and Taylor sines in their place, and the gains that follow averages updated every 16 samples: 86.5% at either end (Analyze 6.2 ms), the new worst case (the choir's 84.8%), and 73.9% for the talking filter (the saturation skipped at no drive). Heard on the module: pending.

Subharmonic prototype (2026-11-09, web page, renders in `renders/*/formant_sub/`): Adam, "adding a subharmonic. (Maybe to balance all the high stuff getting added. Maybe just because it's cool and lush.)" A tone an octave (or two) below the note, following the voice's level (20 ms), after the plucks and before the output drive (which fuzzes it on the dirty side), growing with Timbre on both sides; test controls for its level at each end (at 1, 3 dB over the voice), the octave, and the shape (sine, or a band-limited square, an octave pedal's divide-down). At 0.5 on fortuneteller it holds about two thirds of the power at the dirty end and a third at the pretty end, and cuts the dirty end's share in 1 to 4 kHz from 60% to 20%.

Verdict (2026-11-09): "Pretty + sine + two below == not audible enough"; "Square cuts through more, unsurprisingly. But maybe too much." Chosen: the pretty end 0.5, one octave below, sine; the dirty end 0.3, two octaves below, square. "There's some inconsistency in the subharmonic playing, and that's less audible with sine." Also: "Dirty end should have an overdrive section, like the pretty end", and "Dirty should have less pretty... I think I need controls back for overtones, harmonic jumps, bit errors, sine mix, and plucks."

Built into the fork (fe3f128): the subharmonic with those choices, and both sides reaching their end's amounts at 0.9 of their turn, the output drive alone then rising to full (the dirty end's blow-out from 7:56 to 7:00). Modelled CPU 87.6% to 87.9% at the ends. The inconsistency, investigated: the sub's swell at a note's start had first looked like 120 ms, but that was against the dry voice, which includes the vocoder's analysis delay; against the formant filter's own output it lags only about 20 to 30 ms. A "tight" envelope (5 ms attack, 40 ms release) changed nothing, since the vocoder's own voice has a tail. More likely: the sub follows the vocoder's level, consonants included, only about 9 dB quieter under an s than under a vowel. Dirty-end prototype (web page): sliders for the dirty end's overtones, harmonic jumps, bit errors, sine mix and plucks (then, at Adam's request, stepped, coarse grid and resonator drive too: "I need even more controls back"), and the sub "as now" or "voiced only" (fading out over about 10 ms while the frame played is unvoiced: about 71 dB under an s instead of 42). Verdict pending.

### Smear (not built)

The voice's formants slowed, 20 ms to 4 s. Consonants needed four versions to stop bursting and hissing (the smeared filter carrying the consonant's power into the lagging vowel's resonances, up to 26 dB too loud). Adam: needs more play; feels "more like an axis on other modes than a zone" ("too bad we don't have more knobs").

### Talking strings and onset plucks (dropped)

Karplus-Strong strings bowed by the vocoder with a noise carrier and plucked by noise bursts at syllable onsets. The voice itself leaked through until v3. "Not a winner": bowed is okay as a kind of digital reverb (a candidate digital effect), plucked is not good.

### Chords

From the "swarm chords" prototype: the carrier a chord of up to three notes, each a small swarm, just intonation, open voicings. On the tracked pitch at first; Adam wanted Level 1's pitch. "Really nice", fun to play tunes on. Kept with Timbre in six chord steps, each close then open then with an octave below (built in the seven zones). Since fork 7b6df52 each note is voiced as the selected carrier: a saw, a small swarm, or noise through a comb.

### Channel vocoder

Stock Warps' 20-band vocoder ported to 32 kHz as a zone. Version 1: inaudible low in the zone, painfully loud high (stock's formant shift squeezes the band spacing and piles a downward shift's levels under the carrier's fundamental). Fixed by holding the moved levels to the bands' own power, then by the fork's own shift (band levels moved by up to an octave). A harsh buzz at fast release (envelopes beating at the voice's pitch) fixed by smoothing the envelopes at 30 Hz and low-passing the output at 8 kHz; the release extended to 8 octaves. A swarm carrier "helps a lot", a darker shelf "maybe slightly better": "I think it's good now". Adam "kind of likes it; reverb-y", distinct from the LPC vocoder's "vibraphone-like" sound.

### Whisper

Noise replaces the carrier; Timbre a comb at the pitch, from whisper to pitched. Since fork 7b6df52 the saw or swarm plays under the noise at half level. 3 dB quieter since fork ceb9bba ("louder than the other algos").

## Carriers

- **Pulse:** removed in fork 7b6df52; whitening made it a quieter saw. Replaced by the swarm (eight drifting saws).
- **Noise with a resonant peak at the pitch:** pitched on the desktop, not on the module, cause unknown. Parked: "bored of this noise stuff". The whisper zone's comb is pitched on the module, so the note does reach the DSP.
- **Levels:** all carriers within 2 dB of the saw in every zone since fork 7b6df52.
- **The swarm carrier in the choir zone:** different from the saw up to Timbre 0.55, indistinguishable from 0.6 up (its saws are lost among the choir's).
- **Input 1 frequency-modulating the internal oscillator** (stock behaviour): mostly inaudible after whitening. Left as is, undecided.
- **Low notes:** C1 clipped (at the same power, low notes pack their energy into fewer, taller pulses); the saw and swarm fall 3 dB from C2 to C1 (fork ceb9bba).
- **Ideas not built:** richer internal carriers such as stored waveforms or a scanned wavetable (the order-4 whitening keeps harmonic structure, so they should be audible).

## Pitch

- **YIN pitch tracker** for the voice (fork 82b57dd). An octave flip held off after a steady note (fork 1bc1f54), after popping heard in the choir.
- **Lag:** the followed pitch trails the voice's envelope by about 8 ms; renders with more lag sounded the same, so no work.
- **Follow as a global switch** (fork 7b6df52): the pitch had differed by zone with nothing on the panel to show it.
- **Gesture for follow:** a 1 s hold at first; a double-tap since fork 3bd97f1, so that the tap could be the freeze switch.
- **Pitch test tones** (lab 0d97439): exact pitches, C2 to C5 and Happy Birthday in E flat, made because it was hard to tell bad following from bad singing. The tracker reads them within 1.3 cents RMS.
- **Level 1's range:** stock C0 to C5; the fork C2 to C7; C1 to C6 (fork 3bd97f1; C1 to C7 was offered, Adam kept the 60-semitone window); C0 to C5 to hear C0 (fork ceb9bba): "okay on some algos, but generally not usable enough"; back to C1 to C6 (fork 3539a0a). C1 is "definitely usable, and cool".

## Input 2, the voice

- **Jack detection:** the audio jacks never saw stock's normalization probe on this unit; later the probe's toggling was found to couple static into input 2 at high gain (shown with branch `probe-test`). Since fork 61c2a8e the probe is held low and nothing detects cables; the Level CVs add to their knobs (Level 1 at 1 V an octave, Level 2 at 10 dB a volt, no longer a VCA).
- **Level 2 in dB** (fork 22d8112): -30 to +50 dB (+10 at noon); silence fully counterclockwise since fork f11063f, so an envelope on its CV can fade the voice in from nothing ("a valid use case"). A line-level mic (a Teenage Engineering Ting) measured -66 dBFS on speech and was too quiet before.
- **Gate:** silences input 2 under -85 dBFS, since otherwise the vocoder played the carrier shaped by the converter's noise. Its tail (about 300 ms) left as is: "Let's not mess with the gate's tail."
- **The codec's analog boost** (+10.5 dB above +20 dB of knob gain): a blip as it switched; a fade-and-settle switch still blipped on the module; removed (fork 42c3472), then restored after an A/B (fork 4070bff): "We stick with the boost build. It's cleaner, and whatever blip there might be isn't noticeable when there's actual input."

## Freeze

- **First freeze:** the knob fully clockwise held the voice's envelope, formant-shifted an octave up as the neighbouring whisper zone's end was: "usually just a boring tone".
- **The last voiced window, re-analyzed every hop** without formant shift (fork 3839a7e), so the vowel is as sung; Timbre ring-modulates it.
- **The voice's own grain** (fork 05ccbbe): two pitch periods of the held window's prediction error, repeated at the Level 1 pitch: "better... much more interesting timbre". On the module (2026-11-03): too much knob, and not interesting enough.
- **Prototypes** (2026-11-06, a web page and renders): a swarm of the grain on Timbre: "kind of meh", dropped; holding the last second of voice frames and scanning them with Timbre: liked ("reminds me of fooling around with Phonogene"), with the carrier rather than the grain as the excitation ("scanning the noise voice is backwards-masking evil fun"). A built-in movement of the scan position (Wander) made the hold more alive with hands off, at some cost to control.
- **Continuity:** freeze sat beside whisper, so turning into it changed carrier abruptly. Adam floated "a tiny freeze section after every algo"; rejected as thin, unfindable mid-knob targets that a sweep would trip through. Adopted instead: freeze as a switch on the button, in any zone, the zone keeping its carrier and Timbre (fork 3bd97f1).
- **Freeze switch details:** the hold is 2 s (1 and 2 s compared on the module; a 4 s hold on the page was too long); pauses are not held; the position in the zone scans it. Wander was ±62.5 ms every 5 s, "sometimes a bit much", then ±31 ms, then every 10 s ("Make it slower.", fork 0bb3004). An Algorithm CV past about 0.2 V takes over the scan, centred, and stops Wander for the rest of that freeze (fork 3539a0a): "We should take the presence of CV as meaning that that's what the user wants to do." (A first version handed back to the knob 2 s after the CV returned to 0 V, which jumped.)
- **Channel vocoder zone:** the switch only held the bands at the tap, nearly silent in a gap, and Timbre did nothing. Since fork 13b9ac1 the zone keeps its own 2 s of band levels to scan, Timbre the glide between places: "good enough, at least for now"; Timbre only matters with CV scanning.
- **Bugs found on the way:** starting at a freeze before any voice was silent (it now stays live until something is held); crossing into or out of whisper burst up to 20 dB too loud (the carrier's whitening lagging the change), and other zone crossings clicked: every voice model change now fades out on the old model, changes in the silence and fades back in, about 50 ms (fork ceb9bba).

## Controls and display

- **Button gestures:** "Not fantastic, but we're working with limited inputs." A tap freezes on the press, so a 1 s hold freezes for that second, and two quick taps read as a double-tap.
- **Calibration** on a 10 s hold since fork 3bd97f1 (3 s before; it was entered by accident once, and it only tunes the Level 1 CV and offsets).
- **The web simulator's own controls** for what the button does: the page is "a learning tool and should surface functionality", and gestures are awkward with a mouse.
- **The web simulator's sequencer and zone drag** (lab a9bb25d, 2026-11-08): "It'll frequently be the case in real usage that there's a sequence." The page steps Level 1 through random minor pentatonic notes (4, 8 or 16 steps, spread, tempo; Adam chose these controls); a key moves the root while it plays. At first it turned the Level 1 knob, which the firmware smooths (about 6 ms), so each step glided briefly, where a sequencer into the Level 1 CV jumps (CV changes over 0.4 semitones are taken at once); since lab dadb21a it drives a simulated Level 1 CV (1 V an octave, also a slider beside the Algorithm CV), the knob setting the root. The Algorithm section's position-in-zone bar drags the knob within its zone only.
- **LED colours:** the channel vocoder's lime was too close to the vocoder's green; orange since fork ceb9bba.

## Open and backlog

- The formant filter's Timbre (above).
- Timbre in the channel zone's freeze when nothing is scanning.
- An "autotune" zone that forces snapping; feminization and masculinization (pitch and formants moved separately).
- The LPC-10 chip sound and the bowed strings as digital effects.
- Smear as an axis on other zones.
- Record and replay of frames on the button; syllable triggers on the aux output.
- Noise without pitch on the module; input 1's frequency modulation.
- On the module: whether an unpatched Algorithm CV reads within 0.2 V of 0 V (if not, the freeze switch would always think a CV is patched).
