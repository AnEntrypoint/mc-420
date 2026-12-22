#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${1:-build/host-tests/faust}
mkdir -p "$OUT"
sed 's/^NLOOPERS = 20;/NLOOPERS = 2;/' dsp/loop.dsp > "$OUT/loop_ref.dsp"
faust -lang cpp $(cmake -DALOOP_FAUST_PRINT_FLAGS=VECTOR -P src/faust_stages.cmake) -cn LoopRef "$OUT/loop_ref.dsp" -o "$OUT/gen_loop.cpp"
sh test/lofi-math/gen.sh "${ALOOP_TEST_BEFORE:-HEAD^}"
echo "Faust C++ for the device lane: $OUT/gen_loop.cpp and build/lofi-math"
