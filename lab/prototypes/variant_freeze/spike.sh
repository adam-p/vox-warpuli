#!/bin/sh
# Back-and-forths across freeze: the Algorithm knob goes to 1 and back every
# 1.5 s. A control render of each setting never freezes.
S="C:/Users/Adam/AppData/Local/Temp/claude/6f0e73b587e1b962/2aeca502-4cf1-4a2a-99c1-25aad5a198b6/scratchpad"
LAB="D:/Code-Misc/eurorack-firmware/vocoder-lab"
OUT="$S/spike"
mkdir -p "$OUT"
WASM="$S/variant_freeze_web/warps.wasm"
for voice in flat fortuneteller; do
  VOICE="$LAB/renders/$voice/inputs/modulator_32k.wav"
  for algo in 0.0825 0.5 0.9 0.985; do
    at=""
    t=1.5
    while [ "$(echo "$t < 13" | bc -l 2>/dev/null || python -c "print(int($t < 13))")" = "1" ]; do
      t2=$(python -c "print($t + 1.5)")
      at="$at,$t:2:1,$t2:2:$algo"
      t=$(python -c "print($t2 + 1.5)")
    done
    at=${at#,}
    node "$S/render_ext.mjs" "$WASM" "$VOICE" "$OUT/${voice}_${algo}_control.wav" 0.3 0.1875 $algo 0 tests=0,0,0
    node "$S/render_ext.mjs" "$WASM" "$VOICE" "$OUT/${voice}_${algo}_now.wav" 0.3 0.1875 $algo 0 tests=0,0,0 at=$at
    node "$S/render_ext.mjs" "$WASM" "$VOICE" "$OUT/${voice}_${algo}_scan.wav" 0.3 0.1875 $algo 0 tests=2,1,0 at=$at
  done
done
ls "$OUT" | wc -l
