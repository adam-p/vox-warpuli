# Warps LPC: hardware testing

What is still to be heard or checked on the module, and what has been. Firmware is `eurorack/build/warps/warps_lpc_vocoder.wav` unless an item says otherwise. Verdicts and the reasons behind changes go in `design-history.md`; this list only tracks what is tested.

## To test

- **The knobs jump on release after a hold** (fork 6c9f1e7): after hold and turn Algorithm or Timbre, letting go puts the zone or Timbre straight where the knob now points, with no waiting for the knob to pass back.

## Tested

- **Hold and turn Algorithm shows trigger green** (fork d135500, 2026-11-17), apart from the whisper zone's cyan on the same half of the knob: "Green and cyan read very different."
- **The module powers up with the freeze switch off** (fork d135500, 2026-11-17): "No longers starts up frozen."
- **The FM carrier at depth 0.6, movement 0.2 every 10.7 s, and its eleven ratios** (fork 4231686, 2026-11-17): "Sounds good. I don't see diag flashing anywhere with FM carrier (all algos, all timbre positions)." The ratios: "Good. I enjoy the range of sounds (including the inharmonics)." Earlier, the small LED's amber against the swarm's yellow: "Amber doesn't read much different, but it's probably okay." (2026-11-15).
- **The button's hold steps the carrier on release** (fork 4231686, 2026-11-17): "Holding is generally a bit fiddly. But fine."
- **Hold and turn Timbre (the FM ratio) and Algorithm (gate or trigger)** (fork 4231686, 2026-11-17): "Works." Trigger's orange looked like the chords zone's yellow on the same half of the knob: green since fork d135500.
- **Input 1 works the freeze switch, trigger mode** (fork 4231686, 2026-11-17): "Works." Gate mode (2026-11-16): "Seems to freeze reliably, but basically doesn't unfreeze" was the module set to gate.
- **A trigger in input 1 toggles the freeze switch** (test firmware warps_trigger_toggle.wav, fork branch input1-trigger-freeze f451839, 2026-11-15): "The gate and trigger freezes on the module get weird and interesting at audio rates. I'll have more to say about that later."
- **Input 1's edges work the freeze switch** (test firmware warps_trigger_freeze.wav, fork branch input1-trigger-freeze 27803e8, 2026-11-13): "Works well. I tried it with button-press triggers, flicking a joystick, LFO, and audio-rate. All seemed correct."
- **The Aux output delayed 26 ms** (fork d27edd9, 2026-11-13): mixed with the main output, onsets line up (within 4 ms in the simulator): "Sounds good."
- **Timbre on the channel vocoder's freeze switch** (fork 8b6b058, diagnostic 80db2b7, 2026-11-13): Timbre's band effects work on the held bands, glide fixed at 50 ms. No yellow or red on the diagnostic build. "It sounds good. Maybe more gentle/subtle than I might pick myself, but... I seem to have a bad tendency to overdo things. Let's live with it."
- **The formant filter's dirty end without the stutter** (fork 71ded46, 2026-11-13): "Good."
- **Constant zone colours** (fork b0004be, 2026-11-13): "Good."
- **Timbre's neutral flash** (fork cd44af6, 2026-11-13): "Works."
- **Level 2 CV's dB per volt** (2026-11-13), a triangle on the Aux output on the Mordax, the knob set for 2 V peaks: about 0.75 V of CV doubled it to 4 V, about 1.1 V tripled it to 6 V. At 10 dB a volt the bare gain needs 0.60 V and 0.95 V; the Aux output's soft clip adds about 0.7 dB at 4 V and 2 dB at 6 V if full scale is about 8 V peak (assumed), which makes 0.68 V and 1.15 V: within reading accuracy. A cleaner check, if wanted: 0.5 V peaks, where the soft clip stays out of it (double at 0.60 V, ten times at 2.0 V).
- **The freeze switch holds the followed pitch** (fork 8a276d0, 2026-11-13): with follow on, scanning moves the melody with the words: "Seems good."
- **An unpatched Algorithm CV** (2026-11-12): the freeze switch still scans with the knob: "Seems okay."
- **The choir's digital effects at the formant filter's pretty end:** closed 2026-11-12, not at the pretty end ("Okay.").
- **The formant filter's pretty end** (forks 5e6d88b, d0d4c14, 2026-11-12): "I think it's okay."
- **The channel vocoder's Timbre, for sound** (fork d912e5a, 2026-11-12): "Good."
- **The choir's plain saw centred on noon** (fork cd44af6, 2026-11-12): "Sounds and feels fine."
- **The vocoder's neutral position** (fork cd44af6, 2026-11-12): "It's fine. The neutral zone feels a touch big, but okay."
- **The chords zone's yellow** (fork cd44af6, 2026-11-12): "Looks somewhat like orange, but they're not next to each other, so that's fine."
- **The knob's freeze at both Algorithm ends:** Adam (2026-11-12): established earlier with the diagnostic builds.
- **The Aux output: the dry voice** (fork 3713215, 2026-11-12): "Good."
- **Level 2 CV as an envelope** (fork 000b4b6, 2026-11-12): with the knob fully CCW the CV is a VCA (0 V silent, 5 V unity). "It's good... as long as the input 2 natural level is eurorack-level." Its dB-per-volt scale elsewhere on the knob: see Level 2 CV's dB per volt.
- **Chords zone's noise voice** (2026-11-12): "Sounds fine."
- **Whisper** (2026-11-12): "Sounds fine. It can get pretty loud, but I think that's just how it is." Earlier (fork e6b64c8): no yellow on the diagnostic build.
- **Formant filter CPU** (fork e6b64c8, diagnostic build): "Formant still has some yellow flashes, but no red."
- **Channel vocoder CPU** (fork cfd5317, diagnostic build): "Channel vocoder CPU fix is good."
- **Pitch tracker fixes** (fork 174f9c8): "the pitch-follow fixes are pretty good".
- **The Aux output's source against the original** (fork 3713215, Plaits direct and through the Aux output, Level 2 at about 10:30): "I can hear the difference, but it's very slight. With actual voice I can barely, barely hear the difference."

## Found while testing, to design

- **Timbre's neutral flash follows CV** (2026-11-23): "While turning timbre and CV is going to timbre, the algo knob will flash at positions other than the true neutral. CV should be ignored for the flash indicator." The flash tests Timbre with its CV added (`Modulator::timbre_neutral()` reads `parameters_.variation`), not the knob alone.
- **The formant filter's clockwise end flashes yellow a lot, and red briefly at a zone switch** (diagnostic build, 2026-11-23): "The formant zone with timbre in the CW gets a lot of yellow flashing. I've only managed to see red for a quick moment when switching zones." Yellow is an analysis in time but over 6 of its 8 ms; red is one late (a hop missed). The red flash while trying modulation (below) may be the same thing, if the modulation reached Algorithm and switched zones.
- **The output is too quiet** (2026-11-23): "When I take Plaits output and adjust my headphones to a comfortable level and then switch to listening to Warps, it's too quiet. If I turn up input-2 level enough to get it loud enough, then it's distorting the voice." Measured on fortuneteller with the web build at the level the vocoder is tuned for: the louder half of the speech at about -30 dBFS, peaks at about -14 dBFS. The LPC vocoder's output soft clip (`SoftClip(x * 1.5) / 1.5`) tops out at -3.5 dBFS, so turning Level 2 up runs into it.
- **Level 2 at noon overdrives** (2026-11-23): "I feel like noon on input-2 level should be 'right for eurorack level', rather than the overdriven thing that's happening there now." Noon is +10 dB, and a 10 Vpp voice needs about -12 dB (8:15).
- **A red diagnostic flash while trying modulation** (2026-11-22, to reproduce): "I saw some diag red flash yesterday while messing with modulation." What was patched to which input is not yet known.
