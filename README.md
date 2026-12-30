# vox-warpuli

A vocoder for Warps, built on [Parasites](https://github.com/mqtthiqs/parasites).

Alternative firmware for the Mutable Instruments Warps module: a talking-synth vocoder. Your voice goes into input 2; the module re-voices it with an internal carrier (saw, swarm, noise or FM, at Level 1's pitch or following your voice's) or with input 1.

The Algorithm knob picks one of six zones; the position within a zone shifts the formants, and Timbre is each zone's own effect:

- 🟩 **Vocoder:** LPC vocoder; Timbre adds ring modulation at a ratio of the note.
- 🟧 **Channel vocoder:** stock Warps' 20-band vocoder; Timbre lengthens the release to a freeze one way, and stutters, steps and compresses the bands the other.
- 🟪 **Choir:** the carrier joined by a swarm of detuned saws, octaves and a phaser one way, a digital effect at both ends.
- 🟨 **Chords:** the carrier as a chord on the pitch; Timbre picks the chord.
- ⬜ **Formant filter:** two resonators at the voice's first two formants; Timbre decays it like a damaged transmission, dirty one way and pretty the other.
- 🩵 **Whisper:** noise in place of the carrier; Timbre pitches it with a comb one way, and adds a crowd, vocal fry and smear the other.

Algorithm's two ends freeze the voice. The button toggles the freeze switch (or input 1 does: a trigger toggles it, a gate holds it); a double tap toggles pitch following; held for a second it steps the carrier; held while turning Timbre, it sets the FM carrier's ratio.

It also carries the other modes of Matthias Puech's [Parasites](https://github.com/mqtthiqs/parasites) firmware for Warps: hold the button and turn Algorithm to choose among its nine stops, and let go. vox-warpuli is the seventh, where Parasites has its Vocoder; the other eight work as [Parasites' manual](https://mqtthiqs.github.io/parasites/warps.html) describes.

The site, https://adam-p.ca/vox-warpuli/, has a [cheatsheet](https://adam-p.ca/vox-warpuli/) of what every knob position, button gesture and jack does, a [primer](https://adam-p.ca/vox-warpuli/primer/) on how a vocoder takes a voice apart, and a [simulator](https://adam-p.ca/vox-warpuli/simulator/) that runs the firmware in the browser. The full account of every control, and why, is in `lab/docs/design-history.md`.

## Layout

- `warps/`: the firmware (Mutable Instruments' Warps code, with the fork's changes); `warps/parasites/`, Parasites' modes (see its README).
- `docs/`: the GitHub Pages site, built by `lab/tools/build_site.py`: don't edit it.
- `stmlib/`, `stm_audio_bootloader/`: Mutable Instruments' libraries, as git submodules at their upstream commits.
- `lab/`: everything around the firmware:
  - `docs/`: `design-history.md` (everything tried, kept and discarded), `forker-notes.md` (what is easy to change, and how to check it), `hardware-testing.md`, `hold-timbre-ideas.md`, `blog-ideas.md`.
  - `site/`: the site's sources: the cheatsheet, the primer (Vocoding: a primer), and the fonts and colours all three pages share (`head.html`).
  - `tools/`: the site's build (`build_site.py`), the browser simulator's (`build_web.py`), the Cortex-M4 CPU model (`m4_profile.py`), the firmware WAV encoder (`qpsk_encode.py`, `build_firmware.py`) and rendering and evaluation scripts.
  - `web/`: the browser simulator, the firmware's own code compiled to WebAssembly.
  - `src/`, `bench/`, `firmware/`: the desktop renderer and test firmwares.
  - `prototypes/`: the listening prototypes (see its README).
  - `voices/`: the simulator's built-in voices (vocadito, and Adam's own; see its README).

History: the fork's commits on top of a snapshot of Mutable Instruments' `eurorack` repository (tag `upstream-base`: their commit f4cfa76, without its history), and the lab's, merged in under `lab/`. Branch `diag-late-analysis` is the diagnostic build (LEDs flash on late analyses); tags `archive/*` keep trial and measurement firmwares.

## Building

Clone with `--recursive` (or run `git submodule update --init`).

- **Firmware:** with the Arm GNU toolchain (tested with 15.2), at the root:

      make -f warps/makefile TOOLCHAIN_PATH=<toolchain>/ build/warps/warps.bin

  then the update WAV, in `lab/` (with uv):

      uv run tools/qpsk_encode.py ../build/warps/warps.bin -o warps.wav

  Play the WAV into the module in its bootloader, as for a stock Warps update. `uv run tools/build_firmware.py --encode ../build/warps/warps.bin warps.wav` also decodes it back to check it (it needs the desktop build, `cmake --build build`, for the decoder).
- **Simulator:** `uv run tools/build_web.py` in `lab/`, with Emscripten; it writes `lab/build/web/`, a page to serve with its files beside it.
- **Site:** `uv run tools/build_site.py` in `lab/`, with Emscripten, from a committed tree (the simulator names the commit); it rewrites `docs/`, which GitHub Pages serves from `main`.
- **CPU model and stock comparisons:** these need stock Warps beside the fork, as a worktree:

      git worktree add lab/stock upstream-base
      git -C lab/stock submodule update --init stmlib

  then `uv run tools/m4_profile.py` in `lab/`.

## Licence and credits

Mutable Instruments' code is by Emilie Gillet, under the MIT licence; Parasites' changes to it (`warps/parasites/`, and its reading of the knobs and its UI merged into `warps/`) are by Matthias Puech, under the MIT licence; the fork's files are by Adam Pritchard, under the MIT licence too, as each file's header says. Warps' hardware design is Mutable Instruments' (cc-by-sa-3.0). "Mutable Instruments" is a registered trademark; this is not their product.

`lab/voices/vocadito_set.flac` is from the vocadito dataset (R. M. Bittner, K. Pasalo, J. J. Bosch, G. Meseguer-Brocal and D. Rubinstein), under CC BY 4.0: see `lab/voices/README.md`.
