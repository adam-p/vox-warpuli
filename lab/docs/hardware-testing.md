# Warps LPC: hardware testing

What is still to be heard or checked on the module, and what has been. Firmware is the latest release's WAV (`build/warps/vox-warpuli.wav`, release v1.0) unless an item says otherwise. Verdicts and the reasons behind changes go in `design-history.md`; this list only tracks what is tested.

## To test

- **The knobs jump on release after a hold** (fork a763b6a): after hold and turn Algorithm or Timbre, letting go puts the zone or Timbre straight where the knob now points, with no waiting for the knob to pass back.

## Tested

- **The 🟦 knob's freeze plays an external carrier** (fork de2a826, 2026-11-28): "I think that it's better this way."
- **The 🟪 choir with an external carrier, and FM crossing 0.525** (fork c1cf091, 2026-11-28): passing noon with an external carrier, "no clicking now"; the phaser, "Okay."; FM crossing 0.525, "I don't hear a click."
- **The 🟪 choir's ensemble of an external carrier** (branch `choir-external-ensemble`, then fork c1cf091, 2026-11-28): "The ensemble sounds good."
- **The external carrier whitened in the 🟩 vocoder and ⬜ formant filter** (fork c708d87, 2026-11-28): "The new whitening sounds good. Even if there's _some_ loss of carrier character, it still makes the voice much clearer -- and this is a voice synth/vocoder, after all. It allows for more successful use of more carriers."
- **Timbre's neutral flash ignores the CV** (fork 336b71b, 2026-11-27): "I think that the neutral flash is correct now."
- **The red diagnostic flash while trying modulation** (2026-11-27): "I haven't seen the red flash again, except when crossing boundaries. We can stop thinking about it for now." Crossing zones, a late hop falls in the silence between them (see the formant filter's CPU, below).
- **The output 10 dB louder** (fork 336b71b, v1.0). Against one Plaits model (2026-11-24): "I need to turn the input-2 level up to about 01:00 to match the Plaits level, and it's clearly distorting at that point." Against several (2026-11-27): "there are a lot where the Warps output holds is pretty equal. At about 11:00" (about unity gain), and there "Clean, to my ear." An output compressor tried for more loudness was shelved (`design-history.md`).
- **The formant filter's CPU on the diagnostic build** (fork a763b6a, 2026-11-23): "The formant zone with timbre in the CW gets a lot of yellow flashing. I've only managed to see red for a quick moment when switching zones." Yellow is an analysis in time but over 6 of its 8 ms; red, one hop late, at a switch probably in the silence between zones. Adam: "Don't bother checking the red flash. Doesn't seem to be a real problem."
- **Hold and turn Algorithm shows trigger green** (fork 279c5fc, 2026-11-17), apart from the whisper zone's cyan on the same half of the knob: "Green and cyan read very different."
- **The module powers up with the freeze switch off** (fork 279c5fc, 2026-11-17): "No longers starts up frozen."
- **The FM carrier at depth 0.6, movement 0.2 every 10.7 s, and its eleven ratios** (fork 63dc108, 2026-11-17): "Sounds good. I don't see diag flashing anywhere with FM carrier (all algos, all timbre positions)." The ratios: "Good. I enjoy the range of sounds (including the inharmonics)." Earlier, the small LED's amber against the swarm's yellow: "Amber doesn't read much different, but it's probably okay." (2026-11-15).
- **The button's hold steps the carrier on release** (fork 63dc108, 2026-11-17): "Holding is generally a bit fiddly. But fine."
- **Hold and turn Timbre (the FM ratio) and Algorithm (gate or trigger)** (fork 63dc108, 2026-11-17): "Works." Trigger's orange looked like the chords zone's yellow on the same half of the knob: green since fork 279c5fc.
- **Input 1 works the freeze switch, trigger mode** (fork 63dc108, 2026-11-17): "Works." Gate mode (2026-11-16): "Seems to freeze reliably, but basically doesn't unfreeze" was the module set to gate.
- **A trigger in input 1 toggles the freeze switch** (test firmware warps_trigger_toggle.wav, fork branch input1-trigger-freeze 6542549, 2026-11-15): "The gate and trigger freezes on the module get weird and interesting at audio rates. I'll have more to say about that later."
- **Input 1's edges work the freeze switch** (test firmware warps_trigger_freeze.wav, fork branch input1-trigger-freeze 5f849e7, 2026-11-13): "Works well. I tried it with button-press triggers, flicking a joystick, LFO, and audio-rate. All seemed correct."
- **The Aux output delayed 26 ms** (fork 7e06ca7, 2026-11-13): mixed with the main output, onsets line up (within 4 ms in the simulator): "Sounds good."
- **Timbre on the channel vocoder's freeze switch** (fork cf18acd, diagnostic 80db2b7, 2026-11-13): Timbre's band effects work on the held bands, glide fixed at 50 ms. No yellow or red on the diagnostic build. "It sounds good. Maybe more gentle/subtle than I might pick myself, but... I seem to have a bad tendency to overdo things. Let's live with it."
- **The formant filter's dirty end without the stutter** (fork ae873c7, 2026-11-13): "Good."
- **Constant zone colours** (fork 543f916, 2026-11-13): "Good."
- **Timbre's neutral flash** (fork 68e9aa0, 2026-11-13): "Works."
- **Level 2 CV's dB per volt** (2026-11-13), a triangle on the Aux output on the Mordax, the knob set for 2 V peaks: about 0.75 V of CV doubled it to 4 V, about 1.1 V tripled it to 6 V. At 10 dB a volt the bare gain needs 0.60 V and 0.95 V; the Aux output's soft clip adds about 0.7 dB at 4 V and 2 dB at 6 V if full scale is about 8 V peak (assumed), which makes 0.68 V and 1.15 V: within reading accuracy. A cleaner check, if wanted: 0.5 V peaks, where the soft clip stays out of it (double at 0.60 V, ten times at 2.0 V).
- **The freeze switch holds the followed pitch** (fork bfd7d86, 2026-11-13): with follow on, scanning moves the melody with the words: "Seems good."
- **An unpatched Algorithm CV** (2026-11-12): the freeze switch still scans with the knob: "Seems okay."
- **The choir's digital effects at the formant filter's pretty end:** closed 2026-11-12, not at the pretty end ("Okay.").
- **The formant filter's pretty end** (forks 6a1eeae, 7356ea0, 2026-11-12): "I think it's okay."
- **The channel vocoder's Timbre, for sound** (fork 0f81ae6, 2026-11-12): "Good."
- **The choir's plain saw centred on noon** (fork 68e9aa0, 2026-11-12): "Sounds and feels fine."
- **The vocoder's neutral position** (fork 68e9aa0, 2026-11-12): "It's fine. The neutral zone feels a touch big, but okay."
- **The chords zone's yellow** (fork 68e9aa0, 2026-11-12): "Looks somewhat like orange, but they're not next to each other, so that's fine."
- **The knob's freeze at both Algorithm ends:** Adam (2026-11-12): established earlier with the diagnostic builds.
- **The Aux output: the dry voice** (fork 76960fb, 2026-11-12): "Good."
- **Level 2 CV as an envelope** (fork 22b009f, 2026-11-12): with the knob fully CCW the CV is a VCA (0 V silent, 5 V unity). "It's good... as long as the input 2 natural level is eurorack-level." Its dB-per-volt scale elsewhere on the knob: see Level 2 CV's dB per volt.
- **Chords zone's noise voice** (2026-11-12): "Sounds fine."
- **Whisper** (2026-11-12): "Sounds fine. It can get pretty loud, but I think that's just how it is." Earlier (fork 99fef3f): no yellow on the diagnostic build.
- **Formant filter CPU** (fork 99fef3f, diagnostic build): "Formant still has some yellow flashes, but no red."
- **Channel vocoder CPU** (fork 84be576, diagnostic build): "Channel vocoder CPU fix is good."
- **Pitch tracker fixes** (fork fa9fe73): "the pitch-follow fixes are pretty good".
- **The Aux output's source against the original** (fork 76960fb, Plaits direct and through the Aux output, Level 2 at about 10:30): "I can hear the difference, but it's very slight. With actual voice I can barely, barely hear the difference."

## Found while testing, to design

- **The 🟦 knob's freezes** (2026-11-28; GitHub issue #6). Adam: "They're too similar don't sound wonderful. In particular, going from whisper to the CW freeze doesn't make sense. The CW freeze also seems to often have a kind of clicking within it that isn't great." Both ends run the same code; what differs is the zone turned in from. From the 🩵 whisper, the carrier and Timbre's job both change, and the whisper's Timbre neutral (noon) is full ring modulation at ×0.71 of the note in the freeze. The issue explains both freezes and lists candidates for the clicking, none checked.
- **🟨 Chords' Timbre with an external carrier** (2026-11-28, for later; GitHub issue #1). Adam: "Do something with chords algo timbre with ext osc (because it does literally nothing). The chords algo sound is still unique from the others, even in ext osc mode, so it should be used better. But I don't feel like tackling this now." With an external carrier there is no chord: Timbre's chord and voicing only choose the internal oscillators' notes.
- **The note with an external carrier** (2026-11-28; GitHub issue #2). Adam: "With ext osc, why do the level-1 intput and knob affect pitch in the vocoder zone, but that doesn't happen in any other algo? (Ignoring whisper, which doesn't use the ext osc.) With ext osc, why are the end-zone freezes not affected by carrier pitch, but only by level-1 input/knob? With those two things combined, we have a bigger problem: There's no sensible place to put the pitch." The firmware does not know an external carrier's pitch, and what it makes at a pitch itself goes by the note (Level 1's knob and CV, or the voice followed): the 🟩 vocoder's ring modulation (Timbre past 0.01, at a ratio of the note); the 🟦 knob freeze until fork de2a826 (the frozen voice's own glottal pulse repeated at the note's period, the carrier giving only its level; now the carrier, as the freeze switch's scan plays it); the ⬜ formant filter's subharmonic, overtones and plucks; and the sample-rate reductions of the 🟪 choir and the ⬜ formant filter's dirty end (at harmonics of the note). Level 1's CV is calibrated to 1 V/oct, so one pitch CV to both Level 1 and the external oscillator moves the carrier and all of these by the same interval, if the Level 1 knob is tuned to the external oscillator.
