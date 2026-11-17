# Warps LPC: blog ideas

Points worth writing up some day, with what backs them. The design history (`design-history.md`) has the full record.

## The freeze holds a mouth, not a recording

Adam (2026-11-16): "Is there something interesting and different about how we scan/scrub when we freeze, versus if it's done with real voice? ... Does a voice sample have a certain granularity and at a certain speed it's going to sound granular? Whereas we're playing a captured analysis of voice that has no real minimum resolution and stays smooth everywhere?" He was right.

Scrubbing a recording (tape, or a granular sampler like the Phonogene or Morphagene) works on the sound wave:

- Tape-style: the scrub speed is the playback speed, so it is also the pitch. Slow down and the voice drops and darkens; stop and it is silent.
- Granular: short chunks of the wave (grains, often 20 to 100 ms) replay from the scrub position. Parked, the same grain repeats, audible as a stutter or buzz at the grain rate; consonants loop ("s-s-s"), and whatever pitch was in the grain repeats with it. The grain size is the granularity.

The freeze switch stores no wave. Every 8 ms hop it keeps a description of the voice: the LPC filter (the shape of the mouth, 40 reflection coefficients), its level, how noisy it was, the note being followed, and in the formant filter zone F1 and F2. The sound itself is always the carrier, running continuously at its own pitch. So:

- Parked, nothing repeats: the mouth shape holds, a steady vowel or a sustained hiss in a consonant, with no loop and no buzz.
- Moving, it glides: neighbouring frames are interpolated, so the mouth slides from shape to shape. Scrub speed changes only how fast the mouth moves, never the pitch (but with the pitch following the voice, where the note kept with each frame moves with it).
- There is a resolution, but it is soft: each frame is an analysis of 24 ms, so fast events (a "t" or "k" burst) are smeared before any scrubbing, and nothing finer can be found by scrubbing slowly; but nothing sounds stepped either.
- Scanned at audio rate (the Algorithm CV), the filter itself moves very fast: sideband-like tones, not granular clicks.
- The one true grain in the firmware is the knob's freeze at either end of the Algorithm knob: two pitch periods of the voice's own excitation, repeated at the pitch. That is why it sounds different from the freeze switch.

Code: `LpcVocoder`'s scan ring (`ScanFrame`, `KeepScanFrame()`, `ScanFrames()` in `warps/dsp/lpc_vocoder.h`); the channel vocoder's ring of band levels (`warps/dsp/channel_vocoder.h`), the same idea with 20 band levels in place of the filter.
