#!/bin/sh
# Runs spikes.py for each case given, printing the summary and the spikes of 15 dB or more.
cd "$(dirname "$0")"
for c in "$@"; do
  uv run --with numpy spikes.py "$c" 2>&1 | awk 'NR==1{print} /loops against/{print} /^    loop [0-9],/{split($0,a,"dB, "); if (a[2]+0 >= 15) print}'
done
