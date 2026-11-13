# Warps LPC: hardware testing

What is still to be heard or checked on the module, and what has been. Firmware is `eurorack/build/warps/warps_lpc_vocoder.wav` unless an item says otherwise. Verdicts and the reasons behind changes go in `design-history.md`; this list only tracks what is tested.

## To test

- **The Aux output: the dry voice** (fork 3713215): input 2 after Level 2's gain, the boost and the gate, in every zone. Alone, and mixed or crossfaded with the main output.
- **The formant filter's pretty end** as re-tuned (forks 5e6d88b, d0d4c14), and Timbre's squared curve (fork 7dbebdc; a cube was offered if it still comes on too fast).
- **The choir's digital effects at the formant filter's pretty end** (prototype https://claude.ai/artifact/Bw8gPW7e4vDzyXgPXHFek3): Adam was "going to mess around with them some more".
- **The channel vocoder's Timbre** (fork d912e5a): heard for CPU (no red, fork cfd5317), not yet judged for sound.
- **An unpatched Algorithm CV:** whether it reads within 0.2 V of 0 V; if not, the freeze switch always takes the CV as patched.
- **The knob's freeze at both Algorithm ends** (thresholds 0.002 and 0.004, fork ceb9bba): where on the dial it turns blue.

## Tested

- **Level 2 CV as an envelope** (fork 000b4b6, 2026-11-12): with the knob fully CCW the CV is a VCA (0 V silent, 5 V unity). "It's good... as long as the input 2 natural level is eurorack-level." Not checked: the dB-per-volt scale elsewhere on the knob (a sine on the Aux output measured on the Mordax would do it).

- **Chords zone's noise voice** (2026-11-12): "Sounds fine."
- **Whisper** (2026-11-12): "Sounds fine. It can get pretty loud, but I think that's just how it is." Earlier (fork e6b64c8): no yellow on the diagnostic build.
- **Formant filter CPU** (fork e6b64c8, diagnostic build): "Formant still has some yellow flashes, but no red."
- **Channel vocoder CPU** (fork cfd5317, diagnostic build): "Channel vocoder CPU fix is good."
- **Pitch tracker fixes** (fork 174f9c8): "the pitch-follow fixes are pretty good".
- **The Aux output's source against the original** (fork 3713215, Plaits direct and through the Aux output, Level 2 at about 10:30): "I can hear the difference, but it's very slight. With actual voice I can barely, barely hear the difference."

## Found while testing, to design

- **Main LED showing Timbre's position, especially its neutral** (2026-11-12): "It would especially be good if it could, somehow, indicate the neutral position. Because I always forget which have a noon neutral or CCW neutral."
- **Choir and chords LED colours** (2026-11-12): "Choir and Chords should have more distinct colours." Now magenta (255, 0, 255) and violet (128, 0, 255).
