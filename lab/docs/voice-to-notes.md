# Voice to notes

Hum or sing a melody into the Deluge, and get a synth clip with its notes to edit. Adam (2026-12-15): "sometimes I hum things and then I need to laboriously pick out the notes that I have in my head -- it might be easier, maybe, to hum or sing those notes and then work from that as the starting point."

## Plan

1. A prototype on the computer (`lab/voice-to-notes`), in C++ that can move to the Deluge.
2. Adam judges it on his own recordings, made on the Deluge: a known melody on "da" with the metronome, the same hummed, the same on "da" recorded with playback stopped (the Deluge then takes the tempo from the loop's length), and something from his head.
3. Port it only if the result needs less fixing than entering the notes by hand. On the Deluge: a command in the audio clip's Actions menu (`audioClipActionsMenu` in `menus.cpp`) that makes a synth clip of the same length. Offline, so its CPU use hardly matters, and the audio clip stays.

Searched 2026-12-15: no such feature or request in the Deluge community firmware's issues. The Deluge's own `Sample::determinePitch()` finds one pitch for a whole sample.

## How it works

`voice_to_notes.h`, on the whole recording at 32 kHz:

- **Each hop (8 ms) is measured:** its pitch with the vocoder's `PitchTracker`, its level from 150 Hz to 1 kHz (the band from the syllable triggers: see the design history), and how far that level dips under the louder hops either side of it.
- **The singer's tuning** is the circular mean of the steady hops' fractions of a semitone, as in the snapped following prototype, over the whole recording.
- **A Viterbi search** finds the cheapest sequence of notes and rests. A hop costs by how far its pitch is from its note; starting a note costs a fixed amount, less where the level dips (a consonant). So a glide doesn't become a run of notes, and a repeated note is split only at a dip.
- **Slides:** a note under 0.1 s that runs straight into a longer one is folded into it.
- **Velocity:** 1.5 per dB, around 90 for the median note.

With the tempo known (`ProcessOnGrid()`, for a recording made to a click), the search is told more:

- **Notes start only on the grid's steps,** so a slide up into a note can't become a note of its own. How early or late the singer is throughout is learned as the tuning is, up to a quarter of a step.
- **Each step is asked whether a syllable starts there,** by how far the level dips in seven bands from 150 Hz to 6 kHz, averaged, plus how much the spectrum's shape changes. It is looked for 65 ms before the step: singers put the vowel on the beat, and the consonant before it. Its windows are 16 ms, longer than a low voice's period (with 4 ms ones, the pulses of a 110 Hz voice look like syllables).
- **A start can cost less than nothing.** Otherwise the same pitch going on is always cheaper than repeating it, and no evidence could split a repeated note.
- **The tuning and the major key** are the ones that make the whole phrase cheapest, a note outside the key costing extra.
- **A hop counts less while its pitch slides.** On the grid only: without one it made the scores below worse.

## Against people's transcriptions

`evaluate.py`: vocadito, 40 recordings of solo singing with words, each transcribed by two people. A note is right if it starts within 50 ms of the person's and is within half a semitone. The settings were tuned on half the singers; these are the other half's F1 scores (1 is perfect):

| | Notes | Notes, with their ends | Starts alone |
|---|---|---|---|
| Ours | 0.740 | 0.624 | 0.807 |
| Basic Pitch 0.4, its defaults | 0.475 | 0.308 | 0.557 |
| The two people, against each other | 0.732 | 0.641 | 0.815 |

Without folding slides ours is 0.753: in ordinary singing some quick notes are real ones.

## Against a known melody

Adam's recordings on the Deluge (2026-12-15, its own mic, headphones, 98 BPM; `recordings/humtest`, not in git): "Row, Row, Row Your Boat", 27 notes over 4 bars, on a grid of eighth-note triplets. And the older `happy_birthday`, sung with its words to a guide at 80 BPM, 50 notes on a grid of sixteenths. `tune_grid.py` tunes the grid's settings with one recording left out, then scores that one:

| | Right | Of | Missing | Extra |
|---|---|---|---|---|
| "Da" | 22 | 27 | 0 | 1 |
| Sung with its words | 19 | 27 | 1 | 3 |
| Sung, recorded with playback stopped | 18 | 27 | 2 | 3 |
| Hummed | 10 | 27 | 10 | 1 |
| Happy Birthday, sung with its words | 36 | 50 | 2 | 17 |

Right is the pitch and the step both (the third after moving everything up a semitone: with no reference, Adam sang about that much flat). The rest of the 27 or 50 have the wrong pitch or step, mostly by one. These flatter it a little: four of the five are one tune, all are one singer, and the method was designed while looking at them.

- **Before the grid mode,** the first four takes got 13, 11, 6, and 10 right, with 6 to 11 missing: the "merrily" repeats merged, and slides of 2 to 5 semitones up into notes became notes.
- **Humming loses the repeats for good:** in the spectrum there is nothing between the three notes of a hummed "merrily".
- **Basic Pitch** on `happy_birthday`, given the best time offset of those tried: 20 right, 57 extra.

What separates a syllable from a held note on these takes (how often a start's measure beats a held step's): the dip below 800 Hz alone 79 to 80%, the dip over all seven bands 82 to 90%, and with the change of the spectrum's shape 87 to 92% ("da", and sung with words).

## Open

- **Something from Adam's head,** the use this is for, isn't recorded yet, nor any second tune on "da".
- **Triplets or sixteenths** has to be a setting: how tightly the starts cluster on each grid picked wrongly for `happy_birthday` and for "da".
- **Note lengths** are cut short where the voice stops early; nothing has been scored on lengths.
- **Extra notes** as a long note ends, and in sung words.
- **Minor keys:** the key is found as a major one, so a natural minor tune should fit its relative major; a raised seventh costs extra.
