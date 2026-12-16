#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-$(mktemp -d)}
mkdir -p "$OUT"
faust -lang cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -cn AloopPreDsp -I "$ROOT/dsp" -I "$ROOT/effects/home/faust" "$ROOT/dsp/aloop_pre.dsp" -o "$OUT/loop_pre.cpp"
faust -lang cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -cn GuitarLofiFxDsp -I "$ROOT/effects/home/faust" "$ROOT/effects/home/faust/guitar_lofi_fx.dsp" -o "$OUT/guitar_lofi.cpp"
g++ -std=c++17 -O1 -w -I "$ROOT/tools/chain-render" -I "$ROOT/effects/home/faust" -I "$ROOT/dsp" -I "$OUT" "$ROOT/tools/chain-render/synth_path.cpp" -o "$OUT/synth_path" -lm
i=0
while [ $i -le 8 ]; do "$OUT/synth_path" pre $i; i=$((i + 1)); done
i=0
while [ $i -le 8 ]; do "$OUT/synth_path" chain $i; i=$((i + 1)); done
