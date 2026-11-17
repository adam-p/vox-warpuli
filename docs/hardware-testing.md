# Warps LPC: hardware testing

What is still to be heard or checked on the module, and what has been. Firmware is `eurorack/build/warps/warps_lpc_vocoder.wav` unless an item says otherwise. Verdicts and the reasons behind changes go in `design-history.md`; this list only tracks what is tested.

## To test

- **The FM carrier at depth 0.6, movement 0.2 every 10.7 s** (fork 4231686; depth 0.6 since f91536d; at 0.3 in fb7ba96, Adam (2026-11-16): "It makes the voice quite muddy (through a distant tunnel; maybe not unexpected for FM -- "tubes"), even at the most neutral settings. Not good. The formant shift within the algo knob range is almost unnoticeable. ... I'm not sure it's earning its keep."): fifth on the button's hold (saw, swarm, noise, FM, external); its sound in each zone; the small LED's amber against the swarm's yellow: "Amber doesn't read much different, but it's probably okay." (2026-11-15). CPU with the diagnostic build (`warps_diag_late.wav`, diagnostic 1da0326), the channel vocoder's dirty end with FM the heaviest (modelled 70%).
- **The button's hold steps the carrier on release** (fork fb7ba96), not at the second while held.
- **Hold and turn Timbre: the FM ratio (eleven steps since fork 4231686; a ratio saved before reads as another one); hold and turn Algorithm: gate or trigger** (fork fb7ba96): the main LED's colours and the dark blink at each step; the knob's pickup on release (Timbre or the zone stays until the knob passes back through its place); the freeze switch back as it was; both settings kept over a power cycle.
- **Input 1 works the freeze switch** in the main firmware (fork fb7ba96): trigger and gate, as on the test builds. Adam (2026-11-16): "Seems to freeze reliably, but basically doesn't unfreeze"; the module was in gate mode ("Yes, that was the problem"). Trigger mode still to hear.

## Tested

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

Nothing open.
