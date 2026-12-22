#!/bin/sh
set -e
cd "$(dirname "$0")/../.."
OUT=build/loop-engine-parity
mkdir -p "$OUT"
sed 's/^NLOOPERS = 20;/NLOOPERS = 2;/' dsp/loop.dsp > "$OUT/loop_ref.dsp"
faust -lang cpp $(cmake -DALOOP_FAUST_PRINT_FLAGS=VECTOR -P src/faust_stages.cmake) -cn LoopRef "$OUT/loop_ref.dsp" -o "$OUT/gen_loop.cpp"
g++ -O2 -std=c++17 -I "$OUT" -o "$OUT/parity" tools/loop-engine-parity/parity.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/parity"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -o "$OUT/phase-precision" tools/loop-engine-parity/phase-precision.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
"$OUT/phase-precision"
