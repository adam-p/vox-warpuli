#!/bin/sh
# Hashes the vocoder's output for every zone, carrier, Timbre and Formant (test_hash.cc), on the desktop, to check that
# a change keeps the output byte for byte:
#   test_hash.sh <bribeluge> <checkout holding warps/ and stmlib/> <out.txt> [-DWARPS_LANES=1]
# With -DWARPS_LANES=1, the code the Deluge runs, its vectors as plain arrays. Compare the files of two runs.
set -e
bribeluge=$1 voice_models=$2 out=$3
shift 3
here=$(cd "$(dirname "$0")" && pwd -W 2>/dev/null || pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
g++ -O2 -w -std=gnu++23 -ffp-contract=off -fno-strict-aliasing -D_USE_MATH_DEFINES -DTEST -DVOCODER_BENCH=1 "$@" \
	-I"$voice_models" -I"$bribeluge/src/deluge" -I"$here/../src" "$here/test_hash.cc" \
	"$voice_models/warps/dsp/modulator.cc" "$voice_models/warps/dsp/oscillator.cc" \
	"$voice_models/stmlib/dsp/units.cc" "$voice_models/stmlib/utils/random.cc" -static -o "$work/test_hash.exe"
for model in 1 2 3 4 5 6; do
	"$work/test_hash.exe" "$here/../recordings/dynamic.wav" $model > "$work/$model.txt" &
done
wait
cat "$work"/[1-6].txt | tr -d '\r' > "$out"
wc -l "$out"
