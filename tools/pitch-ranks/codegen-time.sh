#!/bin/sh
set -eu
base="$1"
cand="$2"
name="$3"
out="$4"
mkdir -p "$out" work-time
for round in 1 2; do
  for arm in base "$name"; do
    if [ "$arm" = base ]; then src="$base"; else src="$cand"; fi
    start=$(date +%s.%N)
    faust -i -a tools/pitchtracker-render/pt_arch.cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -t 1500 -cn pitchtracker "$src" -o work-time/pt_dsp.cpp
    end=$(date +%s.%N)
    echo "$arm $(awk "BEGIN { printf \"%.1f\", $end - $start }")" >> "$out/codegen-$name.txt"
  done
done
cat "$out/codegen-$name.txt"
