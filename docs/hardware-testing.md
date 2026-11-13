# Warps LPC: hardware testing

What is still to be heard or checked on the module, and what has been. Firmware is `eurorack/build/warps/warps_lpc_vocoder.wav` unless an item says otherwise. Verdicts and the reasons behind changes go in `design-history.md`; this list only tracks what is tested.

## To test

- **Constant zone colours** (fork b0004be): the main LED no longer dims or brightens with Timbre in the vocoder and whisper zones (whisper now full cyan); an LFO on Timbre should no longer look like the freeze switch.
- **Timbre's neutral flash** (fork cd44af6): the main LED goes dark for 100 ms as the Timbre knob turns into the zone's neutral position (vocoder fully CCW; channel vocoder, choir, formant filter, whisper about noon; none in chords); only while the knob moves, never from Timbre's CV. Whether it is visible, and not too frequent.
- **The formant filter's pretty end** as re-tuned (forks 5e6d88b, d0d4c14), and Timbre's squared curve (fork 7dbebdc; a cube was offered if it still comes on too fast).
- **The choir's digital effects at the formant filter's pretty end** (prototype https://claude.ai/artifact/Bw8gPW7e4vDzyXgPXHFek3): Adam was "going to mess around with them some more".
- **The channel vocoder's Timbre** (fork d912e5a): heard for CPU (no red, fork cfd5317), not yet judged for sound.
- **An unpatched Algorithm CV:** whether it reads within 0.2 V of 0 V; if not, the freeze switch always takes the CV as patched.

## Tested

- **The choir's plain saw centred on noon** (fork cd44af6, 2026-11-12): "Sounds and feels fine."
- **The vocoder's neutral position** (fork cd44af6, 2026-11-12): "It's fine. The neutral zone feels a touch big, but okay."
- **The chords zone's yellow** (fork cd44af6, 2026-11-12): "Looks somewhat like orange, but they're not next to each other, so that's fine."
- **The knob's freeze at both Algorithm ends:** Adam (2026-11-12): established earlier with the diagnostic builds.
- **The Aux output: the dry voice** (fork 3713215, 2026-11-12): "Good."
- **Level 2 CV as an envelope** (fork 000b4b6, 2026-11-12): with the knob fully CCW the CV is a VCA (0 V silent, 5 V unity). "It's good... as long as the input 2 natural level is eurorack-level." Not checked: the dB-per-volt scale elsewhere on the knob (a sine on the Aux output measured on the Mordax would do it).
- **Chords zone's noise voice** (2026-11-12): "Sounds fine."
- **Whisper** (2026-11-12): "Sounds fine. It can get pretty loud, but I think that's just how it is." Earlier (fork e6b64c8): no yellow on the diagnostic build.
- **Formant filter CPU** (fork e6b64c8, diagnostic build): "Formant still has some yellow flashes, but no red."
- **Channel vocoder CPU** (fork cfd5317, diagnostic build): "Channel vocoder CPU fix is good."
- **Pitch tracker fixes** (fork 174f9c8): "the pitch-follow fixes are pretty good".
- **The Aux output's source against the original** (fork 3713215, Plaits direct and through the Aux output, Level 2 at about 10:30): "I can hear the difference, but it's very slight. With actual voice I can barely, barely hear the difference."

## Found while testing, to design

Nothing open.
