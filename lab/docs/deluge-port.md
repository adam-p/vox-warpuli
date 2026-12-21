# The vocoder on the Deluge: feasibility

Started 2026-11-30. Whether vox-warpuli's voice models can run as a track effect on the Synthstrom Deluge, on top of the Bribeluge firmware (github.com/thisisbribery/DelugeFirmware, branch `bribes`, cloned at `D:/Code-Misc/eurorack-firmware/bribeluge`, read at ec1c56c3, Bribeluge v1.54 on community firmware v1.3.0). Personal firmware first (Adam, 2026-11-30); upstreaming to Bribeluge maybe later. Adam's preferred routing is track-to-track (any track vocoded by another track's audio); a synth track vocoded by the audio input, or an audio track with an internal carrier, would be good enough.

File and line references are to the Bribeluge clone under `src/deluge/` unless they start with `warps/`.

## Verdict

Feasible. The DSP ports almost unchanged; the open question is CPU, which only a measurement build on the Deluge can answer. The track-to-track routing is more work than the other two, but the engine makes it tractable: Bribeluge's USB multitrack feature already taps each track's audio separately.

## What is already known

- **The code compiles for the Deluge.** `warps/dsp/modulator.cc` and `oscillator.cc` build with the Deluge's flags (`-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -O2 -ffast-math`, Arm GNU Toolchain 15.2) with no errors or warnings: 65 KB of code. The DSP is plain float C++; it needs only a few stmlib headers. Both are MIT, which the Deluge's GPL-3 licence accepts.
- **Memory.** One instance's state is about 175 KB: `Modulator` 112 KB (of which `LpcVocoder` 73 KB), `ChannelVocoder` 44 KB, `Chords` 17 KB. The Deluge has 3 MB of on-chip RAM and 64 MB of SDRAM; `GeneralMemoryAllocator::allocMaxSpeed` tries on-chip RAM first, then SDRAM. The state cannot sit inside `ModControllableAudio`: every kit row inherits it, and Bribeluge asserts `sizeof(SoundDrum) <= 2040` (`model/instrument/kit.cpp:55`). It goes in a `deluge::memory::LazyBlock` (`memory/lazy_block.h`), allocated only when the effect is switched on, as `fxState_` is. On-chip RAM is tight: in the stock Bribeluge build the code, constants, and static data fill on-chip RAM up to about 2.65 MB of its 3 MB, leaving about 450 KB for the internal heap that everything shares. The vocoder's 65 KB of code would come out of that too. So its state will probably land in SDRAM (cached, slower on cache misses); worth measuring both ways.
- **The firmware builds here.** `dbt.cmd build release` in the clone downloaded toolchain v22 (GCC 14.2.1) and built the stock firmware in about 3 minutes (`build/Release/deluge.bin`, 2.4 MB).
- **Sample rate.** The Deluge runs at 44.1 kHz (`kSampleRate`, `definitions_cxx.hpp:1058`); the vocoder is tuned at 32 kHz throughout (the filter bank's design, `kHop`, `kWindow`, the formant filter's decimation to 8 kHz, the pitch tracker's window, many time constants in samples).
- **Block size varies.** `AudioEngine::routine_()` renders 4 to 128 samples a call, a multiple of 4 (`audio_engine.cpp:744-838`). The output DMA buffer is only 128 samples (2.9 ms).
- **No threads.** The Deluge's task scheduler is cooperative (`OSLikeStuff/task_scheduler`); the audio render is one task among others and nothing pre-empts it. On Warps, `Modulator::Analyze()` runs in the main loop while the audio interrupt keeps playing; its modelled worst hop on the Cortex-M4 was 3 to 4.7 ms. On the Deluge, a stall that long inside the render overruns the 128-sample output buffer.
- **CPU is measurable on the module.** Bribeluge has a CPU LOAD menu (`gui/menu_item/cpu/load.h`): the audio render's time as a percentage of real time, averaged over half a second, with a peak; `processing/engines/cpu_meter.h` keeps the counters.
- **Nothing similar exists.** No vocoder, filter bank effect, LPC, or real-time pitch tracker in the tree, and no issue or pull request mentions "vocoder" in the community firmware's repository or Bribeluge's (searched 2026-11-30); the "sidechain" ones are all the compressor's triggered ducking. The closest code is the Rings port (`dsp/drum_synth/rings.cpp`): 24 band-passes run four at a time on NEON, a template for speeding up the channel vocoder's filter bank.

## CPU estimate

On Warps (Cortex-M4 at 168 MHz, 32 kHz), the heaviest zones model at about 90% of the CPU (audio interrupt about 50%, `Analyze()` about 40%), and the module runs 25 to 30% slower than the model; the plain vocoder zone is lighter. The Deluge's Cortex-A9 runs at 400 MHz, 2.4 times the clock, but its scalar VFP instructions have longer latencies than the M4's (an add or multiply that the M4 finishes in 1 cycle takes about 4 before its result can be used), so serial code such as IIR filters and the LPC lattice gains less than the clock ratio, while loops with independent work (the autocorrelation, the filter bank's bands) gain more, and much more on NEON. My guess for one instance, before any NEON work: 20 to 45% of the Deluge's CPU at the heaviest zones, less for the plain vocoder. That is a guess, not a measurement. Effects are never culled (`AudioEngine::cullVoices()` only culls voices), so whatever the vocoder costs comes out of the synths' voices.

## Proposed design

### The DSP: Warps' code at 32 kHz behind a resampler

Run `warps::Modulator` unchanged at 32 kHz, with its inputs resampled from 44.1 kHz and its output back, through FIFOs, in fixed internal blocks (for example 32 samples at 32 kHz). This keeps every tuning and every verdict in `design-history.md`, costs 72% of the samples 44.1 kHz would, and absorbs the Deluge's varying block size. The cost is the two resamplers (a polyphase 441:320 filter, or a cheaper interpolator; voice bandwidth needs nothing above 16 kHz) and a few milliseconds of latency, small beside the LPC's own 22 to 28 ms. Retuning everything at 44.1 kHz is the alternative; I'd only consider it if the resampler turns out to be audible or expensive.

`Analyze()` has to be split into steps run on successive render calls, since nothing can run beside the render. Its parts split naturally: the pitch tracker, the modulator's LPC analysis, the carrier's, the formant filter's decimation, analysis and root finding, and the scan frame. The LPC vocoder already gives `Analyze()` a whole hop (8 ms) to finish (a frame from hop N is adopted at the start of hop N + 2), so five or six steps spread over that hop keep each render call's extra work under about 0.5 ms.

Warps-only parts would go: the codec's analog boost switch (`Modulator::SwitchBoost()`), input 1 working the freeze switch (`FreezeFromInput1()`), the aux output and its delay, the LEDs and the neutral flash, calibration, and the knob ends' freezes (freeze becomes its own control). `ModulatorInput`'s gate and gain stay, retuned for the Deluge's input levels.

### Where it sits in a track

A dedicated stage, not a new mod FX type: a mod FX type gets only four controls (depth, rate, feedback, offset), and it would take the mod FX slot. The stage goes:

- on synths, after the voices are summed and before crush and mod FX (`Sound::render`, `processing/sound/sound.cpp` about line 3265);
- on kits and audio tracks, in `GlobalEffectableForClip::renderOutput` (`model/global_effectable/global_effectable_for_clip.cpp` about line 137), outside the `if (renderedLastTime)` guard, so an internal carrier still sounds while an audio clip is silent.

I'd leave it off individual kit rows (each row is a `Sound`); the kit as a whole can carry it.

### Routing: what the voice and the carrier are

The effect sits on the track you hear, and two settings say where its two signals come from:

- **Voice** (the modulator): the audio input left, right, or both; another track; or this track.
- **Carrier**: this track; or internal (saw, swarm, noise, FM), pitched by follow mode or a note.

This covers all three routings Adam named: a synth track whose carrier is itself, with the voice from the input (the keyboard vocoder); an audio track whose voice is itself, with an internal carrier (Warps as it is); and a synth track whose voice is another track (track-to-track). Voice and carrier both "this track" is the one combination to refuse. Every zone already takes an external carrier (Warps' input 1), whitened where it matters, so a polyphonic synth as the carrier works in every zone; with a synth playing chords, the chords zone mostly duplicates what the keyboard does, so it matters for internal carriers.

The audio input is direct: `AudioEngine::getInputReadPos()` gives the current block of the codec's input (and the USB inputs) to any effect, with no added latency (`audio_engine.cpp:855-866`). An audio track in Looper/FX mode monitors the input continuously, which also covers the input as the voice of an audio track. The Deluge's built-in microphone is an input too, handy for trying it out.

### Track-to-track

- **The tap.** Each track that feeds a vocoder keeps its current block in a small buffer, taken inside its render before its volume and pan (`global_effectable_for_clip.cpp` about line 150, the recorder's feed; `sound.cpp` before `processReverbSendAndVolume`, about line 3271). Before the volume, so that the voice track can be silent in the mix and still drive the vocoder. Bribeluge's USB multitrack takes a different tap (`model/song/song.cpp:2643-2674`: a copy of the mix before each track renders and the difference after), which works for every track with no changes inside them but is after the volume; its "MAIN off" (`usb_audio::removeTrackFromMix()`) is the precedent for a track heard only through something else.
- **Render order.** `Song::renderAudio()` renders the tracks in the song's track order (`song.cpp:2632`), which the user sets. A vocoder whose voice track renders later only sees the previous block. The fix is to render the tracks that feed a vocoder first: the mix is purely additive, so reordering changes nothing else, and the voice arrives in the same block. A ring buffer with a fixed delay of 128 samples (2.9 ms) is the simpler fallback, inaudible behind the LPC's latency.
- **Choosing the track.** The menu would follow the audio track's own track source (`gui/menu_item/audio_clip/specific_output_source_selector.h`), and it would be saved the same way, as the track's index, resolved after the song loads (`audio_output.cpp:327-332`, `song.cpp:2378-2385`).
- **Caveats.** A muted clip does not render, so it cannot feed a vocoder; the voice track needs "not in the mix" instead of mute. Stem export renders tracks one at a time, so a vocoded track exported as a stem would lose its voice unless that is handled.

### Controls

Warps' two knobs per zone become named parameters on an OLED horizontal menu (four to a page, paged automatically; `gui/menu_item/horizontal_menu.h`):

- Settings saved with the track: the zone (vocoder, channel vocoder, choir, chords, formant filter, whisper), the voice source, the carrier, follow, freeze.
- Parameters in `UnpatchedShared` (`modulation/params/param.h:181-220`), so one ID works on synths, kits, and audio tracks, can be automated, MIDI-learned, and put on a gold knob: formant shift (Algorithm's position within a zone), Timbre, voice gain (Level 2), transpose, the freeze position, and a new mix (dry to wet). The unpatched sets have room (46 of 64 global, 30 of 64 per sound). They cannot be mod-matrix destinations; that would take patched params, of which only 6 are free, so at most one or two (formant shift is the one to want).

Bribeluge's commit b7bedd57 ("Saturation: drive is a param") is the worked example for adding such a parameter. Each also needs a name, a file name, a default, an automation-view entry, a menu item, and optionally a Companion row (the Companion's sound table has 10 free entries).

## Stages

0. **Measurement build.** The vocoder on an audio track in Looper/FX mode, the input as the voice, the internal saw as the carrier, the zone picked from a menu, nothing saved. Adam reads CPU LOAD with it on and off in each zone. This decides everything after.
1. **The keyboard vocoder.** The stage on synths, kits, and audio tracks; voice from the input; carrier this track; the zone, formant shift, Timbre, voice gain, and mix; saved with the song and presets.
2. **Warps on an audio track.** Internal carriers, follow mode, transpose, freeze.
3. **Track-to-track.** The tap, "not in the mix", the render pre-pass, the track chooser.
4. **Refinement.** NEON where the measurements point, the gold-knob layout, automation, Companion rows, shortcut pads.

## Stage 0: the measurement build

Decided (Adam, 2026-11-30): a dedicated effect stage; the effect on the track you hear, with Voice and Carrier settings; 32 kHz behind a resampler unless that turns out to be a big hassle (it wasn't); build stage 0; the firmware on a branch of the Bribeluge clone.

Built in Bribeluge branch `vocoder`, commit 6304753b, on Bribeluge ec1c56c3 (v1.54): `build/Release/deluge.bin` in the clone.

What it is:

- **FX > VOCODER** on synths, kits, and audio tracks (not kit rows): Model (Off and the six zones), Carrier (Track, Saw, Swarm, Noise, FM), Voice (Input L+R, Input L, Input R, Track), Follow, Timbre (0 to 50, 25 is noon), Formant (0 to 50, 25 is none), Pitch (semitones: the transpose while following, else from C3), Voice gain (dB, -30 to +50, default +10 as Warps' Level 2 at noon), RAM (On-chip or SDRAM). Nothing is saved with the song. Voice and Carrier both "Track" falls back to Input L+R for the voice.
- **FX > VOCODER CPU**: the edited track's vocoder, refreshed twice a second: CPU % (its share of real time, the resamplers and the analysis included), Anlz us (the analysis' mean time in microseconds), Peak us (its longest since the page opened), Underrun (output samples it had none for), On-chip (1 if it got on-chip RAM).
- Code: `src/deluge/dsp/vocoder/` (`vocoder.h`/`.cpp`, the wrapper and resamplers; `vox_warpuli/`, the Warps code copied byte for byte by `vendor_vox_warpuli.py`, with a `.clang-format` that disables formatting there), the hooks in `Sound::render` and `GlobalEffectableForClip::renderOutput`, `ModControllableAudio::processVocoder()`, the menu in `gui/menu_item/vocoder/vocoder.h`.

What building it found:

- **`-ffast-math` would have broken the formant filter.** It makes `std::isfinite` always true, and the formant search uses it to reset diverged roots. The vocoder's files build with `-fno-fast-math`, as Warps does.
- **The kit-row limit bit.** Three settings bytes and a pointer overflowed `SoundDrum` (2,032 bytes before, limit 2,040). The settings and the engine pointer live in a `LazyBlock` made the first time the vocoder is edited: one pointer in the object.
- **Memory.** One engine is 239 KB (the voice models 175 KB, the resamplers' weights 58 KB). The firmware's code grew 83 KB, leaving about 370 KB of on-chip heap; whether the engine gets on-chip RAM depends on what else is using it (the On-chip readout says).
- **The resamplers** (polyphase, Blackman-windowed sinc cut off at 14.4 kHz, 23 taps down and 16 up): flat within 0.1 dB to 10 kHz, -6 dB at 14.4 kHz, aliases from 20 kHz 54 dB down; a 440 Hz sine through both comes back within -78 dB. They add about 1.8 ms (80 samples) of latency.
- **On the desktop** (`dynamic.wav`, random Deluge-like block sizes of 4 to 128): every zone sounds, with no underruns, carrier saw or track. The channel vocoder at Timbre 50 is silent: its bands freeze from the start, holding nothing (as Warps would with the knob there at power-up).
- **The analysis runs whole** between two 32 kHz blocks, inside the audio render. If its peak is long, it will cause clicks (the output buffer is 2.9 ms); splitting it into steps is the fix, for stage 1.

How to measure (on an audio track, which renders all the time; a synth track stops rendering when no notes sound):

1. Flash `build/Release/deluge.bin`.
2. An audio track, its FX > VOCODER: Model Vocoder, Carrier Saw, Voice as the mic or line input is wired, Follow On. Talk or sing.
3. FX > VOCODER CPU: note CPU %, Anlz us, Peak us, Underrun, and On-chip.
4. For each zone, at Timbre 0, 25, and 50, and with Carrier Saw and Swarm (the swarm was the heaviest carrier on Warps).
5. Once with RAM set to SDRAM, to see what on-chip RAM is worth.
6. Listen for clicks (an analysis longer than the output buffer), and check the overall CPU LOAD menu with the vocoder on and off.
7. The keyboard vocoder: a synth track, Carrier Track, Voice Input; play chords and talk.

Results:

| Zone | Timbre | Carrier | RAM | CPU % | Anlz us | Peak us | Clicks |
|---|---|---|---|---|---|---|---|
| Vocoder | 0, 25, 50 | Saw | On-chip asked, SDRAM got | 35 | about 1,070 | about 1,090 | none |
| Vocoder | 0, 25, 50 | Swarm | On-chip asked, SDRAM got | 38 | about 1,070 | about 1,090 | none |
| Vocoder | 0, 25, 50 | Saw | SDRAM | 35 | about 1,070 | about 1,090 | none |
| Vocoder | 0, 25, 50 | Swarm | SDRAM | 38 | about 1,070 | about 1,090 | none |
| Choir | 0 | Swarm | SDRAM | 42 | about 1,070 | about 1,090 | none |
| Choir | 25 | Swarm | SDRAM | 41 | about 1,070 | about 1,090 | none |
| Choir | 50 | Swarm | SDRAM | 53 | about 1,070 | about 1,090 | none |
| Formant filter | 0 | Swarm | SDRAM | 43 | about 1,270 | about 1,440 | none |
| Formant filter | 50 | Swarm | SDRAM | 43 | about 1,270 | about 1,380 | none |
| Channel vocoder | 25 | Swarm | SDRAM | 58 | 394 | 398 | none |
| Channel vocoder | 50 | Swarm | SDRAM | 61 | 393 | 398 | none |
| Whisper | 25 | Swarm | SDRAM | 39 | about 1,060 | about 1,090 | none |

Adam's readings, 2026-12-02 (the vocoder zone only so far). On-chip read 0 every time: the on-chip heap had no 239 KB block free, so the allocator fell back to SDRAM, and the "On-chip" rows are SDRAM too. The analysis readout showed "106", "107", "1061", and "1071", and the peak "109" and once "1091": most likely the column cuts off the fourth digit, so about 1.07 ms mean and 1.09 ms peak. Timbre changes nothing here (the vocoder zone's Timbre is the ring modulator, which costs little). "I wouldn't say that I hear any clicks with RAM:SDRAM. (I mean, it's always a bit messy, but not messier than usual.)"

What it says: the analysis is about 1.07 ms of every 8 ms hop (13% of the CPU), steady, and well inside the 2.9 ms output buffer, so splitting it is not urgent for this zone. The other 22 to 25% is the per-sample work (the Warps zone, the LPC synthesis, the carrier, the resamplers), about twice what the clock ratio over Warps would suggest; a timing breakdown would show where.

The other zones (Adam, 2026-12-02): the channel vocoder's 394 us is really three digits (it never showed four, and in that zone the LPC vocoder only collects hops for the pitch tracker, so its analysis is short); its 58 to 61% is the 20-band filter bank, per sample, the zone that was also the tightest on Warps. The longest analysis anywhere is the formant filter's, about 1.44 ms, half the 2.9 ms output buffer. So, for one vocoder: 35 to 43% in most zones, 53% at the choir's clockwise end, about 60% in the channel vocoder.

The keyboard vocoder works, but "it's much quieter than with the internal osc and also quieter than the carrier synth by itself." Warps' output follows the external carrier's level, and the wrapper takes the track's full scale as 1 << 28 (where an audio track puts its monitored input); a synth's audio at that point in `Sound::render` is evidently well under that. The carrier needs a gain, set from a measurement of a synth's level there.

## Stage 0.5: the second measurement build

Bribeluge branch `vocoder`, commit dbd7ee2e (2026-12-02), from three questions the first readings left: why the keyboard vocoder is quiet, where the per-sample 22 to 25% goes, and what on-chip RAM is worth.

- **Carrier gain** in FX > VOCODER: dB, -20 to +40, default 0, on the track's audio as the carrier (internal carriers are unaffected).
- **FX > VOCODER CPU**, every value in four characters or fewer (the analysis' "106"/"1071" was a column too narrow for four-digit microseconds):
    - CPU, ZONE, ANLZ, RSMP: the whole, then its parts, in % of real time: the zone's own per-sample work (`warps::Modulator::Process()`, Warps' audio interrupt), the analysis (`Analyze()`, Warps' main loop), and the rest (the resamplers and the wrapper).
    - PEAK: the longest analysis since the page opened, as a % of the 2.9 ms output buffer (past 100 means clicks).
    - CARR, VOIC, OUT: the highest peaks in the last half second in dB against Warps' full scale: the carrier after Carrier gain, the voice before Voice gain, and the output (-99 is silence).
    - UNDR, CHIP: as before.
- **On-chip RAM reserved at power-up.** `ModControllableAudio::reserveVocoderMemory()`, from `deluge_main()` before anything else allocates, takes one engine's 239 KB of the 375 KB on-chip heap; the first vocoder with RAM set to On-chip uses it. This takes that RAM from everything else (songs, voices, and Mod FX buffers then fall back to SDRAM more often), so the overall CPU LOAD in this build is not representative.

What to read:

1. The keyboard vocoder: a synth track, Carrier Track, Voice Input. Note CARR and OUT with Carrier gain at 0 while playing a chord, then raise Carrier gain until the vocoded voice sounds as loud as the dry synth (Model Off) and note the setting and CARR again. With an internal carrier, compare OUT.
2. VOIC while talking at a normal distance from the mic: Warps is tuned for a voice around -32 dBFS RMS, so peaks around -14 dB.
3. CPU, ZONE, ANLZ, RSMP, and PEAK in the vocoder zone and the channel vocoder (Timbre 25, Swarm), with RAM On-chip (CHIP should read 1) and with RAM SDRAM.

Results:

| Zone | Carrier | RAM | CPU | ZONE | ANLZ | RSMP | PEAK |
|---|---|---|---|---|---|---|---|
| Vocoder, Timbre 25 | Swarm | On-chip | 39 | 15 | 13 | 10 | 37 |
| Vocoder, Timbre 25 | Swarm | SDRAM | 39 | 15 | 13 | 10 | 37 |
| Channel vocoder, Timbre 25 | Swarm | On-chip | 58 | 43 | 4 | 10 | 13 |
| Channel vocoder, Timbre 25 | Swarm | SDRAM | 58 | 43 | 4 | 10 | 13 |

Adam's readings, 2026-12-02 (CHIP not noted). What they say:

- **The resamplers and wrapper (RSMP) cost 10% in every zone**, a quarter of the vocoder zone's total; I had estimated about 1%. Their inner loops index the history with 64-bit sample numbers and test each tap for a negative index, all in scalar VFP, whose long latencies the A9 cannot hide. Rewritten on NEON (four taps at a time, the history kept contiguous, 32-bit indices) they should cost about 1%.
- **The channel vocoder's own work is 43%**: its 20-band filter bank, per sample. Bribeluge's Rings port runs 24 band-passes four at a time on NEON; the same for the filter bank is the biggest saving left, but it is a change to vox-warpuli's code, to be checked against the desktop renders.
- **The LPC zones' analysis is 13%**, peaking at 37% of the output buffer: no clicks, and the autocorrelation is the NEON candidate there.
- **RAM made no difference.** If CHIP read 1 in the On-chip runs, on-chip RAM buys nothing here (the caches hide SDRAM), and the reservation at power-up should go, giving its 239 KB back.
- "With the eurorack volume and Deluge volume where they were for the previous test, the internal carrier test is a bit too loud."

The keyboard vocoder's level (Adam, 2026-12-02). The voice is vocadito from the Disting through the Eurorack output module into the Deluge's line input (not the Deluge's own mic yet). Setup: a new saw synth, its level all the way up, a chord droned, the Deluge's volume set to taste; then an audio track monitoring the input, its level all the way up, the Eurorack output turned until vocadito matched the synth by ear.

- Carrier gain 0: CARR -27 dB, OUT -99 (between words) to about -23 dB.
- Carrier gain +12, by ear about as loud as the dry synth: CARR -15 to -16 dB, "but note that there's some clipping or distortion at that gain."

So a synth at full level reaches about -27 dB of the scale the wrapper assumed (1 << 28, an audio track's monitored input): synths sit about 16 dB lower there than audio tracks. If OUT stays about 4 dB over CARR as at gain 0, the output peaks near -11 dB at +12, so the vocoder itself is not clipping. Likelier: matching a held chord's loudness by ear puts the voice's peaks about 16 dB above the chord's (as on Warps; see the output compressor in `design-history.md`), past what the Deluge passes cleanly after the track, or the voice input itself near full scale. VOIC and OUT at +12 will tell which.

## Stage 0.6: the third measurement build

Bribeluge branch `vocoder`, commit e2ec47fc (2026-12-02). CHIP had read 0 in the On-chip runs of stage 0.5 (Adam): the reservation at power-up had failed, most likely because small allocations made before `deluge_main()` (static constructors, the menus' option lists among them) had already split the on-chip heap. Adam: "Proceed with your recommendations."

- **The resamplers on NEON**: four taps a multiply-add (24 taps down, 16 up), 32-bit indices rebased every 262,144 samples, the history written twice so that any run of taps is contiguous. The desktop test's response and outputs are unchanged (that test runs the plain-C fallback; the firmware's `Engine::process` has the NEON multiply-adds).
- **Each track type at its own full scale** (option A): synths and kits at 1 << 25 (a full-level chord peaked at 1 << 23.5, from CARR -27 dB against 1 << 28), audio tracks at 1 << 28, the input at 1 << 31. A full-level chord now reaches Warps at about -9 dB with Carrier gain 0, and the output goes back at the synth's own scale: the vocoded voice's peaks about level with the dry synth's (sounding quieter, as speech does). Kits use the synths' scale, not measured.
- **Output gain** in FX > VOCODER: dB, -20 to +20, default 0, after the vocoder (OUT still shows the level before it).
- **On-chip RAM as a static block** in `.bss` (`Engine::onChipBlock()`, at 0x2006AE80): fixed when the firmware is linked, so CHIP should read 1 with RAM On-chip. It takes 240 KB of the on-chip heap's 375 KB, leaving 134 KB for everything else, in this build only.

What to read: CHIP with RAM On-chip; CPU, ZONE, ANLZ, RSMP, and PEAK in the vocoder zone and the channel vocoder (Timbre 25, Swarm), On-chip and SDRAM; the keyboard vocoder with Carrier gain 0 (CARR, OUT, how it sounds beside the dry synth and beside an internal carrier, and any distortion).

**It hung on the splash screen** (Adam, 2026-12-03, after flashing e2ec47fc). The cause: in this firmware's linker script, the image the bootloader copies into on-chip RAM runs from `.reset` to `end`, and above the heap it also carries the load copies of the SDRAM sections (about 185 KB, which the firmware's startup then moves out to SDRAM). The 240 KB block in `.bss` moved `end` from about 0x202CE000 to about 0x20305000, past the bootloader's own stacks and translation table at 0x202E8000 (its `STACK_BASE`, which its linker script calls "the latest possible"; github.com/SynthstromAudible/DelugeBootloader), and past on-chip RAM's end: the bootloader overwrote itself copying the image. Static data in this firmware has only about 105 KB of room left before that happens.

Fixed in 47ab287a: the static block is gone (RAM On-chip asks `allocMaxSpeed` again, as in stage 0.5), and the linker script asserts `end <= 0x202E8000`, so an image that would hang the bootloader fails to link (checked by lowering the limit: the link fails with the message). Everything else from e2ec47fc stays. Built firmwares are kept in `D:/Code-Misc/eurorack-firmware/deluge-bins/<commit>/deluge.bin`: dbd7ee2e (stage 0.5, known to boot) and 47ab287a.

On-chip RAM, dropped: the reservation at power-up failed for reasons only on-device logging would show, and giving one vocoder 239 KB of the 375 KB on-chip heap would not be wanted in real songs anyway. If memory speed turns out to matter, the way is a smaller hot state (the per-sample filters and recent samples) for the caches to hold, with the freeze and scan buffers apart.

Readings with 47ab287a (Adam, 2026-12-03), SDRAM, Swarm, Timbre 25:

| Zone | CPU | ZONE | ANLZ | RSMP | PEAK |
|---|---|---|---|---|---|
| Vocoder | 35 | 15 | 13 | 6 | 37 |
| Channel vocoder | 55 | 43 | 4 | 6 | 13 |

The keyboard vocoder with Carrier gain 0: CARR -9 dB (as the synths' scale predicted), OUT -25 dB; "Sounds a bit quieter than with an internal carrier. Sounds quite a bit quieter than the dry synth."

- **RSMP fell from 10 to 6, not to about 1.** The likeliest rest: the resamplers' weight tables (58 KB, one 96- or 64-byte row per output, walked through in order) do not stay in the 32 KB L1 data cache, so most outputs wait on SDRAM for two or three cache lines, about 13 million cycles a second (3%); and each output's multiply-adds form one dependent chain (six for 24 taps), which NEON's accumulate latency on the A9 stretches to about 50 cycles a channel. Next: 64 sub-phases a sample with linear interpolation between them (about 10 KB of tables, staying in L1) and two accumulators.
- **OUT follows the carrier and the voice dB for dB** (desktop, a three-saw chord and `dynamic`, the vocoder zone): voice peak -20 dB with CARR -27 gives OUT -25, with CARR -9 gives -7.5; voice peak -6 dB with CARR -27 gives -11. So OUT -25 at CARR -9 means the voice came in about 18 dB under its level in the stage 0.5 session (OUT -23 at CARR -27): an input level change, since the voice's path did not change between those builds. With the voice where the vocoder is tuned (peaks about -15 to -20 dB on VOIC, at Voice gain +10), OUT peaks about level with CARR, that is, with the dry synth's peaks; a held chord still sounds louder than speech at the same peak (speech's peaks stand about 16 dB above its average), which Output gain, with the synth's own compressor after it, is there for.

Levels again, with fixed gain staging (Adam, 2026-12-04, 47ab287a): vocadito from the Disting straight into the Pico's fixed "Out" (not its volume-controlled Phones), a mono cable into the Deluge's line input; an audio track on the left input at its default clip volume (20 of 50), the Deluge's output volume set by ear for the dry voice; the vocoder zone, Timbre 25, Voice gain +10, Voice Input L+R (the default; the audio track had been on the left input, which Adam took my "Input L" to mean).

- Internal saw (on the audio track): "uncomfortably loud". VOIC -10 dB at most, OUT 0.
- A saw synth, a three-note chord from C3 at the default clip volume (40 of 50), Carrier Track: "Level is good, maybe a tiny bit too high. Maybe a bit above the dry voice and below the dry synth. I think there might be a touch of clipping happening, when OUT hits 0." CARR -9, VOIC -10, OUT 0.
- Voice gain down to -4 brought OUT's peaks to -9 (level with CARR, as I had suggested): "a fair bit too low".

What it says: OUT reaching 0 is Warps' own soft clip at its full scale (the touch of clipping heard); the voice is about 7 dB hotter than Warps is tuned for (speech at about -32 dBFS RMS, peaks about -15, at Level 2 +10). "OUT level with CARR" was the wrong rule: it matches the vocoded voice's peaks to the chord's, and speech at the same peak sounds much quieter than a held chord. The rule is the voice's peaks after Voice gain at about -5 dB (Warps' own tuning: about -15 plus 10), so OUT stays a few dB under 0, and loudness from Output gain and the track's level. With a mono cable the right input is grounded, so Voice Input L+R halved the voice (-6 dB): the left input itself peaked at about -4 dB.

Adam on automatic voice gain: "It reminds me of how Mutable Beads works: it spends its first few seconds adjusting gain for incoming volume, but allows a long-press to later do the re-detection, or a press+turn to manual adjust gain. You're talking about a one-time detection, and not an ongoing auto-leveling, right (because that would probably be bad)?"

## Stage 0.7: Voice gain from the voice's level

Bribeluge branch `vocoder`, commit 20e17399 (2026-12-04; `deluge-bins/20e17399`). Adam: "Yes, build it. I'm not sure we need re-detecting -- if the user has to go into the menus, then they can instead adjust the gain by hand." So: measured once, when the vocoder starts (its engine is made) or its voice source changes; turning Voice gain by hand during the measurement drops it; no re-detect action.

- **The measurement** (`GainDetector` in `vocoder.cpp`): the voice before its gain, in 10 ms windows; only windows peaking above -50 dB count (sound, not silence); after 300 of them (3 s of sound), the second loudest window's peak (so one click can't set it). Voice gain = target minus that, in dB, clamped to -30 to +50: the target -10 dB with the track as carrier, -20 dB with an internal carrier (about 10 dB louder than a full-level synth chord).
- **How the statistic was chosen** (desktop, vocadito, fortuneteller, tobe, and dynamic, a three-saw chord at CARR -9 or the internal saw): with each recording's Voice gain set so its loud speech came out at the same level (OUT's 95th percentile of 10 ms peaks at -10 dB), the gains agreed within 2 dB once the recordings were normalized to the same peak, while percentiles of the voice's level (90th, 95th, 99th, mean) left 9 to 13 dB between recordings. So the loudest moments predict the gain, as long as they fall within the measurement: dynamic's first 8 s are 7 dB under its loudest later passage, and it comes out about 5 dB hotter than the rest (its loudest moments touch Warps' soft clip). An earlier criterion, OUT's single loudest moment at -3 dB, could not be predicted from any few seconds.
- **Result** (desktop, the same recordings at peaks of -4, -10, -20, and -30 dB): the detected gain follows the input level dB for dB, and OUT's 95th percentile lands at -8.4 to -12.7 dB (dynamic: -5 to -6). For Adam's level (VOIC peaking at -10 dB on Input L+R), about 0 dB with a synth carrier, between his clipping +10 and too-quiet -4; on Input L (about -4 dB), about -6 dB.
- **The resamplers' weights** are tabulated at 64 places between two input samples and interpolated linearly (10 KB, was 58 KB; the engine is 191 KB, was 241 KB), each sum in two independent chains. Response and round-trip error identical to the exact tables (-77.6 dB at 440 Hz).

What to read: RSMP (from 6, hoping for 1 to 2) and CPU, ZONE, ANLZ, PEAK in the vocoder zone and the channel vocoder (Timbre 25, Swarm); after switching the vocoder on and speaking for a few seconds, the Voice gain it set (leave the menu and come back to see it), and how the level sounds with a synth carrier and with an internal carrier.

Readings with 20e17399 (Adam, 2026-12-05), Voice Input L, Swarm, Timbre 25:

| Zone | CPU | ZONE | ANLZ | RSMP | PEAK | CHIP |
|---|---|---|---|---|---|---|
| Vocoder | 37 | 15 | 13 | 8 | 37 | 0 |
| Channel vocoder | 57 | 43 | 4 | 9 | 13 | 0 |

- **RSMP rose** (6 to 8 or 9): the interpolated tables' extra work cost more than their cache misses had, so the misses were not the cost. My estimates of RSMP (about 1% after NEON, 1 to 2% after the small tables) have been wrong twice; next, it is measured in parts.
- **Voice gain detected: -9 dB** (vocadito, a synth carrier; my estimate for Input L was about -6), and -7 on a new clip at another point in vocadito. The channel vocoder kept -9: changing the zone doesn't restart the measurement (only starting the vocoder or changing its voice does), as designed.

Built next, 58a2a246 (`deluge-bins/58a2a246`): exact tables again (one row per output place, two independent sums kept); the gains, scales, and Warps' parameters worked out only when a setting changes (each call had worked out four `ldexpf` and rebuilt `warps::Parameters`); and RSMP split on the stats page into DOWN (44.1 to 32 kHz, with the input's handling), UP (32 to 44.1 kHz), CALL (each call's setting up and writing out), and N (the samples a call: the Deluge renders in small blocks when it isn't busy, so a call's fixed cost counts).

Readings with 58a2a246 (Adam, 2026-12-05), Swarm, Timbre 25:

| Zone | CPU | ZONE | ANLZ | RSMP | DOWN | UP | CALL | N |
|---|---|---|---|---|---|---|---|---|
| Vocoder | 36 | 15 | 13 | 7 | 4 | 2 | 0 | 18 |
| Channel vocoder | 56 | 43 | 4 | 7 | 4 | 2 | 0 | 22 |

About 500 cycles a sample for DOWN and 180 for UP, against about 50 of arithmetic: memory. Every 20-sample block, the zone's own work evicts the resamplers' rows from the 32 KB L1 data cache, and each output fetches its row again from SDRAM (a 16-bit bus: roughly 150 cycles a cache line). That also explains the interpolated tables measuring worse (two rows an output). The zone's own work likely pays the same, and it is the larger share; the engine had never been in on-chip RAM (CHIP 0 every time, the single 239 KB block never fitting). So 48be1dda makes the engine in four parts, each tried in on-chip RAM first (not yet measured).

## The test bench: the Deluge over USB

Adam asked (2026-12-05) whether the hardware could be simulated faithfully. Not usefully: QEMU models no timing; gem5 could approximate a Cortex-A9 with caches, but its SDRAM, bus, and NEON timings would be guesses needing calibration against the Deluge anyway; Arm's cycle-accurate A9 models were commercial and are discontinued. The two wrong predictions above were both memory effects, what an uncalibrated simulator gets least right. Instead, the Deluge is the bench, driven from the PC (Adam: "Yes"):

- `dbt loadfw` sends a build over USB MIDI, and the Deluge runs it from RAM without writing the SD card (power off and on, and the flashed firmware runs again). It needs a flashed build configured with `-DENABLE_SYSEX_LOAD=ON`, and SETTINGS > COMMUNITY FEATURES > ALLOW INSECURE DEVELOP SYSEX MESSAGES on, which shows an 8-digit key for `dbt loadfw -k`.
- `dbt sysex-logging` shows the firmware's `D_PRINTLN` output (builds with text output: `relwithdebinfo`, the same `-O2` and LTO as `release`).
- The benchmark (Bribeluge 8e141c98, `src/deluge/processing/vocoder_bench.cpp`, built with `-DVOCODER_BENCH=ON`): once the log is listening, every zone with the saw, the swarm, and a full-level synth chord as carrier, at Timbre 0, 25, and 50 (on-chip RAM, with 16 KB of other reading between calls, as other tracks would), and the vocoder and channel vocoder zones with RAM on-chip and SDRAM, with and without that other reading; each run 3 s of a synthetic voice (formant vowels on a gliding pulse train, noise consonants, gaps) at 4 to 32 samples a call. Each run prints a "VB,..." line: CPU by part from the Cortex-A9's cycle counter, L1 data cache refills by part from its event counter (event 0x03), the analysis' peak, underruns, the output's peak. The audio stops while it runs (about two minutes; the output is silenced).
- Built: `deluge-bins/usb-setup` (to flash from SD: 48be1dda's vocoder with loading over USB, `relwithdebinfo`) and `deluge-bins/bench` (to load over USB). Both end at 0x202DDFD2, under the bootloader's 0x202E8000.

### Bench results, 2026-12-05 night

Adam flashed `deluge-bins/usb-setup/vocoder-48be1dda-usb-setup.bin`, turned on the develop sysex setting, connected USB, and left ("Keep going for as long as makes sense"). The PC's audio output also goes to the Deluge's line input (not used by the benchmark).

The USB log loses lines in bursts and cuts the ends off others (the firmware's USB MIDI output drops what doesn't fit when it stalls; the 0.5 s between report lines doesn't hold, the lines leave within milliseconds). The report is short lines, three passes, and `scripts/vocoder_bench_report.py` (Bribeluge) keeps each run's first line with its fifteen values intact: about half the runs per capture. Captures are kept in `lab/deluge-bench/`.

Baseline (Bribeluge e714b333, cache churned, parts 1110: the resamplers, channel vocoder, and chords on-chip; warps::Modulator, 112 KB, never fits):

| Zone | CPU | ZONE | ANLZ | resamplers |
|---|---|---|---|---|
| Vocoder | 32 to 35 | 12 to 15 | 14.6 | 4.5 |
| Chords | 33 to 40 | 13 to 20 | 14.6 | 4.5 |
| Choir | 35 to 39 | 15 to 19 | 14.7 | 4.5 |
| Formant filter | 34 to 38 | 14 to 18 | 15.6 | 4.5 |
| Whisper | 33 to 46 | 13 to 26 | 14.6 | 4.5 |
| Channel vocoder | 50 to 56 | 39 to 45 | 6 | 4.5 |

They match Adam's hand readings. On-chip RAM halves the resamplers' cost when the cache is churned (SDRAM: 7.3 + 7.1); the zones' own work is compute: it barely changes between a clean and a churned cache, or on-chip and SDRAM. The analysis' peak is 41 to 44% of the output buffer (17% in the channel vocoder).

- **The filter bank four bands at a time** (vox-warpuli b136b56, NEON on the Deluge, the scalar code on Warps; byte-identical output on the desktop, every zone, carrier, and Timbre end): the channel vocoder 52.7 to 51.5%. Its filters were not where its time goes.
- **The delay lines without a modulo** (vox-warpuli 5464abe): the A9 has no divide instruction, and `% size_` ran for every band, every sample. Byte-identical. Not measured alone yet.
- Next measurement: the analysis' parts (pitch tracker, the order-40 and order-4 analyses, the formant filter's decimation and order-10 analysis) and the channel vocoder's (its whole Process(), one filter bank's Analyze(), Synthesize()), timed apart on the Deluge.

Complete capture (Bribeluge 4f55af42, `lab/deluge-bench/2026-12-05-parts.log`): the report now waits half a second a line by the system clock, and every line came through. With the filter bank's lanes and the delay lines' wrap, the channel vocoder is 47 to 53% (Swarm, Timbre 25: 49.9, from 52.7). Other zones as before; the highest are the choir's clockwise end (47 to 50%, ZONE 27 to 30), whisper's counterclockwise end (43 to 46%), and chords with the swarm (40 to 41%). On-chip RAM against SDRAM, Swarm, Timbre 25: the vocoder 35.1 (churned) and 32.3 (clean) on-chip, 45.5 and 33.9 in SDRAM; the channel vocoder 49.9 and 46.9 on-chip, 66.5 and 49.9 in SDRAM.

The parts, timed apart on the same synthetic voice:

| The analysis, per 8 ms hop | CPU |
|---|---|
| Pitch tracker | 4.2% |
| The voice's order-40 analysis | 5.1% |
| The carrier's order-4 analysis | 2.8% |
| The formant filter's decimation | 0.5% |
| Its order-10 analysis | 1.0% |

| The channel vocoder, per 20-sample block | CPU |
|---|---|
| Its whole Process() | 31.0% |
| Two filter banks' Analyze() (with the lanes) | 19.7% |
| Synthesize() | 1.7% |
| The rest (envelopes, band gains, effects) | 9.5% |

What they say: the order-4 analysis costing over half the order-40 one means most of `LpcAnalyzer::Analyze()` is its per-sample work, not the autocorrelation: the resampling (a float-to-integer conversion a sample, even with no formant shift), the windowing, and, for the voice, the zero-crossing count (a float compare a sample; Bribeluge's 303 commit names float compares as stalls on this processor). The filter banks are still a fifth of the CPU with the lanes: each stage is a chain of about eight dependent NEON operations, and the lanes run their chains one after another; processing all of a group's lanes together per sample would let them overlap.

Next, in order of what it should save: interleave the filter bank's lanes (the channel vocoder); `LpcAnalyzer::Analyze()` without the resampling when the scale is 1 (the carrier always, the voice at Formant 25), byte-identical since the fraction is then 0; the pitch tracker's per-lag loops; then the zones' own per-sample work.

Then (2026-12-05, late):

- **The LPC analysis without resampling when unshifted** (vox-warpuli 88f9dd3; byte-identical): the voice's order-40 analysis 5.1 to 4.2%, the carrier's order-4 2.8 to 2.0%; the analysis 14.6 to 13.1% in every LPC zone.
- **Interleaving the filter bank's lanes** (6171bda) measured slower: the two banks 19.7 to 35.2%, the channel vocoder 49.9 to 65.5% (up to four lane sets' state at once spilled out of the NEON registers every stage). Reverted (f520d02).
- Where it stands (Bribeluge 0e071c0c, `lab/deluge-bench/2026-12-05-final.log`; Swarm, Timbre 25, cache churned): the vocoder zone 33.6% (was 35.1), the channel vocoder 49.9% (52.7), choir 36.1, chords 38.6, formant filter 32.5, whisper 34.1. The heaviest settings: the channel vocoder with the swarm at Timbre 0 (53.0), the choir's clockwise end (45.5 to 48.4), whisper's counterclockwise end (44.3).
- Every vox-warpuli change tonight was checked byte-identical on the desktop against the scalar code (the scratchpad's `vtest/test_dump.cc`: every zone, carrier, and Timbre end on `dynamic.wav`, 114 MB of output compared).

Left for later, by what it should save: the channel vocoder's filter banks (19.7%: each band's eight filter stages are one dependency chain; a different arrangement, such as two lanes' sets interleaved at most, or the bands' stages pipelined across samples, would need trying on the bench); its envelopes and band gains (9.5%: per band, per sample, with float compares); the pitch tracker (4.2%); the zones' own per-sample work (12 to 30%).

## Room for the rest of a song (2026-12-05, second session)

Adam's aim: enough CPU left to play the rest of a song while recording the voice through the vocoder (the vocoder's output is then printed to a WAV, freeing its CPU). Byte-identical output stays the rule for now.

What the Deluge reads as overload: `AudioEngine`'s `setDireness()` (audio_engine.cpp) judges the audio routine's run time, averaged as `(last + average) / 2` (so mostly the last render or two), in samples. From 50 samples it raises `cpuDireness` at once (lowered one step per 1/8 s), which makes oscillators pick cheaper wavetables and the ladder filter and sample playback cut corners; from 80 it culls voices.

The benchmark's live runs (Bribeluge edc61fac) measure that: the engine inside the real audio routine (a hook after `renderAudio()`, bench builds only), then a busy wait of 0 to 50% of each render's real time standing in for the rest of a song, recording the judged render time and `cpuDireness`. Swarm carrier, Timbre 25.

| Build | Vocoder zone with a 20% song | 30% | 40% | Channel vocoder with a 20% song | 30% |
|---|---|---|---|---|---|
| The analysis whole in one render (0e071c0c) | `cpuDireness` up to 2 | 11 on average | 14 (the most) | up to 8 | 14 |
| The analysis a step a block (f2e3f1d5) | 0 | 0 (1 at most) | 14 | up to 8 | 14 |
| And the pitch tracker in lanes (49a456b8) | 0 | 0 | 12.6 on average | 0 | 13.9 on average |

Without the vocoder, a 50% stand-in song judges 11 samples at most.

- **The analysis a step at a time** (vox-warpuli 0111ebe, Bribeluge f2e3f1d5). The wrapper ran the whole `Modulator::Analyze()` in the render that completed each hop: about 1 ms (32% of the 2.9 ms output buffer) every 8 ms, which `setDireness()` saw as the render running long. `Modulator::AnalyzeStep()` / `LpcVocoder::AnalyzeStep()` split it into four steps (the pitch tracker and the scan's place; the voice; the carrier; the formant filter's and the scan's ring), one after each 32 kHz block. The first step writes all that `Process()` reads before the next hop boundary (`tracked_note_`, `scanning_`, `scan_note_`), and `StartHop()` takes the rest once the last has run, so the output is the same however the later steps are spread. The longest step: 13% of the buffer. Byte-identical on the desktop. Warps keeps calling `Analyze()`, which runs every step.
- **The pitch tracker's correlations in NEON lanes** (vox-warpuli 22291bc, kept part 6b2d2c0; Bribeluge 49a456b8): `PitchTracker::CorrelateBlockLanes()`, eight lags at a time, each lag's four partial sums a vector's lanes. The scalar `CorrelateBlock<4>()` compiled with its sixteen sums in memory, each loaded and stored again for every product, through a scalar store and a NEON load of the same place. The pitch tracker 4.1 to 1.6% of the CPU; every zone 2.3 to 2.7 points less (the vocoder zone 33.8 to 31.2%, the channel vocoder 49.9 to 47.3%). `lanes.h` now holds the four-float helpers (`WARPS_LANES`, was `WARPS_FILTER_BANK_LANES`).
- **The LPC analysis' correlation in lanes** (`CorrelateGroupsLanes()`, five four-lag groups at a time) measured slower (the voice's order-40 analysis 4.2 to 4.5%: five vector loads a sample, where `CorrelateFourLags()` loads each sample once and slides the lagged ones along in registers). Reverted (6b2d2c0).
- **-O3 on the vendored sources** doesn't fit: the image would reach the bootloader's stacks at 0x202E8000 (the linker script's ASSERT stopped it). At -O2 the image ends at 0x202DDFD2, 41 KB below that, for the whole firmware; -O3 on the vendored sources adds about 128 KB, on `modulator.cc` alone about 65 KB. Worth knowing for anything else added to this build.
- **The benchmark's output hash** (Bribeluge b0f87c7e, "H:" line): FNV-1a over every standalone run's output, to check on the Deluge itself that a change keeps the output. It first changed with the pitch tracker's lanes; the cause was the benchmark, not the lanes: every engine draws from one `stmlib::Random` state, and the live runs, which run first for a set time, drew a timing-dependent number of values. The standalone runs now reseed it (83c4a3ff); with that, the hash is 64da8efd with and without the lanes. (NEON flushes denormals to zero and the Deluge's scalar code doesn't, as nothing sets `FPSCR.FZ`; emulating the flush on the desktop changed nothing, with 16 million values flushed, nor did the hardware hash.)

Captures: `lab/deluge-bench/2026-12-05-live-whole-analysis.log`, `-live-analysis-steps.log`, `-correlation-lanes-lpc-slower.log`, `-live-reseeded-baseline.log`, `-pitch-tracker-lanes.log`.

- **The channel vocoder's envelope followers and band gains in lanes** (vox-warpuli d93f180, `ChannelVocoder::ApplyBandSet()`, four bands of the same rate to a vector) measured slower: the channel vocoder 47.4 to 47.9%, its part outside the filter banks 9.5 to 9.9%; the same output (hash 64da8efd). The low bands have 5 samples a 20-sample block, so moving four followers' and gains' state into vectors and back each block costs about what the lanes save. Reverted (4587caf).
- **The image's room.** The linker script rounds `end` up to a multiple of 65,535 bytes (`. = ALIGN(0xFFFF)`, upstream #1411, "so that the bootloader finishes its animation"), and the bootloader copies up to `end`, so the image grows in steps of about 64 KB against the 0x202E8000 limit. With the channel vocoder's lanes and the benchmark, the content (0x202DF760) crossed a step and `end` reached 0x202EDFD1, over the limit, though the content was 35 KB under it. The normal build now: content to 0x202D858C, 23 KB under the step at 0x202DDFD2. If something must grow past that, the choice is the padding (only where the padded `end` still fits; the animation may then stop short) or the code.

What is left: with a stand-in song at 40%, the vocoder zone still lifts `cpuDireness` (the average, not a spike, now); the channel vocoder does from 30%. The candidates left are less sure: the channel vocoder's filter banks (19.7%; interleaving their lanes was slower), the zones' own per-sample work (12 to 30%, not yet timed apart), the voice's LPC analysis (4.2%).

## Params and saving (2026-12-07)

Adam asked for automation and gold knobs. Pitch: "smooth for starters, although I suspect we'll end up on stepped."

Bribeluge 90c851ab, following b7bedd57 (saturation's drive made a param):

- **The numbers are params.** Timbre, Formant, Pitch, Voice gain, Carrier gain, and Output gain are shared unpatched params (`UNPATCHED_VOCODER_TIMBRE` and so on; file names `vocoderTimbre`, `vocoderFormant`, `vocoderPitch`, `vocoderVoiceGain`, `vocoderCarrierGain`, `vocoderOutputGain`). Each param's knob covers its menu range (`dsp::vocoder::ParamRange`: `kTimbreRange` and the others in `vocoder.h`), continuous, so Pitch glides between semitones; the menu shows whole numbers. Defaults as before (Timbre 25, Formant 25, Pitch 0, Voice gain +10 dB, both other gains 0 dB). `ModControllableAudio::processVocoder()` reads them from the track's param manager before each render, and a measured Voice gain is set in the param.
- **What they get.** Automation: both automation lists (`nonGlobalParamsForAutomation` for synths, `globalParamsForAutomation` for audio tracks and kits), skipped on kit rows and in the arranger; no shortcut pads yet, so they're reached by turning SELECT in the automation view. MIDI learn: on every track type. Gold knobs (LEARN held in the menu, then a gold knob turned): only on synths, as Bribeluge's audio tracks and kits have a fixed gold-knob layout (`ModControllableAudio::learnKnob()` refuses mod knobs; `Sound::learnKnob()` takes them).
- **Smoothing.** `Engine` glides the six numbers a step each Warps block (5% of the way at 1.6 kHz, most of it in about 12 ms, as Warps smooths its knobs), and ramps Output gain over a call. It starts at the settings, so fixed settings render as before: the benchmark's hash is still 64da8efd on the Deluge (`lab/deluge-bench/2026-12-07-params-glide.log`).
- **Saved settings.** Model, Carrier, Voice, and Follow are track attributes (`vocoderModel`, `vocoderCarrier`, `vocoderVoice`, `vocoderFollow`), written when the vocoder is on. RAM isn't saved (a measuring option).
- **Image room.** The content now ends at 0x202D9A34, 17.8 KB under the padding step at 0x202DDFD2 (was 23 KB).

To check on the Deluge: the menu values; a gold knob on a synth's Timbre; automation of Pitch and Timbre on an audio track; a song saved and loaded with the vocoder on.

Adam, on the same day: with his "THICC" synth patch as the carrier (Carrier: Track, on the synth), the sound cuts out after a few seconds. To look into later: the Deluge culling voices for CPU (a thick, many-voiced patch plus the vocoder), or the Voice gain measurement, which ends after a few seconds of voice and sets the gain.

## Track-to-track (2026-12-07)

Adam on gold knobs being synth-only: with the vocoder on a synth and the input as the voice, "it requires me to sing over and over as I nail down parameters and stuff ... And only then I can print it, with another live singing? That doesn't thrill me." Decided: the vocoder on the synth (its notes the carrier, its gold knobs), the voice from an audio track recorded once; the voice track silent in the mix; stem export handles it.

Bribeluge 15d10d57:

- **Voice** lists the song's other synths, kits, and audio tracks by name, after Input L+R, Input L, Input R, and This track (was "Track"). `Voice::OTHER_TRACK`, the track kept in `ModControllableAudio`'s vocoder state.
- **Rendering** (`processing/vocoder_voices`): each render, `Song::renderAudio()` first renders the tracks that are vocoder voices, once each, into their own buffers instead of the mix, and drops their reverb sends; the vocoders read them (mono, at the mix's full scale, `kMixFullScaleBits`, 1 << 23), so the voice arrives in the same render wherever the tracks sit in the song. This replaces the earlier plan's tap and reordering: it's the pattern the Deluge already uses when an audio track records and monitors another track (`AudioOutput`, `audio_output.cpp:289`), which renders its source inside its own render and leaves it out of the mix. Up to four voice tracks. A muted voice clip gives the vocoder silence. A track rendered inside an audio track that records and monitors it can't be a voice (it would render twice).
- **Saved** as the track's index in the song (`vocoderVoiceTrack`), resolved after loading as audio tracks' sources are. Deleting or hibernating the voice track puts the voice back on the input (`Song::retargetVocoderVoiceTracks()`, from `clearRecordingFromReferencesTo()`); replacing it (a preset change) follows to the new track.
- **Stem export:** while a vocoder track's stem is exported, its voice track plays too (in the session, its clips that were playing; in the arrangement, unless it was muted), and the voice track's own stem goes to the mix as usual (`StemExport::exportingOutput`, `exportingVoiceTrack`).
- **Image room:** content to 0x202DA620, 14.8 KB under the padding step.

To check on the Deluge: an audio clip with a recorded voice as a synth's voice (Carrier: Track), the voice silent in the mix; save and reload; stem export of the synth's clip, and of the voice clip.

## Modulation sources for Timbre and Formant (2026-12-07)

Adam asked how to put LFO1, ENV1, random, and the like on the vocoder's params. The Deluge refuses per-voice sources (envelopes, LFO2 and LFO4, velocity, note, random, aftertouch, MPE) for every whole-synth param (`Sound::maySourcePatchToParam()`: "Can't patch local source to global param"), and the vocoder is one for all the voices. Decided: let the vocoder's params take them anyway, from the newest voice (exact in Mono or Legato; in Poly the last-played note leads, as on paraphonic synths), and leave every other param's rule alone. A vocoder track type was thought through and set aside: it would have to be paraphonic, which is what this gives the synth host, at far less code.

Bribeluge 11d66237:

- **Two forms, as delay rate has.** On synths, Timbre and Formant are patched params (`GLOBAL_VOCODER_TIMBRE`, `GLOBAL_VOCODER_FORMANT`, the first global hybrid params: additive around the knob, the knob covering -2^30 to 2^30, cables reaching the range's ends; `ParamRange::fromPatched()`). On audio tracks and kits they're unpatched, now global-only (`UNPATCHED_VOCODER_TIMBRE` and `_FORMANT` moved out of the shared ones). Both save as `vocoderTimbre` and `vocoderFormant`, so synth files from earlier today load into the patched ones. `ModControllableAudio::vocoderTimbreAndFormant()` gives the engine whichever the track has.
- **The newest voice's sources.** `Sound::takeVocoderVoiceSources()` copies the newest voice's source values (by `Voice::orderSounded`, as its last render left them; held when no voice sounds) into the vocoder's state, and the whole-synth patcher reads per-voice sources there (`Patcher::sourceValue()`). Voices compute envelopes 2 to 4 and LFO2 and LFO4 when they're patched to the vocoder's params too.
- **Memory.** A kit row's Sound must fit 2040 bytes (`kit.cpp:56`); it was 2032, and the two params' final values take the last 8. So the newest voice's values (60 bytes) live in the vocoder's separately allocated state, not the Sound. Nothing more can go into Sound without moving something out.
- **Menus.** On a synth the vocoder menu's Timbre and Formant are the patched params (SELECT opens their sources); on audio tracks and kits, the unpatched ones. Kit rows can't patch to them.
- **Image room:** content to 0x202DAD80, 12.9 KB under the padding step.

To check on the Deluge: ENV2 and LFO1 to a synth's vocoder Formant in Mono and in Poly; a song from earlier today with the vocoder on a synth loads its Timbre and Formant.

## Rebased on Bribeluge v1.59 (2026-12-08)

Bribeluge `vocoder` rebased onto upstream `bribes` dbe23707 (v1.56 to v1.59 and on: LINK clips, BR-OTT, the BRIBERSAW oscillator, scenes); now 87c69efa. The string tables conflicted where both sides appended; kept both.

- **A kit row's Sound** came to 2056 bytes against its 2040 limit (`kit.cpp:56`): upstream's kit row LINK and BR-OTT took the room. The vocoder's state moved into `FxState` (made on first use, with the crushers' and BR-OTT's), and the synth's `GLOBAL_VOCODER_TIMBRE` and `_FORMANT` now sit past the Sound's patcher's params (`FIRST_GLOBAL_VOCODER`): Sound keeps no final values for them; `Patcher::finalValuePastRange()` works them out when the vocoder runs.
- **The image.** The RelWithDebInfo build (debug text output and RTT, which the USB benchmark's logs need) now ends 2.9 KB past the bootloader's 0x202E8000 and doesn't link. The Release build has `ENABLE_SYSEX_LOAD` too, so `dbt loadfw release` loads it over USB; its content ends at 0x202DCB10, 5.3 KB under the padding step at 0x202DDFD2 and 45 KB under the limit. Builds for use are Release from here (`-release` bins). The padding question is due: past 5.3 KB more, the padding puts `end` over the limit though the content fits. The benchmark build needs trimming before its next run.
- The six vocoder param names were only in `g_english.cpp`, which the build now regenerates from `english.json`; added there.

## The image's padding removed (2026-12-09)

The linker script's `. = ALIGN(0xFFFF)` (upstream #1411: "The binsize in release got too small and the bootloader would transfer execution mid DMA") rounded `end` up in steps of about 64 KB. The OLED bootloader (DelugeBootloader build 0008, unchanged since late 2022) copies `start` to `end` from its image header (`code_start` and `code_end` in `start.S`) and sends a logo pixel to the display by DMA every 64 KB, stopping after the 25th (`boot_demo()` in `spibsc_init2.c`, `drawNextLogoPixel()` in `oled_init.c`). At about 1.5 MB in 2024 the copy could end just after a pixel; at 2.5 MB the last pixel goes out 1.5 MB in, and about 1 MB is copied after it, so the padding only cost room.

Bribeluge 6ceb9762 drops it and asserts the real condition instead: `end - start >= 25 * 0x10000`, so the last pixel goes out at least 64 KB before the copy ends. The Release build's `end` is 0x202DCB18, 45 KB under 0x202E8000. To check: flash `deluge-bins/6ceb9762/vocoder-6ceb9762-release.bin` to the SD card and power-cycle a few times (`dbt loadfw` skips the bootloader, so it doesn't test this).

Checked 2026-12-09: Adam flashed it and power-cycled five times; the animation and the firmware were fine. He also tried the rebase (track-to-track, the chord keyboard, a patched Formant): all worked, but he had to raise Voice gain by hand.

**Voice gain kept on load** (Bribeluge 9dc2f659). The measurement started whenever the engine was made, so a loaded song's saved Voice gain was overwritten after about 3 s of voice. It now runs when a new vocoder first runs and when Voice changes; one loaded with a song or preset, or copied with a track, keeps its gain. Why the measured gain was low in Adam's track-to-track setup is open: on a synth the measurement only advances while notes sound, and its target assumes a full-level synth chord as the carrier (CARR about -9 dB); the Vocoder CPU page's VOIC, CARR, and OUT would tell.

## Rebased on Bribeluge v1.62's CPU pass (2026-12-11)

Bribeluge `vocoder` rebased onto upstream c88ac044 (17 commits, mostly CPU work ported from community PRs by Mark Adams); now 16344bcd. Backup branch `vocoder-before-rebase-2026-12-11`.

- **Direness** is now predicted: `setDireness()` goes by the codec queue's predicted margin after the next render (a decaying linear fit of render cost per size, plus the most a song tick cost in the last 2 s), not the audio task's average run time. The benchmark's hook now records `direnessLevel`, what decides direness; its report's thresholds (50 and 80) stay, on the new levels (see below).
- **Silent kit and audio track FX are skipped** (f8c5228f), which returned before the vocoder: a vocoder with its voice from the input or another track and an internal carrier went silent once the clip was quiet. Fixed in 16344bcd (`vocoderSoundsWithoutTrack()` keeps the track from skipping and wakes one that was; skipping waits out the vocoder's 0.1 s tail).
- **Cold code moved to SDRAM** (ba8d2b7f, community #5387's linker rules): the on-chip heap now starts at 0x201D5D50 (was 0x202A7530), about 840 KB more on-chip RAM, so the vocoder's engine (about 240 KB) fits on-chip, where it measured 31% against 42% in SDRAM. The vocoder's DSP all stays on-chip (checked from the ELF; only its menus and some call stubs are in SDRAM). The image grew: the Release build's `end` is 0x202E44B8, 15 KB under 0x202E8000.

What upstream's pass suggests for the vocoder:

- **State in locals in per-sample loops** (c1693518, SRR and bitcrush: "works on locals and writes them back once after the loop, so the compiler keeps them in registers"): the same as the pitch tracker's correlation sums (6b2d2c0). `Engine::process()`'s input loop reads `s.carrierScale` and writes `s.levels` per sample, around the resampler's calls; the vendored filter bank, LPC synthesis, and Swarm loops are worth the same look.
- **No divides or modulos per sample** (831657f9: "the A9 has no hardware divide"; e24022a4: a reciprocal estimate instead of a divide per sample).
- **Wrap-free delay lines** (977850d1, Freeverb): each line's start copied past its end, so a block runs straight through with no wrap check per sample; and the eight combs, with the same coefficients, four at a time in NEON. The channel vocoder's bands differ in rate, which was thought to be what made its lanes slower (4587caf; see below).
- **Skipping work in silence** lowers the average, not the worst case that direness judges, so it buys little room for the rest of a song.

## The hot loops reworked for the Cortex-A9 (2026-12-11)

Adam: "Now let do those items you came up with." The benchmark build first, then the loops. **The savings below are estimates, from compiling for the Cortex-A9 and reading the loops with `llvm-mca` (its A9 model: no cache, no store-to-load stalls). Nothing here has been timed on the Deluge yet.** Twice before, a loop predicted to be faster measured slower.

**The benchmark build fits again** (Bribeluge 3ff3865a, d6ed7fe8): a Release build with `VOCODER_BENCH`. Turning on `ENABLE_TEXT_OUTPUT` costs 54 KB of the whole firmware's debug strings, so the report goes straight to `Debug::sysexDebugPrint()` instead, and benchmark builds compile `gui/` with `-Os` (174 KB less image). `setDireness()` now has separate levels for direness and culling; the live runs record both, against the same 50 and 80.

**What was slow was mostly not per-sample member state**, which is what the audit was for (that is in locals now too):

- **The filter bank's lanes spilled.** Both passes' state in one loop needs more than the 16 vector registers, so most values went through the stack, and each result was stored as a vector and read back as integers. About 380 cycles per set of four bands per sample, measured. Now a pass at a time, its second stage a sample behind its first: about 88 to 124.
- **GCC without `-ffast-math` makes `vcgtq_f32`, `vcgeq_f32`, and `vnegq_f32` four scalar operations through the stack**, and moves a vector's lane to a scalar register by way of the integer ones. `lanes.h` has `Positive()`, `Wrap()`, and `Neg()` on the bits instead. With the gathering from four arrays, this is probably why the followers' lanes measured slower on 2026-12-05 (d93f180), rather than the bands' different rates. The bands' samples now stay interleaved from the filters to the gains.
- **The synthesis lattice** waited on two multiply-adds a stage, about 17 cycles, 40 stages a sample: about 5% of the CPU in every zone but the channel vocoder. The products of the coefficients and the old state don't need the last stage's result, so they are made ahead, four at a time, which leaves a chain of subtractions: about 4 cycles a stage. In inline assembly (`lanes::SynthesisStages()`).
- **The LPC analysis' last lags** (`CorrelateLastLags()`) compiled to a loop a lag with the sum in memory, about 13 cycles a product: most of the carrier's order-4 analysis. Now up to 16 lags at once from aligned vectors, shifted in registers for the samples between (the lanes that measured slower, 22291bc, loaded five unaligned vectors a sample). The voice's correlation: about 120,000 to 31,000 cycles a hop.
- **The saws** of the swarm and the chords took about 56 cycles a sample each, up to 32 of them at the choir's clockwise end. `lanes::RenderSaws()` runs four as if none wrapped, then puts each wrap's two samples right: about 24 cycles a sample for the four.
- **Square roots** were each followed by a compare and a branch to the library: `-fno-fast-math` (for the formant search's `std::isfinite`) brings `-fmath-errno` back. `-fno-math-errno` takes it off again.
- **Work with no effect** is left out: the model change's fade once it is over, the external carrier's clipper at no drive limit, the noise blended into voiced frames (two square roots a sample), the module's aux output and trigger input (`Modulator::set_jacks(false)`), the moved band levels at no formant shift, and the followers' rates while the release doesn't change (20 divides a block).
- **The resamplers** prefetch the next output's row of weights, which is known a whole output ahead (about four L1 misses a sample were measured there).

The output is byte-identical on the desktop, with the scalar code and with the lanes as plain arrays. The check is now in the lab (`lab/deluge-bench/test_hash.sh`): 558 configurations, every zone and carrier, Timbre at five places and Formant at three, with the settings changing partway, and the module's freeze switch and knob. It can't run the NEON and assembly code itself; `lab/deluge-bench/test_hash_arm.sh` does (2026-12-12), built with Bribeluge's compiler and flags and run in `qemu-arm`: the same 558 configurations, identical between 3ff3865a and e210c8c5. The emulator doesn't model the processor's timing, so it says nothing about speed. The benchmark's hash on the Deluge (64da8efd, for e210c8c5) is still to check.

**vox-warpuli** has the changes on `main` (ddf3697, ffa797f, b7f9485, be07a0f, 0347a49). Warps keeps the scalar code; its firmware builds, 432 bytes larger, and hasn't been tried on the module. Bribeluge's copy was first the same changes on the version it had (branch `deluge`, 0a6e5cc), to check that they change nothing. Then Adam wanted 7134dcc on the Deluge too (the formant filter's blow-out to +24 dB, with a low-pass): Bribeluge d76f7077 copies `main`. That changes the formant filter's output at Timbre's ends, and so the benchmark's hash; no other zone's.

**To measure:** load `deluge-bins/3ff3865a/vocoder-3ff3865a-bench.bin` (before), then `deluge-bins/e210c8c5/vocoder-e210c8c5-bench.bin` (after), and compare the hash and the tables.

**Measured on the Deluge** (2026-12-14, `lab/deluge-bench/2026-12-14-before-rework.log` and `-hot-loops-rework.log`, 3ff3865a against e210c8c5): the hash is 64da8efd in both, so the output is unchanged on the hardware too. Cache churned, on-chip RAM:

| Zone | CPU before | CPU after |
|---|---|---|
| Vocoder | 25.0 to 28.1 | 19.8 to 21.8 |
| Channel vocoder | 42.3 to 48.3 | 23.9 to 28.1 |
| Choir | 26.1 to 42.5 | 20.5 to 30.6 |
| Chords | 25.2 to 34.4 | 20.0 to 25.3 |
| Formant filter | 24.0 to 31.8 | 19.5 to 25.9 |
| Whisper | 25.7 to 38.4 | 20.5 to 32.4 |

The parts: the channel vocoder's whole `Process()` 77,527 to 37,270 cycles a block (the two filter banks 49,244 to 20,500, the rest 23,926 to 11,796); the voice's order-40 analysis 135,533 to 106,874 cycles a hop, the carrier's order-4 62,705 to 29,575, the formant filter's order-10 23,267 to 10,949; the resamplers 2.9 + 1.4 to 2.5 + 1.0%. The voice's analysis gained least: its 768-sample windowing and the zero crossings, not the correlation, are most of what is left.

The live runs (swarm, Timbre 25, with a stand-in for the rest of the song): the channel vocoder reached `cpuDireness` 14 and culled voices with the song at 40% before; now it stays at direness 1.7 to 3.7, with no culling, up to 50%. The vocoder zone at 50%: renders judged dire 24% to 10%, culling 13% to 0.9%.

Left, smaller: the low bands' sample rate converters (their sums must keep their order), the phaser's all-passes, `Limiter`, and `stmlib::Svf`'s coefficients loaded every sample.

## Rebased on Bribeluge v1.64 (2026-12-14)

Adam: "We also need a rebase soon, as Bribeluge dev proceeds quickly." Bribeluge `vocoder` rebased onto upstream a3769f17 (59 commits: two more same-sound CPU passes, the CHIP and BRASH101 engines, the community USB audio, RAM savings in the patch cables); backup branch `vocoder-before-rebase-2026-12-14`.

- **The render loop**: upstream now renders a track into its USB bus when one is routed, holding off every interrupt but USB audio's (`InterruptMaskGuard`). The vocoders' voice tracks, rendered before the others, do the same.
- **Checked with `git range-diff`** and, file by file, our whole change before and after (70 files): only the render loop and one blank line differ. The script that resolved the conflicts where both sides only added lines had dropped two closing braces (in the song file's reader and writer for the CHOP length); repaired in the commit that lost them.
- **The image**: upstream's new code and the vocoder's 93 KB put the Release build 63 KB past the bootloader's 0x202E8000. Bribeluge 03d82caf compiles `gui/` with `-Os` in every build (menus, views, the OLED and pads; not the audio render): 113 KB to spare.
- **Upstream's own image** (with its `ALIGN(0xFFFF)` padding, which this branch replaced with an assert) now ends at 0x202EDFD1, past 0x202E8000: by the bootloader's behaviour found on 2026-12-09, it would hang at power-on if flashed. Not tried. Bribeluge's GitHub issues are disabled.
- **A display fault after loading over USB**: the text drawn too far right, stray pixels at the left edge. It came with `dbt loadfw` of plain upstream a3769f17 and of the rebase, and after a benchmark run, not with d76f7077 (with or without `-Os` on `gui/`); a power cycle clears it. Flashed from the SD card and booted, 03d82caf is right (Adam: "Behaviour seems correct"). So it is the OLED's state when firmware is started without a power cycle: only for sessions like the benchmark's, where a power cycle afterwards puts it right.

## For later: the vocoder's analysis as modulation sources (2026-12-20)

The reverse of the section above: the vocoder's analysis of the voice as sources the Deluge's patching can send to other params. On Warps this was never possible, as both outputs are AC-coupled (triggers only); inside the Deluge there are no jacks in the way. Adam: "That's an interesting thing to make a note of for later." The idea came from Workshop Computer cards that put such things on CV outputs: RYK's 355 Pitch to Voltage (tracked 1V/oct pitch, envelope, a gate above a threshold, and a trigger crossing it) and the Voder card (formant energy and vowel position).

What the DSP has now:

- **The tracked pitch** (`Modulator::tracked_note_`, a MIDI note, every 8 ms hop) and whether the hop is voiced.
- **The voice's level**, as the gate and the level followers see it.
- **Syllable onsets**, as triggers, from the archived trial (tag `archive/aux-triggers`; the design history's outputs section).
- **F1 and F2** (`LpcVocoder` `formant_hz`), but only in the formant filter zone: `formant_analyzer_` runs only while `analysis_formants_` is set, so another zone would pay for that analysis too.

To work out when it comes up: how the Deluge's patch sources are declared and whether a whole-synth source can be added beside its per-voice ones; where the values live, given that a kit row's Sound has no room left (see above: the newest voice's values already went into the vocoder's own state); and the lag, about 30 to 40 ms behind the live voice (the analysis' hop and window).

## Risks

- **CPU** is the main one; two vocoders in a song may be too many. If a zone is too heavy, its analysis order or band count can come down for the Deluge, as was done for Warps.
- **`-ffast-math`.** The Deluge builds with it; Warps' code was tuned without it. Expect tiny numerical differences; any NaN or infinity checks in the code would be optimised away, so they need a look.
- **Upstream churn.** Bribeluge moves fast (many versions a week). Keep the change small and self-contained: the DSP in its own directory (`dsp/vocoder/`), a few hooks in the render and the menus.
- **Sharing the DSP with vox-warpuli.** A copy in the Bribeluge tree drifts from Warps' fixes; a git submodule of vox-warpuli in a firmware that may go upstream is awkward. A copy with its vox-warpuli commit recorded, refreshed by a script, is probably the practical middle.

## Decisions for Adam

1. A dedicated stage rather than a mod FX type (recommended above).
2. The effect on the track you hear, with Voice and Carrier settings (recommended above), rather than, for example, on the voice track.
3. Port at 32 kHz behind a resampler (recommended) or retune at 44.1 kHz.
4. Whether to build stage 0 now; it needs a flash and a few CPU LOAD readings on the Deluge.
5. Where the work lives: a branch in the Bribeluge clone for the firmware; this note in vox-warpuli's lab for now.
