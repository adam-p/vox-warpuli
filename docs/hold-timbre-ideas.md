# Warps LPC: ideas for hold+Timbre

A brainstorm (2026-11-17) for Adam's request: "Do some brainstorming about what hold+timbre could do. Go broad and deep". Nothing here is built or prototyped. Once something is decided, the decision and its reasons go to `design-history.md`; anything set aside that a fork-er might want goes to `forker-notes.md`.

## Prototype

Adam (2026-11-17): "Don't worry too much about how to organize it yet. We'll start with assuming all the knobs, split in half. (So, noon, etc.)" and "prototype everything that might sound interesting, without worrying about how to put it on knobs."

The page https://claude.ai/artifact/B4EQCwPbmPpN6k8Ns6r7ZT (fork d135500 plus scratchpad `variant_hold_timbre`: `patch.py`, `warps/dsp/hold_timbre_prototype.h`, `page.py`, `check.py`, `calibrate.py`, `browser_check.mjs`) has 34 test controls in six groups (saw, swarm, noise, external carrier, every carrier, syllables). At their defaults it is sample-identical to the firmware for every carrier in every zone. Where a control moves the level, it is matched within about 1 dB on fortuneteller in the vocoder zone. The syllable pluck and the talking string are matched at the pluck instead, then decay.

Left out: the glottal pulse (whitening erases what it changes), two detuned saws (the swarm), the dry voice blend (a mixer does it) and the voice as its own carrier (too big for a page). Found while building it: `sibilance` over 1 took the square root of a negative number in `LpcVocoder::Process()`; and `dispersion` at its old strength (8 stages, up to 0.75) changed nothing measurable, so the page has 16 stages up to 0.95.


- **Now:** hold the button and turn Timbre past 0.02, and Timbre picks the FM carrier's ratio (eleven steps, ×0.5 to ×5). With the saw, swarm, noise or external carrier it changes nothing you can hear.
- **Adam's starting points:**
  - "I'd like us to think about shift+timbre for the other internal oscillators. Different wave shapes for saw seems obvious...?"
  - "I think that hold+timbre can/should always have a not-quite-performance effect -- it's a pretty easy gesture."
  - "I feel like hold+anything is more of a patch-time configuration thing than a performance-time thing -- although that's less true for hold+timbre."
  - On the module: "Holding is generally a bit fiddly. But fine."
- **What the gesture already gives any setting:**
  - It is heard as the knob turns.
  - The main LED shows it while held.
  - It is saved over a power cycle.
  - Timbre's own job picks up again once the knob passes back through its place.
  - A press taps the freeze switch, but the knob moving undoes that.

## What shapes the ideas

1. **Whitening keeps a carrier's pattern of harmonics but erases its tilt.** The carrier's order-4 whitening (`LpcVocoder::Whiten()`) flattens the broad slope of the spectrum and keeps the detail. I modelled it on carriers at 110 Hz (scratchpad `hold_timbre/whitening_survival.py`: pre-emphasis 0.95, order 4, a 768-sample window), comparing harmonics 1 to 50 against the plain saw's:

   | Change to the saw | Before whitening | After whitening |
   |---|---|---|
   | Darker (one-pole low-pass at 800 Hz) | 13.8 dB tilt | −0.9 dB: gone |
   | Brighter (+6 dB an octave) | −16.4 dB tilt | −6.6 dB: mostly gone |
   | Square (pulse 50%) | even harmonics missing | the same |
   | Pulse 25% | every fourth harmonic missing | the same |
   | Pulse 10% | harmonics differ by 12.5 dB (standard deviation) | 12.5 dB |
   | Hard sync ×4.3 | harmonics differ by 8.0 dB | 8.1 dB |

   The saw and swarm are whitened in every LPC zone. Noise, FM and the external carrier are not whitened in the 🟩 vocoder and ⬜ formant filter zones, and the 🟧 channel vocoder never whitens (the details are `whiten` in `Modulator::Process()`). So **brightness ideas only work on noise, FM, the external carrier, or in the 🟧 channel vocoder**. Ideas that change which harmonics are there, or their pattern, work everywhere.

2. **CPU: only the 🟧 channel vocoder is tight.** Modelled worst blocks there, with a limit of about 72%: saw 68%, FM 70%, external 62%, swarm 72%. So the swarm has no room, though changing its constants costs nothing. Every other zone is at 50% or under.

3. **Three vocoder settings already exist, and no control reaches them.** They are in `LpcVocoder::Settings`: `sibilance` (noise blended into unvoiced frames, fixed at 1), `dispersion` (an 8-stage all-pass smearing the excitation, fixed at 0, never heard) and `tone` (the output shelf, fixed at 0.25). They would cost nothing to try.

4. **Saved settings have no free byte.** `State` is 4 bytes, all used, saved with the calibration (64 bytes together), and the flash load checks the size. A new setting either grows the block, which loses the calibration once unless `Settings::Init()` first tries the old size (a few lines), or packs into spare bits. The FM ratio needs only 4 bits of its byte.

5. **The 🟨 chords zone plays every note with the carrier.** A carrier setting therefore reaches up to 4 notes: 4 saws, or 28 with the swarm. Its cost multiplies there.

6. **Continuous settings suit a fiddly hold better than steps do.** No exact landing is needed, and turning one while holding is the "not-quite-performance" part. Neutral at noon (today's sound) with something different either way matches how Timbre already works in the zones, and noon is easy to find again.

## Listening notes (prototype version 3, 2026-11-19)

Adam: "Having all these controls makes me wish we were doing this on a module with like 20 knobs and 20 CV jacks. But constraints are fun too! (I guess.)"

- **Saw:**
  - Pulse: "I still don't love the pulse, although adjusting pulse width does have a bit effect on its intelligibility, etc."
  - Hard sync: "okay at low levels, but gets painful. It's maybe more of a distortion effect."
  - Sub octave: "nice."
- **Swarm:**
  - Spread: "cool."
  - Drift: "very subtle. Like, I can barely hear the effect. It's okay, but I'm not sure it needs to be adjustable."
  - Registers: "Enjoyable."
- **Noise:** "Some of those get painful. But maybe it's me."
  - Density: "cool."
  - Bursts: "okay."
  - Colour: "I don't mind colour towards the brown end, but the blue end is painful. I think I'd always leave it in the middle, but I could see it being useful."
  - Peak: "Meh."
- **External carrier:**
  - Whitened: "helps intelligibility a lot." Not loudness: on the saw source the page matches the whitened carrier's level to the unwhitened one's within about 0.4 dB (other sources may differ by a few dB).
  - Drive: "depends on what the carrier is. So, from 'meh' to 'good'. Doesn't wipe out the character of the carrier, which is good."
  - Fold: "Also depends on the carrier -- sometimes better than the drive, sometimes worse. Although with external carrier modification there's always going to be the question: why not do it before sending it to the module?"
  - Octave down: "Sometimes nice, sometimes distortion. At some point (~0.3) it kind of wipes out the tune of the pad carrier." (The flip-flop follows the strongest zero crossings, so a chord's several notes give it no one pitch to halve.)
  - Saw blend: dropped. "In many algos this is a very clean version of the voice, so it sounds a lot like mixing in the raw voice -- but not quite." It dominates early in the blend, and clashes with an external carrier whose pitch moves (the pad), since the saw plays Level 1's note. Following the external carrier's pitch would need a second pitch tracker on input 1. Measured in the M4 model: the tracker costs about 60,000 cycles a hop (0.36 ms of the 8 ms, about 0.5 ms on the module, 4.5% of the CPU) and about 4.3 KB of RAM, which would push the choir and formant filter zones past the analysis limit, and it can't follow a chord. Not pursued (Adam: "Agreed, let's not pursue it."). "I think we don't have this -- it's too much like just mixing in the raw voice. (Though in a world of infinite controls I'd probably keep it.)"
- **Syllables:** "It doesn't work well."
- **Every carrier:** "Oh my goodness. There's some really good stuff here, and it varies a lot with... every other variable -- carrier, algo, timbre, wav file, other experimental settings. I'll get back to this later."

## Listening notes, every carrier (prototype version 3, 2026-11-23)

Adam: "I'm not sure how I should be approaching these. Maybe I'll make listening notes and give a score out of 5."

- **Breath, 3/5:** "I think it's cool, but probably not a whole knob for it. Maybe folded into some of the distortion."
  - 🟩 Vocoder: "Makes it sound somewhat more evil. Interesting."
  - 🟧 Channel vocoder: "Makes it sound roomy and echo-y. Also makes the voice sound less robotic, which... could be good, but loses some of the character of the voice." Above about half, too much high frequency to enjoy.
  - 🟪 Choir counter-clockwise and 🟨 chords: "Makes it sound lower pitch; loses some of the high-ness. Makes it sound more realistic (again, mixed bag)."
  - 🟪 Choir clockwise and 🩵 whisper: no audible effect. The breath is shaped onto the internal carrier alone. Clockwise in the choir, 24 more saws and the octave layers join it after the breath; the whisper's excitation is its own noise, with the carrier only under it.
  - ⬜ Formant filter: "Somewhat noisy. Bit of a lower pitch feel."
- **Glide, 1/5:** "I think its utility is mostly with pitch-follow, since it's not that hard to slew incoming level-1 pitch. I could see that being valuable to someone, sometime, but not _that_ important." It didn't sound great on the recordings he tried.
- **Vibrato, 2/5:** "Maybe, slightly, okay. Not terribly noticeable." Uses: "add a little singer-ly feeling to spoken words that have a level-1 pitch melody", and vibrato on followed singing. It also makes the carrier's low-level pitch between words vibrate, which makes that noise more noticeable.
- **Jitter, 1/5 alone:** "Quite subtle, with the range in the page." "I can see it used as part of a distortion package, but it's not much of anything by itself."
- **Shimmer, 2/5 alone:** "Again, could be part of a distortion package. It's pretty good. A lot of noise, bit of harmonic. Kind of a lower, coarser noise than breath gives."
- **Fry, 3/5:** "a nice sounding sub-octave-ish thing. I could see it being part of a pretty package (but could also fit in with dirty)."
  - 🟩 Vocoder, Timbre at noon, saw: "Adds kind of a subharmonic. At the midpoint it kind of sounds like a lower and higher voice happening. At the far end the original higher harmonics are just about fully occluded."
  - 🟧 Channel vocoder a little clockwise, swarm: "Also adds some lower harmonic(s), but it interacts interestingly with the higher stuff. Also feels like it adds some noise timbre, but controlled."
  - The other octaves down, by other means: the fry makes every other period of the carrier quieter, so the octave below comes from the carrier itself, before the voice shapes it. The saw's sub octave (this prototype) adds a square at half the note to the carrier. The ⬜ formant filter's subharmonic adds a sine or square one or two octaves down to the output. The 🩵 whisper's fry (counter-clockwise Timbre) is its noise in bursts, at a rate down to three octaves under the note.
- **Sibilance, 0/5 in the formant filter:** "It's a tiny bit interesting, but mostly makes it sound worse." Not yet tried in the other zones. It acts in every zone that the LPC vocoder voices: 🟩 vocoder, 🟪 choir, 🟨 chords, ⬜ formant filter, 🩵 whisper (where it does nothing, the excitation being noise already), and the 🟧 channel vocoder only while frozen. The slider's 0.5 is today's firmware.
- **Dispersion, 2/5 alone:** "Even with Level 1 low it's hard to hear much of a difference. But some." Moving the slider: "I can hear the diff, but it's not a nice effect." "I almost think that this value is just better at higher than zero -- just as an improvement and not as an effect." It could go in a pretty or a dirty package; he doesn't know which. As a fixed default instead, tried in the 🟩 vocoder (2026-11-23): "I tried it out in vocoder just now and can't tell a difference." So no default and no package.
- **Tone, 1/5 alone:** "Effect is minor. The low end is muted and not great. Mid and high are okay, but not much of anything."
- **Smear, about 3/5:** "Certainly noticeable."
  - 🟩 Vocoder, saw, at about 0.2: "it's like a combination of a speech impediment and something weird happening in the throat."
  - 🟪 Choir: "Different than vocoder-saw, probably better."
  - "Also kind of talking-through-a-harmonica feeling in some places. Or kazoo."
  - Towards the slider's end: "has a tendency to make imperfections more obvious, which isn't great", and "sometimes feels like humming" (good).
  - "Probably more pretty than dirty, but it's still kind of distortion. I suspect that the degree of it we already have is probably enough, though I could see someone wanting this at some point." Today it is in the 🩵 whisper's counter-clockwise Timbre.
- **Syllables**, tried again: "It just misses too many and then stuff that should be there disappears."

### Adam's idea: hold+ chooses what Timbre does

"Maybe there will be categories of effects from these sliders -- like, 'distortion' and... uh... other things."

"Maybe the shift+turn stuff is config for what's on timbre -- which is the knob that is performable and CV-controlable. So, like, we're in a particular algo zone, we're at a particular point in the timbre knob (maybe, or maybe CCW or CW, or something), and then shift+blah changes the colour of where we are. So instead of our current 'digital distortion' at either end of the Choir algo, maybe something else can be dialed in."

In detail, loosely: per zone and Timbre position (interpolating between positions), hold+Level 1 selects one of the effects and hold+Level 2 sets its depth. For example: Choir, Timbre fully counter-clockwise, hold+Level 1 at 09:00 for breath, Level 2 fully clockwise for its most; then Level 1 at 10:00 to do the same for fry. Or: Level 1 sets the counter-clockwise end's effects and Level 2 the clockwise end's, each level knob's own halves being dirty and pretty.

His reservations: the user could pile on more than the CPU can handle ("maybe the 'late diag' build becomes standard"), and "it might be more work than I'm willing to do (I want to move on to other projects)."

What stands against the full version:

- **Level 2 as the depth repeats Timbre,** which already sweeps from noon to each end.
- **Hidden state:** about ten depths for each zone's two ends, more with positions between, and one RGB LED to show them. Afterwards there is no way to see what an end holds short of dialing it again.
- **The jump on release:** a borrowed knob's parameter goes to where the knob points (fork 6c9f1e7). Level 1 is the note and Level 2 the voice's level, so choosing an effect with them leaves the pitch or the level wherever the choice was.
- **Storage:** six zones, two ends, ten depths is 120 bytes; the settings (`State`) are 4 bytes beside the calibration in a 64-byte block. It would need its own flash sector.
- **CPU:** not measured. The every-carrier group's effects are each a few operations a sample (dispersion the most, 16 all-pass stages); the risk is in combining them with the per-carrier ones and the zones' own end effects.

Three sizes:

1. **Fixed packages:** design each zone's ends from these effects, by listening, replacing the end effects that sound weakest. No new controls and no hidden state. The packages have to be designed and liked for 2 and 3 as well, so this is a step towards them, not a dead end.
2. **Chosen packages:** a few packages per zone end (say four, each with an LED colour), hold+ choosing which one the end Timbre is on uses, Timbre still the depth. Six zones, two ends, 2 bits each: 3 bytes, so `State` grows to 8 bytes (loading the old size first, so the calibration isn't lost).
3. **The full editor,** as above.

Adam (2026-11-23): "Size 1, yes."

Adam, on scope: "we need to wrap this up soon, and we need to not let 'unbounded flexibility' turn into 'never get it to v1'."

**Prototype version 4** (Timbre packages, https://claude.ai/artifact/CxbXE8vyAmUakxSqCFxNxp, on fork 6c9f1e7). One package for each side of Timbre, in every zone, coming in from 0.04 off noon to full at the side's end, in proportion to the turn. Its zone effect setting either replaces the zone's own Timbre effect on that side (the default) or keeps it under the package. Replaced means the zone sits at its neutral place, except in the 🟪 choir clockwise, where it keeps the swarm, octaves and phaser and loses only the digital effect. 🟨 Chords always keeps its chord. The packages' starting amounts:

- **Rough:** breath 0.5, shimmer 0.6, jitter 0.8, and fry 0.3 over the second half of the turn.
- **Sub:** fry 0.5, and the octave under 0.6 (new: a square at half the note at the carrier's level, on any pitched carrier, not only the saw).
- **Hum:** smear 0.4 (in the ⬜ formant filter its own smear of F1 and F2, since the LPC vocoder's came out 8 to 12 dB loud there), fry 0.2.

Its packages drew only on version 3's every-carrier effects; the zones' own dirty and pretty effects could only stay under a package (zone effect *kept*), not go into one. Adam (2026-11-24): "I feel like the packages are missing some of the things (diry, pretty) that we already have implemented. Was that the intention? Or should we have our full complement of tricks to use?" It was a limit chosen to keep version 4 small.

In the 🟪 choir the carrier shaping now acts on the whole swarm, after it, so it is heard clockwise. With the packages at "as now", the page matches the firmware sample for sample (every carrier and zone, at neutral and both ends). Replaced, each package is within about 2 dB of the zone at neutral Timbre, except the 🟪 choir and 🟨 chords clockwise with FM, about 4 to 6 dB below, as the ends are today.

## The pickup (removed)

Since fork 6c9f1e7 a borrowed knob's parameter jumps to where the knob points when the button lets go (Adam: "Just have the knob adapt the new position after un-shifting. It's just less confusing."). What follows is why, and what the pickup meant while it lasted.

Until then, when the button let go of a knob it borrowed, the knob's own parameter kept the value it had at the press until the knob passed back through that place, so that letting go didn't jump the sound. On the module (2026-11-18) this left the zone stuck. Setting trigger had put Algorithm clockwise of noon, the zone had been the channel vocoder's, and turning among the clockwise zones never passed back through it. Nothing shows that a pickup is pending, and a tap doesn't clear it. Adam: "probably it's probably a case of 'not great, but the best possible'. However, it has implications for any hold+ features."

What it meant for any hold+ setting, and what jumping changes:

- A setting chosen by where the knob points (a half, a step) leaves the knob there. The further that is from the knob's place before the hold, the longer its parameter waits. A setting nudged by a small turn, or one whose neutral is near where the knob usually sits, leaves less to pick up.
- Every knob borrowed adds a parameter that can be waiting. Borrowing Level 1 or Level 2 as well (option D below) would add two more, and Level 2 waiting would hold the voice's level.
- With the jump, a hold+ setting chosen far from the knob's usual place moves the sound there on release: on Timbre, mid-performance, an abrupt change. Settings with today's sound at noon, set by small turns, keep that jump small. Adam (2026-11-19): "That knob behaviour change really affects its performance-ability -- because big jumps aren't okay. I'm fine with that, but it's worth noting. And this is one of the many things that a modder might want to change." (The pickup is described for fork-ers in `forker-notes.md`.)
- The other alternatives, not chosen:
  - The LED shows a pickup pending: more for the LED to say.
  - A setting changes by turning relative to where the knob was at the press, rather than by where it points: no fixed place on the knob to find a value.

## Four ways to organize it

- **A. The carrier's own knob.** Each carrier gets its own setting, saved separately; the FM ratio is already this. One meaning to remember: "hold+Timbre changes the carrier", and the small LED shows which carrier is on. My recommendation.
- **B. One setting for every carrier.** Simplest to remember, but the FM ratio would have to move or share the knob.
- **C. A second Timbre per zone.** Six hidden values, and sweeping Algorithm changes what the hold does. Adam: "hidden modes might as well not exist. Almost." Not recommended.
- **D. A plus the other knobs.** Level 1 and Level 2 could be borrowed the way Algorithm and Timbre are (`CvScaler::Lock`), each doing something near its own job:
  - Timbre: the carrier's character.
  - Level 1 (the pitch): glide or vibrato.
  - Level 2 (the voice's level): sibilance or the voice's gate.
  - Algorithm: input 1's freeze mode, as now.

  This gives the ideas that suit every carrier (below) a home without taking Timbre from the carriers.

## Ideas per carrier

Ranks are by expected sound and usefulness: high, medium or low.

### Saw

| Idea | What you'd hear | Survives whitening | Cost | Rank |
|---|---|---|---|---|
| **Pulse width** (counter-clockwise of noon: square, narrowing to about 5%) | Square: hollow, clarinet-like; with the even harmonics gone, every other point of the voice's formants is missing, so speech goes hollow and nasal. Narrow: thin, reedy, buzzy. | Yes | Trivial (polyBLEP at both edges) | High |
| **Hard sync** (clockwise: slave ×1 to ×8) | A fixed resonance at the slave's frequency: a second, fixed mouth under the voice's. ×2 to ×3 a nasal honk, ×6 to ×8 a whistly, metallic lead. It may fight intelligibility; that's what to listen for. | Yes | Small (polyBLEP at the reset) | High |
| **Breath** (noise gated by the saw's cycle, louder in one half of each period) | Breathy, airy singing: the way a real voice mixes air into its buzz. | Yes (it fills between harmonics) | Small | Medium-high; better for every carrier (see below) |
| **Sub-octave** mixed in | Weight under the voice. Overlaps the 🟨 chords zone's octave below and the ⬜ formant filter's sub. | Yes | Small | Medium-low |
| **Glottal pulse** (a Rosenberg or LF model, open quotient) | It mostly changes the tilt, which whitening erases: close to the saw. | Mostly no | Small | Low |
| **Two detuned saws** | The swarm already does this. | Yes | Small | Low |

Proposed: **noon is today's saw, counter-clockwise is pulse width, clockwise is hard sync.**

### Swarm

Today: eight saws spread ±12 cents (`kSpread`), each drifting up to 6 cents (`kDrift`).

| Idea | What you'd hear | Cost | Rank |
|---|---|---|---|
| **Calm to wild** (spread and drift together): counter-clockwise narrows to slow beating, clockwise widens to about ±50 cents with faster, larger drift | Calm: one big, slowly phasing saw. Wild: seasick, detuned tape, a cluster. | None: constants | High |
| **Registers**: the saws stacked in octaves (two each at −1, 0, +1, +2) or fifths | An organ-like stack. Overlaps the 🟨 chords zone. | None | Medium |

Proposed: **calm to wild, noon today.** It is the one setting the swarm can afford in the 🟧 channel vocoder.

### Noise

Today: white noise plus a resonant peak at four times the note. The peak is audible in the simulator but not on the module (parked).

| Idea | What you'd hear | Survives | Cost | Rank |
|---|---|---|---|---|
| **Density**: counter-clockwise thins the noise to sparse random impulses (dust or velvet noise, from about 20 a second up to white) | Each impulse rings the voice's filter, so the voice comes out as a hail of tiny clicks, each shaped like the vowel of the moment: a crackling radio, vinyl dust, a Geiger counter, rain that talks. Freeze it and scan for a crackling held vowel. | Yes | Trivial | **High: the most original of the lot** |
| **Pitched noise**: clockwise gates the noise in short bursts once per period of the note | A rasping, reedy pitched noise, between a whisper and a buzz: air through a reed. It gives the noise carrier the pitch the module doesn't hear now. | Yes | Trivial | Medium-high |
| **Colour**: brown to blue | Wind and rumble to hiss. Heard only where noise isn't whitened (🟩, ⬜, 🟧). | Partly | Trivial | Medium |

Proposed: **density counter-clockwise, white at noon, pitched clockwise.**

### FM

Keep the ratio. Adam on the module: "I enjoy the range of sounds (including the inharmonics)."

### External

| Idea | What you'd hear | Cost | Rank |
|---|---|---|---|
| **Whitened**: counter-clockwise whitens it, which today it isn't in the 🟩 vocoder and ⬜ formant filter | Today a dark pad makes a dark vocoder; whitened, any carrier comes out as bright and intelligible as the saw, its own colour gone and its harmonic pattern kept. A real patch-time choice. | None: the code exists (it is `whiten_carrier`) | High |
| **Drive**: clockwise soft-clips, then folds, the carrier before the vocoder | A sine or dull oscillator gains harmonics, and with them intelligibility; a pad grows grit. | Small | Medium-high |
| **Octave down** (a flip-flop on zero crossings, as octave pedals do) | A sub under monophonic carriers; chords glitch. | Small | Medium-low |
| **Blend with the internal saw** at the Level 1 or followed pitch | Thickens a thin external carrier. | Small | Medium |

Proposed: **whitened counter-clockwise, as now at noon, drive clockwise.**

## Ideas for every carrier

These don't belong to one carrier, so they need option B or D. With D, glide and vibrato fit hold+Level 1, and sibilance fits hold+Level 2.

| Idea | What you'd hear | Cost | Rank |
|---|---|---|---|
| **Glide**: the note slews over 0 to about 1 s | With a sequence, portamento. Following, it smooths the pitch tracker's jumps and makes a lazy singer. Reaches everything tuned to the note (ring modulation, the whisper's comb, the formant filter's overtones). | Trivial | High |
| **Vibrato with a delayed onset**: about 5.5 Hz, up to about ±50 cents, fading in once a note has been held about 300 ms, restarting at each new note | The way singers bloom into vibrato on a held note. A straight sequence comes out sung. | Trivial | High |
| **Humanize**: jitter and shimmer (period and level varying cycle to cycle), with period-doubling at the end | Natural to hoarse; at the end, vocal fry and growl (a subharmonic). | Each oscillator needs a per-cycle hook (saw, the swarm's eight, FM, the chords' voices); CPU small | Medium-high |
| **Breath** (as for the saw, on any pitched carrier) | Airy, breathy. | Small | Medium-high |
| **Sibilance** (exists): 0 to 2 | Counter-clockwise, the consonants' hiss is gone: only the vowels, a hummed, very musical vocoder. Clockwise, exaggerated "s" and "t". LPC zones only. | None | Medium: utility |
| **Dispersion** (exists, never heard): 0 to 1 | The all-pass chain smears each pulse of the carrier into a chirp: zappy, spring-like, laser. At full, each period becomes a sweep. | None | Unknown: the first thing to listen to, since it's free |
| **Tone** (exists): the output shelf, dark to bright | Utility. Adam has found high tones painful at the formant filter's pretty end. | None | Medium-low |
| **Smear** (the whisper's, in every LPC zone): the frames slewed over 20 ms to 2 s | A talking pad, underwater speech. Overlaps the whisper's smear and the channel vocoder's release. | Small | Medium |
| **Syllable-held pitch** (follow mode): the followed note held through each syllable | Each syllable one note: a stepped melody, a robot that changes note only on a syllable. The onset detector exists on the fork branch `aux-triggers`. | Small (Analyze) | Medium-high, follow only |
| **Syllable pluck**: the carrier's level struck at each syllable onset and decaying; hold+Timbre sets the decay | Staccato, plucked talking; with the noise carrier, percussive speech. | Small | Medium-high |
| **Dry voice blended into the main output** | Utility; a mixer does it. | Small | Low |

## Bigger than a setting

- **The voice as its own carrier:** the knob freeze's grain, run live. The voice's own excitation, re-pitched to Level 1 or a sequence, so your own voice, with its own rasp, sings the sequence: a crude harmonizer or autotune. It would be a sixth carrier on the button's hold, not a setting. The knob freeze builds its grain once, in one heavy hop (Analyze about 6 to 7 ms of its 8), so a live version needs a cheaper method: pitch-synchronous overlap-add of the analysis's prediction error. The sound potential is high, and so is the work.
- **A talking string:** a Karplus-Strong string plucked at each syllable onset, as a carrier: a talking harp. Adam liked the plucks prototype (2026-11-08) but heard it as disharmonious in follow mode; plucking per syllable at the followed note would avoid that.

## My picks

- **hold+Timbre, the carrier's own knob (A),** all with today's sound at noon:
  - Saw: pulse width counter-clockwise, hard sync clockwise.
  - Swarm: calm to wild.
  - Noise: density counter-clockwise, pitched clockwise.
  - FM: the ratio, as now.
  - External: whitened counter-clockwise, drive clockwise.
- **If the other knobs are borrowed too (D):** hold+Level 1 for glide counter-clockwise and vibrato clockwise, none at noon; hold+Level 2 for sibilance.
- **Prototype order:**
  1. The free ones, in a simulator page: dispersion, sibilance, the swarm's spread and drift, the external carrier's whitening.
  2. The saw's pulse width and sync, and the noise's density and pitched bursts.
  3. Glide and vibrato.
- **The LED while held:** continuous settings need a continuous display. For example the carrier's colour fading towards white on one side of noon and towards red on the other, dark for 100 ms when crossing noon, as Timbre's neutral flash does.

## To decide

1. How to organize it: A, B, or D.
2. Two-sided settings with today's sound at noon, or one-sided?
3. Which ideas to prototype first.
4. Adam's idea of hold+ choosing what Timbre does: fixed packages (decided 2026-11-23), then dropped before listening to version 4 (2026-11-24): "I've decided that I don't want to do this 'timbre packages' stuff -- maybe later, but much later. I want to get to wrapping this up -- I don't need to spend hours more making things hypothetically better for other hypothetical users. It's interfering with me using it myself."

Which effects belong in the module at all (Adam, 2026-11-24): "we should probably only offer effects that are somehow special to our voice synthesis. Like, if someone wants fuzz distortion, they can apply that effect outside the module -- but there are (surely) effects that can only be done within our model space, rather than afterwards to the audio signal. ...On the other hand, I don't feel strongly about this. And I think we've been doing like this all along." Of the effects tried here, those that act on the excitation (breath, shimmer, jitter, fry, the octave under) or on the voice's envelope (smear) can only be done inside; an external carrier's drive and fold could be done before input 1, as Adam noted of the fold.
