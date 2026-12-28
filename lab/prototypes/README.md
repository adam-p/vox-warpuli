# Prototypes

The listening prototypes from the work on the fork, kept as a record. Each `variant_*` directory is a variant tree for the web simulator (`tools/build_web.py --variant DIR --out DIR --title TITLE`): its `warps/` files replace the fork's of the same name, and most have a `patch.py` that wrote those copies from the fork as it was then, a `page.py` that added the page's help, and check scripts. `docs/design-history.md` and `docs/hold-timbre-ideas.md` say what each was for and what Adam made of it, and link the published pages.

They were written in a session's temporary directory, so their scripts name absolute paths there, and their copies of the fork's files are of the fork at the time: they may not build against today's code. Renders, built pages and recordings are not kept.

`tools/` has the Node renderers the check scripts call (`render_ext.mjs`, `render_ext_cv.mjs`, `render_triggers.mjs`: the simulator's worklet run in Node, with knob, CV, button and test-control options) and two build scripts. `render_steps.mjs` (2026-12-20) reads the worklet from a build directory instead of a fixed path: knob positions stepped over the same stretch of a voice, or a knob or test control swept over a clip; `chords_timbre_check.py` measures where the chords zone's Timbre changes the sound from its steps. `artifact_page.py` makes a built page a whole document for a claude.ai artifact (the host's base styles, a charset and a viewport; the voices as WAV, as the artifact server does not serve .flac), for a variant's `page.py`.

| Directory | What it tried |
|---|---|
| `variant_aux_voice` | The Aux output carrying the voice, high-passed, optionally only while unvoiced |
| `variant_channel_timbre` | The channel vocoder's Timbre: release to freeze clockwise, band effects |
| `variant_fm_saw` | The FM carrier |
| `variant_fm_ratios` | The FM carrier's ratios and movement |
| `variant_follow_snap` | Pitch following snapped to semitones |
| `variant_formant_timbre`, `variant_formant_timbre2`, `variant_formant_timbre3` | The formant filter's Timbre: layouts, then a slider per effect of the "decayed transmission" |
| `variant_formant_sub` | The formant filter's subharmonic |
| `variant_formant_dirty`, `variant_formant_pretty` | The formant filter's dirty and pretty ends' amounts |
| `variant_freeze` | Freeze as a switch |
| `variant_whisper_timbre` | The whisper's Timbre: the comb clockwise; crowd, fry and smear counter-clockwise |
| `variant_input1` | Input 1 with an internal carrier |
| `variant_triggers_band` | Syllable triggers on the Aux output, the onset detector band-limited (branch `aux-triggers`, tag `archive/aux-triggers`) |
| `variant_hold_timbre` | Hold+Timbre ideas, every one on a slider (version 3) |
| `variant_timbre_packages` | Packages of those effects at Timbre's ends (version 4; dropped) |
| `variant_chords12` | The chords zone's Timbre as twelve chords, one a step, centred on evenly spaced values, with the voicing and the sub-octave on test controls |
| `variant_vowel_snap` | The formant filter's F1 and F2 snapped toward the nearest of ten vowels, with an amount and a glide (its `patch.py` reads the repository's own `warps/dsp`, not a session's directory) |
| `variant_stored_voice` | Shelved (2026-12-27; see `docs/design-history.md`). Something to hear with nothing patched into input 2: a sentence stored as LPC frames, its syllables played by triggers or picked by Level 2, and the freeze switch's rings filled at power-up. `align.py` finds the syllables, `voice_data.py` writes `stored_voice_data.h` (not in git: it holds the recording), `render.mjs` and `compare.py` measure it |
