#!/bin/sh
# The freeze prototypes' listening renders: the voice talks to 9 s, freeze comes
# on, and Timbre sweeps from 0 to 1 from 10 s to the end. Saw carrier, F#3.
S="C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad"
LAB="D:/Code-Misc/eurorack-firmware/vocoder-lab"
OUT="$LAB/renders/fortuneteller/freeze_prototypes"
mkdir -p "$OUT"
VOICE="$LAB/renders/fortuneteller/inputs/modulator_32k.wav"
WASM="$S/variant_freeze_web/warps.wasm"
r() {
  name=$1; tests=$2; shift 2
  node "$S/render_ext.mjs" "$WASM" "$VOICE" "$OUT/$name.wav" 0.3 0.1875 0.0825 0 \
    at=9:2:1 sweep=3:0:1:10 tests=$tests levels="$OUT/$name.csv" \
    csv="$OUT/$name.diag.csv:freeze,freeze_grain_playing,freeze_streams,freeze_scan_position,freeze_scan_frames,variation" "$@"
}
r 0_now 0,0,0
r 1_swarm 1,0,0
r 2_scan_grain 2,0,0
r 3_scan_carrier 2,1,0
r 4_scan_carrier_wander 2,1,0.5
ls -la "$OUT"
