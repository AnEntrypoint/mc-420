#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-$(mktemp -d)}
mkdir -p "$OUT"
cmake -DALOOP_FAUST_OUT="$OUT" -P "$ROOT/src/faust_stages.cmake"
VECTOR=$(cmake -DALOOP_FAUST_PRINT_FLAGS=VECTOR -P "$ROOT/src/faust_stages.cmake")
faust -lang cpp $VECTOR -cn GuitarLofiFxDsp -I "$ROOT/effects/home/faust" "$ROOT/effects/home/faust/guitar_lofi_fx.dsp" -o "$OUT/guitar_lofi.cpp"
g++ -std=c++17 -O1 -w -include "$ROOT/src/dsp/remembered_math.h" -I "$ROOT/tools/chain-render" -I "$ROOT/effects/home/faust" -I "$ROOT/dsp" -I "$OUT" "$ROOT/tools/chain-render/synth_path.cpp" -o "$OUT/synth_path" -lm
i=0
while [ $i -le 8 ]; do "$OUT/synth_path" pre $i; i=$((i + 1)); done
i=0
while [ $i -le 8 ]; do "$OUT/synth_path" chain $i; i=$((i + 1)); done
