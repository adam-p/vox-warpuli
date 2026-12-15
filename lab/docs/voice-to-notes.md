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
- **The grid** (`ToGrid()`): how early or late the singer is throughout is learned the same way as the tuning, up to a quarter of a step, and taken off before the starts are rounded.
- **Velocity:** 1.5 per dB, around 90 for the median note.

## Against people's transcriptions

`evaluate.py`: vocadito, 40 recordings of solo singing with words, each transcribed by two people. A note is right if it starts within 50 ms of the person's and is within half a semitone. The settings were tuned on half the singers; these are the other half's F1 scores (1 is perfect):

| | Notes | Notes, with their ends | Starts alone |
|---|---|---|---|
| Ours | 0.740 | 0.624 | 0.807 |
| Basic Pitch 0.4, its defaults | 0.475 | 0.308 | 0.557 |
| The two people, against each other | 0.732 | 0.641 | 0.815 |

Without folding slides ours is 0.753: in ordinary singing some quick notes are real ones.

## Against a known melody

`compare_melody.py`: Adam's `happy_birthday` recording, sung with its words to a guide at 80 BPM, so the right 50 notes and their times are known (the program reads all 50 from the guide itself). On a grid of sixteenths:

| | Right | Wrong pitch only | Wrong step only | Both wrong | Missing | Extra |
|---|---|---|---|---|---|---|
| As found | 29 | 10 (8 by a semitone) | 2 | 6 | 3 | 8 |
| Moved to the melody's scale (E-flat major) | 33 | 6 (2 by a semitone) | 5 | 2 | 4 | 9 |

- **The semitone errors are mostly the singing:** several notes are 0.5 to 0.9 of a semitone from the guide's, after which rounding can only guess. The song's scale, when it is known, settles most of them.
- **The extra notes** are mostly slides into a note and the voice's low creak as a phrase ends.
- **Basic Pitch,** given the best time offset of those tried, gets 20 right, with 57 extra.
- The 0.1 s for slides was chosen on this one recording, so these counts flatter it. Adam's new recordings are the test.

## Open

- Whether "da" does better than words, and humming how much worse.
- The scale: use the song's when it is set, find it from the notes, or leave them as found.
- The low creak at the ends of phrases.
